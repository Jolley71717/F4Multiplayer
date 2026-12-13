// A friend's stand-in kept out of the engine's actor fade (game/StandInFade.h): a fade the engine holds a high stand-in in (in,
// out, teleport in or out, or a normal fade below 1) is ended the engine's way; one whose process is not high, near us with its 3D
// faded, has its 3D's fade set to 1; the fades out to disable or delete, a stand-in with no 3D, gone or with no process, and a far
// one's 3D are left alone.

#include "Test.h"

#include "game/StandInFade.h"

#include <limits>
#include <string_view>

using namespace StandInFade;

namespace
{
	// A high stand-in with its 3D, fully faded in, near us.
	Facts Shown()
	{
		return { .has3D = true, .gone = false, .process = true, .high = true, .state = 0, .alpha = 1.0f, .root = 1.0f, .away = 300.0f };
	}

	Facts In(State a_state, float a_alpha)
	{
		auto facts = Shown();
		facts.state = static_cast<std::uint32_t>(a_state);
		facts.alpha = a_alpha;
		facts.root = a_alpha;
		return facts;
	}
}

TEST("StandInFade: a shown stand-in is left alone")
{
	CHECK(Decide(Shown()) == Act::kNone);
}

TEST("StandInFade: a high stand-in held in any of the engine's fades is ended the engine's way")
{
	// The live session's: a fresh stand-in's 3D came in at fade 0 (its fade in from 0) and stayed there.
	CHECK(Decide(In(State::kIn, 0.0f)) == Act::kEnd);
	CHECK(Decide(In(State::kIn, 0.5f)) == Act::kEnd);  // a fade in on its way is ended too: it pops in
	CHECK(Decide(In(State::kOut, 0.0f)) == Act::kEnd);
	CHECK(Decide(In(State::kOut, 1.0f)) == Act::kEnd);
	CHECK(Decide(In(State::kTeleportIn, 0.0f)) == Act::kEnd);
	CHECK(Decide(In(State::kTeleportOut, 0.3f)) == Act::kEnd);
	// Normal, but below 1 (UpdateFade sets it to 1 when it runs): ended.
	CHECK(Decide(In(State::kNormal, 0.0f)) == Act::kEnd);
	CHECK(Decide(In(State::kNormal, 0.99f)) == Act::kEnd);
	CHECK(Decide(In(State::kNormal, std::numeric_limits<float>::quiet_NaN())) == Act::kEnd);
	// Far off, the same: the engine's fade is no distance fade.
	auto far = In(State::kIn, 0.0f);
	far.away = 5000.0f;
	CHECK(Decide(far) == Act::kEnd);
}

TEST("StandInFade: the engine's fades out to disable or delete are its own, and left alone")
{
	CHECK(Decide(In(State::kOutDisable, 0.0f)) == Act::kNone);
	CHECK(Decide(In(State::kOutDelete, 0.0f)) == Act::kNone);
	CHECK(Decide(In(static_cast<State>(7), 0.0f)) == Act::kNone);  // no state the engine names
}

TEST("StandInFade: a high stand-in, normal at alpha 1 with its 3D faded near us, has UpdateAlpha applied unless the game makes it see-through")
{
	auto facts = Shown();
	facts.root = 0.0f;
	CHECK(Decide(facts) == Act::kApply);
	facts.root = 0.5f;
	CHECK(Decide(facts) == Act::kApply);
	facts.root = std::numeric_limits<float>::quiet_NaN();
	CHECK(Decide(facts) == Act::kApply);
	facts.root = 0.0f;
	facts.invisibility = 1.0f;  // a Stealth Boy
	CHECK(Decide(facts) == Act::kNone);
	facts.invisibility = 0.0f;
	facts.scriptAlpha = 0.3f;  // a script's Actor.SetAlpha
	CHECK(Decide(facts) == Act::kNone);
	facts.scriptAlpha = 1.0f;
	facts.away = NEAR + 1.0f;
	CHECK(Decide(facts) == Act::kNone);
	CHECK(Decide(Shown()) == Act::kNone);  // its 3D shown: nothing to apply
}

TEST("StandInFade: UpdateAlpha is applied once a spell, not each frame, and afresh once a frame needs none")
{
	auto faded = Shown();
	faded.root = 0.0f;
	Applied applied;
	CHECK(Carry(applied, Decide(faded)));  // applied
	for (int frame = 0; frame < 600; ++frame) {
		CHECK(!Carry(applied, Decide(faded)));  // its 3D stayed faded: not applied again
	}
	// Its 3D reached 1: the spell ends; faded again later, applied once more.
	CHECK(!Carry(applied, Decide(Shown())));
	CHECK(Carry(applied, Decide(faded)));
	CHECK(!Carry(applied, Decide(faded)));
	// It went beyond NEAR and came back.
	auto far = faded;
	far.away = NEAR + 1.0f;
	CHECK(!Carry(applied, Decide(far)));
	CHECK(Carry(applied, Decide(faded)));
	// Its fade moved (a fade in, ended the engine's way, which is carried each time), then normal at 1 again.
	CHECK(Carry(applied, Decide(In(State::kIn, 0.0f))));
	CHECK(Carry(applied, Decide(In(State::kIn, 0.0f))));
	CHECK(Carry(applied, Decide(faded)));
	CHECK(!Carry(applied, Decide(faded)));
	// It went see-through (a Stealth Boy) and back; or lost its 3D (a rebuilt or fresh 3D).
	auto hidden = faded;
	hidden.invisibility = 1.0f;
	CHECK(!Carry(applied, Decide(hidden)));
	CHECK(Carry(applied, Decide(faded)));
	auto no3D = faded;
	no3D.has3D = false;
	CHECK(!Carry(applied, Decide(no3D)));
	CHECK(Carry(applied, Decide(faded)));
	// A stand-in whose process is not high is set each time it needs it (its 3D's fade, written by us).
	auto low = faded;
	low.high = false;
	CHECK(Carry(applied, Decide(low)));
	CHECK(Carry(applied, Decide(low)));
}

TEST("StandInFade: a teleport out with a door waiting on it is the engine's, and left alone")
{
	auto facts = In(State::kTeleportOut, 0.3f);
	facts.door = true;  // UpdateFade moves it through that door as the fade ends (+D0AF70)
	CHECK(Decide(facts) == Act::kNone);
	facts.door = false;
	CHECK(Decide(facts) == Act::kEnd);
	auto in = In(State::kTeleportIn, 0.0f);
	in.door = true;
	CHECK(Decide(in) == Act::kEnd);
}

TEST("StandInFade: a stand-in whose process is not high, near us with its 3D faded, has its 3D's fade set to 1")
{
	auto facts = Shown();
	facts.high = false;
	facts.state = static_cast<std::uint32_t>(State::kIn);  // not read: the engine's fade does not run for it
	facts.root = 0.0f;
	CHECK(Decide(facts) == Act::kRoot);
	facts.root = 0.4f;
	CHECK(Decide(facts) == Act::kRoot);
	facts.root = std::numeric_limits<float>::quiet_NaN();
	CHECK(Decide(facts) == Act::kRoot);
	facts.root = 1.0f;
	CHECK(Decide(facts) == Act::kNone);
	facts.root = 0.0f;
	facts.away = NEAR;
	CHECK(Decide(facts) == Act::kRoot);
	facts.away = NEAR + 1.0f;  // further off its 3D is not looked at
	CHECK(Decide(facts) == Act::kNone);
}

TEST("StandInFade: no 3D, gone, or no process: nothing to do")
{
	auto facts = In(State::kIn, 0.0f);
	facts.has3D = false;
	CHECK(Decide(facts) == Act::kNone);
	facts = In(State::kIn, 0.0f);
	facts.gone = true;
	CHECK(Decide(facts) == Act::kNone);
	facts = In(State::kIn, 0.0f);
	facts.process = false;
	facts.high = false;
	CHECK(Decide(facts) == Act::kNone);
}

TEST("StandInFade: each fade state has its name")
{
	CHECK(std::string_view(Name(0)) == "normal");
	CHECK(std::string_view(Name(1)) == "in");
	CHECK(std::string_view(Name(2)) == "out");
	CHECK(std::string_view(Name(3)) == "teleport in");
	CHECK(std::string_view(Name(4)) == "teleport out");
	CHECK(std::string_view(Name(5)) == "out to disable");
	CHECK(std::string_view(Name(6)) == "out to delete");
	CHECK(std::string_view(Name(9)) == "?");
}
