#include "game/WorkshopParts.h"

#include "game/ArmorRacks.h"
#include "game/Equipment.h"
#include "game/InventoryStacks.h"
#include "game/Papyrus.h"
#include "game/SaveGuard.h"
#include "game/WorkshopSync.h"
#include "game/WorldSync.h"
#include "MainThread.h"

// WorkshopSync's part for armor racks: our copies of friends' racks held still and shut, and the armor on them, both ways.
// What it shares with the rest is in WorkshopParts.h.
namespace WorkshopSync
{
	namespace Parts
	{
		// ---- Our copies of friends' armor racks (ArmorRacks.h) ----

		ArmorRacks::Holds          rackHolds;
		Clock::time_point          nextRackLook{};
		std::uint32_t              racksHeld = 0;         // times one was held still, shut and emptied
		std::atomic<std::uint32_t> rackPressesKept{ 0 };  // presses kept from a copy's script
		constexpr auto             RACK_LOOK_EVERY = std::chrono::milliseconds(250);

		// ---- The armor on armor racks (RackGearShare.h) ----

		RackGearShare::Reporter rackReporter;  // ours, for our friends
		std::uint64_t           rackLooks = 0;   // at our racks (TellRacks)
		std::size_t             racksRead = 0;   // in the last of them
		RackGearShare::Heard    racksHeard;    // theirs, as they said
		RackGearShare::Dressed  racksDressed;  // our copies of theirs with armor on
		std::uint32_t           rackGearSent = 0;
		std::uint32_t           rackGearRefused = 0;    // said of a rack this game built: never shown
		std::uint32_t           rackGearDressed = 0;    // dressings
		std::uint32_t           rackGearBack = 0;       // things that got out of a copy, taken back
		std::uint32_t           rackGearUnsure = 0;     // ...and left where they were, not told apart from someone's own
		std::uint32_t           rackGearReturned = 0;   // things put into a copy, given back
		std::uint32_t           racksRemade = 0;        // copies taken away and made again
		std::uint32_t           rackGearLogged = 0;
		constexpr std::uint32_t RACK_GEAR_LOG_MAX = 64;

		// What got out of a copy, or into one, from the event's thread (RackGearShare::Moves).
		std::mutex                 rackMovesLock;
		RackGearShare::Moves       rackMoves;           // (under rackMovesLock)
		std::atomic<std::uint32_t> racksWatched{ 0 };   // how many copies it watches: none, and an event asks no lock

		// Above 0 while our own code changes what a copy, or someone who took from one, holds. The game says each change on the
		// thread that makes it, in the call.
		thread_local int rackWork = 0;
		struct RackWork
		{
			RackWork() { ++rackWork; }
			~RackWork() { --rackWork; }
			RackWork(const RackWork&) = delete;
			RackWork& operator=(const RackWork&) = delete;
		};

		// Every copy that stands is watched, dressed or bare: what is put into a bare one would go as it is next dressed.
		void WatchRacks(std::unordered_set<std::uint32_t> a_standing)
		{
			racksDressed.Each([&](std::uint32_t a_id, const RackGearShare::Dressed::Copy& a_copy) {
				if (!a_copy.given.empty()) {
					a_standing.insert(a_id);  // one waiting to be deleted, too
				}
			});
			std::scoped_lock l{ rackMovesLock };
			rackMoves.Watch(std::move(a_standing));
			racksWatched = static_cast<std::uint32_t>(rackMoves.Watched());
		}

		// A copy just made, or found: from now on, not from the next look.
		void WatchRack(const Copy& a_copy)
		{
			if (a_copy.id != 0 && IsRackBase(RE::TESForm::GetFormByID(a_copy.base))) {
				std::scoped_lock l{ rackMovesLock };
				rackMoves.WatchToo(a_copy.id);
				racksWatched = static_cast<std::uint32_t>(rackMoves.Watched());
			}
		}

		// None any more: the session ends, or the world goes.
		void ForgetRackMoves()
		{
			std::scoped_lock l{ rackMovesLock };
			rackMoves.Clear();
			racksWatched = 0;
		}

		void ForgetRackGear(const Key& a_key) { racksHeard.Forget(a_key); }

		bool SayRackGear() { return rackGearLogged++ < RACK_GEAR_LOG_MAX; }

		// What got out of the copies, or into them, put right (RackGearShare::Judge). Before anything is emptied or let go.
		void SettleRackMoves()
		{
			std::vector<RackGearShare::Move> moves;
			{
				std::scoped_lock l{ rackMovesLock };
				moves = rackMoves.Take();
			}
			const RackWork ours;
			for (const auto& move : moves) {
				const auto given = racksDressed.GivenOf(move.copy);
				if (move.in) {
					const RE::NiPointer<RE::TESObjectREFR> rack{ SaveGuard::LookUp<RE::TESObjectREFR>(move.copy) };
					const RE::NiPointer<RE::TESObjectREFR> from{ SaveGuard::LookUp<RE::TESObjectREFR>(move.other) };
					const bool back = rack && Equipment::ReturnFromRack(rack->As<RE::Actor>(), from.get(), given, move.item, move.count);
					rackGearReturned += back ? 1 : 0;
					REX::WARN("WorkshopSync: {} of {:08X} put into copy {:08X}, a friend's armor rack, by {:08X}: {}", move.count, move.item, move.copy, move.other,
						back ? "given back" : "not found in it");
					continue;
				}
				RackGearShare::Taking taking;
				if (move.other != 0) {
					const RE::NiPointer<RE::TESObjectREFR> holder{ SaveGuard::LookUp<RE::TESObjectREFR>(move.other) };
					taking = Equipment::TakeBackRackGear(holder.get(), given, move.item, move.count);
				} else if (const RE::NiPointer<RE::TESObjectREFR> loose{ SaveGuard::LookUp<RE::TESObjectREFR>(move.ref) };
						   loose && loose->IsCreated() && !loose->IsDeleted() && BaseIdOf(*loose) == move.item && std::ranges::contains(given, move.item, &RackGearShare::Given::item)) {
					Bury(*loose);
					taking = { RackGearShare::Take::kTake, 0, move.count };
				} else if (std::ranges::contains(given, move.item, &RackGearShare::Given::item)) {
					taking = { RackGearShare::Take::kUnsure };
				}
				if (taking.what == RackGearShare::Take::kNotOurs) {
					continue;
				}
				const bool took = taking.what == RackGearShare::Take::kTake;
				++(took ? rackGearBack : rackGearUnsure);
				racksDressed.TakenBack(move.copy, move.item, move.count);
				REX::WARN("WorkshopSync: {} of {:08X} left copy {:08X}, a friend's armor rack, for {:08X}: {}", move.count, move.item, move.copy, move.other != 0 ? move.other : move.ref,
					took ? "taken back" : "left there, as it can't be told apart from their own");
			}
		}

		// The piece as our copy of it stands, to make it again.
		std::optional<Protocol::WorkshopItem> RackPieceOf(const Key& a_key, const Copy& a_copy)
		{
			const auto now = StandingOf(a_copy);
			if (!now) {
				return std::nullopt;
			}
			Protocol::WorkshopItem piece{ .playerId = a_key.first, .refId = a_key.second, .base = a_copy.base };
			{
				std::scoped_lock l{ copyIdsLock };
				piece.workshop = copyBenches.Of(a_copy.id);
			}
			piece.position[0] = now->at.position[0];
			piece.position[1] = now->at.position[1];
			piece.position[2] = now->at.position[2];
			piece.rotation[0] = now->at.rotation[0];
			piece.rotation[1] = now->at.rotation[1];
			piece.rotation[2] = now->at.rotation[2];
			piece.scale = now->at.scale;
			return piece;
		}

		// A copy is let go of, and its piece gets in line to be made again: now, or when its cell loads.
		void RemakeRack(std::uint32_t a_id, const RackGearShare::Dressed::Copy& a_dressed)
		{
			++racksRemade;
			graveyard.EraseIf([&](const Copy& a_copy) { return a_copy.id == a_id; });
			const auto it = copies.find(a_dressed.key);
			if (it == copies.end() || it->second.id != a_id) {
				return;  // removed meanwhile (scrapped, or made again): nothing to put back
			}
			ForgetCopy(it->second);
			copies.erase(it);
			inbox.Arrive(a_dressed.key, a_dressed.piece);
		}

		RackGearShare::Dressed::There RackThere(std::uint32_t a_id)
		{
			using There = RackGearShare::Dressed::There;
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_id);
			if (!ref) {
				return There::kUnloaded;
			}
			// (Its cell unloaded and loaded again between two looks, it is a new reference under its number, as dressed as before.)
			const auto copy = racksDressed.Find(a_id);
			const auto base = ref->GetObjectReference();
			return ref->IsDeleted() || !copy || !base || base->GetFormID() != copy->base ? There::kDeleted : There::kLoaded;
		}

		// One whose cell unloaded while it was dressed: the record its cell keeps of it, with the armor, goes, as a buried one's
		// does (SaveGuard::KeepBuried drops it, and LookAtBuried buries it should it come back all the same).
		void DropRackRecord(std::uint32_t a_id, const RackGearShare::Dressed::Copy& a_dressed)
		{
			SaveGuard::KeepBuried(a_id, a_dressed.base);
			buriedBook.Add(a_id, a_dressed.base, { a_dressed.piece.position[0], a_dressed.piece.position[1], a_dressed.piece.position[2] });
			RemakeRack(a_id, a_dressed);
			if (SayRackGear()) {
				REX::INFO("WorkshopSync: copy {:08X}, a friend's armor rack, unloaded dressed: its record dropped, made again when its cell loads", a_id);
			}
		}

		// Everything out of a copy. True when nothing we put on it is left.
		bool EmptyRack(std::uint32_t a_id)
		{
			const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) };
			const auto                             copy = racksDressed.Find(a_id);
			if (!ref || !copy) {
				return false;
			}
			const RackWork ours;
			EmptyNow(*ref);
			return ref->inventoryList && !InventoryStacks::FindStack(ref.get(), [&](RE::TESBoundObject* a_object, RE::ExtraDataList*) {
				return std::ranges::contains(copy->given, a_object->GetFormID(), &RackGearShare::Given::item);
			});
		}

		// One taken away there and then, and made again.
		void TakeOutRack(std::uint32_t a_id, const RackGearShare::Dressed::Copy& a_dressed)
		{
			if (const RE::NiPointer<RE::TESObjectREFR> ref{ SaveGuard::LookUp<RE::TESObjectREFR>(a_id) }) {
				Delete(ref.get(), "a friend's armor rack, made again");
			}
			RemakeRack(a_id, a_dressed);
			REX::INFO("WorkshopSync: copy {:08X}, a friend's armor rack, taken away with its armor and made again", a_id);
		}

		// One of our copies of friends' racks: dressed, emptied or made again as its builder's game says and as it stands. True
		// when it was dressed. a_mayDress: none was yet in this look (item work is spread).
		bool DressRackCopy(const Key& a_key, const Copy& a_copy, RE::Actor& a_actor, bool a_shut, bool a_mayDress, Clock::time_point a_now)
		{
			auto on = racksDressed.Find(a_copy.id);
			if (on) {
				if (auto piece = RackPieceOf(a_key, a_copy)) {
					on->piece = std::move(*piece);  // our friend may have moved it
				}
			}
			RackGearShare::Now now{ .handle = a_actor.GetHandle().get_handle(), .alive = !a_actor.IsDead(false), .shut = a_shut, .ready = a_mayDress };
			if (on && !on->given.empty()) {
				const auto worn = Equipment::Read(&a_actor);
				now.wears = std::ranges::all_of(on->given, [&](const RackGearShare::Given& a_given) { return a_given.count > 0 && std::ranges::binary_search(worn, a_given.item); });
			}
			const auto want = racksHeard.Of(a_key);
			switch (racksDressed.Next(a_copy.id, now, want, a_now)) {
			case RackGearShare::Step::kNone:
				return false;
			case RackGearShare::Step::kEmpty:
				if (EmptyRack(a_copy.id)) {
					racksDressed.Emptied(a_copy.id);
					return false;
				}
				[[fallthrough]];  // the game won't empty it: it goes
			case RackGearShare::Step::kRemake:
			{
				const auto dressed = *racksDressed.Find(a_copy.id);
				racksDressed.Forget(a_copy.id);
				TakeOutRack(a_copy.id, dressed);
				return false;
			}
			case RackGearShare::Step::kDress:
				break;
			}
			auto       piece = RackPieceOf(a_key, a_copy);
			const auto base = a_actor.GetObjectReference();
			if (!piece || !base || IsWorkshopObject(&a_actor) || !Equipment::MayChange(&a_actor, OwnGear::Change::kDressRack) || !Equipment::ReadyForItems(&a_actor, "a friend's armor rack")) {
				return false;
			}
			const RackWork                   ours;
			const WorldSync::OwnContainerWork ourWork;
			EmptyNow(a_actor);
			const auto as = *want;
			auto&      dressed = racksDressed.Begin(a_copy.id, a_key, now.handle, base->GetFormID(), as, a_now);
			dressed.piece = std::move(*piece);
			const auto worn = Equipment::DressRack(&a_actor, as, dressed.given);
			++rackGearDressed;
			if (SayRackGear()) {
				REX::INFO("WorkshopSync: copy {:08X}, player {}'s armor rack {:08X}, dressed: {} of {} things on ({} given)", a_copy.id, a_key.first, a_key.second, worn, as.items.size(),
					dressed.given.size());
			}
			return true;
		}

		// What our own racks wear, for our friends.
		void TellRacks(Clock::time_point a_now)
		{
			if (!rackReporter.Due(a_now)) {
				return;
			}
			++rackLooks;
			std::vector<RackGearShare::Entry> racks;
			for (const auto bench : NotedBenches()) {
				const auto children = bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr;
				if (!children) {
					continue;
				}
				for (const auto& child : children->linkedChildren) {
					const auto ref = child.REFR.get();
					const auto actor = ref && child.keyword && child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD ? ref->As<RE::Actor>() : nullptr;
					if (!actor || !IsRackBase(actor->GetObjectReference()) || !OwnPiece(*actor, false, true)) {
						continue;
					}
					if (auto rack = Equipment::ReadRack(actor)) {
						racks.push_back(std::move(*rack));
					}
				}
			}
			racksRead = racks.size();
			const auto gone = [](std::uint32_t a_ref) {
				const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(a_ref);
				return ref && (ref->IsDeleted() || !IsRackBase(ref->GetObjectReference()) || IsCopy(ref));
			};
			for (auto& chunk : RackGearShare::Chunks(rackReporter.Look(racks, gone, a_now))) {
				const auto count = chunk.size();
				std::scoped_lock l{ outLock };
				if (outgoing.Push({ Protocol::Encode(Protocol::RackGears{ 0, std::move(chunk) }, Protocol::MessageType::kReportRackGear), 0 })) {
					rackGearSent += static_cast<std::uint32_t>(count);
				} else {
					rackReporter.SendAll();  // the line is full: said again at the next look
				}
			}
		}

		// For the dev channel: what TellRacks asks of one of our racks, answered one by one, so a rack that is never told says why.
		std::string DescribeOwnRack(RE::Actor& a_rack)
		{
			const auto id = a_rack.GetFormID();
			const auto bench = BenchOf(a_rack);
			bool       listed = false;
			if (const auto children = bench && bench->extraList ? bench->extraList->GetByType<RE::ExtraLinkedRefChildren>() : nullptr) {
				listed = std::ranges::any_of(children->linkedChildren, [&](const auto& a_child) {
					return a_child.keyword && a_child.keyword->GetFormID() == WORKSHOP_ITEM_KEYWORD && a_child.REFR.get().get() == &a_rack;
				});
			}
			const auto  read = Equipment::ReadRack(&a_rack);
			std::string worn;
			for (const auto item : read ? read->items : std::vector<std::uint32_t>{}) {
				worn += std::format("{}{:08X}", worn.empty() ? "" : ",", item);
			}
			return std::format("{:08X} rack={} copy={} own={} bench={:08X} benchLooked={} benchData={} listed={} items={} worn={} told={} looks={} racksRead={} racksTold={}", id, IsRackBase(a_rack.GetObjectReference()) ? 1 : 0,
				IsCopy(&a_rack) ? 1 : 0, OwnPiece(a_rack, false, true) ? 1 : 0, bench ? bench->GetFormID() : 0, bench && powerBenches.contains(bench->GetFormID()) ? 1 : 0, WorkshopDataOf(bench) ? 1 : 0, listed ? 1 : 0,
				a_rack.inventoryList ? 1 : 0, worn.empty() ? "-" : worn, rackReporter.Has(id) ? 1 : 0, rackLooks, racksRead, rackReporter.Size());
		}

		// The session ends, or its building goes: every copy is bare before it goes.
		void UndressRacks()
		{
			SettleRackMoves();
			racksDressed.BeforeSave(RackThere, DropRackRecord, EmptyRack, TakeOutRack, Clock::now());
			racksDressed.SaveDone();
			ForgetRackMoves();
		}

		// Held as the rack's own script holds it (still, no target, its head too), its activation blocked with no event sent for
		// a press, and what its base came with taken out. Main thread.
		void HoldRack(RE::Actor& a_copy)
		{
			++racksHeld;
			{
				const RackWork ours;
				EmptyNow(a_copy);
			}
			racksDressed.Forget(a_copy.GetFormID());  // bare now: dressed again as a new one is
			const bool shut = Papyrus::CallMethod(&a_copy, "ObjectReference", "BlockActivation", true, true, true);
			const bool still = Papyrus::CallMethod(&a_copy, "Actor", "SetRestrained", true, true);
			const bool ghost = Papyrus::CallMethod(&a_copy, "Actor", "SetGhost", true, true);
			const bool head = Papyrus::CallMethod(&a_copy, "Actor", "SetHeadTracking", true, false);
			REX::INFO("WorkshopSync: copy {:08X}, a friend's armor rack, held still and shut (asked: blocked={} restrained={} ghost={} head={})", a_copy.GetFormID(), shut, still, ghost, head);
		}

		void RackFrame(Clock::time_point a_now)
		{
			if (a_now < nextRackLook) {
				return;
			}
			nextRackLook = a_now + RACK_LOOK_EVERY;
			TellRacks(a_now);
			SettleRackMoves();
			racksDressed.Gone(RackThere, DropRackRecord);
			std::unordered_set<std::uint32_t> racks;
			std::vector<std::pair<Key, Copy>> standing;  // (dressing one may take it off the list)
			for (const auto& [key, copy] : copies) {
				if (!IsRackBase(RE::TESForm::GetFormByID(copy.base))) {
					continue;
				}
				racks.insert(copy.id);
				standing.emplace_back(key, copy);
			}
			bool dressed = false;
			for (const auto& [key, copy] : standing) {
				const auto ref = Live(copy);
				const auto actor = ref ? ref->As<RE::Actor>() : nullptr;
				if (!actor || actor->IsDeleted() || actor->IsDisabled()) {
					continue;
				}
				const bool shut = ActivationBlocked(actor);
				if (rackHolds.Due(copy.id, { .handle = actor->GetHandle().get_handle(), .drawn = actor->Get3D() != nullptr, .shut = shut }, a_now)) {
					HoldRack(*actor);
					if (rackHolds.LastTry(copy.id)) {
						REX::WARN("WorkshopSync: copy {:08X}, a friend's armor rack, never reads as shut; a press on it still sends its script nothing", copy.id);
					}
					continue;
				}
				dressed |= DressRackCopy(key, copy, *actor, shut, !dressed, a_now);
			}
			rackHolds.Keep([&](std::uint32_t a_id) { return racks.contains(a_id); });
			WatchRacks(std::move(racks));  // last: it takes the list
		}

		// For the dev channel's line (Describe).
		std::string DescribeRacks()
		{
			return std::format(" armorRacks(copies={} held={} pressesKept={} own={} sent={} heard={} refused={} dressed={} dressings={} takenBack={} unsure={} returned={} remade={})", rackHolds.Size(), racksHeld,
				   rackPressesKept.load(), rackReporter.Size(), rackGearSent, racksHeard.Size(), rackGearRefused, racksDressed.Size(), rackGearDressed, rackGearBack, rackGearUnsure,
				   rackGearReturned, racksRemade);
		}
	}

	void ApplyRackGear(const Protocol::RackGears& a_gear, std::uint32_t a_us)
	{
		for (const auto& entry : a_gear.entries) {
			const auto copy = copies.find({ a_gear.playerId, entry.refId });
			const auto ref = SaveGuard::LookUp<RE::TESObjectREFR>(entry.refId);
			const bool ourRack = rackReporter.Has(entry.refId) || (ref && !IsCopy(ref) && ref->As<RE::Actor>() && IsWorkshopObject(ref));
			const auto heard = racksHeard.Set(a_us, a_gear.playerId, entry, ourRack, copy != copies.end() && IsRackBase(RE::TESForm::GetFormByID(copy->second.base)));
			if (heard == RackGearShare::Hear::kOurs && rackGearRefused++ < 8) {
				REX::WARN("WorkshopSync: player {} says what armor rack {:08X} wears, which is one this game built (or our own number): not taken", a_gear.playerId, entry.refId);
			}
		}
	}

	bool OnRackMoved(std::uint32_t a_from, std::uint32_t a_to, std::uint32_t a_item, std::int32_t a_count, std::uint32_t a_ref)
	{
		if (rackWork > 0) {
			return true;
		}
		if (racksWatched.load() == 0) {
			return false;
		}
		std::scoped_lock l{ rackMovesLock };
		return rackMoves.Note(a_from, a_to, a_item, a_count, a_ref);
	}

	void BeforeSaveRacks()
	{
		SettleRackMoves();
		const auto saved = racksDressed.BeforeSave(RackThere, DropRackRecord, EmptyRack, TakeOutRack, Clock::now());
		if (saved.emptied + saved.takenOut + saved.dropped > 0) {
			REX::INFO("WorkshopSync: the save holds no friend's armor rack dressed: {} emptied, {} taken away, {} unloaded ones' records dropped", saved.emptied, saved.takenOut, saved.dropped);
		}
	}

	bool IsFriendsRack(RE::Actor& a_actor) { return IsRackCopy(a_actor); }

	std::string DescribeRack(RE::TESObjectREFR* a_ref)
	{
		MainThread::Assert("WorkshopSync::DescribeRack");
		const auto rack = a_ref ? a_ref->As<RE::Actor>() : nullptr;
		return rack ? DescribeOwnRack(*rack) : "error: usage: wsracks <refHex>, an armor rack";
	}
}
