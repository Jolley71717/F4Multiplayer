#pragma once

// Multiplayer hotkeys (set in the ini). Read only while the game window is in front and no menu
// or the console is open, so typing elsewhere never triggers them.
namespace Hotkeys
{
	enum class Action
	{
		kMenu,          // pressed: the multiplayer menu (works outside a session too)
		kPlayerList,    // pressed
		kTeleportPick,  // tapped (released within HOLD_TIME)
		kTeleportGo,    // held for HOLD_TIME
		kPing,          // tapped (PingGestures::Key)
		kPingEnemy,     // tapped twice: the second tap
		kPingGoing,     // held
		kWhere,         // pressed: each friend's distance and direction
		kChat,          // pressed: the box to type a line in
		kTogether,      // tapped: a hug, or yes to a friend who asks
		kTogetherList,  // held: the list of what two friends can do
		kEmotePoint,    // pressed: emotes, played on your stand-in for others
		kEmoteCheer,
		kEmoteClap,
		kDevHud,        // pressed: the developer HUD on or off (works outside a session too)
	};

	// Actions triggered since the last call. Call once per frame from the main thread.
	[[nodiscard]] std::vector<Action> Poll();

	// The dev channel's press of a hotkey by name (chat, together, togetherlist): taken at the next Poll with no menu open, also
	// while the game is not in front (a locked PC takes no key). False: no such name.
	bool Press(std::string_view a_name);

	// The key is down and the game window is in front (menus don't matter).
	[[nodiscard]] bool Held(std::uint32_t a_vk);

	// The game window is in front, as the hotkeys read it (under Wine with no window in front, the game's own thread
	// having its window active counts). Main thread.
	[[nodiscard]] bool GameInFront();

	// Why a key may be doing nothing right now: focus, menu mode, the console, chord keys held,
	// each hotkey's code and whether it's down, and how often Poll ran.
	[[nodiscard]] std::string Describe();
}
