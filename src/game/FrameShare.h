#pragma once

#include "Protocol.h"

#include "game/RemoteEdits.h"
#include "game/StandInHold.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

// A power armor frame standing in the world, shared between games the way an NPC is (NpcSync): one game runs it (its
// owner, granted by the server on a claim) and tells where it stands; every other game moves its own reference of
// that frame there. A frame is furniture, not an actor (TESFurniture with the engine's power armor keyword), so it is
// found by a walk of the loaded cells rather than among the actors, has no AI to turn off and nothing of its own to
// mirror: it stands where it was left until somebody gets into it and walks off in it. Its pieces are its own game's
// (the loot rules keep a frame's inventory per player: LootScope), so nothing of them is shared here. What its owner's
// holds is drawn on ours, and no more (SuitBook.h).
// Which frames: the ones a plugin placed (the museum's suit in Concord), the same reference in every game. One made at
// runtime (0xFF......) is another reference, or none, in the other games: it is shared as a runtime NPC is instead,
// under a spawn id, and the others place a copy of it (SharesMade, below).
// Who runs one: whoever last got into or out of it in this session (the last to use it has it, wherever it stands
// now), else the host's game, whose world is the session's: a frame nobody has used stands where the host's world has
// it, and a joiner's copy, standing where the joiner's own world left it (on the museum roof, while the host's is in
// a station at Sanctuary), is brought to it. Kept free of the game so the rules can be tested.
namespace FrameShare
{
	using Duration = std::chrono::steady_clock::duration;
	using RemoteEdits::Spot;

	// Our reference of a frame, as our game has it.
	struct Ours
	{
		bool  found = false;     // a reference of that ID is here and not deleted
		bool  created = false;   // one made in this game (0xFF......): not the one the session means
		bool  frame = false;     // its base is a power armor frame
		bool  off = false;       // disabled: the engine disables a frame while an actor wears it
		bool  loaded = false;    // its 3D is in
		bool  quest = false;     // it fills a quest alias of ours (the museum's suit is the main quest's objective)
		bool  inUse = false;     // an actor of ours is in it
		bool  wornHere = false;  // our own player is in it (off, too)
		bool  copy = false;      // one the session placed here (a friend's stand-in's, the one they left, a copy of a
		                         // frame their game made): never ours to share
		bool  borrowed = false;  // our copy of a friend's frame lent to us (FrameLoans::BorrowedCopy): the one our player
		                         // wears or just got out of, and the one a loaded save was made in, from the load until the
		                         // clean-up after it removes it. The load leaves the session's books (Spawns, SaveGuard)
		                         // without that one, so only the loan knows it for a copy (Copy)
		bool  marked = false;    // it carries the keyword WorkshopSync gives every workshop copy (saved with the copy): a
		                         // copy an older version's workshop sync made of a frame, not a suit of the player's own (Ghost)
		bool  holdsItems = false;  // anything is in it
		bool  lastUsed = false;  // the frame our player got out of last (PlayerCharacter::lastUsedPowerArmor)
		bool  mine = false;      // our player's own suit (SuitBook.h: they got into it or fitted it out, in this save)
		bool  owned = false;     // it has an owner of its own (ExtraOwnership). The engine gives a frame its wearer's only as
		                         // they get out where the cell is owned and the frame is not (+98B580): most have none (SuitBook.h)
		Spot  at;                // where it stands here
		// Outdoors, the grid of the cell the engine keeps it in (its parent cell: CellIndex): moved in place, a reference
		// stays in that cell wherever it is put, and is drawn, unloaded and saved with it. None indoors, or not known.
		std::optional<std::pair<std::int32_t, std::int32_t>> grid;
		float heading = 0.0f;
	};

	// Whether our reference is a copy of a friend's frame rather than a frame of our world: one the session placed (copy),
	// or the one lent to us (borrowed). Every rule below that tells our frames from copies asks this, so none of them
	// takes a copy for ours. A save made in a borrowed frame holds our copy with our player in it, and after its load the
	// copy is a runtime frame our game made, as far as the engine says, standing where our player got out once the
	// clean-up sends them out: taken for ours, it was shared as our own frame for the seconds until the clean-up removed
	// it (the 0.10.0-rc1 soak), every friend's game placed a copy of it, and a friend pressing E on that copy (its owner
	// too) would have been lent it, the owner's lent pieces in it with it.
	constexpr bool Copy(const Ours& a_ours)
	{
		return a_ours.copy || a_ours.borrowed;
	}

	// ---- Running one: what our game shares -------------------------------------------------------------------

	enum class Share
	{
		kNo,      // not here, made here, not a frame, or disabled by something other than our player's wear: let go
		kStands,  // standing, loaded: offered when nobody runs it (Offers), kept and reported while we run it
		kWorn,    // our player is in it: kept and reported from where it was as they got in (the engine disables it
		          // there, and puts it back where they get out), so a friend arriving mid-wear has it where we got in
		kAway,    // ours, in a cell no longer loaded here: kept and reported from where our world has it
	};

	constexpr Share ChooseShare(const Ours& a_ours)
	{
		if (!a_ours.found || a_ours.created || !a_ours.frame) {
			return Share::kNo;
		}
		if (a_ours.wornHere) {
			return Share::kWorn;
		}
		if (a_ours.off) {
			return Share::kNo;
		}
		return a_ours.loaded ? Share::kStands : Share::kAway;
	}

	// Whether our game goes on running a frame it runs.
	constexpr bool Keeps(Share a_share)
	{
		return a_share != Share::kNo;
	}

	// Whether our game offers to run a frame nobody runs: any game for one its player used (got into or out of in
	// this session, or had left last as the session began: the last to use it has it, wherever it stands), and the
	// host's game for any standing in its loaded cells (its world is the session's). A joiner's game never offers one
	// it has not used: its copy stands where its own world left it, which is nobody else's business until the host's
	// game, or a user, says where it stands.
	constexpr bool Offers(Share a_share, bool a_hosting, bool a_usedHere)
	{
		if (a_share == Share::kNo) {
			return false;
		}
		return a_usedHere || (a_hosting && a_share == Share::kStands);
	}

	// The frame our player used, as NpcSync's scan sees it: a_worn is the frame they are in now (0: none), a_wornBefore
	// the one they were in at the last scan, a_last the one they are in or left last (PlayerCharacter::lastUsedPowerArmor,
	// which the save keeps). Getting in or out of one is a use of it, taken over from whoever runs it; otherwise the
	// last used one, which the caller offers only the first time it sees it.
	constexpr std::uint32_t Used(std::uint32_t a_wornBefore, std::uint32_t a_worn, std::uint32_t a_last)
	{
		if (a_worn != a_wornBefore) {
			return a_worn ? a_worn : a_wornBefore;
		}
		return a_last;
	}

	// A frame's state goes once a second while it stands (a joiner hears of it within the second), and at once when
	// it moved or turned: the owner got out of it somewhere else, or the physics knocked it over. NPCs send twenty a
	// second, which a frame that never moves on its own has no use for.
	constexpr auto  STATE_INTERVAL = std::chrono::seconds(1);
	constexpr float MOVED = 1.0f;   // game units
	constexpr float TURNED = 0.02f; // radians

	constexpr bool Due(bool a_moved, Duration a_sinceSent)
	{
		return a_moved || a_sinceSent >= STATE_INTERVAL;
	}

	// Whether where it stands now is news against what was last sent of it (none sent: a_sent false).
	inline bool Moved(bool a_sent, const Spot& a_sentAt, float a_sentHeading, const Spot& a_now, float a_heading)
	{
		if (!a_sent) {
			return true;
		}
		const float distance = RemoteEdits::Distance(a_sentAt, a_now);
		return !RemoteEdits::Within(distance, MOVED) || StandInHold::AngleBetween(a_sentHeading, a_heading) > TURNED;
	}

	// ---- A copy an older version left in the save ----------------------------------------------------------------

	// Up to 0.9.1 workshop mode's moved event reported a power armor frame as building, and each friend's game made a
	// workshop copy of it where it was set down (WorkshopApply::Shared), kept in their saves since: the 0.9.1 report of
	// frames piling up in Sanctuary. Such a copy is told from a suit of the player's own by the keyword every workshop
	// copy carries (WorkshopSync::IsCopyMarked: the game's WorkshopBlockInteractionKeyword, given since 0.9.0 and saved
	// with the copy; nothing else of ours, nor the game, gives a frame that one). One found standing in a session is
	// cleared (NpcSync's frame walk, as WorkshopApply clears one at a spot the session file still reports): left there,
	// the host's game shared it as a frame of its own, a second suit beside the friend's real one in every joiner's
	// game, every session. Never one that holds anything (a player fitted it out, or it is their own suit an older
	// version took over: deleting it would lose the pieces), one anyone is in, our player's own (worn, left last, or
	// with an owner), one a quest holds, one the session placed, or one not loaded (deleting a reference
	// whose 3D is still coming crashes the loader; the walk finds loaded ones). A plain copy an older version left (no
	// keyword: one of a friend's stand-in's or parked frame that a load kept) cannot be told from a frame the game
	// made, and stays: the console removes those (disable, then markfordelete). Never one lent to a friend (a_lent:
	// FrameLoans): it is the suit they wear, and its pieces come back to it.
	constexpr bool Ghost(const Ours& a_ours, bool a_lent = false)
	{
		if (a_lent || !a_ours.found || !a_ours.created || !a_ours.frame || !a_ours.marked || Copy(a_ours)) {
			return false;
		}
		if (a_ours.holdsItems || a_ours.off || a_ours.inUse || a_ours.wornHere || a_ours.lastUsed || a_ours.owned || a_ours.quest) {
			return false;
		}
		return a_ours.loaded;
	}

	// ---- One our game made: shared as a spawn --------------------------------------------------------------------

	// A frame our game made at runtime (0xFF......: placed by a script, a quest or an encounter rather than by a plugin,
	// such as the frame of a power armor NPC the game made) is another reference, or none, in every other game.
	// So it is shared as a runtime NPC is (Spawns, SpawnBook.h): under a spawn id the server grants, run by our game for
	// good, its state sent as a pre-placed one's is (Due), and every other game places a copy of it where ours stands
	// (SpawnBook::Theirs::DecideFrame). A friend's suit parked before we joined is told to us so, as the server tells a
	// joiner every spawn shared so far.
	// Shared: our player's own (got into, from the moment they begin to, left last, or had a piece put on by our player,
	// in this session or before it: ParkedSuits::Mine, NpcSync::OnPlayerPutInMade) wherever our world still
	// has it, their suit parked at home while they roam; and, from the host's game, any standing loaded there (its world
	// is the session's, as for a pre-placed frame: Offers). A joiner's game never shares a stranger's: each game makes
	// its own frames at runtime (an encounter's, a script's), and a joiner's sent to the host would stand a second suit
	// beside the host's own in the same spot. One that only stood in a cell since unloaded is let go, and the copies go
	// with it. Never while somebody is in it: the engine disables a worn frame, and the wearer's stand-in shows it then;
	// the copies go and it is shared afresh where they get out. Never a copy the session placed here (that would send a
	// friend's own frame back to them), nor one an older version's workshop sync left in the save (Ghost: it goes).
	// One lent to a friend (a_lent: FrameLoans) is shared for as long as the loan lasts, hidden here and wherever it
	// stands: every copy keeps its spawn id, the borrower's the one they wear.
	constexpr bool SharesMade(const Ours& a_ours, bool a_hosting, bool a_usedHere, bool a_lent = false)
	{
		if (!a_ours.found || !a_ours.created || !a_ours.frame || Copy(a_ours) || Ghost(a_ours, a_lent)) {
			return false;
		}
		if (a_ours.wornHere || a_ours.off || a_ours.inUse) {
			return false;
		}
		return a_lent || a_usedHere || (a_hosting && a_ours.loaded);
	}

	// A game shares this many of them at once, in places of their own (SpawnPlaces.h).
	constexpr std::size_t MAX_MADE = Protocol::MAX_FRAME_SPAWNS_PER_PLAYER;

	// Which of ours have a place, asked of each one ours to share (SharesMade) in this order: the ones shared already,
	// which keep theirs, our player's own, then the ones standing about.
	class Places
	{
	public:
		[[nodiscard]] bool Take()
		{
			if (taken < MAX_MADE) {
				++taken;
				return true;
			}
			++waiting;
			return false;
		}

		[[nodiscard]] std::size_t Waiting() const { return waiting; }

	private:
		std::size_t taken = 0;
		std::size_t waiting = 0;
	};

	// A frame our own game made, of the same base, standing this near to where a friend's game has one it made stands
	// for it: no copy is placed beside it, and one placed goes (SpawnBook::FrameFacts::oursThere). Two saves with a
	// shared past (one save, played on by both players) hold the same frames, made by the one game before the saves
	// parted, under the same ids at the same spots: the host's game shares each as a spawn, and the joiner's game placed
	// a copy of it right on its own, two suits where there is one (and the other way round, once the joiner's player had
	// used theirs). No two frames stand this near each other, and a copy of ours there is a copy, never our own.
	constexpr float SAME_SPOT = 32.0f;

	// Whether a frame our game made, standing at that spot (SAME_SPOT), stands for a friend's: not a copy the session
	// placed, not a copy an older version left (Ghost: it goes), and not one lent to a friend (a_lent: FrameLoans). A lent
	// one is hidden here while they wear it and is moved to where they got out: standing for a friend's frame, it would
	// keep that frame's copy out of our game for the whole loan, with nothing of ours shown at the spot.
	constexpr bool StandsFor(const Ours& a_ours, bool a_lent)
	{
		return !Copy(a_ours) && !a_lent && !Ghost(a_ours);
	}

	// ---- A friend's own suit that a plugin placed ----------------------------------------------------------------

	// Two saves can each hold the same placed frame as their player's suit, in two places with two sets of pieces. So a
	// friend's is always shown as a copy where their game has it (Spawns::PlacedSuit), and our own reference stays our world's:
	// ours to find and use. Only where nobody here ever touched ours and their copy stands right on it is there one suit too
	// many, and ours is not drawn for as long (ParkedSuits). It is never moved, switched off or emptied, and a press on it
	// asks for the friend's.
	struct Double
	{
		Ours ours;
		bool byPlace = false;   // ours.mine only as it stands with things in it in a settlement our player owns, not by any use
		bool usedHere = false;  // our player used it in this session
		bool lent = false;      // to a friend (FrameLoans): hidden by that already
		bool changed = true;    // our save keeps a change of what it holds, or that can't be read (ChangedHere)
		bool bare = false;      // no piece of armor is in it (Bare): only its frame, and what else was left in it
		bool parented = false;  // another reference switches it on and off (an enable parent)
	};

	// ---- What a frame holds, against what its base fills it with
	// The engine marks a frame whose items changed (0x20, by +500BA0, ID 2200919, and +502C70, ID 2200949). Its first fill
	// doesn't (+512240, ID 2201116), but the leveled lists in its base are rolled right after (+5045B0, ID 2200959) and each
	// piece they give goes in by +502C70: 0x20 stands on a frame nobody was ever at, and 0x8000000 beside it says that lists
	// were rolled into it. Each piece so given carries the id of its list (+504040, ID 2200957, by +27C9F0, ID 2190146: the
	// extra data ExtraLeveledItem), saved with it. So such a frame is as it was filled while all in it is its base's own.
	constexpr std::uint32_t PLACE_CHANGED = 0x6;  // the reference was moved, by a script or by the physics
	constexpr std::uint32_t ITEMS_CHANGED = 0x20;
	constexpr std::uint32_t LEVELED_ITEMS = 0x8000000;

	struct Given  // an entry of the base's container
	{
		std::uint32_t base = 0;
		std::uint32_t count = 0;
		bool          list = false;  // a leveled list
	};

	struct Held  // a stack in the frame
	{
		std::uint32_t base = 0;
		std::uint32_t count = 0;
		std::uint32_t list = 0;      // the leveled list it came from, 0: none
		bool          plain = true;  // no other data of its own on it (a mod, a name, a charge)
		bool          armor = false; // a piece of armor
	};

	// Whether all that is held is what the base gives: from one of its own lists, or its plain entry, no more of it than that.
	inline bool AsFilled(std::span<const Held> a_held, std::span<const Given> a_given)
	{
		return std::ranges::all_of(a_held, [&](const Held& a_one) {
			if (a_one.list != 0) {
				return std::ranges::any_of(a_given, [&](const Given& a_entry) { return a_entry.list && a_entry.base == a_one.list; });
			}
			std::uint64_t here = 0;
			std::uint64_t given = 0;
			for (const auto& other : a_held) {
				here += other.list == 0 && other.base == a_one.base ? other.count : 0;
			}
			for (const auto& entry : a_given) {
				given += !entry.list && entry.base == a_one.base ? entry.count : 0;
			}
			return a_one.plain && here <= given;
		});
	}

	// Whether what ours holds was changed here, by the changes our save keeps of it. a_held is empty (nullopt) when it can't be read.
	inline bool ChangedHere(std::uint32_t a_flags, const std::optional<std::vector<Held>>& a_held, std::span<const Given> a_given)
	{
		if ((a_flags & ITEMS_CHANGED) == 0) {
			return false;
		}
		return (a_flags & LEVELED_ITEMS) == 0 || (a_flags & PLACE_CHANGED) != 0 || !a_held || !AsFilled(*a_held, a_given);
	}

	inline bool Bare(const std::optional<std::vector<Held>>& a_held)
	{
		return a_held && std::ranges::none_of(*a_held, [](const Held& a_one) { return a_one.armor && a_one.count > 0; });
	}

	// Whether ours is one nobody here ever touched, that nothing of our world waits for.
	constexpr bool Untouched(const Double& a_double)
	{
		const auto& ours = a_double.ours;
		return ours.found && !ours.created && ours.frame && !ours.off && !ours.wornHere && !ours.inUse && !ours.lastUsed && !ours.mine && !ours.owned && !ours.quest &&
		       !a_double.usedHere && !a_double.lent && !a_double.changed && !a_double.parented;
	}

	// Whether ours may go undrawn under a friend's copy: an untouched one, or one changed that has no armor on it. A bare frame
	// is drawn over theirs otherwise, or keeps their copy away (0.45 brought ours to where theirs stood, and it stands there
	// in the save, stripped). What is left in it stays in it. Such a frame is our player's by use alone here: a core left in it, in
	// a settlement both saves own, is no reason to show it.
	constexpr bool MayHide(const Double& a_double)
	{
		auto facts = a_double;
		facts.changed = a_double.changed && !a_double.bare;
		facts.ours.mine = a_double.ours.mine && !(a_double.bare && a_double.byPlace);
		return Untouched(facts);
	}

	// Whether ours is hidden: a_copy is where a friend's copy of the same frame stands now, if one does.
	inline bool Hides(const Double& a_double, const std::optional<Spot>& a_copy)
	{
		return a_copy && MayHide(a_double) && RemoteEdits::Within(RemoteEdits::Distance(a_double.ours.at, *a_copy), SAME_SPOT);
	}

	// Whether ours keeps a friend's copy from being placed at a_spot: it stands there and is not to be hidden.
	inline bool KeepsSpot(const Double& a_double, const Spot& a_spot)
	{
		return a_double.ours.found && !a_double.ours.off && !MayHide(a_double) && RemoteEdits::Within(RemoteEdits::Distance(a_double.ours.at, a_spot), SAME_SPOT);
	}

	// ---- One an NPC walked off in ---------------------------------------------------------------------------------

	// The host's game saw an NPC (a raider) get out of a frame no player ever used, and says where (Protocol::FrameKit::left).
	// Ours goes there too, by that word alone: no state another game sends ever moves ours, and the word names the spot itself, so
	// one that comes late, or never, or was taken back, moves nothing to where a player's suit stands. Not one anybody here
	// ever touched, and not while our player has its transfer menu open. Whose property it is, and what switches it on,
	// doesn't matter here: it is not hidden, only moved.
	constexpr bool FollowsNpc(const Double& a_double, bool a_menuOpen)
	{
		auto facts = a_double;
		facts.ours.owned = false;
		facts.parented = false;
		return !a_menuOpen && Untouched(facts);
	}

	// ---- Where a frame stands ----------------------------------------------------------------------------------

	// Nearer than this to where it is to stand, loaded in the same cell or world, a frame is moved in place; farther, or
	// in another place, it is moved as a reference is between cells.
	constexpr float NUDGE_LIMIT = 256.0f;

	// A friend's frame our copy of stands where it has read out of our sight this long is gone (SpawnBook::Theirs::
	// DecideFrame); less, and it stays. Our player at a cell's edge, its cell went in and out of the drawn area every few
	// frames, and the copy was deleted and placed again each time (ten times in under a second). Placing one still waits
	// for the spot to be in sight. A copy whose cell the engine unloads is lost with it, grace or not.
	constexpr auto VIEW_GRACE = std::chrono::seconds(2);

	// Outdoors a worldspace is cut into cells CELL_SIZE units square: cell (x, y) holds the spots from x * CELL_SIZE up to
	// (not including) (x + 1) * CELL_SIZE, and the same for y. The grid index of a coordinate.
	constexpr float CELL_SIZE = 4096.0f;

	inline std::int32_t CellIndex(float a_coord)
	{
		return std::isfinite(a_coord) ? static_cast<std::int32_t>(std::floor(a_coord / CELL_SIZE)) : 0;
	}

	// Whether a frame moved in place to a_to (its location set, as a nudge does) is still in the cell a_to is in. A move in
	// place never changes the cell the engine keeps a reference in, and the console's setpos neither: a frame moved so
	// past its cell's edge stands in one cell and is kept in another, unloaded with that one even while it stands in sight
	// (and saved with it). The 0.10.0 rc soak had a frame given back 2400 units off still in its old cell. Indoors, the
	// same interior. Not known (no grid): taken as kept, as before.
	inline bool KeepsCell(const Ours& a_ours, const Spot& a_to)
	{
		if (a_to.cell != 0) {
			return a_ours.at.cell == a_to.cell;
		}
		return !a_ours.grid || (a_ours.grid->first == CellIndex(a_to.x) && a_ours.grid->second == CellIndex(a_to.y));
	}
}
