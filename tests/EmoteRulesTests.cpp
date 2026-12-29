#include "Test.h"

#include "game/EmoteRules.h"

#include <cmath>
#include <set>
#include <string>

using EmoteRules::Act;
using EmoteRules::Emote;
using EmoteRules::FilesOf;

TEST("emote rules: each emote has files, a name and an action of its own")
{
	std::set<std::string>  names;
	std::set<std::uint8_t> actions;
	for (const auto emote : EmoteRules::ALL) {
		const auto files = FilesOf(emote);
		REQUIRE(files.text && files.first);
		CHECK(files.firstFor > 0.0f);
		CHECK((files.held == nullptr) == (files.out == nullptr));
		CHECK(!files.out || files.outFor > 0.0f);
		CHECK(!files.female || files.femaleFor > 0.0f);
		names.insert(files.text);
		actions.insert(EmoteRules::ActionOf(emote));
		CHECK(EmoteRules::EmoteOf(EmoteRules::ActionOf(emote)) == emote);
	}
	CHECK(names.size() == EmoteRules::COUNT);
	CHECK(actions.size() == EmoteRules::COUNT);
	using namespace Protocol::ShotAction;
	for (const auto other : { kShot, kClap, kLetGo, kEmoteUp, kEmoteOver }) {
		CHECK(!EmoteRules::EmoteOf(other));
	}
}

TEST("emote rules: a gesture plays its one file once and is done when that ends")
{
	Act        act{ Emote::kNod, false, 10.0f };
	const auto file = act.Step(11.0f);  // a weapon was put away first
	REQUIRE(file);
	CHECK(std::string{ file->path } == FilesOf(Emote::kNod).first && !file->loop);
	CHECK(!act.Step(11.0f + FilesOf(Emote::kNod).firstFor - 0.1f) && !act.Done());
	CHECK(!act.Leave(12.0f));  // no way out: it is stopped
	CHECK(!act.Step(11.0f + FilesOf(Emote::kNod).firstFor) && act.Done());
	Act her{ Emote::kNod, true, 0.0f };
	CHECK(std::string{ her.Step(0.0f)->path } == FilesOf(Emote::kNod).female);
}

TEST("emote rules: a pose goes in, round until it is left, and out, each file asked for before the last one ends")
{
	for (const auto emote : EmoteRules::ALL) {
		if (!EmoteRules::Held(emote)) {
			continue;
		}
		const auto files = FilesOf(emote);
		Act        act{ emote, false, 0.0f };
		CHECK(std::string{ act.Step(0.0f)->path } == files.first);
		CHECK(!act.Step(files.firstFor - EmoteRules::AHEAD - 0.05f));
		const float at = files.firstFor - EmoteRules::AHEAD + 0.01f;
		const auto  held = act.Step(at);
		REQUIRE(held);
		CHECK(std::string{ held->path } == files.held && held->loop);
		CHECK(!act.Step(at + 1000.0f) && !act.Done());
		CHECK(act.Leave(2000.0f) && act.Leaving());
		const auto out = act.Step(2000.0f);
		REQUIRE(out);
		CHECK(std::string{ out->path } == files.out && !out->loop);
		CHECK(act.Leave(2000.1f));  // again: it is on its way out already
		CHECK(!act.Step(2000.0f + files.outFor - 0.1f) && !act.Done());
		CHECK(!act.Step(2000.0f + files.outFor + 0.01f) && act.Done());  // (a hair more: a float this large is rounded)
	}
}

TEST("emote rules: our own view goes up and back for a pose near the ground, and for nothing else")
{
	using EmoteRules::ViewOf;
	for (const auto emote : EmoteRules::ALL) {
		const bool low = emote == Emote::kSit || emote == Emote::kPushUps || emote == Emote::kPray || emote == Emote::kCower;
		CHECK((ViewOf(emote).up > 0.0f) == low);
		CHECK((ViewOf(emote).back > 0.0f) == low);
		CHECK(!low || EmoteRules::Held(emote));
	}
	// The picture: a camera about 110 units behind a CamTarget about 115 above the feet, turned toward it, sees about 25
	// degrees to either side of its middle, up and down (both read off the rig's films).
	// a_nearer: how much nearer to the camera than the player's own spot the point is.
	const auto below = [](EmoteRules::View a_view, float a_height, float a_nearer = 0.0f) {
		const float away = 110.0f + a_view.back;
		return (std::atan2(115.0f + a_view.up - a_height, away - a_nearer) - std::atan2(a_view.up, away)) * 180.0f / 3.14159265f;
	};
	CHECK(below({}, 0.0f) > 25.0f);    // as it was: not the feet, nor much of one who sits
	CHECK(below({}, 60.0f) > 25.0f);
	for (const auto emote : { Emote::kSit, Emote::kPushUps, Emote::kPray, Emote::kCower }) {
		CHECK(below(ViewOf(emote), 0.0f) < 24.0f);  // down to the ground they are on
		CHECK(below(ViewOf(emote), 90.0f) > 0.0f);
	}
	// One lying down reaches about 60 units to either side of the player: seen from the feet or the head, one end is that much
	// nearer to the camera and lower in the picture; seen from the side both ends are beside the middle.
	constexpr float LYING = 60.0f;
	CHECK(below({ 90.0f, 140.0f }, 0.0f, LYING) > 25.0f);  // what the film showed: cut off
	const auto lying = ViewOf(Emote::kPushUps);
	CHECK(below(lying, 0.0f, LYING) < 23.0f);
	CHECK(below(lying, 0.0f, -LYING) > 0.0f);
	CHECK(std::atan2(LYING, 110.0f + lying.back) * 180.0f / 3.14159265f < 23.0f);
}

TEST("emote rules: one left before its first file was asked for has no way out")
{
	Act act{ Emote::kSit, false, 0.0f };
	CHECK(!act.Leave(0.1f) && !act.Leaving());
}
