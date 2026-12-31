#include "Test.h"

#include "game/AimCheck.h"

// A scripted press aimed at a named reference and checked before it is made (src/game/AimCheck.h): the dev channel's
// crosshair and aimat, the rig's aim and press, the fast lane.

TEST("aim check: a target is a form id in hex or a name, nothing else")
{
	CHECK((AimCheck::ParseTarget("00002F25") == AimCheck::Target{ 0x2F25, {} }));
	CHECK((AimCheck::ParseTarget("2f25") == AimCheck::Target{ 0x2F25, {} }));
	CHECK((AimCheck::ParseTarget("0xFF001234") == AimCheck::Target{ 0xFF001234, {} }));
	CHECK((AimCheck::ParseTarget("name:Nick Valentine") == AimCheck::Target{ 0, "nick valentine" }));
	CHECK(!AimCheck::ParseTarget(""));
	CHECK(!AimCheck::ParseTarget("0"));
	CHECK(!AimCheck::ParseTarget("00000000"));
	CHECK(!AimCheck::ParseTarget("123456789"));  // nine digits: no form id
	CHECK(!AimCheck::ParseTarget("NickValentineREF"));  // an editor id: references keep none at run time
	CHECK(!AimCheck::ParseTarget("name:"));
	CHECK(!AimCheck::ParseTarget("name:   "));
}

TEST("aim check: a name matches a base's name that holds it, case ignored")
{
	const auto nick = *AimCheck::ParseTarget("name:valentine");
	CHECK(AimCheck::NameMatches("Nick Valentine", nick));
	CHECK(AimCheck::NameMatches("NICK VALENTINE", nick));
	CHECK(!AimCheck::NameMatches("Door", nick));
	CHECK(!AimCheck::NameMatches("Nick Valentine", *AimCheck::ParseTarget("00002F25")));  // an id names no name
}

TEST("aim check: the verdict names what the crosshair is on and what the press meant to hit")
{
	const AimCheck::Seen door{ 0x22CB, std::string{ AimCheck::KindName(0x20) }, "Door" };
	const AimCheck::Seen nick{ 0x2F25, std::string{ AimCheck::KindName(0x2D) }, "Nick Valentine" };
	CHECK(AimCheck::Verdict(AimCheck::Pick::kRef, door, nick) == "error: aimed at 000022CB door 'Door', not 00002F25 npc 'Nick Valentine'");
	CHECK(AimCheck::Verdict(AimCheck::Pick::kRef, nick, nick) == "ok crosshair=00002F25 00002F25 npc 'Nick Valentine'");
	CHECK(AimCheck::Verdict(AimCheck::Pick::kNothing, {}, nick) == "error: aimed at nothing, not 00002F25 npc 'Nick Valentine'");
	CHECK(AimCheck::Verdict(AimCheck::Pick::kNoData, {}, nick) == "error: aimed at nothing (no game loaded), not 00002F25 npc 'Nick Valentine'");
	// No target: only what the crosshair is on.
	CHECK(AimCheck::Verdict(AimCheck::Pick::kRef, door, std::nullopt) == "crosshair=000022CB 000022CB door 'Door'");
	CHECK(AimCheck::Verdict(AimCheck::Pick::kNothing, {}, std::nullopt) == "crosshair=none nothing");
	// A reference whose base has no name is named by its kind alone.
	CHECK((AimCheck::Describe({ 0x1234, "static", "" }) == "00001234 static"));
	// What a plan's press looks for: an ok verdict starts with "ok", a refusal with "error:".
	CHECK(AimCheck::Verdict(AimCheck::Pick::kRef, door, door).starts_with("ok "));
	CHECK(AimCheck::Verdict(AimCheck::Pick::kRef, nick, door).starts_with("error: "));
}

TEST("aim check: kinds of the references a plan presses, and any other is an object")
{
	CHECK(AimCheck::KindName(0x20) == "door");
	CHECK(AimCheck::KindName(0x2D) == "npc");
	CHECK(AimCheck::KindName(0x1B) == "activator");
	CHECK(AimCheck::KindName(0x2A) == "furniture");
	CHECK(AimCheck::KindName(0x37) == "terminal");
	CHECK(AimCheck::KindName(0x1F) == "container");
	CHECK(AimCheck::KindName(0x40) == "object");
	CHECK(AimCheck::KindName(0) == "object");
}

TEST("aim check: the tries start at the middle, each differs, and past the end the last is kept")
{
	CHECK((AimCheck::Try(0) == AimCheck::Offset{ 0.0f, 0.0f }));
	for (std::size_t i = 0; i < AimCheck::TRIES.size(); ++i) {
		for (std::size_t j = i + 1; j < AimCheck::TRIES.size(); ++j) {
			CHECK(!(AimCheck::TRIES[i] == AimCheck::TRIES[j]));
		}
	}
	CHECK(AimCheck::Try(AimCheck::TRIES.size()) == AimCheck::TRIES.back());
	CHECK(AimCheck::Try(1000) == AimCheck::TRIES.back());
}
