#pragma once

#include "Protocol.h"
#include "TokenBucket.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// A friend's job for a settler at a settlement the host owns (the shared workshop, bSharedWorkshop). The settlement's
// settlers are the host's game's: their jobs live in the host's save (the crop's or the bed's owner, the settler's worker
// flags in the workshop's scripts). So the friend's game assigns nothing itself there: when its player, in workshop mode,
// gives a selected settler a crop, a bed or a post (Command is offered on the settlers the host's game names there,
// SettlerRoster.h, not only on those the friend's own save made settlers), the order goes to the host's game as a numbered request
// (Protocol::WorkshopRequestOp::kAssign, the settler and the host's piece), and the host's game gives the settler the job
// with the workshop's own script (WorkshopParentScript.AssignActorToObjectPUBLIC, what the game's own command runs). The
// friend sees the result as it sees everything the host's settlers do: the settler walks to the job. Nothing of it is
// written into the friend's game or save. These are the rules of both ends, game-free, for the tests.
namespace SettlerRequests
{
	using Why = Protocol::WorkshopAnswer::Why;

	// The engine's command for "work here" / "sleep here" (COMMAND_TYPE's workshop assign), as command mode gives it.
	inline constexpr std::uint32_t COMMAND_ASSIGN = 10;

	// Whether a friend's game knows a settlement to be run by the host's game: the rule hands requests over, no answer said
	// the workbench isn't the host's, and there is evidence it is (an applied answer for it, one of the host's pieces
	// standing there as our copy, or the host's game naming its settlers there: SettlerRoster.h). Without evidence nothing
	// is assumed: the settlement is treated as before the rule. Never where a friend's game runs it (a_friendRuns, ours or
	// another's: SettlementRunners.h), whatever pieces of the host's stand there: the host's game would turn it down.
	[[nodiscard]] constexpr bool HostRuns(bool a_handsOver, bool a_taughtNotOwned, bool a_taughtOwned, bool a_hostsCopyThere, bool a_friendRuns)
	{
		return a_handsOver && !a_friendRuns && !a_taughtNotOwned && (a_taughtOwned || a_hostsCopyThere);
	}

	// ---- The friend's game: the command as it is given -------------------------------------------------------

	// What the settler is told to use.
	enum class Target : std::uint8_t
	{
		kHostsPiece,  // our copy of one of the host's pieces at the settlement workshop mode is open at
		kCopy,        // any other copy of another player's piece
		kPlaced,      // a reference a plugin places (the same in every game): a settlement's own bed or crop
		kOwn,         // a piece of our own game's (made at runtime, no copy)
	};

	struct Given
	{
		std::uint32_t command = 0;         // the engine's command type
		bool          hasTarget = false;   // the command names a reference
		bool          handsOver = false;   // the rule hands requests to a host's game (SharedWorkshop::HandsOver, a host in the session)
		std::uint32_t bench = 0;           // the workbench workshop mode is open at (0: not in workshop mode)
		bool          hostRuns = false;    // HostRuns for that workbench
		bool          settlerShared = false;  // the session knows the settler (a plugin's NPC, or a spawn): the host's game can be told which
		bool          settlerCopy = false;    // the settler is our copy of another player's runtime NPC (Spawns::CopyIdOf): no NPC of our world's
		Target        target = Target::kOwn;
		bool          editAllowed = false;  // the host's bSharedWorkshopEdit
		bool          pending = false;      // a request for this settler waits for its answer
	};

	enum class Give : std::uint8_t
	{
		kEngine,  // the game's own path: the script in our game assigns (our own world's settlement, or the rule not in force)
		kAsk,     // asked of the host's game; nothing is assigned here
		kRefuse,  // nothing is assigned and nothing is asked: the notice says why
	};

	struct Decision
	{
		Give        give = Give::kEngine;
		const char* notice = nullptr;  // the text key shown to the player (a refusal)
	};

	[[nodiscard]] constexpr bool IsCopy(Target a_target)
	{
		return a_target == Target::kHostsPiece || a_target == Target::kCopy;
	}

	// One rule holds everywhere: a game never gives one of its own world's settlers a copy of another player's piece (the
	// job would be written into its save against a reference that is nobody's there).
	[[nodiscard]] constexpr Decision OnGive(const Given& a_given)
	{
		if (a_given.command != COMMAND_ASSIGN || !a_given.hasTarget || !a_given.handsOver || a_given.bench == 0) {
			return { Give::kEngine, nullptr };
		}
		if (!a_given.hostRuns) {
			// Not known to be the host's: our own world's settlement, as before the rule. But our scripts never give a job to
			// our copy of another player's NPC (a reference our save never keeps), nor give anyone a copy of another player's
			// piece; until the settlement is known as the host's, neither is asked either.
			if (a_given.settlerCopy) {
				return { Give::kRefuse, "workshop.shared.assign_their_settler" };
			}
			return IsCopy(a_given.target) ? Decision{ Give::kRefuse, "workshop.shared.assign_copy" } : Decision{ Give::kEngine, nullptr };
		}
		if (!a_given.settlerShared) {
			// A settler only our game has (made at runtime here): not one the host's game could be told about.
			return IsCopy(a_given.target) ? Decision{ Give::kRefuse, "workshop.shared.assign_not_hosts" } : Decision{ Give::kEngine, nullptr };
		}
		if (!a_given.editAllowed) {
			return { Give::kRefuse, "workshop.shared.assign_off" };
		}
		if (a_given.pending) {
			return { Give::kRefuse, "workshop.shared.assign_pending" };
		}
		if (a_given.target == Target::kHostsPiece || a_given.target == Target::kPlaced) {
			return { Give::kAsk, nullptr };
		}
		return { Give::kRefuse, "workshop.shared.assign_wrong_piece" };
	}

	// ---- The friend's game: the hooks, on whatever thread the engine runs them ------------------------------------
	//
	// Workshop mode's settler command reaches the give-command from the menu's Accept, on the UI's thread, not the main thread
	// (the rig, 2026-11-12), and the caravan menu's pick may too. There the hooks can't read the requests, the session's books
	// of NPCs or the evidence that the host's game runs the settlement: those are the main thread's. So a hook decides from
	// the main thread's view (HookView, set every frame) only whether the engine's event goes on at once: when every value it
	// can't know would give the game's own path anyway (PassesNow). Anything else is kept from the engine and handed to the
	// main thread, which decides as ever (OnGive, SettlerTransfers::OnPick) and, should that say the game's own path after all
	// (the view was a frame old, or didn't name the settler), sends the engine's event itself, as the hook would have.

	// The main thread's view for the hooks: whether requests are handed over, the workbench workshop mode was open at and
	// whether the host's game runs it, the runtime NPCs loaded there with the two facts the hooks need of a settler, and the
	// plugins' NPCs another player's game holds (SettlerTransfers::Picked::theirs), wherever our player is.
	class HookView
	{
	public:
		struct Npc
		{
			std::uint32_t id = 0;
			bool          shared = false;  // the session knows it (Given::settlerShared)
			bool          copy = false;    // our copy of another player's runtime NPC (Given::settlerCopy)
			bool          theirs = false;  // a plugin's NPC another player's game holds (SettlerTransfers::Picked::theirs)
		};

		void Set(bool a_handsOver, std::uint32_t a_bench, bool a_hostRuns, std::vector<Npc> a_runtime, std::vector<std::uint32_t> a_theirs = {})
		{
			std::ranges::sort(a_runtime, {}, &Npc::id);
			std::ranges::sort(a_theirs);
			handsOver = a_handsOver;
			bench = a_bench;
			hostRuns = a_bench != 0 && a_hostRuns;
			runtime = std::move(a_runtime);
			theirs = std::move(a_theirs);
		}

		void Clear() { Set(false, 0, false, {}, {}); }

		[[nodiscard]] bool HandsOver() const { return handsOver; }

		// Whether the host's game runs a_bench (Given::hostRuns), if the view knows: it was made at that workbench. No workbench
		// (not in workshop mode) runs nothing.
		[[nodiscard]] std::optional<bool> HostRuns(std::uint32_t a_bench) const
		{
			if (a_bench == 0) {
				return false;
			}
			return a_bench == bench ? std::optional<bool>{ hostRuns } : std::nullopt;
		}

		// The settler's facts, if the view knows them. A plugin's reference by its id alone (the session names it under that
		// id when it is an actor; only a runtime NPC is a copy of another player's), and whether another player's game holds
		// it. A runtime one only when the view names it.
		[[nodiscard]] std::optional<Npc> Settler(std::uint32_t a_id, bool a_actor) const
		{
			if (!Protocol::IsSpawnRef(a_id)) {
				const bool shared = a_actor && Protocol::IsShareableRef(a_id);
				return Npc{ a_id, shared, false, shared && std::ranges::binary_search(theirs, a_id) };
			}
			if (!a_actor) {
				return std::nullopt;
			}
			const auto it = std::ranges::lower_bound(runtime, a_id, {}, &Npc::id);
			return it != runtime.end() && it->id == a_id ? std::optional<Npc>{ *it } : std::nullopt;
		}

	private:
		bool                       handsOver = false;
		std::uint32_t              bench = 0;
		bool                       hostRuns = false;
		std::vector<Npc>           runtime;  // ascending by id
		std::vector<std::uint32_t> theirs;   // ascending
	};

	// Whether the give-command goes on to the engine at once, as the hook sees it. a_given's hostRuns is read only when
	// a_hostRunsKnown, its settlerShared and settlerCopy only when a_settlerKnown; its pending never (the requests are the main
	// thread's): every value one of them could take must give the game's own path. (A refusal and an ask both keep the
	// event, so neither pending nor the edit rule ever lets it through.)
	[[nodiscard]] constexpr bool PassesNow(Given a_given, bool a_hostRunsKnown, bool a_settlerKnown)
	{
		const Given seen = a_given;
		for (unsigned mask = 0; mask < 16; ++mask) {
			const bool runs = (mask & 1) != 0;
			const bool shared = (mask & 2) != 0;
			const bool copy = (mask & 4) != 0;
			Given      given = seen;
			if ((a_hostRunsKnown && runs) || (a_settlerKnown && (shared || copy))) {
				continue;  // a known value is taken as it is, once (at its bits' 0)
			}
			if (!a_hostRunsKnown) {
				given.hostRuns = runs;
			}
			if (!a_settlerKnown) {
				given.settlerShared = shared;
				given.settlerCopy = copy;
			}
			given.pending = (mask & 8) != 0;
			if (OnGive(given).give != Give::kEngine) {
				return false;
			}
		}
		return true;
	}

	// ---- The host's game: what it finds of the request ---------------------------------------------------------

	struct Facts
	{
		bool benchKnown = false;      // the workbench is one in the host's game
		bool hostOwned = false;       // ...and the host's player owns its settlement
		bool benchLoaded = false;     // ...and it is loaded there (the workshop's scripts work on loaded references)
		bool editAllowed = false;     // the host's bSharedWorkshopEdit
		bool settlerKnown = false;    // the settler is an actor of the host's game, alive, enabled
		bool settlerOfBench = false;  // ...linked to that workbench as one of its workshop's
		bool commandable = false;     // ...and our own workshop mode offers Command on it (the engine's command keyword on the actor):
		                              // a settler the workshop gives jobs, not a turret, a brahmin or anything else linked there
		bool companion = false;       // ...and the player's current companion (the game's own command refuses those)
		bool pieceKnown = false;      // the piece is a reference of the host's game, neither deleted nor disabled
		bool pieceOfBench = false;    // ...one of that workbench's own pieces (no copy of a friend's, not the bench)
		bool assignable = false;      // ...a bed, or something a settler works at (the script assigns nothing else)
		bool scripted = false;        // ...carrying the workshop's object script (WorkshopObjectScript or one extending it):
		                              // the script's assignment takes no other piece
		bool registered = false;      // ...that script holding a workbench's number (workshopID): AssignActorToObject
		                              // leaves a piece still at -1 unassigned, and says nothing
		bool playerAssignable = false;  // ...and its bAllowPlayerAssignment: the game's own command refuses a piece the data
		                                // marks off-limits (Mama Murphy's chair, the two NoEdit store pieces, the Castle's transmitter)
	};

	// Why the host's game refuses the request, or nothing: it assigns. In this order.
	[[nodiscard]] constexpr std::optional<Why> Refusal(const Facts& a_facts)
	{
		if (!a_facts.benchKnown || !a_facts.hostOwned) {
			return Why::kNotHostOwned;
		}
		if (!a_facts.benchLoaded) {
			return Why::kBenchNotLoaded;
		}
		if (!a_facts.editAllowed) {
			return Why::kNotAllowed;
		}
		if (!a_facts.settlerKnown || !a_facts.settlerOfBench || !a_facts.commandable || a_facts.companion) {
			return Why::kNoSuchSettler;
		}
		if (!a_facts.pieceKnown || !a_facts.pieceOfBench) {
			return Why::kNoSuchPiece;
		}
		if (!a_facts.assignable || !a_facts.scripted || !a_facts.registered || !a_facts.playerAssignable) {
			return Why::kNotAssignable;
		}
		return std::nullopt;
	}

	// How often the host's game serves a friend's settler requests: each one served runs a workshop script, so a flood (a
	// broken or a forged game) must not queue hundreds of them. A player's few orders a second are far more than workshop
	// mode's Command, select and Accept give; past them a request is refused (kFailed) without running anything.
	inline constexpr double      SERVE_BURST = 4.0;
	inline constexpr double      SERVE_PER_SECOND = 2.0;
	inline constexpr std::size_t SERVE_PLAYERS = 64;  // askers kept; past them all are forgotten (each starts full again)

	class Pace
	{
	public:
		using Clock = TokenBucket::Clock;

		// Whether a_player's request may be served now (and counts it).
		bool Take(std::uint32_t a_player, Clock::time_point a_now)
		{
			auto it = buckets.find(a_player);
			if (it == buckets.end()) {
				if (buckets.size() >= SERVE_PLAYERS) {
					buckets.clear();
				}
				it = buckets.emplace(a_player, TokenBucket{ SERVE_BURST, SERVE_PER_SECOND }).first;
			}
			return it->second.Take(a_now);
		}

		void Clear() { buckets.clear(); }

	private:
		std::unordered_map<std::uint32_t, TokenBucket> buckets;
	};

	// The console line that has the workshop's own script assign (as the rig's steps type it; the game packs the arguments).
	[[nodiscard]] inline std::string AssignCommand(std::uint32_t a_actor, std::uint32_t a_piece)
	{
		return std::format("cqf WorkshopParent \"WorkshopParentScript.AssignActorToObjectPUBLIC\" {:08X} {:08X}", a_actor, a_piece);
	}

	// ---- The friend's game: the answer -----------------------------------------------------------------------

	struct Verdict
	{
		bool        benchNotOwned = false;  // the workbench is not the host's: remembered (the game's own path from then on)
		bool        benchOwned = false;     // the host's game ran the request: the workbench is the host's
		const char* notice = nullptr;       // the text key shown to the player
	};

	[[nodiscard]] constexpr Verdict Judge(Why a_why)
	{
		switch (a_why) {
		case Why::kApplied:
			return { false, true, "workshop.shared.assign_done" };
		case Why::kNotHostOwned:
			return { true, false, "workshop.shared.assign_not_owned" };
		case Why::kBenchNotLoaded:
		case Why::kHostAway:
		case Why::kOff:
			return { false, false, "workshop.shared.assign_host_away" };
		case Why::kNoAnswer:
			return { false, false, "workshop.shared.assign_no_answer" };
		case Why::kNotAllowed:
			return { false, false, "workshop.shared.assign_off" };
		case Why::kNoSuchSettler:
			return { false, false, "workshop.shared.assign_no_settler" };
		case Why::kNoSuchPiece:
			return { false, false, "workshop.shared.assign_no_piece" };
		case Why::kNotAssignable:
			return { false, false, "workshop.shared.assign_not_assignable" };
		case Why::kNoSuchForm:
			return { false, false, "workshop.shared.no_form_here" };
		default:
			return { false, false, "workshop.shared.assign_refused" };
		}
	}
}
