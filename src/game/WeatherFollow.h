#pragma once

#include <chrono>
#include <cmath>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

// How a follower's sky takes the host's weather (src/game/WorldClock.cpp), kept free of the game so it is unit tested
// (tests/WeatherFollowTests.cpp).
//
// The game's sky (RE::Sky; Sky::UpdateWeather, SetWeather and ForceWeather as the 1.11.240 code has them) shows its
// current weather, blended in from the outgoing one while a change runs (currentWeatherPct from 0 to 1 over the incoming
// weather's own transition time, counted in game hours: a radiation storm builds up over minutes). currentWeather is the
// incoming one from the change's first frame. The sky's region picks a new weather whenever the current one has run its
// time (since lastWeatherUpdate), and at once when the current one isn't one of the region's; a weather forced over the
// region's (overrideWeather) stops that, until the forced one too has run its time, when the game lets it go.
//
// Before, a follower took the host's currentWeather at once (ForceWeather, not forced over its region's): at the start of
// the host's slow change into a radiation storm the followers had the whole storm while the host still had a clear sky,
// and their own regions went on picking weathers between reports. Now a follower forces the host's weather over its
// region's, starts that weather's time again while it shows it (kHold: a float, once a second), and makes the host's
// changes the way the game makes its own (SetWeather: the same transition, as long as the host's). Only what the host
// didn't do (arriving, a change of our game's own, the console) is put right at once.
namespace WeatherFollow
{
	using Clock = std::chrono::steady_clock;

	// What a sky shows: `weather`, coming in from `outgoing` and `transition` of the way there (outgoing 0, transition 1:
	// no change under way).
	struct Shown
	{
		std::uint32_t weather = 0;
		std::uint32_t outgoing = 0;
		float         transition = 1.0f;

		bool operator==(const Shown&) const = default;
	};

	// Our sky: what it shows, and the weather forced over its region's (0: none).
	struct Sky
	{
		Shown         shown;
		std::uint32_t forced = 0;
	};

	enum class Step
	{
		kNone,     // as it is
		kRelease,  // let our forced weather go: our game's own weather comes back
		kSnap,     // `weather` at once (ForceWeather), forced; then, when `then` is set, a change to it from there
		kChange,   // a change to `weather` the way the game makes one (SetWeather, forced; a change of ours under way hurries)
		kLock,     // our sky already shows `weather`: force it, so our region doesn't change it (nothing to see)
		kHold,     // keep `weather` forced: its time starts again, so the game never lets it go
	};

	struct Action
	{
		Step          step = Step::kNone;
		std::uint32_t weather = 0;
		std::uint32_t then = 0;

		bool operator==(const Action&) const = default;
	};

	// Where we are next to the host's weather.
	enum class Place
	{
		kWith,        // outside in the host's weather region (Range), the host outside too: its weather is ours
		kPaused,      // we or the host are inside: nothing to follow now; what we forced stays until our game lets it go
		kOutOfRange,  // outside in the host's land but out of its weather region: our own, until we are in it again
		kApart,       // outside in another land, no recent report of the host's, the setting off, the session over: our own
	};

	// A change asked of our sky while one of its own runs waits for that one (hurried) to end; past this, at once.
	inline constexpr Clock::duration PENDING = std::chrono::seconds{ 20 };

	// Weather regions. A worldspace's weather comes from regions (REGN records with weather data: the Commonwealth's, the
	// Glowing Sea's, the coast's fog), each over its own area, so the host's weather is followed only by a player in the
	// same one: a player at Sanctuary never gets the Glowing Sea's storm (and its radiation), nor one at the Glowing Sea the
	// host's clear sky.
	//
	// The game picks the player's weather region when the player enters a cell (PlayerRegionState, on BGSActorCellEvent:
	// +DA6930, ID 2233963; the pick itself +DA6DD0, ID 2233969) and its sky runs that region's weathers
	// (Sky::UpdateWeather, +6BC5E0, ID 2208848). Of the regions in the cell's region list, in the list's order, it counts
	// only one that isn't deleted, is of the cell's worldspace (or of none), has an area (point lists) and whose area holds
	// the player's position (+3F6E70, ID 2196424), and has weather data. The first such region is taken; a later one
	// replaces it only when it is better: an override region over one that isn't, and between two that are alike in that,
	// a strictly higher priority. A tie keeps the one listed first. WorldClock gathers the counted regions as the game
	// does (with the game's own area test); this is the ranking.
	struct RegionCandidate
	{
		std::uint32_t id = 0;
		std::uint8_t  priority = 0;
		bool          override = false;
	};

	// a_candidates: the counted regions with weather data, in the region list's order.
	template <class List>
	[[nodiscard]] std::uint32_t WeatherRegion(const List& a_candidates)
	{
		const auto better = [](const RegionCandidate& a_a, const RegionCandidate& a_b) {
			if (a_a.override != a_b.override) {
				return a_a.override;
			}
			return a_a.priority > a_b.priority;
		};
		const RegionCandidate* best = nullptr;
		for (const RegionCandidate& candidate : a_candidates) {
			if (candidate.id != 0 && (!best || better(candidate, *best))) {
				best = &candidate;
			}
		}
		return best ? best->id : 0;
	}

	// A node of the game's singly linked lists (BSSimpleList: a cell's region list, a region's point lists and its data
	// list): the item, then the next node. The pick (+DA6DD0, ID 2233969) walks each until a node or its item is null.
	template <class T>
	struct ListNode
	{
		T               item;
		const ListNode* next;
	};

	// Calls a_each on each item of the list from a_head, as the pick walks it, until a_each returns true; whether one did.
	template <class T, class Each>
	bool AnyListed(const ListNode<T>* a_head, Each&& a_each)
	{
		for (auto node = a_head; node && node->item; node = node->next) {
			if (a_each(node->item)) {
				return true;
			}
		}
		return false;
	}

	// What the pick reads of a region before its area and its data.
	struct RegionEntry
	{
		std::uint32_t id = 0;
		bool          deleted = false;     // TESForm::formFlags 0x20
		std::uint32_t worldspace = 0;      // TESRegion::worldSpace (0: none, any worldspace's)
		bool          hasArea = false;     // TESRegion::pointLists set and not an empty list
	};

	// The pick (+DA6DD0, ID 2233969) over a cell's region entries in the list's order, for a cell of a_worldspace:
	// a deleted region, another worldspace's and one with no area are skipped; then a region counts only when a_holds
	// says its area holds the position, and has weather data when a_weather returns it (priority, override). Ranked by
	// WeatherRegion. a_holds and a_weather are asked only of regions that get that far, as in the game.
	template <class Entries, class Holds, class Weather>
	[[nodiscard]] std::uint32_t PickRegion(const Entries& a_entries, std::uint32_t a_worldspace, Holds&& a_holds, Weather&& a_weather)
	{
		std::vector<RegionCandidate> candidates;
		for (const auto& entry : a_entries) {
			const RegionEntry& region = entry;
			if (region.deleted || (region.worldspace != 0 && region.worldspace != a_worldspace) || !region.hasArea ||
				!a_holds(entry)) {
				continue;
			}
			if (const std::optional<RegionCandidate> weather = a_weather(entry)) {
				candidates.push_back({ region.id, weather->priority, weather->override });
			}
		}
		return WeatherRegion(candidates);
	}

	// Our weather region from the game's stored pick. The game picks on entering a cell (at the position it entered at)
	// and keeps that pick until the next cell. A forced weather clears it (Sky::ForceWeather, +6BFCE0, ID 2208861, as our
	// follower's snap and the console's fw do), and so does a weather set without forcing it (Sky::SetWeather, +6BFB60,
	// ID 2208859, as a script or the console's sw may). So the stored pick is remembered for the cell it was read in.
	// Read first after a way in the game picks on (another exterior cell, out of an interior, a load, by the cell-change
	// sink +DA6930, ID 2233963, and the hot-load sink +DA6AD0, ID 2233964), it is the game's pick for this cell, none
	// included. A cell entered from outside a region's area has no weather region, though the player walks into the area
	// later in the cell. Only where no such way in was seen (a session's start, when a weather forced earlier may have
	// cleared it) is a stored none taken as unknown, and the pick made at our position instead.
	//
	// One gap is left. A weather set by someone else between the cell change and our first read of the new cell clears
	// the pick before we see it. That first read is then none and is kept as this cell's pick, so we have no weather
	// region until the next cell, and only the three-cell distance can put us with the host there. It takes a script's
	// or the console's weather change in the moment after a cell change (our own first read comes at our next weather
	// check), and it costs only that cell. `net status` shows it, with gameRegion= none while pickedRegion= names a region.
	class RegionMemory
	{
	public:
		// a_cell: our exterior cell's form id; a_stored: the game's stored pick now (0: none); a_pick: the pick made where
		// we stand, asked only when needed.
		template <class Pick>
		std::uint32_t Region(std::uint32_t a_cell, std::uint32_t a_stored, Pick&& a_pick)
		{
			if (a_cell != cell) {
				known = cell != 0 || picksAgain;  // the game picked on our way in: its pick, none or not, is this cell's
				cell = a_cell;  // another cell: the pick kept was the last one's
				kept = 0;
			}
			if (a_stored != 0) {
				kept = a_stored;
				known = true;
			}
			return known ? kept : a_pick();
		}

		// Nothing kept. a_picksAgain: the game picks again on the way back out (inside, a load); not at a session's end.
		void Forget(bool a_picksAgain)
		{
			cell = 0;
			kept = 0;
			known = false;
			picksAgain = a_picksAgain;
		}

	private:
		std::uint32_t cell = 0;
		std::uint32_t kept = 0;
		bool          known = false;       // kept is the game's pick for this cell (0: it picked none)
		bool          picksAgain = false;  // the next cell read is one the game has just picked for (not at the plugin's start)
	};

	// Where a weather region can't be read on either side (a cell with none), the host's weather is followed within this of
	// it instead: three exterior cells (4096 units each), about a region's edge to its middle in the Commonwealth's smaller
	// ones; let go again only past four, so a player at the edge doesn't go in and out.
	inline constexpr float CELL_UNITS = 4096.0f;
	inline constexpr float FOLLOW_DISTANCE = 3.0f * CELL_UNITS;
	inline constexpr float LEAVE_DISTANCE = 4.0f * CELL_UNITS;
	// A move in or out of the host's weather region counts once it has held this long, so a player walking along the
	// edge (a cell of one region, a cell of the other) doesn't switch the weather back and forth.
	inline constexpr Clock::duration EDGE_HOLD = std::chrono::seconds{ 5 };

	// Whether we are in the host's weather region (in its land, both outside: WorldClock checks that first).
	class Range
	{
	public:
		// a_ours and a_host: the weather regions of our cell and the host's (0: none could be read); a_distance: from us to
		// the host, in units. The first answer after Forget is taken at once; a change after that once it has held EDGE_HOLD.
		bool Update(std::uint32_t a_ours, std::uint32_t a_host, float a_distance, Clock::time_point a_now)
		{
			bool in = false;
			if (a_ours != 0 && a_host != 0) {
				in = a_ours == a_host;
			} else {
				in = a_distance <= (known && with ? LEAVE_DISTANCE : FOLLOW_DISTANCE);  // no number: out
			}
			if (!known) {
				known = true;
				with = in;
				since.reset();
			} else if (in == with) {
				since.reset();
			} else if (!since) {
				since = a_now;
			} else if (a_now - *since >= EDGE_HOLD) {
				with = in;
				since.reset();
			}
			return with;
		}

		// Another land, no report of the host's, a load, the session's end: the next answer is taken at once.
		void Forget()
		{
			known = false;
			since.reset();
		}

	private:
		bool                             known = false;
		bool                             with = false;
		std::optional<Clock::time_point> since;
	};

	// Where the sky's weather time (Sky::lastWeatherUpdate, an hour of the day) goes when the clock is moved from a_from to
	// a_to (WorldClock's following of the host's time): along with it, so the time the weather has run stays as it was. A
	// clock moved hours on (or back across the hour it started, which reads as a day gone by) would otherwise run every
	// weather's time out at once, and the game would let ours go and pick its own.
	[[nodiscard]] inline float WeatherTimeMoved(float a_since, float a_from, float a_to)
	{
		const double moved = std::fmod(static_cast<double>(a_since) + a_to - a_from + 48.0, 24.0);
		return std::isfinite(moved) ? static_cast<float>(moved) : a_since;
	}

	// Saves. The sky's forced weather is written into a save (and read back with it), so a lock of ours would follow the
	// player into a load of that save alone, forced until the game lets it go. So it never goes into one: just before a save
	// is written it is unforced (the sky keeps showing the same weather, only not forced: nothing to see), and right after,
	// still following, forced again. Should that fail, the save's co-save says so, and its load lets the lock go
	// (LoadedLock). A forced weather a save holds without that record is the player's game's own (a quest, the console):
	// builds before this one never forced the host's weather over the region's at all.

	// The weather to unforce for the save about to be written: ours, while our sky has it forced (0: none of ours).
	[[nodiscard]] inline std::uint32_t UnforceForSave(std::uint32_t a_asked, std::uint32_t a_forced)
	{
		return a_asked != 0 && a_forced == a_asked ? a_asked : 0;
	}

	// The save is written: whether to force a_unforced (UnforceForSave's) again. Only while we still follow it and nothing
	// else forced a weather meanwhile.
	[[nodiscard]] inline bool ForceAfterSave(std::uint32_t a_unforced, std::uint32_t a_asked, std::uint32_t a_forced)
	{
		return a_unforced != 0 && a_asked == a_unforced && a_forced == 0;
	}

	enum class Loaded
	{
		kNone,     // no lock of ours in the save: its forced weather, if any, is its own
		kKeep,     // ours, and the session we are in wants that very weather: kept (the follower holds it on)
		kRelease,  // ours: let go, our game's own weather comes back (in a session, the host's follows at once)
	};

	// A save was loaded whose co-save says it was written with our lock on a_recorded (0: no such record); our sky's forced
	// weather is a_forced, and a_place and a_host say what the session wants now.
	[[nodiscard]] inline Loaded LoadedLock(std::uint32_t a_recorded, std::uint32_t a_forced, Place a_place, std::uint32_t a_host)
	{
		if (a_recorded == 0 || a_forced != a_recorded) {
			return Loaded::kNone;
		}
		return a_place == Place::kWith && a_host == a_recorded ? Loaded::kKeep : Loaded::kRelease;
	}

	class Follower
	{
	public:
		// Where we are (a_place), what the host's sky shows by its last report (a_host) and what ours does (a_sky). Asked
		// every second or so, and on each report.
		[[nodiscard]] Action Decide(Place a_place, const Shown& a_host, const Sky& a_sky, Clock::time_point a_now)
		{
			if (a_place != Place::kWith || a_host.weather == 0) {
				// Back with the host (a join, a load, outside again, from another land), its weather comes at once. Out of
				// its weather region, our sky is our region's, so walking back into the host's is a change of weather like
				// any crossing of regions: ours changes to the host's as slowly as it changes weather itself.
				if (a_place == Place::kOutOfRange) {
					fresh = false;
					walkedIn = true;
				} else {
					fresh = true;
				}
				if (a_place == Place::kPaused || (a_place == Place::kWith && a_host.weather == 0)) {
					return {};
				}
				// Our game's own weather. Only one we forced is let go; one something else forced (a quest, the console)
				// stays.
				const auto had = std::exchange(asked, 0u);
				return had != 0 && a_sky.forced == had ? Action{ Step::kRelease, had } : Action{};
			}
			const auto host = a_host.weather;
			if (fresh || host != asked) {
				const bool arriving = std::exchange(fresh, false);
				const bool entering = std::exchange(walkedIn, false);
				asked = host;
				askedAt = a_now;
				if (a_sky.shown.weather == host) {
					return Settled(host, a_sky);
				}
				if (!arriving && entering) {
					// Into the host's weather region on foot: ours changes to the host's, as slowly as at any region's edge.
					return { Step::kChange, host };
				}
				const bool hostChanging = a_host.outgoing != 0 && a_host.outgoing != host;
				if (!arriving && hostChanging) {
					// The host's game is changing weather: ours makes the same change, which takes as long.
					return { Step::kChange, host };
				}
				// At once: on arriving (a join, a load, outside again), or when the host's changed at once (the console, its
				// own arrival). Arriving partway through a change of the host's: under halfway, ours takes the weather the
				// host's is changing from, then makes the whole change from its start (ending up to half a change after the
				// host's); from halfway on, the host's new weather at once (up to half a change before it).
				if (arriving && hostChanging && a_host.transition < 0.5f) {
					return { Step::kSnap, a_host.outgoing, host };
				}
				return { Step::kSnap, host };
			}
			if (a_sky.shown.weather == host) {
				return Settled(host, a_sky);
			}
			if (a_sky.forced == host && a_now - askedAt < PENDING) {
				return {};  // ours finishes a change of its own first, then makes the host's
			}
			// Our game went its own way (its region's weather, a radiation storm, the console, a script): back at once.
			askedAt = a_now;
			return { Step::kSnap, host };
		}

		// A load, a join: the next weather is taken at once.
		void Fresh()
		{
			fresh = true;
			walkedIn = false;
		}

		// The session's end: forgets the weather we asked for (returned, for the caller to let go) and starts afresh.
		std::uint32_t Forget()
		{
			Fresh();
			return std::exchange(asked, 0u);
		}

		// The host's weather we last asked our sky for (0: none: our game's own).
		[[nodiscard]] std::uint32_t Asked() const { return asked; }

	private:
		[[nodiscard]] static Action Settled(std::uint32_t a_host, const Sky& a_sky)
		{
			if (a_sky.forced != a_host) {
				return { Step::kLock, a_host };  // shown, but our region could change it: a load, the game let it go
			}
			// While a change to it still runs, its time is that change's.
			return a_sky.shown.outgoing == 0 ? Action{ Step::kHold, a_host } : Action{};
		}

		bool              fresh = true;
		bool              walkedIn = false;  // out of the host's weather region since we last asked for its weather
		std::uint32_t     asked = 0;
		Clock::time_point askedAt{};
	};
}
