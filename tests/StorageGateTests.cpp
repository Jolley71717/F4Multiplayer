// Whether our player's move at a shared container runs, and which weapon or armor it took (src/game/StorageGate.h).

#include "Test.h"

#include "Protocol.h"
#include "game/GearStacks.h"
#include "game/GiftBook.h"
#include "game/StorageGate.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace
{
	using GiftBook::Stack;
	using StorageGate::Answer;
	using StorageGate::Containers;
	using StorageGate::Judge;
	using StorageGate::Note;
	using StorageGate::Settle;
	using StorageGate::Told;

	constexpr std::uint32_t CHEST = 0x0001'0A00;
	constexpr std::uint32_t LOCKER = 0x0001'0A01;
	constexpr std::uint32_t RIFLE = 0x0000'463F;
	constexpr std::uint32_t PISTOL = 0x0000'4822;
	constexpr std::uint32_t AMMO = 0x0001'F276;
	constexpr std::uint32_t SCOPE = 0x0001'0001;

	Stack Gun(std::uint32_t a_base, std::int32_t a_count, std::vector<Protocol::ItemMod> a_mods = {})
	{
		return { .base = a_base, .count = a_count, .mods = std::move(a_mods), .health = 0.8f, .name = {} };
	}

	Protocol::StorageAccessRight Right(std::uint32_t a_container, bool a_may)
	{
		Protocol::StorageAccessRight right{};
		right.container = a_container;
		right.mayUse = a_may;
		return right;
	}

	Note Of(std::vector<Stack> a_before, std::vector<Stack> a_after, std::vector<Note::Event> a_events)
	{
		return { .container = CHEST, .before = std::move(a_before), .after = std::move(a_after), .events = std::move(a_events) };
	}
}

TEST("storage gate: every case of sharing, a rule, the pile and gear")
{
	for (const bool shut : { false, true }) {
		for (const bool gear : { false, true }) {
			for (const bool kept : { false, true }) {
				CHECK(Judge({ .sharing = false, .shut = shut, .gear = gear, .kept = kept }) == Answer::kRun);
				const auto on = Judge({ .sharing = true, .shut = shut, .gear = gear, .kept = kept });
				CHECK(on == (shut ? Answer::kRefuse : gear && kept ? Answer::kRunNoted : Answer::kRun));
			}
		}
	}
}

TEST("storage gate: a container is shut from the server's word until it takes it back")
{
	Containers containers;
	CHECK(Judge(containers.Of(CHEST, true, false)) == Answer::kRun);  // never spoken of: everyone's
	containers.Take(Right(CHEST, false));
	CHECK(Judge(containers.Of(CHEST, true, false)) == Answer::kRefuse);
	CHECK(Judge(containers.Of(LOCKER, true, false)) == Answer::kRun);
	CHECK(Judge(containers.Of(CHEST, false, false)) == Answer::kRun);  // sharing off: its rule does nothing
	containers.Take(Right(LOCKER, true));  // a rule that lets our player in
	CHECK(Judge(containers.Of(LOCKER, true, false)) == Answer::kRun);
	containers.Take(Right(CHEST, true));
	CHECK(Judge(containers.Of(CHEST, true, false)) == Answer::kRun);
}

TEST("storage gate: what a session keeps goes with it, and its rules outlast a new owner table")
{
	Containers containers;
	containers.Keep(LOCKER, true);
	CHECK(Judge(containers.Of(LOCKER, true, true)) == Answer::kRunNoted);
	CHECK(Judge(containers.Of(LOCKER, true, false)) == Answer::kRun);
	CHECK(Judge(containers.Of(CHEST, true, true)) == Answer::kRun);  // none of the pile's
	containers.Keep(LOCKER, false);
	CHECK(Judge(containers.Of(LOCKER, true, true)) == Answer::kRun);

	containers.Keep(LOCKER, true);
	containers.Take(Right(CHEST, false));
	containers.ForgetKept();
	CHECK(Judge(containers.Of(LOCKER, true, true)) == Answer::kRun);
	CHECK(Judge(containers.Of(CHEST, true, true)) == Answer::kRefuse);
	containers.Keep(LOCKER, true);
	containers.Clear();
	CHECK(Judge(containers.Of(CHEST, true, true)) == Answer::kRun);
	CHECK(Judge(containers.Of(LOCKER, true, true)) == Answer::kRun);
}

TEST("storage gate: take all stops at the item refused, and the rest stays")
{
	Containers containers;
	int        inside = 4;
	int        taken = 0;
	while (inside > 0) {  // as the menu's loop: a move that answers 0 ends it
		if (taken == 2) {
			containers.Take(Right(CHEST, false));  // its owner shuts it meanwhile
		}
		if (Judge(containers.Of(CHEST, true, false)) == Answer::kRefuse) {
			break;
		}
		--inside;
		++taken;
	}
	CHECK(taken == 2);
	CHECK(inside == 2);
}

TEST("storage gate: the player is told once for each container they try, and again after a while")
{
	const Told::Clock::time_point start{ std::chrono::hours{ 1 } };
	Told                          told;
	CHECK(told.Tell(CHEST, start));
	CHECK(!told.Tell(CHEST, start + std::chrono::seconds{ 4 }));
	CHECK(told.Tell(CHEST, start + std::chrono::seconds{ 5 }));
	CHECK(!told.Tell(CHEST, start + std::chrono::seconds{ 9 }));  // counted from when they were last told
	CHECK(told.Tell(LOCKER, start + std::chrono::seconds{ 5 }));
	CHECK(told.Tell(CHEST, start + std::chrono::seconds{ 6 }));
}

TEST("storage gate: a move settles as the one class that left or came")
{
	const auto scoped = Gun(RIFLE, 1, { { SCOPE, 0, 1 } });
	const auto out = Settle(Of({ Gun(RIFLE, 2), scoped, Gun(PISTOL, 1) }, { Gun(RIFLE, 2), Gun(PISTOL, 1) }, { { RIFLE, -1 }, { AMMO, -30 } }));
	REQUIRE(out && out->size() == 1);  // the pistol didn't move, and ammo is no gear
	CHECK(out->front().base == RIFLE);
	CHECK(out->front().count == -1);
	REQUIRE(out->front().One() != nullptr);
	CHECK(out->front().One()->count == -1);
	CHECK(out->front().One()->entry == GearStacks::EntryOf(scoped));

	const auto in = Settle(Of({}, { Gun(PISTOL, 2) }, { { PISTOL, 1 }, { PISTOL, 1 } }));
	REQUIRE(in && in->size() == 1);
	CHECK(in->front().count == 2);
	REQUIRE(in->front().One() != nullptr);
	CHECK(in->front().One()->count == 2);
}

TEST("storage gate: stacks and events that disagree leave a move unknown")
{
	// The event says one, the stacks two; an event with no change; a change with no event.
	for (const auto& note : { Of({ Gun(RIFLE, 2) }, {}, { { RIFLE, -1 } }), Of({ Gun(RIFLE, 2) }, { Gun(RIFLE, 2) }, { { RIFLE, -1 } }), Of({ Gun(RIFLE, 2) }, { Gun(RIFLE, 1) }, {}) }) {
		const auto settled = Settle(note);
		REQUIRE(settled && settled->size() == 1);
		CHECK(!settled->front().moved.agrees);
		CHECK(settled->front().One() == nullptr);
	}
}

TEST("storage gate: a gun the session may not have, or two classes at once, is no one class")
{
	auto quest = Gun(RIFLE, 1);
	quest.quest = true;
	const auto kept = Settle(Of({ quest }, {}, { { RIFLE, -1 } }));
	REQUIRE(kept && kept->size() == 1);
	CHECK(kept->front().moved.agrees);
	CHECK(kept->front().One() == nullptr);

	const auto two = Settle(Of({ Gun(RIFLE, 1), Gun(RIFLE, 1, { { SCOPE, 0, 1 } }) }, {}, { { RIFLE, -2 } }));
	REQUIRE(two && two->size() == 1);
	CHECK(two->front().moved.agrees);
	CHECK(two->front().One() == nullptr);
}

TEST("storage gate: a container that couldn't be read says nothing of the move")
{
	auto note = Of({ Gun(RIFLE, 1) }, {}, { { RIFLE, -1 } });
	note.after = std::nullopt;
	CHECK(!Settle(note));
	note = Of({ Gun(RIFLE, 1) }, {}, { { RIFLE, -1 } });
	note.before = std::nullopt;
	CHECK(!Settle(note));
}
