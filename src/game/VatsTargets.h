#pragma once

#include <string>

namespace RE
{
	class IMenu;
}

// VATS never picks a friend's stand-in (bVatsSkipsFriends) nor a friend's companion (bVatsSkipsFriendsCompanions;
// VatsTargetRules.h says how VATS picks its targets and why this is a hook). This patches the engine (1.11.240, by
// Address Library ID) and calls VatsTargetRules::Judge.
namespace VatsTargets
{
	// At plugin load: the four calls of VATS's target check go through a hook of ours, once each is checked to be
	// 1.11.240's. Where one isn't (another version, another plugin's patch), none is hooked, logged. Whether the hook is in.
	bool Install();

	// Dev (`vatstargets skip on|off`): bVatsSkipsFriends for this run, read by the hook from then on (any thread).
	// Install takes the ini's.
	void SetSkipFriends(bool a_skip);

	// bVatsSkipsFriendsCompanions for this run (the menu's switch, dev `vatstargets companions on|off`), read by the
	// hook from then on. Install takes the ini's.
	void SetSkipFriendsCompanions(bool a_skip);

	// Main thread, each frame: a few times a second, which NPCs the server says are friends' companions
	// (Companions::FriendsCompanions) and whether each is hostile to our player, for the hook on any thread. Out of a
	// session (a_inSession false) there are none.
	void Frame(bool a_inSession);

	// For `net status`: whether the hook is in, whether it skips friends and friends' companions, how often it left
	// each out, and how many friends' companions it knows.
	[[nodiscard]] std::string Describe();

	// Dev (`vatstargets`): after what Describe says, the VATS menu's own targets while it is open (what VATS shows and
	// cycles through, the hook's word already in it: each reference's form ID, its distance from the player, whether it
	// is a friend's stand-in or a friend's companion and which is the current target; "closed" with VATS shut), then the
	// potential target list (the gather's scratch, from the camera, empty between frames: VatsTargetRules.h), then the
	// friends' companions the hook knows, always. a_vatsMenu: the VATS menu, which the caller looked up (null: shut).
	// Main thread.
	[[nodiscard]] std::string DescribeTargets(const RE::IMenu* a_vatsMenu);
}
