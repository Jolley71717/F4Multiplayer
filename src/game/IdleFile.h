#pragma once

#include <string>
#include <string_view>

namespace RE
{
	class Actor;
}

// Plays one of the game's animation files on an actor by its name, for two friends in one pose (a hug: the files of the
// game's CoupleHolding furniture, which nobody could be put into). The game's own way: an idle can name its file
// (TESIdleForm::animFileName, +58; the gun cleaning idle 00100506 names one in a furniture's folder), and the behavior graph
// loads it as it is asked for. AIProcess::SetupSpecialIdle (+CFB0D0, ID 2231704) hands the name on (+E13DD0, ID 2236389, and
// +E18480, ID 2236434). Only a name with $(Subgraph) in it is looked up in Meshes/AnimTextData/DynamicIdleData (+E177C0, ID
// 2236430); a plain path needs nothing there. Main thread.
namespace IdleFile
{
	// Plays a_path ("Actors\Character\Animations\...hkx") on a_actor, again and again with a_loop. Says what came of it.
	std::string Play(RE::Actor* a_actor, std::string_view a_path, bool a_loop);

	// Whether a stopped a_actor still has a file of ours: the graph refused the stop, or the file is still being loaded.
	[[nodiscard]] bool Lingers(RE::Actor* a_actor);

	// Ends the idle a_actor plays, one of ours or not, and calls off the file being loaded for it.
	std::string Stop(RE::Actor* a_actor);
}
