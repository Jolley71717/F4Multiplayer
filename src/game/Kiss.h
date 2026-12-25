#pragma once

#include <string>
#include <string_view>

namespace RE
{
	class Actor;
}

// A kiss laid over the hug two friends are in (Together.cpp): the game has no animation of one. Both heads turn to each other
// and the mouths meet between them (HeadReach.h has the arithmetic, ArmPose.h turns the bones), for as long as both hold on.
//
// Not a feature yet. The dev command `kiss` alone turns it on, on this PC alone, to film it and find its numbers: no menu, key
// or message leads here, and without that command Frame does nothing. Main thread only.
namespace Kiss
{
	// Each frame. a_figure: the friend's figure our player stands in a hug with, a_hugFor seconds now; none: they are in no hug.
	void Frame(RE::Actor* a_player, RE::Actor* a_figure, float a_hugFor);
	// How much nearer to our player the figure stands now than in the hug, in units.
	[[nodiscard]] float Closer();
	// Off at once: another world, or no figures any more.
	void Clear();

	// ---- the dev command ------------------------------------------------------------------------------------------------

	std::string Turn(bool a_on);
	std::string Set(std::string_view a_name, float a_value);  // a number of HeadReach::Numbers; it holds until the game ends
	std::string Defaults();
	// Both heads of the hug, how far apart the mouths are, and the numbers.
	[[nodiscard]] std::string Describe();
}
