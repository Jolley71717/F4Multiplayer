// A friend's map marker put on our map with the console's showmap, which runs a moment later (src/game/MapFlags.h): the
// flags it will leave are counted until the marker reads them, so a poll in between never takes them for our discovery.

#include "Test.h"

#include "game/MapFlags.h"

#include <cstdint>
#include <optional>

namespace
{
	using MapFlags::CAN_TRAVEL;
	using MapFlags::VISIBLE;

	// MapShare's poll of one marker: what it reports as ours, and the flags it remembers. a_landing is cleared once landed.
	std::uint8_t PollOnce(std::uint8_t a_read, std::optional<std::uint8_t>& a_landing, std::uint8_t& a_last)
	{
		const auto counted = MapFlags::Count(a_read, a_landing);
		if (a_landing && counted.landed) {
			a_landing.reset();
		}
		const auto gained = MapFlags::Gained(counted.flags, a_last);
		a_last = counted.flags;
		return gained;
	}
}

TEST("map flags: showmap leaves a marker visible, and discovered when asked")
{
	CHECK(MapFlags::AfterShowMap(0, false) == VISIBLE);
	CHECK(MapFlags::AfterShowMap(0, true) == (VISIBLE | CAN_TRAVEL));
	CHECK(MapFlags::AfterShowMap(VISIBLE, true) == (VISIBLE | CAN_TRAVEL));
	CHECK(MapFlags::AfterShowMap(CAN_TRAVEL, false) == (VISIBLE | CAN_TRAVEL));  // what it had stays
}

TEST("map flags: a friend's marker polled before its showmap lands is not our discovery, nor after it lands")
{
	std::uint8_t                last = 0;
	const auto                  expected = MapFlags::AfterShowMap(0, true);
	std::optional<std::uint8_t> landing = expected;
	last = expected;  // MapShare::ApplyNow writes it down as known
	// The poll in the same frame reads the old flags: the command has not run yet.
	CHECK(PollOnce(0, landing, last) == 0);
	CHECK(landing.has_value());
	CHECK(last == expected);
	// It has run: the marker reads what it set, and nothing is gained.
	CHECK(PollOnce(VISIBLE | CAN_TRAVEL, landing, last) == 0);
	CHECK(!landing.has_value());
	CHECK(last == (VISIBLE | CAN_TRAVEL));
}

TEST("map flags: before, the old flags read in the same frame were remembered, and the landing was reported as ours")
{
	// What the poll did without the expected flags: it remembered the old flags, then took the command's as gained.
	std::uint8_t                last = 0;
	std::optional<std::uint8_t> none;
	CHECK(PollOnce(0, none, last) == 0);
	CHECK(PollOnce(VISIBLE | CAN_TRAVEL, none, last) == (VISIBLE | CAN_TRAVEL));  // the echo this fixes
}

TEST("map flags: our own discovery while a friend's visible-only showmap is on its way is still ours")
{
	std::uint8_t                last = 0;
	const auto                  expected = MapFlags::AfterShowMap(0, false);
	std::optional<std::uint8_t> landing = expected;
	last = expected;
	CHECK(PollOnce(VISIBLE | CAN_TRAVEL, landing, last) == CAN_TRAVEL);  // we found it ourselves: reported
	CHECK(!landing.has_value());
}

TEST("map flags: with nothing on its way a poll counts what it reads")
{
	const auto counted = MapFlags::Count(VISIBLE, std::nullopt);
	CHECK(counted.flags == VISIBLE);
	CHECK(counted.landed);
	CHECK(MapFlags::Gained(VISIBLE | CAN_TRAVEL, VISIBLE) == CAN_TRAVEL);
	CHECK(MapFlags::Gained(VISIBLE, VISIBLE | CAN_TRAVEL) == 0);
}
