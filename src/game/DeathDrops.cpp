#include "game/DeathDrops.h"

#include "game/DeathDropRules.h"
#include "game/Equipment.h"
#include "game/SaveGuard.h"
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
		std::uint32_t                     putBack = 0, failed = 0, held = 0, ashLeft = 0, trimmed = 0;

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

		// A handle from its value (the engine's ObjectRefHandle is that 32-bit value).
		RE::ObjectRefHandle HandleOf(std::uint32_t a_raw)
		{
			RE::ObjectRefHandle handle;
			static_assert(sizeof(handle) == sizeof(a_raw));
			std::memcpy(&handle, &a_raw, sizeof(a_raw));
			return handle;
		}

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
					out.emplace_back(HandleOf(raw), raw);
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

		// The actor's inventory: each stack's base and count, equipped or not.
		DeathDropRules::Inventory InventoryOf(RE::TESObjectREFR* a_actor)
		{
			DeathDropRules::Inventory out;
			const auto                list = a_actor->inventoryList;
			if (!list) {
				return out;
			}
			RE::BSAutoReadLock l{ list->rwLock };
			for (auto& entry : list->data) {
				if (entry.object) {
					out.push_back({ entry.object->GetFormID(), static_cast<std::int64_t>(entry.GetCount()) });
				}
			}
			return out;
		}

		std::string Listed(const DeathDropRules::Inventory& a_items)
		{
			std::string out;
			for (const auto& c : a_items) {
				out += std::format("{}{:08X} x{}", out.empty() ? "" : ", ", c.item, c.count);
			}
			return out;
		}

		// What the body's put-backs brought into it past their drops (DeathDropRules::Surplus: the rounds the engine's pickup
		// of a gun hands over), taken back out, through the same gear rules and item-work gate as the pickup. True when nothing
		// is owed now; false while it waits (nothing else is asked of the body until it is done).
		bool GiveBack(RE::Actor* a_actor, std::uint32_t a_id)
		{
			const auto owed = book.Owed(a_id);
			if (owed.empty()) {
				return true;
			}
			if (!Equipment::MayChange(a_actor, OwnGear::Change::kDeathDrop) || !Equipment::ReadyForItems(a_actor, "DeathDrops give-back")) {
				return false;
			}
			const auto bodyHas = InventoryOf(a_actor);
			for (const auto& extra : owed) {
				const auto object = RE::TESForm::GetFormByID<RE::TESBoundObject>(extra.item);
				// never more than the body holds of it now (a player may have taken some since)
				const auto count = (std::min)(extra.count, DeathDropRules::Total(bodyHas, extra.item));
				if (!object || count <= 0) {
					continue;
				}
				RE::TESObjectREFR::RemoveItemData data{ object, static_cast<std::int32_t>((std::min)(count, std::int64_t{ DeathDropRules::MAX_COUNT })) };
				a_actor->RemoveItem(data);
				trimmed += static_cast<std::uint32_t>(count);
			}
			Equipment::ItemWorkDone(a_actor);
			book.GaveBack(a_id);
			REX::INFO("DeathDrops: {:08X}'s put-back brought in what the body never held ({}): taken back out", a_id, Listed(owed));
			return true;
		}

		bool LyingLoose(RE::Actor* a_actor, std::uint32_t a_key)
		{
			const auto ref = HandleOf(a_key).get();
			return DeathDropRules::Judge(FactsOf(a_actor, ref.get())) == DeathDropRules::Verdict::kBack;
		}

		// The engine's pickup of a drop into the body, through the gear rules (a friend's stand-in and a mirrored copy
		// included, never our player) and the item-work gate (its 3D loaded and settled, its cell attached: ItemWork.h).
		// Nothing when either says no: the next sweep asks again.
		void Ask(RE::Actor* a_actor, std::uint32_t a_id, std::uint32_t a_key, RE::TESObjectREFR* a_ref)
		{
			if (!a_ref || !Equipment::MayChange(a_actor, OwnGear::Change::kDeathDrop) || !Equipment::ReadyForItems(a_actor, "DeathDrops put-back")) {
				return;
			}
			const auto base = a_ref->GetObjectReference();
			const auto baseId = base ? base->GetFormID() : 0;
			const auto count = CountOf(a_ref);
			const auto itemId = a_ref->GetFormID();
			book.Asked(a_id, a_key, baseId, count, InventoryOf(a_actor));
			a_actor->PickUpObject(a_ref, count, false);
			Equipment::ItemWorkDone(a_actor);
			if (logged.size() < LOGGED || logged.contains(a_id)) {
				logged.insert(a_id);
				REX::INFO("DeathDrops: {:08X} dropped {:08X} (base {:08X} x{}) as it died; picking it back up into the body, as every game does", a_id, itemId, baseId, count);
			}
		}

		// One watched body. First the drops asked for on earlier sweeps, judged by what the body holds now (DeathDropRules::
		// Book::Settle), whether its dropped-item list still names them or not; what a landing brought past its drop (a gun's
		// rounds) is taken back out before anything else is asked. Then the drops the list names that were never asked for. At
		// most one piece of item work a sweep: the next waits for this one's to settle (ItemWork.h).
		void Sweep(std::uint32_t a_id, Clock::time_point a_now)
		{
			using DeathDropRules::Step;
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_id);
			if (!actor || actor->IsDeleted()) {
				return;
			}
			const auto drops = DroppedBy(actor);
			const auto asking = book.Asking(a_id);
			if (drops.empty() && asking.empty() && book.Owed(a_id).empty()) {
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
			if (!GiveBack(actor, a_id)) {
				return;  // what an earlier put-back brought in goes out first
			}
			const auto now = InventoryOf(actor);
			bool       asked = false;
			std::optional<std::uint32_t> again;  // the first drop still lying after its pickup: asked again this sweep
			for (const auto& pending : asking) {
				const auto ref = HandleOf(pending.key).get();
				const bool lying = LyingLoose(actor, pending.key);
				switch (book.Settle(a_id, pending.key, lying, now)) {
				case Step::kLanded:
					++putBack;
					break;
				case Step::kFailed:
					++failed;
					REX::WARN("DeathDrops: {:08X}'s drop {:08X} still lies there, not in the body, after {} pickups: left", a_id, ref ? ref->GetFormID() : 0,
						DeathDropRules::TRIES);
					break;
				case Step::kTry:
					if (!again) {
						again = pending.key;
					}
					break;
				default:
					break;
				}
			}
			if (!book.Owed(a_id).empty()) {
				GiveBack(actor, a_id);  // a landing just now brought more than its drop: that goes out before any other ask
				return;
			}
			if (again) {
				asked = true;
				Ask(actor, a_id, *again, HandleOf(*again).get().get());
			}
			const bool ash = actor->extraList && actor->extraList->HasType(RE::EXTRA_DATA_TYPE::kAshpileRef);
			for (const auto& [handle, key] : drops) {
				const auto ref = handle.get();
				const auto verdict = DeathDropRules::Judge(FactsOf(actor, ref.get()));
				if (verdict == DeathDropRules::Verdict::kLeave) {
					continue;  // a quest's, a plugin's, not an item, or far off: as it is
				}
				if (book.Look(a_id, key, verdict == DeathDropRules::Verdict::kBack) != Step::kTry || asked) {
					continue;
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
				Ask(actor, a_id, key, ref.get());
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
		return std::format("deathDrops={} deathDropsFailed={} deathDropsHeld={} deathDropsAsh={} deathDropsTrimmed={} deathDropsWatched={}", putBack, failed, held, ashLeft, trimmed,
			book.Size());
	}

	std::string DescribeBody(std::uint32_t a_refId)
	{
		const auto actor = SaveGuard::LookUp<RE::Actor>(a_refId);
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
