#include "game/WorkshopCleared.h"

#include "ClearedJunk.h"
#include "Config.h"
#include "MainThread.h"
#include "Runtime.h"
#include "game/ClearedAway.h"
#include "game/Collisions.h"
#include "game/HostRules.h"
#include "game/PutAway.h"
#include "game/SaveGuard.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <format>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace WorkshopCleared
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using ClearedAway::Verdict;

		constexpr auto ROUND_EVERY = std::chrono::milliseconds(500);  // as our own pieces' (WorkshopSync's PutAwayFrame)
		constexpr auto LOOK_AGAIN = std::chrono::seconds(10);         // one left standing is judged anew: its items were taken, its build area came in

		// Whether the cell's precombined mesh holds the reference (ExtraCombinedRefs): its own 3D is not what is seen of it.
		constexpr REL::ID IS_COMBINED{ 0, 0, 2200244 };

		ClearedJunk::Book   book;    // what the session knows
		ClearedJunk::Teller teller;  // what our game found and hasn't told
		PutAway::Away       away;    // what is hidden

		std::mutex                        hiddenLock;
		std::unordered_set<std::uint32_t> hidden;  // `away`'s references, for Hides

		// Each piece judged once for the 3D it has.
		struct Judged
		{
			std::uintptr_t    root = 0;
			Verdict           verdict = Verdict::kGone;
			Clock::time_point at{};
			std::uint64_t     seen = 0;
		};
		std::unordered_map<std::uint32_t, Judged> judged;
		std::uint64_t                             round = 0;
		Clock::time_point                         nextRound{};
		std::uint32_t                             told = 0;    // pieces told of by our game
		std::uint32_t                             heard = 0;   // ...and by the others'
		std::uint32_t                             shown = 0;   // shown again
		bool                                      fullSaid = false;
		std::set<std::uint32_t>                   heardAt;  // the workbenches the server told of since TakeLookAgain

		bool Combined(RE::TESObjectREFR& a_ref)
		{
			using func_t = bool (*)(RE::TESObjectCELL*, RE::TESObjectREFR*);
			static Runtime::Relocation<func_t> func{ IS_COMBINED };
			const auto                         cell = a_ref.GetParentCell();
			return cell && func(cell, &a_ref);
		}

		// Whether physics moves any of the bodies under the 3D; none while one of them isn't made yet.
		std::optional<bool> Movable(RE::NiAVObject* a_root)
		{
			bool ready = true;
			bool moves = false;
			Collisions::ForEach(a_root, [&](RE::bhkNPCollisionObject* a_collision) {
				const auto body = a_collision->GetBody();
				if (!body) {
					ready = false;
					return;
				}
				std::uint32_t flags = 0;
				static_assert(sizeof(body->m_flags) == sizeof(flags));
				std::memcpy(&flags, &body->m_flags, sizeof(flags));
				moves = moves || ClearedAway::Moves(flags);
			});
			if (moves) {
				return true;
			}
			return ready ? std::optional{ false } : std::nullopt;
		}

		bool HeldByQuest(RE::TESObjectREFR& a_ref)
		{
			const auto extra = a_ref.extraList.get();
			return extra && extra->HasType(RE::EXTRA_DATA_TYPE::kAliasInstanceArray);
		}

		// None: not to be said yet.
		std::optional<Verdict> JudgeNow(const Workshop& a_workshop, const RE::TESObjectREFR& a_bench, RE::TESObjectREFR& a_ref, RE::NiAVObject* a_root)
		{
			ClearedAway::Facts facts;
			facts.ownPiece = Protocol::IsShareableRef(a_ref.GetFormID());
			facts.standing = !a_ref.IsDisabled() && !a_ref.IsDeleted();
			facts.actor = a_ref.As<RE::Actor>() != nullptr;
			if (!facts.ownPiece || !facts.standing || facts.actor || !a_ref.GetObjectReference()) {
				facts.ownPiece = facts.ownPiece && a_ref.GetObjectReference();
				return ClearedAway::Judge(facts);
			}
			facts.combined = Combined(a_ref);
			facts.inArea = a_workshop.inArea(a_bench, a_ref);
			facts.scrappable = a_workshop.scrappable(a_ref);
			facts.quest = HeldByQuest(a_ref);
			const auto extra = a_ref.extraList.get();
			facts.switched = extra && extra->HasType(RE::EXTRA_DATA_TYPE::kEnableStateParent);
			facts.scripted = a_workshop.scripted(a_ref);
			facts.holdsItems = a_workshop.holdsItems(a_ref);
			const auto moves = Movable(a_root);
			facts.movable = moves.value_or(false);
			const auto verdict = ClearedAway::Judge(facts);
			if (verdict == Verdict::kHide && !moves) {
				return std::nullopt;
			}
			return verdict;
		}

		void Hide(RE::NiAVObject* a_root, bool a_first)
		{
			if (!a_root->GetAppCulled()) {
				a_root->SetAppCulled(true);
			}
			if (a_first) {
				RE::bhkWorld::EnableCollision(a_root, false, true, true);
			}
		}

		void Show(const std::vector<PutAway::Release>& a_these, const char* a_why)
		{
			if (a_these.empty()) {
				return;
			}
			std::size_t back = 0;
			for (const auto& one : a_these) {
				{
					std::scoped_lock l{ hiddenLock };
					hidden.erase(one.ref);
				}
				judged.erase(one.ref);
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(one.ref) };
				const auto                             root = ref && !ref->IsDeleted() ? ref->Get3D() : nullptr;
				if (root && reinterpret_cast<std::uintptr_t>(root) == one.root) {  // a 3D made since is shown and solid as it is
					root->SetAppCulled(false);
					RE::bhkWorld::EnableCollision(root, true, true, true);
					++back;
				}
			}
			shown += static_cast<std::uint32_t>(back);
			if (back > 0) {
				REX::INFO("WorkshopCleared: shown again, {} things a friend had scrapped at their settlement ({})", back, a_why);
			}
		}

		std::array<std::size_t, static_cast<std::size_t>(Verdict::kCount)> Counts()
		{
			std::array<std::size_t, static_cast<std::size_t>(Verdict::kCount)> out{};
			for (const auto& [ref, one] : judged) {
				++out[static_cast<std::size_t>(one.verdict)];
			}
			return out;
		}

		std::string DescribeCounts()
		{
			const auto  counts = Counts();
			std::string out;
			for (std::size_t i = 0; i < counts.size(); ++i) {
				out += std::format("{}{}={}", i == 0 ? "" : " ", ClearedAway::NameOf(static_cast<Verdict>(i)), counts[i]);
			}
			return out;
		}
	}

	void SawScrapped(std::uint32_t a_bench, std::uint32_t a_piece)
	{
		teller.Saw(book, a_bench, a_piece, true);
	}

	void SawStanding(const Workshop& a_workshop, std::uint32_t a_piece)
	{
		if (book.Size() == 0) {
			return;
		}
		if (const auto bench = book.BenchOf(a_piece); bench != 0 && a_workshop.runnerOf(bench) == a_workshop.us) {
			teller.Saw(book, bench, a_piece, false);
		}
	}

	std::optional<Protocol::ClearedPieces> Next()
	{
		auto out = teller.Next(book);
		if (out) {
			told += static_cast<std::uint32_t>(out->pieces.size());
			REX::INFO("WorkshopCleared: told of {} things {} at our settlement of workbench {:08X}", out->pieces.size(), out->cleared ? "scrapped before the session" : "that stand after all", out->bench);
		}
		return out;
	}

	void OnCleared(const Protocol::ClearedPieces& a_told)
	{
		MainThread::Assert("WorkshopCleared::OnCleared");
		if (const auto news = book.Take(a_told)) {
			heard += static_cast<std::uint32_t>(news->pieces.size());
			nextRound = {};
			heardAt.insert(news->bench);
		}
		if (book.Full() && !fullSaid) {
			fullSaid = true;
			REX::WARN("WorkshopCleared: more was scrapped at friends' settlements than is kept ({} at one, {} in all); the rest stays standing here", ClearedJunk::MAX_AT, ClearedJunk::MAX_ALL);
		}
	}

	bool TakeLookAgain(const Workshop& a_workshop)
	{
		return std::ranges::any_of(std::exchange(heardAt, {}), [&](std::uint32_t a_bench) { return a_workshop.runnerOf(a_bench) == a_workshop.us; });
	}

	void OnRunner(std::uint32_t a_bench)
	{
		book.ForgetAt(a_bench);
		teller.ForgetAt(a_bench);
		nextRound = {};
	}

	void Frame(const Workshop& a_workshop)
	{
		if (book.Size() == 0 && away.Size() == 0) {
			return;
		}
		const auto now = Clock::now();
		if (now < nextRound) {
			return;
		}
		nextRound = now + ROUND_EVERY;
		static const Runtime::Feature feature{ "things friends had scrapped at their settlements", { IS_COMBINED } };
		std::vector<std::uint32_t>    benches;
		if (feature.On()) {
			const bool inSession = HostRules::InSession();
			for (const auto bench : book.Benches()) {
				if (ClearedAway::HidesAt(Config::Get().putAwayOwnSettlements, inSession, a_workshop.runnerOf(bench), a_workshop.us)) {
					benches.push_back(bench);
				}
			}
		}
		if (benches.empty()) {
			Show(away.All(), "no settlement another friend's game runs, or bPutAwayOwnSettlements is off");
			judged.clear();
			return;
		}
		std::vector<std::uint32_t> looked;
		std::size_t                budget = PutAway::PER_FRAME;
		away.Begin();
		++round;
		for (const auto id : benches) {
			const RE::NiPointer<RE::TESObjectREFR> bench{ SaveGuard::LookUp<RE::TESObjectREFR>(id) };
			if (!bench || !a_workshop.isWorkbench(*bench)) {
				continue;
			}
			looked.push_back(id);
			for (const auto piece : *book.At(id)) {
				const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(piece) };
				const RE::NiPointer<RE::NiAVObject>    root{ ref ? ref->Get3D() : nullptr };
				if (!root) {
					continue;  // not loaded: let go, and judged and hidden as its 3D comes
				}
				const auto address = reinterpret_cast<std::uintptr_t>(root.get());
				auto&      one = judged[piece];
				one.seen = round;
				// A piece already hidden is only asked what may have changed under it; its bodies are out of the world.
				const bool same = one.root == address && (one.verdict == Verdict::kHide ? !ref->IsDisabled() && !ref->IsDeleted() && !HeldByQuest(*ref) : now - one.at < LOOK_AGAIN);
				if (!same) {
					if (budget == 0) {
						nextRound = now;  // the rest next frame; nothing is shown again on half a look
						return;
					}
					--budget;
					// (one that was hidden until now is not judged by its bodies: End shows it)
					const auto verdict = one.root == address && one.verdict == Verdict::kHide ? std::optional{ Verdict::kNotJunk } : JudgeNow(a_workshop, *bench, *ref, root.get());
					if (!verdict) {
						one.root = 0;
						one.verdict = Verdict::kWaits;
						continue;
					}
					one.root = address;
					one.verdict = *verdict;
					one.at = now;
				}
				if (one.verdict != Verdict::kHide) {
					continue;
				}
				const bool first = away.Want(piece, id, address);
				if (first) {
					std::scoped_lock l{ hiddenLock };
					hidden.insert(piece);
				}
				Hide(root.get(), first);
			}
		}
		Show(away.End(looked, benches), "stands after all, held by a quest, or no longer another friend's");
		std::erase_if(judged, [](const auto& a_entry) { return a_entry.second.seen != round; });
		for (const auto& [bench, count] : away.Changed()) {
			REX::INFO("WorkshopCleared: {} things a friend had scrapped at the settlement of workbench {:08X} are hidden for the session (of all looked at: {})", count, bench, DescribeCounts());
		}
	}

	bool Hides(std::uint32_t a_ref)
	{
		std::scoped_lock l{ hiddenLock };
		return hidden.contains(a_ref);
	}

	void Leave()
	{
		Show(away.All(), "leaving the session");
		judged.clear();
		book.Clear();
		teller.Clear();
		heardAt.clear();
		nextRound = {};
		fullSaid = false;
	}

	void ForgetWorld()
	{
		Show(away.All(), "the world is gone");
		judged.clear();
		teller.Clear();
		nextRound = {};
	}

	const char* WhatOf(const Workshop& a_workshop, const RE::TESObjectREFR& a_bench, RE::TESObjectREFR& a_ref)
	{
		const RE::NiPointer<RE::NiAVObject> root{ a_ref.Get3D() };
		if (!root) {
			return ClearedAway::NameOf(Verdict::kWaits);
		}
		if (Hides(a_ref.GetFormID())) {
			return ClearedAway::NameOf(Verdict::kHide);
		}
		return ClearedAway::NameOf(JudgeNow(a_workshop, a_bench, a_ref, root.get()).value_or(Verdict::kWaits));
	}

	std::string Describe()
	{
		return std::format("cleared: known={} benches={} waiting={} told={} heard={} away={} shown={} | {}", book.Size(), book.Benches().size(), teller.Waiting(), told, heard, away.Size(), shown, DescribeCounts());
	}
}
