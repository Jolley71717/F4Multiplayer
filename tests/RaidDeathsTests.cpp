// Who died in our own player's raids, kept with their save (src/game/RaidDeaths.h), and what the session makes of it later.

#include "Test.h"

#include "RaidBook.h"

#include "game/RaidDeaths.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using RaidDeaths::LINGER;
	using RaidDeaths::Record;
	using RaidDeaths::Seen;

	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t ANNA = 0x00010001;
	constexpr std::uint32_t BORIS = 0x00010002;
	constexpr std::uint32_t CLEO = 0x00010003;
	constexpr std::uint32_t MODS = 0x05000004;
	constexpr std::uint32_t RECRUIT = 0xFF000804;
	constexpr std::uint32_t HOST = 1;
	constexpr std::uint32_t BOB = 2;

	const RaidDeaths::Clock::time_point T0 = RaidDeaths::Clock::time_point{} + 1h;
	const auto                          SAME = [](std::uint32_t a_id) { return std::optional{ a_id }; };

	// The save written and loaded.
	Record Reloaded(const Record& a_record)
	{
		Record out;
		if (const auto bytes = a_record.Save(); !bytes.empty()) {
			CHECK(bytes.size() <= RaidDeaths::MAX_LENGTH);
			CHECK(out.Load(bytes, SAME));
		}
		return out;
	}
}

TEST("raid deaths: a settler who dies in our raid is written down, and nobody else")
{
	Record record;
	CHECK(!record.Died(ANNA));
	record.Look({ { BENCH, { ANNA, BORIS, RECRUIT } } }, T0);
	CHECK(record.Died(ANNA));
	CHECK(record.Has(ANNA));
	CHECK(record.Died(ANNA));  // its second event
	CHECK(!record.Died(CLEO));
	CHECK(!record.Died(RECRUIT));  // made at run time: no other save has it
	CHECK(!record.Has(BORIS));
	CHECK((record.Told() == std::vector<Protocol::SettlementRaid>{ { .bench = BENCH, .settlers = { ANNA, BORIS } } }));  // (the dead one is on it: no word of its own)
}

TEST("raid deaths: the raid knows its settlers though the dead are linked to nothing, and a while after it is over")
{
	Record record;
	record.Look({ { BENCH, { ANNA, BORIS } } }, T0);
	record.Look({ { BENCH, { BORIS } } }, T0 + 1s);
	CHECK(record.Died(ANNA));
	record.Look({}, T0 + 2s);
	CHECK(record.Told().size() == 1);  // its last deaths may be on their way
	record.Look({}, T0 + 2s + LINGER - 1ms);
	CHECK(record.Died(BORIS));
	record.Look({}, T0 + 2s + LINGER);
	CHECK((record.Told() == std::vector<Protocol::SettlementRaid>{ { .bench = BENCH, .settlers = { ANNA, BORIS }, .over = true } }));
	CHECK(record.Has(ANNA));
	CHECK(record.Has(BORIS));

	Record late;
	late.Look({ { BENCH, { CLEO } } }, T0);
	late.Look({}, T0 + 1s);
	late.Look({}, T0 + 1s + LINGER);
	CHECK(!late.Died(CLEO));  // the settlement's life after the raid
}

TEST("raid deaths: fought with the link down, the dead a raider brings back kill nobody else's settlers")
{
	Record record;
	record.Look({ { BENCH, { ANNA, BORIS } } }, T0);
	CHECK(record.Died(ANNA));
	CHECK(record.Died(BORIS));
	record.Look({}, T0 + 1s);
	record.Look({}, T0 + 1h);

	// Saved, loaded and back in a session whose server knows of no raid.
	const auto     later = Reloaded(record);
	RaidBook::Book book;
	// A mark ahead of the lists counts for nothing; the lists are told first, and are no news to anybody else.
	CHECK(!book.Die(ANNA, HOST));
	CHECK(!book.Report(HOST, later.Told()));
	CHECK(book.Raids().empty());
	CHECK(!book.Die(CLEO, HOST));  // on none of them
	CHECK(!book.Die(ANNA, BOB));   // not Bob's raid
	for (const auto one : { ANNA, BORIS }) {
		REQUIRE(later.Has(one));
		const auto death = book.Die(one, later.Has(one) ? HOST : 0);
		REQUIRE(death.has_value());
		CHECK(RaidBook::RealFor(death->raiders, HOST));
		CHECK(!RaidBook::Kills(death->raiders, book.Raids(), one, BOB));
	}
}

TEST("raid deaths: a save from before the raid knows none of it, and one from the middle goes on with it")
{
	Record record;
	const auto before = Reloaded(record);
	record.Look({ { BENCH, { ANNA, BORIS } } }, T0);
	record.Died(ANNA);
	auto middle = Reloaded(record);
	CHECK(!before.Has(ANNA));
	CHECK(before.Save().empty());
	CHECK(middle.Has(ANNA));
	middle.Look({ { BENCH, {} } }, T0);  // Boris fell as the save was made: linked to nothing now
	CHECK(middle.Died(BORIS));

	auto ended = Reloaded(record);
	ended.Look({}, T0 + 1h);  // loaded much later: the wait starts at the first look
	CHECK(ended.Died(BORIS));
}

TEST("raid deaths: a settler alive again in our world is off the record")
{
	Record record;
	record.Look({ { BENCH, { ANNA } } }, T0);
	record.Died(ANNA);
	record.Look({}, T0 + 1s);
	record.Look({}, T0 + 1h);
	record.Alive(ANNA);
	CHECK(!record.Has(ANNA));
	CHECK(!record.Died(ANNA));
}

TEST("raid deaths: a record's ids follow the load order, and one that isn't whole is not read")
{
	Record record;
	record.Look({ { BENCH, { ANNA, MODS } } }, T0);
	record.Died(ANNA);
	record.Died(MODS);
	const auto bytes = record.Save();

	Record moved;
	CHECK(moved.Load(bytes, [](std::uint32_t a_id) { return (a_id >> 24) == 5 ? std::optional{ 0x07000000 | (a_id & 0xFFFFFF) } : std::optional{ a_id }; }));
	CHECK(moved.Has(0x07000004));
	CHECK(!moved.Has(MODS));
	Record gone;
	CHECK(gone.Load(bytes, [](std::uint32_t a_id) { return (a_id >> 24) == 5 ? std::nullopt : std::optional{ a_id }; }));
	CHECK(gone.Has(ANNA));
	CHECK(gone.Size() == 1);

	for (std::size_t length = 0; length < bytes.size(); ++length) {
		Record cut;
		CHECK(!cut.Load(std::span{ bytes }.first(length), SAME));
		CHECK(cut.Size() == 0);
	}
	auto longer = bytes;
	longer.push_back(0);
	CHECK(!moved.Load(longer, SAME));
	CHECK(moved.Size() == 0);
}

TEST("raid deaths: a full record is no longer than a save's row may be")
{
	Record        record;
	std::uint32_t next = 0x1000;
	for (int round = 0; round < 20; ++round) {
		std::vector<Seen> raids;
		for (std::uint32_t bench = 1; bench <= RaidDeaths::MAX_RAIDS + 1; ++bench) {
			Seen seen{ static_cast<std::uint32_t>(round * 100) + bench, {} };
			for (std::size_t i = 0; i <= RaidDeaths::MAX_SETTLERS; ++i) {
				seen.settlers.push_back(next++);
			}
			raids.push_back(std::move(seen));
		}
		record.Look(raids, T0 + round * 1h);
		for (auto id = next - (RaidDeaths::MAX_RAIDS + 1) * (RaidDeaths::MAX_SETTLERS + 1); id < next; ++id) {
			record.Died(static_cast<std::uint32_t>(id));
		}
		record.Look({}, T0 + round * 1h + 1min);
		record.Look({}, T0 + round * 1h + 2min);
	}
	CHECK(record.Size() == RaidDeaths::MAX_PLACES * RaidDeaths::MAX_SETTLERS);
	CHECK(Protocol::DecodeOwnSettlements(Protocol::Encode(Protocol::OwnSettlements{ .raids = record.Told(), .tellsRaids = true })).has_value());
	record.Look({}, T0 + 1000h);
	const auto size = record.Size();
	CHECK(Reloaded(record).Size() == size);
}
