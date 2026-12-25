#include "Test.h"

#include "game/EmoteRules.h"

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

TEST("emote rules: our own view goes down and back for a pose near the ground, and for nothing else")
{
	using EmoteRules::ViewOf;
	for (const auto emote : EmoteRules::ALL) {
		const bool low = emote == Emote::kSit || emote == Emote::kPushUps || emote == Emote::kPray || emote == Emote::kCower;
		CHECK((ViewOf(emote).down > 0.0f) == low);
		CHECK((ViewOf(emote).back > 0.0f) == low);
		CHECK(!low || EmoteRules::Held(emote));
	}
	CHECK(ViewOf(Emote::kPushUps).down > ViewOf(Emote::kSit).down);
}

TEST("emote rules: one left before its first file was asked for has no way out")
{
	Act act{ Emote::kSit, false, 0.0f };
	CHECK(!act.Leave(0.1f) && !act.Leaving());
}
