#pragma once

#include "game/UiKeyNames.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

// Which of our hotkeys the game uses too, for the Controls page's warning and a line in the log at start. A key on both does
// both, which some players want: a warning, never a refusal. The game's control map is walked in GameKeys.cpp; the numbers
// and the comparison are here, free of the game, for the tests.
namespace GameKeys
{
	// Where one of the game's controls counts, by the input context the control map has it in.
	enum class Where : std::uint8_t
	{
		kPlay,   // walking about, building, aiming, sitting: our hotkeys are read there
		kMenu,   // a menu that stops the game: of ours, only the voice key is read there
		kNever,  // the game's debug views, which no player gets into
	};

	// a_context: UserEvents::INPUT_CONTEXT_ID. One we don't know counts, so nothing is kept quiet by mistake.
	[[nodiscard]] constexpr Where WhereOf(std::uint32_t a_context)
	{
		switch (a_context) {
		case 0x01:  // moving about in menus
		case 0x02:  // the same by a pad's stick
		case 0x03:  // the pad's keyboard
		case 0x04:  // the cursor
		case 0x05:  // the same by a pad's stick
		case 0x06:  // the console
		case 0x08:  // a book
		case 0x0C:  // lockpicking
		case 0x13:  // the character's looks
		case 0x15:  // the pause menu
		case 0x16:  // the perk chart
		case 0x17:  // its previous and next
		case 0x18:  // the main menu
		case 0x1E:  // a film
		case 0x1F:  // the robot workbench
		case 0x20:  // the Creation Club
			return Where::kMenu;
		case 0x07:  // debug text
		case 0x09:  // debug overlay
		case 0x0A:  // the free camera
		case 0x0B:  // debug map
			return Where::kNever;
		default:
			return Where::kPlay;
		}
	}

	// One of the game's controls, as its control map holds it: the control's name there ("Activate"), and the code of its key
	// or mouse button.
	struct Control
	{
		std::string_view name;
		std::uint32_t    context = 0;
		bool             mouse = false;
		std::uint32_t    code = 0;
	};

	// The Windows virtual key of a control's code, or 0 when it has none, or one no hotkey can be on (a click, the wheel). The
	// map holds the virtual key itself for the keyboard, and the button's number for the mouse.
	[[nodiscard]] constexpr std::uint32_t KeyOf(bool a_mouse, std::uint32_t a_code)
	{
		return a_mouse ? UiKeyNames::FromMouse(a_code) : a_code < UiKeyNames::NO_KEY ? a_code : 0;
	}

	// Whether two virtual keys are one key to the player: Shift is either of the two.
	[[nodiscard]] constexpr bool SameKey(std::uint32_t a_one, std::uint32_t a_other)
	{
		constexpr auto SHIFT = [](std::uint32_t a_vk) { return a_vk == 0x10 || a_vk == 0xA0 || a_vk == 0xA1; };
		return a_one != 0 && (a_one == a_other || (SHIFT(a_one) && SHIFT(a_other) && (a_one == 0x10 || a_other == 0x10)));
	}

	// The first of the game's controls on this key, one used in play before one used in menus; null when the key is free.
	// a_inMenus: the hotkey is read in menus too (the voice key).
	[[nodiscard]] constexpr const Control* On(std::uint32_t a_vk, std::span<const Control> a_controls, bool a_inMenus)
	{
		const Control* inMenu = nullptr;
		for (const auto& control : a_controls) {
			const auto where = WhereOf(control.context);
			if (where == Where::kNever || !SameKey(a_vk, KeyOf(control.mouse, control.code))) {
				continue;
			}
			if (where == Where::kPlay) {
				return &control;
			}
			inMenu = inMenu ? inMenu : &control;
		}
		return a_inMenus ? inMenu : nullptr;
	}

	// The game's side (GameKeys.cpp). Main thread.

	// The game's control on this key ("Activate, input context 0"), with the player's own remappings; empty when it is free.
	[[nodiscard]] std::string Named(std::uint32_t a_vk, bool a_inMenus);

	// Once, with the first frame the control map is there: a line in the log for each of our hotkeys the game uses too, or one
	// that says there is none.
	void LogOurs();

	// Every key with what the game does with it in play, and the letters, digits and F keys it leaves free (dev channel).
	[[nodiscard]] std::string Describe();
}
