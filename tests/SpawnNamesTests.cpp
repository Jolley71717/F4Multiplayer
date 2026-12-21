// The dev channel's `copyof <spawnId>` and `spawnof <ref>` (SpawnNames.h): a rig plan names the friend's copy of the
// host's spawn from the spawn id, and the spawn id from either game's reference, without reading the log.

#include "Test.h"

#include "game/SpawnNames.h"

namespace
{
	constexpr std::uint32_t SPAWN = 0xFF000123;
	constexpr std::uint32_t COPY = 0xFF0010E8;  // our copy of it here
	constexpr std::uint32_t OWN = 0xFF001104;   // one our game made and shares

	SpawnNames::Known None(std::uint32_t)
	{
		return {};
	}
}

TEST("spawn names: a reference or spawn id parses as hex, with or without 0x, and nothing else")
{
	CHECK(SpawnNames::ParseId("FF000123") == SPAWN);
	CHECK(SpawnNames::ParseId("0xff000123") == SPAWN);
	CHECK(SpawnNames::ParseId(" ff000123 ") == SPAWN);
	CHECK(SpawnNames::ParseId("1D16AE") == 0x001D16AEu);
	CHECK(!SpawnNames::ParseId(""));
	CHECK(!SpawnNames::ParseId("0x"));
	CHECK(!SpawnNames::ParseId("FF0001234"));  // nine digits
	CHECK(!SpawnNames::ParseId("FF00012G"));
	CHECK(!SpawnNames::ParseId("FF000123 2"));
}

TEST("spawn names: copyof names our reference under a spawn id, ours or a copy, and who runs it")
{
	std::uint32_t asked = 0;
	const auto copy = SpawnNames::CopyOfReply("FF000123", [&](std::uint32_t a_id) {
		asked = a_id;
		return SpawnNames::Known{ .spawn = a_id, .ref = COPY, .own = false, .owner = 1 };
	});
	CHECK(asked == SPAWN);
	CHECK(copy == "ref=FF0010E8 spawn=FF000123 kind=copy owner=1");
	CHECK(SpawnNames::CopyOfReply("ff000123", [](std::uint32_t a_id) { return SpawnNames::Known{ .spawn = a_id, .ref = OWN, .own = true, .owner = 2 }; }) ==
		  "ref=FF001104 spawn=FF000123 kind=own owner=2");
}

TEST("spawn names: copyof refuses what is no spawn id, and says when none is here")
{
	bool asked = false;
	const auto ask = [&](std::uint32_t) {
		asked = true;
		return SpawnNames::Known{};
	};
	CHECK(SpawnNames::CopyOfReply("", ask).starts_with("error: usage: copyof"));
	CHECK(SpawnNames::CopyOfReply("00020A4A", ask).starts_with("error: 00020A4A is no spawn id"));  // a placed NPC: the same id everywhere
	CHECK(SpawnNames::CopyOfReply("FF000000", ask).starts_with("error: FF000000 is no spawn id"));
	CHECK(!asked);
	CHECK(SpawnNames::CopyOfReply("FF000123", None) == "error: no NPC here under spawn FF000123");
}

TEST("spawn names: spawnof names a runtime reference's spawn id and who runs it, and refuses a plugin file's reference")
{
	const auto known = [](std::uint32_t a_ref) { return SpawnNames::Known{ .spawn = SPAWN, .ref = a_ref, .own = a_ref == OWN, .owner = 1 }; };
	CHECK(SpawnNames::SpawnOfReply("FF0010E8", known) == "ref=FF0010E8 spawn=FF000123 kind=copy owner=1");
	CHECK(SpawnNames::SpawnOfReply("0xFF001104", known) == "ref=FF001104 spawn=FF000123 kind=own owner=1");
	CHECK(SpawnNames::SpawnOfReply("00020A4A", known).starts_with("error: 00020A4A is from a plugin file"));
	CHECK(SpawnNames::SpawnOfReply("0", known).starts_with("error: usage: spawnof"));
	CHECK(SpawnNames::SpawnOfReply("zz", known).starts_with("error: usage: spawnof"));
	CHECK(SpawnNames::SpawnOfReply("FF0010E8", None) == "error: FF0010E8 goes by no spawn id here (not shared, or not yet)");
}
