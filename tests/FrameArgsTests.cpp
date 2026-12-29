#include "Test.h"

#include "../bot/FrameArgs.h"

// F4MPBot's power armor frame flags (bot/FrameArgs.h): the bot shares a frame made during play and its pieces, as a
// game does, for the fast lane's frames scenario (tools/fastlane/frames.lane).

TEST("frame args: a frame is a base, with a spawn id a game could share it under")
{
	CHECK((FrameArgs::ParseFrame("0004A9C1") == FrameArgs::Frame{ 0x0004A9C1, FrameArgs::DEFAULT_SPAWN_ID }));
	CHECK((FrameArgs::ParseFrame("4a9c1:FFB07002") == FrameArgs::Frame{ 0x0004A9C1, 0xFFB07002 }));
	CHECK(!FrameArgs::ParseFrame(""));
	CHECK(!FrameArgs::ParseFrame("0"));
	CHECK(!FrameArgs::ParseFrame("frame"));
	CHECK(!FrameArgs::ParseFrame("0004A9C1:00001234"));  // a plugin's id is no spawn id
	CHECK(!FrameArgs::ParseFrame("0004A9C1:FF000000"));
	CHECK(!FrameArgs::ParseFrame("0004A9C1:"));
	CHECK(Protocol::IsSpawnRef(FrameArgs::DEFAULT_SPAWN_ID));
}

TEST("frame args: a kit numbers its items in order, one core at most")
{
	const auto kit = FrameArgs::ParseKit("00154ABF,154AC2,core:00075FE4");
	CHECK(kit && kit->size() == 3);
	CHECK((*kit)[0].slot == 0 && (*kit)[0].base == 0x00154ABF && !(*kit)[0].core);
	CHECK((*kit)[1].slot == 1 && (*kit)[1].base == 0x00154AC2);
	CHECK((*kit)[2].slot == 2 && (*kit)[2].base == 0x00075FE4 && (*kit)[2].core);
	CHECK((*kit)[0].health == -1.0f && (*kit)[0].mods.empty() && (*kit)[0].name.empty());
	CHECK(FrameArgs::ParseKit("")->empty());  // a frame with nothing on it
	CHECK(!FrameArgs::ParseKit("core:1,core:2"));
	CHECK(!FrameArgs::ParseKit("00154ABF,,00154AC2"));
	CHECK(!FrameArgs::ParseKit("helmet"));
	CHECK(FrameArgs::ParseKit("1,2,3,4,5,6,7,8,9,A,B,C,D,E,F,10")->size() == Protocol::MAX_LENT_ITEMS);
	CHECK(!FrameArgs::ParseKit("1,2,3,4,5,6,7,8,9,A,B,C,D,E,F,10,11"));  // past what a kit holds
	// What the bot sends is a kit the protocol takes back as it went.
	const Protocol::FrameKit sent{ 0, FrameArgs::DEFAULT_SPAWN_ID, *kit };
	CHECK((Protocol::DecodeFrameKit(Protocol::Encode(sent, Protocol::MessageType::kReportFrameKit)) == sent));
}

TEST("frame args: a later kit is a time and a kit")
{
	const auto later = FrameArgs::ParseLaterKit("20:00154AC2,core:00075FE4");
	CHECK(later && later->seconds == 20 && later->kit.size() == 2 && later->kit[1].core);
	CHECK(FrameArgs::ParseLaterKit("5:")->kit.empty());
	CHECK(!FrameArgs::ParseLaterKit("00154AC2"));
	CHECK(!FrameArgs::ParseLaterKit(":00154AC2"));
	CHECK(!FrameArgs::ParseLaterKit("-1:00154AC2"));
	CHECK(!FrameArgs::ParseLaterKit("x:00154AC2"));
}
