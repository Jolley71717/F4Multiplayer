#include "game/Hotkeys.h"

#include "Config.h"
#include "Platform.h"
#include "game/GameKeys.h"
#include "game/GameStop.h"
#include "game/KeyWatch.h"
#include "game/OpenMenus.h"
#include "game/PingKey.h"
#include "game/UiPages.h"
#include "game/UiSettingsRows.h"
#include "net/ModDiff.h"

#include <algorithm>
#include <array>

// user32/kernel32 (windows.h clashes with CommonLibF4's names).
extern "C" {
__declspec(dllimport) void* __stdcall GetForegroundWindow();
__declspec(dllimport) void* __stdcall GetActiveWindow();
__declspec(dllimport) unsigned long __stdcall GetWindowThreadProcessId(void* a_window, unsigned long* a_processId);
__declspec(dllimport) unsigned long __stdcall GetCurrentProcessId();
__declspec(dllimport) short __stdcall GetAsyncKeyState(int a_key);
}

namespace Hotkeys
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		constexpr auto HOLD_TIME = 1s;

		struct Key
		{
			bool              down = false;      // the teleport key: a press that began in play and is still held
			bool              physical = false;  // down at all
			bool              held = false;      // the hold action fired for this press
			Clock::time_point since{};
			int               logged = 0;        // presses written to the log (the first few: LOGGED_PRESSES)
		};

		// Each hotkey's first presses go to the log, taken or not and why: "F1 does nothing" is then one look at
		// the log (the key never seen at all, or seen and blocked by focus or a menu). A key, not what was typed.
		constexpr int LOGGED_PRESSES = 3;

		Key menu;
		Key list;
		Key teleport;
		Key ping;
		PingGestures::PolledKey pingTouch;  // what its taps and holds come to
		Key where;
		Key chat;
		Key together;
		PingGestures::PolledKey togetherTouch;
		Key emotePoint;
		Key emoteCheer;
		Key emoteClap;
		Key devHud;
		bool devHudShared = false;  // its key is another of ours: said once

		// For Describe: how often Poll ran, and the last actions it produced.
		std::uint64_t polls = 0;
		std::uint64_t actionsFired = 0;
		std::uint64_t blockedPresses = 0;  // a hotkey went down while focus, a menu or a chord blocked it

		KeyWatch::Watch keyWatch;

		std::mutex          askedLock;
		std::vector<Action> asked;  // by the dev channel (Press)

		enum class Focus
		{
			kOurs,
			kNone,         // no window is in front at all
			kOther,        // another program's window is
			kWineActive,   // Wine with no foreground window, but the game's thread has its window active (see GameFocus)
		};

		Focus GameFocus()
		{
			const auto window = GetForegroundWindow();
			if (!window) {
				// Windows has no foreground window only for a moment (a switch between windows). Wine can have none while
				// the game is played (a compositor that never tells it which window is in front): there the game's own
				// thread is asked whether its window is active. Poll runs on that thread; elsewhere it answers no.
				return Platform::UnderWine() && GetActiveWindow() ? Focus::kWineActive : Focus::kNone;
			}
			unsigned long pid = 0;
			GetWindowThreadProcessId(window, &pid);
			return pid == GetCurrentProcessId() ? Focus::kOurs : Focus::kOther;
		}

		bool GameHasFocus()
		{
			const auto focus = GameFocus();
			if (focus == Focus::kWineActive) {
				static bool told = false;
				if (!std::exchange(told, true)) {
					REX::INFO("Hotkeys: Wine has no window in front; the game's window counts as in front while its thread has it active");
				}
			}
			return focus == Focus::kOurs || focus == Focus::kWineActive;
		}

		std::string_view FocusName(Focus a_focus)
		{
			switch (a_focus) {
			case Focus::kNone:
				return "no window is in front";
			case Focus::kOther:
				return "another program's window is in front";
			default:
				return "the game is in front";
			}
		}

		bool MenuOpen()
		{
			// The multiplayer menu doesn't stop the game in a session, but its keys are still not for playing.
			return GameStop::Now() || OpenMenus::AnyOpen({ OpenMenus::Menu::kConsole, OpenMenus::Menu::kMultiplayer });
		}

		bool IsDown(std::uint32_t a_vk)
		{
			return a_vk != 0 && a_vk < 256 && (GetAsyncKeyState(static_cast<int>(a_vk)) & 0x8000) != 0;
		}

		// Whether it went down since this was last asked for it: a tap within one frame is never seen down. IsDown asks the
		// same, so this comes first.
		bool PressedSince(std::uint32_t a_vk)
		{
			return a_vk != 0 && a_vk < 256 && (GetAsyncKeyState(static_cast<int>(a_vk)) & 0x0001) != 0;
		}

		// Why a hotkey that went down was not taken, for the log.
		std::string Blocked(bool a_chord)
		{
			const auto focus = GameFocus();
			if (focus != Focus::kOurs && focus != Focus::kWineActive) {
				return std::string{ FocusName(focus) };
			}
			if (a_chord) {
				return "Alt, Ctrl or Win is held with it";
			}
			const auto mode = GameStop::MenuMode();
			if (!mode) {
				return "the game's UI isn't there yet";
			}
			if (OpenMenus::Open(OpenMenus::Menu::kConsole)) {
				return "the console is open";
			}
			return std::format("a menu is open (menu mode {})", *mode);
		}

		// How the keys are read, once, with the first Poll.
		void LogMethod()
		{
			const auto& settings = Config::Get();
			REX::INFO("Hotkeys: read with GetAsyncKeyState while the game's window is in front and no menu is open{}; menu {}, player list {}, teleport {}, ping {}",
				Platform::UnderWine() ? " (Wine)" : "", ModDiff::KeyName(settings.keyMenu), ModDiff::KeyName(settings.keyPlayerList), ModDiff::KeyName(settings.keyTeleport),
				ModDiff::KeyName(settings.keyPing));
		}

		// Keys a player in play presses sooner or later (see KeyWatch): W, A, S, D, Space, E, the mouse buttons.
		bool AnyPlayKeyDown()
		{
			constexpr std::uint32_t KEYS[] = { 'W', 'A', 'S', 'D', 0x20, 'E', 0x01, 0x02 };
			return std::ranges::any_of(KEYS, IsDown);
		}

		void WatchKeys(bool a_inPlay, bool a_hotkeyDown)
		{
			switch (keyWatch.Tick(Clock::now(), a_inPlay, a_hotkeyDown || AnyPlayKeyDown())) {
			case KeyWatch::Event::kNothingSeen:
				REX::WARN("Hotkeys: in {} s of play, not one key was seen down (W A S D, Space, E, the mouse buttons, the hotkeys): the key reads "
						  "don't reach the mod here, so F1 and the other hotkeys do nothing{}. Unless you played with a controller all along",
					std::chrono::duration_cast<std::chrono::seconds>(KeyWatch::Watch::LIMIT).count(),
					Platform::UnderWine() ? " (Wine: try a newer Proton, 9 or later)" : "");
				break;
			case KeyWatch::Event::kSeenAfterAll:
				REX::INFO("Hotkeys: a key was seen down after all; the key reads work");
				break;
			default:
				break;
			}
		}
	}

	std::vector<Action> Poll()
	{
		std::vector<Action> actions;
		const auto&         settings = Config::Get();
		const bool          active = GameHasFocus() && !MenuOpen();
		// A chord with Alt, Ctrl or Win belongs to something else (Alt+F9 is ShadowPlay's record key): not ours.
		const bool          chord = IsDown(0x12) || IsDown(0x11) || IsDown(0x5B) || IsDown(0x5C);
		const auto          now = Clock::now();
		if (polls++ == 0) {
			LogMethod();
		}
		GameKeys::LogOurs();
		bool anyHotkey = false;

		// Whether the key went down now, and is ours to take.
		const auto pressed = [&](Key& a_key, std::uint32_t a_vk, std::string_view a_name) {
			const bool physical = IsDown(a_vk);
			const bool down = active && !chord && physical;
			anyHotkey |= physical;
			// Not while a box takes text: the key is then a letter of a line or a password.
			if (physical && !a_key.physical && a_key.logged < LOGGED_PRESSES && !UiPages::TakesText()) {
				++a_key.logged;
				if (down) {
					REX::INFO("Hotkeys: {} ({}) pressed: taken", a_name, ModDiff::KeyName(a_vk));
				} else {
					REX::INFO("Hotkeys: {} ({}) pressed, not taken: {}", a_name, ModDiff::KeyName(a_vk), Blocked(chord));
				}
			}
			// As it goes down, not when what blocked it ends with the key still held: the menu key that closes our menu would open it again.
			const bool fresh = down && !a_key.physical;
			if (physical && !a_key.physical && !down) {
				++blockedPresses;  // Describe says why
			}
			a_key.physical = physical;
			return fresh;
		};
		// Fires when the key goes down.
		const auto press = [&](Key& a_key, std::uint32_t a_vk, Action a_action, std::string_view a_name) {
			if (pressed(a_key, a_vk, a_name)) {
				actions.push_back(a_action);
			}
		};
		press(menu, settings.keyMenu, Action::kMenu, "menu");
		press(list, settings.keyPlayerList, Action::kPlayerList, "player list");
		// Ping: a tap, a second tap and a hold mean different things.
		{
			const bool since = PressedSince(settings.keyPing) && polls > 1;  // the first look has no last one
			(void)pressed(ping, settings.keyPing, "ping");
			if (const auto touch = pingTouch.Look(ping.physical, since, active && !chord, now)) {
				actions.push_back(touch->again ? Action::kPingEnemy : touch->meaning == PingGestures::Meaning::kGoing ? Action::kPingGoing : Action::kPing);
			}
		}
		press(where, settings.keyWhere, Action::kWhere, "where");
		press(chat, settings.keyChat, Action::kChat, "chat");
		{
			const bool since = PressedSince(settings.keyTogether) && polls > 1;
			(void)pressed(together, settings.keyTogether, "together");
			if (const auto touch = togetherTouch.Look(together.physical, since, active && !chord, now); touch && !touch->again) {
				actions.push_back(touch->meaning == PingGestures::Meaning::kGoing ? Action::kTogetherList : Action::kTogether);
			}
		}
		press(emotePoint, settings.keyEmotePoint, Action::kEmotePoint, "emote point");
		press(emoteCheer, settings.keyEmoteCheer, Action::kEmoteCheer, "emote cheer");
		press(emoteClap, settings.keyEmoteClap, Action::kEmoteClap, "emote clap");
		// Not when another of our keys has it: an ini from before 0.8.5 has the clap on F11.
		if (const auto vk = settings.keyDevHud; vk != 0) {
			if (!UiSettingsRows::SharedKey(settings, &Config::Settings::keyDevHud)) {
				press(devHud, vk, Action::kDevHud, "developer HUD");
			} else if (!devHudShared) {
				devHudShared = true;
				REX::WARN("Hotkeys: the developer HUD's key ({}) is another of ours too: only that one works", ModDiff::KeyName(vk));
			}
		}

		// Teleport: a tap picks, a hold goes.
		const bool teleportPhysical = IsDown(settings.keyTeleport);
		anyHotkey |= teleportPhysical;
		// A press counts only from when the key goes down, as for the others: not when a menu closes with it still held.
		if (active && teleportPhysical && !teleport.physical) {
			teleport.down = true;
			teleport.since = now;
			teleport.held = false;
		} else if (teleport.down && !(active && teleportPhysical)) {
			if (active && !teleport.held) {
				actions.push_back(Action::kTeleportPick);
			}
			teleport.down = false;
		} else if (teleport.down && !teleport.held && now - teleport.since >= HOLD_TIME) {
			teleport.held = true;
			actions.push_back(Action::kTeleportGo);
		}
		teleport.physical = teleportPhysical;
		if (std::scoped_lock l{ askedLock }; !asked.empty() && !MenuOpen()) {
			actions.insert(actions.end(), asked.begin(), asked.end());
			asked.clear();
		}
		actionsFired += actions.size();
		WatchKeys(active, anyHotkey);
		return actions;
	}

	bool Press(std::string_view a_name)
	{
		constexpr std::pair<std::string_view, Action> NAMES[] = { { "chat", Action::kChat }, { "together", Action::kTogether }, { "togetherlist", Action::kTogetherList } };
		const auto                                     it = std::ranges::find(NAMES, a_name, [](const auto& a_entry) { return a_entry.first; });
		if (it == std::end(NAMES)) {
			return false;
		}
		std::scoped_lock l{ askedLock };
		asked.push_back(it->second);
		return true;
	}

	bool Held(std::uint32_t a_vk)
	{
		return IsDown(a_vk) && GameHasFocus();
	}

	bool GameInFront()
	{
		return GameHasFocus();
	}

	std::string Describe()
	{
		const auto&                    settings = Config::Get();
		const auto                     mode = GameStop::MenuMode();
		const auto                     key = [](const char* a_name, std::uint32_t a_vk) {
			return std::format(" {}={:02X}{}", a_name, a_vk, IsDown(a_vk) ? "(down)" : "");
		};
		return std::format("hotkeys: focus={} ({}) menuMode={} console={} chord: alt={} ctrl={} win={} polls={} fired={} blocked={} keysSeen={} keys:",
				   GameHasFocus(), FocusName(GameFocus()), mode ? static_cast<int>(*mode) : -1, OpenMenus::Open(OpenMenus::Menu::kConsole), IsDown(0x12),
				   IsDown(0x11), IsDown(0x5B) || IsDown(0x5C), polls, actionsFired, blockedPresses, keyWatch.Seen()) +
		       key("menu", settings.keyMenu) + key("list", settings.keyPlayerList) + key("teleport", settings.keyTeleport) + key("ping", settings.keyPing) + key("where", settings.keyWhere) + key("chat", settings.keyChat) + key("together", settings.keyTogether) + key("devhud", settings.keyDevHud) + key("voice", settings.keyVoice);
	}
}
