#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>

// The load elevators a terminal switches on, working for everyone once they work for one.
//
// A load elevator's call button or panel (LoadElevatorPanelScript) can start switched off (its bStartDeactivated, True in
// the plugin). At four places a terminal's own script switches it on, by the script's MakeElevatorFunctional, with no
// quest stage for anybody to hear of. That ran only in the game of the player at the terminal: a friend's button stayed
// dead until they had been to the terminal too, and at the surveillance center the way down from the street wasn't there.
//
// Each player still rides the elevator on their own. What is shared is that it has power. It travels as the open state of
// the row's first button (Protocol::RefState, no new message; the server's table and a joiner's world state as a door's).
// A game of an older build reads no open state of an activator (DoorShare) and leaves the button as it is.
//
// Only the switching on is said, never off (as BlockerShare's walls): Greenetech's terminal can turn its elevator off
// again, which from another game would strand a friend upstairs. So that stays in the game of whoever did it.
//
// A list and not a rule, as the same script runs elevators a story opens when it is time (Mass Fusion, the Castle's
// tunnels, the Railroad's). Those come with their quest's stages or not at all.
//
// Kept free of the game so the rules can be tested (tests/LoadElevatorsTests.cpp).
namespace LoadElevators
{
	using Clock = std::chrono::steady_clock;

	inline constexpr std::string_view SCRIPT = "LoadElevatorPanelScript";
	inline constexpr std::string_view OFF = "bStartDeactivated";             // its property: True while it is switched off
	inline constexpr std::string_view SWITCH_ON = "MakeElevatorFunctional";  // its function, the one the terminals call

	inline constexpr std::string_view PLUGIN = "Fallout4.esm";
	inline constexpr std::size_t      MAX_BUTTONS = 2;

	// What a terminal does at one place. All are the base game's.
	struct Elevator
	{
		std::string_view                       what;
		std::array<std::uint32_t, MAX_BUTTONS> buttons;      // the script's references; the first names the row in a message
		std::uint32_t                          global = 0;   // the terminal sets it to 1, and no longer offers to switch it on
		std::uint32_t                          enabler = 0;  // the terminal enables it: the enable parent of the way in
	};
	inline constexpr std::array ELEVATORS{
		// TERM 000B4652 in the upper cell. Its global is read by that terminal's own two menu items and nothing else, so it
		// moves no story on (Hunter/Hunted passes through here).
		Elevator{ "Greenetech Genetics' elevator", { 0x000B4644, 0x000B4636 }, 0x000B4653 },
		// TERM 0010195B. The enabler brings the call button inside and the elevator's door on the street. Its global is read by
		// that terminal alone.
		Elevator{ "the Federal Surveillance Center's elevator", { 0x000E8253 }, 0x0010195D, 0x0010195F },
		// TERM 00101A86. The gates it opens beside this are SharedGates', its ghouls come with the game that runs them.
		Elevator{ "Med-Tek's laboratory elevator", { 0x0010281D } },
		// TERM 00180564, outside.
		Elevator{ "Listening Post Bravo's elevator", { 0x000DCC2B } },
	};

	constexpr std::size_t ButtonsOf(const Elevator& a_elevator)
	{
		std::size_t count = 0;
		for (const auto button : a_elevator.buttons) {
			count += button != 0;
		}
		return count;
	}

	// One button here, as its script has it.
	struct Button
	{
		bool                loaded = false;  // it is in a loaded cell, with its 3D
		std::optional<bool> off;             // the script's OFF; nullopt: no script to read yet
	};

	// How long a button is left alone after it loads. As it first loads, its script waits for the floor display and then
	// plays the switched off state; a call in between would leave it working and looking dead.
	inline constexpr auto SETTLE = std::chrono::seconds(3);

	// How long a button (or the enabler) is given before it is asked again.
	inline constexpr auto ASK_AGAIN = std::chrono::seconds(10);

	// One elevator in this game: whether the session has it on, and what is still to do here.
	class Place
	{
	public:
		struct Look
		{
			std::array<Button, MAX_BUTTONS> buttons;
			std::size_t                     count = 0;            // how many of them the row has
			bool                            canApply = false;     // in the world, and scripts run
			bool                            enablerOff = false;   // the row's enabler is here and disabled
			bool                            globalUnset = false;  // the row's global is here and not 1
		};

		struct Act
		{
			bool                          say = false;        // it is on here, and the session is to hear it
			std::array<bool, MAX_BUTTONS> switchOn{};         // call SWITCH_ON on these
			bool                          enable = false;     // enable the enabler
			bool                          setGlobal = false;  // set the global to 1

			bool operator==(const Act&) const = default;
		};

		// The session has it on: a friend's word, or a world state's.
		void Heard() { on = true; }

		// A session begins, or begins again after a lost link. What is on here is said anew, which also mends the game of a
		// friend who was without it from before this was shared.
		void OnWelcome() { *this = {}; }

		// The game loads another world.
		void Clear() { *this = {}; }

		[[nodiscard]] bool On() const { return on; }

		Act See(const Look& a_look, Clock::time_point a_now)
		{
			Act  act;
			bool anyOn = false, allOn = a_look.count > 0;
			for (std::size_t i = 0; i < a_look.count; ++i) {
				const auto& button = a_look.buttons[i];
				auto&       wait = waits[i];
				if (!button.loaded) {
					wait.since.reset();
					wait.asked.reset();
				} else if (!wait.since) {
					wait.since = a_now;
				}
				const bool works = button.off && !*button.off;
				wait.worked = wait.worked || works;
				anyOn = anyOn || works;
				allOn = allOn && works;
			}
			if (anyOn && !on && a_look.canApply) {
				act.say = !std::exchange(told, true);
				on = true;  // theirs and ours from here on: the row's other button is switched on here as well
			}
			if (!on || !a_look.canApply) {
				return act;
			}
			for (std::size_t i = 0; i < a_look.count; ++i) {
				const auto& button = a_look.buttons[i];
				auto&       wait = waits[i];
				if (!button.loaded || !button.off || !*button.off || wait.worked || a_now - *wait.since < SETTLE) {
					continue;
				}
				if (wait.asked && a_now - *wait.asked < ASK_AGAIN) {
					continue;
				}
				wait.asked = a_now;
				act.switchOn[i] = true;
			}
			if (a_look.enablerOff && (!enableAsked || a_now - *enableAsked >= ASK_AGAIN)) {
				enableAsked = a_now;
				act.enable = true;
			}
			// Last of all. With the global set the terminal no longer offers the switch, so a player who left the session before
			// every button here was on would have no way to switch it on.
			act.setGlobal = allOn && a_look.globalUnset;
			return act;
		}

	private:
		struct Wait
		{
			std::optional<Clock::time_point> since;  // loaded since
			std::optional<Clock::time_point> asked;
			bool                             worked = false;  // seen working this session: one that is off again was switched off here, and stays off
		};
		std::array<Wait, MAX_BUTTONS>    waits;
		std::optional<Clock::time_point> enableAsked;
		bool                             on = false;    // in the session
		bool                             told = false;  // by us
	};
}
