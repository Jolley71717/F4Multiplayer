// The TLA+ model of the mod's autosaves (specs/tla/AutoSave.tla) against the real AutoSaveRules: the spec's actions are
// walked at random over the real Book, Wanted and ResolveTravel, glued as AutoSave.cpp glues them (Ask, TakeBack, Frame,
// OnPreSave), with the engine's queued autosave and the game's own saves standing in for the game. At every step the code's
// answers are compared with the spec's formulas (Result, Begin's "ours", Unanswered, Withdraw), and the spec's invariants are
// checked on each save that begins. A disagreement is a bug in the code or in the spec; the findings not yet fixed
// (specs/tla/README.md, "AutoSave: findings") must still be reachable with the real code, and the invariants that pass in
// the spec must pass here.

#include "Test.h"

#include "game/AutoSaveRules.h"

#include <array>
#include <optional>
#include <random>

namespace
{
	using AutoSaveRules::Asked;
	using AutoSaveRules::Book;
	using AutoSaveRules::Clock;
	using AutoSaveRules::Facts;
	using AutoSaveRules::Why;
	using namespace std::chrono_literals;

	constexpr auto ANSWER = AutoSaveRules::ANSWER_TIME;
	constexpr auto GAP = AutoSaveRules::MIN_GAP;

	enum class Life
	{
		kUp,
		kDown,
		kDead,
	};

	// Who asked for the engine's queued autosave (the spec's bitFrom): a set of these bits.
	constexpr unsigned kFromTeleport = 1;
	constexpr unsigned kFromDown = 2;
	constexpr unsigned kFromGame = 4;
	constexpr unsigned kFromMod = kFromTeleport | kFromDown;

	constexpr unsigned FromOf(Why a_why) { return a_why == Why::kTeleport ? kFromTeleport : a_why == Why::kDown ? kFromDown : 0u; }

	// The spec's constants that are switches (AutoSave.tla), and its bounds.
	struct Switches
	{
		bool inCollection = true;
		bool setIni = true;
		bool menuWhileDown = false;
		bool engineSavesDead = false;
		int  maxPlayerSaves = 1;
	};

	// How often each invariant failed, and how often the code answered otherwise than the spec.
	struct Seen
	{
		int disagree = 0;
		int forbiddenAsk = 0;     // NoForbiddenAsk
		int saveOfDead = 0;       // NoSaveOfDead
		int travelSaveDown = 0;   // NoTravelSaveDown
		int downSaveNotRule = 0;  // DownSaveByRule: the game's autosave of a downed player
		int downPlayerSave = 0;   // DownSaveByRule: the player's own save while down
		int oursTooClose = 0;     // OursApart
		int gapAfterAny = 0;      // GapAfterAny
		int misattributed = 0;    // Attributed
		int saves = 0;
		int oursMade = 0;
		int refusedDown = 0;    // saves the save gate refused while the player was down
		int downSavesMade = 0;  // the rule's own autosave, let through while down
	};

	// The spec's Book variables (asked, askedAt, lastSave, lastOurs), as the spec's actions change them.
	struct SpecBook
	{
		Why                              asked = Why::kNone;
		Clock::time_point                askedAt{};
		std::optional<Clock::time_point> lastSave;
		std::optional<Clock::time_point> lastOurs;
	};

	// AutoSave.tla's Wanted, written from the spec, not the code.
	bool SpecWanted(Why a_why, const Facts& a_facts)
	{
		if (a_facts.survival || a_facts.dead) {
			return false;
		}
		return a_why == Why::kTeleport ? a_facts.saveOnTravel && !a_facts.down : a_facts.saveOnDown;
	}

	// The game: AutoSave.cpp's glue around the Book, written again here because the real functions call the engine
	// (BGSSaveLoadManager, the player) and can't run in a test. Ask, TakeBack, Frame and the WentDown and BleedOut steps
	// stand for AutoSave.cpp's Ask, TakeBack, Frame, OnWentDown and OnDying, Begin for OnPreSave, Gate for GateAsk (the
	// save gate, with the real SaveHold): a change there must be made here too, or this test checks the old glue. The
	// spec gates a player who is down (Downed::HoldsSaves); a dead one's save is the engine's own to refuse.
	struct World
	{
		Switches          on;
		Seen&             seen;
		Clock::time_point now = Clock::time_point{} + 1h;
		Life              life = Life::kUp;
		bool              combat = false;
		bool              survival = false;
		bool              rule = false;
		bool              travelMem = true;
		bool              travelFile = true;
		int               landing = 0;  // 0 none, 1 travel, 2 hop
		bool              bit = false;
		unsigned          from = 0;
		Book                    book;
		AutoSaveRules::SaveHold hold;
		SpecBook                spec;
		int               teleports = 0, downs = 0, deaths = 0, gameSaves = 0, playerSaves = 0;

		// AutoSave.cpp Ask: the real Book's answer, compared with the spec's Result; on kYes the engine's bit.
		void Ask(Why a_why, const Facts& a_facts, Life a_life)
		{
			if (AutoSaveRules::Wanted(a_why, a_facts) != SpecWanted(a_why, a_facts)) {
				++seen.disagree;
			}
			const auto code = book.Ask(a_why, a_facts, now);
			Asked      model;
			if (!SpecWanted(a_why, a_facts)) {
				model = Asked::kNotWanted;
			} else if (spec.asked != Why::kNone && now - spec.askedAt < ANSWER) {
				model = Asked::kWaiting;
			} else if (spec.lastSave && now - *spec.lastSave < GAP) {
				model = Asked::kTooSoon;
			} else {
				model = Asked::kYes;
			}
			if (code != model) {
				++seen.disagree;
			}
			if (model != Asked::kYes) {
				return;
			}
			spec.asked = a_why;
			spec.askedAt = now;
			bit = true;
			from |= FromOf(a_why);
			if (a_why == Why::kDown) {
				hold.Grant();
			}
			// Allowed: the settings and the rules as they are in the game.
			const bool allowed = !survival && (a_why == Why::kTeleport ? travelMem && a_life == Life::kUp : rule && a_life == Life::kDown);
			if (!allowed) {
				++seen.forbiddenAsk;
			}
		}

		// AutoSave.cpp TakeBack: Book::Withdraw (the spec's asked) and the engine's bit off.
		void TakeBack()
		{
			if (book.Withdraw() != spec.asked) {
				++seen.disagree;
			}
			spec.asked = Why::kNone;
			bit = false;
			from = 0;
			hold.Revoke();
		}

		// AutoSave.cpp GateAsk: the real SaveHold's answer for a save of a_kind against the spec's (a player who is down
		// saves only the rule's own autosave, the one asked for with "down" in bitFrom). False: refused.
		bool Gate(AutoSaveRules::SaveKind a_kind, unsigned a_from)
		{
			const bool down = life == Life::kDown;
			const auto code = hold.Check(a_kind, down, now).gate;
			const bool model = !down || (a_kind == AutoSaveRules::SaveKind::kAutosave && (a_from & kFromDown) != 0);
			if ((code != AutoSaveRules::Gate::kRefuse) != model) {
				++seen.disagree;
			}
			if (!model) {
				++seen.refusedDown;
			} else if (down) {
				++seen.downSavesMade;
			}
			return model;
		}

		// A save begins (OnPreSave -> Book::Began): the code's "ours" against the spec's, then the invariants on it.
		void Begin(bool a_auto, unsigned a_from)
		{
			const auto code = book.Began(now);
			const auto model = spec.asked != Why::kNone && now - spec.askedAt < ANSWER ? spec.asked : Why::kNone;
			if (code != model) {
				++seen.disagree;
			}
			++seen.saves;
			const bool ours = (a_from & kFromMod) != 0;
			if (a_auto && life == Life::kDead) {
				++seen.saveOfDead;
			}
			if ((a_from & kFromTeleport) != 0 && life != Life::kUp) {
				++seen.travelSaveDown;
			}
			if (a_auto && life == Life::kDown && (a_from & kFromDown) == 0) {
				++seen.downSaveNotRule;
			}
			if (!a_auto && life == Life::kDown) {
				++seen.downPlayerSave;
			}
			if (ours && spec.lastOurs && now - *spec.lastOurs < GAP) {
				++seen.oursTooClose;
			}
			if (ours && spec.lastSave && now - *spec.lastSave < GAP) {
				++seen.gapAfterAny;
			}
			if ((code != Why::kNone) != ours || (code != Why::kNone && (a_from & FromOf(code)) == 0)) {
				++seen.misattributed;
			}
			if (ours) {
				++seen.oursMade;
				spec.lastOurs = now;
			}
			spec.lastSave = now;
			spec.asked = Why::kNone;
		}

		// AutoSave::Frame: the held autosave taken back while dead, then Book::Unanswered against the spec's.
		void Frame()
		{
			if (life == Life::kDead) {
				TakeBack();
			}
			if (life != Life::kDown) {
				hold.Revoke();
			}
			const auto code = book.Unanswered(now);
			const auto model = spec.asked != Why::kNone && now - spec.askedAt >= ANSWER ? spec.asked : Why::kNone;
			if (code != model) {
				++seen.disagree;
			}
			if (model != Why::kNone) {
				spec.asked = Why::kNone;
			}
		}

		// The player's travel setting as the plugin reads it (ResolveTravel): the game's own when its collection holds it.
		bool ReadTravel() const
		{
			return AutoSaveRules::ResolveTravel(on.inCollection ? std::optional<bool>{ travelMem } : std::nullopt, travelFile).on;
		}

		// One of the spec's actions, picked at random among those enabled (Next). False: the one picked was not enabled.
		bool Step(std::mt19937& a_rng)
		{
			switch (std::uniform_int_distribution<int>{ 0, 15 }(a_rng)) {
			case 0:  // Tick
			{
				constexpr std::array STEPS{ 1s, 5s, 10s, 30s, 60s };
				now += STEPS[std::uniform_int_distribution<std::size_t>{ 0, STEPS.size() - 1 }(a_rng)];
				return true;
			}
			case 1:  // CombatOn, CombatOff
				if (!combat && life == Life::kDead) {
					return false;
				}
				combat = !combat;
				return true;
			case 2:  // SettingsMenu
				travelMem = !travelMem;
				travelFile = travelMem;
				return true;
			case 3:  // RigSetIni
				if (!on.setIni || !travelMem) {
					return false;
				}
				travelMem = false;
				return true;
			case 4:  // WentDown (AutoSave::OnWentDown)
				if (life != Life::kUp || downs >= 2) {
					return false;
				}
				life = Life::kDown;
				++downs;
				TakeBack();
				if (rule) {
					Ask(Why::kDown, { .survival = survival, .saveOnDown = true, .down = true, .dead = false }, Life::kDown);
				}
				return true;
			case 5:  // HelpedUp
				if (life != Life::kDown) {
					return false;
				}
				life = Life::kUp;
				return true;
			case 6:  // BleedOut (AutoSave::OnDying, then the kill)
				if (life != Life::kDown || deaths >= 1) {
					return false;
				}
				TakeBack();
				life = Life::kDead;
				++deaths;
				return true;
			case 7:  // KilledOutright
				if (life != Life::kUp || deaths >= 1) {
					return false;
				}
				life = Life::kDead;
				++deaths;
				return true;
			case 8:  // DeathLoad
				if (life != Life::kDead) {
					return false;
				}
				life = Life::kUp;
				combat = false;
				landing = 0;
				return true;
			case 9:  // Teleport
				if (life != Life::kUp || teleports >= 3) {
					return false;
				}
				++teleports;
				landing = std::uniform_int_distribution<int>{ 1, 2 }(a_rng);
				return true;
			case 10:  // Land (AutoSave::AfterTeleport on a travel)
				if (landing == 0) {
					return false;
				}
				if (life == Life::kUp && landing == 1) {
					Ask(Why::kTeleport, { .survival = survival, .saveOnTravel = ReadTravel(), .down = false, .dead = false }, Life::kUp);
				}
				landing = 0;
				return true;
			case 11:  // Frame
				Frame();
				return true;
			case 12:  // GameAuto
				if (gameSaves >= 2 || !(life == Life::kUp || (life == Life::kDown && on.menuWhileDown))) {
					return false;
				}
				++gameSaves;
				bit = true;
				from |= kFromGame;
				return true;
			case 13:  // PlayerSave
				if (playerSaves >= on.maxPlayerSaves || life == Life::kDead) {
					return false;
				}
				++playerSaves;
				if (Gate(AutoSaveRules::SaveKind::kQuicksave, 0)) {
					Begin(false, 0);
				}
				return true;
			default:  // EngineSave
				if (!bit || combat || (life == Life::kDead && !on.engineSavesDead)) {
					return false;
				}
				if (Gate(AutoSaveRules::SaveKind::kAutosave, from)) {
					Begin(true, from);
				}
				// Made or refused, the engine's queued task is gone (the update drops its tasks after a refused commit).
				bit = false;
				from = 0;
				return true;
			}
		}
	};

	// Walks a_behaviours behaviours of a_steps steps each (seed 1), each from one of the spec's initial states.
	Seen Walk(const Switches& a_on, int a_behaviours = 20000, int a_steps = 40)
	{
		Seen         seen;
		std::mt19937 rng{ 1 };
		for (int b = 0; b < a_behaviours; ++b) {
			World w{ .on = a_on, .seen = seen };
			w.survival = std::uniform_int_distribution<int>{ 0, 7 }(rng) == 0;
			w.rule = std::uniform_int_distribution<int>{ 0, 1 }(rng) == 1;
			w.travelMem = w.travelFile = std::uniform_int_distribution<int>{ 0, 3 }(rng) != 0;
			for (int s = 0; s < a_steps;) {
				if (w.Step(rng)) {
					++s;
				}
			}
		}
		return seen;
	}

	const Clock::time_point START = Clock::time_point{} + 1h;
	constexpr Facts         TRAVEL{ .saveOnTravel = true };
}

TEST("autosave model: the code's Book answers as the spec's at every step, and the spec's safety invariants hold (AutoSave_CalmSaves)")
{
	// With the player's saves; the engine makes no autosave of a dead player (engineSavesDead false), as in the spec's Calm:
	// NoSaveOfDead passing here says nothing of the take-back on a death (AutoSave_DeadFrame).
	const auto seen = Walk({});
	CHECK(seen.disagree == 0);
	CHECK(seen.forbiddenAsk == 0);
	CHECK(seen.saveOfDead == 0);
	CHECK(seen.travelSaveDown == 0);
	CHECK(seen.downSaveNotRule == 0);
	CHECK(seen.downPlayerSave == 0);
	CHECK(seen.oursTooClose == 0);
	// The walk reaches what it is meant to: saves, the mod's among them.
	CHECK(seen.saves > 1000);
	CHECK(seen.oursMade > 1000);
}

TEST("autosave model: finding 1 is reachable with the real Book: saves told as someone else's, and the mod's right after the player's")
{
	// AutoSave_Late and AutoSave_Quick: the walk with the player's saves finds both, as TLC does.
	const auto seen = Walk({});
	CHECK(seen.misattributed > 0);
	CHECK(seen.gapAfterAny > 0);
}

TEST("autosave model: finding 2 is fixed by the save gate: no save while down but the rule's own")
{
	// AutoSave_DownMenu: the game's own autosave asked for while the player is down is refused.
	const auto menu = Walk({ .menuWhileDown = true }, 5000);
	CHECK(menu.disagree == 0);
	CHECK(menu.downSaveNotRule == 0);
	CHECK(menu.downPlayerSave == 0);
	CHECK(menu.refusedDown > 0);
	// AutoSave_DownQuick: the player's own quicksave while down is refused, and the rule's own autosave still goes through.
	const auto quick = Walk({}, 5000);
	CHECK(quick.downPlayerSave == 0);
	CHECK(quick.refusedDown > 0);
	CHECK(quick.downSavesMade > 0);
	// With no player's save and no game's autosave while down, nothing is refused: only those are.
	CHECK(Walk({ .maxPlayerSaves = 0 }, 5000).refusedDown == 0);
}

TEST("autosave model: findings 3 and 4 are reachable with the real code, each under its switch alone")
{
	// AutoSave_DeadFrame: the engine making the held autosave before the plugin's frame after a death.
	CHECK(Walk({ .engineSavesDead = true }, 5000).saveOfDead > 0);
	// AutoSave_FileOnly: the setting read from Fallout4Prefs.ini while a setini turned it off in memory.
	CHECK(Walk({ .inCollection = false }, 5000).forbiddenAsk > 0);
	CHECK(Walk({ .inCollection = true }, 5000).forbiddenAsk == 0);
}

TEST("autosave model: AutoSave_Late's trace: an autosave the engine holds through a fight is told unanswered, then taken for the game's")
{
	// The player lands after a teleport into a fight: the engine holds the autosave asked for.
	Book book;
	CHECK(book.Ask(Why::kTeleport, TRAVEL, START) == Asked::kYes);
	// ANSWER_TIME later, still fighting: AutoSave::Frame says the game made none, and forgets the request.
	CHECK(book.Unanswered(START + AutoSaveRules::ANSWER_TIME) == Why::kTeleport);
	// The fight ends and the engine makes the autosave it held all along: the log says "the player's or the game's", and
	// OnPreSave's check of a dead or downed player is skipped for it.
	CHECK(book.Began(START + 30s) == Why::kNone);
	CHECK(book.made == 0);
	CHECK(book.unanswered == 1);
}

TEST("autosave model: AutoSave_Quick's trace: the player's quicksave is taken for the mod's, and the mod's begins right after it")
{
	Book book;
	CHECK(book.Ask(Why::kTeleport, TRAVEL, START) == Asked::kYes);  // held by the engine (a fight)
	// The player quicksaves 2 s later: Began takes it for the mod's autosave.
	CHECK(book.Began(START + 2s) == Why::kTeleport);
	// The fight ends 3 s later and the engine makes the autosave it held: told as the game's, and a save 3 s after the last,
	// where the rules keep the mod's autosaves MIN_GAP from any save.
	CHECK(book.SinceSave(START + 5s) == std::optional<Clock::duration>{ 3s });
	CHECK(book.Began(START + 5s) == Why::kNone);
	CHECK(book.made == 1);  // counted for the quicksave
}

TEST("autosave model: AutoSave_FileOnly: a setting the game's collections do not give is read from the Prefs ini, which a setini does not change")
{
	// The rig's setini turned bSaveOnTravel off in the game's memory; the file still says on. Read from the file, the plugin
	// asks for the travel autosave the game itself no longer makes. The game's collection holds it (AutoSaveRules.h), so the
	// plugin reads memory: this is the fallback's corner only.
	const auto fromFile = AutoSaveRules::ResolveTravel(std::nullopt, true);
	CHECK(fromFile.on);
	CHECK(fromFile.source == AutoSaveRules::Source::kPrefsFile);
	CHECK(!AutoSaveRules::ResolveTravel(false, true).on);  // the collection's value wins when there is one
}
