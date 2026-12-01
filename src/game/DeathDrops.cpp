#include "game/DeathDrops.h"

#include "game/DeathDropRules.h"
#include "game/Equipment.h"
#include "game/WorldSync.h"
#include "MainThread.h"

#include <cstring>
#include <format>
#include <mutex>
#include <optional>
#include <unordered_set>
#include <vector>

namespace DeathDrops
{
	namespace
	{
		using Clock = DeathDropRules::Clock;

		constexpr std::size_t MAX_INBOX = 256;
		constexpr std::size_t LOGGED = 64;  // bodies whose put-backs are logged one by one; the counters go on after

		std::mutex                 inboxLock;
		std::vector<std::uint32_t> inbox;  // deaths heard (either event), off the main thread

		DeathDropRules::Book              book;
		std::unordered_set<std::uint32_t> logged;
		std::uint32_t                     putBack = 0, failed = 0, held = 0, ashLeft = 0;

		// Each death's two events (the fall's start, then its end), for any actor but our player: a friend's copies and
		// stand-ins too (WorldSync's sink leaves puppets out; their drops are the same problem). Only the ID is taken here.
		class DeathSink :
			public RE::BSTEventSink<RE::TESDeathEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::TESDeathEvent& a_event, RE::BSTEventSource<RE::TESDeathEvent>*) override
			{
				const auto ref = a_event.actorDying.get();
				if (!ref || ref->IsPlayerRef() || !ref->As<RE::Actor>()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				std::scoped_lock l{ inboxLock };
				if (inbox.size() < MAX_INBOX) {
					inbox.push_back(ref->GetFormID());
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		DeathSink sink;

		// The engine's list of what an actor dropped (ExtraDroppedItemList, extra data 0x39), 1.11.240: after BSExtraData's 0x18
		// bytes a BSSimpleList<ObjectRefHandle>, its head node in place (the handle at +0x18, the next node at +0x20) and each
		// further node {handle at +0, next at +8} (read from its constructor +2A8500 and destructor +2BC760, which releases each
		// node's handle). Read only; at most MAX_LISTED entries.
		// Each entry: the handle, and its value (the key a drop is known by: DeathDropRules::Book).
		std::vector<std::pair<RE::ObjectRefHandle, std::uint32_t>> DroppedBy(RE::Actor* a_actor)
		{
			std::vector<std::pair<RE::ObjectRefHandle, std::uint32_t>> out;
			const auto extra = a_actor->extraList ? a_actor->extraList->GetByType(RE::EXTRA_DATA_TYPE::kDroppedItemList) : nullptr;
			if (!extra) {
				return out;
			}
			const auto take = [&](const void* a_handle) {
				std::uint32_t raw = 0;
				std::memcpy(&raw, a_handle, sizeof(raw));
				if (raw != 0) {
					RE::ObjectRefHandle handle;
					static_assert(sizeof(handle) == sizeof(raw));
					std::memcpy(&handle, &raw, sizeof(raw));
					out.emplace_back(handle, raw);
				}
			};
			const auto base = reinterpret_cast<const std::byte*>(extra);
			take(base + 0x18);
			const std::byte* node = nullptr;
			std::memcpy(&node, base + 0x20, sizeof(node));
			while (node && out.size() < DeathDropRules::MAX_LISTED) {
				take(node);
				std::memcpy(&node, node + 0x8, sizeof(node));
			}
			return out;
		}

		// A stack's count in the world (ExtraCount, extra data 0x24: its count, 16 bits at +0x18, as ExtraDataList::SetCount
		// +27B530 writes it). None: 1.
		std::int32_t CountOf(RE::TESObjectREFR* a_ref)
		{
			const auto extra = a_ref->extraList ? a_ref->extraList->GetByType(RE::EXTRA_DATA_TYPE::kCount) : nullptr;
			std::int16_t count = 1;
			if (extra) {
				std::memcpy(&count, reinterpret_cast<const std::byte*>(extra) + 0x18, sizeof(count));
			}
			return DeathDropRules::CountOf(count);
		}

		DeathDropRules::Item FactsOf(RE::TESObjectREFR* a_body, RE::TESObjectREFR* a_ref)
		{
			DeathDropRules::Item item;
			if (!a_ref) {
				return item;
			}
			using F = RE::ENUM_FORM_ID;
			const auto base = a_ref->GetObjectReference();
			item.there = true;
			item.madeAtRuntime = (a_ref->GetFormID() >> 24) == 0xFF;
			item.inWorld = a_ref->GetParentCell() != nullptr;
			item.deleted = a_ref->IsDeleted();
			item.disabled = a_ref->IsDisabled();
			item.questItem = a_ref->extraList && a_ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
			item.carriable = base && base->Is(F::kWEAP, F::kARMO, F::kAMMO, F::kMISC, F::kALCH, F::kBOOK, F::kNOTE, F::kKEYM, F::kINGR);
			item.distance = a_ref->data.location.GetDistance(a_body->data.location);
			return item;
		}

		const char* Name(DeathDropRules::Verdict a_verdict)
		{
			switch (a_verdict) {
			case DeathDropRules::Verdict::kBack:
				return "back";
			case DeathDropRules::Verdict::kGone:
				return "gone";
			default:
				return "left";
			}
		}

		// One watched body: each loose drop of its own picked up into it again, one ask a sweep. A pickup is judged on a
		// later sweep (the engine may finish it a frame or two late), asked again while it still lies there, and counted
		// failed only after DeathDropRules::TRIES asks.
		void Sweep(std::uint32_t a_id, Clock::time_point a_now)
		{
			using DeathDropRules::Step;
			const auto actor = RE::TESForm::GetFormByID<RE::Actor>(a_id);
			if (!actor || actor->IsDeleted()) {
				return;
			}
			const auto drops = DroppedBy(actor);
			if (drops.empty()) {
				return;
			}
			if (WorldSync::ContainerMenuOn(a_id)) {
				// Looted now: the menu lists the drop as an entry of its own, on the reference lying there, and a take of it once
				// the pickup deleted that reference is the engine's unknown. After the menu closes.
				book.Hold(a_id, a_now);
				if (book.First(a_id, DeathDropRules::TOLD_HELD)) {
					++held;
					REX::INFO("DeathDrops: {:08X} is being looted: its drops go back after the menu closes", a_id);
				}
				return;
			}
			const bool ash = actor->extraList && actor->extraList->HasType(RE::EXTRA_DATA_TYPE::kAshpileRef);
			bool asked = false;
			for (const auto& [handle, key] : drops) {
				const auto ref = handle.get();
				const auto facts = FactsOf(actor, ref.get());
				const auto verdict = DeathDropRules::Judge(facts);
				if (verdict == DeathDropRules::Verdict::kLeave) {
					continue;  // a quest's, a plugin's, not an item, or far off: as it is
				}
				const auto step = book.Look(a_id, key, verdict == DeathDropRules::Verdict::kBack);
				if (step == Step::kLanded) {
					++putBack;
					continue;
				}
				if (step == Step::kFailed) {
					++failed;
					REX::WARN("DeathDrops: {:08X}'s drop {:08X} still lies there after {} pickups: left", a_id, ref ? ref->GetFormID() : 0, DeathDropRules::TRIES);
					continue;
				}
				if (step != Step::kTry || asked) {
					continue;  // one ask a sweep: the next waits for this one's item work to settle (ItemWork.h)
				}
				if (ash) {
					// Disintegrated: the body is an ash pile, the actor disabled with no 3D, and the item-work gate never opens
					// for it. An item added to an actor whose 3D is missing is the case the gate was made for (the engine's
					// queued item work crashed a joining game on one), so it is not risked untested: the drop is left, said once.
					if (book.First(a_id, DeathDropRules::TOLD_ASH)) {
						++ashLeft;
						REX::INFO("DeathDrops: {:08X} turned to ash; its drop {:08X} is left where it lies (no item work on an actor with no 3D)", a_id,
							ref ? ref->GetFormID() : 0);
					}
					continue;
				}
				asked = true;
				// As every item change the session makes to an actor: the gear rules (a friend's stand-in and a mirrored copy
				// included, never our player), then the actor ready (its 3D loaded and settled, its cell attached: ItemWork.h).
				if (!Equipment::MayChange(actor, OwnGear::Change::kDeathDrop) || !Equipment::ReadyForItems(actor, "DeathDrops put-back")) {
					continue;  // the next sweep asks again (the other drops are still judged now)
				}
				const auto base = ref->GetObjectReference();
				const auto count = CountOf(ref.get());
				book.Asked(a_id, key);
				actor->PickUpObject(ref.get(), count, false);
				Equipment::ItemWorkDone(actor);
				if (logged.size() < LOGGED || logged.contains(a_id)) {
					logged.insert(a_id);
					REX::INFO("DeathDrops: {:08X} dropped {:08X} (base {:08X} x{}) as it died; picking it back up into the body, as every game does", a_id,
						ref->GetFormID(), base ? base->GetFormID() : 0, count);
				}
			}
		}

	}

	void Install()
	{
		if (const auto source = RE::TESDeathEvent::GetEventSource()) {
			source->RegisterSink(&sink);
			REX::INFO("DeathDrops: watching deaths (a body's own drops go back into it in a session)");
		} else {
			REX::ERROR("DeathDrops: death event source unavailable");
		}
	}

	void Frame(bool a_session)
	{
		MainThread::Assert("DeathDrops::Frame");
		std::vector<std::uint32_t> heard;
		{
			std::scoped_lock l{ inboxLock };
			heard.swap(inbox);
		}
		if (!a_session) {
			book.Clear();
			return;
		}
		const auto now = Clock::now();
		for (const auto id : heard) {
			book.Add(id, now);
		}
		if (book.Size() == 0) {
			return;
		}
		for (const auto id : book.Due(now)) {
			Sweep(id, now);
		}
		failed += book.TakeUnsettled();  // asked, and never seen off the ground before the watch ended
	}

	void Reset()
	{
		book.Clear();
		logged.clear();
		std::scoped_lock l{ inboxLock };
		inbox.clear();
	}

	std::string Describe()
	{
		return std::format("deathDrops={} deathDropsFailed={} deathDropsHeld={} deathDropsAsh={} deathDropsWatched={}", putBack, failed, held, ashLeft, book.Size());
	}

	std::string DescribeBody(std::uint32_t a_refId)
	{
		const auto actor = RE::TESForm::GetFormByID<RE::Actor>(a_refId);
		if (!actor) {
			return "error: not an actor";
		}
		const auto drops = DroppedBy(actor);
		std::string out = std::format("{:08X} dead={} watched={} dropped={}", a_refId, actor->IsDead(false), book.Watches(a_refId), drops.size());
		for (const auto& entry : drops) {
			const auto ref = entry.first.get();
			const auto facts = FactsOf(actor, ref.get());
			const auto base = ref ? ref->GetObjectReference() : nullptr;
			out += std::format("; {:08X} base={:08X} inWorld={} runtime={} quest={} dist={:.0f} -> {}", ref ? ref->GetFormID() : 0, base ? base->GetFormID() : 0, facts.inWorld,
				facts.madeAtRuntime, facts.questItem, facts.distance, Name(DeathDropRules::Judge(facts)));
		}
		return out;
	}
}
