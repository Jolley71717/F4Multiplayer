#pragma once

#include "Protocol.h"
#include "game/LinkOutbox.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <set>
#include <span>
#include <utility>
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
// new run). Each game hears the list as it changes and in each world state, before its quest stages (kQuestAliasDeaths).
// A game's own new creature from an alias on the list is killed quietly there (the console's kill, no killer: no XP, no
// crime; the quest's own death events run as for any death, so a quest that counts its dead goes on) and is never shared
// (Book::Judge: kHold). Unless that alias's creature died in this game's own world since it last loaded (DiedHere): a live
// fight's respawn, which the quest's script makes after the last one died here, is a creature of the fight still going.
// Killing ours can bring the next one: a quest whose fight isn't over respawns its dead (DN119FightController: a new one 5 to 10 s
// after each death, until its doneStage). A game that comes back in the middle of a fight would kill those without end (rig,
// 2026-12-22: 17 in a minute), and each counts as a death to that quest. So ours is killed once while no stage of the quest
// waits here, and what its quest makes after that is the fight still going, shared. While friends' stages of it still wait
// (the one that ends the respawns may be among them) the first is killed, a later one waits unshared, and once they are set that
// one is killed too: at most two for an alias in a world (Book::KilledFor).
// Until the list has come after a welcome or a load, such a creature is not shared yet (kWait): the list says whether it is
// one the session saw die.
//
// Only a quest the engine runs once is judged (Judged): one with the run-once flag (TESQuest::data.flags 0x100). The
// engine starts such a quest once in a world: the start (+66E340, ID 2207784) sets TESQuest::alreadyRun (+0x2B6) and marks
// the quest changed for the save (change flag 0x4000000), and EnsureQuestStarted (+66B440, ID 2207742) refuses to start a
// run-once quest that has run. The save keeps alreadyRun (written at +66C490, ID 2207766, read back at +66CA40, ID 2207767,
// cleared at +66D580, ID 2207769 for a world reverted to before the start), and Quest.Reset (+1185E50, ID 2254376; its
// TESQuest reset +66BB30, ID 2207747, clears the stages and the current stage) leaves it. So a run-once quest's alias makes
// a second creature only in a world from before its run: a game that joined or restarted with an older save, or the host's
// game loading one. A quest that can run again (no run-once flag: a radiant, a bounty, one a script stops and starts, or
// one that starts with the game) makes a new creature for each new run, which is a new fight, never a won one: its aliases
// may be on the server's list (the server knows no quest's flags), but none of its creatures is ever held or waits. Left
// open: Quest.Reset on a run-once quest that starts enabled starts it again (+1185E50 calls BGSStoryTeller::BeginStartUpQuest
// +7FF280, ID 2214209, which runs the start without the run-once check). The game's scripts that reset their own quest
// reset ones with no run-once flag (MS04MemoryDenSceneHandler, the Institute's repeatable InstR quests).
//
// The host's game loading a save from before the fight: the session's quest stages are kept and sent to it again, as to any
// game after a load, and so is this list, but for the deaths that are its world's own, as with the session's dead NPCs
// (Server's hostDeaths): a death the host's game reported with no friend near (List::Died's a_hostsOwn) is left out of the
// list its game hears (List::For). Its save is the truth about that fight: from before it, its quest makes the creature
// anew and alive, its game shares it, and the grant takes the alias off the list for everyone (a host who died in the fight
// alone and loads finds its enemies alive). A death a friend may have seen stays a shared event: the host's game hears it,
// and its new creature of that alias is held as in any other game, as a friend's copy of it lies dead.
//
// A creature that died without being shared (one blow before it turned hostile, past our share of spawns, or before the
// server answered) is no spawn's death, so its game says so itself (kReportQuestAliasDeath, Reports): the server lists its
// alias as it does a spawn's, unless another game still has a live one of it.
//
// A death while our link is down in a session reaches nobody, and one told just before we noticed may have gone into a link
// the server had dropped. Both are kept (Kept) for a welcome back into the same session, as the quests' stages and the
// world's pickups are (LinkOutbox.h), and told once the list has come. A quest must never lose a creature that lives, so a
// kept death goes whenever it may not be the session's: another session, a load, a link down past
// LinkOutbox::Outbox's RECONNECT_GRACE (playing alone by then), a session that went back with the host's save meanwhile, or
// a new creature of that alias alive here. Only a creature whose alias was noted while the session ran is kept: out of it
// our game can't tell which quests the session shares. The host's own game keeps none. Its link to its server can fail too (20 s
// of silence, in a long stall), and a late death has no place, so the server could take one no friend saw for a shared one: a
// save of the host's from before the fight would then find the creature dead.
//
// A collection's member (Match::kNear) or a script's placing (Match::kPlaced) is left as it was: neither names one creature
// by its alias alone.
namespace QuestAliasDeaths
{
	using Key = Protocol::QuestAliasKey;

	// TESQuest::data.flags' run-once bit (QuestActors::QUEST_RUN_ONCE, CommonLibF4's QuestFlag::kRunOnce).
	inline constexpr std::uint16_t QUEST_RUN_ONCE = 0x0100;

	// Whether our creature's alias is judged against the list: a single alias that created it (QuestActors::Match::kAlias),
	// of a quest with those flags that the engine runs once in a world.
	[[nodiscard]] constexpr bool Judged(bool a_singleAlias, std::uint16_t a_questFlags) { return a_singleAlias && (a_questFlags & QUEST_RUN_ONCE) != 0; }

	// The server's list, oldest first, at most Protocol::MAX_QUEST_ALIAS_DEATHS (the oldest goes past them).
	class List
	{
	public:
		// A spawn of that alias died: true when the list changed (it is the newest now, or the host's game hears it now).
		// a_hostsOwn: the host's game reported it with no friend near. An alias stays the host's own only while every death
		// of it on the list was.
		bool Died(const Key& a_key, bool a_hostsOwn = false)
		{
			const auto it = std::ranges::find(entries, a_key, &Entry::key);
			const bool hostsOwn = a_hostsOwn && (it == entries.end() || it->hostsOwn);
			if (it != entries.end() && std::next(it) == entries.end() && it->hostsOwn == hostsOwn) {
				return false;
			}
			if (it != entries.end()) {
				entries.erase(it);
			}
			entries.push_back({ a_key, hostsOwn });
			if (entries.size() > Protocol::MAX_QUEST_ALIAS_DEATHS) {
				entries.erase(entries.begin(), entries.begin() + static_cast<std::ptrdiff_t>(entries.size() - Protocol::MAX_QUEST_ALIAS_DEATHS));
			}
			return true;
		}

		// A spawn of that alias was granted: a live one again. True when the list changed.
		bool Granted(const Key& a_key) { return std::erase_if(entries, [&](const Entry& a_entry) { return a_entry.key == a_key; }) != 0; }

		[[nodiscard]] bool Holds(const Key& a_key) const { return std::ranges::contains(entries, a_key, &Entry::key); }

		// The file's list (Keys) and which of them are the host's own (HostsOwn).
		void Restore(std::span<const Key> a_keys, std::span<const Key> a_hostsOwn = {})
		{
			entries.clear();
			for (const auto& key : a_keys) {
				Died(key, std::ranges::contains(a_hostsOwn, key));
			}
		}

		// Those of the quests a_of says are let go (their mod is another version now, where an alias's number may stand for
		// someone else): how many went.
		template <class Of>
		std::size_t Forget(Of&& a_of)
		{
			return std::erase_if(entries, [&](const Entry& a_entry) { return a_of(a_entry.key.quest); });
		}

		void Clear() { entries.clear(); }

		[[nodiscard]] std::vector<Key> Keys() const { return For(false); }

		// The list as a game hears it: the host's game (a_host) without its world's own.
		[[nodiscard]] std::vector<Key> For(bool a_host) const
		{
			std::vector<Key> out;
			out.reserve(entries.size());
			for (const auto& entry : entries) {
				if (!a_host || !entry.hostsOwn) {
					out.push_back(entry.key);
				}
			}
			return out;
		}

		[[nodiscard]] std::vector<Key> HostsOwn() const
		{
			std::vector<Key> out;
			for (const auto& entry : entries) {
				if (entry.hostsOwn) {
					out.push_back(entry.key);
				}
			}
			return out;
		}

		[[nodiscard]] std::size_t Size() const { return entries.size(); }

	private:
		struct Entry
		{
			Key  key;
			bool hostsOwn = false;
		};
		std::vector<Entry> entries;
	};

	// One alias that keys our creature (Spawns' KeysOf), and whether it is judged (Judged): only those are.
	struct Held
	{
		Key  key;
		bool judged = false;
	};

	// The alias a creature of ours is reported dead under when nothing shared it: the one it would have been shared under
	// (QuestActors::Canonical, the lowest of its keys), as the grant of a new one takes that alias off the list. None when
	// that one isn't judged.
	[[nodiscard]] constexpr std::optional<Key> ToReport(std::span<const Held> a_keys)
	{
		const Held* lowest = nullptr;
		for (const auto& held : a_keys) {
			if (held.key.quest != 0 && (!lowest || held.key < lowest->key)) {
				lowest = &held;
			}
		}
		return lowest && lowest->judged ? std::optional{ lowest->key } : std::nullopt;
	}

	// A creature of ours that died here, as its death event finds it.
	struct Fallen
	{
		bool inSession = false;        // we are in a session
		bool held = false;             // we killed it because its alias is on the list
		bool killedForReport = false;  // we killed it for another game's report of its death
		bool shared = false;           // a spawn of ours the server granted: its death is reported as that spawn's
		bool friends = false;          // it stands for a friend's spawn: that one's death is the session's
		bool reported = false;         // its death went out as it began to fall (NpcHold::SpawnFalls); its spawn may be over since, so shared no longer says it
	};

	// Whether its death goes to the server under its alias (ToReport): only when nothing else tells it, and never one the
	// session's own word killed here.
	[[nodiscard]] constexpr bool Reports(const Fallen& a_fallen)
	{
		return a_fallen.inSession && !a_fallen.held && !a_fallen.killedForReport && !a_fallen.shared && !a_fallen.friends && !a_fallen.reported;
	}

	enum class Verdict
	{
		kShare,  // none of its aliases is the session's dead: as before
		kWait,   // the list has not come since the welcome or the load, or one of its alias was killed and stages still wait: not shared yet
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
			heldEarly.clear();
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
				if (held.judged && diedHere.size() < MAX_DIED_HERE) {
					diedHere.insert(held.key);
				}
			}
		}

		// Ours was killed for its alias on the list (kHold). a_stagesWait: friends' stages of its quest still wait here. Once none
		// does, its aliases' next creatures are the fight still going, as after a death here.
		void KilledFor(std::span<const Held> a_keys, bool a_stagesWait)
		{
			if (!a_stagesWait) {
				DiedHere(a_keys);
				return;
			}
			for (const auto& held : a_keys) {
				if (held.judged && heldEarly.size() < MAX_DIED_HERE) {
					heldEarly.insert(held.key);
				}
			}
		}

		[[nodiscard]] Verdict Judge(std::span<const Held> a_keys, bool a_stagesWait = false) const
		{
			bool any = false;
			for (const auto& held : a_keys) {
				if (!held.judged) {
					continue;
				}
				any = true;
				if (current && dead.contains(held.key) && !diedHere.contains(held.key)) {
					return a_stagesWait && heldEarly.contains(held.key) ? Verdict::kWait : Verdict::kHold;
				}
			}
			return any && !current ? Verdict::kWait : Verdict::kShare;
		}

		// The first of its judged aliases the session has dead (for the log): nothing when none is.
		[[nodiscard]] std::optional<Key> DeadOf(std::span<const Held> a_keys) const
		{
			for (const auto& held : a_keys) {
				if (held.judged && dead.contains(held.key)) {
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
		std::set<Key> heldEarly;  // killed for the list while stages of their quest still waited here
		bool          current = false;
	};

	// Our creatures' deaths that the session may not have heard, for a welcome back into it: a friend's game's, never the host's.
	class Kept
	{
	public:
		using Clock = std::chrono::steady_clock;
		using Outbox = LinkOutbox::Outbox<Key>;
		static constexpr auto        GRACE = Outbox::RECONNECT_GRACE;
		static constexpr auto        RESEND_WINDOW = Outbox::RESEND_WINDOW;
		static constexpr std::size_t MAX = 32;  // under the server's burst of deaths (DEATH_BURST), as they go at once; past it the creature lives

		// a_hosting: ours is the host's game. a_wentBack: how often the session went back with a save of the host's
		// (Protocol::Welcome::wentBack).
		void Welcomed(std::uint64_t a_session, std::uint32_t a_wentBack, bool a_hosting, Clock::time_point a_now)
		{
			hosting = a_hosting;
			if (hosting || !lostAt || a_now - *lostAt >= GRACE || a_session != session || a_wentBack != wentBack) {
				deaths.clear();
			}
			again.clear();
			for (const auto& death : std::exchange(deaths, {})) {
				again.push_back(death.key);
			}
			lostAt.reset();
			inSession = true;
			session = a_session;
			wentBack = a_wentBack;
		}

		// The link failed, as our game notices: what was told within RESEND_WINDOW may not have arrived.
		void Lost(Clock::time_point a_now)
		{
			if (!inSession) {
				return;  // a try to come back failed: still the same loss
			}
			std::erase_if(deaths, [&](const Death& a_death) { return a_now - a_death.at >= RESEND_WINDOW; });
			for (const auto& key : std::exchange(again, {})) {  // the link failed again before they were told
				Lives(key);
				deaths.push_back({ key, a_now });
			}
			inSession = false;
			lostAt = a_now;
		}

		// We left, or go to another server: nothing of this session goes to the next.
		void Left() { *this = {}; }

		// A save loaded: the deaths were the world's before it. One loaded while the link is down keeps none after it either.
		void Loaded()
		{
			deaths.clear();
			again.clear();
			lostAt.reset();
		}

		// Our creature of that alias died: told to the session, or with the link down.
		void Died(const Key& a_key, Clock::time_point a_now)
		{
			if (hosting) {
				return;
			}
			if (inSession) {
				std::erase_if(deaths, [&](const Death& a_death) { return a_now - a_death.at >= RESEND_WINDOW; });
			} else if (!lostAt || a_now - *lostAt >= GRACE) {
				return;
			}
			Lives(a_key);  // once each, at its newest
			if (deaths.size() < MAX) {
				deaths.push_back({ a_key, a_now });
			}
		}

		// A creature of that alias is alive here.
		void Lives(const Key& a_key)
		{
			std::erase_if(deaths, [&](const Death& a_death) { return a_death.key == a_key; });
			std::erase(again, a_key);
		}

		// The session's list came after a welcome: those to tell now, each once more kept as told. a_alive(key): our game has a
		// living creature in that alias.
		template <class Alive>
		std::vector<Key> Take(Clock::time_point a_now, Alive&& a_alive)
		{
			if (!inSession) {
				return {};
			}
			auto out = std::exchange(again, {});
			std::erase_if(out, a_alive);
			for (const auto& key : out) {
				Died(key, a_now);
			}
			return out;
		}

		[[nodiscard]] std::size_t Size() const { return deaths.size(); }

	private:
		struct Death
		{
			Key               key;
			Clock::time_point at;
		};

		std::vector<Death>               deaths;
		std::vector<Key>                 again;  // to be told in this session
		std::optional<Clock::time_point> lostAt;
		std::uint64_t                    session = 0;
		std::uint32_t                    wentBack = 0;
		bool                             inSession = false;
		bool                             hosting = false;
	};
}
