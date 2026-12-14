#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <span>
#include <vector>

// A quest fight that was won stays won in a game that comes to it later (GitHub #771). Kept free of the game so it can be
// tested: the server keeps the List, each game a Book.
//
// A shared quest's single alias that creates its reference (QuestActors.h: Match::kAlias; FILL_CREATED) makes a new
// creature each time the quest starts in a game: the alias fill's created case (+675D60, ID 2207851, case 4) rolls the
// alias's leveled actor and makes a temporary reference of it at the alias's linked marker, called for every alias from
// the quest's start (FillAliases +66EE80, ID 2207786). The two games' creatures of that alias pair as one (QuestActors.h).
// A game that restarts after the fight, or that joins after it, runs the quest again from its catch-up (the session's
// stages in order): its start makes the alias's creature anew, alive. DN119Fight (Rotten Landfill) made four new molerats
// that way; as a player came near they were shared as new spawns and the other game placed copies, so the fight was on
// again in both games (0.28.0). The deaths of the first ones were never the session's to keep: a spawn's death ends the
// spawn, and is kept nowhere (docs/DESIGN.md, "Deaths that end").
//
// So the server keeps the aliases whose creature died as a spawn (List): a death of a kQuestActor spawn puts its alias on
// the list, a new one of that alias granted takes it off (a respawn of a live fight, DN119's own respawns among them, or a
// new run). Each game hears the whole list as it changes and in each world state, before its quest stages (kQuestAliasDeaths).
// A game's own new creature from an alias on the list is killed quietly there (the console's kill, no killer: no XP, no
// crime; the quest's own death events run as for any death, so a quest that counts its dead goes on) and is never shared
// (Book::Judge: kHold). Unless that alias's creature died in this game's own world since it last loaded (DiedHere): a live
// fight's respawn, which the quest's script makes after the last one died here, is a creature of the fight still going.
// Until the list has come after a welcome or a load, such a creature is not shared yet (kWait): the list says whether it is
// one the session saw die.
//
// A collection's member (Match::kNear) or a script's placing (Match::kPlaced) is left as it was: neither names one creature
// by its alias alone.
namespace QuestAliasDeaths
{
	using Key = Protocol::QuestAliasKey;

	// The server's list, oldest first, at most Protocol::MAX_QUEST_ALIAS_DEATHS (the oldest goes past them).
	class List
	{
	public:
		// A spawn of that alias died: true when the list changed (it is the newest now).
		bool Died(const Key& a_key)
		{
			const bool had = !keys.empty() && keys.back() == a_key;
			if (had) {
				return false;
			}
			std::erase(keys, a_key);
			keys.push_back(a_key);
			if (keys.size() > Protocol::MAX_QUEST_ALIAS_DEATHS) {
				keys.erase(keys.begin(), keys.begin() + static_cast<std::ptrdiff_t>(keys.size() - Protocol::MAX_QUEST_ALIAS_DEATHS));
			}
			return true;
		}

		// A spawn of that alias was granted: a live one again. True when the list changed.
		bool Granted(const Key& a_key) { return std::erase(keys, a_key) != 0; }

		[[nodiscard]] bool Holds(const Key& a_key) const { return std::ranges::contains(keys, a_key); }

		void Restore(std::span<const Key> a_keys)
		{
			keys.clear();
			for (const auto& key : a_keys) {
				Died(key);
			}
		}

		void Clear() { keys.clear(); }

		[[nodiscard]] const std::vector<Key>& Keys() const { return keys; }

	private:
		std::vector<Key> keys;
	};

	// One alias that keys our creature (Spawns' KeysOf), and whether it is a single alias that created it
	// (QuestActors::Match::kAlias): only those are judged.
	struct Held
	{
		Key  key;
		bool single = false;
	};

	enum class Verdict
	{
		kShare,  // none of its aliases is the session's dead: as before
		kWait,   // the list has not come since the welcome or the load: not shared yet
		kHold,   // its alias's creature died in the session, and not here: killed quietly, never shared
	};

	// A game's copy of the list, and the aliases whose creature died in its own world since it last loaded.
	class Book
	{
	public:
		// The server's list (kQuestAliasDeaths): the session's from now on.
		void Heard(std::span<const Key> a_list)
		{
			dead.clear();
			dead.insert(a_list.begin(), a_list.end());
			current = true;
		}

		// A welcome into a session: the list comes with the world state.
		void Welcomed() { current = false; }

		// A save loaded: our world's own deaths went with the world before, and the list comes again with the world state
		// asked for.
		void Loaded()
		{
			diedHere.clear();
			current = false;
		}

		// The session ended: its list goes. Our world goes on, and what died in it is still so (a rejoin mid-fight).
		void Reset()
		{
			dead.clear();
			current = false;
		}

		// A creature of ours died here, not by a hold of ours (Spawns::OnLocalDeath; one we paired with a friend's spawn,
		// killed for its death there, too): its aliases' next creatures are a live fight's.
		void DiedHere(std::span<const Held> a_keys)
		{
			for (const auto& held : a_keys) {
				if (held.single && diedHere.size() < MAX_DIED_HERE) {
					diedHere.insert(held.key);
				}
			}
		}

		[[nodiscard]] Verdict Judge(std::span<const Held> a_keys) const
		{
			bool any = false;
			for (const auto& held : a_keys) {
				if (!held.single) {
					continue;
				}
				any = true;
				if (current && dead.contains(held.key) && !diedHere.contains(held.key)) {
					return Verdict::kHold;
				}
			}
			return any && !current ? Verdict::kWait : Verdict::kShare;
		}

		// The first of its single aliases the session has dead (for the log): nothing when none is.
		[[nodiscard]] std::optional<Key> DeadOf(std::span<const Held> a_keys) const
		{
			for (const auto& held : a_keys) {
				if (held.single && dead.contains(held.key)) {
					return held.key;
				}
			}
			return std::nullopt;
		}

		[[nodiscard]] bool        Current() const { return current; }
		[[nodiscard]] std::size_t Size() const { return dead.size(); }
		[[nodiscard]] std::size_t DiedHereCount() const { return diedHere.size(); }

		// More aliases than a world's fights hold: past this, no more are noted (a creature of one not noted is held).
		static constexpr std::size_t MAX_DIED_HERE = 1024;

	private:
		std::set<Key> dead;
		std::set<Key> diedHere;
		bool          current = false;
	};
}
