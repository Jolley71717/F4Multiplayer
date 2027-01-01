#pragma once

#include "FrameUseBook.h"
#include "GearTable.h"
#include "Protocol.h"
#include "StoryWire.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// The session's shared world, saved on the host's disk so it survives the host quitting: the next
// time the host plays, the session carries on (dead NPCs stay dead, loot stays taken, built walls
// stand), with their mods in any order (the file keeps the plugin table its form IDs are numbered by). The file is a header followed by ordinary protocol packets
// (the same ones a joiner gets), each length-prefixed, so nothing here has its own wire format.
namespace SessionFile
{
	inline constexpr std::uint32_t MAGIC = 0x53504D46;  // "FMPS"

	// The file's own layout version, apart from the protocol's: a protocol change to a message the file
	// doesn't hold (protocol 27 changed only the shot, 28 only the live quest stage, which now says who
	// did it; the file's stages don't) must not throw away every host's saved session. Raise it when
	// what Encode writes changes. Until the file had its own, its header carried the protocol version;
	// the layout did not change from the file's first (protocol 23) until 29, which added the deaths an
	// older build saved (Snapshot::healable) after the identities. Three changes each added to 29 on their own,
	// under a number of their own (their test builds wrote it):
	// - 30, the items players dropped for each other (Snapshot::drops, as kDropList packets);
	// - 31, a byte on each workshop item for a power wire's shape (WorkshopItem::wire);
	// - 32, the session's plugin table (Snapshot::plugins, a kPluginTable packet first among the packets), which
	//   numbers the file's form IDs.
	// 33 has all three. A file of any layout from 29 on reads as one without what its layout lacks (no drops, items
	// without wires, no plugin table: its IDs are the load order its hash names); what its layout lacks is damage.
	// 34 adds to 33 the session's spent world traps (Snapshot::traps, as kTraps packets) and the destructible objects
	// damaged in it (Snapshot::destructions, as kDestructions packets). The traps' own test builds wrote 34 with the traps
	// alone, which reads as one without destructions; the destructibles' own test builds wrote 35, which no build reads.
	// 36 adds to 34 where the loose objects players moved came to rest (Snapshot::objectPlaces, as kObjectRested packets).
	// 38 adds to 36 whose game keeps each shared storage container (Snapshot::storageOwners, as kStorageOwners packets, each
	// with the change it was claimed at) and the friends' moves the true copy undid for their loaded worlds
	// (Snapshot::storageReversals, as kStorageReversals packets). A session with neither is written as 36. 37 was shared
	// storage's own test builds' (owners alone, without the change each was claimed at), which no build reads.
	// 39 adds to 38 the container each drop was put in (Protocol::DroppedItem::holder: a gift, src/game/GiftBook.h), and
	// keeps a gift's offer (takerId Protocol::DROP_OFFERED). A session with no gift is written as 38 or 36, its drops without
	// a holder, so an older build still reads it; a drop in a file before 39 lies loose.
	// 40 adds to 39 the characters whose worlds each drop left and went into (DroppedItem::ownerCharacter and
	// takerCharacter), and takes 39's place: a session with a gift, or with any drop whose characters are known (every
	// drop made since keys: a loose one's taker, forgotten with a restart, would have a new character of theirs lay it
	// down again, a copy of the one in the old character's saves), is written as 40. One with neither stays 38 or 36, so
	// an older build still reads it. A 39 file (0.10.0's test builds) reads as one with no characters.
	// 41 adds to 40 every leveled NPC's roll the session keeps (Snapshot::npcIdentities, as kNpcIdentity packets) and the
	// session's NPC level (Snapshot::npcLevel, a kSessionWorld packet; docs/SHARED-ROLLS.md) and how many times each
	// plugin's NPC died (Snapshot::rollLives, kRollLives packets), so a restarted server's session builds the same NPCs it
	// did. A session with none of them is written as before (40, 38 or 36).
	// 42 adds to 41 whose world built each piece players built (Protocol::WorkshopItem::character, after each item), and the
	// pieces their builder's world said it lacked (WorkshopOp::kLost: WorkshopStore's lost pieces), its workshop items as
	// EncodeKeptWorkshopItems has them. A session with neither is written as before (41, 40, 38 or 36); a 41 file (the rolls'
	// test builds, the rig's) reads as one with no character known: its pieces are never asked about (WorkshopAudit).
	// 43 adds to 42 who picked up each item the session keeps as picked up (Snapshot::pickers, after each world state's own
	// fields: Protocol::EncodeKeptWorldState), so a restarted server still sends no player their own pickups (a plugin's item
	// they picked up and dropped again lies in their world as that same reference). A session with none known is written as
	// before (42, 41, 40, 38 or 36); a file before 43 reads as one with none known: its pickups go to everyone.
	// 44 adds to 43 the deaths the host's own game reported (Snapshot::hostDeaths, a count and the ids after healable), which
	// the server leaves out of the world state it sends that game: its save is the truth about its own kills. A session with
	// none is written as before (43 or older); a file before 44 reads as one with none: every death goes to every game.
	// 45 adds to 44 the globals some of the session's stages carry (Protocol::QuestStage::globals: the chooser's values of
	// what the stage's script reads, Nuka-World's gang choice; after each world state's stages, before its pickers:
	// Protocol::EncodeKeptWorldState), so a joiner caught up from a restarted server's session gets them with the stage. A
	// session with no such stage is written as before (44 or older); a file before 45 reads as one whose stages carry
	// none, and a stage that needed them is then not set in a friend's game (StageRules::PlanCarry).
	// 46 adds to 45 the storage containers the host's game gave back (a Snapshot::storageOwners entry with no owner:
	// ownerId 0, since the first change numbered after; StorageBook::Release), so a restarted server's session counts
	// only the moves made since when the container is claimed again. A session with none is written as before (45 or
	// older); a file before 46 never holds one (an entry with no owner there is a damaged file's).
	// 47 adds to 46 container changes at the containers players built (a built holder: Protocol::ContainerChange::builder,
	// written after the container, inside the world state packets, as on the wire), and the emptying numbered when such a
	// piece is scrapped. A session with none is written as before (46 or older); a file before 47 never holds one.
	// 48 adds to 47 the gifts put in a container a player built (Protocol::DroppedItem::holderBuilder, written after the
	// holder when the holder is a runtime reference, inside the kDropList packets, as on the wire). A session with none is
	// written as before (47 or older); a file before 48 never holds one, and its drops read as they always did.
	// 50 adds to 48 what the session has in each built container machines moved things in (Snapshot::builtContents, as
	// kBuiltContents packets: BuiltStock), as those moves are never numbered: the numbered changes at such a piece don't add
	// up to it. A session with none is written as before (48 or older); a file before 50 never holds one.
	// 52 adds to 50 the places and people the once-only quests of quest mods picked in the game that started each
	// (Snapshot::storyPicks, as kStoryPicks packets), so one who joins after a restart starts them with those, not with what the
	// quest holds by then, and each such quest's fingerprint (Snapshot::storyPrints, as kStoryPlan packets with nothing else in
	// them): the version of the mod its stages and picks are of. Last what was set aside of other versions (Snapshot::storyAside):
	// each a kStoryPlan packet of plan ASIDE_PLAN, then its picks and its stages. A session with none of these is written as before
	// (50 or older); a file before 52 never holds one.
	inline constexpr std::uint16_t STORY_PICKS = 52;
	inline constexpr std::uint32_t ASIDE_PLAN = 1;           // StoryQuest::plan of one set aside; a session's own version has 0
	// 53 adds to 50 the quest aliases whose creature died in the session (Snapshot::questAliasDeaths, as one
	// kQuestAliasDeaths packet after the rolls; src/game/QuestAliasDeaths.h), so a game that starts such a quest again
	// after a restart kills its new creature rather than fighting it anew (GitHub #771), and those of them that are the host's
	// world's own (Snapshot::hostQuestAliasDeaths, a count and each quest and alias after hostDeaths), never told to the
	// host's game. A session with none is written as before (50 or older); a file before 53 reads as one with none.
	inline constexpr std::uint16_t QUEST_ALIAS_DEATHS = 53;
	inline constexpr std::uint16_t OTHERS_51 = 51;               // another branch's, which this build doesn't read
	// 54 holds both what 52 adds and what 53 adds. Those two came from two branches, so 53 is not 52 with more: a file of 52 has
	// no quest alias deaths and one of 53 no picks, and a session with both is written as 54 (HasStoryPicks, HasQuestAliasDeaths).
	// 55 adds to 54 the Steam account each identity is kept for (Snapshot::accounts, salted hashes under
	// Snapshot::accountSalt: common/IdentityBinding.h), after the host's world's quest alias deaths. A session with none is
	// written as before (54 or older); a file before 55 reads as one with every identity unbound: each is bound to the first
	// account that uses it.
	// 56 adds to 55 the friends the host chose to build at its settlements (Snapshot::builders, a count and each identity after
	// the accounts). A session with none is written as before (55 or older); a file before 56 reads as one with none chosen.
	// 57 adds to 56 who each drop was given to directly (Protocol::DroppedItem::receiverId, after its characters: a trade,
	// common/DropStore.h), and keeps a trade's offer as a gift's. A session with none is written as before (56 or older); a
	// file before 57 never holds one.
	// 58 adds to 56 what waits for the host's game at its settlements (Snapshot::waiting, waitingOwed: a packet each) and the
	// last number given to such a request (after the builders). A session where nothing ever waited is written as before.
	// 59 holds both what 57 adds and what 58 adds. Those two came from two branches, so 58 is not 57 with more: a file of 57 has
	// nothing waiting and one of 58 no trades, and a session with both is written as 59 (HasTrades, HasWaiting).
	// 60 adds to 59 what is known of a lock beside its state (Protocol::RefState::mark, inside the world state packets) and how
	// often the session went back with a save of the host's (Snapshot::wentBack, wentBackBeyond, after the last request's number).
	// A session with none is written as before (59 or older); a file before 60 reads as one with nothing marked, never gone back.
	// 61 adds to 60 the one pile of shared storage (common/StoragePile.h): which of the numbered changes are the pile's
	// (Snapshot::pileMarks, as kPileMarks packets), whose share is how much (Snapshot::pile, a kPileBook packet each) and what the
	// book remembers of numbered changes (Snapshot::pileRecords, as kPileRecords packets), and last an
	// empty kPileRecords: a file without its end is damaged, never read with half the shares. A session nobody ever put a stash into
	// is written as before (60 or older); a file before 61 reads as one with none. An older build must not carry on such a
	// session from before the stashes went in: they are in the host's chest, and it would know nobody's share of it. Save
	// makes sure that it finds no such file.
	// 62 adds to 61 what the numbers of weapons and armor in shared storage stand for (Snapshot::gear, as kGearTable packets, in
	// number order), the gifts taken into the pile (Snapshot::giftMarks) and who may use a container (Snapshot::access), both a
	// count and each after the marks of 60. A session with none of them is written as before (61 or older); a file before 62 reads
	// as one with no number given and everybody allowed everywhere, and a change of such a number in it is left out (LeaveOutRawGear).
	// An older build would take the numbers for items, so Save leaves it no file to open, as with 61's.
	// 63 adds to 62 who last used each power armor frame a plugin placed (Snapshot::frameUses, a count and each record after what
	// 62 adds; common/FrameUseBook.h). A session where nobody used one is written as before (62 or older); a file before 63 reads
	// as one with none known: such a frame then goes to the first whose save holds it.
	// 64 adds the settlements friends' games run (Snapshot::settlementRunners, a count and each workbench and player, ascending;
	// common/SettlementRunners.h). A session with none is written as before (62 or older); a file before 64 reads as one with
	// none: each gets its first runner anew, and what others had built there goes from the session with that.
	// 65 adds who died in players' raids on settlements (Snapshot::raidDead, a count and each settler with whose raids, ascending;
	// common/RaidBook.h). A session with none is written as before (64 or older); a file before 65 reads as one with none: its dead
	// are everybody's, as they were.
	inline constexpr std::uint16_t FORMAT = 65;
	inline constexpr std::uint16_t RAID_DEAD = 65;
	inline constexpr std::uint16_t SETTLEMENT_RUNNERS = 64;
	inline constexpr std::uint16_t FRAME_USES = 63;
	inline constexpr std::uint16_t GEAR = 62;
	inline constexpr std::uint16_t PILE = 61;
	inline constexpr std::uint16_t LOCK_MARKS = 60;
	inline constexpr std::uint16_t TRADES_AND_WAITING = 59;
	inline constexpr std::uint16_t WAITING_BUILDS = 58;
	inline constexpr std::uint16_t TRADES = 57;
	inline constexpr std::uint16_t BUILDERS = 56;
	inline constexpr std::uint16_t BOUND_ACCOUNTS = 55;
	inline constexpr std::uint16_t PICKS_AND_ALIAS_DEATHS = 54;
	inline constexpr std::uint16_t BUILT_CONTENTS = 50;
	inline constexpr std::uint16_t QUEST_ALIAS_DEATHS_TEST = 49;  // the quest alias deaths' test builds', without what 50 adds
	inline constexpr std::uint16_t BUILT_GIFTS = 48;
	// Layouts taken on other branches and open pull requests (see Protocol.h's note on message ids): 48 next-1.0's built gifts,
	// 49 the quest alias deaths' test builds'. 50 is built contents, 51 another branch's, 52 story picks, 53 quest alias deaths, 54 both of those,
	// 55 the bound accounts, 56 the chosen builders, 57 trades, 58 what waits for the host, 59 both of those, 60 the locks' marks, 61 the shares of the one pile,
	// 62 the gear table, the gifts in the pile and who may use a container, 63 the placed power armor frames used,
	// 64 the settlements friends' games run, 65 the dead of players' raids. The next free one is 66.
	inline constexpr std::uint16_t BUILT_HOLDERS = 47;
	inline constexpr std::uint16_t STORAGE_RELEASED = 46;
	inline constexpr std::uint16_t STAGE_GLOBALS = 45;
	inline constexpr std::uint16_t HOST_DEATHS = 44;
	inline constexpr std::uint16_t PICKERS = 43;
	inline constexpr std::uint16_t WORKSHOP_CHARACTERS = 42;
	inline constexpr std::uint16_t ROLLS = 41;
	inline constexpr std::uint16_t CHARACTERS = 40;
	inline constexpr std::uint16_t GIFTS = 39;
	inline constexpr std::uint16_t STORAGE = 38;
	inline constexpr std::uint16_t STORAGE_TEST = 37;
	inline constexpr std::uint16_t OBJECT_PLACES = 36;
	inline constexpr std::uint16_t TRAPS_AND_DESTRUCTIONS = 34;
	inline constexpr std::uint16_t DESTRUCTIBLES_TEST = 35;
	inline constexpr std::uint16_t ALL_THREE = 33;
	inline constexpr std::uint16_t BEFORE_WIRES = 29;         // the releases' layout: before drops, wires and the plugin table
	inline constexpr std::uint16_t BEFORE_PLUGIN_TABLE = 29;
	inline constexpr std::uint16_t DROPS_ONLY = 30;
	inline constexpr std::uint16_t WIRES_ONLY = 31;
	inline constexpr std::uint16_t PLUGIN_TABLE_ONLY = 32;

	// The header values of the layout before 29: the protocol versions it was written under before it
	// had its own, 23 to 28 (test builds of protocol 27 wrote 27, and the shared-quest test builds of
	// protocol 28 wrote 28), and 26 once it had. The next layout takes 66 (35 was the destructibles' test builds', 37 shared storage's).
	[[nodiscard]] constexpr bool Legacy(std::uint16_t a_format)
	{
		return a_format >= 23 && a_format <= 28;
	}

	[[nodiscard]] constexpr bool HasDrops(std::uint16_t a_format) { return a_format == DROPS_ONLY || a_format >= ALL_THREE; }
	[[nodiscard]] constexpr bool HasWires(std::uint16_t a_format) { return a_format == WIRES_ONLY || a_format >= ALL_THREE; }
	[[nodiscard]] constexpr bool HasPluginTable(std::uint16_t a_format) { return a_format == PLUGIN_TABLE_ONLY || a_format >= ALL_THREE; }
	[[nodiscard]] constexpr bool HasTraps(std::uint16_t a_format) { return a_format >= TRAPS_AND_DESTRUCTIONS; }
	[[nodiscard]] constexpr bool HasDestructions(std::uint16_t a_format) { return a_format >= TRAPS_AND_DESTRUCTIONS; }
	[[nodiscard]] constexpr bool HasObjectPlaces(std::uint16_t a_format) { return a_format >= OBJECT_PLACES; }
	[[nodiscard]] constexpr bool HasStorageOwners(std::uint16_t a_format) { return a_format >= STORAGE; }
	[[nodiscard]] constexpr bool HasHolders(std::uint16_t a_format) { return a_format >= GIFTS; }
	[[nodiscard]] constexpr bool HasCharacters(std::uint16_t a_format) { return a_format >= CHARACTERS; }
	[[nodiscard]] constexpr bool HasRolls(std::uint16_t a_format) { return a_format >= ROLLS; }
	[[nodiscard]] constexpr bool HasWorkshopCharacters(std::uint16_t a_format) { return a_format >= WORKSHOP_CHARACTERS; }
	[[nodiscard]] constexpr bool HasPickers(std::uint16_t a_format) { return a_format >= PICKERS; }
	[[nodiscard]] constexpr bool HasHostDeaths(std::uint16_t a_format) { return a_format >= HOST_DEATHS; }
	[[nodiscard]] constexpr bool HasStageGlobals(std::uint16_t a_format) { return a_format >= STAGE_GLOBALS; }
	[[nodiscard]] constexpr bool HasStorageReleased(std::uint16_t a_format) { return a_format >= STORAGE_RELEASED; }
	[[nodiscard]] constexpr bool HasBuiltHolders(std::uint16_t a_format) { return a_format >= BUILT_HOLDERS; }
	[[nodiscard]] constexpr bool HasBuiltGifts(std::uint16_t a_format) { return a_format >= BUILT_GIFTS; }
	[[nodiscard]] constexpr bool HasBuiltContents(std::uint16_t a_format) { return a_format >= BUILT_CONTENTS; }
	[[nodiscard]] constexpr bool HasStoryPicks(std::uint16_t a_format) { return a_format == STORY_PICKS || a_format >= PICKS_AND_ALIAS_DEATHS; }  // (not 53)
	[[nodiscard]] constexpr bool HasQuestAliasDeaths(std::uint16_t a_format) { return a_format >= QUEST_ALIAS_DEATHS; }
	[[nodiscard]] constexpr bool HasBoundAccounts(std::uint16_t a_format) { return a_format >= BOUND_ACCOUNTS; }
	[[nodiscard]] constexpr bool HasBuilders(std::uint16_t a_format) { return a_format >= BUILDERS; }
	[[nodiscard]] constexpr bool HasTrades(std::uint16_t a_format) { return a_format == TRADES || a_format >= TRADES_AND_WAITING; }  // (not 58)
	[[nodiscard]] constexpr bool HasWaiting(std::uint16_t a_format) { return a_format >= WAITING_BUILDS; }
	[[nodiscard]] constexpr bool HasLockMarks(std::uint16_t a_format) { return a_format >= LOCK_MARKS; }
	[[nodiscard]] constexpr bool HasPile(std::uint16_t a_format) { return a_format >= PILE; }
	[[nodiscard]] constexpr bool HasFrameUses(std::uint16_t a_format) { return a_format >= FRAME_USES; }
	[[nodiscard]] constexpr bool HasGear(std::uint16_t a_format) { return a_format >= GEAR; }
	[[nodiscard]] constexpr bool HasSettlementRunners(std::uint16_t a_format) { return a_format >= SETTLEMENT_RUNNERS; }
	[[nodiscard]] constexpr bool HasRaidDead(std::uint16_t a_format) { return a_format >= RAID_DEAD; }

	// The layout a snapshot is written in: the oldest that holds it, so a session without a quest alias's creature dead
	// (a_questAliasDeaths), a storage container given back
	// (a_storageReleased), a stage that carries globals (a_stageGlobals), deaths the host's game reported (a_hostDeaths),
	// known pickers (a_pickers), workshop characters or lost pieces (a_workshop), NPC rolls (a_rolls), gifts in built
	// containers (a_builtGifts), what machines left in built containers (a_builtContents), gifts or drops with
	// known characters (a_characters) or shared storage is still one an older build reads; nor is one with no identity bound to
	// a Steam account (a_boundAccounts), one with no friend chosen to build (a_builders), one with nothing given from player to
	// player (a_trades), one where nothing ever waited for the host (a_waiting), one with no lock marked that never went back
	// (a_lockMarks), one with no pile (a_pile), one with no number for gear, gift in the pile or container for some only (a_gear), one
	// where nobody used a placed power armor frame (a_frameUses), or one where no friend's game runs a settlement (a_settlementRunners).
	[[nodiscard]] inline std::uint16_t LayoutFor(bool a_characters, bool a_storage, bool a_rolls = false, bool a_workshop = false, bool a_pickers = false, bool a_hostDeaths = false,
		bool a_stageGlobals = false, bool a_storageReleased = false, bool a_builtHolders = false, bool a_builtGifts = false, bool a_builtContents = false,
		bool a_questAliasDeaths = false, bool a_storyPicks = false, bool a_boundAccounts = false, bool a_builders = false, bool a_trades = false, bool a_waiting = false, bool a_lockMarks = false, bool a_pile = false,
		bool a_gear = false, bool a_frameUses = false, bool a_settlementRunners = false, bool a_raidDead = false)
	{
		return a_raidDead         ? RAID_DEAD :
		       a_settlementRunners ? SETTLEMENT_RUNNERS :
		       a_frameUses        ? FRAME_USES :
		       a_gear             ? GEAR :
		       a_pile             ? PILE :
		       a_lockMarks        ? LOCK_MARKS :
		       a_trades && a_waiting ? TRADES_AND_WAITING :
		       a_waiting          ? WAITING_BUILDS :
		       a_trades           ? TRADES :
		       a_builders         ? BUILDERS :
		       a_boundAccounts    ? BOUND_ACCOUNTS :
		       a_storyPicks && a_questAliasDeaths ? PICKS_AND_ALIAS_DEATHS :
		       a_questAliasDeaths ? QUEST_ALIAS_DEATHS :
		       a_storyPicks       ? STORY_PICKS :
		       a_builtContents    ? BUILT_CONTENTS :
		       a_builtGifts       ? BUILT_GIFTS :
		       a_builtHolders     ? BUILT_HOLDERS :
		       a_storageReleased ? STORAGE_RELEASED :
		       a_stageGlobals ? STAGE_GLOBALS :
		       a_hostDeaths   ? HOST_DEATHS :
		       a_pickers      ? PICKERS :
		       a_workshop   ? WORKSHOP_CHARACTERS :
		       a_rolls      ? ROLLS :
		       a_characters ? CHARACTERS :
		       a_storage    ? STORAGE :
		                      OBJECT_PLACES;
	}

	[[nodiscard]] constexpr bool Readable(std::uint16_t a_format)
	{
		return Legacy(a_format) || (a_format >= 29 && a_format <= FORMAT && a_format != DESTRUCTIBLES_TEST && a_format != STORAGE_TEST && a_format != QUEST_ALIAS_DEATHS_TEST && a_format != OTHERS_51);
	}

	// A gift taken into the pile (Snapshot::giftMarks): which, and the numbered change that put it in.
	struct GiftMark
	{
		std::uint32_t dropId = 0;     // DroppedItem::dropId, never 0
		std::uint32_t container = 0;
		std::uint32_t item = 0;       // a weapon or armor by the session's number
		std::uint32_t index = 0;

		bool operator==(const GiftMark&) const = default;
	};
	inline constexpr std::size_t MAX_GIFT_MARKS = 8192;

	// Who may use a container of the pile, by hello identity (Snapshot::access). One that isn't there: everybody.
	enum class AccessMode : std::uint8_t
	{
		kChosen = 1,  // its owner and those they chose
		kOwner = 2,   // its owner alone
	};
	struct Access
	{
		std::uint32_t              container = 0;
		std::uint64_t              owner = 0;
		AccessMode                 mode = AccessMode::kOwner;
		std::vector<std::uint64_t> chosen;  // ascending, the owner not among them; none with kOwner

		bool operator==(const Access&) const = default;
	};
	inline constexpr std::size_t MAX_ACCESS = 4096;       // containers: what storage's book keeps (StorageBook::Book::MAX_CONTAINERS)
	inline constexpr std::size_t MAX_ACCESS_CHOSEN = 64;  // at one

	struct Snapshot
	{
		std::uint32_t                                       contentHash = 0;
		std::uint64_t                                       sessionId = 0;
		// Player IDs carry on too, so a returning player (by identity) keeps theirs and a newcomer
		// never gets a saved builder's ID (their objects are keyed by it).
		std::uint32_t                                       nextId = 1;
		std::vector<std::pair<std::uint64_t, std::uint32_t>> identities;  // hello identity -> player ID
		// The Steam account each identity is kept for (common/IdentityBinding.h): hello identity -> the account's hash
		// under accountSalt, never a Steam ID. An identity not here is unbound. Empty in a file before layout 55.
		std::uint64_t                                       accountSalt = 0;
		std::vector<std::pair<std::uint64_t, std::uint64_t>> accounts;
		// The friends the host chose to build at its settlements (Protocol::BuildRule::kChosen), by hello identity. Layout 56.
		std::vector<std::uint64_t>                          builders;
		// What friends asked for at the host's settlements that its game hasn't done yet, in order, the builds done or scrapped
		// that their builders haven't been told of, and the last number given to such a request (WaitingBuilds). Layout 58.
		std::vector<Protocol::KeptWaiting>                  waiting;
		std::vector<Protocol::KeptOwed>                     waitingOwed;
		std::uint32_t                                       waitingNumber = 0;
		std::size_t                                         waitingUnread = 0;  // of those two, how many a file had that couldn't be read: left out, the rest of the session stands
		std::vector<std::uint32_t>                          deadActors;
		// The deaths a build before layout 29 saved, which may be mistakes: those builds took an essential NPC
		// going down (Dogmeat) for dead. The host's game can undo one of these (Server's handleClaims), never a
		// death saved since. Every death of an older layout's file is one, until undone or reported again.
		std::vector<std::uint32_t>                          healable;
		// The deaths among deadActors the host's own game reported (its kill, or found dead in its world), never sent back to
		// that game (Server's sendWorldState): a save of its from before the kill has the NPC alive, and its offer to run it
		// brings it back for everyone. Empty in a file before layout 44: those deaths go to every game, as they did.
		std::vector<std::uint32_t>                          hostDeaths;
		std::vector<Protocol::IndexedContainerChange>       containerChanges;  // in index order
		std::vector<std::uint32_t>                          pickedUp;
		// Who picked up each of pickedUp (same order; 0: not known). Empty: none known (a file before layout 43).
		std::vector<std::uint32_t>                          pickers;
		std::vector<Protocol::RefState>                     refStates;
		// How often the session went back with a save of the host's, and the last of those times that undid what a running game
		// can't take back (common/SessionBack.h; Protocol::Welcome). Layout 60, as the marks of refStates.
		std::uint32_t                                       wentBack = 0;
		std::uint32_t                                       wentBackBeyond = 0;
		// Who last used each placed power armor frame, by frame (common/FrameUseBook.h). Layout 63.
		std::vector<FrameUseBook::Record>                   frameUses;
		// ... and where an NPC left one no player ever used, in the same layout.
		std::vector<FrameUseBook::Left>                     framesLeft;
		std::vector<Protocol::QuestStage>                   questStages;
		std::optional<Protocol::WorldTime>                  worldTime;
		std::vector<std::pair<std::uint32_t, std::uint8_t>> markers;
		std::vector<Protocol::WorkshopItem>                 workshopItems;
		// Items players dropped for each other (common/DropStore.h): those lying in the session, and those taken (takerId set),
		// which a taker's reload may bring back.
		std::vector<Protocol::DroppedItem>                  drops;
		// The plugins that number every form ID above (Protocol::PluginTable): kept, so a host who changes their mods,
		// or their order, carries on with the same world. Empty in a file of an older layout: its IDs are the load order
		// contentHash names, and only a host with that one carries on.
		std::vector<std::string>                            plugins;
		// World traps spent in the session (Protocol::TrapState: gone off, disarmed or taken), so they stay spent in every game.
		std::vector<Protocol::TrapState>                    traps;
		// Destructible objects damaged in the session (a shot car, a blown barrel): each one's lowest health, and whether it
		// is destroyed. playerId 0 and explode false: a game takes these as the wreck alone.
		std::vector<Protocol::Destruction>                  destructions;
		// Where the loose objects players moved came to rest (common/ObjectMovers.h's Places), moved longest ago first:
		// kRest, playerId 0, as a catch-up has them.
		std::vector<Protocol::ObjectRest>                   objectPlaces;
		// Whose game keeps each shared storage container (common/StorageBook.h): closed to friends after a restart until that
		// game lists it again, never taken by another.
		std::vector<Protocol::StorageOwner>                 storageOwners;
		// Friends' numbered moves the true copy undid for their loaded worlds (StorageBook::Settle): none is undone twice.
		std::vector<Protocol::StorageReversal>              storageReversals;
		// The one pile of shared storage (common/StoragePile.h). Layout 61.
		std::vector<Protocol::PileMark>                     pileMarks;    // the numbered changes that are the pile's, by index
		std::vector<Protocol::PileEntry>                    pile;         // whose share is how much
		std::vector<Protocol::PileRecord>                   pileRecords;  // what is remembered of numbered changes, by index

		[[nodiscard]] bool HasPile() const { return !pileMarks.empty() || !pile.empty() || !pileRecords.empty(); }
		// What the numbers of weapons and armor stand for, from the first on (GearTable::Table::Entries), the gifts taken into the
		// pile, by drop, and who may use a container, by container: at most MAX_GIFT_MARKS and MAX_ACCESS, who keeps them keeps no
		// more. Layout 62.
		std::vector<Protocol::GearEntry>                    gear;
		std::vector<GiftMark>                               giftMarks;
		std::vector<Access>                                 access;

		// The settlements friends' games run, by workbench (SettlementRunners::Book::Message). Layout 64.
		std::vector<Protocol::SettlementRunner>             settlementRunners;
		// Who died in players' raids on settlements, and in whose, by settler (RaidBook::Book::AllDead). Layout 65.
		std::vector<Protocol::RaidDead>                     raidDead;
		[[nodiscard]] bool HasGear() const { return !gear.empty() || !giftMarks.empty() || !access.empty(); }
		// Each leveled NPC's roll the session keeps (the first runner's report, Server's npcIdentities), plugin references
		// only (a spawn ends with the run), and the session's NPC level (common/SessionLevel.h; 0 none). Layout 41.
		std::vector<Protocol::NpcIdentity>                  npcIdentities;
		std::uint16_t                                       npcLevel = 0;
		std::uint16_t                                       legendaryMult = 0;  // the session's legendary chance multiplier, thousandths (SessionWorld)
		std::vector<Protocol::RollLife>                     rollLives;          // how many times each plugin's NPC died (a roll's seed takes it)
		// What the session has in each built container machines moved things in (BuiltStock::Packets), its builder as the
		// session keeps the piece's: instead of what the numbered changes there add up to.
		std::vector<Protocol::BuiltContents>                builtContents;
		// The picks of quest mods' once-only quests, everyone's (StoryBook::MadePicks). Layout 52.
		std::vector<Protocol::StoryPicks>                   storyPicks;
		// ... and the version of each quest that questStages and those are of (StoryBook::Prints).
		std::vector<std::pair<std::uint32_t, std::uint64_t>> storyPrints;
		// ... and what was set aside of other versions of them (StoryBook::Turn).
		std::vector<Protocol::StoryAside>                   storyAside;
		// The quest aliases whose creature died in the session, oldest first (src/game/QuestAliasDeaths.h), and those of them
		// that are the host's world's own (a death its game reported with no friend near: never told to the host's game, as
		// hostDeaths). Layout 53.
		std::vector<Protocol::QuestAliasKey>                questAliasDeaths;
		std::vector<Protocol::QuestAliasKey>                hostQuestAliasDeaths;

		[[nodiscard]] bool Empty() const
		{
			return deadActors.empty() && containerChanges.empty() && pickedUp.empty() && refStates.empty() && questStages.empty() && !worldTime && markers.empty() && workshopItems.empty() && drops.empty() && traps.empty() &&
			       destructions.empty() && objectPlaces.empty() && storageOwners.empty() && storageReversals.empty() && !HasPile() && !HasGear() && frameUses.empty() && framesLeft.empty() && settlementRunners.empty() && raidDead.empty() && npcIdentities.empty() && npcLevel == 0 && legendaryMult == 0 &&
			       rollLives.empty() && builtContents.empty() && questAliasDeaths.empty() && storyPicks.empty() && storyPrints.empty() && storyAside.empty();
		}
	};

	inline std::vector<std::uint8_t> Encode(const Snapshot& a_snapshot)
	{
		std::vector<std::uint8_t> out;
		const auto put = [&](const auto& a_value) {
			const auto* bytes = reinterpret_cast<const std::uint8_t*>(&a_value);
			out.insert(out.end(), bytes, bytes + sizeof(a_value));
		};
		const auto packet = [&](const std::vector<std::uint8_t>& a_packet) {
			put(static_cast<std::uint32_t>(a_packet.size()));
			out.insert(out.end(), a_packet.begin(), a_packet.end());
		};
		put(MAGIC);
		// The layout that holds it: a session with no gifts, no drop whose characters are known and no shared storage is
		// still one an older build reads.
		const bool characters = std::ranges::any_of(a_snapshot.drops, [](const Protocol::DroppedItem& a_drop) {
			return a_drop.holder != 0 || a_drop.ownerCharacter != 0 || a_drop.takerCharacter != 0;
		});
		const bool workshop = std::ranges::any_of(a_snapshot.workshopItems, [](const Protocol::WorkshopItem& a_item) {
			return a_item.character != 0 || a_item.op == Protocol::WorkshopOp::kLost;
		});
		const bool pickers = std::ranges::any_of(a_snapshot.pickers, [](std::uint32_t a_id) { return a_id != 0; });
		const bool stageGlobals = std::ranges::any_of(a_snapshot.questStages, [](const Protocol::QuestStage& a_stage) { return !a_stage.globals.empty(); });
		const auto layout = LayoutFor(characters, !a_snapshot.storageOwners.empty() || !a_snapshot.storageReversals.empty(),
			!a_snapshot.npcIdentities.empty() || a_snapshot.npcLevel != 0 || a_snapshot.legendaryMult != 0 || !a_snapshot.rollLives.empty(), workshop, pickers,
			!a_snapshot.hostDeaths.empty(), stageGlobals,
			std::ranges::any_of(a_snapshot.storageOwners, [](const Protocol::StorageOwner& a_owner) { return a_owner.ownerId == 0; }),
			std::ranges::any_of(a_snapshot.containerChanges, [](const Protocol::IndexedContainerChange& a_change) { return Protocol::IsBuiltHolder(a_change.change); }),
			std::ranges::any_of(a_snapshot.drops, [](const Protocol::DroppedItem& a_drop) { return a_drop.holderBuilder != 0; }),
			!a_snapshot.builtContents.empty(),
			!a_snapshot.questAliasDeaths.empty() || !a_snapshot.hostQuestAliasDeaths.empty(),
			!a_snapshot.storyPicks.empty() || !a_snapshot.storyPrints.empty() || !a_snapshot.storyAside.empty(),
			!a_snapshot.accounts.empty() && a_snapshot.accountSalt != 0, !a_snapshot.builders.empty(),
			std::ranges::any_of(a_snapshot.drops, [](const Protocol::DroppedItem& a_drop) { return a_drop.receiverId != 0; }),
			a_snapshot.waitingNumber != 0 || !a_snapshot.waiting.empty() || !a_snapshot.waitingOwed.empty(),
			a_snapshot.wentBack != 0 || std::ranges::any_of(a_snapshot.refStates, [](const Protocol::RefState& a_state) { return a_state.mark != Protocol::RefState::kPlain; }),
			a_snapshot.HasPile(), a_snapshot.HasGear(), !a_snapshot.frameUses.empty() || !a_snapshot.framesLeft.empty(), !a_snapshot.settlementRunners.empty(), !a_snapshot.raidDead.empty());
		put(layout);
		put(a_snapshot.contentHash);
		put(a_snapshot.sessionId);
		put(a_snapshot.nextId);
		put(static_cast<std::uint16_t>((std::min<std::size_t>)(a_snapshot.identities.size(), 65535)));
		for (std::size_t i = 0; i < a_snapshot.identities.size() && i < 65535; ++i) {
			put(a_snapshot.identities[i].first);
			put(a_snapshot.identities[i].second);
		}
		put(static_cast<std::uint32_t>(a_snapshot.healable.size()));
		for (const auto id : a_snapshot.healable) {
			put(id);
		}
		if (HasHostDeaths(layout)) {
			put(static_cast<std::uint32_t>(a_snapshot.hostDeaths.size()));
			for (const auto id : a_snapshot.hostDeaths) {
				put(id);
			}
		}
		if (HasQuestAliasDeaths(layout)) {
			const auto count = (std::min<std::size_t>)(a_snapshot.hostQuestAliasDeaths.size(), Protocol::MAX_QUEST_ALIAS_DEATHS);
			put(static_cast<std::uint32_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				put(a_snapshot.hostQuestAliasDeaths[i].quest);
				put(a_snapshot.hostQuestAliasDeaths[i].alias);
			}
		}
		if (HasBoundAccounts(layout)) {
			put(a_snapshot.accountSalt);
			put(static_cast<std::uint32_t>(a_snapshot.accounts.size()));
			for (const auto& [identity, account] : a_snapshot.accounts) {
				put(identity);
				put(account);
			}
		}
		if (HasBuilders(layout)) {
			put(static_cast<std::uint32_t>(a_snapshot.builders.size()));
			for (const auto identity : a_snapshot.builders) {
				put(identity);
			}
		}
		if (HasWaiting(layout)) {
			put(a_snapshot.waitingNumber);
		}
		if (HasLockMarks(layout)) {
			put(a_snapshot.wentBack);
			put(a_snapshot.wentBackBeyond);
		}
		if (HasGear(layout)) {
			put(static_cast<std::uint32_t>(a_snapshot.giftMarks.size()));
			for (const auto& mark : a_snapshot.giftMarks) {
				put(mark.dropId);
				put(mark.container);
				put(mark.item);
				put(mark.index);
			}
			put(static_cast<std::uint32_t>(a_snapshot.access.size()));
			for (const auto& access : a_snapshot.access) {
				put(access.container);
				put(access.owner);
				put(access.mode);
				put(static_cast<std::uint32_t>(access.chosen.size()));
				for (const auto identity : access.chosen) {
					put(identity);
				}
			}
		}
		if (HasFrameUses(layout)) {
			const auto count = (std::min)(a_snapshot.frameUses.size(), FrameUseBook::MAX);
			put(static_cast<std::uint32_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				const auto& use = a_snapshot.frameUses[i];
				put(use.frame);
				put(use.base);
				put(use.identity);
				put(use.usedAt);
			}
			const auto left = (std::min)(a_snapshot.framesLeft.size(), FrameUseBook::MAX);
			put(static_cast<std::uint32_t>(left));
			for (std::size_t i = 0; i < left; ++i) {
				const auto& one = a_snapshot.framesLeft[i];
				put(one.frame);
				put(one.base);
				put(one.at.cell);
				put(one.at.worldspace);
				put(one.at.x);
				put(one.at.y);
				put(one.at.z);
				put(one.at.heading);
			}
		}
		if (HasSettlementRunners(layout)) {
			const auto count = (std::min)(a_snapshot.settlementRunners.size(), Protocol::MAX_SETTLEMENT_RUNNERS);
			put(static_cast<std::uint32_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				put(a_snapshot.settlementRunners[i].bench);
				put(a_snapshot.settlementRunners[i].player);
			}
		}
		if (HasRaidDead(layout)) {
			const auto count = (std::min)(a_snapshot.raidDead.size(), Protocol::MAX_WORLD_STATE_ACTORS);
			put(static_cast<std::uint32_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				const auto& one = a_snapshot.raidDead[i];
				const auto  raiders = (std::min)(one.raiders.size(), Protocol::MAX_RAIDERS);
				put(one.settler);
				put(static_cast<std::uint8_t>(raiders));
				for (std::size_t k = 0; k < raiders; ++k) {
					put(one.raiders[k]);
				}
			}
		}

		if (!a_snapshot.plugins.empty()) {
			packet(Protocol::Encode(Protocol::PluginTable{ a_snapshot.plugins }));
		}
		// World state in the same chunks a joiner gets.
		const auto slice = [](const auto& a_list, std::size_t a_offset) {
			using T = typename std::decay_t<decltype(a_list)>::value_type;
			const auto begin = (std::min)(a_list.size(), a_offset);
			const auto end = (std::min)(a_list.size(), begin + Protocol::WORLD_STATE_CHUNK);
			return std::vector<T>(a_list.begin() + begin, a_list.begin() + end);
		};
		const auto longest = (std::max)({ a_snapshot.deadActors.size(), a_snapshot.containerChanges.size(), a_snapshot.pickedUp.size(), a_snapshot.refStates.size(), a_snapshot.questStages.size() });
		for (std::size_t offset = 0; offset < longest; offset += Protocol::WORLD_STATE_CHUNK) {
			Protocol::WorldState world;
			world.deadActors = slice(a_snapshot.deadActors, offset);
			world.containerFirstIndex = static_cast<std::uint32_t>((std::min)(a_snapshot.containerChanges.size(), offset));
			world.containerChanges = slice(a_snapshot.containerChanges, offset);
			world.pickedUp = slice(a_snapshot.pickedUp, offset);
			world.refStates = slice(a_snapshot.refStates, offset);
			world.questStages = slice(a_snapshot.questStages, offset);
			if (HasPickers(layout)) {
				world.pickers = slice(a_snapshot.pickers, offset);
				world.pickers.resize(world.pickedUp.size(), 0);  // one for each (a list of the wrong length: the rest not known)
			}
			packet(Protocol::EncodeKeptWorldState(world, HasStageGlobals(layout), HasPickers(layout), HasLockMarks(layout)));
		}
		if (a_snapshot.worldTime) {
			packet(Protocol::EncodeKeptWorldTime(*a_snapshot.worldTime));
		}
		Protocol::ForEachChunk(a_snapshot.markers, Protocol::MAX_MARKERS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			Protocol::MarkersFound batch;
			for (auto it = a_first; it != a_last; ++it) {
				batch.markers.push_back({ it->first, it->second });
			}
			packet(Protocol::Encode(batch, Protocol::MessageType::kMarkersFound));
		});
		Protocol::ForEachChunk(a_snapshot.workshopItems, Protocol::MAX_ACTORS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			const std::vector<Protocol::WorkshopItem> items(a_first, a_last);
			packet(HasWorkshopCharacters(layout) ? Protocol::EncodeKeptWorkshopItems(items) : Protocol::Encode(items));
		});
		Protocol::ForEachChunk(a_snapshot.drops, Protocol::MAX_DROPS_PER_PACKET, [&](auto a_first, auto a_last, bool a_isLast) {
			const Protocol::DropList list{ a_isLast, { a_first, a_last } };
			packet(HasTrades(layout) ? Protocol::EncodeWithReceivers(list) : HasCharacters(layout) ? Protocol::EncodeWithCharacters(list) : HasHolders(layout) ? Protocol::Encode(list) : Protocol::EncodeBeforeHolders(list));
		});
		Protocol::ForEachChunk(a_snapshot.traps, Protocol::MAX_TRAPS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			packet(Protocol::Encode(Protocol::TrapStates{ false, { a_first, a_last } }));
		});
		Protocol::ForEachChunk(a_snapshot.destructions, Protocol::MAX_DESTRUCTION_ENTRIES, [&](auto a_first, auto a_last, bool) {
			packet(Protocol::Encode(Protocol::Destructions{ 0, { a_first, a_last } }, Protocol::MessageType::kDestructions));
		});
		for (const auto& place : a_snapshot.objectPlaces) {
			packet(Protocol::Encode(place, Protocol::MessageType::kObjectRested));
		}
		Protocol::ForEachChunk(a_snapshot.storageOwners, Protocol::MAX_STORAGE_OWNERS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			packet(Protocol::Encode(Protocol::StorageOwners{ { a_first, a_last } }));
		});
		Protocol::ForEachChunk(a_snapshot.storageReversals, Protocol::MAX_STORAGE_REVERSALS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			packet(Protocol::Encode(Protocol::StorageReversals{ { a_first, a_last } }));
		});
		Protocol::ForEachChunk(a_snapshot.pileMarks, Protocol::MAX_PILE_MARKS, [&](auto a_first, auto a_last, bool) {
			packet(Protocol::Encode(Protocol::PileMarks{ { a_first, a_last } }));
		});
		for (const auto& entry : a_snapshot.pile) {
			packet(Protocol::Encode(entry));
		}
		Protocol::ForEachChunk(a_snapshot.pileRecords, Protocol::MAX_PILE_RECORDS, [&](auto a_first, auto a_last, bool) {
			packet(Protocol::Encode(std::vector<Protocol::PileRecord>{ a_first, a_last }));
		});
		auto number = GearTable::FIRST;
		Protocol::ForEachChunk(a_snapshot.gear, Protocol::MAX_GEAR_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			Protocol::GearNumbers numbers;
			for (auto it = a_first; it != a_last; ++it) {
				numbers.entries.push_back({ number++, *it });
			}
			packet(Protocol::Encode(numbers));
		});
		if (HasRolls(layout)) {
			for (const auto& identity : a_snapshot.npcIdentities) {
				packet(Protocol::Encode(identity, Protocol::MessageType::kNpcIdentity));
			}
			if (a_snapshot.npcLevel != 0 || a_snapshot.legendaryMult != 0) {
				packet(Protocol::Encode(Protocol::SessionWorld{ a_snapshot.npcLevel, a_snapshot.legendaryMult }));
			}
			Protocol::ForEachChunk(a_snapshot.rollLives, Protocol::MAX_ACTORS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
				packet(Protocol::Encode(std::vector<Protocol::RollLife>{ a_first, a_last }));
			});
		}
		for (const auto& waiting : a_snapshot.waiting) {
			packet(Protocol::EncodeKeptWaiting(waiting));
		}
		for (const auto& owed : a_snapshot.waitingOwed) {
			packet(Protocol::EncodeKeptOwed(owed));
		}
		for (const auto& contents : a_snapshot.builtContents) {
			packet(Protocol::Encode(contents));
		}
		if (HasQuestAliasDeaths(layout)) {
			packet(Protocol::Encode(Protocol::QuestAliasDeaths{ a_snapshot.questAliasDeaths }));  // at most MAX_QUEST_ALIAS_DEATHS: the server keeps no more
		}
		for (const auto& picks : a_snapshot.storyPicks) {
			packet(Protocol::Encode(picks, Protocol::MessageType::kStoryPicks));
		}
		for (const auto& [quest, print] : a_snapshot.storyPrints) {
			packet(Protocol::Encode(Protocol::StoryQuest{ 0, 0, 1, quest, print }, Protocol::MessageType::kStoryPlan));
		}
		for (const auto& aside : a_snapshot.storyAside) {
			packet(Protocol::Encode(Protocol::StoryQuest{ ASIDE_PLAN, 0, 1, aside.quest, aside.fingerprint }, Protocol::MessageType::kStoryPlan));
			if (!aside.picks.fills.empty()) {
				packet(Protocol::Encode(aside.picks, Protocol::MessageType::kStoryPicks));
			}
			for (std::size_t offset = 0; offset < aside.stages.size(); offset += Protocol::WORLD_STATE_CHUNK) {
				Protocol::WorldState world;
				world.questStages = slice(aside.stages, offset);
				packet(Protocol::EncodeKeptWorldState(world, HasStageGlobals(layout), HasPickers(layout), HasLockMarks(layout)));
			}
		}
		if (HasPile(layout)) {
			packet(Protocol::Encode(std::vector<Protocol::PileRecord>{}));  // the end: a file cut short between two packets lacks it
		}
		return out;
	}

	// Whether what a file says of the pile can be: each mark and record of a change the file has, ascending; each player one the
	// session knows; no item told twice; a share on its way back (kPending) marked as one. A file where it can't is refused whole,
	// as a damaged one is: half a book would hand out what isn't there.
	[[nodiscard]] inline bool PileHolds(const Snapshot& a_snapshot)
	{
		const auto                                changes = a_snapshot.containerChanges.size();
		const auto                                known = [&](std::uint32_t a_player) { return a_player < a_snapshot.nextId; };  // (0: nobody)
		const auto                                all = [&](const std::vector<Protocol::PileShare>& a_shares) { return std::ranges::all_of(a_shares, known, &Protocol::PileShare::playerId); };
		std::map<std::uint32_t, Protocol::PileKind> kinds;
		for (const auto& mark : a_snapshot.pileMarks) {
			if (mark.index >= changes || Protocol::IsBlank(a_snapshot.containerChanges[mark.index]) || !known(mark.playerId) || (!kinds.empty() && mark.index <= kinds.rbegin()->first)) {
				return false;
			}
			kinds.emplace_hint(kinds.end(), mark.index, mark.kind);
		}
		std::set<std::pair<std::uint32_t, std::uint32_t>> items;
		for (const auto& entry : a_snapshot.pile) {
			if (!items.insert({ entry.container, entry.item }).second || !all(entry.shares) || !all(entry.out) ||
				!std::ranges::all_of(entry.debts, [&](const Protocol::PileEntry::Debt& a_debt) { return known(a_debt.playerId) && all(a_debt.paid); }) ||
				!std::ranges::all_of(entry.owes, [&](const Protocol::PileEntry::Owes& a_owes) { return known(a_owes.playerId) && known(a_owes.whose); })) {
				return false;
			}
		}
		std::int64_t last = -1;
		for (const auto& record : a_snapshot.pileRecords) {
			const auto kind = kinds.find(record.index);
			if (record.index >= changes || record.index <= last || !known(record.shortPlayer) || !all(record.from) || !all(record.paid) ||
				((record.flags & Protocol::PileRecord::kPending) != 0 && (kind == kinds.end() || kind->second != Protocol::PileKind::kBack))) {
				return false;
			}
			last = record.index;
		}
		return true;
	}

	// Whether what a file says of gear can be: a table with each class once, no number past it in the log, the pile or a gift's
	// mark, and marks and containers each once, ascending. A number past the table is one it lost: the file is refused whole, as
	// the number would come to stand for the next new gun.
	[[nodiscard]] inline bool GearHolds(const Snapshot& a_snapshot)
	{
		if (!GearTable::Table::From(a_snapshot.gear)) {
			return false;
		}
		const auto known = [&](std::uint32_t a_item) { return !GearTable::IsNumber(a_item) || a_item - GearTable::FIRST < a_snapshot.gear.size(); };
		// (No table: LeaveOutRawGear's.)
		if (!a_snapshot.gear.empty() &&
			(!std::ranges::all_of(a_snapshot.containerChanges, [&](const Protocol::IndexedContainerChange& a_change) { return known(a_change.change.item); }) ||
				!std::ranges::all_of(a_snapshot.pile, known, &Protocol::PileEntry::item))) {
			return false;
		}
		std::uint32_t last = 0;
		for (const auto& mark : a_snapshot.giftMarks) {
			if (mark.dropId <= last || !Protocol::IsShareableRef(mark.container) || mark.item == 0 || mark.item == Protocol::CONTAINER_EMPTIED || !known(mark.item) ||
				((mark.item >> 24) == 0xFF && !GearTable::IsNumber(mark.item)) || mark.index >= a_snapshot.containerChanges.size()) {
				return false;
			}
			// (A change that came to nothing with others has left the log: StoragePile::Book::Folded.)
			const auto& change = a_snapshot.containerChanges[mark.index];
			if (!Protocol::IsBlank(change) && (change.change.container != mark.container || change.change.item != mark.item)) {
				return false;
			}
			last = mark.dropId;
		}
		last = 0;
		for (const auto& access : a_snapshot.access) {
			if (access.container <= last || !Protocol::IsShareableRef(access.container) || access.owner == 0 ||
				(access.mode != AccessMode::kChosen && (access.mode != AccessMode::kOwner || !access.chosen.empty()))) {
				return false;
			}
			std::uint64_t before = 0;
			for (const auto identity : access.chosen) {
				if (identity <= before || identity == access.owner) {
					return false;
				}
				before = identity;
			}
			last = access.container;
		}
		return true;
	}

	// A session without a table may hold items a game made at runtime, numbered while gear wasn't in use: they mean nothing in another
	// game, and look like the numbers a table would give (GearTable::FIRST on). So that none ever becomes a gun, those changes are
	// blanked (their places in the log stay), and what else is known of them or of such an item goes. How many changes.
	inline std::size_t LeaveOutRawGear(Snapshot& a_snapshot)
	{
		if (!a_snapshot.gear.empty()) {
			return 0;
		}
		std::set<std::uint32_t> out;
		for (auto& change : a_snapshot.containerChanges) {
			if (GearTable::IsNumber(change.change.item)) {
				out.insert(change.index);
				change = Protocol::Blank(change.index);
			}
		}
		const auto gone = [&](const auto& a_of) { return out.contains(a_of.index); };
		std::erase_if(a_snapshot.pile, [](const Protocol::PileEntry& a_entry) { return GearTable::IsNumber(a_entry.item); });
		std::erase_if(a_snapshot.pileMarks, gone);
		std::erase_if(a_snapshot.pileRecords, gone);
		std::erase_if(a_snapshot.storageReversals, gone);
		std::erase_if(a_snapshot.giftMarks, [&](const GiftMark& a_mark) { return gone(a_mark) || GearTable::IsNumber(a_mark.item); });
		for (auto& contents : a_snapshot.builtContents) {
			std::erase_if(contents.items, [](const Protocol::StorageStack& a_stack) { return GearTable::IsNumber(a_stack.item); });
		}
		return out.size();
	}

	// Nothing for a file of another layout, a truncated file, or a packet that doesn't decode: a
	// damaged save is ignored rather than half-applied.
	inline std::optional<Snapshot> Decode(std::span<const std::uint8_t> a_data)
	{
		std::size_t offset = 0;
		const auto  take = [&](auto& a_value) {
			if (offset + sizeof(a_value) > a_data.size()) {
				return false;
			}
			std::memcpy(&a_value, a_data.data() + offset, sizeof(a_value));
			offset += sizeof(a_value);
			return true;
		};
		std::uint32_t magic = 0;
		std::uint16_t version = 0;
		Snapshot      snapshot;
		std::size_t   asideStages = 0;  // of every version set aside
		std::uint16_t identityCount = 0;
		bool          ended = false;  // layout 61 on: the end was read, and nothing may follow
		if (!take(magic) || !take(version) || !take(snapshot.contentHash) || !take(snapshot.sessionId) || !take(snapshot.nextId) || !take(identityCount) || magic != MAGIC || !Readable(version)) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < identityCount; ++i) {
			std::uint64_t identity = 0;
			std::uint32_t id = 0;
			if (!take(identity) || !take(id)) {
				return std::nullopt;
			}
			snapshot.identities.emplace_back(identity, id);
		}
		if (!Legacy(version)) {
			std::uint32_t healableCount = 0;
			if (!take(healableCount) || healableCount > (a_data.size() - offset) / sizeof(std::uint32_t)) {
				return std::nullopt;
			}
			snapshot.healable.resize(healableCount);
			for (auto& id : snapshot.healable) {
				take(id);
			}
		}
		if (HasHostDeaths(version)) {
			std::uint32_t hostDeathCount = 0;
			if (!take(hostDeathCount) || hostDeathCount > (a_data.size() - offset) / sizeof(std::uint32_t)) {
				return std::nullopt;
			}
			snapshot.hostDeaths.resize(hostDeathCount);
			for (auto& id : snapshot.hostDeaths) {
				take(id);
			}
		}
		if (HasQuestAliasDeaths(version)) {
			std::uint32_t hostAliasCount = 0;
			if (!take(hostAliasCount) || hostAliasCount > Protocol::MAX_QUEST_ALIAS_DEATHS) {
				return std::nullopt;
			}
			snapshot.hostQuestAliasDeaths.resize(hostAliasCount);
			for (auto& key : snapshot.hostQuestAliasDeaths) {
				if (!take(key.quest) || !take(key.alias)) {
					return std::nullopt;
				}
			}
		}
		if (HasBoundAccounts(version)) {
			std::uint32_t accountCount = 0;
			// (No salt only where there is no account either: a session with chosen builders alone, from layout 56.)
			if (!take(snapshot.accountSalt) || !take(accountCount) || (snapshot.accountSalt == 0 && (accountCount != 0 || !HasBuilders(version))) || accountCount > (a_data.size() - offset) / (2 * sizeof(std::uint64_t))) {
				return std::nullopt;
			}
			snapshot.accounts.resize(accountCount);
			for (auto& [identity, account] : snapshot.accounts) {
				take(identity);
				take(account);
				if (identity == 0 || account == 0) {
					return std::nullopt;  // none is written: a damaged file's
				}
			}
		}
		if (HasBuilders(version)) {
			std::uint32_t builderCount = 0;
			if (!take(builderCount) || builderCount > (a_data.size() - offset) / sizeof(std::uint64_t)) {
				return std::nullopt;
			}
			snapshot.builders.resize(builderCount);
			for (auto& identity : snapshot.builders) {
				take(identity);
				if (identity == 0) {
					return std::nullopt;  // none is written: a damaged file's
				}
			}
		}
		if (HasWaiting(version) && !take(snapshot.waitingNumber)) {
			return std::nullopt;
		}
		if (HasLockMarks(version) && (!take(snapshot.wentBack) || !take(snapshot.wentBackBeyond) || snapshot.wentBackBeyond > snapshot.wentBack)) {
			return std::nullopt;
		}
		if (HasGear(version)) {
			std::uint32_t markCount = 0;
			if (!take(markCount) || markCount > MAX_GIFT_MARKS) {
				return std::nullopt;
			}
			snapshot.giftMarks.resize(markCount);
			for (auto& mark : snapshot.giftMarks) {
				if (!take(mark.dropId) || !take(mark.container) || !take(mark.item) || !take(mark.index)) {
					return std::nullopt;
				}
			}
			std::uint32_t accessCount = 0;
			if (!take(accessCount) || accessCount > MAX_ACCESS) {
				return std::nullopt;
			}
			snapshot.access.resize(accessCount);
			for (auto& access : snapshot.access) {
				std::uint32_t chosenCount = 0;
				if (!take(access.container) || !take(access.owner) || !take(access.mode) || !take(chosenCount) || chosenCount > MAX_ACCESS_CHOSEN) {
					return std::nullopt;
				}
				access.chosen.resize(chosenCount);
				for (auto& identity : access.chosen) {
					if (!take(identity)) {
						return std::nullopt;
					}
				}
			}
		}
		if (HasFrameUses(version)) {
			std::uint32_t count = 0;
			if (!take(count) || count > FrameUseBook::MAX) {
				return std::nullopt;
			}
			for (std::uint32_t i = 0; i < count; ++i) {
				FrameUseBook::Record use;
				if (!take(use.frame) || !take(use.base) || !take(use.identity) || !take(use.usedAt) || use.frame == 0 || use.base == 0 || use.identity == 0 ||
					(i > 0 && use.frame <= snapshot.frameUses.back().frame)) {
					return std::nullopt;  // none such is written: a damaged file's
				}
				snapshot.frameUses.push_back(use);
			}
			if (!take(count) || count > FrameUseBook::MAX) {
				return std::nullopt;
			}
			for (std::uint32_t i = 0; i < count; ++i) {
				FrameUseBook::Left one;
				if (!take(one.frame) || !take(one.base) || !take(one.at.cell) || !take(one.at.worldspace) || !take(one.at.x) || !take(one.at.y) || !take(one.at.z) || !take(one.at.heading) ||
					one.frame == 0 || one.base == 0 || !one.at.IsFinite() || (i > 0 && one.frame <= snapshot.framesLeft.back().frame)) {
					return std::nullopt;
				}
				snapshot.framesLeft.push_back(one);
			}
		}
		if (HasSettlementRunners(version)) {
			std::uint32_t count = 0;
			if (!take(count) || count > Protocol::MAX_SETTLEMENT_RUNNERS) {
				return std::nullopt;
			}
			for (std::uint32_t i = 0; i < count; ++i) {
				Protocol::SettlementRunner run;
				if (!take(run.bench) || !take(run.player) || !Protocol::IsShareableRef(run.bench) || run.player == 0 ||
					(i > 0 && run.bench <= snapshot.settlementRunners.back().bench)) {
					return std::nullopt;  // none such is written: a damaged file's
				}
				snapshot.settlementRunners.push_back(run);
			}
		}
		if (HasRaidDead(version)) {
			std::uint32_t count = 0;
			if (!take(count) || count > Protocol::MAX_WORLD_STATE_ACTORS) {
				return std::nullopt;
			}
			for (std::uint32_t i = 0; i < count; ++i) {
				Protocol::RaidDead one;
				std::uint8_t       raiders = 0;
				if (!take(one.settler) || !take(raiders) || !Protocol::IsShareableRef(one.settler) || raiders == 0 || raiders > Protocol::MAX_RAIDERS ||
					(i > 0 && one.settler <= snapshot.raidDead.back().settler)) {
					return std::nullopt;  // none such is written: a damaged file's
				}
				for (std::uint8_t k = 0; k < raiders; ++k) {
					std::uint32_t raider = 0;
					if (!take(raider) || raider <= (one.raiders.empty() ? 0 : one.raiders.back())) {
						return std::nullopt;
					}
					one.raiders.push_back(raider);
				}
				snapshot.raidDead.push_back(std::move(one));
			}
		}
		while (offset < a_data.size()) {
			if (ended) {
				return std::nullopt;
			}
			std::uint32_t length = 0;
			if (!take(length) || length == 0 || offset + length > a_data.size()) {
				return std::nullopt;
			}
			const auto packet = a_data.subspan(offset, length);
			offset += length;
			const auto type = Protocol::PeekType(packet);
			if (!type) {
				return std::nullopt;
			}
			switch (*type) {
			case Protocol::MessageType::kPluginTable: {
				auto table = HasPluginTable(version) ? Protocol::DecodePluginTable(packet) : std::nullopt;
				if (!table || !snapshot.plugins.empty()) {
					return std::nullopt;  // one, in the layout that has it
				}
				snapshot.plugins = std::move(table->plugins);
				break;
			}
			case Protocol::MessageType::kWorldState: {
				const auto world = Protocol::DecodeKeptWorldState(packet, HasStageGlobals(version), HasPickers(version), HasLockMarks(version));
				if (!world || (!HasBuiltHolders(version) && std::ranges::any_of(world->containerChanges, [](const auto& a_change) { return Protocol::IsBuiltHolder(a_change.change); }))) {
					return std::nullopt;  // (a built holder in a file before 47 is a damaged file's)
				}
				if (!snapshot.storyAside.empty()) {  // the last part of the file: stages of the version named before
					auto& aside = snapshot.storyAside.back();
					asideStages += world->questStages.size();
					if (world->questStages.empty() || asideStages > Protocol::MAX_STORY_ASIDE_STAGES || std::ranges::any_of(world->questStages, [&](const Protocol::QuestStage& s) { return s.quest != aside.quest; })) {
						return std::nullopt;
					}
					aside.stages.insert(aside.stages.end(), world->questStages.begin(), world->questStages.end());
					break;
				}
				snapshot.deadActors.insert(snapshot.deadActors.end(), world->deadActors.begin(), world->deadActors.end());
				snapshot.containerChanges.insert(snapshot.containerChanges.end(), world->containerChanges.begin(), world->containerChanges.end());
				// Kept in step with pickedUp: a packet naming no pickers adds as many not known.
				snapshot.pickers.resize(snapshot.pickedUp.size(), 0);
				snapshot.pickedUp.insert(snapshot.pickedUp.end(), world->pickedUp.begin(), world->pickedUp.end());
				snapshot.pickers.insert(snapshot.pickers.end(), world->pickers.begin(), world->pickers.end());
				snapshot.pickers.resize(snapshot.pickedUp.size(), 0);
				snapshot.refStates.insert(snapshot.refStates.end(), world->refStates.begin(), world->refStates.end());
				snapshot.questStages.insert(snapshot.questStages.end(), world->questStages.begin(), world->questStages.end());
				break;
			}
			case Protocol::MessageType::kWorldTime: {
				const auto time = Protocol::DecodeKeptWorldTime(packet);
				if (!time) {
					return std::nullopt;
				}
				snapshot.worldTime = *time;
				break;
			}
			case Protocol::MessageType::kMarkersFound: {
				const auto markers = Protocol::DecodeMarkers(packet);
				if (!markers) {
					return std::nullopt;
				}
				for (const auto& marker : markers->markers) {
					snapshot.markers.emplace_back(marker.refId, marker.flags);
				}
				break;
			}
			case Protocol::MessageType::kWorkshopItems: {
				const auto items = HasWorkshopCharacters(version) ? Protocol::DecodeKeptWorkshopItems(packet) :
				                   HasWires(version)              ? Protocol::DecodeWorkshopItems(packet) :
				                                                    Protocol::DecodeWorkshopItemsBeforeWires(packet);
				if (!items) {
					return std::nullopt;
				}
				snapshot.workshopItems.insert(snapshot.workshopItems.end(), items->begin(), items->end());
				break;
			}
			case Protocol::MessageType::kDropList: {
				const auto list = !HasDrops(version)    ? std::nullopt :
				                  HasTrades(version)     ? Protocol::DecodeDropListWithReceivers(packet) :
				                  HasCharacters(version) ? Protocol::DecodeDropListWithCharacters(packet) :
				                  HasHolders(version)    ? Protocol::DecodeDropList(packet) :
				                                           Protocol::DecodeDropListBeforeHolders(packet);
				if (!list || (!HasBuiltGifts(version) && std::ranges::any_of(list->drops, [](const Protocol::DroppedItem& a_drop) { return a_drop.holderBuilder != 0; }))) {
					return std::nullopt;  // (a gift in a built container in a file before 48 is a damaged file's)
				}
				snapshot.drops.insert(snapshot.drops.end(), list->drops.begin(), list->drops.end());
				break;
			}
			case Protocol::MessageType::kTraps: {
				const auto list = HasTraps(version) ? Protocol::DecodeTrapStates(packet) : std::nullopt;
				if (!list || list->live) {
					return std::nullopt;
				}
				snapshot.traps.insert(snapshot.traps.end(), list->traps.begin(), list->traps.end());
				break;
			}
			case Protocol::MessageType::kDestructions: {
				const auto list = HasDestructions(version) ? Protocol::DecodeDestructions(packet) : std::nullopt;
				if (!list || list->playerId != 0) {
					return std::nullopt;
				}
				for (auto entry : list->entries) {
					entry.explode = false;  // a wreck from the file never goes off again
					snapshot.destructions.push_back(entry);
				}
				break;
			}
			case Protocol::MessageType::kObjectRested: {
				const auto place = HasObjectPlaces(version) ? Protocol::DecodeObjectRest(packet) : std::nullopt;
				if (!place || place->playerId != 0 || place->kind != Protocol::ObjectRestKind::kRest) {
					return std::nullopt;
				}
				snapshot.objectPlaces.push_back(*place);
				break;
			}
			case Protocol::MessageType::kStorageOwners: {
				const auto owners = HasStorageOwners(version) ? Protocol::DecodeStorageOwners(packet) : std::nullopt;
				if (!owners) {
					return std::nullopt;
				}
				if (!HasStorageReleased(version) && std::ranges::any_of(owners->entries, [](const Protocol::StorageOwner& a_owner) { return a_owner.ownerId == 0; })) {
					return std::nullopt;  // one given back, in a layout that holds none
				}
				snapshot.storageOwners.insert(snapshot.storageOwners.end(), owners->entries.begin(), owners->entries.end());
				break;
			}
			case Protocol::MessageType::kStorageReversals: {
				const auto reversals = HasStorageOwners(version) ? Protocol::DecodeStorageReversals(packet) : std::nullopt;
				if (!reversals) {
					return std::nullopt;
				}
				snapshot.storageReversals.insert(snapshot.storageReversals.end(), reversals->entries.begin(), reversals->entries.end());
				break;
			}
			case Protocol::MessageType::kPileMarks: {
				const auto marks = HasPile(version) ? Protocol::DecodePileMarks(packet) : std::nullopt;
				if (!marks) {
					return std::nullopt;
				}
				snapshot.pileMarks.insert(snapshot.pileMarks.end(), marks->entries.begin(), marks->entries.end());
				break;
			}
			case Protocol::MessageType::kPileBook: {
				auto entry = HasPile(version) ? Protocol::DecodePileEntry(packet) : std::nullopt;
				if (!entry) {
					return std::nullopt;
				}
				snapshot.pile.push_back(std::move(*entry));
				break;
			}
			case Protocol::MessageType::kPileRecords: {
				const auto records = HasPile(version) ? Protocol::DecodePileRecords(packet) : std::nullopt;
				if (!records) {
					return std::nullopt;
				}
				ended = records->empty();
				snapshot.pileRecords.insert(snapshot.pileRecords.end(), records->begin(), records->end());
				break;
			}
			case Protocol::MessageType::kGearTable: {
				auto numbers = HasGear(version) ? Protocol::DecodeGearNumbers(packet) : std::nullopt;
				if (!numbers) {
					return std::nullopt;
				}
				for (auto& [number, entry] : numbers->entries) {
					if (number - GearTable::FIRST != snapshot.gear.size()) {
						return std::nullopt;  // one is missing: every later number would be another gun
					}
					snapshot.gear.push_back(std::move(entry));
				}
				break;
			}
			case Protocol::MessageType::kNpcIdentity: {
				auto identity = HasRolls(version) ? Protocol::DecodeNpcIdentity(packet) : std::nullopt;
				if (!identity || Protocol::IsSpawnRef(identity->refId) || snapshot.npcIdentities.size() >= Protocol::MAX_SESSION_ROLLS) {
					return std::nullopt;
				}
				snapshot.npcIdentities.push_back(std::move(*identity));
				break;
			}
			case Protocol::MessageType::kSessionWorld: {
				const auto world = HasRolls(version) ? Protocol::DecodeSessionWorld(packet) : std::nullopt;
				if (!world) {
					return std::nullopt;
				}
				snapshot.npcLevel = world->level;
				snapshot.legendaryMult = world->legendaryMult;
				break;
			}
			case Protocol::MessageType::kRollLives: {
				const auto lives = HasRolls(version) ? Protocol::DecodeRollLives(packet) : std::nullopt;
				if (!lives || snapshot.rollLives.size() + lives->size() > Protocol::MAX_SESSION_ROLLS) {
					return std::nullopt;
				}
				snapshot.rollLives.insert(snapshot.rollLives.end(), lives->begin(), lives->end());
				break;
			}
			case Protocol::MessageType::kWorkshopRequest: {
				if (!HasWaiting(version)) {
					return std::nullopt;
				}
				if (const auto waiting = Protocol::DecodeKeptWaiting(packet)) {
					snapshot.waiting.push_back(*waiting);
				} else {
					++snapshot.waitingUnread;
				}
				break;
			}
			case Protocol::MessageType::kWaitingPieces: {
				if (!HasWaiting(version)) {
					return std::nullopt;
				}
				if (const auto owed = Protocol::DecodeKeptOwed(packet)) {
					snapshot.waitingOwed.push_back(*owed);
				} else {
					++snapshot.waitingUnread;
				}
				break;
			}
			case Protocol::MessageType::kBuiltContents: {
				auto contents = HasBuiltContents(version) ? Protocol::DecodeBuiltContents(packet) : std::nullopt;
				if (!contents) {
					return std::nullopt;
				}
				snapshot.builtContents.push_back(std::move(*contents));
				break;
			}
			case Protocol::MessageType::kStoryPicks: {
				auto picks = HasStoryPicks(version) ? Protocol::DecodeStoryPicks(packet) : std::nullopt;
				if (!picks || picks->fills.empty()) {
					return std::nullopt;
				}
				if (!snapshot.storyAside.empty()) {
					auto& aside = snapshot.storyAside.back();
					if (picks->quest != aside.quest || !aside.picks.fills.empty()) {
						return std::nullopt;
					}
					aside.picks = std::move(*picks);
					break;
				}
				if (snapshot.storyPicks.size() >= Protocol::MAX_STORY_KEPT) {
					return std::nullopt;
				}
				snapshot.storyPicks.push_back(std::move(*picks));
				break;
			}
			case Protocol::MessageType::kStoryPlan: {
				const auto quest = HasStoryPicks(version) ? Protocol::DecodeStoryQuest(packet) : std::nullopt;
				if (!quest || quest->IsEnd()) {
					return std::nullopt;
				}
				if (quest->plan == ASIDE_PLAN) {
					if (snapshot.storyAside.size() >= Protocol::MAX_STORY_ASIDE) {
						return std::nullopt;
					}
					snapshot.storyAside.push_back({ quest->quest, quest->fingerprint, {}, {} });
					break;
				}
				if (!snapshot.storyAside.empty() || snapshot.storyPrints.size() >= Protocol::MAX_STORY_KEPT) {
					return std::nullopt;
				}
				snapshot.storyPrints.emplace_back(quest->quest, quest->fingerprint);
				break;
			}
			case Protocol::MessageType::kQuestAliasDeaths: {
				const auto list = HasQuestAliasDeaths(version) ? Protocol::DecodeQuestAliasDeaths(packet) : std::nullopt;
				if (!list || snapshot.questAliasDeaths.size() + list->aliases.size() > Protocol::MAX_QUEST_ALIAS_DEATHS) {
					return std::nullopt;
				}
				snapshot.questAliasDeaths.insert(snapshot.questAliasDeaths.end(), list->aliases.begin(), list->aliases.end());
				break;
			}
			default:
				return std::nullopt;
			}
		}
		if ((HasPile(version) && !ended) || !PileHolds(snapshot) || !GearHolds(snapshot)) {
			return std::nullopt;
		}
		LeaveOutRawGear(snapshot);
		if (Legacy(version)) {
			snapshot.healable = snapshot.deadActors;  // saved by a build that took an essential NPC going down for dead
		}
		if (std::ranges::none_of(snapshot.pickers, [](std::uint32_t a_id) { return a_id != 0; })) {
			snapshot.pickers.clear();  // none known
		}
		return snapshot;
	}

	// Beside the file: the version before the last save, and a file that couldn't be read, set aside.
	[[nodiscard]] inline std::filesystem::path BackupOf(const std::filesystem::path& a_path) { return a_path.string() + ".bak"; }
	[[nodiscard]] inline std::filesystem::path SetAsideOf(const std::filesystem::path& a_path) { return a_path.string() + ".corrupt"; }
	// The session as it was before the first stash went into the pile, kept by Save as the file moves on to layout 61. Read by
	// nobody: to go back to it by hand is to lose what friends had put in by then, unless they load saves from before it too.
	[[nodiscard]] inline std::filesystem::path BeforePileOf(const std::filesystem::path& a_path) { return a_path.string() + ".before-pile"; }
	// ... and as it was before anything of layout 62 was in it, kept the same way as the file moves on to that.
	[[nodiscard]] inline std::filesystem::path BeforeGearOf(const std::filesystem::path& a_path) { return a_path.string() + ".before-gear"; }

	// The layout a file says it has; 0 for one that isn't a session file.
	[[nodiscard]] inline std::uint16_t LayoutOf(const std::filesystem::path& a_path)
	{
		std::ifstream in{ a_path, std::ios::binary };
		std::uint32_t magic = 0;
		std::uint16_t layout = 0;
		in.read(reinterpret_cast<char*>(&magic), sizeof(magic));
		in.read(reinterpret_cast<char*>(&layout), sizeof(layout));
		return in && magic == MAGIC ? layout : std::uint16_t{ 0 };
	}

	// Moves another session's file at a_path out of the way, with its backup and the temporary file of a save cut short, so that
	// this session's saves replace none of it: to the first name of ".earlier", ".earlier2"... that is free. Renamed back, the
	// earlier session is carried on. False if one of them couldn't be moved: nothing may be saved at a_path yet.
	[[nodiscard]] inline bool SetEarlierAside(const std::filesystem::path& a_path, const std::function<void(const std::string&)>& a_log)
	{
		// The file itself last: while it stands the rest is still to be moved.
		constexpr std::array PARTS{ ".bak", ".tmp", "" };
		const auto           part = [](const std::filesystem::path& a_file, const char* a_part) { return std::filesystem::path{ a_file.string() + a_part }; };
		std::error_code      error;
		const auto           any = [&](const std::filesystem::path& a_file) {
			return std::ranges::any_of(PARTS, [&](const char* a_part) { return std::filesystem::exists(part(a_file, a_part), error); });
		};
		if (!any(a_path)) {
			return true;
		}
		std::filesystem::path aside = a_path.string() + ".earlier";
		for (int number = 2; any(aside); ++number) {
			aside = std::format("{}.earlier{}", a_path.string(), number);
		}
		for (const auto* name : PARTS) {
			if (const auto from = part(a_path, name); std::filesystem::exists(from, error)) {
				std::filesystem::rename(from, part(aside, name), error);
				if (error) {
					return false;
				}
			}
		}
		a_log(std::format("the session kept in {} before is now {}", a_path.filename().string(), aside.filename().string()));
		return true;
	}

	inline std::optional<Snapshot> Load(const std::filesystem::path& a_path)
	{
		std::error_code error;
		if (!std::filesystem::is_regular_file(a_path, error)) {  // a folder in its place opens on Linux, and reading it throws
			return std::nullopt;
		}
		std::ifstream in{ a_path, std::ios::binary };
		if (!in) {
			return std::nullopt;
		}
		std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
		return Decode(bytes);
	}

	// Written to a temporary file first, so a crash mid-write leaves the old save intact; the old save
	// then becomes the backup (a crash between the two renames leaves the backup, which Recover reads).
	// A write that fails or comes out short (a full disk) changes nothing, and is false. The file being
	// replaced becomes the backup only when it reads back whole: a damaged one (Recover couldn't set it
	// aside, or something cut it short since) must not push the good backup out.
	// The first save with a pile (layout 61) over a session without one is the exception: an older build refuses the new file
	// and would carry on from the backup, from before the stashes went in, with every friend's things gone from the session. So
	// the backup is the new file too, and what it replaces is kept as BeforePileOf. a_log is told. The backup comes first: at no
	// moment does an older build find the session half moved on (it finds all of the old one, or nothing it reads).
	// The first save as layout 62 over an older one is the same, with BeforeGearOf (also where that one had no pile yet).
	inline bool Save(const std::filesystem::path& a_path, const Snapshot& a_snapshot, const std::function<void(const std::string&)>& a_log = {})
	{
		const auto                  bytes = Encode(a_snapshot);
		const std::filesystem::path temp = a_path.string() + ".tmp";
		std::error_code             error;
		const auto                  discard = [&] {
			if (std::filesystem::is_regular_file(temp, error)) {
				std::filesystem::remove(temp, error);
			}
			return false;
		};
		{
			std::ofstream out{ temp, std::ios::binary | std::ios::trunc };
			if (!out) {
				// Not opened, so not touched: a whole temporary file an earlier try left (the new save, when the rename
				// onto the session file failed) is still what Recover reads, and a program holding it is no reason to delete it.
				return false;
			}
			out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
			out.close();  // the last bytes are written here: a full disk shows now
			if (out.fail()) {
				return discard();
			}
		}
		if (const auto size = std::filesystem::file_size(temp, error); error || size != bytes.size()) {
			return discard();
		}
		const bool gear = a_snapshot.HasGear();
		const auto before = gear ? BeforeGearOf(a_path) : BeforePileOf(a_path);
		const auto older = [&](const std::filesystem::path& a_file) { const auto layout = LayoutOf(a_file); return layout != 0 && layout < (gear ? GEAR : PILE); };
		if ((gear || a_snapshot.HasPile()) && (older(a_path) || older(BackupOf(a_path)))) {
			const std::filesystem::path copy = BackupOf(a_path).string() + ".tmp";
			std::filesystem::copy_file(temp, copy, std::filesystem::copy_options::overwrite_existing, error);
			// (An older session with no file left but its backup: that is what is kept.)
			const bool only = !error && !older(a_path);
			if (only) {
				std::filesystem::rename(BackupOf(a_path), before, error);
			}
			if (!error) {
				std::filesystem::rename(copy, BackupOf(a_path), error);
			}
			if (!error && !only) {
				std::filesystem::rename(a_path, before, error);
			}
			if (error) {
				return false;  // the session stays as it was saved last, whole, and the next save tries again
			}
			if (a_log) {
				a_log(gear ? std::format("{} now holds more of the host's shared storage (weapons and armor, or who may use it), which an older version of the mod can't read; the session from before that is kept as {}",
								 a_path.filename().string(), before.filename().string()) :
							 std::format("{} now holds friends' shares of the host's storage, which an older version of the mod can't read; the session from before their stashes went in is kept as {}",
								 a_path.filename().string(), before.filename().string()));
			}
		} else if (Load(a_path)) {
			std::filesystem::rename(a_path, BackupOf(a_path), error);  // no backup is no reason not to save
		}
		std::filesystem::rename(temp, a_path, error);  // (on failure the whole .tmp stays: Recover reads it)
		return !error;
	}

	// The host's server at start: the session in a_path, or else what Save left of it. A file that is there
	// but can't be read (damaged, or a newer version's) is renamed aside first, so the next save neither
	// writes over it nor turns it into the backup, and the backup is read instead. With no file, only the
	// state a crash between Save's two renames leaves (the new file still temporary, the old one the backup)
	// is read: a player who deleted the file to start over starts over. Says what it did through a_log.
	inline std::optional<Snapshot> Recover(const std::filesystem::path& a_path, const std::function<void(const std::string&)>& a_log)
	{
		std::error_code error;
		const auto      backup = BackupOf(a_path);
		const auto      fromBackup = [&]() -> std::optional<Snapshot> {
			auto snapshot = Load(backup);
			if (snapshot) {
				a_log(std::format("carrying on from the backup, {} (the last few seconds before it may be missing)", backup.filename().string()));
			}
			return snapshot;
		};
		if (std::filesystem::is_regular_file(a_path, error)) {
			// One another program holds for a moment (an antivirus or a sync tool) isn't damaged: it gets a second to let go.
			for (int attempt = 0; attempt < 10 && !std::ifstream{ a_path, std::ios::binary }; ++attempt) {
				std::this_thread::sleep_for(std::chrono::milliseconds(100));
			}
			if (auto snapshot = Load(a_path)) {
				return snapshot;
			}
			const auto aside = SetAsideOf(a_path);
			std::filesystem::rename(a_path, aside, error);
			a_log(error ? std::format("{} can't be read, nor renamed: {}", a_path.filename().string(), error.message()) :
			              std::format("{} can't be read; it is kept as {}", a_path.filename().string(), aside.filename().string()));
			return fromBackup();
		}
		const std::filesystem::path temp = a_path.string() + ".tmp";
		if (!std::filesystem::exists(temp, error) || !std::filesystem::exists(backup, error)) {
			return std::nullopt;
		}
		if (auto snapshot = Load(temp)) {  // written whole (Decode refuses a part), then the game stopped
			a_log(std::format("carrying on from {}, written just before the game stopped", temp.filename().string()));
			return snapshot;
		}
		return fromBackup();
	}
}
