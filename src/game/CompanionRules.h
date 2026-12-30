#pragma once

#include "Protocol.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// What our game says and does about companions (protocol 65), kept free of the game so it can be tested
// (tests/CompanionRulesTests.cpp); Companions.cpp reads the Followers quest's aliases and runs the dismissal.
//
// Each look, the aliases' contents (Companion, DogmeatCompanion) are compared with what was reported: an NPC they hold
// now is reported recruited, one they let go of is reported let go, and a report the server hasn't answered is made
// again after REPORT_RETRY. The server's word on an NPC (CompanionOwner): ours, and it stays; another player's (here, or
// held for one who left) while our aliases hold it, and our recruit was refused: the game dismisses our copy (the
// Followers script's quiet dismissal), a moment after the word (the recruit's own scripts finish first), again every
// DISMISS_RETRY while the aliases still hold it, DISMISS_TRIES times, then leaves it (a dismissal that never takes is
// logged, and nothing else is tried: the game is as it was before this feature). A word that names a player for an NPC
// we never recruited is news of theirs (the log, `net status`).
//
// A companion their own quest keeps ours while no alias holds them (Held::kept: Curie at the lab in a game that drives
// her quest) is reported held like any other. Two games can each keep her so (the owner's, and a friend's whose own
// play carried her quest on while the owner was away, once the owner is back): the server keeps her the first one's,
// and the other's keep is refused. There is no alias to dismiss her from, so nothing is dismissed and no notice is
// shown (the player recruited nobody): the keep is reported again once the other lets her go, and afresh if an alias
// takes her meanwhile (that hold is dismissed as any refused recruit).
namespace CompanionRules
{
	using Clock = std::chrono::steady_clock;
	using State = Protocol::CompanionState;

	constexpr auto REPORT_RETRY = std::chrono::seconds(5);
	constexpr auto DISMISS_DELAY = std::chrono::seconds(1);
	constexpr auto DISMISS_RETRY = std::chrono::seconds(10);
	constexpr int  DISMISS_TRIES = 3;

	// Our copy of a companion the server says is another player's, while that player is in the session, is dismissed once
	// their stand-in stands within this of it here (the same cell, or the same worldspace): an owner's companion follows
	// them, and its copy here is placed where their game has it, so the two are together whenever the owner's word is true.
	// While they are here but not beside it, it waits, at most OWNER_WAIT, then goes all the same. One whose owner left the
	// session (held for them) goes as soon as it is due, as before.
	constexpr float OWNER_BESIDE_COPY = 4096.0f;
	constexpr auto  OWNER_WAIT = std::chrono::minutes(5);

	// Where the owner the server named stands to our copy, as the game sees it.
	enum class OwnerAt : std::uint8_t
	{
		kBeside,  // their stand-in is beside our copy (OwnerBesideCopy)
		kAway,    // they are in the session, somewhere else
		kGone,    // not in the session (or none named)
	};

	// Whether a due dismissal goes now: beside its owner, its owner gone (or held for them by the server), or waited
	// OWNER_WAIT for them already.
	[[nodiscard]] constexpr bool DismissNow(OwnerAt a_owner, bool a_held, Clock::duration a_waited)
	{
		return a_held || a_owner != OwnerAt::kAway || a_waited >= OWNER_WAIT;
	}

	// Where a player's stand-in or our copy stands, as OwnerBesideCopy compares them: an interior cell (worldspace 0) or a
	// worldspace (cell 0), and where in it.
	struct Place
	{
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		float         x = 0.0f, y = 0.0f, z = 0.0f;
	};

	// Whether the owner's stand-in (where they last said they are; nothing if not heard from, or gone) is beside our copy
	// (nothing: not in our world). Another space, or coordinates that aren't numbers, are never beside.
	[[nodiscard]] inline bool OwnerBesideCopy(const std::optional<Place>& a_owner, const std::optional<Place>& a_copy)
	{
		if (!a_owner || !a_copy || a_owner->cell != a_copy->cell || a_owner->worldspace != a_copy->worldspace) {
			return false;
		}
		const float dx = a_owner->x - a_copy->x, dy = a_owner->y - a_copy->y, dz = a_owner->z - a_copy->z;
		const float squared = dx * dx + dy * dy + dz * dz;
		return squared >= 0.0f && squared <= OWNER_BESIDE_COPY * OWNER_BESIDE_COPY;  // NaN fails
	}

	// The follow check (Companions.cpp, for the log and `companions`). The engine takes a player's followers along through a
	// load door, a fast travel or a teleport, and only the local player's: the follow list it reads is the player's own
	// (GetPlayerFollowers, +1122B70 ID 2252439, reads it off the player's extra data, each one checked by +C92E20 ID
	// 2230141, whose follow or escort package must target that player). A friend's companion here is a copy with its AI
	// off (NpcSync mirrors it from the owner's game), in none of our lists, so our player's door never takes it. Whether
	// each companion stands where it should once a player has come through one is what the check says: a short while
	// after our player comes to another space (an interior cell, or a worldspace), each companion our aliases hold and each
	// friend's companion loaded here is logged with where it stands to the player it follows.
	constexpr auto FOLLOW_CHECK_AFTER = std::chrono::seconds(5);

	// Where a companion stands to the player it follows.
	enum class Along : std::uint8_t
	{
		kBeside,     // in the same space, within OWNER_BESIDE_COPY
		kSameSpace,  // in the same space, further off
		kElsewhere,  // in another space
		kUnknown,    // either place unknown: the companion in no cell, or the player never heard from
	};

	[[nodiscard]] inline Along AlongWith(const std::optional<Place>& a_player, const std::optional<Place>& a_companion)
	{
		if (!a_player || !a_companion) {
			return Along::kUnknown;
		}
		if (a_player->cell != a_companion->cell || a_player->worldspace != a_companion->worldspace) {
			return Along::kElsewhere;
		}
		return OwnerBesideCopy(a_player, a_companion) ? Along::kBeside : Along::kSameSpace;
	}

	[[nodiscard]] constexpr std::string_view AlongText(Along a_along)
	{
		switch (a_along) {
		case Along::kBeside:
			return "beside";
		case Along::kSameSpace:
			return "far";  // one word: the dev channel's `companions` prints it as a field
		case Along::kElsewhere:
			return "elsewhere";
		default:
			return "unknown";
		}
	}

	// When the follow check is due: once, FOLLOW_CHECK_AFTER after our player's space (cell for an interior, worldspace
	// outdoors) last changed. The first space seen after a reset (a session start, a load) is only noted: a load puts the
	// companions where the save had them, which says nothing of a door.
	class FollowWatch
	{
	public:
		using Space = std::pair<std::uint32_t, std::uint32_t>;  // cell, worldspace (one of them 0)

		[[nodiscard]] bool Due(Space a_space, Clock::time_point a_now)
		{
			if (!known) {
				known = true;
				space = a_space;
				return false;
			}
			if (a_space != space) {
				space = a_space;
				changedAt = a_now;
				pending = true;
				return false;
			}
			if (pending && a_now - changedAt >= FOLLOW_CHECK_AFTER) {
				pending = false;
				return true;
			}
			return false;
		}

		void Reset() { *this = {}; }

	private:
		bool              known = false;
		bool              pending = false;
		Space             space{};
		Clock::time_point changedAt{};
	};

	// Which of the Followers quest's aliases holds the NPC: the script dismisses each its own way.
	enum class Slot : std::uint8_t
	{
		kCompanion,
		kDogmeat,
	};

	struct Held
	{
		std::uint32_t id = 0;
		Slot          slot = Slot::kCompanion;
		bool          kept = false;  // no alias holds it: its own quest keeps it ours
	};

	// BGSBaseAlias::aliasID of an alias that has none.
	constexpr std::uint32_t NO_ALIAS = 0xFFFFFFFF;

	// An alias of a quest as the lookup sees it: its name (null: none) and its id.
	struct AliasEntry
	{
		const char*   name = nullptr;
		std::uint32_t id = NO_ALIAS;
	};

	// The id of the alias named a_name (case as the game ignores it), or nullopt when there is none. Alias ids start at 0
	// (the Followers quest's Companion alias is 0), so "not there" is never 0.
	[[nodiscard]] inline std::optional<std::uint32_t> AliasNamed(const std::vector<AliasEntry>& a_aliases, std::string_view a_name)
	{
		const auto lower = [](char a_c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(a_c))); };
		for (const auto& alias : a_aliases) {
			if (!alias.name || alias.id == NO_ALIAS) {
				continue;
			}
			const std::string_view name{ alias.name };
			if (std::ranges::equal(name, a_name, {}, lower, lower)) {
				return alias.id;
			}
		}
		return std::nullopt;
	}

	// The Followers quest's two aliases, found by name once: each an id (0 among them) or nullopt (not in this game's quest).
	struct FollowerAliases
	{
		std::optional<std::uint32_t> companion;
		std::optional<std::uint32_t> dogmeat;

		[[nodiscard]] bool Any() const { return companion.has_value() || dogmeat.has_value(); }
	};

	[[nodiscard]] inline FollowerAliases FindFollowerAliases(const std::vector<AliasEntry>& a_aliases, std::string_view a_companion, std::string_view a_dogmeat)
	{
		return { AliasNamed(a_aliases, a_companion), AliasNamed(a_aliases, a_dogmeat) };
	}

	// An alias id for the log: the id, or "none".
	[[nodiscard]] inline std::string AliasText(const std::optional<std::uint32_t>& a_alias)
	{
		return a_alias ? std::to_string(*a_alias) : std::string{ "none" };
	}

	// What the server's word on an NPC means here.
	enum class Verdict : std::uint8_t
	{
		kNone,     // nothing new
		kOurs,     // our companion, granted
		kRefused,  // our aliases hold it and it is another's: dismiss our copy (once per refusal; the notice goes with this)
		kKept,     // its own quest keeps it ours, no alias does, and it is another's: nothing to dismiss (once per refusal)
		kTheirs,   // another player's (we don't hold it)
		kHeld,     // held for a player who left (we don't hold it)
		kFree,     // nobody's now
		kFull,     // the server keeps no more for us: nothing is done (the game's aliases can't reach it)
	};

	struct Word
	{
		Verdict       verdict = Verdict::kNone;
		std::uint32_t playerId = 0;  // the owner named, if any
		bool          held = false;  // ... who left (kRefused: the notice says so)
	};

	struct Dismissal
	{
		std::uint32_t id = 0;
		Slot          slot = Slot::kCompanion;
		int           attempt = 0;  // 1-based
	};

	// A refused recruit leaves our player with the companion they had (the restore). The game's own recruit dismisses the
	// companion before it (read off the game's scripts): FollowersScript.SetCompanion, which each COM quest's stage 80
	// runs, calls DismissDogmeatCompanion(True, False) and then, with a companion in the Companion alias,
	// DismissCompanion(that one, True) (the dismiss message, and the settlement list if the player owns a workshop), which
	// ends in ClearCompanion, before Companion.ForceRefTo(the recruit); SetDogmeatCompanion dismisses the Companion alias's
	// the same way before DogmeatCompanion.ForceRefTo. So the old one is let go a moment before the recruit is held, in
	// one look or two. A recruit first held within SWITCH_WINDOW of our letting go of a companion the server said was ours
	// is taken for a switch, and that companion is its "previous". Refused, and its dismissal taken (the aliases let it
	// go), the previous one is recruited again, RESTORE_DELAY later, the game's own way (Companions.cpp): with both
	// aliases empty the game's recruit dismisses nobody, so no message or list is shown a second time. Not once the
	// aliases hold anyone else (our player recruited another meanwhile), nor one the server says is another's now, nor
	// after RESTORE_WAIT. The restored one is reported recruited as any recruit; if that is refused too (someone took it
	// in between) it is dismissed, and nothing is restored after it: only one the server said was ours is ever a previous.
	constexpr auto SWITCH_WINDOW = std::chrono::seconds(3);
	constexpr auto RESTORE_DELAY = std::chrono::seconds(1);
	constexpr auto RESTORE_WAIT = std::chrono::minutes(2);

	struct Restore
	{
		std::uint32_t id = 0;    // the companion recruited again
		Slot          slot = Slot::kCompanion;
		std::uint32_t refused = 0;  // the refused recruit it gave way to
	};

	class Book
	{
	public:
		// Each look: what the aliases hold now. The reports to send (recruited, or let go). Not settled (a save or load
		// on, a loading screen up, the game settling after a load, our player in no cell): the aliases read then can be
		// empty for a moment, no let-go the owner made, so nothing is reported or changed, whatever a_held says.
		[[nodiscard]] std::vector<Protocol::CompanionReport> Look(const std::vector<Held>& a_held, Clock::time_point a_now, bool a_settled = true)
		{
			std::vector<Protocol::CompanionReport> reports;
			if (!a_settled) {
				return reports;
			}
			std::vector<std::uint32_t> fresh;  // first held at this look (a switch's recruit, maybe)
			for (const auto& held : a_held) {
				if (!recruited.contains(held.id) && !held.kept) {
					fresh.push_back(held.id);
				}
				auto& entry = recruited[held.id];
				// A refused one an alias now holds that its quest alone kept, or the other way: another hold, reported and
				// judged afresh (a refused keep has nothing to dismiss; a refused alias hold is dismissed).
				if (entry.refused && entry.kept != held.kept) {
					if (!entry.kept && !entry.gaveUp) {
						++dismissed;  // the alias let it go
					}
					entry = {};
				}
				entry.slot = held.slot;
				entry.kept = held.kept;
				if (!entry.reported || (!entry.answered && a_now - entry.reportedAt >= REPORT_RETRY)) {
					entry.reported = true;
					entry.reportedAt = a_now;
					reports.push_back({ held.id, true });
				}
			}
			for (auto it = recruited.begin(); it != recruited.end();) {
				const bool still = std::ranges::any_of(a_held, [&](const Held& a_h) { return a_h.id == it->first; });
				if (still) {
					++it;
					continue;
				}
				if (it->second.refused && !it->second.gaveUp && !it->second.kept) {
					++dismissed;  // the dismissal took (or the player let them go themselves): either way our aliases are free of it
					if (it->second.previous) {
						restore = Pending{ { it->second.previous->id, it->second.previous->slot, it->first }, a_now + RESTORE_DELAY, a_now + RESTORE_WAIT };
						++restoresDue;
					}
				}
				if (it->second.ours && !it->second.kept) {
					lastLetGo = LetGo{ it->first, it->second.slot, a_now };
				}
				reports.push_back({ it->first, false });
				// Said let go: the server's word that it is ours is spent (its "free" follows). Another's word stays: a refused
				// copy let go is still the owner's (the rig saw known drop to 0 while the owner held the companion).
				if (const auto owner = owners.find(it->first); owner != owners.end() && owner->second.playerId == localId && !owner->second.held) {
					owners.erase(owner);
				}
				it = recruited.erase(it);
			}
			// One the server says is ours that the aliases don't hold (a save loaded without it; one let go while we were
			// out of the session, which the rejoin handed back): let go, so the server frees it. Said once; the server's
			// word (free) follows, and a repeat of its word says it again.
			for (auto it = owners.begin(); it != owners.end();) {
				const bool held = std::ranges::any_of(a_held, [&](const Held& a_h) { return a_h.id == it->first; });
				if (it->second.playerId == localId && !it->second.held && !held && !recruited.contains(it->first)) {
					reports.push_back({ it->first, false });
					++letGo;
					it = owners.erase(it);
				} else {
					++it;
				}
			}
			// A recruit first held within SWITCH_WINDOW of our letting go of one that was ours: the game's recruit dismissed
			// that one first (see Restore). Its own let-go, if both came in this look, was noted just above.
			for (const auto id : fresh) {
				if (lastLetGo && lastLetGo->id != id && a_now - lastLetGo->at <= SWITCH_WINDOW) {
					recruited[id].previous = Previous{ lastLetGo->id, lastLetGo->slot };
					lastLetGo.reset();
					++switches;
				}
			}
			return reports;
		}

		// The server's word (kCompanionOwner): what it means for us.
		[[nodiscard]] Word OnOwner(const Protocol::CompanionOwner& a_word, std::uint32_t a_localId, Clock::time_point a_now)
		{
			localId = a_localId;
			if (a_word.state == State::kFree) {
				owners.erase(a_word.refId);
			} else if (a_word.state != State::kFull) {
				owners[a_word.refId] = { a_word.playerId, a_word.state == State::kHeld };
			}
			const auto it = recruited.find(a_word.refId);
			Entry*     entry = it != recruited.end() ? &it->second : nullptr;
			if (entry) {
				entry->answered = true;
			}
			switch (a_word.state) {
			case State::kFull:
				if (entry) {
					entry->gaveUp = true;
				}
				return { Verdict::kFull };
			case State::kFree:
				// Its owner let it go while our dismissal of a refused copy waited, or after the dismissals were given up on
				// and the aliases still hold it: ours to recruit after all, so the aliases' hold on it is reported again.
				if (entry && entry->refused) {
					*entry = { entry->slot };
					++reclaimed;
				}
				return { Verdict::kFree };
			case State::kOwner:
			case State::kHeld:
				break;
			}
			const bool held = a_word.state == State::kHeld;
			if (a_word.playerId == a_localId && !held) {
				if (entry && !entry->ours) {
					entry->ours = true;
					entry->refused = false;
					entry->previous.reset();  // granted: the switch stands, nothing to give back
					++ours;
				}
				return { Verdict::kOurs, a_localId };
			}
			if (entry && !entry->refused && !entry->gaveUp) {
				entry->refused = true;
				entry->ours = false;
				if (entry->kept) {
					// No alias of ours holds it: no dismissal is due (DueDismissal, GivenUp), and its owner's let-go (kFree)
					// reports our keep again.
					++keptRefused;
					return { Verdict::kKept, a_word.playerId, held };
				}
				entry->tries = 0;
				entry->nextDismissAt = a_now + DISMISS_DELAY;
				entry->dueSince = entry->nextDismissAt;
				++refusals;
				return { Verdict::kRefused, a_word.playerId, held };
			}
			return { held ? Verdict::kHeld : Verdict::kTheirs, a_word.playerId, held };
		}

		// A dismissal due now, if any (the caller checks the player is out of the NPC's dialogue first, and calls
		// Dismissing once the call went). None for one its quest alone keeps: no alias holds it.
		[[nodiscard]] std::optional<Dismissal> DueDismissal(Clock::time_point a_now) const
		{
			return DueDismissal(a_now, [](std::uint32_t, std::uint32_t) { return OwnerAt::kBeside; });
		}

		// The same, with a_where(npc, owner the server named) saying where that owner stands to our copy (OwnerAt): one whose
		// owner is here but away waits for them (DismissNow), costs no try meanwhile, and keeps no other from going first.
		template <class Where>
		[[nodiscard]] std::optional<Dismissal> DueDismissal(Clock::time_point a_now, Where&& a_where) const
		{
			for (const auto& [id, entry] : recruited) {
				if (entry.refused && !entry.kept && !entry.gaveUp && entry.tries < DISMISS_TRIES && a_now >= entry.nextDismissAt) {
					const auto owner = owners.find(id);
					const auto ownerId = owner != owners.end() ? owner->second.playerId : 0u;
					const bool held = owner != owners.end() && owner->second.held;
					if (DismissNow(ownerId != 0 ? a_where(id, ownerId) : OwnerAt::kGone, held, a_now - entry.dueSince)) {
						return Dismissal{ id, entry.slot, entry.tries + 1 };
					}
				}
			}
			return std::nullopt;
		}

		void Dismissing(std::uint32_t a_id, Clock::time_point a_now)
		{
			const auto it = recruited.find(a_id);
			if (it == recruited.end()) {
				return;
			}
			++it->second.tries;
			it->second.nextDismissAt = a_now + DISMISS_RETRY;
			++dismissals;
		}

		// NPCs every dismissal of which went and the aliases still hold, DISMISS_RETRY after the last: given up on, each
		// said once.
		[[nodiscard]] std::vector<std::uint32_t> GivenUp(Clock::time_point a_now)
		{
			std::vector<std::uint32_t> out;
			for (auto& [id, entry] : recruited) {
				if (entry.refused && !entry.kept && !entry.gaveUp && entry.tries >= DISMISS_TRIES && a_now >= entry.nextDismissAt) {
					entry.gaveUp = true;
					++gaveUp;
					out.push_back(id);
				}
			}
			return out;
		}

		// The restore due now, if any (see Restore). a_aliasesEmpty: neither alias holds anyone (the game's recruit would
		// otherwise dismiss whoever they hold, with its message and list). Dropped, and none given, once the aliases hold
		// anyone, once the server says the previous one is another player's, or after RESTORE_WAIT. The caller checks the
		// game can take it now (no pause, no conversation, the companion up) and calls Restoring once the call went.
		[[nodiscard]] std::optional<Restore> DueRestore(Clock::time_point a_now, bool a_aliasesEmpty)
		{
			if (!restore) {
				return std::nullopt;
			}
			const auto owner = owners.find(restore->what.id);
			const bool theirs = owner != owners.end() && owner->second.playerId != 0 && owner->second.playerId != localId;
			if (!a_aliasesEmpty || theirs || a_now >= restore->until) {
				restore.reset();
				++restoresDropped;
				return std::nullopt;
			}
			if (a_now < restore->dueAt) {
				return std::nullopt;
			}
			return restore->what;
		}

		// The restore's call went (or couldn't be queued: one try, said in the log either way).
		void Restoring()
		{
			if (restore) {
				restore.reset();
				++restoresCalled;
			}
		}

		// Whose the server last said a_id is (nothing: nobody's, or never said).
		[[nodiscard]] std::optional<std::uint32_t> OwnerOf(std::uint32_t a_id) const
		{
			const auto it = owners.find(a_id);
			return it != owners.end() ? std::optional{ it->second.playerId } : std::nullopt;
		}

		// The NPCs the server last said are another player's than a_local (here, or held for one who left), sorted.
		[[nodiscard]] std::vector<std::uint32_t> OthersOf(std::uint32_t a_local) const
		{
			std::vector<std::uint32_t> out;
			for (const auto& [id, owner] : owners) {
				if (owner.playerId != 0 && owner.playerId != a_local) {
					out.push_back(id);
				}
			}
			std::ranges::sort(out);
			return out;
		}

		[[nodiscard]] bool IsOurs(std::uint32_t a_id) const
		{
			const auto it = recruited.find(a_id);
			return it != recruited.end() && it->second.ours;
		}

		// A save was loaded: what the aliases hold is reported again (the server answers as before; a refused one the save
		// still holds is dismissed again).
		void Reload()
		{
			recruited.clear();
			lastLetGo.reset();  // the loaded save holds whom it holds: no switch of ours to undo
			restore.reset();
		}

		// The session ended.
		void Reset()
		{
			recruited.clear();
			owners.clear();
			lastLetGo.reset();
			restore.reset();
		}

		[[nodiscard]] std::size_t Recruited() const { return recruited.size(); }
		[[nodiscard]] std::size_t Known() const { return owners.size(); }

		[[nodiscard]] std::string Describe() const
		{
			return std::format("companions: held={} known={} ours={} refused={} dismissals={} dismissed={} gaveUp={} letGo={} reclaimed={} keptRefused={} switches={} restores={}/{}/{}",
				recruited.size(), owners.size(), ours, refusals, dismissals, dismissed, gaveUp, letGo, reclaimed, keptRefused, switches, restoresDue, restoresCalled, restoresDropped);
		}

		[[nodiscard]] std::uint32_t Switches() const { return switches; }
		[[nodiscard]] std::uint32_t RestoresCalled() const { return restoresCalled; }
		[[nodiscard]] std::uint32_t RestoresDropped() const { return restoresDropped; }

	private:
		// The companion a recruit took the place of (see Restore).
		struct Previous
		{
			std::uint32_t id = 0;
			Slot          slot = Slot::kCompanion;
		};

		// The last companion of ours the aliases let go of, and when.
		struct LetGo
		{
			std::uint32_t     id = 0;
			Slot              slot = Slot::kCompanion;
			Clock::time_point at{};
		};

		struct Pending
		{
			Restore           what;
			Clock::time_point dueAt{};
			Clock::time_point until{};
		};

		struct Entry
		{
			Slot              slot = Slot::kCompanion;
			bool              reported = false;
			bool              answered = false;
			bool              ours = false;
			bool              refused = false;
			bool              gaveUp = false;
			int               tries = 0;
			Clock::time_point reportedAt{};
			Clock::time_point nextDismissAt{};
			Clock::time_point dueSince{};  // when its first dismissal fell due (the wait for its owner counts from here: OWNER_WAIT)
			bool              kept = false;  // as last looked at: its own quest keeps it, no alias (Held::kept)
			std::optional<Previous> previous;  // the companion of ours this recruit took the place of (a switch), until granted
		};

		struct Owner
		{
			std::uint32_t playerId = 0;
			bool          held = false;
		};

		std::unordered_map<std::uint32_t, Entry> recruited;  // what our aliases hold, as reported
		std::unordered_map<std::uint32_t, Owner> owners;     // whose the server says each NPC is
		std::uint32_t                            localId = 0;  // our player id, as the last word was judged by
		std::uint32_t                            ours = 0;
		std::uint32_t                            refusals = 0;
		std::uint32_t                            dismissals = 0;  // dismissal calls made
		std::uint32_t                            dismissed = 0;   // ... after which the aliases let the NPC go
		std::uint32_t                            gaveUp = 0;
		std::uint32_t                            letGo = 0;      // ones the server said were ours that the aliases didn't hold: reported let go
		std::uint32_t                            reclaimed = 0;  // refused copies their owner let go of before our dismissal: reported again
		std::uint32_t                            keptRefused = 0;  // refused ones their quest alone kept ours: nothing dismissed
		std::optional<LetGo>                     lastLetGo;
		std::optional<Pending>                   restore;
		std::uint32_t                            switches = 0;         // recruits that took the place of a companion of ours
		std::uint32_t                            restoresDue = 0;      // ... refused, and their dismissal taken: the old one due back
		std::uint32_t                            restoresCalled = 0;   // ... and recruited again
		std::uint32_t                            restoresDropped = 0;  // ... not: the aliases took another, it went to another, or the wait ran out
	};
}

// Our companion told to wait, left behind as our player walked off. The game's wait (FollowersScript.FollowerWait, read
// off the game's scripts) sets the companion's FollowerState actor value to the global iFollower_Com_Wait (2 in
// Fallout4.esm) and leaves it in the Companion alias and CurrentCompanionFaction; the engine takes along through a door
// only the followers whose package follows the player (GetPlayerFollowers, +1122B70 ID 2252439), so it stays. Once its
// 3D unloads here (our player left the cell), our game released it as any NPC no longer loaded, a friend's game near it
// claimed it as nobody's and ran its own AI, and it wandered off there, no longer waiting. Our game keeps it now
// (NpcSync's scan): still ours to run while it waits, alive and our companion, and says it stands still where its last
// state had it, every STANDING_EVERY, so the friends' copies stay mirrored there (a copy with no state for
// NpcPlace::LOST_AFTER runs its own AI). Its 3D back here, its states go as before; told to follow, dismissed, dead or
// taken over, it is let go as before.
namespace CompanionRules
{
	constexpr auto STANDING_EVERY = std::chrono::seconds(1);

	// Whether what an NPC takes from a shared container or corpse here is a take of ours, told to the session: our player's
	// companion (CurrentCompanionFaction, which no other game's word ever sets: NpcRoll::Shared), and one no other game
	// runs (a_owner 0: nobody yet, or not shared). Two players can have the same companion: in the game that doesn't run
	// them they are a copy, and only the other game's take counts.
	constexpr bool TakesForUs(bool a_ourCompanion, std::uint32_t a_owner, std::uint32_t a_localPlayer)
	{
		return a_ourCompanion && (a_owner == 0 || a_owner == a_localPlayer);
	}

	// Whether our game keeps running one of ours whose 3D unloaded here: our companion (CurrentCompanionFaction), told
	// to wait (a_followerState, its FollowerState actor value, at a_waitValue, iFollower_Com_Wait's), usable (in our game,
	// alive, enabled), and sent a state while loaded (somewhere to say it stands).
	constexpr bool KeepsUnloaded(bool a_ourCompanion, float a_followerState, float a_waitValue, bool a_usable, bool a_sentBefore)
	{
		const auto rounded = [](float a_value) { return a_value < 0.0f ? -static_cast<long>(-a_value + 0.5f) : static_cast<long>(a_value + 0.5f); };
		return a_ourCompanion && a_usable && a_sentBefore && rounded(a_followerState) == rounded(a_waitValue);
	}

	// The state said for it meanwhile: its last one, standing still there (no speed, run, jump, gait or direction of its own, no
	// aim), sampled at a_sentMs.
	inline Protocol::ActorState Standing(Protocol::ActorState a_last, std::uint32_t a_sentMs)
	{
		a_last.sentMs = a_sentMs;
		a_last.speed = 0.0f;
		a_last.flags = static_cast<std::uint8_t>(a_last.flags & (Protocol::kSneaking | Protocol::kWeaponDrawn | Protocol::kSwimming));  // not running, in the air, or moving its own way
		a_last.direction = 0;
		a_last.gait = 0;
		a_last.gaitRate = 0;
		a_last.aimPitch = Protocol::NO_AIM;
		a_last.aimTurn = 0;
		return a_last;
	}
}
