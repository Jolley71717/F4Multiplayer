#pragma once

#include "Server.h"

// What every part of the server's thread uses (ServerRun.h): its limits, its clock, and what it keeps of one player.

#include "AddressAllowList.h"
#include "BanList.h"
#include "DropStore.h"
#include "ModVersions.h"
#include "EnetTransport.h"
#include "FormIds.h"
#include "GameCheck.h"
#include "IdentityBinding.h"
#include "FormTranslate.h"
#include "JoinGuard.h"
#include "JoinProof.h"
#include "WelcomeGate.h"
#include "FarNpcs.h"
#include "NpcHealths.h"
#include "TakeoverWord.h"
#include "Name.h"
#include "AttackBook.h"
#include "BenchNumbersBook.h"
#include "BuiltStock.h"
#include "ChatRules.h"
#include "ClockPace.h"
#include "CompanionBook.h"
#include "TimeScaleBook.h"
#include "RadiantRuns.h"
#include "RadioBook.h"
#include "ReportBook.h"
#include "TogetherBook.h"
#include "GearTable.h"
#include "GroupBook.h"
#include "RewardBook.h"
#include "WaitingBuilds.h"
#include "WorkshopPace.h"
#include "ObjectMovers.h"
#include "Protocol.h"
#include "Redact.h"
#include "SaveRetry.h"
#include "SessionFile.h"
#include "SessionBuilds.h"
#include "NpcNames.h"
#include "NpcSeats.h"
#include "SessionLevel.h"
#include "ClearedJunk.h"
#include "RaidBook.h"
#include "RaidGoals.h"
#include "SettlementRunners.h"
#include "SettlerJobs.h"
#include "AliasPieces.h"
#include "SettlerRoster.h"
#include "TakenPieces.h"
#include "StageAuthority.h"
#include "StoryBook.h"
#include "StoryChoices.h"
#include "StorageAccess.h"
#include "StorageBook.h"
#include "StoragePile.h"
#include "TokenBucket.h"
#include "VersionCheck.h"
#include "WorkshopStore.h"
#include "XpBook.h"
#include "game/PartGuard.h"
#include "game/QuestAliasDeaths.h"
#include "game/SettlerSpawns.h"
#include "game/SpawnPlaces.h"
#include "game/SettlerTransfers.h"
#include "game/SharedRoll.h"
#include "net/PlayerHitRules.h"

#include <array>
#include <charconv>
#include <chrono>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ServerParts
{
	// The server's clock is the machine's steady clock plus however far a test has moved it (Server::AdvanceClock). A test
	// waiting out a cooldown moves the clock past it, so it needs no sleep that a busy PC could make too short for the time
	// it means; one that must act inside a window can hold the clock (Server::HoldClock), so a busy PC can't make it late.
	// Only the server thread reads it.
	constinit inline thread_local const Server::ClockControl* t_clock = nullptr;

	struct Clock
	{
		using rep = std::chrono::steady_clock::rep;
		using period = std::chrono::steady_clock::period;
		using duration = std::chrono::steady_clock::duration;
		using time_point = std::chrono::steady_clock::time_point;
		static constexpr bool is_steady = true;

		static time_point now()
		{
			if (!t_clock) {
				return std::chrono::steady_clock::now();
			}
			const auto held = t_clock->held.load(std::memory_order_relaxed);
			const auto base = held != 0 ? time_point{ std::chrono::duration_cast<duration>(std::chrono::nanoseconds{ held }) } : std::chrono::steady_clock::now();
			return base + std::chrono::duration_cast<duration>(std::chrono::nanoseconds{ t_clock->skew.load(std::memory_order_relaxed) });
		}
	};

	inline constexpr auto LOAD_LIMIT = std::chrono::seconds(60);  // a load no state ended is over then, as the games have it (LoadingNotice::LIMIT)
	inline constexpr auto TICK_INTERVAL = std::chrono::milliseconds(16);  // ~60 Hz relay of new player states
	inline constexpr int  MAX_STATES_PER_SECOND = 60;                     // player states (sent at 30 Hz)
	inline constexpr int  MAX_ACTOR_BATCHES_PER_SECOND = 120;             // NPC state batches (20 Hz, one per 64 NPCs)
	// "Take all" from a big container reports one event per item type.
	inline constexpr int  MAX_EVENTS_PER_SECOND = 500;
	inline constexpr int  OVER_BUDGET_ANSWERS = 50;  // damage reports over the budget still answered as such, a second (handleHealth)
	// Shots only animate other players' stand-ins, so excess ones are simply dropped.
	inline constexpr int  MAX_SHOTS_PER_SECOND = 60;
	// A player's name changes at most this often (a game looks at its name once a second; see flushRename).
	inline constexpr auto RENAME_INTERVAL = std::chrono::milliseconds(500);
	// A game says what its world holds of the items given (kDropRecord) after its welcome and each load; one sooner than
	// this after the last waits (the latest kept) for the tick.
	inline constexpr auto DROP_RECORD_INTERVAL = std::chrono::milliseconds(250);
	// Pieces a player reports before their record says whose world it is, noted to be tagged with it (Player::untagged).
	inline constexpr std::size_t MAX_UNTAGGED = 4096;
	// What lies in the session (kDropList, up to ~385 KB) answers the first record after a welcome, and a later one only
	// this long after the last list: a game that loads a save already knows what lies there (each change is told to every
	// game), so a game sending records over and over isn't sent the whole list each time.
	inline constexpr auto DROP_LIST_INTERVAL = std::chrono::seconds(10);
	// The session's load order goes to a player who asks (kRequestLoadOrder) at most this often: it is up to 150 KB.
	inline constexpr auto LOAD_ORDER_INTERVAL = std::chrono::seconds(5);
	inline constexpr int  MAX_VOICE_BYTES_PER_SECOND = 16000;  // Steam voice needs about 2 KB/s
	// A world state is big (up to a megabyte), so asking for it again (hello again, a loaded save)
	// has its own small budget: the outgoing queue would otherwise grow without limit.
	// World states a player may ask for: a bucket of three (a join, a reload and one more right after),
	// refilled one every Options::worldStateRefill (ten seconds). It used to be four a second, every second:
	// a client asking without pause could have the host send its whole session, up to a couple of
	// megabytes, four times a second. Past the bucket the world state is owed, not refused: it goes when
	// the bucket refills.
	inline constexpr double WORLD_STATE_BUCKET = 3.0;
	// What a client is believed about. These bound what one player (or one player's broken game) can do
	// to everyone else's world: see docs/AUDIT-LIFETIME.md, network trust.
	inline constexpr float MAX_HIT_DAMAGE = 500.0f;                 // a mini nuke is about 400
	inline constexpr float MAX_HIT_DAMAGE_PER_SECOND = 1500.0f;     // per reporter, across all victims
	// An explosion is passed on from near where its reporter (or another player) is, within their budget, and nothing
	// else: no window after a shot or a throw. The game that runs an NPC it reaches deals its blow there, and its reporter gave that blow back on
	// its own copy (docs/DESIGN.md, "Who sets off an explosion"): one dropped here was a blow dealt nowhere. Each game judges
	// its reports by stricter numbers before it sends them (RemoteEdits::ReportGate), so none it sends is dropped.
	inline constexpr float EXPLOSION_RANGE = Protocol::REPORTED_EXPLOSION_RANGE;  // from the reporter's last position, or another player's
	// A trap is reported by a game that has it loaded: it lies within the loaded cells around the reporter (a mine can be
	// shot from the far side of them), never across the map.
	inline constexpr float TRAP_RANGE = 16000.0f;
	// Taking or disarming a trap is done standing at it: the reporter is within this of it (their last state comes 20 times
	// a second), or a report is a way to take away every mine around them.
	inline constexpr float TRAP_REACH = 1024.0f;
	// A frame lent out is given back where its borrower got out of it: within this of their last state (they step out
	// beside it), or it is moved there instead, never across the map.
	inline constexpr float RETURN_REACH = 1024.0f;
	// A destructible object is reported by a game that has it loaded, as a trap is: within the loaded cells around the
	// reporter (a car can be shot from the far side of them), never across the map.
	inline constexpr float DESTRUCTION_RANGE = 16000.0f;
	// An item is dropped where its dropper stands (it settles for up to five seconds first, and may fall or roll), and a gift
	// put in a container they have open: kept only within this of where they are, or were as they last changed place within
	// LEFT_GRACE (through a door as it settled). Never across the map.
	inline constexpr float DROP_REACH = 16384.0f;
	// A move this far between two of a player's states is a change of place (a fast travel, a load), as a door to another
	// space is: the place they left is kept, and a report made there is still near them for LEFT_GRACE.
	inline constexpr float LEFT_JUMP = 4096.0f;
	inline constexpr auto  LEFT_GRACE = std::chrono::seconds(30);
	// A game sees, hits and kills only what it has loaded around its player: past the farthest that reaches (uGridsToLoad
	// raised to 7 included, and a long shot), another player's game reports no hit on a stand-in (PlayerHits::HIT_REACH in
	// the receiving game) and no death of an NPC (handleDeath). The host's own game is the session's world: its deaths
	// are not judged so.
	inline constexpr float HIT_REACH = 32768.0f;
	inline constexpr float DEATH_REACH = 32768.0f;
	// A kill move is played standing at the victim: believed with the reporter within this of where another game that ran
	// the victim last had it (that game's states lag, and the reporter's own may have just gone through a door).
	inline constexpr float KILL_MOVE_REACH = 4096.0f;
	// A friend helps a downed player up from beside them (DownRules::HELP_RANGE, 300 units, in the helper's game): believed
	// from within this of the downed player, with room for their positions reaching the server late (DownRules::HELP_UP_REACH).
	inline constexpr float HELP_UP_REACH = 2048.0f;
	// A player gives a friend an item from beside them: the game's activate reach is far shorter, so the same room for late
	// positions does.
	inline constexpr float TRADE_REACH = HELP_UP_REACH;
	// Where the game that runs an NPC last had it (its kActorStates), for a death reported with no place: kept for at most
	// this many NPCs, those nobody runs any longer making room first.
	inline constexpr std::size_t MAX_NPC_SPOTS = 8192;
	// A game offers to run, fights and talks to only NPCs it has loaded around its player: a claim on one (handleClaims) is
	// granted only with the claimer within this of where another game that runs it, or ran it lately, has it (the same
	// reach as a death's: a loaded area of uGridsToLoad 7 with room for both games' lag).
	inline constexpr float CLAIM_REACH = 32768.0f;
	// How long the spot a game last sent of an NPC still judges claims once that game no longer runs it (it unloaded the
	// NPC there, or left): a game near it takes it over in that time, and an NPC that walks on unloaded (a caravan) is
	// claimed wherever it is after it.
	inline constexpr auto CLAIM_SPOT_FRESH = std::chrono::seconds(60);
	// A runner's status naming the NPC its player talks to keeps others' takeovers of it off (handleClaims) only while it is
	// this fresh: a game sends one at least every 2 s while it runs (the clients' TalkOwner::STALE is the same).
	inline constexpr auto TALK_STATUS_STALE = std::chrono::seconds(8);
	// A destructible stage's own explosion goes with it, a burst and then this many a second per player: far past what any
	// fight sets off (a street of cars going up), a bound on a broken or modified game setting every car near the others
	// off at once. Past it the stage is still relayed, with no explosion (docs/DESIGN.md, known limits).
	inline constexpr double STAGE_EXPLOSIONS_PER_SECOND = 64.0;
	// Explosions one player may report: a few grenades at once, then four a second. All joiners' together have room for
	// every seat's at once (joinersExplosions): what the others spend can't be told from the reporter's game (ReportGate).
	inline constexpr double EXPLOSION_BURST = Protocol::REPORTED_EXPLOSION_BURST;
	inline constexpr double EXPLOSIONS_PER_SECOND = Protocol::REPORTED_EXPLOSIONS_PER_SECOND;
	// Deaths one player may report: a settlement defence or a ghoul pack at once, then two a second. A death
	// is shared and saved with the session; a client making them up could otherwise empty the map.
	inline constexpr double DEATH_BURST = 60.0;
	inline constexpr double DEATHS_PER_SECOND = 2.0;
	// Quest aliases one player's game may add to the session's list of the dead by a death it never shared
	// (kReportQuestAliasDeath), this run: a quarter of the list, so no one game pushes the others' off it.
	inline constexpr std::size_t MAX_ALIAS_DEATHS_PER_PLAYER = Protocol::MAX_QUEST_ALIAS_DEATHS / 4;
	// New quest stages one joiner's game may add to the session (one the session has already costs nothing): what a game
	// holds back while it isn't welcomed and sends at once when it is (LinkOutbox::Outbox::MAX_UNSENT, 1024), then two a
	// second, far past what play sets (a quest's script sets a few at a time). The host's own game has none: its story is
	// the session's, all of it reported as its server welcomes it. A stage is kept for the session and set in every game
	// that shares its quest, so the budget keeps a joiner's pace of new stages to play's own.
	inline constexpr double QUEST_STAGE_BURST = 1024.0;
	inline constexpr double QUEST_STAGES_PER_SECOND = 2.0;
	// Map markers one joiner's game may add to the session (a place new to it, or a flag new to a place it has; one the
	// session has costs nothing). A game reports only what changes in its own world while it plays (MapShare polls every
	// 2 s, from what its save had as it came in), so play's pace is a place now and then: a quest that puts a few on the
	// map at once, a flight that passes several. Past it a joiner's reports are not passed on: a broken or modified game
	// can't put every place on everyone's map. The host's own game has none, as for quest stages.
	inline constexpr double MARKER_BURST = 64.0;
	inline constexpr double MARKERS_PER_SECOND = 0.25;
	// Moves of a quest mod's scenes and lines (handleStoryMove), begun and landed each: no mission has more than a few in a minute.
	inline constexpr double STORY_MOVE_BURST = 12;
	inline constexpr double STORY_MOVES_PER_SECOND = 0.2;
	inline constexpr float  STORY_LANDING = 2048.0f;  // how far the one who landed may be from it: they stood there two seconds, and may walk on
	// All joiners together, on top of each one's own: a client that leaves and comes back as someone new
	// starts a new budget of its own, but not of this one.
	inline constexpr double JOINERS_SHARE = 2.0;
	inline constexpr std::size_t MAX_COMPANIONS_PER_PLAYER = 4;
	// A quest completed (kReportQuestDone, a HUD line in every other game): one player's game says a few at once (a quest
	// line's end completes more than one), then one every 20 s; the same quest again from them within
	// QUEST_DONE_AGAIN is a repeat. At most MAX_QUEST_DONES_KEPT quests remembered per player.
	inline constexpr double      QUEST_DONE_BURST = 8.0;
	inline constexpr double      QUEST_DONES_PER_SECOND = 1.0 / 20.0;
	inline constexpr auto        QUEST_DONE_AGAIN = std::chrono::minutes(2);
	inline constexpr std::size_t MAX_QUEST_DONES_KEPT = 256;
	// A choice at a quest's terminal (kReportTerminalChoice): a player's clicks at a terminal, a few at once, then one every
	// two seconds. A row set once (TerminalValues::once) is taken once while the last one is fresh (TERMINAL_CHOICE_LIFE).
	inline constexpr double      TERMINAL_CHOICE_BURST = 6.0;
	inline constexpr double      TERMINAL_CHOICES_PER_SECOND = 0.5;
	// The name a player gave an NPC (kReportNpcName): a game says at most one a second (NpcSync), after a load all of its
	// player's named robots in a row.
	inline constexpr double      NPC_NAME_BURST = 20.0;
	inline constexpr double      NPC_NAMES_PER_SECOND = 1.0;
	// Hello identities remembered per server run; a client can make up new ones, so there's a cap.
	inline constexpr std::size_t MAX_IDENTITIES = 1024;
	// Budgets remembered per server run (see Budget). Past this, the one unused longest goes; never one
	// a connection still uses.
	inline constexpr std::size_t MAX_BUDGET_KEYS = 1024;
	inline constexpr std::size_t MAX_WORKSHOP_ITEMS = 20000;  // built objects remembered for joiners (a big settlement is a few thousand)
	inline constexpr std::size_t MAX_WORLD_SCRAPS = 20000;    // pieces of the world scrapped, remembered apart from what's built
	// Connections that haven't said Hello by then are dropped (they hold a slot).
	inline constexpr auto HELLO_TIMEOUT = std::chrono::seconds(5);
	// The source (ServerTransport::Source) every connection from this machine but the host's own game is given at its hello:
	// one that a tunnel or port relay on this machine forwards from somewhere else (its real address unknown), or another
	// game or bot here. A joiner by address like any other, so the password challenge, the wrong-password waits, the host's
	// approval and a ban by address hold for all of them together. Never 0 (that is no source), and no salted address's
	// value in practice.
	inline constexpr std::uint64_t LOOPBACK_SOURCE = 0x4C4F4F504241434Bull;
	// New plugins one joiner other than the host's own game may add to a session's plugin table that has some already
	// (FormIds::Extend): a friend's own mods fit, made-up names can't use up the places later joiners need.
	inline constexpr std::size_t MAX_PLUGINS_ADDED = 64;
	// How long a joiner by address waits for the host to let them in.
	inline constexpr auto APPROVAL_TIMEOUT = std::chrono::seconds(60);
	// A player who hits or talks to an NPC another player runs takes it over, at most every Options::takeoverCooldown.
	inline constexpr std::size_t MAX_FIGHTING = 256;  // NPCs one player is remembered fighting (a big fight is a dozen)
	// A player's game that has an NPC alive which the session has dead (it hit it, offered to run it, or it hit their
	// stand-in) is told its death again (Options::remindDeadEvery): at most this many NPCs are remembered for one player.
	inline constexpr std::size_t MAX_REMINDED = 256;
	inline constexpr auto DROPPED_DEATH_LOG_INTERVAL = std::chrono::seconds(10);
	// A flooder's budget refills and runs out again twice a second: the log says so at most this often.
	inline constexpr auto BUDGET_LOG_INTERVAL = std::chrono::seconds(10);
	// NPCs games made at runtime and share (Protocol::IsSpawnRef): each game's share at once is
	// Protocol::MAX_SPAWNS_PER_PLAYER, the session's SpawnPlaces::LIMITS. A game may share a fight's worth at once, then eight a
	// second (each one is a copy placed in every other game). The host's game's settlers and power armor frames made during play
	// are counted apart, against places of their own (src/game/SpawnPlaces.h), and take tokens of their own: recruits
	// loading as a fight starts never spend the fight's.
	using SpawnPlaces::Group;
	inline TokenBucket SpawnBudget(Group a_group) { return { static_cast<double>(SpawnPlaces::LimitOf(a_group).game), SpawnPlaces::LimitOf(a_group).perSecond }; }
	// Shared storage (StorageBook.h). A friend's moves at storage another game keeps have their own budget, ahead of
	// anything the book is asked or answers: a burst of a Take All and a Store All of the fullest container (each move
	// dropped would be refused, and undone in their game), then the event budget's rate. Its refusals have one of the same
	// size (past it a move gets no answer: their game keeps it on its way, and sends it again as a late move when it next
	// settles, after a load or a rejoin). The contents a view is
	// sent (up to ~8 KB) go a few a second at most; one past that is answered closed. The burst holds a workbench's view
	// with every supply line's a friend's game views with it (SupplyLines::Views::MAX, opened 4 a second) and as many asked
	// afresh after refusals; the session's total holds four players' bursts, so a few friends building at once are never
	// refused while one sending more than its share still is.
	inline constexpr double      STORAGE_MOVE_BURST = static_cast<double>(Protocol::MAX_STORAGE_MOVES_UNANSWERED);
	inline constexpr double      STORAGE_MOVES_PER_SECOND = 500.0;
	// How long after the host's game gave a container back (Protocol::StorageRelease) a move at it by a player who was
	// viewing it then is still refused: one made at the true copy as their menu showed it, on its way as the view closed.
	inline constexpr auto        STORAGE_GIVEN_BACK_FOR = std::chrono::seconds{ 10 };
	inline constexpr double      STORAGE_VIEW_BURST = 48.0;
	inline constexpr double      STORAGE_VIEWS_PER_SECOND = 8.0;
	inline constexpr double      STORAGE_VIEW_TOTAL_BURST = 4 * STORAGE_VIEW_BURST;
	inline constexpr double      STORAGE_VIEWS_TOTAL_PER_SECOND = 4 * STORAGE_VIEWS_PER_SECOND;

	// A connection: which transport, and that transport's peer ID.
	using ConnectionKey = std::uint64_t;

	inline ConnectionKey MakeKey(std::size_t a_transport, PeerId a_peer)
	{
		return (static_cast<std::uint64_t>(a_transport) << 32) | a_peer;
	}

	struct RateWindow
	{
		Clock::time_point start{};
		int               states = 0;
		int               actorStates = 0;
		int               events = 0;
		int               shots = 0;
		int               heartbeats = 0;
		int               voiceBytes = 0;
		int               objectHolds = 0;  // kReportObjectHold (Protocol::HOLDS_PER_SECOND)
		float             hitDamage = 0.0f;

		void Roll(Clock::time_point a_now)
		{
			if (a_now - start >= std::chrono::seconds(1)) {
				start = a_now;
				states = actorStates = events = shots = heartbeats = voiceBytes = objectHolds = 0;
				hitDamage = 0.0f;
			}
		}
	};

	// The session's shared tables a player's game adds to; each player has a share of each.
	enum Table : std::size_t
	{
		kDeaths,
		kPickups,
		kRefStates,
		kQuestStages,
		kContainers,
		kWorkshop,
		kTraps,
		kDestructions,
		kObjectPlaces,
		kTables
	};
	// For log lines: "the session's {} table", "{} sharing".
	inline constexpr std::array<std::string_view, kTables> TABLE_NAMES{ "dead NPC", "picked-up item", "door and lock", "quest stage", "container change", "built object", "world trap", "destroyed object",
		"moved object place" };
	inline constexpr std::array<std::string_view, kTables> SHARING_NAMES{ "kill", "pickup", "door", "quest", "loot", "building", "trap", "destruction", "moved object" };

	// Whose budget: the transport's own name for the peer (a Steam ID, which a client can't choose), else
	// the identity their game says hello with, else the connection itself.
	enum class BudgetKind : std::uint8_t
	{
		kTransport,
		kHello,
		kConnection
	};
	using BudgetKey = std::pair<BudgetKind, std::uint64_t>;

	// What a joiner may still report (the host's own game has no budget). A burst, then a few a second.
	struct RateBudget
	{
		TokenBucket explosions;
		TokenBucket deaths;
		TokenBucket stageExplosions;  // destructible stages' own, relayed with the stage (handleDestruction)
		TokenBucket questStages;      // new quest stages a joiner's game adds to the session (handleQuestStage)
		TokenBucket markers;          // map markers (or their flags) new to the session from a joiner's game (handleMarkers)
		TokenBucket storyMoves;       // moves that take the others along (handleStoryMove)

		RateBudget() :
			RateBudget(1.0)
		{}
		explicit RateBudget(double a_share) :
			explosions(a_share * EXPLOSION_BURST, a_share * EXPLOSIONS_PER_SECOND), deaths(a_share * DEATH_BURST, a_share * DEATHS_PER_SECOND),
			stageExplosions(a_share * STAGE_EXPLOSIONS_PER_SECOND, a_share * STAGE_EXPLOSIONS_PER_SECOND),
			questStages(a_share * QUEST_STAGE_BURST, a_share * QUEST_STAGES_PER_SECOND), markers(a_share * MARKER_BURST, a_share * MARKERS_PER_SECOND),
			storyMoves(a_share * STORY_MOVE_BURST, a_share * STORY_MOVES_PER_SECOND)
		{}
	};

	// What a player may still do, kept apart from the connection so that leaving and coming back
	// (or saying hello again under a made-up identity) doesn't renew it. Kept for the server's run.
	struct Budget
	{
		double            worldStateTokens = WORLD_STATE_BUCKET;
		Clock::time_point worldStateRefill{};
		XpBook::Account   xp;  // shared kill XP: what their kills cover, and its pace (common/XpBook.h)
		Clock::time_point lastFace{};
		Clock::time_point lastLine{};
		bool              floodLogged = false;
		bool              racksLogged = false;  // a list of their racks' weapons that couldn't be read was said
		RateBudget        rates;  // explosions and deaths
		Clock::time_point explosionsLogged{};  // when the log last said the explosion budget ran out
		std::size_t       explosionsDropped = 0;  // dropped since then
		Clock::time_point deathsLogged{};
		std::size_t       deathsDropped = 0;
		std::array<TokenBucket, SpawnPlaces::GROUPS> spawns{ SpawnBudget(Group::kFight), SpawnBudget(Group::kSettler), SpawnBudget(Group::kFrame) };  // shared (the host's own game too)
		TokenBucket       objectRests{ ObjectMovers::REST_BURST, ObjectMovers::RESTS_PER_SECOND };  // objects let go of or come to rest
		TokenBucket       storageMoves{ STORAGE_MOVE_BURST, STORAGE_MOVES_PER_SECOND };      // moves at storage another game keeps
		TokenBucket       storageRefusals{ STORAGE_MOVE_BURST, STORAGE_MOVES_PER_SECOND };   // those answered refused
		TokenBucket       storageViews{ STORAGE_VIEW_BURST, STORAGE_VIEWS_PER_SECOND };     // contents sent to a view
		TokenBucket       questDones{ QUEST_DONE_BURST, QUEST_DONES_PER_SECOND };         // quests completed, told to the others
		std::unordered_map<std::uint32_t, Clock::time_point> questDoneAt;                 // ...each one's last, for repeats
		TokenBucket       terminalChoices{ TERMINAL_CHOICE_BURST, TERMINAL_CHOICES_PER_SECOND };  // choices at quest terminals
		TokenBucket       npcNames{ NPC_NAME_BURST, NPC_NAMES_PER_SECOND };                   // names given to NPCs
		Clock::time_point spawnsLogged{};
		std::size_t       spawnsRefused = 0;
		std::array<std::size_t, kTables> added{};  // entries their games added to each table this run (built objects: those still kept)
		std::array<bool, kTables>        shareLogged{};
		std::size_t       aliasDeathsAdded = 0;  // quest aliases their game added to the list of the dead unshared (MAX_ALIAS_DEATHS_PER_PLAYER)
		std::size_t       markersAdded = 0;  // map markers their game added to the session this run (Protocol::MAX_MARKERS_PER_PLAYER)
		std::unordered_set<std::uint32_t> placedObjects;  // objects whose place their share paid for: the same one again, after the table forgot it, costs nothing (at most the share)
		std::optional<Clock::time_point> reportAskAt;  // when they last asked the others for their logs (ReportBook::ASK_EVERY)
		std::optional<Clock::time_point> reportNoAt;   // when they last said no to one (ReportBook::NO_HOLDS)
		int               connections = 0;  // connections using it (it isn't forgotten while any do)
		Clock::time_point lastSeen{};
	};

	// A friend's workshop request the host's game was sent and hasn't answered: kept, it can wait should the host be away.
	struct AskedLive
	{
		Protocol::WorkshopRequest request;   // as the host's game was asked it, where the friend stood noted
		Protocol::WorkshopRequest original;  // as it came from the friend
		WaitingBuilds::Asker      asker;
		WaitingBuilds::Piece      piece;    // a build's own piece in the friend's world
	};
	inline constexpr std::size_t MAX_ASKED_LIVE = 1024;
	inline constexpr auto        UNDONE_FOR = std::chrono::seconds{ 30 };  // Options::undoneStages
	inline constexpr float       HOST_NEAR = 8192.0f;  // the host this near to where a friend stood has that settlement loaded (two cells; five by five are)

	struct Player
	{
		ConnectionKey              key = 0;
		std::uint32_t              id = 0;
		BudgetKey                  budgetKey{};
		Clock::time_point          connectedAt{};
		std::string                name;
		std::uint32_t              appearance = 0;
		std::vector<std::uint32_t> equipment;
		std::vector<Protocol::ItemMods> equipmentMods;  // the mods on those items, as reported with them
		bool                       equipmentReported = false;  // equipment is what they last reported (not just none yet)
		std::optional<Protocol::PlayerFactions> factions;     // the factions they are in, as last reported, for whoever joins later
		std::optional<Protocol::Face> face;
		bool                       faceDirty = false;  // the latest face hasn't gone to the others yet (Options::faceInterval)
		bool                       welcomed = false;
		std::uint32_t              hostInfoAsks = 0;  // the host's own game's kRequestHostInfo of this connection (Server::KeepCopy)
		bool                       kicked = false;
		bool                       hasState = false;
		// Their game loads (Protocol::Loading): until a state numbered after this one comes, or LOAD_LIMIT is over. Their health
		// is told again only by the first status after it.
		std::optional<std::uint32_t> loadAfter;
		Clock::time_point          loadAt{};
		bool                       healthTold = false;
		Clock::time_point          downedAt{};   // their status says they are down, since then
		Clock::duration            downedFor{};  // and for so long at most
		[[nodiscard]] bool         Loads(Clock::time_point a_now) const { return loadAfter && a_now - loadAt <= LOAD_LIMIT; }
		bool                       stateDirty = false;
		// Asked for the world state once too often: it goes when their budget refills, from owedFrom on.
		// Until then their container changes aren't echoed to them (the world state carries them, in order).
		bool                       worldStateOwed = false;
		std::uint32_t              owedFrom = 0;
		bool                       workshopOwed = false;  // a load's settlements, sent with the owed world state
		// Shared storage: how many world states they asked for on this connection (the hello's first), and whether their
		// game has settled its storage moves since the last (Protocol::StorageSettle). Until it has, their storage views are
		// answered closed and their moves at storage another game keeps refused.
		std::uint32_t              worldAsked = 0;
		bool                       storageSettled = true;
		// Weapons and armor in shared storage (Options::storageGear): which of the session's numbers each of their game's own is, and
		// the session's numbers their game was told (kGearTable). Both last through a load (kRequestWorldState), and start over with a
		// hello, also one on the same connection: that game restarted, and knows neither.
		GearTable::Names           gearNames;
		std::set<std::uint32_t>    gearTold;
		// The containers of shared storage they may not use, as their game was last told (ServerRun::accessChanged).
		std::set<std::uint32_t>    shutFrom;
		// Their player wants to leave, since then (kLeaving), and was told they may (Protocol::Goodbye).
		std::optional<Clock::time_point> leavingAt;
		bool                       goodbyeSaid = false;
		bool                       goodbyeHeard = false;  // and their game said it back: it has every share sent before
		std::optional<Protocol::WorldOrigin> origin;  // what their world was made from (kWorldOrigin)
		bool                       pileFullTold = false;  // the pile taking no more of theirs is logged once
		bool                       othersTookRefused = false;  // an NPC's take told by them and left out is logged once (handleOthersTook)
		std::uint32_t              containersHeard = 0;  // their kReportContainer messages read since their last hello (Protocol::BuiltContents::heard)
		// A hello that came when their budget had no world state for it (a game rejoining over and over):
		// handled when it refills, so each hello's welcome (who runs which NPC, what's built) is paid for too.
		std::vector<std::uint8_t>  waitingHello;
		Protocol::PlayerState      state;
		RateWindow                 rate;
		std::optional<Protocol::PlayerStatus> status;
		std::optional<Protocol::Ride>         ride;  // what they ride now (kReportRide), none riding nothing
		Clock::time_point          statusAt{};  // when it came
		// How they sneak (Protocol::Sneak), the newest, for whoever joins later. Their game looks four times a second at most;
		// past the budget the newest is owed. And how many NPCs' sights of a friend they may say: a crowd of 64, four times a second.
		std::optional<Protocol::SneakSelf> sneaks;
		TokenBucket                sneakSays{ 8.0, 5.0 };
		bool                       sneakOwed = false;
		TokenBucket                sneakSights{ 512.0, 256.0 };
		// Their pings and the words about them (Protocol::PingWord), and whether a ping of theirs is up for a word to be about.
		TokenBucket                pings{ Protocol::PING_SERVER_BURST, 1.0 / std::chrono::duration<double>(Protocol::PING_SERVER_GAP).count() };
		TokenBucket                togetherAsks{ Protocol::TOGETHER_ASK_BURST, 0.5 };
		TokenBucket                chatLines = ChatRules::Budget();
		TokenBucket                pingWords{ Protocol::PING_WORD_BURST, 2.0 / std::chrono::duration<double>(Protocol::PING_SERVER_GAP).count() };
		bool                       pingRefused = false;  // their last one was not passed on
		bool                       pinged = false;
		// The piece they hold in workshop mode (Protocol::Placing): whether the others are shown one, and its last word's number.
		TokenBucket                placings{ Protocol::PLACING_BURST, Protocol::PLACING_PER_SECOND };
		bool                       placing = false;
		std::optional<std::uint32_t> placingSequence;
		// The vehicle they drive or left standing (Protocol::Vehicle), as they last said, and when.
		TokenBucket                      vehicles{ Protocol::VEHICLE_BURST, Protocol::VEHICLE_PER_SECOND };
		std::optional<Protocol::Vehicle> vehicle;
		Clock::time_point                vehicleAt{};
		// Whether the others still show it. A game that loads says nothing, so its silence doesn't count then.
		[[nodiscard]] bool ShowsVehicle(Clock::time_point a_now) const
		{
			return vehicle && vehicle->base != 0 && (Loads(a_now) ? loadAt : a_now) - vehicleAt < Protocol::VEHICLE_SILENCE;
		}
		std::set<std::uint32_t>    pingAnswered;  // who answered the ping of theirs that is up
		Clock::time_point          lastRename{};  // a name changes twice a second at most (a game sends one on a change only, once a second)
		Clock::time_point          loadOrderSent{};  // when the session's load order last went to them (LOAD_ORDER_INTERVAL)
		std::optional<std::string> pendingName;   // cleaned; waits for RENAME_INTERVAL to pass (flushRename)
		bool                       local = false;  // the host's own game (Options::hostIdentity)
		std::vector<std::string>   plugins;        // their game's plugins, from their hello: whether it can hold an item put in storage it keeps
		// Their plugins against the session's table (sessionTableVersion), made once for what their game can name (numberingOf).
		std::optional<FormIds::Mapper> numbering;
		std::uint64_t              numberingFor = 0;
		// Who they are, for a ban (BanList): the transport's name for them (a Steam ID; 0 over UDP), and the identity
		// their game said hello with.
		std::uint64_t              transportId = 0;
		std::uint64_t              helloId = 0;
		// The join guard (common/JoinGuard.h): the remote address they come from (Transport::Source; 0 = none to tell), and
		// whether their connection still counts as one that isn't in (until welcomed or gone).
		std::uint64_t              source = 0;
		bool                       guardOpen = false;
		// The password challenge: the nonce they were sent (good for one answer), when, and that their password proved
		// right on this connection (it isn't asked again when the host lets them in).
		JoinProof::Nonce           nonce{};
		bool                       challenged = false;
		Clock::time_point          challengedAt{};
		bool                       passwordOk = false;
		// The host's approval of a joiner by address: waiting for the answer (their hello is kept to be handled then, the
		// name is as the host sees it), and the number the host's answer names.
		bool                       awaiting = false;
		bool                       approved = false;
		std::uint32_t              askId = 0;
		Clock::time_point          askedAt{};
		std::string                askName;
		std::vector<std::uint8_t>  askHello;
		// Host commands they sent without being the host: refused, and logged once per BUDGET_LOG_INTERVAL.
		Clock::time_point          hostRefusedLogged{};
		std::size_t                hostRefused = 0;
		// NPCs this player hurt, tried to take over, or ran until another took it over or they let it go, and when
		// last: a kill of one another player's game runs is believed for a while after (Options::deathGrace). At most
		// MAX_FIGHTING.
		std::unordered_map<std::uint32_t, Clock::time_point> fighting;
		// Dead NPCs this player's game has alive (remindDead): since when it has reported about one, when last, and when
		// its death was last told again.
		struct DeadReminder
		{
			Clock::time_point since{};  // its first report of this run (the game has had the NPC alive since)
			Clock::time_point last{};   // its latest report
			Clock::time_point told{};   // when the death was last told again (never: zero)
			bool              hostSeen = false;  // its latest report found the host's game in reach of the NPC (remindDead's gate)
		};
		std::unordered_map<std::uint32_t, DeadReminder> deadReminded;
		Clock::time_point          worldAskedAt{};  // its hello, or its last request for the world (after loading a save)
		Clock::time_point          reloadToldAt{};  // when the others were last told it loaded a save (kPlayerReloaded)
		bool                       reloadOwed = false;  // it loaded again sooner: the others are told once Options::reloadToldEvery is up
		// Its last request for the world isn't answered yet (owed while its budget refills, or dropped for flooding):
		// its game may have anything alive from the save it loaded, so it brings nobody back (see handleClaims) until
		// a world state is sent to it.
		bool                       worldStale = false;
		// The placed power armor frames their save holds as theirs, not judged yet (handleFrameUses), and whether their game told
		// them at all since their hello: friends' wait for the host's. A list is due once after the welcome and after each load:
		// framesToldFor has the count of loads (worldAsked) the latest came after.
		std::optional<std::vector<Protocol::FrameUse>> frameUses;
		std::optional<std::uint32_t>                   framesToldFor;
		Clock::time_point          dropRecordAt{};  // when their last kDropRecord was answered
		std::optional<Protocol::DropRecord> heldDropRecord;  // one that came sooner than DROP_RECORD_INTERVAL after
		std::uint32_t                       heldRecordBefore = 0;  // the ID of the first drop reported after it came (DropStore::NextId)
		std::optional<Clock::time_point>    dropListAt;      // when they were last sent what lies there (kDropList), if since their welcome
		// Whose world their game plays is known (their record since their welcome or their last load said: DropStore::CharacterOf).
		// Until then what they build is tagged with no character, and noted (untagged) to be tagged once their record comes.
		bool                       characterKnown = false;
		std::vector<std::uint32_t> untagged;      // pieces reported (placed) since their welcome or load, before their record
		bool                       ownListOwed = false;  // their record, once it comes, is answered with kOwnWorkshopItems
		// Where they were before their last change of place (a door to another space, a load, a fast travel), and when: a report
		// their game made just before it (a drop still settling as they went through a door) is judged against that place too
		// (nearLately).
		Protocol::PlayerState      leftState;
		Clock::time_point          leftAt{};
		// What their game reported that no honest game does, refused: each kind logged once a connection (refusedOnce).
		std::set<std::string, std::less<>> refusalsLogged;
	};

	struct Ownership
	{
		std::uint32_t         playerId = 0;
		Protocol::ClaimReason reason = Protocol::ClaimReason::kUnowned;
		Clock::time_point     since{};
		// Its runner's latest state says it is down there (Protocol::ActorLife::kDown: a protected or essential NPC knocked
		// down, a companion downed): nobody takes it over until a state says it is up (handleClaims). A new runner starts up.
		bool                  down = false;
	};

	inline std::uint64_t NewSessionId()
	{
		std::random_device rd;
		std::uint64_t      id = 0;
		while (id == 0) {
			id = (static_cast<std::uint64_t>(rd()) << 32) | rd();
		}
		return id;
	}

	// What a closed direct listener leaves in its slot: connection keys hold the transport's index, so the slot stays.
	class ClosedTransport final : public ServerTransport
	{
	public:
		void Poll(std::vector<TransportEvent>&, int) override {}
		void Send(PeerId, std::span<const std::uint8_t>, bool) override {}
		void Disconnect(PeerId) override {}
		void Close() override {}
		[[nodiscard]] std::string Describe(PeerId) const override { return "closed"; }
	};
}
