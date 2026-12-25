#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace RE
{
	class Actor;
}

// A kiss laid over a hug two are in: the game has no animation of one. Both heads turn to each other and the mouths meet between
// them (HeadReach.h has the arithmetic, ArmPose.h turns the bones), and the eyes shut (Eyelids.h). Any two in the game's hug, as
// many couples as there are; Together.cpp says who, each frame. Main thread only.
namespace Kiss
{
	struct Couple
	{
		RE::Actor* one = nullptr;
		RE::Actor* other = nullptr;
		float      hugFor = 0.0f;  // seconds the hug has played on both
		bool       kiss = false;   // else only their hug, for the dev command
	};
	// Each frame, everyone who is in one. A couple no longer named eases out, wherever the two are by then. The first one is the
	// dev command's.
	void Frame(std::span<const Couple> a_couples);
	// How much nearer to each other an actor and the one they kiss stand now than in the hug, in units.
	[[nodiscard]] float Closer(std::uint32_t a_actor);
	// Off at once: another world, or no figures any more.
	void Clear();

	// ---- the dev command ------------------------------------------------------------------------------------------------

	std::string Turn(bool a_on);  // for the first couple, as long as they hug, on this PC alone
	std::string Set(std::string_view a_name, float a_value);  // a number of HeadReach::Numbers; it holds until the game ends
	std::string Defaults();
	// Both heads of the first couple, how far apart the mouths are, and the numbers.
	[[nodiscard]] std::string Describe();
}
