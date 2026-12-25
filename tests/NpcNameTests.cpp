// The name a player gives an NPC (a robot at the robot workbench) in the friends' games: the message, the text's cleaning
// (common/NpcNames.h), what the server takes, keeps and tells a joiner, and when a game says or shows one
// (src/game/NpcNameRules.h).

#include "ServerFixture.h"

#include "NpcNames.h"
#include "game/NpcNameRules.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	constexpr std::uint32_t WORLD = 0x0000003C;
	constexpr std::uint32_t ROBOT = 0x01001EED;      // the robot workbench's NPC (DLCRobot.esm)
	constexpr std::uint32_t BUILT = 0xFF001234;      // a built robot's spawn id
	constexpr std::uint32_t COMPANION = 0x0001CA7D;  // Codsworth, a plugin's reference

	std::vector<std::uint8_t> Built(std::uint32_t a_id = BUILT)
	{
		return Protocol::Encode(Protocol::Spawn{ 0, a_id, ROBOT, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f }, MT::kReportSpawn);
	}

	std::vector<std::uint8_t> Claim(std::uint32_t a_ref, Protocol::ClaimReason a_reason = Protocol::ClaimReason::kUnowned)
	{
		return Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, a_reason } });
	}

	std::vector<std::uint8_t> Named(std::uint32_t a_ref, std::string a_name, bool a_changed = false)
	{
		return Protocol::Encode(Protocol::NpcName{ 0, a_ref, a_changed, std::move(a_name) }, MT::kReportNpcName);
	}

	std::vector<Protocol::NpcName> Names(Fixture& a_f, PeerId a_peer)
	{
		return Decoded(Received(a_f, a_peer), MT::kNpcName, [](auto a_data) { return Protocol::DecodeNpcName(a_data); });
	}
}

TEST("protocol: an NPC's name round trip, and what is refused")
{
	for (const auto type : { MT::kReportNpcName, MT::kNpcName }) {
		for (const auto ref : { BUILT, COMPANION }) {
			const Protocol::NpcName msg{ 7, ref, true, "Rusty" };
			const auto              packet = Protocol::Encode(msg, type);
			CHECK(packet[0] == Type(type));
			const auto back = Protocol::DecodeNpcName(packet);
			REQUIRE(back);
			CHECK(*back == msg);
		}
	}
	const auto cleared = Protocol::DecodeNpcName(Protocol::Encode(Protocol::NpcName{ 7, BUILT, false, "" }, MT::kNpcName));
	REQUIRE(cleared);
	CHECK(cleared->name.empty());
	// No NPC: the player, the runtime range's first id, none.
	for (const auto ref : { Protocol::PLAYER_REF_ID, 0xFF000000u, 0u }) {
		CHECK(!Protocol::DecodeNpcName(Protocol::Encode(Protocol::NpcName{ 7, ref, false, "Rusty" }, MT::kNpcName)));
	}
	const auto whole = Protocol::Encode(Protocol::NpcName{ 7, BUILT, false, "Rusty" }, MT::kNpcName);
	for (std::size_t size = 1; size < whole.size(); ++size) {
		CHECK(!Protocol::DecodeNpcName(std::span{ whole }.first(size)));
	}
	auto longer = whole;
	longer.push_back(0);
	CHECK(!Protocol::DecodeNpcName(longer));
	auto flag = whole;
	flag[9] = 2;  // after the type and two ids
	CHECK(!Protocol::DecodeNpcName(flag));
	// Longer than a name may be: written by hand, as Encode cuts it.
	Protocol::Writer w{ MT::kReportNpcName };
	w.U32(0);
	w.U32(BUILT);
	w.U8(0);
	w.Str(std::string(Protocol::MAX_NPC_NAME_LENGTH + 1, 'a'), 255);
	CHECK(!Protocol::DecodeNpcName(w.Data()));
}

TEST("npc names: another player's text is cleaned of what the game would read as more than a name")
{
	using NpcNames::Clean;
	CHECK(Clean("Rusty") == "Rusty");
	CHECK(Clean("Mr. O'Bot #7 (100%) R&D") == "Mr. O'Bot #7 (100%) R&D");
	CHECK(Clean("\xC3\x89milie") == "\xC3\x89milie");
	CHECK(Clean("  Rusty  ") == "Rusty");
	CHECK(Clean("").empty());
	CHECK(Clean("$$ <>").empty());
	CHECK(Clean("$SETTINGS") == "SETTINGS");  // a translation key
	CHECK(Clean("100% Bolt") == "100 Bolt");  // never part of a format
	CHECK(Clean("%s%n%1$d") == "sn1d");
	CHECK(Clean("%%").empty());
	CHECK(Clean("a\nb\x01").find_first_of("\n\x01") == std::string::npos);
	for (const std::string_view text : { "<font size='90'>Big</font>", "<Alias=Player>", "<img src='img://x'>", "&lt;b&gt;", "&amp;lt;", "&$lt;", "&<lt;", "\xFF\xFEx", "\xE2\x80\xAEtxt",
			 "\xC2\x85x", "\xE2\x80\xA8x" }) {
		const auto clean = Clean(text);
		CHECK(clean.find_first_of("<>$") == std::string::npos);
		CHECK(clean.find('&') == std::string::npos);
		CHECK(Name::ValidUtf8(clean));
		CHECK(Clean(clean) == clean);  // what the server cleaned, a game reads back the same
	}
	// Characters nothing is drawn for, or that turn the text around, and a name of spaces alone.
	CHECK(Clean("Ru\xC2\xADsty\xD8\x9C") == "Rusty");
	for (const std::string_view blank : { "\xE3\x85\xA4", "\xE1\x85\x9F\xE1\x85\xA0", "\xEF\xBE\xA0", "\xC2\xA0", "\xE3\x80\x80 \xE2\x80\x83", "\xF3\xA0\x81\x81", "\xE1\xA0\x8E",
			 "\xE2\xA0\x80" }) {
		CHECK(Clean(blank).empty());
	}
	CHECK(Clean("\xE3\x83\xAD\xE3\x83\x9C\xE3\x80\x80\xE4\xB8\x80") == "\xE3\x83\xAD\xE3\x83\x9C\xE3\x80\x80\xE4\xB8\x80");  // a wide space between words stays
	// Cut at whole characters, by their count and by their bytes.
	CHECK(Clean(std::string(200, 'a')) == std::string(NpcNames::MAX_CHARACTERS, 'a'));
	std::string faces;
	for (int i = 0; i < 60; ++i) {
		faces += "\xF0\x9F\x98\x80";
	}
	CHECK(Clean(faces).size() == Protocol::MAX_NPC_NAME_LENGTH);
	CHECK(Name::ValidUtf8(Clean(faces)));
	const auto spaced = Clean(std::string(NpcNames::MAX_CHARACTERS - 1, 'a') + " b");
	CHECK(Clean(spaced) == spaced);
}

TEST("npc names: a built robot's name, its new name and its end reach the friend, with whose game said it")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Built());
	Clear(f, { 1, 2 });

	f.fake->Deliver(1, Named(BUILT, "Rusty"));
	auto told = Names(f, 2);
	REQUIRE(told.size() == 1u);
	CHECK((told[0] == Protocol::NpcName{ alice, BUILT, false, "Rusty" }));
	CHECK(Names(f, 1).empty());  // not back to the one who said it

	f.fake->Deliver(1, Named(BUILT, "Rusty"));  // the same again
	CHECK(Names(f, 2).empty());

	f.fake->Deliver(1, Named(BUILT, "Bolts", true));
	told = Names(f, 2);
	REQUIRE(told.size() == 1u);
	CHECK((told[0] == Protocol::NpcName{ alice, BUILT, false, "Bolts" }));

	f.fake->Deliver(1, Named(BUILT, "", true));
	told = Names(f, 2);
	REQUIRE(told.size() == 1u);
	CHECK(told[0].name.empty());
	// None is kept for the next to join.
	JoinAs(f, 3, "Carol");
	CHECK(Names(f, 3).empty());
}

TEST("npc names: a friend who joins late is told the name after the robot itself")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	f.fake->Deliver(1, Built());
	f.fake->Deliver(1, Named(BUILT, "Rusty"));
	f.fake->Deliver(1, Named(BUILT, "Bolts", true));
	Clear(f, { 1 });

	JoinAs(f, 2, "Bob");
	const auto packets = Received(f, 2);
	const auto of = [&](MT a_type) { return std::ranges::find_if(packets, [&](const auto& a_packet) { return a_packet[0] == Type(a_type); }); };
	REQUIRE(of(MT::kSpawned) != packets.end());
	REQUIRE(of(MT::kNpcName) != packets.end());
	CHECK(of(MT::kSpawned) < of(MT::kNpcName));
	CHECK(Count(packets, MT::kNpcName) == 1u);
	CHECK((*Protocol::DecodeNpcName(*of(MT::kNpcName)) == Protocol::NpcName{ alice, BUILT, false, "Bolts" }));
}

TEST("npc names: only the game that runs the NPC, or the player whose companion it is, names it")
{
	Fixture    f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Built());
	f.fake->Deliver(1, Claim(COMPANION));
	Clear(f, { 1, 2 });
	f.fake->Deliver(2, Named(BUILT, "Mine", true));
	f.fake->Deliver(2, Named(COMPANION, "Mine", true));
	f.fake->Deliver(2, Named(0x00012345, "Mine", true));  // nobody runs this one
	CHECK(Names(f, 1).empty());
	JoinAs(f, 3, "Carol");
	CHECK(Names(f, 3).empty());

	// Bob's companion, run by Alice's game: his word counts, over hers too.
	f.fake->Deliver(1, Named(COMPANION, "Hers"));
	Clear(f, { 1, 2, 3 });
	f.fake->Deliver(2, Protocol::Encode(Protocol::CompanionReport{ COMPANION, true }));
	f.fake->Deliver(2, Named(COMPANION, "His"));
	const auto told = Names(f, 3);
	REQUIRE(told.size() == 1u);
	CHECK((told[0] == Protocol::NpcName{ bob, COMPANION, false, "His" }));
}

TEST("npc names: an NPC handed to another game keeps its name, and that game is told it")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Claim(COMPANION));
	f.fake->Deliver(1, Named(COMPANION, "Rusty"));
	f.fake->Deliver(1, Protocol::EncodeRelease(std::vector<std::uint32_t>{ COMPANION }));
	Clear(f, { 1 });
	f.fake->Deliver(2, Claim(COMPANION));
	Clear(f, { 1, 2 });

	f.fake->Deliver(2, Named(COMPANION, ""));  // its own copy has none
	CHECK(Names(f, 1).empty());
	auto told = Names(f, 2);
	REQUIRE(told.size() == 1u);
	CHECK((told[0] == Protocol::NpcName{ alice, COMPANION, false, "Rusty" }));

	f.fake->Deliver(2, Named(COMPANION, "Bolts", true));  // named there now
	told = Names(f, 1);
	REQUIRE(told.size() == 1u);
	CHECK((told[0] == Protocol::NpcName{ bob, COMPANION, false, "Bolts" }));
}

TEST("npc names: the server refuses broken text, cleans the rest, and logs no name")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Built());
	Clear(f, { 1, 2 });
	f.fake->Deliver(1, Named(BUILT, "Zebulon\xFF"));
	f.fake->Deliver(1, Named(BUILT, "<$>"));
	CHECK(Names(f, 2).empty());
	CHECK(f.Logged("name for an NPC"));

	f.fake->Deliver(1, Named(BUILT, "<b>$Zebulon</b>&#65;"));
	auto told = Names(f, 2);
	REQUIRE(told.size() == 1u);
	CHECK(told[0].name == NpcNames::Clean("<b>$Zebulon</b>&#65;"));
	CHECK(told[0].name.find_first_of("<>$&") == std::string::npos);
	f.fake->Deliver(1, Named(BUILT, "Zebulon", true));
	told = Names(f, 2);
	REQUIRE(told.size() == 1u);
	CHECK(told[0].name == "Zebulon");
	CHECK(f.Logged("has a name of 7 characters from player"));
	CHECK(!f.Logged("Zebulon"));
}

TEST("npc names: names faster than they are typed are dropped, and taken again after a while")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	f.fake->Deliver(1, Built());
	Clear(f, { 1, 2 });
	f.HoldClock();
	for (int i = 0; i < 40; ++i) {
		f.fake->Deliver(1, Named(BUILT, "Robot " + std::to_string(i), true));
	}
	CHECK(Names(f, 2).size() == 20u);
	CHECK(f.Logged("names for NPCs faster than they are typed"));
	f.Advance(5s);
	f.fake->Deliver(1, Named(BUILT, "Rusty", true));
	const auto told = Names(f, 2);
	REQUIRE(told.size() == 1u);
	CHECK(told[0].name == "Rusty");
}

TEST("npc names: gone with the robot, by its death or as its spawn ends")
{
	for (const bool dies : { true, false }) {
		Fixture f;
		JoinAs(f, 1, "Alice");
		f.fake->Deliver(1, Built());
		f.fake->Deliver(1, Named(BUILT, "Rusty"));
		if (dies) {
			f.fake->Deliver(1, Protocol::Encode(Protocol::ActorDeath{ BUILT, 0, true }, MT::kReportDeath));
		} else {
			f.fake->Deliver(1, Protocol::EncodeRelease(std::vector<std::uint32_t>{ BUILT }));
		}
		Clear(f, { 1 });
		JoinAs(f, 2, "Bob");
		CHECK(Names(f, 2).empty());
	}
}

TEST("npc names: a robot that is gone takes no name any more, from the player whose companion it was either")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	f.fake->Deliver(1, Built());
	f.fake->Deliver(1, Protocol::Encode(Protocol::CompanionReport{ BUILT, true }));
	f.fake->Deliver(1, Named(BUILT, "Rusty"));
	f.fake->Deliver(1, Protocol::EncodeRelease(std::vector<std::uint32_t>{ BUILT }));
	f.fake->Deliver(1, Named(BUILT, "Bolts", true));
	Clear(f, { 1 });
	JoinAs(f, 2, "Bob");
	CHECK(Names(f, 2).empty());
}

TEST("npc names: the session's book is full at its most, and takes no more than changes")
{
	NpcNames::Book book;
	for (std::uint32_t i = 0; i < NpcNames::MAX_NAMES; ++i) {
		REQUIRE(book.Judge(1, false, { 0, 0x1000 + i, false, "Rusty" }) == NpcNames::Verdict::kKept);
	}
	CHECK(book.Judge(1, false, { 0, 0x9000, false, "Rusty" }) == NpcNames::Verdict::kFull);
	CHECK(book.Judge(1, false, { 0, 0x1000, true, "Bolts" }) == NpcNames::Verdict::kKept);
	CHECK(book.Judge(1, false, { 0, 0x1000, true, "" }) == NpcNames::Verdict::kCleared);
	CHECK(book.Judge(1, false, { 0, 0x9000, false, "Rusty" }) == NpcNames::Verdict::kKept);
}

TEST("npc names: a game says a name it sees given, and shows the session's otherwise")
{
	using NpcNameRules::Decide;
	using NpcNameRules::Do;
	const auto         t0 = NpcNameRules::Clock::time_point{} + 1h;
	NpcNameRules::Look look;
	// Our companion: named as it is first seen (after a load), renamed, the name gone.
	CHECK(Decide(look, "Rusty", "", true, t0) == Do::kSay);
	CHECK(Decide(look, "Rusty", "Rusty", true, t0 + 1s) == Do::kNothing);
	CHECK(Decide(look, "Bolts", "Rusty", true, t0 + 2s) == Do::kSayChanged);
	CHECK(Decide(look, "", "Bolts", true, t0 + 3s) == Do::kSayChanged);
	CHECK(Decide(look, "", "", true, t0 + 4s) == Do::kNothing);
	// Said again when the session has another, not at every look.
	NpcNameRules::Look ours;
	CHECK(Decide(ours, "Rusty", "", true, t0) == Do::kSay);
	CHECK(Decide(ours, "Rusty", "Bolts", true, t0 + 1s) == Do::kNothing);
	CHECK(Decide(ours, "Rusty", "Bolts", true, t0 + NpcNameRules::SAY_AGAIN) == Do::kSay);
	// After a server restart or a reload it is said though we take the session to have it.
	NpcNameRules::Look again;
	CHECK(Decide(again, "Rusty", "Rusty", true, t0) == Do::kSay);

	// An NPC handed to us whose own reference has no name takes the session's, and that is no change of our player's.
	NpcNameRules::Look handed;
	CHECK(Decide(handed, "", "Rusty", false, t0) == Do::kPut);
	CHECK(Decide(handed, "Rusty", "Rusty", false, t0 + 1s) == Do::kNothing);
	CHECK(Decide(handed, "Rusty", "Bolts", false, t0 + 2s) == Do::kPut);  // renamed by its owner
	CHECK(Decide(handed, "Mine", "Bolts", false, t0 + 3s) == Do::kSayChanged);
	// The text went on otherwise than it was sent (the caller says what is there): put again, never told as a change.
	NpcNameRules::Look odd;
	CHECK(Decide(odd, "", "Rusty", false, t0) == Do::kPut);
	odd.last = "";
	CHECK(Decide(odd, "", "Rusty", false, t0 + 1s) == Do::kPut);
	// One that has another name here: said once, and the server's answer is shown.
	NpcNameRules::Look other;
	CHECK(Decide(other, "Tin", "Rusty", false, t0) == Do::kSay);
	CHECK(Decide(other, "Tin", "Rusty", false, t0 + 1s) == Do::kPut);
}
