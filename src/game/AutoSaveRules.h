#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The mod's own autosaves, what the player is told a death does, and what the log says of each save and load, kept
// free of the game so it can be tested (AutoSave.cpp and Downed.cpp do what this answers).
//
// When the player dies, Fallout 4 loads the newest save of that character. In a session that save was often ten
// minutes old or more: the teleport key moves the player with coc or cow, which the engine does not count as travel,
// so the autosave a load door or fast travel makes never came. A bleed-out then took the player back that far, while
// the world, caught up from the session after the load, looked current: to the player, "the mod gave me an old save".
// So:
// - landing after a teleport into a friend's cell or worldspace, or across the worldspace both are in, is travel: an
//   autosave, when the player's own game setting for travel autosaves (bSaveOnTravel, Settings > Gameplay) is on;
// - with the host's bSaveOnDown, going down makes an autosave too, so a bleed-out loads the moment the player went
//   down (a save made while down loads fine: Downed::OnGameLoaded stands the player up as if helped);
// - never in Survival, where the game saves only in a bed, and none within MIN_GAP of the last save of any kind, so a
//   string of teleports does not stop the game for a save each time;
// - never of a dead player, and no travel autosave of a downed one. The engine makes an autosave asked for at its next
//   chance, which may be later (in a fight, say): one it still holds when the player goes down, is about to bleed out,
//   or is dead is taken off its queue (AutoSave.cpp), so the newest save is never one a death would load into a death;
// - no save at all while the player is down, but the rule's own autosave as they go down (SaveGate, below): a save made
//   while down would make a bleed-out a free revive.
namespace AutoSaveRules
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	inline constexpr auto MIN_GAP = 60s;      // no autosave of ours within this long of the last save began
	inline constexpr auto ANSWER_TIME = 10s;  // a save that begins within this long of our request is ours
	// A move within the worldspace the player is in (no coc or cow, no loading screen): the autosave waits this long,
	// for the cells around the new place to load first.
	inline constexpr auto LANDING_SETTLE = 3s;
	inline constexpr float TRAVEL_DISTANCE = 4096.0f;  // an exterior cell: a move within one worldspace this far is travel

	// Whether a teleport to a friend is travel, as a load door or fast travel would be: into another cell or worldspace
	// (a coc or cow), or across the worldspace both are in, farther than an exterior cell (most teleports: both outside).
	// A hop within one interior, or to a friend a few steps away outside, is not.
	constexpr bool TeleportIsTravel(bool a_sameSpace, bool a_interior, float a_distance)
	{
		return !a_sameSpace || (!a_interior && a_distance >= TRAVEL_DISTANCE);
	}

	enum class Why
	{
		kNone,      // not one of ours: the player's, or the game's own
		kTeleport,  // landing after the teleport key's coc or cow
		kDown,      // going down, with the host's bSaveOnDown
	};

	// Whose a save is, for the log.
	constexpr std::string_view WhyName(Why a_why)
	{
		switch (a_why) {
		case Why::kTeleport:
			return "the mod's autosave after a teleport";
		case Why::kDown:
			return "the mod's autosave on going down";
		default:
			return "the player's or the game's";
		}
	}

	// What the game shows when an autosave of ours could be made.
	struct Facts
	{
		bool survival = false;      // Survival difficulty: the game saves only in a bed
		bool saveOnTravel = false;  // the player's own setting for travel autosaves (bSaveOnTravel)
		bool saveOnDown = false;    // the host's rule (bSaveOnDown)
		bool down = false;          // the player is down, or getting up (Downed::IsDown)
		bool dead = false;          // the player is dead
	};

	// Whether the game should make an autosave for a_why, by its settings and the rules (the gap is the Book's). A dead
	// player is never saved: the death's load would take that save for the newest. A downed one gets no travel autosave
	// either: only the host's bSaveOnDown saves a player down (Downed stands up a player loaded down).
	constexpr bool Wanted(Why a_why, const Facts& a_facts)
	{
		if (a_facts.survival || a_facts.dead) {
			return false;
		}
		switch (a_why) {
		case Why::kTeleport:
			return a_facts.saveOnTravel && !a_facts.down;
		case Why::kDown:
			return a_facts.saveOnDown;
		default:
			return false;
		}
	}

	enum class Asked
	{
		kYes,        // ask the game for an autosave now
		kNotWanted,  // the setting or the rule is off, or Survival
		kTooSoon,    // a save began within MIN_GAP
		kWaiting,    // one asked for a moment ago has not begun yet
	};

	// The saves this game began, and the autosave of ours asked for and not begun yet.
	class Book
	{
	public:
		Asked Ask(Why a_why, const Facts& a_facts, Clock::time_point a_now)
		{
			if (!Wanted(a_why, a_facts)) {
				return Asked::kNotWanted;
			}
			if (asked != Why::kNone && a_now - askedAt < ANSWER_TIME) {
				return Asked::kWaiting;
			}
			if (lastSave && a_now - *lastSave < MIN_GAP) {
				++tooSoon;
				return Asked::kTooSoon;
			}
			asked = a_why;
			askedAt = a_now;
			++asks;
			return Asked::kYes;
		}

		// A save begins: ours (and why), when we asked for one within ANSWER_TIME; otherwise the player's or the game's.
		Why Began(Clock::time_point a_now)
		{
			lastSave = a_now;
			const auto ours = asked != Why::kNone && a_now - askedAt < ANSWER_TIME ? asked : Why::kNone;
			asked = Why::kNone;
			if (ours != Why::kNone) {
				++made;
			}
			return ours;
		}

		// Our request that the game answered with no save within ANSWER_TIME, once (for the log); kNone otherwise.
		Why Unanswered(Clock::time_point a_now)
		{
			if (asked == Why::kNone || a_now - askedAt < ANSWER_TIME) {
				return Why::kNone;
			}
			++unanswered;
			return std::exchange(asked, Why::kNone);
		}

		// The autosave asked for is taken back before it began (the player went down, or is dying): it is no longer
		// awaited, and a save that begins after is not taken for it. What was asked; kNone when nothing was.
		Why Withdraw()
		{
			const auto was = std::exchange(asked, Why::kNone);
			if (was != Why::kNone) {
				++withdrawn;
			}
			return was;
		}

		// How long ago the last save began; nullopt before the first.
		[[nodiscard]] std::optional<Clock::duration> SinceSave(Clock::time_point a_now) const
		{
			return lastSave ? std::optional<Clock::duration>{ a_now - *lastSave } : std::nullopt;
		}

		std::uint32_t asks = 0;        // autosaves asked for
		std::uint32_t made = 0;        // of those, begun
		std::uint32_t unanswered = 0;  // of those, never begun
		std::uint32_t tooSoon = 0;     // not asked for: a save had just been made
		std::uint32_t withdrawn = 0;   // of those asked for, taken back before they began

	private:
		std::optional<Clock::time_point> lastSave;
		Why                              asked = Why::kNone;
		Clock::time_point                askedAt{};
	};

	// A save's name as the log may hold it. The engine names a save
	// "<kind><n>_<character ID>_<0 or 1>_<character name in hex>_<location>_<play time>_<date and time>_<n>_<n>" (with
	// ".fos" on its file): the character's name is the player's own choice, often their own name, so the log keeps the
	// kind, the location and the date only: "Autosave3 (Concord, 2026-10-26 21:14:05)". a_raw is F4SE's message data, a
	// name, a file name or a whole path, maybe ending in NULs. Of a name in another form only its length is told.
	inline std::string Label(std::string_view a_raw)
	{
		auto name = a_raw.substr(0, a_raw.find('\0'));
		if (const auto slash = name.find_last_of("/\\"); slash != std::string_view::npos) {
			name.remove_prefix(slash + 1);
		}
		if (name.size() >= 4) {
			auto extension = std::string{ name.substr(name.size() - 4) };
			std::ranges::transform(extension, extension.begin(), [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
			if (extension == ".fos") {
				name.remove_suffix(4);
			}
		}
		if (name.empty()) {
			return "(no name)";
		}
		std::vector<std::string_view> parts;
		for (std::size_t start = 0;;) {
			const auto end = name.find('_', start);
			parts.push_back(name.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
			if (end == std::string_view::npos) {
				break;
			}
			start = end + 1;
		}
		const auto all = [](std::string_view a_part, auto a_test) {
			return !a_part.empty() && std::ranges::all_of(a_part, [&](char a_c) { return a_test(static_cast<unsigned char>(a_c)) != 0; });
		};
		const auto hex = [](unsigned char a_c) { return std::isxdigit(a_c); };
		const auto digit = [](unsigned char a_c) { return std::isdigit(a_c); };
		// The kind: Save, Autosave, Quicksave or Exitsave, and its number. A name in another form (another mod's) could
		// hold anything, the player's name too, so none of it is logged.
		const auto kind = parts[0];
		const auto letters = kind.substr(0, kind.find_first_of("0123456789"));
		const auto number = kind.substr(letters.size());
		std::string lower{ letters };
		std::ranges::transform(lower, lower.begin(), [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
		const bool known = (lower == "save" || lower == "autosave" || lower == "quicksave" || lower == "exitsave") && (number.empty() || all(number, digit));
		if (!known || parts.size() < 9 || !all(parts[1], hex) || !all(parts[3], hex)) {
			return std::format("a save named in another form ({} characters)", name.size());
		}
		const auto when = parts[parts.size() - 3];
		std::string location;
		for (std::size_t i = 4; i + 4 < parts.size(); ++i) {
			location += (location.empty() ? "" : "_") + std::string{ parts[i] };
		}
		if (location.empty()) {
			location = "no location";
		}
		if (when.size() != 14 || !all(when, digit)) {
			return std::format("{} ({})", kind, location);
		}
		return std::format("{} ({}, {}-{}-{} {}:{}:{})", kind, location, when.substr(0, 4), when.substr(4, 2), when.substr(6, 2), when.substr(8, 2),
			when.substr(10, 2), when.substr(12, 2));
	}

	// The player's own setting for travel autosaves, which the game keeps in Fallout4Prefs.ini under [MAIN] next to
	// bSaveOnRest, bSaveOnWait and bSaveOnPause ("bSaveOnTravel=1"), not under [SaveGame]. Its collections key a
	// setting "name:Section", and a lookup that guesses the section finds nothing: the first build asked for
	// "bSaveOnTravel:SaveGame", took the null for "off" and never made a travel autosave. So the setting is found by
	// its name in any section, [MAIN] first, and one that is not there at all is the game's default (on), not off. The
	// Prefs collection holds it with no section at all ("bSaveOnTravel"), so the bare name counts too.
	inline constexpr std::string_view TRAVEL_SETTING = "bSaveOnTravel";
	inline constexpr std::string_view TRAVEL_SECTION = "MAIN";
	inline constexpr bool             TRAVEL_DEFAULT = true;  // the game's own: all four bSaveOn... settings ship on

	// Which of a_keys ("name:Section" as the game keys an ini setting) is a_name: the one in a_section if there is one,
	// else one with no section that is exactly a_name (how the Prefs collection keys it), else the first in another
	// section. Name and section compare without regard to case; a name that merely starts with a_name is not it.
	// nullopt: no such setting.
	inline std::optional<std::size_t> FindSetting(const std::vector<std::string_view>& a_keys, std::string_view a_name, std::string_view a_section)
	{
		const auto same = [](std::string_view a_a, std::string_view a_b) {
			return std::ranges::equal(a_a, a_b, [](unsigned char a_x, unsigned char a_y) { return std::tolower(a_x) == std::tolower(a_y); });
		};
		std::optional<std::size_t> bare;
		std::optional<std::size_t> other;
		for (std::size_t i = 0; i < a_keys.size(); ++i) {
			const auto colon = a_keys[i].find(':');
			if (colon == std::string_view::npos) {
				if (!bare && same(a_keys[i], a_name)) {
					bare = i;
				}
				continue;
			}
			if (!same(a_keys[i].substr(0, colon), a_name)) {
				continue;
			}
			if (same(a_keys[i].substr(colon + 1), a_section)) {
				return i;
			}
			if (!other) {
				other = i;
			}
		}
		return bare ? bare : other;
	}

	// The value of a yes-or-no key in an ini file's text, as the player's Fallout4Prefs.ini holds it ("[MAIN]" then
	// "bSaveOnTravel=1"): section and key without regard to case, spaces around the key and the value ignored, a line
	// starting with ; or # a comment, CRLF or LF, a leading byte order mark. The first of the key in its section counts, as
	// Windows reads an ini. 0 and false are off, any other number and true are on; a key that is not there, or holds
	// anything else, is nullopt. The game's Prefs collection holds this setting under its bare name, which is found
	// first; the file is the fallback when the collection does not give it.
	inline std::optional<bool> IniBool(std::string_view a_text, std::string_view a_section, std::string_view a_key)
	{
		const auto lower = [](std::string_view a_s) {
			std::string out{ a_s };
			std::ranges::transform(out, out.begin(), [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
			return out;
		};
		const auto trim = [](std::string_view a_s) {
			while (!a_s.empty() && std::isspace(static_cast<unsigned char>(a_s.front()))) {
				a_s.remove_prefix(1);
			}
			while (!a_s.empty() && std::isspace(static_cast<unsigned char>(a_s.back()))) {
				a_s.remove_suffix(1);
			}
			return a_s;
		};
		if (a_text.starts_with("\xEF\xBB\xBF")) {
			a_text.remove_prefix(3);
		}
		const auto section = lower(a_section);
		const auto key = lower(a_key);
		bool       in = false;
		for (std::size_t start = 0; start <= a_text.size();) {
			auto end = a_text.find('\n', start);
			if (end == std::string_view::npos) {
				end = a_text.size();
			}
			const auto line = trim(a_text.substr(start, end - start));
			start = end + 1;
			if (line.empty() || line.front() == ';' || line.front() == '#') {
				continue;
			}
			if (line.front() == '[') {
				const auto close = line.find(']');
				in = close != std::string_view::npos && lower(trim(line.substr(1, close - 1))) == section;
				continue;
			}
			const auto equals = line.find('=');
			if (!in || equals == std::string_view::npos || lower(trim(line.substr(0, equals))) != key) {
				continue;
			}
			const auto value = lower(trim(line.substr(equals + 1)));
			if (value == "true") {
				return true;
			}
			if (value == "false") {
				return false;
			}
			if (value.empty() || !std::ranges::all_of(value, [](unsigned char a_c) { return std::isdigit(a_c) != 0; })) {
				return std::nullopt;
			}
			return value.find_first_not_of('0') != std::string::npos;
		}
		return std::nullopt;
	}

	enum class Source
	{
		kGame,       // the game's own setting, as it is now
		kPrefsFile,  // Fallout4Prefs.ini, where the player's choice is written
		kDefault,    // found in neither: the game's default
	};

	struct Travel
	{
		bool   on = TRAVEL_DEFAULT;
		Source source = Source::kDefault;
	};

	// The player's travel autosave setting from what could be read: the game's own setting when its collections hold it,
	// else the Prefs ini's value, else the game's default (on: a setting nobody could read is not one the player turned off).
	constexpr Travel ResolveTravel(std::optional<bool> a_game, std::optional<bool> a_file)
	{
		if (a_game) {
			return { *a_game, Source::kGame };
		}
		if (a_file) {
			return { *a_file, Source::kPrefsFile };
		}
		return {};
	}

	constexpr std::string_view SourceName(Source a_source)
	{
		switch (a_source) {
		case Source::kGame:
			return "the game's settings";
		case Source::kPrefsFile:
			return "Fallout4Prefs.ini";
		default:
			return "not found anywhere, the game's default";
		}
	}

	// ---- No save while down ----
	//
	// A bleed-out kills the player and the game loads their newest save. A save made while they are down loads with them
	// down, and Downed stands them up on the spot as if helped: a free revive. So while the player is down in a session
	// (down, helped and getting up, or bled out and not yet loaded: Downed::HoldsSaves; a down exists only in a session)
	// the game makes no save at all: the player's quicksave and the pause menu's, the console's, an exit save, and the
	// game's own autosaves (timed, on travel, wait, rest or pause, a script's). The one exception is the host's
	// bSaveOnDown: the autosave asked for as the player goes down (a checkpoint, the rule's whole point) goes through,
	// once. "Down" ends the moment they stand: in the cooldown after a help-up they save as ever.
	//
	// Where (Fallout4.exe 1.11.240, AutoSave.cpp): every save is written by BGSSaveLoadManager::SaveGame (+BF9330, id
	// 2228036), which first asks BGSSaveLoadManager::IsSavingAllowed (+BFB3A0, id 2228045) at +0x25, before F4SE's
	// pre-save message; on a no it returns false and makes nothing (the engine's own refusal, as while the player is
	// AI-driven, FriendBotPlan.h). That one ask is the gate. Which save it is comes from SaveGame's caller in the save
	// manager's update (+BFED40, id 2228083), which turns the queued tasks into saves: the autosave's commit (task 0x200,
	// set three frames after a kAutoSave, which every autosave is: ours, the game's, a script's) calls it at +0x154, the
	// quicksave's (0x400, three frames after F5's kQuickSave) at +0x219, save-and-quit's (0x4000, 0x10000) at +0x2B3 and
	// +0x335; the manager's own quicksave and autosave made at once, not queued (+BFAFD0 id 2228041 at +0x5E, +BFB1F0 id
	// 2228043 at +0xE4), are a quicksave and an autosave too. Any other caller (the pause menu's save, the console's, a
	// forced save) is "another". A save that began
	// before the player went down is a save of them up: kept. One queued then and made after goes through the gate then.
	enum class SaveKind
	{
		kAutosave,   // the autosave's commit: the game's own, a script's, or ours (after a teleport, on going down)
		kQuicksave,  // F5
		kExitSave,   // save and quit
		kOther,      // the pause menu's save, the console's, a forced save: any other
	};

	constexpr std::string_view KindName(SaveKind a_kind)
	{
		switch (a_kind) {
		case SaveKind::kAutosave:
			return "an autosave";
		case SaveKind::kQuicksave:
			return "a quicksave";
		case SaveKind::kExitSave:
			return "an exit save";
		default:
			return "a save (the pause menu's, the console's or another)";
		}
	}

	enum class Gate
	{
		kAllow,     // not down: the game saves as ever
		kDownSave,  // down, and this is the autosave the host's bSaveOnDown asked for as they went down
		kRefuse,    // down: no save
	};

	// Whether the game may make a save of kind a_kind: a_down, the player is down in a session (Downed::HoldsSaves);
	// a_downSaveAsked, the host's bSaveOnDown asked for the autosave as they went down and none has been let through since
	// (SaveHold). Only an autosave can be that one: the rule asks the engine for an autosave, and any autosave of the down
	// is its, so a game's own autosave asked for at the same moment is the same single save.
	constexpr Gate SaveGate(SaveKind a_kind, bool a_down, bool a_downSaveAsked)
	{
		if (!a_down) {
			return Gate::kAllow;
		}
		return a_kind == SaveKind::kAutosave && a_downSaveAsked ? Gate::kDownSave : Gate::kRefuse;
	}

	// Whether the file a save was to replace is forgotten (a_written: SaveGame goes on to write the save). Before SaveGame,
	// its caller names the file the new save replaces in BGSSaveLoadManager::savefileNameToDelete (+0xE0): the quicksave,
	// the oldest autosave of the rotation, the last exit save. SaveGame deletes that file once the new one is written, and
	// clears the name; refused at its first check it returns with the name still set, and its next save of any kind (one
	// that names nothing to replace: the pause menu's, the console's) deleted that file. So every refusal forgets it,
	// the engine's own as well as the gate's: nothing was written to take its place.
	constexpr bool ForgetsReplaced(bool a_written)
	{
		return !a_written;
	}

	// Whether the save manager's update, after save and quit, keeps the last exit save's name rather than record the one it
	// just saved under (exitsaveFileName, +0x120: what the next exit save replaces). It records it whatever SaveGame
	// answered: an exit save refused while down would leave the real last exit save's file behind for good.
	constexpr bool KeepsLastExitName(SaveKind a_kind, bool a_written)
	{
		return a_kind == SaveKind::kExitSave && !a_written;
	}

	inline constexpr auto REFUSED_TELL_EVERY = 3s;  // "You can't save while you're down", at most this often

	// The gate's state: the rule's one autosave of a down, and when the player was last told of a refusal. Granted when
	// the rule's autosave is asked for as the player goes down, used by the first autosave let through, revoked when it
	// is taken back (they bleed out) or the player is up again: one autosave a down, at most, and only by the rule.
	class SaveHold
	{
	public:
		struct Answer
		{
			Gate gate = Gate::kAllow;
			bool tell = false;            // tell the player on the HUD that the save was refused
			bool forgetReplaced = false;  // forget the file the save was to replace (ForgetsReplaced)
		};

		void Grant() { downSaveAsked = true; }
		void Revoke() { downSaveAsked = false; }
		[[nodiscard]] bool Granted() const { return downSaveAsked; }

		// A save of a_kind asks to begin. The player is told of a refused save they asked for, at most once a
		// REFUSED_TELL_EVERY; not of an autosave, which they did not ask for (opening the Pip-Boy or pausing can make one).
		Answer Check(SaveKind a_kind, bool a_down, Clock::time_point a_now)
		{
			Answer answer{ SaveGate(a_kind, a_down, downSaveAsked) };
			answer.forgetReplaced = ForgetsReplaced(answer.gate != Gate::kRefuse);
			if (answer.gate == Gate::kDownSave) {
				downSaveAsked = false;
				++letThrough;
			} else if (answer.gate == Gate::kRefuse) {
				++refused;
				answer.tell = a_kind != SaveKind::kAutosave && (!toldAt || a_now - *toldAt >= REFUSED_TELL_EVERY);
				if (answer.tell) {
					toldAt = a_now;
				}
			}
			return answer;
		}

		std::uint32_t refused = 0;     // saves refused while down
		std::uint32_t letThrough = 0;  // the rule's autosaves let through while down

	private:
		bool                             downSaveAsked = false;
		std::optional<Clock::time_point> toldAt;
	};

	// What the player is told of what a death does (Fallout 4 loads their newest save, which in a session can be many
	// minutes old), at the moments it is near: they just went down and bleed out if nobody comes; they were helped up
	// for the last time for now, or into the host's cooldown, so the next lethal hit kills; or they joined a session
	// whose host turned revives off. The text key; empty, nothing to tell.
	struct Moment
	{
		bool wentDown = false;     // "You're down!"
		bool lastRevive = false;   // helped up, and that was the last revive for now
		int  cooldownSeconds = -1; // helped up, and for this long a lethal hit kills
		bool reviveOff = false;    // welcomed into a session with the host's bRevive off
	};

	constexpr std::string_view DeathWarning(const Moment& a_moment)
	{
		if (a_moment.wentDown) {
			return "down.bleed_out_loads_save";
		}
		if (a_moment.lastRevive || a_moment.cooldownSeconds > 0 || a_moment.reviveOff) {
			return "down.death_loads_save";
		}
		return {};
	}

	// ---- why the game refuses a save ----
	//
	// Everything BGSSaveLoadManager::IsSavingAllowed (+BFB3A0, id 2228045) reads, in its order, each a reason to say no.
	// It answers only yes or no, and whoever asked (the pause menu greys its row out, F5 does nothing) says nothing of why.
	enum class NoSave : std::uint32_t
	{
		kNoPlayer = 1u << 0,        // no player yet
		kBorder = 1u << 1,          // outside the border of the map (PlayerCharacter +D6D3B0)
		kSwitchedOff = 1u << 2,     // the manager's own savingAllowed is false
		kDying = 1u << 3,           // lifeState 1 or 2
		kCharGen = 1u << 4,         // byCharGenFlag bit 0 (Game.SetInChargen's first)
		kVats = 1u << 5,            // V.A.T.S. plays back
		kMounting = 1u << 6,        // getting on or off a mount
		kPairedAnimation = 1u << 7, // in a synchronized animation
		kPipboyOpening = 1u << 8,
		kPipboyClosing = 1u << 9,
		kPipboyLowering = 1u << 10,
		kLoadDoor = 1u << 11,       // just used a load door (usingTeleportDoorTimeStamp, +D6F140)
		kAIDriven = 1u << 12,       // GetUnderAIControl
		kFurniture = 1u << 13,      // interactingState 1 or 2: about to use a piece of furniture, or using it
		kPowerArmor = 1u << 14,     // getting into or out of power armor (ExtraPowerArmor's state is not 2)
		kNoCell = 1u << 15,         // in no cell
		kCellFlag = 1u << 16,       // the cell has form flag 0x10
		kMenu = 1u << 17,           // a menu that disables saving (UI::savingDisabled)
		kSaving = 1u << 18,         // the manager's thread is busy with a save or load
		kMessageBox = 1u << 19,     // a message box is about to open
	};
	inline constexpr std::uint32_t NO_SAVE_COUNT = 20;

	constexpr std::string_view NoSaveName(NoSave a_why)
	{
		switch (a_why) {
		case NoSave::kNoPlayer:
			return "no player";
		case NoSave::kBorder:
			return "outside the border of the map";
		case NoSave::kSwitchedOff:
			return "saving is switched off in the save manager";
		case NoSave::kDying:
			return "dying or dead";
		case NoSave::kCharGen:
			return "character creation (SetInChargen)";
		case NoSave::kVats:
			return "V.A.T.S. plays back";
		case NoSave::kMounting:
			return "getting on or off a mount";
		case NoSave::kPairedAnimation:
			return "in a synchronized animation";
		case NoSave::kPipboyOpening:
			return "the Pip-Boy opens";
		case NoSave::kPipboyClosing:
			return "the Pip-Boy closes";
		case NoSave::kPipboyLowering:
			return "the Pip-Boy is lowered";
		case NoSave::kLoadDoor:
			return "just used a load door";
		case NoSave::kAIDriven:
			return "the player is AI-driven";
		case NoSave::kFurniture:
			return "using furniture";
		case NoSave::kPowerArmor:
			return "getting into or out of power armor";
		case NoSave::kNoCell:
			return "in no cell";
		case NoSave::kCellFlag:
			return "the cell has form flag 0x10";
		case NoSave::kMenu:
			return "a menu that disables saving";
		case NoSave::kSaving:
			return "a save or load still runs";
		case NoSave::kMessageBox:
			return "a message box is about to open";
		}
		return "?";
	}

	inline std::string NoSaveNames(std::uint32_t a_reasons)
	{
		std::string names;
		for (std::uint32_t i = 0; i < NO_SAVE_COUNT; ++i) {
			if (a_reasons & (1u << i)) {
				names += names.empty() ? "" : ", ";
				names += NoSaveName(static_cast<NoSave>(1u << i));
			}
		}
		return names.empty() ? "none of the reasons it has holds now" : names;
	}

	inline constexpr auto NO_SAVE_LASTS = 30s;      // refused this long without a break: worth a line though nobody tried to save
	inline constexpr auto NO_SAVE_TELL_EVERY = 5s;  // lines of refused saves, and of a lasting refusal whose reasons change

	// When a refusal gets a line. A save that was tried and refused is told at once, a repeat for the same reasons at most
	// one a NO_SAVE_TELL_EVERY. Most ways to save ask the game first and never try (the pause menu, F5), so a refusal that
	// lasts is told as well: once it has stood for NO_SAVE_LASTS, as its reasons change, and as it ends.
	class NoSaveTeller
	{
	public:
		enum class Tell
		{
			kNothing,
			kLasts,
			kChanged,
			kOver,
		};

		bool Refused(std::uint32_t a_reasons, Clock::time_point a_now)
		{
			if (refusedAt && refusedFor == a_reasons && a_now - *refusedAt < NO_SAVE_TELL_EVERY) {
				++untold;
				return false;
			}
			refusedAt = a_now;
			refusedFor = a_reasons;
			return true;
		}

		// How many refusals had no line since the last that did.
		std::uint32_t TakeUntold() { return std::exchange(untold, 0u); }

		Tell Look(std::uint32_t a_reasons, Clock::time_point a_now)
		{
			if (a_reasons == 0) {
				const bool was = toldAt.has_value();
				lasted = since ? a_now - *since : Clock::duration{};
				since.reset();
				toldAt.reset();
				return was ? Tell::kOver : Tell::kNothing;
			}
			if (!since) {
				since = a_now;
			}
			lasted = a_now - *since;
			if (toldAt ? a_reasons == toldFor || a_now - *toldAt < NO_SAVE_TELL_EVERY : lasted < NO_SAVE_LASTS) {
				return Tell::kNothing;
			}
			const auto tell = toldAt ? Tell::kChanged : Tell::kLasts;
			toldAt = a_now;
			toldFor = a_reasons;
			return tell;
		}

		[[nodiscard]] std::chrono::seconds Lasted() const { return std::chrono::duration_cast<std::chrono::seconds>(lasted); }

	private:
		std::optional<Clock::time_point> refusedAt;
		std::uint32_t                    refusedFor = 0;
		std::uint32_t                    untold = 0;
		std::optional<Clock::time_point> since;
		std::optional<Clock::time_point> toldAt;
		std::uint32_t                    toldFor = 0;
		Clock::duration                  lasted{};
	};
}
