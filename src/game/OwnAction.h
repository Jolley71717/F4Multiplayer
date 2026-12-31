#pragma once

#include "game/StageRules.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

// Friends' stages that only this game's own player's action reaches in this game: a scripted ride they board. Shadow of
// Steel's first flight (GitHub #688, seen on the rig 2026-11-29): the press of E on the quest's vertibird boards it only
// while BoS201 stands at 30 (BoSVBAliasBoardingScript: GetStage() == QuestCheckStage, then BoS201BoardGo = 1), and the
// flight scene waits for that global before it seats Danse, takes off and sets 45. Whoever boards first reports 45; set
// in the other game before its player boarded, it moved that quest past 30, their own press then set nothing, and their
// bird sat on the roof for good while the first one flew (`set BoS201BoardGo to 1` started it 40 s late).
//
// So such a stage waits here (its quest with it, other quests go on: QuestSync's kQuestWaits), and nothing of its quest
// that came after it overtakes it (StageLog::Queue sets a quest's stages in order). It waits while the quest here stands
// where the boarding works and the ride is here to board. The player's own boarding then moves the quest on in this game,
// its own scene sets the stage, and the friend's copy of it is dropped as done here. Nobody is left stuck by the wait:
// it ends, and the stage goes on to be judged as any other (StageRules::Judge), when
// - the player has ridden it for BOARD_GRACE and their own scene still hasn't set it;
// - the quest here has moved past where the boarding works (by any other stage, or the player);
// - the ride isn't here to board any more (its alias empty, the ride disabled or deleted);
// - the player has been away from the ride (farther than NEAR, or another cell or worldspace) for AWAY_FOR of play;
// - they stand beside the friend who did it, away from the ride (they followed them by the teleport key instead);
// - it has waited MAX_BOARD of play in all.
// A stage judged after the wait is judged as it is then: a mover not live any more is skipped (Shadow of Steel's 45),
// which leaves this game's own quest at 30, its own bird to board whenever the player comes back.
//
// And a friend's stage that this game's own flight sets as it ends waits while the player rides it (kAboard): Shadow of
// Steel's 90, set by the flight scene as the bird docks at the Prydwen, has Danse and the companions get out and the
// player's ghosting taken off (CompanionsShouldExitVertibird, GhostOff). From the friend who docked first it came to a
// game whose bird was still in the air. It waits until this game's own flight sets it, or the player is off the ride, or
// MAX_ABOARD of play riding. The flight's 80 (the patrol's end) is not held: from the friend it ends this game's patrol a
// little early and sends its bird to dock, which keeps the two birds together.
//
// The safety net for a ride whose quest went past the boarding all the same (a wait that ended, a save loaded past it, a
// catch-up): the global the boarding sets and the ride's scene waits for (Row::global) is written here once the player
// rides the ride with the quest past where the boarding works and the global still 0 (Repairs), as `set BoS201BoardGo
// to 1` did by hand on the rig. The flight then takes off from this game's own scene, a little late (the scene waits
// 20 s for Danse, whom only the boarding itself snaps in).
//
// Kept free of the game so it can be tested; QuestSync reads the facts and writes the log.
//
// How the rows were found, and how to find more: the ride boardings are the aliases whose scripts act on the player's
// activation only at one stage of their quest, BoSVBAliasBoardingScript (QuestCheck, QuestCheckStage, BoardingGlobal) and
// RR303PlayerSitScript (OnSit, GetStageDone checks). A scan of every quest's alias scripts in Fallout4.esm for those found
// three quests: BoS201 (stage 30, BoS201BoardGo), BoS202 (stage 20, BoS202BoardGo) and RR303 (stages 750 and 1050, its
// OnSit; its alias sets BoS201BoardGo too, which no scene of RR303 reads). The stage held is the one the boarding's own
// script or the ride's scene sets next: the scene's phase that waits on the global (GetGlobalValue) and the player riding
// (IsPlayerRiding), and the stage that phase sets (SCQS); or the stage OnSit sets. The Vertibird Signal's rides
// (VertibirdFastTravel, VertibirdPlayerRideable alone) are a misc quest, every game's own, never shared. The wider class,
// a scene of a shared quest that waits on the player and sets a stage, is found the same way: scenes whose phase
// conditions read the player (IsPlayerRiding, GetIsID Player, GetDistance to the player, a trigger the player enters)
// and the stages those phases or the scene's end set (SCQS, the end's stage), among the shared quests (QuestFilter).
// Only the boardings are rows yet: a scene that waits on the player in some other way gets a row once one is read off
// the game's files to strand a game, as these were.
namespace OwnAction
{
	using Clock = std::chrono::steady_clock;

	enum class Kind : std::uint8_t
	{
		kBoard,   // held while this game's quest stands where only its own player's boarding moves it on (Row::at)
		kAboard,  // held while this game's player rides the ride: its own flight sets it as it ends
	};

	struct Row
	{
		StageRules::File file;
		std::uint32_t    quest;   // in its file
		std::uint16_t    stage;   // the friend's stage that waits
		Kind             kind;
		std::uint16_t    at;      // kBoard: the stage the boarding needs done here
		bool             exact;   // kBoard: ... as the quest's current stage (BoSVBAliasBoardingScript reads GetStage() == QuestCheckStage)
		std::uint16_t    ride;    // the alias of the quest that holds the ride (the vertibird)
		std::uint32_t    global;  // in the same file: the global the boarding sets and the ride's scene waits for (0: none; Repairs)
		std::string_view what;
	};

	inline constexpr std::array ROWS{
		// Shadow of Steel (BoS201): the press at 30 sets BoS201BoardGo (001EB87C); the flight scene
		// BoS201_02_VertibirdFlightStage30 waits for it, then for the player riding alias 7, and sets 45 as it takes off.
		Row{ StageRules::File::kFallout4, 0x0002BF21, 45, Kind::kBoard, 30, true, 7, 0x001EB87C, "Shadow of Steel's vertibird to the Prydwen" },
		// ... and its scene's end, as the bird docks, sets 90: the companions get out, the ghosting is taken off.
		Row{ StageRules::File::kFallout4, 0x0002BF21, 90, Kind::kAboard, 0, false, 7, 0, "Shadow of Steel's vertibird docking at the Prydwen" },
		// Show No Mercy (BoS202): the press at 20 sets BoS202BoardGo (001EB87B); BoS202VertibirdScene waits for it, then for
		// the player riding alias 13, and sets 30 (fast travel off, the player ghosted) as it lifts off for Fort Strong.
		Row{ StageRules::File::kFallout4, 0x000537FF, 30, Kind::kBoard, 20, true, 13, 0x001EB87B, "Show No Mercy's vertibird to Fort Strong" },
		// ... and landing there, their own trigger sets 50, which ends the ghosting: a friend who lands first doesn't end it in flight.
		Row{ StageRules::File::kFallout4, 0x000537FF, 50, Kind::kAboard, 0, false, 13, 0, "Show No Mercy's vertibird landing at Fort Strong" },
		// Rockets' Red Glare (RR303): sitting in alias 21's vertibird with 750 done and 800 not sets 800 (RR303PlayerSitScript),
		// whose script sends the bird up; set from a friend's, it flew off without this game's player.
		Row{ StageRules::File::kFallout4, 0x00043275, 800, Kind::kBoard, 750, false, 21, 0, "Rockets' Red Glare's vertibird to the Prydwen" },
		// ... and with 1050 done and 1100 not, 1100: the escape from the Prydwen, which the same bird flies off on.
		Row{ StageRules::File::kFallout4, 0x00043275, 1100, Kind::kBoard, 1050, false, 21, 0, "Rockets' Red Glare's vertibird off the Prydwen" },
	};

	inline const Row* Find(StageRules::File a_file, std::uint32_t a_quest, std::uint16_t a_stage)
	{
		for (const auto& row : ROWS) {
			if (row.file == a_file && row.quest == a_quest && row.stage == a_stage) {
				return &row;
			}
		}
		return nullptr;
	}

	// The rows of a quest, for the safety net's look at each ride (Repairs).
	inline std::vector<const Row*> RowsOf(StageRules::File a_file, std::uint32_t a_quest)
	{
		std::vector<const Row*> rows;
		for (const auto& row : ROWS) {
			if (row.file == a_file && row.quest == a_quest) {
				rows.push_back(&row);
			}
		}
		return rows;
	}

	// The player is near the ride within this (game units, about 58 m): Shadow of Steel's roof marker, where its quickstart
	// puts the player, is 880 units from the bird. Farther, or in another cell or worldspace, they are away from it.
	inline constexpr float NEAR = 4096.0f;
	inline constexpr auto  BOARD_GRACE = std::chrono::seconds(30);  // riding this long without the stage: their own scene isn't setting it
	inline constexpr auto  AWAY_FOR = std::chrono::minutes(3);      // away from the ride this long in play: they aren't boarding it
	inline constexpr auto  MAX_BOARD = std::chrono::minutes(15);    // kBoard: the longest wait in play, wherever the player is
	inline constexpr auto  MAX_ABOARD = std::chrono::minutes(10);   // kAboard: ... riding (Shadow of Steel's flight takes about 3 min)

	inline bool Near(float a_dx, float a_dy, float a_dz)
	{
		return a_dx * a_dx + a_dy * a_dy + a_dz * a_dz <= NEAR * NEAR;
	}

	// What this game has, read at a poll, for a stage with a row.
	struct Facts
	{
		bool rideHere = false;      // the ride's alias holds a reference here, neither disabled nor deleted: it can be boarded
		bool atGate = false;        // kBoard: the quest here stands where the boarding works (Row::at done; Row::exact: its current stage)
		bool riding = false;        // the player rides the ride (sits in it)
		bool nearRide = false;      // the player is within NEAR of it, in its cell or worldspace
		bool besideFriend = false;  // the player is beside the friend who did the stage
	};

	// Why a stage with a row isn't held (any more).
	enum class Why : std::uint8_t
	{
		kHeld,       // it is held
		kNoRide,     // nothing to board here
		kPastGate,   // kBoard: the quest here isn't where the boarding works
		kBoarded,    // kBoard: the player has ridden it for BOARD_GRACE and their own scene hasn't set the stage
		kAway,       // kBoard: away from the ride for AWAY_FOR of play
		kFollowed,   // kBoard: beside the friend who did it, away from the ride
		kNotAboard,  // kAboard: the player doesn't ride it
		kTooLong,    // MAX_BOARD, MAX_ABOARD
	};

	inline std::string_view Says(Why a_why)
	{
		switch (a_why) {
		case Why::kHeld:
			return "held";
		case Why::kNoRide:
			return "the ride isn't here to board";
		case Why::kPastGate:
			return "the quest here isn't where the boarding works";
		case Why::kBoarded:
			return "the player rides it, and their own boarding hasn't set the stage";
		case Why::kAway:
			return "the player has been away from the ride for a while";
		case Why::kFollowed:
			return "the player is beside the friend who did it, away from the ride";
		case Why::kNotAboard:
			return "the player doesn't ride it";
		case Why::kTooLong:
			return "it has waited as long as it may";
		}
		return "";
	}

	// The waits under way, one per stage held, timed in play: each poll's time counts for what the last look found (away
	// from the ride, riding it), unless the game was paused meanwhile (a menu, a loading screen: no one boards then).
	class Holds
	{
	public:
		struct Judged
		{
			bool            held = false;
			bool            begun = false;  // the first look that held it: the wait begins (the log line, the HUD's)
			Why             why = Why::kHeld;
			Clock::duration played{};       // how long it has waited so far
		};

		void Tick(Clock::time_point a_now, bool a_paused)
		{
			const auto gap = last ? a_now - *last : Clock::duration::zero();
			last = a_now;
			if (a_paused) {
				return;
			}
			for (auto& [key, held] : holds) {
				held.played += gap;
				held.away = held.facts.nearRide || held.facts.riding ? Clock::duration::zero() : held.away + gap;
				held.riding = held.facts.riding ? held.riding + gap : Clock::duration::zero();
			}
		}

		// One look at a stage whose turn came: whether it waits. A stage released (or never held) is forgotten.
		Judged Judge(std::uint64_t a_key, const Row& a_row, const Facts& a_facts)
		{
			const auto it = holds.find(a_key);
			const auto why = Verdict(a_row, a_facts, it != holds.end() ? &it->second : nullptr);
			if (why != Why::kHeld) {
				Judged judged{ false, false, why, it != holds.end() ? it->second.played : Clock::duration::zero() };
				if (it != holds.end()) {
					holds.erase(it);
				}
				return judged;
			}
			const auto [at, inserted] = holds.try_emplace(a_key);
			at->second.facts = a_facts;
			return { true, inserted, Why::kHeld, at->second.played };
		}

		// The stage was set, dropped or done here: how long it waited, if it waited at all.
		std::optional<Clock::duration> End(std::uint64_t a_key)
		{
			const auto it = holds.find(a_key);
			if (it == holds.end()) {
				return std::nullopt;
			}
			const auto played = it->second.played;
			holds.erase(it);
			return played;
		}

		// Drops the waits a_stillWaiting(key) says no to (the queue has the stage no more: done here by the player's own
		// boarding, dropped, its quest gone); returns them with how long each waited.
		template <class StillWaiting>
		std::vector<std::pair<std::uint64_t, Clock::duration>> Keep(StillWaiting a_stillWaiting)
		{
			std::vector<std::pair<std::uint64_t, Clock::duration>> ended;
			for (auto it = holds.begin(); it != holds.end();) {
				if (a_stillWaiting(it->first)) {
					++it;
					continue;
				}
				ended.emplace_back(it->first, it->second.played);
				it = holds.erase(it);
			}
			return ended;
		}

		[[nodiscard]] bool        Holding(std::uint64_t a_key) const { return holds.contains(a_key); }
		[[nodiscard]] std::size_t Size() const { return holds.size(); }

		void Clear()
		{
			holds.clear();
			last.reset();
		}

	private:
		struct Held
		{
			Clock::duration played{};
			Clock::duration away{};    // in a row, away from the ride and not on it
			Clock::duration riding{};  // in a row, on it
			Facts           facts;     // the last look's
		};

		static Why Verdict(const Row& a_row, const Facts& a_facts, const Held* a_held)
		{
			const auto played = a_held ? a_held->played : Clock::duration::zero();
			if (a_row.kind == Kind::kAboard) {
				if (!a_facts.rideHere || !a_facts.riding) {
					return a_facts.rideHere ? Why::kNotAboard : Why::kNoRide;
				}
				return played >= MAX_ABOARD ? Why::kTooLong : Why::kHeld;
			}
			if (!a_facts.rideHere) {
				return Why::kNoRide;
			}
			if (!a_facts.atGate) {
				return Why::kPastGate;
			}
			if (played >= MAX_BOARD) {
				return Why::kTooLong;
			}
			if (a_facts.riding) {
				return a_held && a_held->facts.riding && a_held->riding >= BOARD_GRACE ? Why::kBoarded : Why::kHeld;
			}
			if (!a_facts.nearRide && a_facts.besideFriend) {
				return Why::kFollowed;
			}
			if (!a_facts.nearRide && a_held && !a_held->facts.nearRide && a_held->away >= AWAY_FOR) {
				return Why::kAway;
			}
			return Why::kHeld;
		}

		std::map<std::uint64_t, Held>    holds;
		std::optional<Clock::time_point> last;
	};

	// The safety net (Row::global): whether to write the boarding's global as 1 here now. The player rides the ride, the
	// quest here runs and is past where the boarding works (its current stage above Row::at: a friend's stage got there
	// first), and the global still reads 0, so the ride's scene still waits for a boarding that can't come any more.
	inline bool Repairs(const Row& a_row, bool a_running, bool a_riding, std::uint16_t a_current, float a_global)
	{
		return a_row.kind == Kind::kBoard && a_row.global != 0 && a_running && a_riding && a_current > a_row.at && a_global == 0.0f;
	}
}
