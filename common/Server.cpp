#include "Server.h"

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
#include "RadioBook.h"
#include "ReportBook.h"
#include "TogetherBook.h"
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
#include "SettlerRoster.h"
#include "TakenPieces.h"
#include "StageAuthority.h"
#include "StoryBook.h"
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
#include <map>
#include <random>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace
{
	// The server's clock is the machine's steady clock plus however far a test has moved it (Server::AdvanceClock). A test
	// waiting out a cooldown moves the clock past it, so it needs no sleep that a busy PC could make too short for the time
	// it means; one that must act inside a window can hold the clock (Server::HoldClock), so a busy PC can't make it late.
	// Only the server thread reads it.
	thread_local const Server::ClockControl* t_clock = nullptr;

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

	constexpr auto LOAD_LIMIT = std::chrono::seconds(60);  // a load no state ended is over then, as the games have it (LoadingNotice::LIMIT)
	constexpr auto TICK_INTERVAL = std::chrono::milliseconds(16);  // ~60 Hz relay of new player states
	constexpr int  MAX_STATES_PER_SECOND = 60;                     // player states (sent at 30 Hz)
	constexpr int  MAX_ACTOR_BATCHES_PER_SECOND = 120;             // NPC state batches (20 Hz, one per 64 NPCs)
	// "Take all" from a big container reports one event per item type.
	constexpr int  MAX_EVENTS_PER_SECOND = 500;
	constexpr int  OVER_BUDGET_ANSWERS = 50;  // damage reports over the budget still answered as such, a second (handleHealth)
	// Shots only animate other players' stand-ins, so excess ones are simply dropped.
	constexpr int  MAX_SHOTS_PER_SECOND = 60;
	// A player's name changes at most this often (a game looks at its name once a second; see flushRename).
	constexpr auto RENAME_INTERVAL = std::chrono::milliseconds(500);
	// A game says what its world holds of the items given (kDropRecord) after its welcome and each load; one sooner than
	// this after the last waits (the latest kept) for the tick.
	constexpr auto DROP_RECORD_INTERVAL = std::chrono::milliseconds(250);
	// Pieces a player reports before their record says whose world it is, noted to be tagged with it (Player::untagged).
	constexpr std::size_t MAX_UNTAGGED = 4096;
	// What lies in the session (kDropList, up to ~385 KB) answers the first record after a welcome, and a later one only
	// this long after the last list: a game that loads a save already knows what lies there (each change is told to every
	// game), so a game sending records over and over isn't sent the whole list each time.
	constexpr auto DROP_LIST_INTERVAL = std::chrono::seconds(10);
	// The session's load order goes to a player who asks (kRequestLoadOrder) at most this often: it is up to 150 KB.
	constexpr auto LOAD_ORDER_INTERVAL = std::chrono::seconds(5);
	constexpr int  MAX_VOICE_BYTES_PER_SECOND = 16000;  // Steam voice needs about 2 KB/s
	// A world state is big (up to a megabyte), so asking for it again (hello again, a loaded save)
	// has its own small budget: the outgoing queue would otherwise grow without limit.
	// World states a player may ask for: a bucket of three (a join, a reload and one more right after),
	// refilled one every Options::worldStateRefill (ten seconds). It used to be four a second, every second:
	// a client asking without pause could have the host send its whole session, up to a couple of
	// megabytes, four times a second. Past the bucket the world state is owed, not refused: it goes when
	// the bucket refills.
	constexpr double WORLD_STATE_BUCKET = 3.0;
	// What a client is believed about. These bound what one player (or one player's broken game) can do
	// to everyone else's world: see docs/AUDIT-LIFETIME.md, network trust.
	constexpr float MAX_HIT_DAMAGE = 500.0f;                 // a mini nuke is about 400
	constexpr float MAX_HIT_DAMAGE_PER_SECOND = 1500.0f;     // per reporter, across all victims
	// An explosion is passed on from near where its reporter (or another player) is, within their budget, and nothing
	// else: no window after a shot or a throw. The game that runs an NPC it reaches deals its blow there, and its reporter gave that blow back on
	// its own copy (docs/DESIGN.md, "Who sets off an explosion"): one dropped here was a blow dealt nowhere. Each game judges
	// its reports by stricter numbers before it sends them (RemoteEdits::ReportGate), so none it sends is dropped.
	constexpr float EXPLOSION_RANGE = Protocol::REPORTED_EXPLOSION_RANGE;  // from the reporter's last position, or another player's
	// A trap is reported by a game that has it loaded: it lies within the loaded cells around the reporter (a mine can be
	// shot from the far side of them), never across the map.
	constexpr float TRAP_RANGE = 16000.0f;
	// Taking or disarming a trap is done standing at it: the reporter is within this of it (their last state comes 20 times
	// a second), or a report is a way to take away every mine around them.
	constexpr float TRAP_REACH = 1024.0f;
	// A frame lent out is given back where its borrower got out of it: within this of their last state (they step out
	// beside it), or it is moved there instead, never across the map.
	constexpr float RETURN_REACH = 1024.0f;
	// A destructible object is reported by a game that has it loaded, as a trap is: within the loaded cells around the
	// reporter (a car can be shot from the far side of them), never across the map.
	constexpr float DESTRUCTION_RANGE = 16000.0f;
	// An item is dropped where its dropper stands (it settles for up to five seconds first, and may fall or roll), and a gift
	// put in a container they have open: kept only within this of where they are, or were as they last changed place within
	// LEFT_GRACE (through a door as it settled). Never across the map.
	constexpr float DROP_REACH = 16384.0f;
	// A move this far between two of a player's states is a change of place (a fast travel, a load), as a door to another
	// space is: the place they left is kept, and a report made there is still near them for LEFT_GRACE.
	constexpr float LEFT_JUMP = 4096.0f;
	constexpr auto  LEFT_GRACE = std::chrono::seconds(30);
	// A game sees, hits and kills only what it has loaded around its player: past the farthest that reaches (uGridsToLoad
	// raised to 7 included, and a long shot), another player's game reports no hit on a stand-in (PlayerHits::HIT_REACH in
	// the receiving game) and no death of an NPC (handleDeath). The host's own game is the session's world: its deaths
	// are not judged so.
	constexpr float HIT_REACH = 32768.0f;
	constexpr float DEATH_REACH = 32768.0f;
	// A kill move is played standing at the victim: believed with the reporter within this of where another game that ran
	// the victim last had it (that game's states lag, and the reporter's own may have just gone through a door).
	constexpr float KILL_MOVE_REACH = 4096.0f;
	// A friend helps a downed player up from beside them (DownRules::HELP_RANGE, 300 units, in the helper's game): believed
	// from within this of the downed player, with room for their positions reaching the server late (DownRules::HELP_UP_REACH).
	constexpr float HELP_UP_REACH = 2048.0f;
	// A player gives a friend an item from beside them: the game's activate reach is far shorter, so the same room for late
	// positions does.
	constexpr float TRADE_REACH = HELP_UP_REACH;
	// Where the game that runs an NPC last had it (its kActorStates), for a death reported with no place: kept for at most
	// this many NPCs, those nobody runs any longer making room first.
	constexpr std::size_t MAX_NPC_SPOTS = 8192;
	// A game offers to run, fights and talks to only NPCs it has loaded around its player: a claim on one (handleClaims) is
	// granted only with the claimer within this of where another game that runs it, or ran it lately, has it (the same
	// reach as a death's: a loaded area of uGridsToLoad 7 with room for both games' lag).
	constexpr float CLAIM_REACH = 32768.0f;
	// How long the spot a game last sent of an NPC still judges claims once that game no longer runs it (it unloaded the
	// NPC there, or left): a game near it takes it over in that time, and an NPC that walks on unloaded (a caravan) is
	// claimed wherever it is after it.
	constexpr auto CLAIM_SPOT_FRESH = std::chrono::seconds(60);
	// A runner's status naming the NPC its player talks to keeps others' takeovers of it off (handleClaims) only while it is
	// this fresh: a game sends one at least every 2 s while it runs (the clients' TalkOwner::STALE is the same).
	constexpr auto TALK_STATUS_STALE = std::chrono::seconds(8);
	// A destructible stage's own explosion goes with it, a burst and then this many a second per player: far past what any
	// fight sets off (a street of cars going up), a bound on a broken or modified game setting every car near the others
	// off at once. Past it the stage is still relayed, with no explosion (docs/DESIGN.md, known limits).
	constexpr double STAGE_EXPLOSIONS_PER_SECOND = 64.0;
	// Explosions one player may report: a few grenades at once, then four a second. All joiners' together have room for
	// every seat's at once (joinersExplosions): what the others spend can't be told from the reporter's game (ReportGate).
	constexpr double EXPLOSION_BURST = Protocol::REPORTED_EXPLOSION_BURST;
	constexpr double EXPLOSIONS_PER_SECOND = Protocol::REPORTED_EXPLOSIONS_PER_SECOND;
	// Deaths one player may report: a settlement defence or a ghoul pack at once, then two a second. A death
	// is shared and saved with the session; a client making them up could otherwise empty the map.
	constexpr double DEATH_BURST = 60.0;
	constexpr double DEATHS_PER_SECOND = 2.0;
	// Quest aliases one player's game may add to the session's list of the dead by a death it never shared
	// (kReportQuestAliasDeath), this run: a quarter of the list, so no one game pushes the others' off it.
	constexpr std::size_t MAX_ALIAS_DEATHS_PER_PLAYER = Protocol::MAX_QUEST_ALIAS_DEATHS / 4;
	// New quest stages one joiner's game may add to the session (one the session has already costs nothing): what a game
	// holds back while it isn't welcomed and sends at once when it is (LinkOutbox::Outbox::MAX_UNSENT, 1024), then two a
	// second, far past what play sets (a quest's script sets a few at a time). The host's own game has none: its story is
	// the session's, all of it reported as its server welcomes it. A stage is kept for the session and set in every game
	// that shares its quest, so the budget keeps a joiner's pace of new stages to play's own.
	constexpr double QUEST_STAGE_BURST = 1024.0;
	constexpr double QUEST_STAGES_PER_SECOND = 2.0;
	// Map markers one joiner's game may add to the session (a place new to it, or a flag new to a place it has; one the
	// session has costs nothing). A game reports only what changes in its own world while it plays (MapShare polls every
	// 2 s, from what its save had as it came in), so play's pace is a place now and then: a quest that puts a few on the
	// map at once, a flight that passes several. Past it a joiner's reports are not passed on: a broken or modified game
	// can't put every place on everyone's map. The host's own game has none, as for quest stages.
	constexpr double MARKER_BURST = 64.0;
	constexpr double MARKERS_PER_SECOND = 0.25;
	// Moves of a quest mod's scenes and lines (handleStoryMove), begun and landed each: no mission has more than a few in a minute.
	constexpr double STORY_MOVE_BURST = 12;
	constexpr double STORY_MOVES_PER_SECOND = 0.2;
	constexpr float  STORY_LANDING = 2048.0f;  // how far the one who landed may be from it: they stood there two seconds, and may walk on
	// All joiners together, on top of each one's own: a client that leaves and comes back as someone new
	// starts a new budget of its own, but not of this one.
	constexpr double JOINERS_SHARE = 2.0;
	constexpr std::size_t MAX_COMPANIONS_PER_PLAYER = 4;
	// A quest completed (kReportQuestDone, a HUD line in every other game): one player's game says a few at once (a quest
	// line's end completes more than one), then one every 20 s; the same quest again from them within
	// QUEST_DONE_AGAIN is a repeat. At most MAX_QUEST_DONES_KEPT quests remembered per player.
	constexpr double      QUEST_DONE_BURST = 8.0;
	constexpr double      QUEST_DONES_PER_SECOND = 1.0 / 20.0;
	constexpr auto        QUEST_DONE_AGAIN = std::chrono::minutes(2);
	constexpr std::size_t MAX_QUEST_DONES_KEPT = 256;
	// A choice at a quest's terminal (kReportTerminalChoice): a player's clicks at a terminal, a few at once, then one every
	// two seconds. A row set once (TerminalValues::once) is taken once while the last one is fresh (TERMINAL_CHOICE_LIFE).
	constexpr double      TERMINAL_CHOICE_BURST = 6.0;
	constexpr double      TERMINAL_CHOICES_PER_SECOND = 0.5;
	// The name a player gave an NPC (kReportNpcName): a game says at most one a second (NpcSync), after a load all of its
	// player's named robots in a row.
	constexpr double      NPC_NAME_BURST = 20.0;
	constexpr double      NPC_NAMES_PER_SECOND = 1.0;
	// Hello identities remembered per server run; a client can make up new ones, so there's a cap.
	constexpr std::size_t MAX_IDENTITIES = 1024;
	// Budgets remembered per server run (see Budget). Past this, the one unused longest goes; never one
	// a connection still uses.
	constexpr std::size_t MAX_BUDGET_KEYS = 1024;
	constexpr std::size_t MAX_WORKSHOP_ITEMS = 20000;  // built objects remembered for joiners (a big settlement is a few thousand)
	constexpr std::size_t MAX_WORLD_SCRAPS = 20000;    // pieces of the world scrapped, remembered apart from what's built
	// Connections that haven't said Hello by then are dropped (they hold a slot).
	constexpr auto HELLO_TIMEOUT = std::chrono::seconds(5);
	// The source (ServerTransport::Source) every connection from this machine but the host's own game is given at its hello:
	// one that a tunnel or port relay on this machine forwards from somewhere else (its real address unknown), or another
	// game or bot here. A joiner by address like any other, so the password challenge, the wrong-password waits, the host's
	// approval and a ban by address hold for all of them together. Never 0 (that is no source), and no salted address's
	// value in practice.
	constexpr std::uint64_t LOOPBACK_SOURCE = 0x4C4F4F504241434Bull;
	// New plugins one joiner other than the host's own game may add to a session's plugin table that has some already
	// (FormIds::Extend): a friend's own mods fit, made-up names can't use up the places later joiners need.
	constexpr std::size_t MAX_PLUGINS_ADDED = 64;
	// How long a joiner by address waits for the host to let them in.
	constexpr auto APPROVAL_TIMEOUT = std::chrono::seconds(60);
	// A player who hits or talks to an NPC another player runs takes it over, at most every Options::takeoverCooldown.
	constexpr std::size_t MAX_FIGHTING = 256;  // NPCs one player is remembered fighting (a big fight is a dozen)
	// A player's game that has an NPC alive which the session has dead (it hit it, offered to run it, or it hit their
	// stand-in) is told its death again (Options::remindDeadEvery): at most this many NPCs are remembered for one player.
	constexpr std::size_t MAX_REMINDED = 256;
	constexpr auto DROPPED_DEATH_LOG_INTERVAL = std::chrono::seconds(10);
	// A flooder's budget refills and runs out again twice a second: the log says so at most this often.
	constexpr auto BUDGET_LOG_INTERVAL = std::chrono::seconds(10);
	// NPCs games made at runtime and share (Protocol::IsSpawnRef): each game's share at once is
	// Protocol::MAX_SPAWNS_PER_PLAYER, the session's this. A game may share a fight's worth at once, then two a second
	// (each one is a copy placed in every other game). The host's game's settlers and power armor frames made during play
	// are counted apart, against places of their own (src/game/SpawnPlaces.h), and take tokens of their own: recruits
	// loading as a fight starts never spend the fight's.
	using SpawnPlaces::Group;
	TokenBucket SpawnBudget(Group a_group) { return { static_cast<double>(SpawnPlaces::LimitOf(a_group).game), SpawnPlaces::PER_SECOND }; }
	// Shared storage (StorageBook.h). A friend's moves at storage another game keeps have their own budget, ahead of
	// anything the book is asked or answers: a burst of a Take All and a Store All of the fullest container (each move
	// dropped would be refused, and undone in their game), then the event budget's rate. Its refusals have one of the same
	// size (past it a move gets no answer: their game keeps it on its way, and sends it again as a late move when it next
	// settles, after a load or a rejoin). The contents a view is
	// sent (up to ~8 KB) go a few a second at most; one past that is answered closed. The burst holds a workbench's view
	// with every supply line's a friend's game views with it (SupplyLines::Views::MAX, opened 4 a second) and as many asked
	// afresh after refusals; the session's total holds four players' bursts, so a few friends building at once are never
	// refused while one sending more than its share still is.
	constexpr double      STORAGE_MOVE_BURST = static_cast<double>(Protocol::MAX_STORAGE_MOVES_UNANSWERED);
	constexpr double      STORAGE_MOVES_PER_SECOND = 500.0;
	// How long after the host's game gave a container back (Protocol::StorageRelease) a move at it by a player who was
	// viewing it then is still refused: one made at the true copy as their menu showed it, on its way as the view closed.
	constexpr auto        STORAGE_GIVEN_BACK_FOR = std::chrono::seconds{ 10 };
	constexpr double      STORAGE_VIEW_BURST = 48.0;
	constexpr double      STORAGE_VIEWS_PER_SECOND = 8.0;
	constexpr double      STORAGE_VIEW_TOTAL_BURST = 4 * STORAGE_VIEW_BURST;
	constexpr double      STORAGE_VIEWS_TOTAL_PER_SECOND = 4 * STORAGE_VIEWS_PER_SECOND;

	// A connection: which transport, and that transport's peer ID.
	using ConnectionKey = std::uint64_t;

	ConnectionKey MakeKey(std::size_t a_transport, PeerId a_peer)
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
	constexpr std::array<std::string_view, kTables> TABLE_NAMES{ "dead NPC", "picked-up item", "door and lock", "quest stage", "container change", "built object", "world trap", "destroyed object",
		"moved object place" };
	constexpr std::array<std::string_view, kTables> SHARING_NAMES{ "kill", "pickup", "door", "quest", "loot", "building", "trap", "destruction", "moved object" };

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
	constexpr std::size_t MAX_ASKED_LIVE = 1024;
	constexpr auto        UNDONE_FOR = std::chrono::seconds{ 30 };  // Options::undoneStages
	constexpr float       HOST_NEAR = 8192.0f;  // the host this near to where a friend stood has that settlement loaded (two cells; five by five are)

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
		// Their player wants to leave, since then (kLeaving), and was told they may (Protocol::Goodbye).
		std::optional<Clock::time_point> leavingAt;
		bool                       goodbyeSaid = false;
		bool                       goodbyeHeard = false;  // and their game said it back: it has every share sent before
		std::optional<Protocol::WorldOrigin> origin;  // what their world was made from (kWorldOrigin)
		bool                       pileFullTold = false;  // the pile taking no more of theirs is logged once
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

	std::uint64_t NewSessionId()
	{
		std::random_device rd;
		std::uint64_t      id = 0;
		while (id == 0) {
			id = (static_cast<std::uint64_t>(rd()) << 32) | rd();
		}
		return id;
	}
}

// What a closed direct listener leaves in its slot: connection keys hold the transport's index, so the slot stays.
namespace
{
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

// Every line goes through Redact::Scrub: the lines below name players by ID and mask addresses
// already, so this only catches what a transport's description or an error text brings in.
Server::Server(LogFn a_log) :
	log([a_log = std::move(a_log)](std::string_view a_line) { a_log(Redact::Scrub(a_line)); })
{}

Server::~Server()
{
	Stop();
}

bool Server::Start(const Options& a_options, std::vector<std::unique_ptr<ServerTransport>> a_extraTransports)
{
	if (running) {
		return true;
	}
	Stop();  // one that stopped by itself (Running) is tidied up first

	options = a_options;

	// The host's token for this run: a hosted server never runs without one (HostToken).
	hostToken.fill(0);
	hasHostToken = false;
	if (options.hostIdentity != 0) {
		if (!JoinProof::Random(hostToken)) {
			log("server: the host's token could not be made; the server does not start");
			return false;
		}
		hasHostToken = true;
	}

	// The allowed addresses: an entry that can't be read is left out and said, never read as everyone; a list with none
	// that can be read is refused (it would let in nobody, and a host who wrote one meant to let somebody in).
	const auto allow = AddressAllowList::Parse(options.allowedAddresses);
	for (const auto& bad : allow.Errors()) {
		log(std::format("server: allowed address {} of {} is left out: {}", bad.index, allow.Entries(), bad.reason));
	}
	if (!allow.Usable()) {
		log(std::format("server: none of the {} allowed address(es) can be read, so the server does not start: correct them, or leave "
						"the list empty to let every address join", allow.Entries()));
		return false;
	}

	// Allow a couple of extra connections so full servers can still send a rejection.
	std::string error;
	// A port a network can reach gets a few more, so a couple of idle strangers can't hold every one (JoinGuard).
	auto        enet = EnetServerTransport::Create(options.port, options.Seats() + 2 + (options.udpLoopbackOnly ? 0 : 6), options.udpLoopbackOnly, error);
	if (!enet) {
		log("server: " + error);
		return false;
	}
	enet->SetAllowList(allow, log);
	if (!allow.AllowsAll()) {
		log(std::format("server: joins over UDP only from the {} allowed address(es) and this machine", allow.Ranges().size()));
	}
	transports.clear();
	transports.push_back(std::move(enet));
	for (auto& transport : a_extraTransports) {
		transports.push_back(std::move(transport));
	}

	stopRequested = false;
	handOutAsked = false;
	handedOut = false;
	running = true;
	thread = std::thread([this] {
		try {
			Run();
		} catch (...) {
			// (Run guards each message and step itself: this is one before its loop, such as a session file it can't work with.)
			log(std::format("server: failed and stops: {}", PartGuard::What()));
			for (const auto& transport : transports) {
				try {
					transport->Close();
				} catch (...) {
					log(std::format("server: a transport could not be closed: {}", PartGuard::What()));
				}
			}
		}
		running = false;  // whoever hosts sees it (Running) when the server stopped by itself
	});
	// The story's choice too: a joiner whose story progress never reaches the host's game is first asked for this line.
	log(std::format("server: listening on UDP port {}{} (max {} players, {} transports, {} story{})", options.port,
		options.udpLoopbackOnly ? " (this machine only)" : "", options.maxPlayers, transports.size(), options.sharedStory ? "shared" : "own",
		options.sharedStory && options.rules.quests == Protocol::QuestRule::kSafe ? ", safe quests too" : ""));
	const auto kept = (std::min)(options.maxObjectPlaces, ObjectMovers::MAX_PLACES);
	log(std::format("server: a joiner's share this run: {} world entries, {} container changes, {} built objects, {} moved object places of {}",
		options.maxWorldEntriesPerPlayer, options.maxContainerChangesPerPlayer, options.maxWorkshopItemsPerPlayer,
		ObjectMovers::PlacesShare(options.maxObjectPlacesPerPlayer, kept), kept));
	if (const float group = TimeScaleBook::GroupSpeed(options.groupVatsSpeed > 0.0f, options.groupVatsSpeed); group > 0.0f) {
		log(std::format("server: group VATS slow motion on: while anyone is in VATS, every game runs at x{:.2f}", group));
	}
	return true;
}

std::span<const std::uint8_t> Server::HostToken() const
{
	return hasHostToken ? std::span<const std::uint8_t>{ hostToken } : std::span<const std::uint8_t>{};
}

void Server::Stop()
{
	if (!running && !thread.joinable()) {
		return;  // (one that stopped by itself has its thread to end still)
	}
	stopRequested = true;
	if (thread.joinable()) {
		thread.join();
	}
	transports.clear();
	running = false;
	log("server: stopped");
}

std::string Server::SetDirect(bool a_open, std::vector<std::string> a_ips)
{
	if (!running) {
		return "the server is not running";
	}
	auto request = std::make_shared<DirectRequest>();
	request->open = a_open;
	request->ips = std::move(a_ips);
	std::unique_lock lock{ directMutex };
	directRequest = request;
	if (!directDone.wait_for(lock, std::chrono::seconds(5), [&] { return request->done; })) {
		directRequest.reset();
		return "the server did not answer";
	}
	return request->error;
}

void Server::Run()
{
	t_clock = &testClock;
	std::unordered_map<ConnectionKey, Player> players;
	std::uint32_t                             nextId = 1;
	std::unordered_map<std::uint64_t, std::uint32_t> identities;  // Hello::identity -> player ID, for this server run
	// The Steam account each of those identities is kept for (common/IdentityBinding.h), as a hash under accountSalt: an
	// identity not here is unbound (first used by address, or in a session saved before these were kept). Saved with them.
	std::unordered_map<std::uint64_t, std::uint64_t> boundAccounts;
	std::uint64_t                                    accountSalt = IdentityBinding::NewSalt();
	// The friends the host chose to build at its settlements (Protocol::BuildRule::kChosen), by those identities. Saved with
	// them, so a friend who comes back, or a server that restarts, has them as they were.
	std::unordered_set<std::uint64_t>                builders;
	std::map<BudgetKey, Budget>               budgets;                // for this server run (see Budget)
	// The budget each player's kept workshop moves counted against when they reported them, by player ID (kept after they
	// leave): a newer move by someone else that takes the place of theirs gives the count back there, connected or not.
	std::map<std::uint32_t, BudgetKey>        workshopBudgets;
	std::uint32_t                             tick = 0;
	std::uint32_t                             sessionContentHash = 0;  // set by the first player
	std::string                               sessionGame;             // ... and so is the Fallout 4 everyone in it has (GameCheck.h)
	std::vector<std::string>                  sessionPlugins;          // their load order, to name the difference
	// The plugins that number every form ID the session holds and relays (Protocol::PluginTable, common/FormIds.h): the
	// saved session's, or the first player's load order, with every later joiner's other plugins added after it.
	std::vector<std::string>                  sessionTable;
	std::uint64_t                             sessionTableVersion = 0;  // moves on with every change to it
	// The table as a quest's plugin is named by it (questOf), made again when the table changes.
	FormIds::Table                            questTable;
	std::optional<std::uint64_t>              questTableVersion;
	// A quest's form ID in the session's numbering, named by its plugin (StageAuthority: what the server takes of a quest).
	const auto questOf = [&](std::uint32_t a_quest) {
		if (questTableVersion != sessionTableVersion) {
			questTable = FormIds::Table::Of(sessionTable);
			questTableVersion = sessionTableVersion;
		}
		return StageAuthority::QuestOf(questTable, a_quest);
	};
	// Whether a form ID's plugin is in the session's table, so a game in play has it; any is while there is no table (a
	// session started by a tool's hello: every ID is as the games number it).
	const auto ofSessionPlugin = [&](std::uint32_t a_id) {
		if (sessionTable.empty()) {
			return true;
		}
		if (questTableVersion != sessionTableVersion) {
			questTable = FormIds::Table::Of(sessionTable);
			questTableVersion = sessionTableVersion;
		}
		const auto place = FormIds::PlaceOf(a_id);
		return place && questTable.At(*place) != nullptr;
	};
	std::uint64_t                             sessionId = NewSessionId();
	// The password as clients can send it (the wire format caps its length). The host can change it (HostCommand).
	auto password = options.password.substr(0, Protocol::MAX_PASSWORD_LENGTH);
	// The password's answer to a challenge: the key it makes under this run's salt, made when the first challenge needs it
	// and again after the password changes (common/JoinProof.h).
	JoinGuard                                 joinGuard;
	JoinProof::Salt                           joinSalt{};
	std::optional<JoinProof::Key>             joinKey;
	// An empty password's key under joinSalt: what a game joining by address answers with before its player typed one.
	std::optional<JoinProof::Key>             blankKey;
	std::uint32_t                             nextAskId = 1;
	std::size_t                               turnedAway = 0;  // connects the guard refused since its last log line
	Clock::time_point                         turnedAwayLogged{};
	std::uint64_t                             forgedPackets = 0;  // packets the encrypted links dropped since the last log line
	std::optional<Clock::time_point>          forgedLogged;
	// Messages other than a hello from connections not in the session yet (WelcomeGate), dropped unread since the last log line.
	std::size_t                               unwelcomed = 0;
	Clock::time_point                         unwelcomedLogged{};
	static_cast<void>(JoinProof::Random(joinSalt));
	// Host controls: nobody new joins while locked (not saved: a restart opens it again) but those who joined during
	// this server run and dropped out, and the host's bans.
	bool                        locked = false;
	// Who a locked session takes back: the hello identities that joined during this server run, each with the Steam
	// account (Player::transportId, 0 on any direct connection) it joined over and when it was last here. Only in memory:
	// not saved, so a restart forgets them (the saved identities above only give a returning player their old number,
	// and every player who ever joined is in them). At the cap the one gone longest makes room, never a new member.
	struct Member
	{
		std::uint64_t     account = 0;
		// The remote address it came from (Player::source, 0 = Steam or this machine): a game identity isn't a secret, so
		// one who came by address is taken back only from that address (or the host asked again).
		std::uint64_t     source = 0;
		Clock::time_point lastSeen{};
	};
	std::unordered_map<std::uint64_t, Member> members;
	// Hello identities and accounts of players the host kicked or banned this run: a locked session takes back those
	// that dropped out, not these (or another identity of the same account). Forgotten when they are let in again.
	std::unordered_set<std::uint64_t> removed;
	std::unordered_set<std::uint64_t> removedAccounts;
	BanList                     bans;
	// The address (source) of each joiner by address banned in this run, by their ban's id: their game can say hello as
	// someone new, their address stays. Kept in memory only (sources are salted for this run); a restart keeps the ban by
	// identity alone.
	std::unordered_map<std::uint64_t, std::uint64_t> bannedSources;
	const std::filesystem::path banPath{ options.banFile };
	if (!options.banFile.empty()) {
		const auto error = bans.Load(banPath);
		if (!error.empty()) {
			log("server: bans: " + error);
		}
		if (bans.Size() > 0) {
			log(std::format("server: {} banned player{} in {}", bans.Size(), bans.Size() == 1 ? "" : "s", banPath.filename().string()));
		}
	}
	// Writes the bans (when there's a file for them); false when it couldn't, which the log says.
	const auto saveBans = [&] {
		if (options.banFile.empty()) {
			return true;
		}
		if (!bans.Save(banPath)) {
			log(std::format("server: could not write the bans to {}; they hold until the server stops", banPath.filename().string()));
			return false;
		}
		return true;
	};
	// A world state can't carry more of a table than this.
	const auto maxWorldEntries = (std::min)(options.maxWorldEntries, Protocol::MAX_WORLD_STATE_ACTORS);

	// Shared world state for this session.
	std::unordered_set<std::uint32_t>                     deadActors;
	std::vector<Protocol::IndexedContainerChange>         containerChanges;  // index = session index
	// The built holders (Protocol::ContainerChange::builder) containerChanges names since their last emptying, by the key their
	// pieces are kept under: one that leaves the session's building, scrapped or lost, numbers its emptying (builtGone), so a
	// game's book of it (BuiltHolders::Book) starts again should its builder's game give the same ID to a new piece. Made
	// again from the table when a session is read.
	std::set<WorkshopStore::Key>                          builtHolders;
	// What the session has in each of those pieces (common/BuiltStock.h): the most another player's take at a copy of one
	// can be, and what a piece machines moved things in holds. Made again from the table when a session is read, and from
	// the file's own record of the latter.
	BuiltStock                                            builtStock;
	std::uint32_t                                         builtHoldersRefused = 0;     // moves at a built piece not numbered, refused (takeContainerChange)
	std::uint32_t                                         builtHoldersUnanswered = 0;  // ...past the refusals' budget: not answered
	bool                                                  builtRefusedLogged = false;
	// Plugin items picked up from the world, each with the player who picked it up (0: not known, a file before layout 43).
	// A player's own are never sent to them in a world state (sendWorldState): a persistent item they picked up and dropped
	// again lies in their world as that same reference, and their game would take it away as a friend's pickup.
	std::unordered_map<std::uint32_t, std::uint32_t>      pickedUp;
	std::unordered_map<std::uint32_t, Protocol::RefState> refStates;
	std::uint32_t                                         wentBack = 0;        // Protocol::Welcome's: read with the session, moved on by SessionBack alone
	std::uint32_t                                         wentBackBeyond = 0;
	std::unordered_map<std::uint32_t, Protocol::TrapState> traps;  // world traps spent: gone off, disarmed or taken (TrapState)
	// Destructible objects damaged in the session (a car, a barrel): each one's lowest health, destroyed for good. Saved.
	std::unordered_map<std::uint32_t, Protocol::Destruction> destructions;
	std::unordered_map<std::uint32_t, Ownership>          actorOwners;  // which player's game runs each NPC's AI
	ObjectMovers::Book                                    objectMovers;  // who moves each loose object right now (not saved: a move is over in seconds)
	CompanionBook::Book                                   companionBook;  // whose companion each NPC is (protocol 65; not saved: a game's aliases say again after a load)
	AttackBook::Book                                      attackBook;     // the host's settlements as their game said, and its live attacks (not saved: its game says again)
	BenchNumbersBook::Book                                benchNumbers;   // what the host's settlements' workshop bars show, as its game said (protocol 74; not saved: its game says again)
	SettlerRoster::Book                                   settlerRoster;  // the settlers of the host's settlements, as its game said (protocol 76; not saved: its game says again)
	TakenPieces::Book                                     takenPieces;    // the pieces there that have a settler (0.43.0; the same)
	SettlerTransfers::Heard                               hostSettlements;  // the host's settlements and Local Leader rank, as its game said (the same)
	RadioBook::PipBoys                                    pipBoys;        // whose Pip-Boy radio is on, and where (not saved)
	RadioBook::Tapes                                      tapes;          // who plays a holotape, and what of it (not saved)
	RadioBook::Book                                       radio;          // who leads each radio station and what plays on it (not saved: each game says again)
	ReportBook::Book                                      reports;        // the open ask for the others' logs, for a bug report (not saved)
	TimeScaleBook::Book                                   timeScales;     // who is in VATS and how fast each game runs (not saved: each game says again after its welcome)
	float                                                 groupVatsSpeed = TimeScaleBook::GroupSpeed(options.groupVatsSpeed > 0.0f, options.groupVatsSpeed);
	RewardBook::Ledger                                    rewardLedger;  // shared quest rewards of the server's run (a random run id: ids restart with it), and whose games have each (not saved)
	RewardBook::Gate                                      rewardGate;    // what each player's game reported of the stages it turned in, and their rewards' pace (by Who)
	WaitingBuilds::Book                                   waitingBuilds;  // what friends asked for at the host's settlements while the host was away, until its game does it
	std::uint32_t                                         hostsPlayerId = 0;  // the host's own game's player, once it was in the session (the identity's: the same at each return)
	std::map<std::pair<std::uint32_t, std::uint32_t>, AskedLive> askedLive;  // requests the host's game has now, by who asked and their number
	Clock::time_point                                     waitingNext{};  // when the waiting ones are looked at again
	WorkshopPace::Book                                    workshopPace;  // the pace and totals of each friend's shared workshop requests (by Who)
	const auto                                            maxObjectPlaces = (std::min)(options.maxObjectPlaces, ObjectMovers::MAX_PLACES);
	ObjectMovers::Places                                  objectPlaces{ maxObjectPlaces };  // where each came to rest last, for a game that loads it later. Saved.
	// NPCs games made at runtime and share, by spawn id (Protocol::IsSpawnRef): each is run by its owner (in actorOwners
	// too) until it dies, its owner's game lets it go, or its owner leaves. Not saved: it is in no save but its owner's.
	std::unordered_map<std::uint32_t, Protocol::Spawn>    spawns;
	// The order the spawns were granted in, by spawn id (one held id's number is kept as it is shared on plain): a joiner
	// hears the spawns held in that order, as everyone else heard them, so every game numbers them alike
	// (src/game/Encounters.h; specs/tla/README.md, EncounterRuns finding 8). An id no longer held is dropped as a joiner is
	// welcomed.
	std::unordered_map<std::uint32_t, std::uint64_t>      spawnOrder;
	std::uint64_t                                         spawnsGranted = 0;
	bool                                                  framesFullSaid = false;  // the session has no place for one more frame
	// The quest aliases whose creature died as a spawn (src/game/QuestAliasDeaths.h, kQuestAliasDeaths): a
	// game's own new creature of one is killed quietly there and never shared, so a fight that was won stays won in a game
	// that restarts or joins later (GitHub #771). Saved: the quest stages that would start the fight again are.
	QuestAliasDeaths::List                                questAliasDeaths;
	// The latest choice made at each quest terminal row (src/game/TerminalRules.h), whoever made it, and when: told to a
	// joiner while it is fresh (TERMINAL_CHOICE_LIFE), its maker still here and the row not one set once (the reserves, the
	// self-destruct: live only), and the joiner's game makes it only where its race is on near that player. Not saved:
	// every game's save keeps what its own terminals were set to.
	struct TerminalRow
	{
		std::uint8_t      value = 0;
		std::uint32_t     playerId = 0;
		Clock::time_point at{};
	};
	static constexpr auto TERMINAL_CHOICE_LIFE = std::chrono::minutes{ 10 };
	std::array<std::optional<TerminalRow>, Protocol::TERMINAL_ROWS> terminalChoices;
	// Power armor frames lent between players (src/game/FrameLoan.h), by spawn id: a frame its owner's game shares as a
	// spawn, asked for by a friend (granted false) or lent to them, with the kit lent. One loan per frame and one per
	// borrower. Each ends with a return, the borrower leaving or loading a save, or the spawn ending. Not saved, as spawns are not.
	struct Loan
	{
		Protocol::FrameLending lending;  // ownerId, borrowerId, spawnId; the kit once granted
		bool                   granted = false;
	};
	std::unordered_map<std::uint32_t, Loan> loans;
	// The pieces on each frame a game made and shares as a spawn (Protocol::FrameKit, 0.33.0), by spawn id: its owner's latest
	// word, told to a joiner after the spawn. One whose spawn is gone is dropped as a joiner is welcomed and as a kit comes.
	// Not saved, as spawns are not.
	std::unordered_map<std::uint32_t, Protocol::FrameKit> frameKits;
	std::unordered_map<std::uint32_t, Protocol::NpcEquipment> npcEquipment;  // each run NPC's gear (and its own mods and frame), from its owner
	// The build each robot has in the session (its own mods: the first runner's, SessionBuilds.h), kept through releases and
	// leaves, gone when it dies, never saved.
	SessionBuilds::Book npcBuilds;
	bool                buildsFullLogged = false;
	std::unordered_set<std::uint64_t> buildsRefusedSaid;  // (NPC, player) whose different build was said once
	NpcSeats::Book npcSeats;  // the furniture each run NPC sits in, from its owner; never saved
	bool           seatsFullLogged = false;
	NpcNames::Book npcNames;  // the name a player gave each NPC, kept as the builds are
	NpcHealths::Book npcHealths;  // the health of each run NPC hurt here, from its runner: sent to a joiner and after a load
	// The game each NPC was just taken over from: its report for a moment after goes to the new runner alone (TakeoverWord).
	TakeoverWord::Book takeoverWords;
	// What each NPC was rolled as (a leveled one's templates, a spawn's factions), from the first game to run it in its
	// life here: the session's roll, which the others make theirs. playerId is that game's player. A later runner whose
	// game still has its own roll (it could not make the session's) does not replace it, so nobody's NPC changes again
	// when a fight hands it over. A plugin's NPC's is kept for the session's life (protocol 57, docs/SHARED-ROLLS.md):
	// through releases and its runner leaving, in the session file, and told to every joiner, so a game that meets it
	// later builds it the same. Gone when it dies, and with the session. A spawn's goes with the spawn. At most
	// Protocol::MAX_SESSION_ROLLS.
	std::unordered_map<std::uint32_t, Protocol::NpcIdentity> npcIdentities;
	// A plugin NPC's vendor factions (protocol 86), as each game's own scripts put it in them: the games are told the union, kept as its
	// entry in npcIdentities (a vendor list with no roll in it), which is never saved: the games say it again.
	struct VendorWord
	{
		std::vector<Protocol::FactionRank> factions;
		std::uint16_t                      chests = 0;  // how many level chests its store sells from there (NpcIdentity::level)
	};
	std::unordered_map<std::uint32_t, std::map<std::uint32_t, VendorWord>> vendorOwn;
	bool                                                     rollsFullLogged = false;
	// How many times each plugin's NPC died this session (kRollLives): every game's roll of it takes this in its seed, so
	// the one a cell reset brings back is rolled anew, and the same in every game (docs/SHARED-ROLLS.md). Told to every
	// game at each death and to a joiner, saved with the session. At most Protocol::MAX_SESSION_ROLLS NPCs: past that
	// a death isn't counted, and the NPC comes back as the same roll.
	std::unordered_map<std::uint32_t, std::uint16_t>         rollLives;
	// The session's NPC level and legendary chance multiplier (common/SessionLevel.h, the host's rules
	// options.rules.npcLevel and legendary): what every game rolls a leveled NPC at. Saved with the session; told after
	// each welcome and whenever either changes (kSessionWorld).
	std::uint16_t                                            sessionLevel = 0;
	std::uint16_t                                            sessionLegendary = 0;
	WorkshopStore                                         workshop{ MAX_WORKSHOP_ITEMS, MAX_WORLD_SCRAPS };  // built and scrapped at settlements, kept while the players are away too
	bool                                                  builtFullLogged = false;
	bool                                                  scrapsFullLogged = false;
	// Items players dropped for each other, which the server hands to one taker each (common/DropStore.h). Saved with the
	// session: a drop lies in nobody's save but the session file.
	DropStore                                             drops;
	bool                                                  dropsFullLogged = false;
	bool                                                  dropsEvictLogged = false;  // the first drop that made way for a new one (a cap) is logged
	std::size_t                                           dropsEvicted = 0;          // drops that made way for new ones (the caps), this run
	// Shared storage (Options::rules.sharedStorage): who keeps each home's or settlement's container, and what it holds
	// (common/StorageBook.h). The owners are saved with the session; what they hold is listed again by the host's game.
	StorageBook::Book                                     storage;
	// The one pile (Options::storagePile): whose share of what those containers hold is how much. Saved with the session.
	StoragePile::Book                                     pile;
	std::uint32_t                                         pileDone = 0;  // the host's game has every numbered change before this one in the world it has now (Protocol::PileDone)
	std::vector<std::uint32_t>                            pileWaiting;  // but for these takes, which wait there for their container to load
	std::optional<Clock::time_point>                      pileStopping;  // the host stops the session: everybody is handed their share (HandOut), since then
	std::map<std::uint32_t, Clock::time_point>            pileReleasing;  // containers the host's game gave back whose shares go out first, since when
	std::size_t                                           pileMerged = 0;    // stacks put in this run (for the log)
	std::size_t                                           pileGiven = 0;     // shares handed over this run
	std::int64_t                                          pileUnpaid = 0;    // items a loaded world has again that nobody's share could pay for
	bool                                                  pileFullToldHost = false;
	std::size_t                                           storageRefused = 0;  // friends' moves at storage refused this run (for the log)
	std::size_t                                           storageUnanswered = 0;  // of those, past the refusals' budget: not answered (their game undoes them in time)
	std::size_t                                           storageUndone = 0;  // friends' moves the true copy undid or did again for their loaded worlds (for the log)
	// The workbenches each kept workbench's supply lines link to in its keeper's world (Protocol::BenchLinks), the latest its
	// keeper sent. Not saved: the host's game sends them again as it lists its workbenches.
	std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> benchLinks;
	// The containers the host's game gave back a moment ago (StorageBook::Release), with the players who were viewing each:
	// their moves still on the way are refused for STORAGE_GIVEN_BACK_FOR (takeContainerChange). Not saved.
	struct StorageGivenBack
	{
		std::vector<std::uint32_t> viewers;
		Clock::time_point          at;
	};
	std::unordered_map<std::uint32_t, StorageGivenBack>   storageGivenBack;
	TokenBucket                                          storageViewsAll{ STORAGE_VIEW_TOTAL_BURST, STORAGE_VIEWS_TOTAL_PER_SECOND };  // every player's views' contents
	bool                                                  aheadLogged = false;  // a player counting more container changes than we have
	// The container changes read back from the session file at this run's start (none: a session this run began). The
	// changes past them in a game's count that this run hasn't sent it are the last run's, lost with its end (sendWorldState).
	std::optional<std::size_t>                            changesReadBack;
	std::unordered_set<std::uint64_t>                     countedThisRun;  // Hello::identity of the games sent a world state this run
	std::vector<Protocol::QuestStage>                     questStages;  // in order, no repeats
	StoryBook                                             stories;      // the host's plan of quest mods' stories (0.35.0)
	std::set<std::uint32_t>                               storyPicksTold;    // quests whose picks everyone here was told since the plan is whole
	std::set<std::uint64_t>                               storyStagesTold;  // a plan's stages told as it became whole: once, however often a plan comes
	std::vector<Protocol::QuestStage>                     storyStagesKept;  // read from the session file, of quests only a plan shares: until one does
	std::unordered_set<std::uint64_t>                     questStageKeys;
	std::unordered_map<std::uint32_t, std::uint32_t>      containersAuthored;  // player id -> changes they made this session
	// What all joiners together may report, on top of each one's own (Budget::rates).
	RateBudget                                            joinersBudget{ JOINERS_SHARE };
	// The same for explosions, with room for every seat's own budget at once: a game sends no more than its ReportGate allows,
	// well within its own, so what the others spend never drops one it sent; a client that leaves and comes back as someone
	// new gets no more than a full session's worth.
	TokenBucket joinersExplosions{ static_cast<double>((std::max)(options.Seats(), std::size_t{ 1 })) * EXPLOSION_BURST,
		static_cast<double>((std::max)(options.Seats(), std::size_t{ 1 })) * EXPLOSIONS_PER_SECOND };
	// Where an NPC fell, by the report that killed it; a joiner gets these before the dead list so its copy
	// lies where the killer saw it. Not saved: after a restart the list alone is what there is.
	std::unordered_map<std::uint32_t, std::array<float, 3>> deathPositions;
	// Where the game that runs each NPC last had it, and whose game that was (its kActorStates, up to MAX_NPC_SPOTS): a death
	// another player reports of an NPC a game other than theirs ran is judged by it (handleDeath), as is a claim on it
	// (handleClaims). Not saved.
	struct NpcSpot
	{
		std::uint32_t     from = 0;
		std::uint32_t     cell = 0, worldspace = 0;
		float             x = 0.0f, y = 0.0f, z = 0.0f;
		Clock::time_point at{};  // when that game said so
	};
	std::unordered_map<std::uint32_t, NpcSpot> npcSpots;
	// Who reported each death this run, and when: that player alone may say once where its corpse came to rest
	// (Protocol::CORPSE_REST_WINDOW). Not saved.
	struct RestFrom
	{
		std::uint32_t     playerId = 0;
		Clock::time_point at{};
	};
	std::unordered_map<std::uint32_t, RestFrom> restFrom;
	constexpr std::size_t MAX_DEATH_POSITIONS_SENT = 500;  // the same, for the repeat check (quest << 16 | stage)
	const auto questKey = [](const Protocol::QuestStage& a_stage) { return (static_cast<std::uint64_t>(a_stage.quest) << 16) | a_stage.stage; };
	std::optional<Protocol::WorldTime>                    worldTime;    // from the first player
	// Whose clock is the session's (handleTime): the host's own game's; with none here, the player the console named (clock
	// <n>) while they are here, else the lowest player ID. A clock other than the host's game's moves the session's on at
	// most at a sleep's pace (common/ClockPace.h). Not saved.
	std::optional<std::uint32_t>                          clockKeeper;
	ClockPace::Pace                                       clockPace;
	std::map<std::uint32_t, std::uint8_t>                 markers;      // discovered map markers (flags)
	// NPCs the host's game has had alive in this session (it claimed them or reported their health) or seen
	// die while another game ran them: its world can't be dead "from its save" about those (see handleDeath).
	std::unordered_set<std::uint32_t>                     hostHadAlive;
	// When each NPC died in this run (one from the saved session died long ago), and how many came back in the host's
	// world (see handleClaims). Not saved.
	std::unordered_map<std::uint32_t, Clock::time_point>  diedAt;
	std::size_t                                           aliveAgain = 0;
	// Deaths a build before session layout 29 saved (SessionFile::Snapshot::healable): one may be an essential NPC
	// that only went down, which the host's game can undo (see handleClaims). Saved, so a death seen in any run since
	// is never one, however many times the server restarts.
	std::unordered_set<std::uint32_t>                     healable;
	// The deaths among deadActors the host's own game reported with no friend near (friendNear): a kill seen there, or an
	// NPC found dead in its world. A death a friend may have seen is a shared event, replayed to the host's game too. Never
	// sent back to that game in a world state (sendWorldState), as no player gets their own pickups: its save is the truth
	// about its own kills. A save from after the kill has the corpse anyway; one from before it (a quickload, a restart
	// into an older save) has the NPC alive, and its game, told nothing, offers to run it, which brings it back for
	// everyone (handleClaims' cameBack). Before, every load killed it again, forever, and a cell reset's NPCs died on
	// entry once the host had loaded a save since. A death a friend's game reported is still sent to the host's game:
	// that kill may be in no save of the host's (a cell it never loaded). Only a hosted session has these (the host's
	// game is Player::local, by its identity, whatever player id it has); on a dedicated server no game is the host's and
	// the session's list is the only world, so every death goes to everyone as before. Saved (layout 44); deaths from an
	// older file have no reporter known and go to everyone too.
	std::unordered_set<std::uint32_t>                     hostDeaths;

	// Numbers whose changes left the log (Protocol::Blank): they take no room of the session's, up to kMaxBlanks of them.
	constexpr std::size_t kMaxBlanks = std::size_t{ 1 } << 20;
	std::size_t           blankChanges = 0;
	const auto            changesUsed = [&] { return containerChanges.size() - (std::min)(blankChanges, kMaxBlanks); };

	// A full table stops that kind of sharing for everyone (until the session file goes), so the log says
	// when one gets near, once at 80% and once full.
	std::array<bool, kTables> nearFullLogged{};
	std::array<bool, kTables> fullLogged{};
	const auto noteFill = [&](Table a_table, std::size_t a_size) {
		if (a_size >= maxWorldEntries) {
			nearFullLogged[a_table] = true;
			if (!std::exchange(fullLogged[a_table], true)) {
				log(std::format("server: the session's {} table is 100% full ({}/{}); {} sharing has stopped for this session", TABLE_NAMES[a_table], a_size, maxWorldEntries,
					SHARING_NAMES[a_table]));
			}
		} else if (a_size * 5 >= maxWorldEntries * 4 && !std::exchange(nearFullLogged[a_table], true)) {
			log(std::format("server: the session's {} table is {}% full ({}/{}); {} sharing stops at 100%", TABLE_NAMES[a_table], a_size * 100 / maxWorldEntries, a_size,
				maxWorldEntries, SHARING_NAMES[a_table]));
		}
	};

	// The saved session, if any: adopted as this run's session (the first player's load order must
	// match, or the hello path starts a fresh one). Saved again every few seconds while it changes.
	const std::filesystem::path sessionPath{ options.sessionFile };
	if (options.saveSession && !options.sessionFile.empty()) {
		if (const auto saved = SessionFile::Recover(sessionPath, [&](const std::string& a_line) { log("server: " + a_line); })) {
			sessionContentHash = saved->contentHash;
			sessionTable = saved->plugins;
			++sessionTableVersion;
			sessionId = saved->sessionId;
			nextId = (std::max)(nextId, saved->nextId);
			for (const auto& [identity, id] : saved->identities) {
				identities[identity] = id;
			}
			// A file before layout 55 has none: every identity in it is bound to the first Steam account that uses it.
			if (saved->accountSalt != 0 && !saved->accounts.empty()) {
				accountSalt = saved->accountSalt;
				for (const auto& [identity, account] : saved->accounts) {
					if (identities.contains(identity)) {
						boundAccounts[identity] = account;
					}
				}
			}
			for (const auto identity : saved->builders) {
				if (identities.contains(identity)) {
					builders.insert(identity);
				}
			}
			deadActors.insert(saved->deadActors.begin(), saved->deadActors.end());
			for (const auto id : saved->healable) {
				if (deadActors.contains(id)) {
					healable.insert(id);
				}
			}
			for (const auto id : saved->hostDeaths) {
				if (deadActors.contains(id)) {
					hostDeaths.insert(id);
				}
			}
			containerChanges = saved->containerChanges;
			changesReadBack = containerChanges.size();
			blankChanges = static_cast<std::size_t>(std::ranges::count_if(containerChanges, Protocol::IsBlank));
			containersAuthored.clear();
			builtHolders.clear();
			builtStock.Rebuild(containerChanges);
			for (const auto& change : containerChanges) {
				++containersAuthored[change.playerId];
				if (!Protocol::IsBuiltHolder(change.change)) {
					continue;
				}
				// Named since its last emptying (builtGone): its next one is still to number.
				if (change.change.item == Protocol::CONTAINER_EMPTIED) {
					builtHolders.erase({ change.change.builder, change.change.container });
				} else {
					builtHolders.insert({ change.change.builder, change.change.container });
				}
			}
			for (const auto& contents : saved->builtContents) {
				builtStock.Restore(contents);  // (over what the numbered changes there add up to)
				builtHolders.insert({ contents.builder, contents.refId });
			}
			stories.RestorePicks(std::move(saved->storyPicks));
			stories.RestorePrints(saved->storyPrints);
			stories.RestoreAside(std::move(saved->storyAside));
			for (std::size_t i = 0; i < saved->pickedUp.size(); ++i) {
				pickedUp.emplace(saved->pickedUp[i], i < saved->pickers.size() ? saved->pickers[i] : 0);
			}
			for (const auto& state : saved->refStates) {
				refStates[state.refId] = state;
			}
			wentBack = saved->wentBack;
			wentBackBeyond = saved->wentBackBeyond;
			for (const auto& trap : saved->traps) {
				auto& kept = traps[trap.refId];
				if (Protocol::TrapSupersedes(trap.state, kept.refId != 0 ? std::optional{ kept.state } : std::nullopt)) {
					kept = trap;
				}
			}
			// What no game in play reports goes (StageAuthority::KeptOnLoad: an older server took any stage and kept it).
			questStages.clear();
			questStageKeys.clear();
			storyStagesKept.clear();
			std::size_t questStagesLeftOut = 0;
			for (const auto& stage : saved->questStages) {
				if (StageAuthority::Judge(questOf(stage.quest), stage.stage, true) == StageAuthority::Refusal::kNotOfficial) {
					storyStagesKept.push_back(stage);  // a quest mod's: again the session's once a plan has the quest
					continue;
				}
				if (!StageAuthority::KeptOnLoad(questOf(stage.quest), stage.stage)) {
					++questStagesLeftOut;
					continue;
				}
				questStages.push_back(stage);
				questStageKeys.insert(questKey(stage));
			}
			if (!storyStagesKept.empty()) {
				log(std::format("server: the saved session has {} stage(s) of quest mods' quests; kept aside until a plan shares them", storyStagesKept.size()));
			}
			if (questStagesLeftOut != 0) {
				log(std::format("server: the saved session had {} quest stage(s) no game in play reports (a developer's quickstart, the opening, a quest that "
				                "isn't shared by its stages); left out",
					questStagesLeftOut));  // the file keeps them until the session's next save; each load leaves them out again
			}
			questAliasDeaths.Restore(saved->questAliasDeaths, saved->hostQuestAliasDeaths);
			worldTime = saved->worldTime;
			for (const auto& [ref, flags] : saved->markers) {
				markers[ref] = flags;
			}
			for (const auto& item : saved->workshopItems) {
				workshop.Restore(item);
			}
			{
				std::vector<WaitingBuilds::Entry> waiting;
				for (const auto& kept : saved->waiting) {
					WaitingBuilds::Entry entry;
					entry.request = kept.request;
					entry.original = kept.original;
					entry.asker = { kept.request.playerId, 0, kept.original.seq };
					if (entry.IsBuild()) {
						entry.piece = { kept.request.playerId, kept.request.target, kept.character };
					} else if (entry.request.op == Protocol::WorkshopRequestOp::kWire) {
						entry.from = { kept.fromPlayer, kept.request.wireFrom, kept.fromCharacter };
						entry.to = { kept.toPlayer, kept.request.wireTo, kept.toCharacter };
					} else {
						entry.from = { kept.fromPlayer, kept.request.target, kept.fromCharacter };
					}
					entry.mayHaveRun = (kept.flags & Protocol::KeptWaiting::kMayHaveRun) != 0;
					entry.gone = (kept.flags & Protocol::KeptWaiting::kGone) != 0;
					waiting.push_back(entry);
				}
				std::vector<WaitingBuilds::Owed> owed;
				for (const auto& kept : saved->waitingOwed) {
					owed.push_back({ { kept.player, kept.piece.refId, kept.character }, kept.piece.workshop, kept.piece.base, kept.piece.position, kept.piece.rotation, kept.piece.made,
						kept.piece.state == Protocol::WaitingPiece::State::kGone });
				}
				// The host's game's player ID is its identity's, known before it is back (no friend is let in before it: REJECT_HOST_NOT_READY).
				if (const auto host = options.hostIdentity != 0 ? identities.find(options.hostIdentity) : identities.end(); host != identities.end()) {
					hostsPlayerId = host->second;
				}
				const auto dropped = saved->waitingUnread + waitingBuilds.Restore(saved->waitingNumber, std::move(waiting), std::move(owed));
				if (dropped != 0) {
					log(std::format("server: {} waiting request(s) in the saved session can't be read or done; left out", dropped));
				}
			}
			for (const auto& drop : saved->drops) {
				drops.Restore(drop);
			}
			// A gift whose container the session no longer has (a file an older build wrote after its piece was scrapped) lies
			// loose where it stood, as it would have the moment the piece went (giftsHolderGone).
			for (const auto& drop : drops.All()) {
				if (drop.holder != 0 && !workshop.HolderStands(drop.holder, drop.holderBuilder)) {
					drops.Loosen(drop.holder, drop.holderBuilder, std::nullopt);
				}
			}
			// Kept whatever the rule: a run with it off leaves the book alone (every game keeps its own copy, and nothing asks
			// the book) and saves it again, so turning it on later finds each container's keeper and the moves since its claim
			// as they were. Forgotten, the next listing would be a first claim, and its take-back (StorageBook::BeforeClaim)
			// would take out of the host's chest everything friends put in it while the host kept it.
			for (const auto& owner : saved->storageOwners) {
				storage.Restore(owner);  // closed to friends until the host's game lists it again
			}
			for (const auto& reversal : saved->storageReversals) {
				storage.Restore(reversal, containerChanges.size());  // none undone twice after a restart
			}
			// The pile's book, whatever the rule, as the owners: with it off what is a friend's goes back to them (pileWork).
			if (saved->HasPile()) {
				const auto keeper = std::ranges::find_if(saved->storageOwners, [](const Protocol::StorageOwner& a_owner) { return a_owner.ownerId != 0; });
				pile.Restore(keeper != saved->storageOwners.end() ? keeper->ownerId : 0, saved->pileMarks, saved->pile, saved->pileRecords, containerChanges);
				for (const auto& record : saved->pileRecords) {
					storage.RestoreShort({ record.index, record.shortPlayer, record.shortCount });
				}
				options.rules.storageKept = true;  // with the rule off too: shares go home, and loads settle (SessionRules::storageKept)
			}
			for (const auto& destruction : saved->destructions) {
				destructions[destruction.refId] = destruction;
			}
			for (const auto& place : saved->objectPlaces) {
				objectPlaces.Rested(place);
			}
			for (const auto& identity : saved->npcIdentities) {
				if (!SharedRoll::RolledByGlobals(identity.refId) && (identity.flags & Protocol::NpcIdentity::kVendorFactions) == 0) {  // an older build's entry of Curie goes (handleNpcIdentity)
					npcIdentities[identity.refId] = identity;
				}
			}
			for (const auto& life : saved->rollLives) {
				rollLives[life.refId] = life.lives;
			}
			sessionLevel = saved->npcLevel;
			sessionLegendary = saved->legendaryMult;
			log(std::format("server: loaded the saved session ({} dead ({} by the host's game), {} loot changes, {} built, {} scrapped, {} lost by their builders, {} items dropped for others, {} NPC rolls, NPC level {}, legendary x{:.3f})",
				deadActors.size(), hostDeaths.size(), containerChanges.size(), workshop.Built().size(), workshop.Scraps().size(), workshop.LostCount(), drops.LyingCount(), npcIdentities.size(), sessionLevel, sessionLegendary / 1000.0));
			noteFill(kDeaths, deadActors.size());
			noteFill(kPickups, pickedUp.size());
			noteFill(kRefStates, refStates.size());
			noteFill(kTraps, traps.size());
			noteFill(kQuestStages, questStages.size());
			noteFill(kContainers, changesUsed());
			noteFill(kDestructions, destructions.size());
		}
	}
	// Counts every change to what is saved, so one that leaves the counts as they were (a door closed again, a
	// settlement object moved) is saved too. The time of day isn't counted: it changes every second, and is
	// written with any other change, on the host's game saves and when the server stops.
	std::uint64_t revision = 0;
	std::uint64_t lastSavedRevision = 0;
	// A save that failed is tried again on its own, with a growing wait, whether or not anything else changed since:
	// the time of day alone is never a change, so a save the host's game asked for would otherwise be lost.
	SaveRetry  saveRetry{ options.saveInterval };
	const auto touched = [&] { ++revision; };
	// Whether the file at sessionPath is this session's to replace: not one kept before a session that began unsaved.
	bool       fileIsOurs = options.saveSession;
	const auto snapshotNow = [&] {
		SessionFile::Snapshot snapshot;
		snapshot.contentHash = sessionContentHash;
		snapshot.sessionId = sessionId;
		snapshot.nextId = nextId;
		for (const auto& [identity, id] : identities) {
			snapshot.identities.emplace_back(identity, id);
		}
		snapshot.accountSalt = accountSalt;
		snapshot.accounts.assign(boundAccounts.begin(), boundAccounts.end());
		std::ranges::sort(snapshot.accounts);  // the same session, the same file
		snapshot.builders.assign(builders.begin(), builders.end());
		std::ranges::sort(snapshot.builders);
		snapshot.deadActors.assign(deadActors.begin(), deadActors.end());
		snapshot.healable.assign(healable.begin(), healable.end());
		snapshot.hostDeaths.assign(hostDeaths.begin(), hostDeaths.end());
		// The same session, the same file.
		std::ranges::sort(snapshot.deadActors);
		std::ranges::sort(snapshot.healable);
		std::ranges::sort(snapshot.hostDeaths);
		snapshot.containerChanges = containerChanges;
		for (const auto& [ref, picker] : pickedUp) {
			snapshot.pickedUp.push_back(ref);
			snapshot.pickers.push_back(picker);
		}
		for (const auto& [id, state] : refStates) {
			snapshot.refStates.push_back(state);
		}
		snapshot.wentBack = wentBack;
		snapshot.wentBackBeyond = wentBackBeyond;
		for (const auto& [id, trap] : traps) {
			snapshot.traps.push_back(trap);
		}
		snapshot.questStages = questStages;
		snapshot.questStages.insert(snapshot.questStages.end(), storyStagesKept.begin(), storyStagesKept.end());
		snapshot.questAliasDeaths = questAliasDeaths.Keys();
		snapshot.hostQuestAliasDeaths = questAliasDeaths.HostsOwn();
		snapshot.worldTime = worldTime;
		for (const auto& [ref, flags] : markers) {
			snapshot.markers.emplace_back(ref, flags);
		}
		workshop.ForEachKept([&](const WorkshopStore::Key&, const Protocol::WorkshopItem& a_item) { snapshot.workshopItems.push_back(a_item); });
		snapshot.waitingNumber = waitingBuilds.LastNumber();
		for (const auto& entry : waitingBuilds.Entries()) {
			snapshot.waiting.push_back({ entry.request, entry.original, entry.piece.character, entry.from.character, entry.to.character, entry.from.player, entry.to.player,
				static_cast<std::uint8_t>((entry.sent || entry.mayHaveRun ? Protocol::KeptWaiting::kMayHaveRun : 0) | (entry.gone ? Protocol::KeptWaiting::kGone : 0)) });
		}
		for (const auto& owed : waitingBuilds.AllOwed()) {
			snapshot.waitingOwed.push_back({ owed.piece.player, owed.piece.character,
				{ owed.piece.ref, owed.gone ? Protocol::WaitingPiece::State::kGone : Protocol::WaitingPiece::State::kMade, owed.workshop, owed.base, owed.position, owed.rotation, owed.made } });
		}
		snapshot.drops = drops.All();
		snapshot.storageOwners = storage.ClaimedAgain();
		for (const auto& owner : storage.Owners()) {
			snapshot.storageOwners.push_back(owner);
		}
		// Those given back and not claimed since go with them (no owner), so a restart still knows where each one's moves
		// as nobody's begin (StorageBook::Release).
		for (const auto& given : storage.GivenBack()) {
			snapshot.storageOwners.push_back(given);
		}
		snapshot.storageReversals = storage.Reversals();
		if (!pile.Empty()) {
			snapshot.pileMarks = pile.Marks();
			snapshot.pile = pile.Entries();
			auto records = pile.Records();
			for (const auto& told : storage.Shortfalls()) {
				auto& record = records[told.index];
				record.index = told.index;
				record.shortPlayer = told.player;
				record.shortCount = told.missing;
			}
			for (auto& [index, record] : records) {
				snapshot.pileRecords.push_back(std::move(record));
			}
		}
		for (const auto& [id, destruction] : destructions) {
			snapshot.destructions.push_back(destruction);
		}
		snapshot.objectPlaces = objectPlaces.All();
		for (const auto& [ref, identity] : npcIdentities) {
			if (!Protocol::IsSpawnRef(ref) && !(identity.mask == 0 && (identity.flags & Protocol::NpcIdentity::kVendorFactions) != 0)) {  // a spawn ends with the run, a vendor list is said again
				snapshot.npcIdentities.push_back(identity);
			}
		}
		std::ranges::sort(snapshot.npcIdentities, {}, &Protocol::NpcIdentity::refId);  // the same session, the same file
		for (const auto& [ref, lives] : rollLives) {
			snapshot.rollLives.push_back({ ref, lives });
		}
		std::ranges::sort(snapshot.rollLives, {}, &Protocol::RollLife::refId);
		for (const auto& piece : builtStock.Summed()) {
			for (auto& contents : builtStock.Packets(piece, piece.first, static_cast<std::uint32_t>(containerChanges.size()))) {
				snapshot.builtContents.push_back(std::move(contents));
			}
		}
		snapshot.storyPicks = stories.MadePicks();
		snapshot.storyAside = stories.Aside();
		// ... and the version of the quests that anything here is of.
		std::unordered_set<std::uint32_t> held;
		for (const auto& stage : snapshot.questStages) {
			held.insert(stage.quest);
		}
		for (const auto& picks : snapshot.storyPicks) {
			held.insert(picks.quest);
		}
		// (A dead quest creature is of its plugin's version, and its quest may be in no plan: all of that plugin's are kept.)
		const auto ofTheDead = [&](std::uint32_t a_quest) {
			return std::ranges::any_of(snapshot.questAliasDeaths, [&](const Protocol::QuestAliasKey& a_key) { return FormIds::SamePlugin(a_key.quest, a_quest); });
		};
		for (const auto& [quest, print] : stories.Prints()) {
			if ((held.contains(quest) || ofTheDead(quest)) && snapshot.storyPrints.size() < Protocol::MAX_STORY_KEPT) {
				snapshot.storyPrints.emplace_back(quest, print);
			}
		}
		snapshot.npcLevel = sessionLevel;
		snapshot.legendaryMult = sessionLegendary;
		snapshot.plugins = sessionTable;
		return snapshot;
	};
	const auto saveSession = [&](bool a_stopping = false) {
		if (!options.saveSession || options.sessionFile.empty() || sessionContentHash == 0) {
			return true;
		}
		const auto snapshot = snapshotNow();
		const auto saved = revision;
		if (!fileIsOurs) {
			fileIsOurs = SessionFile::SetEarlierAside(sessionPath, [&](const std::string& a_line) { log("server: " + a_line); });
		}
		if (!fileIsOurs || !SessionFile::Save(sessionPath, snapshot, [&](const std::string& a_line) { log("server: " + a_line); })) {
			if (saveRetry.Failed(Clock::now()) && !a_stopping) {  // (stopping says its own line)
				log(std::format("server: could not save the session to {}; trying again until it works", sessionPath.filename().string()));
			}
			return false;  // tried again once the wait is over
		}
		if (saveRetry.Succeeded()) {
			log("server: the session is saved again");
		}
		lastSavedRevision = saved;
		return true;
	};
	Clock::time_point nextSave = Clock::now() + options.saveInterval;

	// The copies the host's saves asked for (KeepCopy). One whose moment never comes (the host's connection went) is given up:
	// a copy without the host's last moves would hand them out twice. That save then has none, and loading it carries on.
	constexpr auto COPY_WITHIN = std::chrono::seconds{ 10 };
	std::vector<std::pair<CopyRequest, Clock::time_point>> copiesOwed;
	const auto keepCopies = [&](Clock::time_point a_now) {
		for (auto& request : TakeCopyRequests()) {
			copiesOwed.emplace_back(std::move(request), a_now);
		}
		std::erase_if(copiesOwed, [&](auto& a_owed) {
			auto& [request, since] = a_owed;
			const auto host = std::ranges::find_if(players, [](const auto& a_entry) { return a_entry.second.local && a_entry.second.welcomed; });
			if (host == players.end() || host->second.hostInfoAsks < request.after) {
				if (a_now - since < COPY_WITHIN) {
					return false;
				}
				log("server: the save has no copy of the session: the host's game was not heard after it");
				return true;
			}
			if (!options.saveSession || sessionContentHash == 0) {
				return true;
			}
			try {
				const auto began = std::chrono::steady_clock::now();
				request.info.made = SessionBack::NextMade(SessionBack::List(request.folder, request.dev),
					static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count()));
				const auto bytes = SessionBack::Write(request.folder, request.dev, request.info, snapshotNow());
				const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
				if (bytes == 0) {
					log("server: the save's copy of the session could not be written; loading that save later carries on");
					return true;
				}
				const auto pruned = SessionBack::Prune(request.folder, request.dev, [&](const std::string& a_save) {
					std::error_code error;
					return std::filesystem::exists(request.saves / (a_save + ".fos"), error);
				});
				log(std::format("server: a copy of the session is kept with the save ({:016X}, {} KB in {} ms; {} older removed)", request.info.key, (bytes + 1023) / 1024, took, pruned));
			} catch (const std::exception& e) {
				log(std::format("server: the save's copy of the session: {}", e.what()));
			}
			return true;
		});
	};

	// The host's game loaded a save in the middle of hosting (CheckBack). It costs this thread about what a save's copy does.
	const auto checkBack = [&] {
		const auto check = TakeBackCheck();
		if (!check) {
			return;
		}
		bool        differs = false;
		std::string why;
		try {
			if (!options.saveSession || sessionContentHash == 0) {
				why = "the session is not kept";
			} else {
				differs = SessionBack::Compare(check->folder, check->dev, check->character, check->key, snapshotNow(), options.hostIdentity, [] { return std::uint64_t{ 1 }; }, why).has_value();
			}
		} catch (const std::exception&) {
			why = "the copy could not be read";  // (what() may have the path)
		}
		log(differs ? std::string{ "server: the save loaded while hosting is behind the session" } : std::format("server: the save loaded while hosting needs no notice: {}", why));
		AnswerBack(check->key, differs);
	};

	const auto resetWorld = [&] {
		deadActors.clear();
		healable.clear();
		hostDeaths.clear();
		containerChanges.clear();
		blankChanges = 0;
		changesReadBack.reset();
		containersAuthored.clear();
		builtHolders.clear();
		builtStock.Clear();
		deathPositions.clear();
		restFrom.clear();
		diedAt.clear();
		pickedUp.clear();
		refStates.clear();
		wentBack = 0;
		wentBackBeyond = 0;
		traps.clear();
		actorOwners.clear();
		companionBook.Clear();
		attackBook.Clear();
		benchNumbers.Clear();
		settlerRoster.Clear();
		takenPieces.Clear();
		rewardLedger.Clear();
		rewardGate.Clear();
		workshopPace.Clear();
		waitingBuilds.Clear();
		askedLive.clear();
		destructions.clear();
		objectPlaces.Clear();
		spawns.clear();
		spawnOrder.clear();
		questAliasDeaths.Clear();
		loans.clear();
		frameKits.clear();
		npcEquipment.clear();
		npcSeats.Clear();
		seatsFullLogged = false;
		npcSpots.clear();
		npcBuilds.Clear();
		npcNames.Clear();
		buildsFullLogged = false;
		buildsRefusedSaid.clear();
		npcHealths.Clear();
		takeoverWords.Clear();
		npcIdentities.clear();
		vendorOwn.clear();
		rollsFullLogged = false;
		rollLives.clear();
		sessionLevel = 0;
		sessionLegendary = 0;
		workshop.Clear();
		drops.Clear();
		storage.Clear();
		pile.Clear();
		pileDone = 0;
		pileWaiting.clear();
		pileReleasing.clear();
		benchLinks.clear();
		storageGivenBack.clear();
		questStages.clear();
		questStageKeys.clear();
		storyStagesKept.clear();
		storyStagesTold.clear();
		stories.RestorePicks({});
		stories.RestorePrints({});
		stories.RestoreAside({});
		storyPicksTold.clear();
		terminalChoices = {};  // the new session's terminals are untouched; a rejoining maker keeps their player number
		worldTime.reset();
		clockPace.Forget();
		markers.clear();
		hostHadAlive.clear();
		nearFullLogged = {};
		fullLogged = {};
		// What each player added to the old session's tables is gone with it.
		for (auto& [key, budget] : budgets) {
			budget.added = {};
			budget.shareLogged = {};
			budget.markersAdded = 0;
			budget.placedObjects.clear();
		}
		sessionId = NewSessionId();
		sessionTable.clear();  // the next arrival's load order numbers the new session
		++sessionTableVersion;
		touched();
	};

	const auto send = [&](ConnectionKey a_key, const std::vector<std::uint8_t>& a_packet, bool a_reliable) {
		const auto transport = static_cast<std::size_t>(a_key >> 32);
		if (transport < transports.size()) {
			transports[transport]->Send(static_cast<PeerId>(a_key), a_packet, a_reliable);
		}
	};

	// A connection that counted as not yet in (JoinGuard::MayConnect) stops counting: welcomed, or gone.
	const auto settle = [&](Player& a_player) {
		if (std::exchange(a_player.guardOpen, false)) {
			joinGuard.OnSettled(a_player.source);
		}
	};

	const auto disconnect = [&](Player& a_player) {
		a_player.kicked = true;
		const auto transport = static_cast<std::size_t>(a_player.key >> 32);
		transports[transport]->Disconnect(static_cast<PeerId>(a_player.key));
	};

	const auto describe = [&](ConnectionKey a_key) {
		return transports[static_cast<std::size_t>(a_key >> 32)]->Describe(static_cast<PeerId>(a_key));
	};

	// A player's connection stops using their budget (it is kept for when they come back).
	const auto unbindBudget = [&](Player& a_player) {
		if (const auto it = budgets.find(a_player.budgetKey); a_player.budgetKey != BudgetKey{} && it != budgets.end()) {
			--it->second.connections;
			it->second.lastSeen = Clock::now();
		}
		a_player.budgetKey = {};
	};

	// The player's connection uses the budget kept under a_key from now on: a fresh one the first time.
	const auto bindBudget = [&](Player& a_player, BudgetKey a_key) {
		if (a_player.budgetKey == a_key) {
			return;
		}
		unbindBudget(a_player);
		auto it = budgets.find(a_key);
		if (it == budgets.end()) {
			if (budgets.size() >= MAX_BUDGET_KEYS) {
				// The one unused longest goes. There is always one: far fewer connections are let in.
				auto oldest = budgets.end();
				for (auto entry = budgets.begin(); entry != budgets.end(); ++entry) {
					if (entry->second.connections == 0 && (oldest == budgets.end() || entry->second.lastSeen < oldest->second.lastSeen)) {
						oldest = entry;
					}
				}
				if (oldest != budgets.end()) {
					budgets.erase(oldest);
				}
			}
			it = budgets.emplace(a_key, Budget{}).first;
		}
		++it->second.connections;
		it->second.lastSeen = Clock::now();
		a_player.budgetKey = a_key;
	};

	// Looked up on every use. A connection's budget is never forgotten while it is connected, so this
	// only makes one if something went wrong.
	const auto budgetOf = [&](Player& a_player) -> Budget& {
		const auto [it, added] = budgets.try_emplace(a_player.budgetKey);
		if (added) {
			it->second.connections = 1;
		}
		return it->second;
	};

	// Sends to every welcomed player except a_except (0 = nobody excepted).
	const auto broadcast = [&](const std::vector<std::uint8_t>& a_packet, bool a_reliable, ConnectionKey a_except) {
		std::exception_ptr failed;  // one it can't be sent to keeps it from nobody else
		for (const auto& [key, other] : players) {
			if (key != a_except && other.welcomed) {
				try {
					send(key, a_packet, a_reliable);
				} catch (...) {
					failed = std::current_exception();
				}
			}
		}
		if (failed) {
			std::rethrow_exception(failed);
		}
	};

	// The radio stations that changed, to those who have to hear it (RadioBook::Word).
	const auto tellRadio = [&](const std::vector<RadioBook::Word>& a_words) {
		const auto now = Clock::now();
		for (const auto& word : a_words) {
			for (const auto& [key, other] : players) {
				if (other.welcomed && other.id != word.except && (word.only == 0 || other.id == word.only)) {
					send(key, Protocol::Encode(radio.For(word.station, other.id, now), Protocol::MessageType::kRadio), true);
				}
			}
		}
	};

	// The session's quest aliases whose creature died (src/game/QuestAliasDeaths.h) as a_player's game hears them: the host's
	// game without its world's own (a death it reported with no friend near), as it isn't sent its own dead NPCs (hostDeaths).
	const auto aliasDeathsFor = [&](const Player& a_player) {
		return Protocol::Encode(Protocol::QuestAliasDeaths{ questAliasDeaths.For(a_player.local) });
	};
	// The list changed: every welcomed game hears it, each as it should (aliasDeathsFor).
	const auto tellAliasDeaths = [&]() {
		for (const auto& [key, other] : players) {
			if (other.welcomed) {
				send(key, aliasDeathsFor(other), true);
			}
		}
	};

	// Who may build at the host's settlements (SessionRules::whoBuilds). The host's own game always may. A friend whose game
	// gave no identity can't be told from another, so they are never a chosen one.
	const auto chosenBuilder = [&](const Player& a_player) { return a_player.helloId != 0 && builders.contains(a_player.helloId); };
	const auto mayBuild = [&](const Player& a_player) {
		if (a_player.local) {
			return true;
		}
		switch (options.rules.Clamped().whoBuilds) {
		case Protocol::BuildRule::kEveryone:
			return true;
		case Protocol::BuildRule::kChosen:
			return chosenBuilder(a_player);
		case Protocol::BuildRule::kHostOnly:
			break;
		}
		return false;
	};
	// Told to the player it is about, and to the host's own game.
	const auto tellBuildRight = [&](const Player& a_player) {
		const auto packet = Protocol::Encode(Protocol::BuildRight{ a_player.id, mayBuild(a_player), chosenBuilder(a_player) });
		for (auto& [key, other] : players) {
			if (other.welcomed && !other.kicked && (key == a_player.key || other.local)) {
				send(key, packet, true);
			}
		}
	};

	// The session's NPC level and legendary chance after the statuses of the players here (common/SessionLevel.h; not
	// a_leaving's, who is on their way out): told to everyone when either changes. Without a host game (a dedicated
	// server) the host rules have no host: the level is the highest, the legendary chance the average.
	const auto updateSessionLevel = [&](ConnectionKey a_leaving) {
		const auto rules = options.rules.Clamped();
		auto       rule = rules.npcLevel;
		auto       legendaryRule = rules.legendary;
		if (options.hostIdentity == 0) {
			if (rule == Protocol::NpcLevelRule::kHost) {
				rule = Protocol::NpcLevelRule::kHighest;
			}
			if (legendaryRule == Protocol::LegendaryRule::kHost) {
				legendaryRule = Protocol::LegendaryRule::kAverage;
			}
		}
		std::vector<SessionLevel::Player> here;
		for (const auto& [key, other] : players) {
			if (key != a_leaving && other.welcomed && other.status) {
				here.push_back({ other.status->level, other.local, other.status->legendaryMult });
			}
		}
		const auto level = SessionLevel::Next(rule, sessionLevel, here);
		const auto legendary = SessionLevel::NextLegendary(legendaryRule, sessionLegendary, here);
		if (level == sessionLevel && legendary == sessionLegendary) {
			return;
		}
		if (level != sessionLevel) {
			log(std::format("server: the session's NPC level is {} (was {}, rule {})", level, sessionLevel, SessionLevel::Name(rule)));
		}
		if (legendary != sessionLegendary) {
			log(std::format("server: the session's legendary chance is x{:.3f} (was x{:.3f}, rule {})", legendary / 1000.0, sessionLegendary / 1000.0, SessionLevel::Name(legendaryRule)));
		}
		sessionLevel = level;
		sessionLegendary = legendary;
		touched();
		broadcast(Protocol::Encode(Protocol::SessionWorld{ sessionLevel, sessionLegendary }), true, 0);
	};

	const auto welcomedCount = [&] {
		std::size_t count = 0;
		for (const auto& [key, player] : players) {
			count += player.welcomed;
		}
		return count;
	};

	const auto reject = [&](Player& a_player, std::string_view a_reason) {
		send(a_player.key, Protocol::Encode(Protocol::Reject{ std::string{ a_reason } }), true);
		disconnect(a_player);
	};

	// The host controls' state for the host's game (kHostInfo): the newest bans first.
	const auto hostInfo = [&](Protocol::HostResult a_result, Protocol::HostAction a_action) {
		Protocol::HostInfo info;
		info.locked = locked;
		info.password = !password.empty();
		info.result = a_result;
		info.action = a_action;
		info.bans = static_cast<std::uint32_t>(bans.Size());
		for (const auto& [key, player] : players) {
			if (player.awaiting && !player.kicked) {
				info.waiting.push_back({ player.askId, player.askName });
			}
		}
		std::ranges::sort(info.waiting, {}, &Protocol::HostInfo::Waiting::id);
		if (info.waiting.size() > Protocol::MAX_WAITING_SENT) {
			info.waiting.resize(Protocol::MAX_WAITING_SENT);
		}
		for (auto it = bans.Entries().rbegin(); it != bans.Entries().rend() && info.list.size() < Protocol::MAX_BANS_SENT; ++it) {
			info.list.push_back({ it->Id(), it->Alias(), it->name, it->bannedAt });
		}
		return info;
	};
	// To the host's game, if it is in the session: after any change (from its menu or the console).
	const auto tellHost = [&](Protocol::HostResult a_result, Protocol::HostAction a_action) {
		const auto packet = Protocol::Encode(hostInfo(a_result, a_action));
		for (const auto& [key, player] : players) {
			if (player.local && player.welcomed && !player.kicked) {
				send(key, packet, true);
			}
		}
	};

	// The session's load order, for the player's game to compare with its own (Protocol::LoadOrder). None before
	// anyone set it.
	const auto sendLoadOrder = [&](Player& a_player, Clock::time_point a_now) {
		if (sessionPlugins.empty()) {
			return;
		}
		a_player.loadOrderSent = a_now;
		send(a_player.key, Protocol::Encode(Protocol::LoadOrder{ sessionPlugins, options.ignoredPlugins }), true);
	};

	// Counts an event against the player's budget. A flooding player loses the excess (logged once).
	const auto allowEvent = [&](Player& a_player) {
		if (!a_player.welcomed) {
			return false;
		}
		a_player.rate.Roll(Clock::now());
		if (++a_player.rate.events <= MAX_EVENTS_PER_SECOND) {
			return true;
		}
		if (!std::exchange(budgetOf(a_player).floodLogged, true)) {
			log(std::format("server: player {} sends too many events; dropping some", a_player.id));
		}
		return false;
	};

	// Spends one from a joiner's own rate budget (kept across rejoins: see Budget) and all joiners': false
	// when either is empty.
	const auto spend = [&](Player& a_player, TokenBucket RateBudget::*a_kind, Clock::time_point a_now) {
		return (budgetOf(a_player).rates.*a_kind).Take(a_now) && (joinersBudget.*a_kind).Take(a_now);
	};

	// Whether the player's budget has a world state for them now.
	const auto worldStateReady = [&](Player& a_player) {
		auto&      budget = budgetOf(a_player);
		const auto now = Clock::now();
		if (budget.worldStateRefill == Clock::time_point{}) {
			budget.worldStateRefill = now;
		}
		const auto elapsed = std::chrono::duration<double>(now - budget.worldStateRefill).count();
		const auto refill = std::chrono::duration<double>(options.worldStateRefill).count();
		budget.worldStateTokens = (std::min)(WORLD_STATE_BUCKET, budget.worldStateTokens + (refill > 0.0 ? elapsed / refill : WORLD_STATE_BUCKET));
		budget.worldStateRefill = now;
		return budget.worldStateTokens >= 1.0;
	};

	// Counts a world state the player gets (a hello, or kRequestWorldState after a load) against their budget.
	const auto allowWorldState = [&](Player& a_player) {
		if (!worldStateReady(a_player)) {
			return false;
		}
		budgetOf(a_player).worldStateTokens -= 1.0;
		return true;
	};

	// Whether a_player's game may add one more entry to a_table this run. Everyone but the host's own
	// game has a share of each table, kept in their budget, so one player (or a reconnect under a new
	// identity) can't fill a table for everyone. Logged once per player and table.
	const auto withinShare = [&](Player& a_player, Table a_table) {
		auto& budget = budgetOf(a_player);
		if (a_player.local) {
			return true;
		}
		const auto share = a_table == kContainers   ? options.maxContainerChangesPerPlayer :
		                   a_table == kWorkshop     ? options.maxWorkshopItemsPerPlayer :
		                   a_table == kObjectPlaces ? ObjectMovers::PlacesShare(options.maxObjectPlacesPerPlayer, maxObjectPlaces) :
		                                              options.maxWorldEntriesPerPlayer;
		if (budget.added[a_table] < share) {
			return true;
		}
		if (!std::exchange(budget.shareLogged[a_table], true)) {
			log(std::format("server: player {} has added {} {} entries this run, their share; no more of theirs are kept", a_player.id, budget.added[a_table], TABLE_NAMES[a_table]));
		}
		return false;
	};

	const auto sendMarkers = [&](ConnectionKey a_to) {
		Protocol::MarkersFound batch;
		for (const auto& [ref, flags] : markers) {
			batch.markers.push_back({ ref, flags });
			if (batch.markers.size() == Protocol::MAX_MARKERS_PER_PACKET) {
				send(a_to, Protocol::Encode(batch, Protocol::MessageType::kMarkersFound), true);
				batch.markers.clear();
			}
		}
		if (!batch.markers.empty()) {
			send(a_to, Protocol::Encode(batch, Protocol::MessageType::kMarkersFound), true);
		}
	};

	// Sends the session's world state in chunks. Container changes before a_containerFrom are
	// already in the receiver's world.
	// Built holders (Protocol::ContainerChange::builder). The key a player's change names a piece by, as the session keeps it:
	// their own piece (named by their own player id) under the key the piece is kept under (WorkshopStore::BuilderOf: a
	// builder id when it is kept apart), a copy's under the key the session keeps the piece under, which their game's copy
	// was keyed by. 0: nothing they may change (a piece of another world of theirs, or one the session doesn't keep as built:
	// scrapped, or lost, its builder's world lacking it, which took every copy of it out too: WorkshopStore::Gone).
	const auto builtHolderKey = [&](const Player& a_player, const Protocol::ContainerChange& a_change) -> std::uint32_t {
		if (a_change.builder == a_player.id) {
			return workshop.BuilderOf(a_player.id, a_player.characterKnown ? drops.CharacterOf(a_player.id) : 0, a_change.container);
		}
		if (a_change.builder == Protocol::BUILT_ELSEWHERE || WorkshopStore::PlayerOf(a_change.builder) == a_player.id) {
			return 0;
		}
		return workshop.Built().contains({ a_change.builder, a_change.container }) ? a_change.builder : 0;
	};
	// A numbered change as a_to's game is told it: a built holder's key as WorkshopStore::BuilderFor names it to them (their
	// own piece in the world they play as their own player id). Anything else as it is.
	const auto builderFor = [&](const WorkshopStore::Key& a_key, const Player& a_to) {
		return workshop.BuilderFor(a_key, a_to.id, a_to.characterKnown ? drops.CharacterOf(a_to.id) : 0);
	};
	const auto containerChangeFor = [&](const Protocol::IndexedContainerChange& a_change, const Player& a_to) {
		auto out = a_change;
		if (Protocol::IsBuiltHolder(out.change)) {
			out.change.builder = builderFor({ out.change.builder, out.change.container }, a_to);
		}
		return out;
	};

	// A drop as a_to's game is told it: a gift in a container a player built (Protocol::DroppedItem::holderBuilder) names the
	// piece by its key as it is to them, as a container change at it does (containerChangeFor). Anything else as it is.
	const auto dropFor = [&](const Protocol::DroppedItem& a_drop, const Player& a_to) {
		auto out = a_drop;
		if (out.holderBuilder != 0) {
			out.holderBuilder = workshop.BuilderFor({ out.holderBuilder, out.holder }, a_to.id, a_to.characterKnown ? drops.CharacterOf(a_to.id) : 0);
		}
		return out;
	};
	// kDropPlaced to a_to, and to every welcomed player but a_except: a gift in a built container told each as its key is to them.
	const auto sendDrop = [&](const Player& a_to, const Protocol::DroppedItem& a_drop) {
		send(a_to.key, Protocol::Encode(dropFor(a_drop, a_to), Protocol::MessageType::kDropPlaced), true);
	};
	const auto broadcastDrop = [&](const Protocol::DroppedItem& a_drop, ConnectionKey a_except) {
		if (a_drop.holderBuilder == 0) {
			broadcast(Protocol::Encode(a_drop, Protocol::MessageType::kDropPlaced), true, a_except);
			return;
		}
		for (const auto& [key, other] : players) {
			if (key != a_except && other.welcomed) {
				sendDrop(other, a_drop);
			}
		}
	};

	// A trade (Protocol::Trade) to one of the two it is between, as kept.
	const auto sendTrade = [&](const Player& a_to, const Protocol::DroppedItem& a_drop) {
		send(a_to.key, Protocol::Encode(Protocol::Trade{ a_drop.receiverId, a_drop }, Protocol::MessageType::kTrade), true);
	};
	// What lies in the session now, told to everyone who may take it: a drop or a gift to every player, a trade to its giver and
	// its receiver alone (a_except as broadcast's).
	const auto announceDrop = [&](const Protocol::DroppedItem& a_drop, ConnectionKey a_except) {
		if (a_drop.receiverId == 0) {
			broadcastDrop(a_drop, a_except);
			return;
		}
		for (const auto& [key, other] : players) {
			if (key != a_except && other.welcomed && DropStore::MayTake(a_drop, other.id)) {
				sendTrade(other, a_drop);
			}
		}
	};
	// A trade that waits no more, to the two it was between.
	const auto tradeGone = [&](const Protocol::DropGone& a_gone, std::uint32_t a_owner, std::uint32_t a_receiver) {
		for (const auto& [key, other] : players) {
			if (other.welcomed && (other.id == a_owner || other.id == a_receiver)) {
				send(key, Protocol::Encode(a_gone), true);
			}
		}
	};

	const auto sendWorldState = [&](ConnectionKey a_to, std::uint32_t a_containerFrom) {
		sendMarkers(a_to);
		// The spent traps before the world state that ends the catching up, so a game holds the whole list by then.
		Protocol::TrapStates spent;
		for (const auto& [id, trap] : traps) {
			spent.traps.push_back(trap);
			if (spent.traps.size() == Protocol::MAX_TRAPS_PER_PACKET) {
				send(a_to, Protocol::Encode(spent), true);
				spent.traps.clear();
			}
		}
		if (!spent.traps.empty()) {
			send(a_to, Protocol::Encode(spent), true);
		}
		// The quest aliases whose creature died, even none, ahead of the quest stages a catch-up starts their quests
		// again with: the game's new creature of one is killed, not shared (src/game/QuestAliasDeaths.h), and one of any
		// alias waits for this list after a welcome or a load. The host's game's without its world's own (aliasDeathsFor).
		const auto receiver = players.find(a_to);
		const bool toHost = receiver != players.end() && receiver->second.local;
		send(a_to, Protocol::Encode(Protocol::QuestAliasDeaths{ questAliasDeaths.For(toHost) }), true);
		// Not the host's own game's deaths to that game (hostDeaths): its save has each one dead, or, from before the kill,
		// alive, and then it is alive for the session again.
		const auto receiverId = receiver != players.end() ? receiver->second.id : 0;
		const auto sent = [&](std::uint32_t a_ref) { return !toHost || !hostDeaths.contains(a_ref); };
		// Deaths with a known place go first, one by one with the place; the list that follows then finds
		// them already dead, so each copy lies where the killer saw it fall.
		std::size_t placed = 0;
		for (const auto& [refId, at] : deathPositions) {
			if (!sent(refId)) {
				continue;
			}
			if (placed++ >= MAX_DEATH_POSITIONS_SENT) {
				break;
			}
			send(a_to, Protocol::Encode(Protocol::ActorDeath{ refId, 0, false, at[0], at[1], at[2] }, Protocol::MessageType::kActorDied), true);
		}
		std::vector<std::uint32_t> dead;
		dead.reserve(deadActors.size());
		for (const auto ref : deadActors) {
			if (sent(ref)) {
				dead.push_back(ref);
			}
		}
		// Not the receiver's own pickups: their game has those already, in an inventory or dropped again where they lie now
		// (as the same reference, for a plugin's persistent item), and would take a dropped one away as a friend's pickup.
		// A save from before they picked one up has it lying where it was placed: theirs to pick up again.
		std::vector<std::uint32_t> picked;
		picked.reserve(pickedUp.size());
		for (const auto& [ref, picker] : pickedUp) {
			if (picker == 0 || picker != receiverId) {  // an unknown picker is never the receiver, even one not found (0)
				picked.push_back(ref);
			}
		}
		std::vector<Protocol::RefState>  states;
		for (const auto& [id, state] : refStates) {
			// A lock the session went back to: the host's own game loaded the save, which has it as it was in that world.
			if (state.mark == Protocol::RefState::kWentBack && toHost) {
				continue;
			}
			states.push_back(state);
			if (state.mark != Protocol::RefState::kWentBack) {
				states.back().mark = Protocol::RefState::kPlain;  // the session's own note
			}
		}
		// A player whose save has more of the session's container changes than we do: the last ones were never
		// written (the host's game quit between saves). Our next ones take those numbers; the player's game
		// sees in the world state where our table ends.
		if (a_containerFrom > containerChanges.size() && !std::exchange(aheadLogged, true)) {
			log(std::format("server: {} has container changes up to #{}, the session only {}; the last ones weren't saved", describe(a_to), a_containerFrom,
				containerChanges.size()));
		}
		std::size_t containerFrom = (std::min<std::size_t>)(a_containerFrom, containerChanges.size());
		// A game this run hasn't sent a world state counts the session's changes from the last run (its world, or its save):
		// past what the file had, those numbers were lost with that run, and this run gave them to its own changes. Its count
		// goes back to the file's end: an empty answer there first (ContainerLedger::Ledger::OnChunk counts again from an
		// answer below what was asked that has nothing), then this run's changes from there. A game that rejoins without
		// loading anything kept counting while the host's game restarted, and would miss the host's changes made first.
		const auto identity = receiver != players.end() ? receiver->second.helloId : 0;
		if (identity != 0 && countedThisRun.insert(identity).second && changesReadBack && a_containerFrom > *changesReadBack &&
			containerChanges.size() > *changesReadBack) {
			containerFrom = *changesReadBack;
			Protocol::WorldState rewind;
			rewind.containerFirstIndex = static_cast<std::uint32_t>(containerFrom);
			send(a_to, Protocol::Encode(rewind), true);
			log(std::format("server: {} counts container changes up to #{} from before the restart; the file had {}, and this run numbered {} since: sent again from #{}",
				describe(a_to), a_containerFrom, *changesReadBack, containerChanges.size() - *changesReadBack, containerFrom));
		}

		const auto slice = [](const auto& a_list, std::size_t a_offset, std::size_t a_from = 0) {
			using T = typename std::decay_t<decltype(a_list)>::value_type;
			const auto begin = (std::min)(a_list.size(), a_from + a_offset);
			const auto end = (std::min)(a_list.size(), begin + Protocol::WORLD_STATE_CHUNK);
			return std::vector<T>(a_list.begin() + begin, a_list.begin() + end);
		};

		if (receiver != players.end() && receiver->second.local) {
			if (auto marks = pile.Waiting(static_cast<std::uint32_t>(containerFrom)); !marks.empty()) {
				send(a_to, Protocol::Encode(Protocol::PileMarks{ std::move(marks) }), true);
			}
		}
		const auto longest = (std::max)({ dead.size(), containerChanges.size() - containerFrom, picked.size(), states.size(), questStages.size() });
		std::size_t offset = 0;
		do {
			Protocol::WorldState world;
			world.deadActors = slice(dead, offset);
			world.containerFirstIndex = static_cast<std::uint32_t>((std::min)(containerChanges.size(), containerFrom + offset));
			world.containerChanges = slice(containerChanges, offset, containerFrom);
			if (receiver != players.end()) {
				for (auto& change : world.containerChanges) {
					change = containerChangeFor(change, receiver->second);  // a built holder as this game knows it
				}
			}
			world.pickedUp = slice(picked, offset);
			world.refStates = slice(states, offset);
			world.questStages = slice(questStages, offset);
			// Which of these changes are the pile's, before them (at most one mark a change: a chunk's fit one packet).
			if (!world.containerChanges.empty()) {
				if (auto marks = pile.Marks(world.containerFirstIndex, world.containerFirstIndex + static_cast<std::uint32_t>(world.containerChanges.size())); !marks.empty()) {
					send(a_to, Protocol::Encode(Protocol::PileMarks{ std::move(marks) }), true);
				}
			}
			send(a_to, Protocol::Encode(world), true);
			offset += Protocol::WORLD_STATE_CHUNK;
		} while (offset < longest);
		// ... and what the pile's did in all: their world, whatever save it is of, does what differs (Protocol::PileTotals).
		if (receiver != players.end()) {
			const auto next = static_cast<std::uint32_t>(containerChanges.size());
			const auto totals = pile.Totals(receiver->second.id, receiver->second.local);
			Protocol::ForEachChunk(totals, Protocol::MAX_PILE_TOTALS, [&](auto a_begin, auto a_end, bool a_last) {
				send(a_to, Protocol::Encode(Protocol::PileTotals{ a_last, next, { a_begin, a_end } }), true);
			});
			if (totals.empty()) {
				send(a_to, Protocol::Encode(Protocol::PileTotals{ .next = next }), true);
			}
		}
		// What the pieces machines moved things in hold: the changes above don't add up to it (BuiltStock). To their builder's
		// game too, which finds out whether its own piece holds less (LootSync's Overtold).
		if (receiver != players.end()) {
			for (const auto& piece : builtStock.Summed()) {
				if (const auto builder = builderFor(piece, receiver->second); builder != Protocol::BUILT_ELSEWHERE) {
					for (const auto& contents : builtStock.Packets(piece, builder, static_cast<std::uint32_t>(containerChanges.size()), receiver->second.containersHeard)) {
						send(a_to, Protocol::Encode(contents), true);
					}
				}
			}
		}
		// Wrecks as they are, with nobody named: the receiver sets none of them off.
		Protocol::Destructions wrecks;
		for (const auto& [id, destruction] : destructions) {
			wrecks.entries.push_back(destruction);
			if (wrecks.entries.size() == Protocol::MAX_DESTRUCTION_ENTRIES) {
				send(a_to, Protocol::Encode(wrecks, Protocol::MessageType::kDestructions), true);
				wrecks.entries.clear();
			}
		}
		if (!wrecks.entries.empty()) {
			send(a_to, Protocol::Encode(wrecks, Protocol::MessageType::kDestructions), true);
		}
		// Where moved objects came to rest, with nobody named: the receiver puts each there once its game has it loaded.
		for (const auto& place : objectPlaces.All()) {
			send(a_to, Protocol::Encode(place, Protocol::MessageType::kObjectRested), true);
		}
		// The health of the NPCs hurt here, as their runners last said (NpcHealths), as live reports: the receiver's copy
		// takes it now or once loaded. Not to the game that runs the NPC: its own reading is the truth there.
		std::size_t healths = 0;
		npcHealths.ForEach([&](std::uint32_t a_ref, float a_fraction, float a_maximum) {
			const auto owner = actorOwners.find(a_ref);
			if (owner == actorOwners.end() || owner->second.playerId == receiverId || deadActors.contains(a_ref)) {
				return;
			}
			send(a_to, Protocol::Encode(Protocol::ActorHealth{ a_ref, a_fraction, 0, 0, a_maximum }, Protocol::MessageType::kActorHealth), true);
			++healths;
		});
		if (healths != 0) {
			log(std::format("server: {} told the health of {} hurt NPCs others run", describe(a_to), healths));
		}
	};

	// A player gets the world state they need (on joining, after loading a save) now if their budget
	// allows, else when it refills (the tick sends it): owed, never dropped, or their world would miss
	// what happened. Asking again while it is owed only moves where it starts.
	// After each world state, with shared storage on: which of their requests it answered, so their game settles its
	// storage moves against the last (Protocol::StorageCaughtUp).
	const auto sendCaughtUp = [&](const Player& a_player) {
		if (options.rules.KeepsStorage()) {
			send(a_player.key, Protocol::Encode(Protocol::StorageCaughtUp{ a_player.worldAsked }), true);
		}
	};

	// After a world state from a_containerFrom on, what the player's takes at storage others keep were found short of, for those
	// their world has numbered: the word of it may have been lost with their connection (StorageBook::ShortsOf).
	const auto sendShorts = [&](const Player& a_player, std::uint32_t a_containerFrom) {
		if (!options.rules.KeepsStorage()) {
			return;
		}
		for (const auto& refusal : storage.ShortsOf(a_player.id, a_containerFrom, containerChanges)) {
			send(a_player.key, Protocol::Encode(refusal), true);
		}
	};

	const auto giveWorldState = [&](Player& a_player, std::uint32_t a_containerFrom) {
		if (a_player.worldStateOwed) {
			a_player.owedFrom = (std::min)(a_player.owedFrom, a_containerFrom);
			return;
		}
		if (allowWorldState(a_player)) {
			sendWorldState(a_player.key, a_containerFrom);
			sendCaughtUp(a_player);
			sendShorts(a_player, a_containerFrom);
			a_player.worldStale = false;
			return;
		}
		a_player.worldStateOwed = true;
		a_player.owedFrom = a_containerFrom;
		log(std::format("server: player {} has asked for the world too often; sending it when their budget refills", a_player.id));
	};

	// Everything built and scrapped at settlements so far, by anyone (their builder may be gone), in
	// batches; not what the player built themselves, under their own id or a builder id of one of their characters
	// (WorkshopStore::PlayerOf). Sent on joining, and again when they load a save: the copies their game had made went
	// with the world it had before the load.
	const auto sendWorkshop = [&](const Player& a_player) {
		std::vector<Protocol::WorkshopItem> batch;
		workshop.ForEach([&](const WorkshopStore::Key& a_key, const Protocol::WorkshopItem& a_item) {
			if (WorkshopStore::PlayerOf(a_key.first) == a_player.id) {
				return;
			}
			// A piece of the host's that a friend scrapped, stored or moved while the host is away: as the others see it already.
			const auto shown = a_player.local || hostsPlayerId == 0 || WorkshopStore::PlayerOf(a_key.first) != hostsPlayerId || Protocol::IsShareableRef(a_key.second) ?
			                       std::nullopt :
			                       waitingBuilds.ShownOf(a_key.second);
			if (shown && shown->op != Protocol::WorkshopRequestOp::kMove) {
				return;
			}
			batch.push_back(a_item);
			if (shown) {
				std::ranges::copy(shown->position, batch.back().position);
				std::ranges::copy(shown->rotation, batch.back().rotation);
			}
			if (batch.size() == Protocol::MAX_ACTORS_PER_PACKET) {
				send(a_player.key, Protocol::Encode(batch), true);
				batch.clear();
			}
		});
		if (!batch.empty()) {
			send(a_player.key, Protocol::Encode(batch), true);
		}
	};

	// What the session keeps as built by the player themselves in the world their game plays now, for it to look for there
	// (WorkshopAudit): it answers with what it lacks (kReportWorkshopGone), and that goes for everyone, and with what it has
	// again of what it lacked (kLost), which comes back. Sent once their record after the welcome or a load says whose world
	// it is (the player ID is the PC's: another character's world has none of the first's pieces): a save from before a
	// piece was built has none of it.
	const auto sendOwnWorkshop = [&](const Player& a_player) {
		if (!a_player.characterKnown) {
			return;
		}
		const auto own = workshop.BuiltBy(a_player.id, drops.CharacterOf(a_player.id));
		Protocol::ForEachChunk(own, Protocol::MAX_ACTORS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			send(a_player.key, Protocol::Encode(std::vector<Protocol::WorkshopItem>(a_first, a_last), Protocol::MessageType::kOwnWorkshopItems), true);
		});
	};

	// Sends ownership changes in packets of at most MAX_ACTORS_PER_PACKET. a_to = 0: everyone.
	const auto sendOwners = [&](const std::vector<Protocol::ActorOwner>& a_owners, ConnectionKey a_to) {
		Protocol::ForEachChunk(a_owners, Protocol::MAX_ACTORS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			const auto packet = Protocol::Encode(std::vector<Protocol::ActorOwner>(a_first, a_last));
			if (a_to) {
				send(a_to, packet, true);
			} else {
				broadcast(packet, true, 0);
			}
		});
	};

	// A plugin NPC's vendor factions (protocol 86): each game says what its own scripts put an NPC in, whoever runs the NPC, and
	// every game is told the union, as the report of the game whose word changed it (that game has its own part already). The union
	// is the NPC's entry among the rolls while it holds something; an NPC with a roll is left to the roll's rules.
	const auto settleVendor = [&](std::uint32_t a_ref, std::uint32_t a_by) {
		std::vector<Protocol::FactionRank> merged;
		std::uint16_t                      chests = 0;
		if (const auto own = vendorOwn.find(a_ref); own != vendorOwn.end()) {
			for (const auto& [player, word] : own->second) {
				chests = (std::max)(chests, word.chests);
				for (const auto& entry : word.factions) {
					if (const auto it = std::ranges::find(merged, entry.faction, &Protocol::FactionRank::faction); it == merged.end()) {
						merged.push_back(entry);
					} else {
						it->rank = (std::max)(it->rank, entry.rank);
					}
				}
			}
		}
		std::ranges::sort(merged, {}, &Protocol::FactionRank::faction);
		if (merged.size() > Protocol::MAX_IDENTITY_FACTIONS) {
			merged.resize(Protocol::MAX_IDENTITY_FACTIONS);
		}
		const auto known = npcIdentities.find(a_ref);
		const bool hadVendor = known != npcIdentities.end() && known->second.mask == 0 && (known->second.flags & Protocol::NpcIdentity::kVendorFactions) != 0;
		if (known != npcIdentities.end() && !hadVendor) {
			return;
		}
		if (merged.empty() ? !hadVendor : (hadVendor && known->second.factions == merged && known->second.level == chests)) {
			return;
		}
		Protocol::NpcIdentity out;
		out.playerId = a_by;
		out.refId = a_ref;
		out.level = chests;
		out.flags = Protocol::NpcIdentity::kVendorFactions;
		out.factions = merged;
		if (merged.empty()) {
			npcIdentities.erase(a_ref);
		} else if (hadVendor || npcIdentities.size() < Protocol::MAX_SESSION_ROLLS) {
			npcIdentities[a_ref] = out;
		}
		broadcast(Protocol::Encode(out, Protocol::MessageType::kNpcIdentity), true, 0);
	};

	// What a player's game said of NPCs' vendor factions goes (they left, or their game loaded another world, which it tells
	// afresh), and the union is told again where that changed it.
	const auto forgetVendorWord = [&](std::uint32_t a_playerId) {
		std::vector<std::uint32_t> vendorRefs;
		for (auto& [ref, own] : vendorOwn) {
			if (own.erase(a_playerId) != 0) {
				vendorRefs.push_back(ref);
			}
		}
		for (const auto ref : vendorRefs) {
			settleVendor(ref, a_playerId);
			if (const auto it = vendorOwn.find(ref); it != vendorOwn.end() && it->second.empty()) {
				vendorOwn.erase(it);
			}
		}
	};

	// (An NPC nobody runs has no gear kept: its next runner reports its own.)
	const auto releaseAll = [&](std::uint32_t a_playerId) {
		forgetVendorWord(a_playerId);
		std::vector<Protocol::ActorOwner> released;
		std::erase_if(actorOwners, [&](const auto& a_entry) {
			if (a_entry.second.playerId != a_playerId) {
				return false;
			}
			released.push_back({ a_entry.first, 0 });
			npcEquipment.erase(a_entry.first);
			npcSeats.Forget(a_entry.first);
			npcHealths.Forget(a_entry.first);  // its next runner reports its own reading
			if (spawns.erase(a_entry.first) != 0) {  // nobody else's game has it to run: the others' copies go
				npcBuilds.Forget(a_entry.first);  // another creature may have its id next
				npcNames.Forget(a_entry.first);
				npcIdentities.erase(a_entry.first);
			}
			return true;
		});
		// The rolls they gave NPCs someone else runs now stay the session's, under that runner: their game was made that
		// roll (or tried), its report was refused for it, and it never reports the same again (NpcRoll::Sent). A newcomer
		// is told it as theirs; the runner's next change is the session's. Those nobody runs stay the session's too, as
		// theirs (protocol 57): the next game to meet the NPC builds it so, and its report of the same goes no further.
		for (auto& [ref, identity] : npcIdentities) {
			if (identity.playerId != a_playerId) {
				continue;
			}
			if (const auto runner = actorOwners.find(ref); runner != actorOwners.end()) {
				identity.playerId = runner->second.playerId;
			}
		}
		std::erase_if(npcIdentities, [&](const auto& a_entry) { return a_entry.second.playerId == a_playerId && Protocol::IsSpawnRef(a_entry.first); });
		sendOwners(released, 0);
	};

	// Whose companion an NPC is now (CompanionBook): each change to everyone (a_except: a key that was told already, 0:
	// nobody), and in the log.
	const auto tellCompanions = [&](const std::vector<CompanionBook::Change>& a_changes, ConnectionKey a_except) {
		for (const auto& change : a_changes) {
			switch (change.state) {
			case Protocol::CompanionState::kOwner:
				log(std::format("server: {:08X} is player {}'s companion", change.refId, change.playerId));
				break;
			case Protocol::CompanionState::kHeld:
				log(std::format("server: {:08X} is held for player {}, who left, for {} min", change.refId, change.playerId, std::chrono::duration_cast<std::chrono::minutes>(CompanionBook::HOLD).count()));
				break;
			case Protocol::CompanionState::kFree:
				log(std::format("server: {:08X} is nobody's companion now", change.refId));
				break;
			case Protocol::CompanionState::kFull:
				break;
			}
			broadcast(Protocol::Encode(change), true, a_except);
		}
	};

	// Shared storage (common/StorageBook.h): friends whose view of a container closed (its keeper's world reloaded, or they
	// left) are told so, and their game closes its menu.
	const auto tellViewsClosed = [&](const std::vector<StorageBook::Closed>& a_closed) {
		for (const auto& closed : a_closed) {
			for (const auto& [key, other] : players) {
				if (other.welcomed && other.id == closed.viewer) {
					send(key, Protocol::Encode(Protocol::StorageRefusal{ closed.container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
				}
			}
		}
	};

	// The supply lines of the workbenches a player's game keeps are forgotten as its world is (it loaded, said hello again
	// or left: StorageBook::Stale), and everyone is told; its game tells them again from its world (Storage's ReportSupply).
	const auto forgetLinks = [&](const Player& a_player) {
		for (auto it = benchLinks.begin(); it != benchLinks.end();) {
			if (storage.KeeperOf(it->first) != a_player.id) {
				++it;
				continue;
			}
			broadcast(Protocol::Encode(Protocol::BenchLinks{ it->first, {} }, Protocol::MessageType::kBenchLinks), true, a_player.key);
			it = benchLinks.erase(it);
		}
	};

	// A player's own views of storage others keep close (their world loaded: it settles before they view again).
	const auto closeOwnViews = [&](const Player& a_player) {
		for (const auto container : storage.CloseViews(a_player.id)) {
			send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
		}
	};

	// Whose game keeps storage containers, in packets. a_to = 0: everyone.
	const auto sendStorageOwners = [&](const std::vector<Protocol::StorageOwner>& a_owners, ConnectionKey a_to) {
		Protocol::ForEachChunk(a_owners, Protocol::MAX_STORAGE_OWNERS_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			const auto packet = Protocol::Encode(Protocol::StorageOwners{ { a_first, a_last } });
			if (a_to) {
				send(a_to, packet, true);
			} else {
				broadcast(packet, true, 0);
			}
		});
	};

	// ---- the one pile (common/StoragePile.h) ----

	// Friends' stashes go into the host's containers now. (What the pile's book holds is handed out whether or not they do.)
	const auto pileOn = [&] { return options.storagePile && options.rules.sharedStorage; };
	// The book of shares goes on while the session keeps storage, also with the switch off.
	const auto pileKept = [&] { return options.storagePile && options.rules.KeepsStorage(); };
	// The book is told how much of the session's log is used before it judges whether something fits: the pile may use a third
	// of it, every share's way back included, and ordinary loot always keeps the rest.
	const auto pileLog = [&] { pile.SetLog(changesUsed(), maxWorldEntries, maxWorldEntries / 3); };
	// The log has no room for a_more changes, what the shares need to come back aside.
	const auto logFull = [&](std::size_t a_more = 1) { return changesUsed() + pile.Reserved() + a_more > maxWorldEntries; };
	// What a container holds of an item, while the book of storage knows.
	const auto heldNow = [&](std::uint32_t a_container, std::uint32_t a_item) {
		return storage.Fresh(a_container) ? std::optional{ storage.Held(a_container, a_item) } : std::nullopt;
	};
	// Changes by nobody, numbered from a_first on, go to every game: the marks of those that are the pile's before them.
	const auto sendNumbered = [&](std::size_t a_first) {
		if (a_first >= containerChanges.size()) {
			return;
		}
		std::vector<std::vector<std::uint8_t>> packets;
		const auto                             marks = pile.Marks(static_cast<std::uint32_t>(a_first));
		Protocol::ForEachChunk(marks, Protocol::MAX_PILE_MARKS, [&](auto a_begin, auto a_end, bool) { packets.push_back(Protocol::Encode(Protocol::PileMarks{ { a_begin, a_end } })); });
		for (auto i = a_first; i < containerChanges.size(); ++i) {
			packets.push_back(Protocol::Encode(containerChanges[i]));
		}
		for (const auto& [key, other] : players) {
			if (other.welcomed && !other.worldStateOwed && other.waitingHello.empty()) {
				for (const auto& packet : packets) {
					send(key, packet, true);
				}
			}
		}
	};
	// One change by nobody is numbered; sendNumbered tells the games.
	const auto numberByNobody = [&](const Protocol::ContainerChange& a_change) {
		const auto index = static_cast<std::uint32_t>(containerChanges.size());
		containerChanges.push_back({ index, 0, a_change });
		if (a_change.count != 0) {
			storage.Numbered(containerChanges.back());
		}
		noteFill(kContainers, changesUsed());
		touched();
		return index;
	};

	// The book found that a player's world owes the pile more or less of an item (StoragePile::Book::Debt): the true copy follows,
	// and what nobody can pay for is logged, never taken from another player's share. sendNumbered tells the games.
	const auto pileDebt = [&](std::uint32_t a_player, std::uint32_t a_container, std::uint32_t a_item, std::int32_t a_count, std::int64_t a_unpaid) {
		if (a_unpaid != 0) {
			pileUnpaid += a_unpaid;
			touched();
			log(std::format("server: player {}'s world owes storage {:08X} {} of {:08X}, which their loaded save has again; {} of them {}", a_player, a_container,
				pile.Owes(a_player, a_container, a_item), a_item, std::abs(a_unpaid), a_unpaid > 0 ? "are not theirs or nobody's there and can't be taken back" : "that nobody could pay for are paid now"));
		}
		if (a_count != 0) {
			const Protocol::ContainerChange change{ a_container, a_item, a_count };
			log(std::format("server: player {}'s world owes storage {:08X} {} of {:08X}: {} {} the shared pile for it", a_player, a_container, pile.Owes(a_player, a_container, a_item), a_item,
				std::abs(a_count), a_count < 0 ? "come out of" : "go back into"));
			numberByNobody(change);
			pile.Fitted(change, heldNow(a_container, a_item));
		}
	};

	// The connection of the welcomed player a_id, or 0.
	const auto keyOfPlayer = [&](std::uint32_t a_id) -> ConnectionKey {
		for (const auto& [key, other] : players) {
			if (other.welcomed && !other.kicked && other.id == a_id) {
				return key;
			}
		}
		return 0;
	};

	// An ask the server dropped before it was granted: the owner's game hears it ended (kFrameReturned, ended, to it alone),
	// so it forgets the frame it was about to lend (or had answered for) and its own player may use it again.
	const auto tellAskOver = [&](const Protocol::FrameLending& a_loan) {
		if (const auto owner = keyOfPlayer(a_loan.ownerId)) {
			send(owner, Protocol::Encode(Protocol::FrameReturn{ a_loan.borrowerId, a_loan.ownerId, a_loan.spawnId, true }, Protocol::MessageType::kFrameReturned), true);
		}
	};

	// Loans a_ends picks end: a lent one with kFrameReturned (ended) to everyone, so the owner's game shows its frame where
	// it stood; one only asked for with a refusal to whoever asked, when they are still here, and its end to the owner.
	const auto endLoans = [&](auto a_ends) {
		std::erase_if(loans, [&](const auto& a_entry) {
			const auto& loan = a_entry.second;
			if (!a_ends(loan.lending)) {
				return false;
			}
			if (loan.granted) {
				log(std::format("server: loan of frame {:08X} from player {} to player {} ended", loan.lending.spawnId, loan.lending.ownerId, loan.lending.borrowerId));
				broadcast(Protocol::Encode(Protocol::FrameReturn{ loan.lending.borrowerId, loan.lending.ownerId, loan.lending.spawnId, true }, Protocol::MessageType::kFrameReturned), true, 0);
			} else {
				if (const auto asker = keyOfPlayer(loan.lending.borrowerId)) {
					send(asker, Protocol::Encode(Protocol::FrameLending{ loan.lending.ownerId, loan.lending.borrowerId, loan.lending.spawnId, Protocol::LoanRefusal::kUnavailable, {} }, Protocol::MessageType::kFrameLent), true);
				}
				tellAskOver(loan.lending);
			}
			return true;
		});
	};

	// Loans of frames whose spawn is over (it died, its owner's game let it go, or its owner left).
	const auto endLoansOfGoneSpawns = [&] {
		endLoans([&](const Protocol::FrameLending& a_loan) { return !spawns.contains(a_loan.spawnId); });
	};

	// The answer to a player's numbered damage report (Protocol::DamageAnswer), to that player if they are still here.
	std::size_t       damageRefused = 0;  // by the server itself, since the last line about them
	Clock::time_point damageRefusedLogged{};
	std::size_t       damageRerouted = 0;  // sent on to the runner on record after the game it went to said it doesn't run the NPC, since the last line
	Clock::time_point damageReroutedLogged{};
	const auto        answerDamage = [&](std::uint32_t a_hitter, const Protocol::DamageAnswer& a_answer) {
		if (const auto key = keyOfPlayer(a_hitter)) {
			send(key, Protocol::Encode(a_answer, Protocol::MessageType::kDamageAnswer), true);
		}
	};
	// Each numbered damage sent on, by whose it is and its number: the NPC it was on and the player it went to, who alone
	// may answer it (a release or a takeover can cross it on the wire, so that player need not be the runner on record
	// by then). Gone with the answer, or answered for a game that leaves (answerRoutedTo); one a game neither answers
	// nor leaves is dropped once older than any hitter's copy waits for it (ROUTE_KEEP, past CopyHealth::LOST_AFTER),
	// when the table is full.
	struct Routed
	{
		std::uint32_t     to = 0;
		std::uint32_t     refId = 0;
		Clock::time_point at{};
		std::uint8_t      hops = 0;  // times sent on after a refusal (MAX_HOPS: an NPC trading hands fast can't keep a hit bouncing)
		// Whose blow it was (Protocol::ActorHealth::byKind and by): a hit sent on keeps it.
		Protocol::BlowBy  byKind = Protocol::BlowBy::kPlayer;
		std::uint32_t     by = 0;
	};
	constexpr std::size_t                        MAX_ROUTED_DAMAGE = 8192;
	constexpr std::uint8_t                       MAX_HOPS = 2;
	constexpr auto                               ROUTE_KEEP = std::chrono::minutes{ 3 };
	std::unordered_map<std::uint64_t, Routed>    routedDamage;
	const auto                                   routeKey = [](std::uint32_t a_hitter, std::uint32_t a_seq) { return (std::uint64_t{ a_hitter } << 32) | a_seq; };
	const auto                                   noteRouted = [&](std::uint32_t a_hitter, std::uint32_t a_seq, std::uint32_t a_refId, std::uint32_t a_to, Clock::time_point a_now,
	                                                 Protocol::BlowBy a_byKind = Protocol::BlowBy::kPlayer, std::uint32_t a_by = 0) {
		if (a_seq == 0) {
			return;
		}
		if (routedDamage.size() >= MAX_ROUTED_DAMAGE && !routedDamage.contains(routeKey(a_hitter, a_seq))) {
			std::erase_if(routedDamage, [&](const auto& a_entry) { return a_now - a_entry.second.at >= ROUTE_KEEP; });
			if (routedDamage.size() >= MAX_ROUTED_DAMAGE) {
				// Full of hits still waiting: the oldest makes room, answered for the game it went to as if that game were
				// gone, so its hitter's copy gets it back rather than waits out its lost timer.
				const auto oldest = std::ranges::min_element(routedDamage, {}, [](const auto& a_entry) { return a_entry.second.at; });
				answerDamage(static_cast<std::uint32_t>(oldest->first >> 32),
					{ oldest->second.refId, static_cast<std::uint32_t>(oldest->first & 0xFFFFFFFFu), oldest->second.to, Protocol::DamageAnswer::Why::kNobodyRuns, 0.0f });
				routedDamage.erase(oldest);
			}
		}
		routedDamage[routeKey(a_hitter, a_seq)] = { .to = a_to, .refId = a_refId, .at = a_now, .byKind = a_byKind, .by = a_by };
	};
	// A player is gone (left, or dropped): the hits sent to their game are answered for it, "nobody runs it", so the
	// hitters' copies get them back now rather than after their lost timer; the hits of their own go with them.
	const auto answerRoutedTo = [&](std::uint32_t a_gone) {
		for (auto it = routedDamage.begin(); it != routedDamage.end();) {
			const auto hitter = static_cast<std::uint32_t>(it->first >> 32);
			if (hitter == a_gone) {
				it = routedDamage.erase(it);
				continue;
			}
			if (it->second.to != a_gone) {
				++it;
				continue;
			}
			const auto seq = static_cast<std::uint32_t>(it->first & 0xFFFFFFFFu);
			answerDamage(hitter, { it->second.refId, seq, a_gone, Protocol::DamageAnswer::Why::kNobodyRuns, 0.0f });
			it = routedDamage.erase(it);
		}
	};

	// High fives, hugs and holding hands (common/TogetherBook.h), with each player where their game last said.
	TogetherBook::Book together{ [&](std::uint32_t a_id) -> std::optional<TogetherBook::Place> {
		for (const auto& [key, player] : players) {
			if (player.id == a_id && player.welcomed && !player.kicked && player.hasState && player.status) {
				return TogetherBook::Place{ !player.status->downed && player.status->health > 0, player.state.cell, player.state.worldspace, player.state.x, player.state.y, player.state.z };
			}
		}
		return std::nullopt;
	} };
	const auto sayTogether = [&](const std::vector<TogetherBook::Word>& a_words, ConnectionKey a_except) {
		for (const auto& word : a_words) {
			if (word.message.word == Protocol::TogetherWord::kBegun || word.message.word == Protocol::TogetherWord::kOver) {
				log(std::format("server: together {} (kind {}) {} for player {}, with player {}", word.message.number, static_cast<int>(word.message.kind),
					word.message.word == Protocol::TogetherWord::kBegun ? "begins" : "is over", word.to, word.message.playerId));
			}
			for (const auto& [key, player] : players) {
				if (player.id == word.to && player.welcomed && !player.kicked && key != a_except) {
					send(key, Protocol::Encode(word.message, Protocol::MessageType::kTogether), true);
				}
			}
		}
	};
	// The whole group down (common/GroupBook.h): where each downed player's game would start them again.
	GroupBook groupDown;
	// A player is gone, or their game holds another world now.
	const auto endTogether = [&](const Player& a_player, ConnectionKey a_except) {
		groupDown.Up(a_player.id);
		std::vector<TogetherBook::Word> words;
		together.Away(a_player.id, words);
		sayTogether(words, a_except);
	};

	// Each message and each timed step of the server's thread runs under a guard of its own (game/PartGuard.h):
	// one that throws is logged by what it is, and the rest goes on for everyone.
	std::map<std::pair<std::string_view, std::size_t>, PartGuard::Watch> stepWatches;  // those that failed: one that works costs nothing more
	bool                                                      broken = false;  // a step the session can't do without fails every time
	enum class Need
	{
		kNo,
		kSession,  // the server stops, saved, when it fails every time for PartGuard::GIVE_UP_AFTER
	};
	// Whether a_work got to its end. a_which: of several that fail or work each on their own (the transports).
	const auto step = [&](std::string_view a_label, auto&& a_work, Need a_need = Need::kNo, std::size_t a_which = 0) {
		try {
			a_work();
		} catch (...) {
			auto&      watch = stepWatches[{ a_label, a_which }];
			const auto verdict = watch.Failed(Clock::now());
			if (verdict.say) {
				log(std::format("server: {} failed ({} so far): {}", a_label, watch.Failures(), PartGuard::What()));
			}
			if (verdict.giveUp && a_need == Need::kSession) {
				log(std::format("server: {} fails every time; the server stops", a_label));
				broken = true;
			}
			return false;
		}
		if (!stepWatches.empty()) {
			if (const auto it = stepWatches.find({ a_label, a_which }); it != stepWatches.end()) {
				it->second.Worked();
			}
		}
		return true;
	};

	// The player is gone: the others are told, the NPCs they ran are free for someone else, and the hits sent to their
	// game are answered for it. Each part has a guard of its own: what they held is free whatever becomes of the parts before it.
	const auto leave = [&](const Player& a_player) {
		step("telling of a player who left", [&] {
			if (a_player.welcomed) {
				log(std::format("[tla] s leave player={}", a_player.id));  // the TLA+ check of a run (tlaDrop below)
				if (const auto member = members.find(a_player.helloId); member != members.end()) {
					member->second.lastSeen = Clock::now();
				}
				log(std::format("server: player {} left", a_player.id));
				stories.Left(a_player.id);
				if (options.hostIdentity == 0 && std::ranges::none_of(players, [&](const auto& p) { return p.second.welcomed && p.first != a_player.key; })) {
					stories.Emptied();
				}
				if (a_player.placing) {
					broadcast(Protocol::Encode(Protocol::Placing{ .playerId = a_player.id, .sequence = a_player.placingSequence.value_or(0) + 1 }), true, a_player.key);
				}
				broadcast(Protocol::Encode(Protocol::PlayerLeft{ a_player.id }), true, a_player.key);
			}
		});
		step("the rewards of a player who left", [&] {
			if (a_player.welcomed) {
				// The rewards sent to them just before may have gone down a dead link: their next welcome sends them again.
				if (const auto unsure = rewardLedger.Left(RewardBook::Who(a_player.helloId, a_player.id), Clock::now()); unsure != 0) {
					log(std::format("server: player {} left within {} s of being sent {} reward(s): sent again when they come back", a_player.id,
						RewardBook::UNSURE_SEND.count(), unsure));
				}
			}
		});
		step("playing together with a player who left", [&] {
			if (a_player.welcomed) {
				endTogether(a_player, a_player.key);
			}
		});
		step("the NPCs of a player who left", [&] {
			releaseAll(a_player.id);
		});
		step("the companions of a player who left", [&] {
			// Their companions are held for a rejoin under the identity they said hello with (the game's, kept through a
			// crash), then free (CompanionBook::HOLD; the tick frees them).
			std::vector<CompanionBook::Change> changes;
			companionBook.Leave(a_player.id, Clock::now(), changes);
			tellCompanions(changes, a_player.key);
		});
		step("the slow motion of a player who left", [&] {
			if (timeScales.Leave(a_player.id)) {
				// The others' games drop their row (a friend gone in VATS ends the group's slow motion).
				broadcast(Protocol::Encode(timeScales.Table(groupVatsSpeed)), true, a_player.key);
			}
		});
		step("the radio of a player who left", [&] {
			// A radio station they led goes to the next who listens.
			std::vector<RadioBook::Word> words;
			radio.Left(a_player.id, words);
			tellRadio(words);
			if (const auto off = pipBoys.Left(a_player.id)) {
				broadcast(Protocol::Encode(*off, Protocol::MessageType::kRadio), true, a_player.key);
			}
			if (const auto off = tapes.Left(a_player.id)) {
				broadcast(Protocol::Encode(*off, Protocol::MessageType::kRadio), true, a_player.key);
			}
		});
		step("the damage sent to a player who left", [&] {
			answerRoutedTo(a_player.id);
		});
		step("the bug reports of a player who left", [&] {
			// Their part in a bug report others send their logs for is over (their own ask, or their report's turn).
			std::vector<ReportBook::Word> words;
			reports.Left(a_player.id, Clock::now(), words);
			for (const auto& word : words) {
				for (const auto& [key, other] : players) {
					if (key != a_player.key && other.welcomed && other.id == word.to) {
						send(key, Protocol::Encode(word.answer), true);
					}
				}
			}
		});
		// The host's game: what it said of settlements, and its attacks, go with it. The others forget them all (their
		// mirrors of its attacks end, defused); its game says again when it is back.
		step("the settlements of a host who left", [&] {
			if (a_player.local && a_player.welcomed) {
				attackBook.Clear();
				broadcast(Protocol::Encode(Protocol::SettlementOwner{ 0, false }, Protocol::MessageType::kSettlementOwner), true, a_player.key);
				// ... and what it was asked: what waited waits on, what didn't is asked again by the friend's own game.
				waitingBuilds.HostGone();
				askedLive.clear();
				// ... and its settlements' figures: the others' workshop bars show their own again.
				if (benchNumbers.Clear()) {
					broadcast(Protocol::Encode(Protocol::BenchNumbers{}, Protocol::MessageType::kBenchNumbers), true, a_player.key);
				}
				// ... and its settlements' settlers: the others offer Command on their own save's settlers alone again.
				if (settlerRoster.Clear()) {
					broadcast(Protocol::Encode(Protocol::BenchSettlers{}, Protocol::MessageType::kSettlers), true, a_player.key);
				}
				// ... and which of its pieces have a settler.
				if (takenPieces.Clear()) {
					broadcast(Protocol::Encode(Protocol::TakenPieces{}, Protocol::MessageType::kTakenPieces), true, a_player.key);
				}
				// ... and its settlements: the others' caravan menus list their own again.
				if (hostSettlements.Clear()) {
					broadcast(Protocol::Encode(Protocol::HostSettlements{}, Protocol::MessageType::kHostSettlements), true, a_player.key);
				}
			}
		});
		// Their loans end: a frame lent to them, and one of theirs lent out (its spawn went with releaseAll).
		step("the frames of a player who left", [&] {
			endLoans([&](const Protocol::FrameLending& a_loan) { return a_loan.borrowerId == a_player.id || a_loan.ownerId == a_player.id; });
		});
		// Offers of loose drops they never confirmed go: their game gives those items back as it leaves. Their gifts' offers
		// wait for their next record (common/DropStore.h).
		step("the offers of a player who left", [&] {
			drops.DropOffers(a_player.id);
		});
		// An average of the players here is one without them now.
		step("the session's level", [&] {
			if (a_player.welcomed) {
				updateSessionLevel(a_player.key);
			}
		});
		step("the objects a player who left moved", [&] {
			objectMovers.Leave(a_player.id);
		});
		// They view no storage now, and what their game keeps closes to friends until it lists it again.
		step("the supply lines a player who left kept", [&] {
			forgetLinks(a_player);
		});
		step("the storage a player who left viewed or kept", [&] {
			tellViewsClosed(storage.Left(a_player.id));
		});
	};

	// Asks a joiner to answer a nonce (Protocol::Challenge): the answer comes in a hello again.
	const auto sendChallenge = [&](Player& a_player, Clock::time_point a_now) {
		if (!joinKey) {
			joinKey = JoinProof::DeriveKey(password, joinSalt);
		}
		if (!joinKey || !JoinProof::Random(a_player.nonce)) {
			log("server: the password challenge could not be made; a joiner was refused");
			reject(a_player, "The server could not check the password");
			return;
		}
		a_player.challenged = true;
		a_player.challengedAt = a_now;
		send(a_player.key, Protocol::Encode(Protocol::Challenge{ { joinSalt.begin(), joinSalt.end() }, { a_player.nonce.begin(), a_player.nonce.end() } }), true);
	};

	// a_again: a hello on a connection already in the session (their game restarted; see welcome).
	const auto handleHello = [&](Player& a_player, std::span<const std::uint8_t> a_data, bool a_again) {
		const auto hello = Protocol::DecodeHello(a_data);
		if (!hello || hello->magic != Protocol::MAGIC) {
			reject(a_player, "Not an F4Multiplayer client");
			return;
		}
		// The mod versions (common/VersionCheck.h): a joiner of this server's major.minor joins, whatever its patch.
		// The refusal and this server's log (the dedicated one's console too) name both versions, never a number.
		const auto ours = VersionCheck::Format(*VersionCheck::Parse(VersionCheck::OWN));
		if (hello->number != Protocol::HELLO_NUMBER) {
			// A copy at 0.23 or older: its number names its version (src/ModVersions.h), and it is the one to update.
			// Its game shows the refusal's English as it came.
			const auto names = ModVersions::NamesOf(hello->number);
			const std::string theirs = names.empty() ? std::string{ "an older version" } : std::string{ names };
			log(std::format("server: player {} refused: a different mod version (they have F4Multiplayer {}; this server has {})", a_player.id, theirs, ours));
			reject(a_player, VersionCheck::Refusal(false, ours, theirs));
			return;
		}
		if (const auto verdict = VersionCheck::Compare(VersionCheck::OWN, hello->modVersion); verdict == VersionCheck::Verdict::kUnreadable) {
			// Not a version (no build of the mod sends one): neither shown nor logged as it came.
			log(std::format("server: player {} refused: their hello's mod version is not a version", a_player.id));
			reject(a_player, "Not an F4Multiplayer client");
			return;
		} else if (verdict != VersionCheck::Verdict::kJoins) {
			const auto theirs = VersionCheck::Format(*VersionCheck::Parse(hello->modVersion));
			log(std::format("server: player {} refused: a different mod version (they have F4Multiplayer {}; this server has {})", a_player.id, theirs, ours));
			reject(a_player, VersionCheck::Refusal(verdict == VersionCheck::Verdict::kHostOlder, ours, theirs));
			return;
		}
		// The host's own game: the game this server runs in, by its identity, connecting from this machine, with this run's
		// host token in its hello's proof (HostToken: only that game, in this process, holds it). The identity alone isn't
		// enough (it isn't a secret), and nor is the address: a bot or a tunnel to another PC connects from this machine too.
		const bool local = options.hostIdentity != 0 && hello->identity == options.hostIdentity &&
		                   transports[static_cast<std::size_t>(a_player.key >> 32)]->IsLocal(static_cast<PeerId>(a_player.key)) && hasHostToken &&
		                   JoinProof::Equal(hello->proof, hostToken);
		// Another connection from this machine is a joiner by address whose real address is unknown (LOOPBACK_SOURCE).
		if (!local && a_player.source == 0 && a_player.transportId == 0 && transports[static_cast<std::size_t>(a_player.key >> 32)]->IsLocal(static_cast<PeerId>(a_player.key))) {
			a_player.source = LOOPBACK_SOURCE;
		}
		// The host's identity is the host's game's alone: any other hello with it is refused here, before anything is
		// looked up or changed for it (no player ID, no connection dropped, no question to the host).
		if (!local && options.hostIdentity != 0 && hello->identity == options.hostIdentity) {
			log(std::format("server: refused {}: it says it is the host's game, but isn't", describe(a_player.key)));
			reject(a_player, HOST_IDENTITY_REFUSAL);
			return;
		}
		const auto now = Clock::now();
		// Too many wrong passwords from this address lately: nothing else is said to it.
		if (!local && joinGuard.Blocked(a_player.source, now)) {
			reject(a_player, Protocol::REJECT_TOO_MANY);
			return;
		}
		bool inSession = a_again;
		// The host's bans, and the lock, before the password: a banned player isn't told whether theirs is right. The
		// host's own game is never refused for either.
		if (!local) {
			if (const auto ban = bans.Find(a_player.transportId, hello->identity)) {
				log(std::format("server: refused {}: banned ({})", describe(a_player.key), ban->Alias()));
				reject(a_player, Protocol::REJECT_BANNED);
				return;
			}
			if (a_player.source != 0) {
				if (const auto it = std::ranges::find_if(bannedSources, [&](const auto& a_entry) { return a_entry.second == a_player.source; }); it != bannedSources.end()) {
					log(std::format("server: refused {}: banned by address ({})", describe(a_player.key), BanList::AliasOf(it->first)));
					reject(a_player, Protocol::REJECT_BANNED);
					return;
				}
			}
			// Locked: nobody new. Someone who joined during this server run is not new: their game restarted (a hello
			// again, or a new connection while the old one is still here), or it crashed or their connection dropped and
			// they come back. They must come by the Steam account they joined with (a game identity isn't a secret), and
			// not be someone the host kicked or banned, by identity or by account: that is being removed, not dropping out.
			// (Not the saved identities: those hold everyone who ever joined, before a restart too.)
			inSession = inSession || [&] {
				const auto member = hello->identity != 0 ? members.find(hello->identity) : members.end();
				return member != members.end() && member->second.account == a_player.transportId && member->second.source == a_player.source && !removed.contains(hello->identity) &&
				       (a_player.transportId == 0 || !removedAccounts.contains(a_player.transportId));
			}();
			if (locked && !inSession) {
				log(std::format("server: refused {}: the session is locked", describe(a_player.key)));
				reject(a_player, Protocol::REJECT_LOCKED);
				return;
			}
		}
		// The host's own game holds the password: it is never asked for it.
		if (local) {
			a_player.passwordOk = true;
		}
		if (!local && !password.empty() && !a_player.passwordOk) {
			const auto bytes = [](const std::string& a_text) { return std::span<const std::uint8_t>{ reinterpret_cast<const std::uint8_t*>(a_text.data()), a_text.size() }; };
			if (a_player.source == 0 && !hello->password.empty() && hello->proof.empty()) {
				// Steam's own connection is private: the password as typed does for it (the host's own game, the other
				// connection without a source, is never asked).
				if (!JoinProof::Equal(bytes(hello->password), bytes(password))) {
					log(std::format("server: wrong password from {}", describe(a_player.key)));
					reject(a_player, "Wrong password");
					return;
				}
			} else if (hello->proof.empty() || !a_player.challenged) {
				// Over UDP from another machine the password never travels: the joiner answers a nonce instead.
				sendChallenge(a_player, now);
				return;
			} else {
				a_player.challenged = false;  // one answer for each nonce
				// The answer is tied to this connection (its channel binding): one heard or passed on from another fails here.
				const auto binding = transports[static_cast<std::size_t>(a_player.key >> 32)]->ChannelBinding(static_cast<PeerId>(a_player.key));
				const auto expected = joinKey ? JoinProof::Answer(*joinKey, a_player.nonce, binding) : std::nullopt;
				if (!expected || !JoinProof::Equal(*expected, hello->proof)) {
					// An answer made from no password at all is a game joining by address before its player typed the host's
					// password (this refusal is what asks them to): refused, but not a guess, so it makes the address wait no
					// longer. Nor does a game trying again on its own with nothing typed, or another joiner at that address.
					if (!blankKey) {
						blankKey = JoinProof::DeriveKey({}, joinSalt);
					}
					if (const auto blank = blankKey ? JoinProof::Answer(*blankKey, a_player.nonce, binding) : std::nullopt; blank && JoinProof::Equal(*blank, hello->proof)) {
						reject(a_player, "Wrong password");
						return;
					}
					// Logged once a row of them from one address starts, and once it reaches the long wait: not each guess.
					// The wait counts from here: making a key takes a while (JoinProof's cost), which `now` is from before.
					if (const auto count = joinGuard.OnWrongPassword(a_player.source, Clock::now()); count == 1) {
						log(std::format("server: wrong password from {}; that address now waits longer after each wrong one", describe(a_player.key)));
					} else if (count == JoinGuard::MAX_WRONG) {
						log(std::format("server: {} wrong passwords in a row from {}; that address is refused for {} min after each more", count, describe(a_player.key),
							std::chrono::duration_cast<std::chrono::minutes>(JoinGuard::BLOCK).count()));
					}
					reject(a_player, "Wrong password");
					return;
				}
				// The server proves it knows the password too, before anything else is said to them: the joiner takes no
				// welcome (nor a wait) without it. Only now: a stranger who connects gets nothing to try guesses against.
				const auto proof = JoinProof::ServerProof(*joinKey, a_player.nonce, binding);
				if (!proof) {
					reject(a_player, "The server could not check the password");
					return;
				}
				send(a_player.key, Protocol::Encode(Protocol::PasswordProof{ { proof->begin(), proof->end() } }), true);
			}
			joinGuard.OnPasswordOk(a_player.source);
			a_player.passwordOk = true;
		}
		// A returning player's identity is kept for the Steam account that first used it in this session: the same identity
		// from another account is refused here, before anything is looked up or changed for it (the player who has it keeps
		// their connection, nothing is booked). After the password, so a joiner without it only ever hears about the
		// password, never whether the session knows an identity. A join by address has no account to go by
		// (IdentityBinding::Decide).
		if (!local && hello->identity != 0 && a_player.transportId != 0) {
			const auto bound = boundAccounts.find(hello->identity);
			if (IdentityBinding::Decide(identities.contains(hello->identity), bound != boundAccounts.end() ? bound->second : 0,
					IdentityBinding::Hash(accountSalt, a_player.transportId)) == IdentityBinding::Verdict::kRefused) {
				log(std::format("server: refused {}: its game's identity is kept for another Steam account in this session", describe(a_player.key)));
				reject(a_player, ACCOUNT_IDENTITY_REFUSAL);
				return;
			}
		}
		// Everyone in a session has one version of the game (GameCheck.h), and the first in it says which. Before the host is
		// asked about them: they could not join whatever the host answers.
		const auto game = GameCheck::Said(hello->gameVersion);
		if (!game) {
			log(std::format("server: player {} refused: their hello's game version is not a version", a_player.id));
			reject(a_player, "Not an F4Multiplayer client");
			return;
		}
		if (welcomedCount() != 0 && *game != sessionGame) {
			log(std::format("server: player {} refused: a different game version (they have Fallout 4 {}; this session plays {})", a_player.id, *game, sessionGame));
			reject(a_player, GameCheck::Refusal(sessionGame, *game));
			return;
		}
		// A joiner by address waits for the host to let them in: the host's own game has to be there to ask. Anyone who was in
		// this run (and wasn't kicked) is let back in without asking again.
		if (options.approveJoins && !local && a_player.source != 0 && !inSession && !a_player.approved) {
			const bool hostIn = std::ranges::any_of(players, [](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.local; });
			const auto waiting = std::ranges::count_if(players, [](const auto& a_entry) { return a_entry.second.awaiting; });
			if (!hostIn) {
				reject(a_player, Protocol::REJECT_HOST_NOT_READY);
			} else if (waiting >= static_cast<std::ptrdiff_t>(Protocol::MAX_WAITING_SENT)) {
				reject(a_player, Protocol::REJECT_JOIN_TIMEOUT);  // too many wait already: try again later
			} else {
				a_player.awaiting = true;
				a_player.askId = nextAskId++;
				a_player.askedAt = now;
				a_player.askName = Name::Shown(hello->name, a_player.id);
				a_player.askHello.assign(a_data.begin(), a_data.end());
				send(a_player.key, Protocol::Encode(Protocol::JoinWait{}), true);
				log("server: a joiner by address waits for the host to let them in");
				tellHost(Protocol::HostResult::kNone, Protocol::HostAction::kKick);
			}
			return;
		}
		if (welcomedCount() == 0) {
			// A server in a host's game waits for that game: the first arrival decides the session's load
			// order (and a different one wipes the saved session), so a friend whose Join lands while the
			// host is still at the main menu or loading would decide it for the host.
			if (options.hostIdentity != 0 && !local) {
				reject(a_player, Protocol::REJECT_HOST_NOT_READY);
				return;
			}
			// A saved session keeps the plugin table its form IDs are numbered by (session layouts 32 and 33): it carries on
			// whatever the first arrival's mods and their order, translated to it as anyone's are. One saved before
			// (or a hello without a list, which nothing translates) is the load order its hash names: a different
			// one makes the stored form IDs meaningless, so a fresh session starts. (On a dedicated server, which has
			// no local player, the first arrival decides.) A session saved by an older version, before the texture
			// pack counted, is the same load order's when its hash matches the old way.
			if (sessionContentHash != 0 && (sessionTable.empty() || hello->plugins.empty()) && hello->contentHash != sessionContentHash) {
				if (Protocol::LoadOrderHashBeforeTexturePack(hello->plugins) == sessionContentHash) {
					log("server: the saved session has this load order (hashed as older versions did, without the HD texture pack); it carries on");
				} else {
					log("server: load order changed; starting a new session");
					resetWorld();
				}
			}
			sessionContentHash = hello->contentHash;
			sessionPlugins = hello->plugins;
			if (*game != GameCheck::TESTED) {
				log(std::format("server: this session plays Fallout 4 {}", *game));
			}
			sessionGame = *game;
		} else if (hello->contentHash != sessionContentHash) {
			// The session's list first, whether they are let in or not: their game names every plugin that differs, the
			// host's ignored ones left out where they move no other plugin (the refusal names none). Before the refusal, on
			// the same channel, so it is there by then.
			sendLoadOrder(a_player, Clock::now());
			// Not their name, and they have no player number yet: where they come from (masked) says which
			// joiner it was. A difference only in plugins the host allows to differ (texture packs and the like) is
			// fine as before.
			if (Protocol::SameLoadOrderIgnoring(hello->plugins, sessionPlugins, options.ignoredPlugins)) {
				log(std::format("server: a joiner's load order differs only in ignored plugins ({})", describe(a_player.key)));
			} else if (hello->plugins.empty() || sessionTable.empty()) {
				// Without both lists nothing translates their form IDs (a tool's hello, or a session started by one).
				reject(a_player, Protocol::LoadOrderDifference(hello->plugins, sessionPlugins, options.ignoredPlugins));
				return;
			} else {
				// Since protocol 36 any other mods, in any order: their game translates by plugin name (FormIds.h), and
				// what comes from a plugin a game lacks is skipped there. Their game says which plugins differ.
				log(std::format("server: a joiner's load order differs ({}); their form IDs are translated by plugin name", describe(a_player.key)));
			}
		}

		// Someone coming back gets their old ID. If their old connection is still here, their game
		// restarted before it timed out: that one is stale, so it goes.
		bool returning = false;
		bool newIdentity = false;
		if (hello->identity != 0) {
			if (const auto known = identities.find(hello->identity); known != identities.end()) {
				const auto stale = std::ranges::find_if(players, [&](const auto& a_entry) {
					return a_entry.first != a_player.key && a_entry.second.welcomed && a_entry.second.id == known->second;
				});
				if (stale != players.end()) {
					log(std::format("server: dropping the old connection of player {} ({})", stale->second.id, describe(stale->first)));
					leave(stale->second);
					disconnect(stale->second);
					unbindBudget(stale->second);
					settle(stale->second);
					players.erase(stale);
				}
				a_player.id = known->second;
				returning = true;
			} else {
				newIdentity = identities.size() < MAX_IDENTITIES;
			}
		}
		// (After dropping a stale connection: it doesn't take up a place.)
		if (welcomedCount() >= options.maxPlayers) {
			reject(a_player, "Server is full");
			return;
		}
		// Only now: someone turned away for a full server was never in the session, which a locked one goes by.
		if (newIdentity) {
			identities[hello->identity] = a_player.id;
			touched();
		}
		// Over Steam, a new identity (or one the session has kept unbound: first used by address, or saved before accounts
		// were kept) is bound to this account from now on. The host's own game, and a join by address, has none.
		if ((newIdentity || returning) && a_player.transportId != 0 && !local) {
			if (boundAccounts.try_emplace(hello->identity, IdentityBinding::Hash(accountSalt, a_player.transportId)).second) {
				touched();
			}
		}
		removed.erase(hello->identity);
		removedAccounts.erase(a_player.transportId);
		if (hello->identity != 0) {
			if (!members.contains(hello->identity) && members.size() >= MAX_IDENTITIES) {
				// Full: the member gone longest makes room (one in the session now is never the one).
				auto oldest = members.end();
				for (auto it = members.begin(); it != members.end(); ++it) {
					const bool here = std::ranges::any_of(players, [&](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.helloId == it->first; });
					if (!here && (oldest == members.end() || it->second.lastSeen < oldest->second.lastSeen)) {
						oldest = it;
					}
				}
				if (oldest != members.end()) {
					members.erase(oldest);
				}
			}
			members[hello->identity] = { a_player.transportId, a_player.source, Clock::now() };
		}

		// Every letter of every script stays (a Cyrillic or CJK character name); what can't be shown goes (common/Name.h).
		a_player.name = Name::Shown(hello->name, a_player.id);
		a_player.appearance = hello->appearance;
		// The session's plugin table: their plugins it lacks get places after the rest of their kind (an ID it gave
		// stays what it was), and the players already in hear the new table on the reliable channel, ahead of anything
		// numbered by it. Then the newcomer's, before the welcome. Their hello's one form ID, sent before they knew
		// the table, is translated here.
		// A joiner other than the host's game adds at most MAX_PLUGINS_ADDED to a table that has plugins already.
		const auto addable = local || sessionTable.empty() ? Protocol::MAX_PLUGINS : MAX_PLUGINS_ADDED;
		if (const auto added = FormIds::Extend(sessionTable, hello->plugins, addable); added != 0) {
			if (added == addable && addable == MAX_PLUGINS_ADDED) {
				log(std::format("server: player {} brought {} new plugins, as many as a joiner may add: any more are left out of the session's table", a_player.id, MAX_PLUGINS_ADDED));
			}
			++sessionTableVersion;
			touched();
			log(std::format("server: the session's plugin table has {} plugins ({} new)", FormIds::Table::Of(sessionTable).Size(), added));
			if (welcomedCount() != 0) {
				broadcast(Protocol::Encode(Protocol::PluginTable{ sessionTable }), true, a_player.key);
			}
		}
		if (!sessionTable.empty()) {
			send(a_player.key, Protocol::Encode(Protocol::PluginTable{ sessionTable }), true);
			if (!hello->plugins.empty()) {
				a_player.appearance = FormIds::Mapper(hello->plugins, sessionTable).ToSession(hello->appearance).value_or(0);
			}
		}
		a_player.welcomed = true;
		settle(a_player);
		a_player.local = local;
		if (local) {
			hostsPlayerId = a_player.id;
		}
		a_player.plugins = hello->plugins;
		a_player.numbering.reset();  // made again for these plugins
		a_player.dropListAt.reset();
		a_player.helloId = hello->identity;
		a_player.worldAskedAt = Clock::now();
		// Their game's world is its save's now: what it keeps is closed to friends until it lists it again, and what it does
		// at storage others keep waits for its settle (handleStorageSettle).
		forgetLinks(a_player);
		tellViewsClosed(storage.Stale(a_player.id));
		closeOwnViews(a_player);
		a_player.worldAsked = 1;
		a_player.storageSettled = !options.rules.KeepsStorage();
		a_player.leavingAt.reset();
		a_player.goodbyeSaid = false;
		a_player.goodbyeHeard = false;
		if (local) {
			// The host's world may be an older save's: what their player did since is undone in the shares, and what it has of the
			// pile's changes it says again.
			pile.HostLoaded(hello->world.sessionId == sessionId ? hello->world.containerFrom : 0, containerChanges);
			pileDone = 0;
			pileWaiting.clear();
		}
		// The host's own game's id (the game this server runs in, welcomed first; none on a dedicated server): whose game the
		// shared workshop asks, and whose pieces it wires.
		std::uint32_t hostId = local ? a_player.id : 0;
		for (const auto& [key, other] : players) {
			if (hostId == 0 && other.welcomed && other.local) {
				hostId = other.id;
			}
		}
		send(a_player.key, Protocol::Encode(Protocol::Welcome{ a_player.id, sessionId, options.friendlyFire, options.sharedStory, options.rules.Clamped(), hostId, wentBack, wentBackBeyond }), true);
		// The level and legendary chance the session's NPCs are rolled at, before any of them (none with the rule "own").
		{
			const auto rules = options.rules.Clamped();
			send(a_player.key,
				Protocol::Encode(Protocol::SessionWorld{ rules.npcLevel == Protocol::NpcLevelRule::kOwn ? std::uint16_t{ 0 } : sessionLevel,
					rules.legendary == Protocol::LegendaryRule::kOwn ? std::uint16_t{ 0 } : sessionLegendary }),
				true);
		}
		// Whose game keeps each storage container, ahead of the world state: their game judges its changes there by it.
		if (options.rules.KeepsStorage()) {
			sendStorageOwners(storage.Owners(), a_player.key);
			for (const auto& [bench, links] : benchLinks) {
				send(a_player.key, Protocol::Encode(Protocol::BenchLinks{ bench, links }, Protocol::MessageType::kBenchLinks), true);
			}
		}
		// The host's plan of quest mods' stories ahead of the world state, whose stages of them it says how to set.
		if (!stories.Whole()) {
			storyStagesTold.clear();  // they get the stages before the plan, and have to be told again once it is whole
			storyPicksTold.clear();
		}
		for (const auto& quest : stories.ForJoiner()) {
			send(a_player.key, Protocol::Encode(quest, Protocol::MessageType::kStoryPlan), true);
		}
		// Before the stages: a quest starts with them. Before the plan is whole nobody can say which version of the mod they are of.
		for (const auto& picks : stories.AllPicks()) {
			if (stories.Whole() && stories.Find(picks.quest)) {
				send(a_player.key, Protocol::Encode(picks, Protocol::MessageType::kStoryPicks), true);
			}
		}
		// ... and the stages the doers' scripts haven't moved them for yet: this player waits with those as the others do.
		for (const auto& open : stories.Open()) {
			send(a_player.key, Protocol::Encode(open, Protocol::MessageType::kStoryMove), true);
		}
		giveWorldState(a_player, hello->world.sessionId == sessionId ? hello->world.containerFrom : 0);

		for (auto& [key, other] : players) {
			if (!other.welcomed || key == a_player.key) {
				continue;
			}
			send(a_player.key, Protocol::Encode(Protocol::PlayerJoined{ other.id, other.name, other.appearance }), true);
			send(key, Protocol::Encode(Protocol::PlayerJoined{ a_player.id, a_player.name, a_player.appearance }), true);
			// Their last report, even one with nothing on: without one, the newcomer's stand-in of them stays in the
			// settler's own outfit (StandInGear dresses only from a report) while everyone else's is undressed.
			if (other.equipmentReported) {
				send(a_player.key, Protocol::Encode(Protocol::Equipment{ other.id, other.equipment, other.equipmentMods }, Protocol::MessageType::kPlayerEquipment), true);
			}
			// Before their status and the rest that has their stand-in placed: it is in these from the start.
			if (other.factions) {
				send(a_player.key, Protocol::Encode(*other.factions), true);
			}
			if (other.face) {
				send(a_player.key, Protocol::Encode(*other.face, Protocol::MessageType::kPlayerFace), true);
			}
			if (other.status) {
				send(a_player.key, Protocol::Encode(*other.status, Protocol::MessageType::kPlayerStatus), true);
			}
			if (other.ride) {
				send(a_player.key, Protocol::Encode(*other.ride, Protocol::MessageType::kPlayerRide), true);  // on a vertibird: in its seat from the start
			}
			if (other.sneaks) {
				send(a_player.key, Protocol::Encode(Protocol::Sneak{ Protocol::Sneak::kSelf, other.id, *other.sneaks, {} }), true);
			}
			// Let the newcomer see players who are standing still right away.
			other.stateDirty = other.hasState;
		}

		// Whether they may build at the host's settlements; the host's game, as it joins, hears it of everyone here.
		tellBuildRight(a_player);
		if (a_player.local) {
			for (const auto& [key, other] : players) {
				if (other.welcomed && !other.kicked && key != a_player.key) {
					send(a_player.key, Protocol::Encode(Protocol::BuildRight{ other.id, mayBuild(other), chosenBuilder(other) }), true);
				}
			}
		}

		// The choices made at quest terminals lately, each as its maker's (TerminalRow): none set once, none stale, none of
		// a player who left.
		for (std::uint8_t row = 0; row < Protocol::TERMINAL_ROWS; ++row) {
			const auto& choice = terminalChoices[row];
			if (!choice || Protocol::TERMINAL_VALUES[row].once || Clock::now() - choice->at > TERMINAL_CHOICE_LIFE) {
				continue;
			}
			const bool makerHere = std::ranges::any_of(players, [&](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.id == choice->playerId; });
			if (makerHere && choice->playerId != a_player.id) {
				const auto age = std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - choice->at).count();
				send(a_player.key, Protocol::Encode(Protocol::TerminalChoice{ choice->playerId, row, choice->value, static_cast<std::uint16_t>(std::clamp<long long>(age, 0, 0xFFFF)) }, Protocol::MessageType::kTerminalChoice), true);
			}
		}
		// The NPCs other games made at runtime and share now: the newcomer places its copies, before it hears who runs them.
		// In the order they were granted: the newcomer numbers them as they come, and two of a friend's encounter runs
		// must come in the order every other game had them (a third run between them waits on it: Encounters::Book::Kept).
		std::erase_if(spawnOrder, [&](const auto& a_entry) { return !spawns.contains(a_entry.first); });
		std::vector<const Protocol::Spawn*> held;
		held.reserve(spawns.size());
		for (const auto& [ref, spawn] : spawns) {
			if (spawn.playerId != a_player.id) {
				held.push_back(&spawn);
			}
		}
		const auto orderOf = [&](const Protocol::Spawn* a_spawn) {
			const auto it = spawnOrder.find(a_spawn->refId);
			return it != spawnOrder.end() ? it->second : 0;
		};
		std::ranges::sort(held, [&](const Protocol::Spawn* a_l, const Protocol::Spawn* a_r) { return orderOf(a_l) < orderOf(a_r); });
		for (const auto* spawn : held) {
			send(a_player.key, Protocol::Encode(*spawn, Protocol::MessageType::kSpawned), true);
		}
		// ... and the pieces on the frames among them (0.33.0), after their spawns, so the newcomer's copies show the suits.
		std::erase_if(frameKits, [&](const auto& a_entry) { return !spawns.contains(a_entry.first); });
		for (const auto& [ref, kit] : frameKits) {
			if (kit.playerId != a_player.id) {
				send(a_player.key, Protocol::Encode(kit, Protocol::MessageType::kFrameKit), true);
			}
		}
		// ... and the frames of those lent out now: the newcomer hides its copy of each while its borrower wears it.
		for (const auto& [ref, loan] : loans) {
			if (loan.granted) {
				send(a_player.key, Protocol::Encode(loan.lending, Protocol::MessageType::kFrameLent), true);
			}
		}
		std::vector<Protocol::ActorOwner> owners;
		for (const auto& [ref, owner] : actorOwners) {
			owners.push_back({ ref, owner.playerId });
		}
		sendOwners(owners, a_player.key);
		// ... and whose companion each NPC is (protocol 65): one held for this identity (their game crashed, or dropped, and
		// is back) is theirs again under their new id, which everyone hears; the newcomer gets the whole list.
		{
			std::vector<CompanionBook::Change> changes;
			companionBook.Rejoin(a_player.helloId, a_player.id, changes);
			tellCompanions(changes, a_player.key);
			for (const auto& entry : companionBook.All()) {
				send(a_player.key, Protocol::Encode(entry), true);
			}
		}
		// ... and what the host's game said of settlements, then its attacks going on (a friend's game mirrors them).
		if (!a_player.local) {
			for (const auto& owner : attackBook.Owners(Clock::now())) {
				send(a_player.key, Protocol::Encode(owner, Protocol::MessageType::kSettlementOwner), true);
			}
			for (const auto& attack : attackBook.Live()) {
				send(a_player.key, Protocol::Encode(attack, Protocol::MessageType::kSettlementAttack), true);
			}
			// ... and what the host's settlements' workshop bars show.
			for (const auto& figures : benchNumbers.All()) {
				send(a_player.key, Protocol::Encode(figures, Protocol::MessageType::kBenchNumbers), true);
			}
			// ... and the settlers it has loaded at each of them (a friend's workshop mode offers Command on those).
			for (const auto& list : settlerRoster.All()) {
				send(a_player.key, Protocol::Encode(list, Protocol::MessageType::kSettlers), true);
			}
			// ... and which of its pieces have a settler (a friend's workshop card warns of the others alone).
			for (const auto& list : takenPieces.All()) {
				send(a_player.key, Protocol::Encode(list, Protocol::MessageType::kTakenPieces), true);
			}
			// ... and every settlement it owns, with its Local Leader rank (a friend's caravan menu lists those there).
			if (!hostSettlements.Owned().empty()) {
				send(a_player.key, Protocol::Encode(hostSettlements.Message(), Protocol::MessageType::kHostSettlements), true);
			}
		}
		// ... who is in VATS and how fast each game runs, with the host's group VATS speed (always: a joiner learns the
		// speed before anyone is in VATS, so its own VATS is slowed at once).
		send(a_player.key, Protocol::Encode(timeScales.Table(groupVatsSpeed)), true);
		// ... which radio stations somebody leads and what plays there, so a radio switched on follows from its first moment.
		for (const auto& tuned : options.sharedRadio ? pipBoys.All() : std::vector<Protocol::RadioState>{}) {
			send(a_player.key, Protocol::Encode(tuned, Protocol::MessageType::kRadio), true);
		}
		for (const auto& tape : options.sharedRadio ? tapes.All(Clock::now()) : std::vector<Protocol::RadioState>{}) {
			send(a_player.key, Protocol::Encode(tape, Protocol::MessageType::kRadio), true);
		}
		for (const auto station : radio.All()) {
			send(a_player.key, Protocol::Encode(radio.For(station, a_player.id, Clock::now()), Protocol::MessageType::kRadio), true);
		}
		// ... and the shared quest rewards others turned in this run that this player's game hasn't had (away or not yet
		// here then): once each, by the identity they said hello with (RewardBook::Ledger).
		for (const auto* entry : rewardLedger.Owed(RewardBook::Who(a_player.helloId, a_player.id), Clock::now())) {
			if (entry->giver == RewardBook::Who(a_player.helloId, a_player.id)) {
				continue;
			}
			const auto& reward = entry->reward;
			send(a_player.key, Protocol::Encode(Protocol::QuestReward{ entry->id, entry->playerId, reward.kind, reward.quest, reward.source, reward.xp, reward.items, rewardLedger.Run() },
				Protocol::MessageType::kQuestReward), true);
			log(std::format("server: player {} is sent reward {} ({:08X} {} {}), turned in while they were away", a_player.id, entry->id, reward.quest,
				reward.kind == Protocol::RewardKind::kLine ? "line" : "stage", reward.source));
		}
		// ... and what those NPCs are wearing, as their owners reported it.
		for (const auto& [ref, gear] : npcEquipment) {
			if (const auto owner = actorOwners.find(ref); owner != actorOwners.end()) {
				auto told = gear;
				told.playerId = owner->second.playerId;
				npcBuilds.Tell(told);
				send(a_player.key, Protocol::Encode(told, Protocol::MessageType::kNpcEquipment), true);
			}
		}
		// ... and the furniture those NPCs sit in.
		for (const auto& [ref, seat] : npcSeats.All()) {
			if (const auto owner = actorOwners.find(ref); owner != actorOwners.end()) {
				send(a_player.key, Protocol::Encode(Protocol::NpcSeat{ owner->second.playerId, ref, seat }, Protocol::MessageType::kNpcSeat), true);
			}
		}
		// ... and the vehicles players drive or left standing.
		for (const auto& [key, other] : players) {
			if (other.welcomed && key != a_player.key && other.ShowsVehicle(Clock::now())) {
				send(a_player.key, Protocol::Encode(*other.vehicle), true);
			}
		}
		// ... and the names players gave NPCs, run now or not.
		for (const auto& [ref, kept] : npcNames.All()) {
			send(a_player.key, Protocol::Encode(Protocol::NpcName{ kept.playerId, ref, false, kept.name }, Protocol::MessageType::kNpcName), true);
		}
		// ... and what every NPC of the session was rolled as, run now or not (protocol 57): their game builds it so when
		// it first meets it (src/game/RollHook.h). How many times each died first (a roll's seed takes it), then the rolls,
		// packed: a session's thousands of rolls are a few hundred reliable sends, not one each.
		{
			std::vector<Protocol::RollLife> lives;
			for (const auto& [ref, count] : rollLives) {
				lives.push_back({ ref, count });
				if (lives.size() == Protocol::MAX_ACTORS_PER_PACKET) {
					send(a_player.key, Protocol::Encode(lives), true);
					lives.clear();
				}
			}
			if (!lives.empty()) {
				send(a_player.key, Protocol::Encode(lives), true);
			}
			std::vector<Protocol::NpcIdentity> rolls;
			for (const auto& [ref, identity] : npcIdentities) {
				rolls.push_back(identity);
				if (rolls.size() == Protocol::MAX_IDENTITIES_PER_PACKET) {
					send(a_player.key, Protocol::Encode(rolls), true);
					rolls.clear();
				}
			}
			if (!rolls.empty()) {
				send(a_player.key, Protocol::Encode(rolls), true);
			}
		}
		sendWorkshop(a_player);
		// What they built, for their game to look for, once their record says whose world it plays (handleDropRecord).
		a_player.characterKnown = false;
		a_player.untagged.clear();
		a_player.ownListOwed = true;

		// Not to the host's own game: its clock is the session's, and a saved time would turn its clock back to
		// when the session was last saved. (A dedicated server has no such game; it restores the saved time.)
		if (worldTime && !a_player.local) {
			send(a_player.key, Protocol::Encode(*worldTime, Protocol::MessageType::kWorldTime), true);
		}

		log(std::format("server: player {} {} from {} ({} online)", a_player.id, returning ? "came back" : "joined", describe(a_player.key),
			welcomedCount()));
		// The host's game: the host controls' state, for its menu.
		if (local) {
			send(a_player.key, Protocol::Encode(hostInfo(Protocol::HostResult::kNone, Protocol::HostAction::kKick)), true);
		}
	};

	const auto handleState = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		a_player.rate.Roll(Clock::now());
		if (++a_player.rate.states > MAX_STATES_PER_SECOND) {
			return;
		}
		const auto state = Protocol::DecodePlayerState(a_data);
		if (!state) {
			return;
		}
		if (a_player.hasState && state->sequence <= a_player.state.sequence) {
			return;  // out of order
		}
		if (a_player.hasState) {
			const float dx = state->x - a_player.state.x, dy = state->y - a_player.state.y, dz = state->z - a_player.state.z;
			if (state->cell != a_player.state.cell || state->worldspace != a_player.state.worldspace || !(dx * dx + dy * dy + dz * dz <= LEFT_JUMP * LEFT_JUMP)) {
				a_player.leftState = a_player.state;
				a_player.leftAt = Clock::now();
			}
		}
		a_player.state = *state;
		a_player.hasState = true;
		if (a_player.loadAfter && state->sequence > *a_player.loadAfter) {
			a_player.loadAfter.reset();
		}
		a_player.stateDirty = true;
	};

	const auto noteHostHadAlive = [&](const Player& a_player, std::uint32_t a_refId) {
		if (a_player.local && hostHadAlive.size() < Protocol::MAX_WORLD_STATE_ACTORS) {
			hostHadAlive.insert(a_refId);
		}
	};

	// The player hurt the NPC or tried to take it over (see handleDeath).
	const auto noteFighting = [&](Player& a_player, std::uint32_t a_refId, Clock::time_point a_now) {
		auto& fighting = a_player.fighting;
		if (fighting.size() >= MAX_FIGHTING && !fighting.contains(a_refId)) {
			std::erase_if(fighting, [&](const auto& a_entry) { return a_now - a_entry.second > options.deathGrace; });
			if (fighting.size() >= MAX_FIGHTING) {
				return;
			}
		}
		fighting[a_refId] = a_now;
	};
	const auto wasFighting = [&](const Player& a_player, std::uint32_t a_refId, Clock::time_point a_now) {
		const auto it = a_player.fighting.find(a_refId);
		return it != a_player.fighting.end() && a_now - it->second <= options.deathGrace;
	};
	// The NPC no longer runs in this player's game: another player took it over, or theirs let it go. It ran there
	// until now, so a death their game saw happen is believed for a while yet (see handleDeath).
	const auto noteRan = [&](std::uint32_t a_playerId, std::uint32_t a_refId, Clock::time_point a_now) {
		for (auto& [key, other] : players) {
			if (other.id == a_playerId && other.welcomed) {
				noteFighting(other, a_refId, a_now);
			}
		}
	};
	// Whose kill a death is when its reporter's game names another player (ActorDeath::killerId: their damage took the
	// last of the NPC's health in the game that runs it, which is where it died). Believed only of a welcomed player who
	// was fighting it (their damage came through here, or their takeover claim, within Options::deathGrace), so no game
	// can hand a kill to someone who was nowhere near; else nobody's (0), as before the field was there.
	const auto friendsKill = [&](const Player& a_reporter, const Protocol::ActorDeath& a_death, Clock::time_point a_now) -> std::uint32_t {
		if (a_death.killerId == 0 || a_death.killed || a_death.foundDead || a_death.killerId == a_reporter.id) {
			return 0;
		}
		for (const auto& [key, other] : players) {
			if (other.id == a_death.killerId && other.welcomed && wasFighting(other, a_death.refId, a_now)) {
				return other.id;
			}
		}
		return 0;
	};
	Clock::time_point droppedDeathLogged{};
	std::size_t       droppedDeaths = 0;  // since the last line about them
	Clock::time_point staleHealthLogged{};
	std::size_t       staleHealthDropped = 0;  // health reports from a game that no longer runs the NPC, since the last line
	Clock::time_point  takeoverWordLogged{};
	std::size_t        takeoverWordsSent = 0;  // old runners' reports sent to the new runner, since the last line
	Clock::time_point deadHealthLogged{};
	std::size_t       deadHealthDropped = 0;  // health and damage reports for an NPC the session has dead, since the last line
	Clock::time_point deadHitLogged{};
	std::size_t       deadHitsDropped = 0;  // hits on stand-ins by an NPC the session has dead, since the last line
	Clock::time_point notRunnersHitLogged{};
	std::size_t       notRunnersHitsDropped = 0;  // hits on stand-ins by an NPC the reporter doesn't run, since the last line
	Clock::time_point downTakeoverLogged{};
	std::size_t       downTakeoversRefused = 0;  // takeovers of an NPC down in its runner's game refused (handleClaims), since the last line
	Clock::time_point talkTakeoverLogged{};
	std::size_t       talkTakeoversRefused = 0;  // takeovers of an NPC its runner's player talks to refused (handleClaims), since the last line
	Clock::time_point farClaimLogged{};
	std::size_t       farClaimsRefused = 0;  // claims from far from where another game has the NPC refused (handleClaims), since the last line
	Clock::time_point hitBudgetLogged{};
	std::size_t       hitBudgetDropped = 0;  // hits on stand-ins past the reporter's damage a second, since the last line
	std::size_t       deadReminders = 0;     // deaths told again to a game that had the NPC alive (remindDead)

	// The player whose game brings a dead NPC back (handleClaims): the host's own game when it is here. On a dedicated
	// server, which has no host's game, the player here longest (the lowest id, as handleTime picks the clock), or no
	// camp cleared in an earlier session would ever fill again. With a host's identity set and its game away, no one.
	const auto hostPlayer = [&]() -> const Player* {
		const Player* host = nullptr;
		for (const auto& [key, other] : players) {
			if (other.welcomed && other.local && (!host || other.id < host->id)) {
				host = &other;
			}
		}
		if (host || options.hostIdentity != 0) {
			return host;
		}
		for (const auto& [key, other] : players) {
			if (other.welcomed && (!host || other.id < host->id)) {
				host = &other;
			}
		}
		return host;
	};

	// The session has the NPC dead, and this player's game just had it alive: it hit it, offered to run it, or the NPC
	// hit a stand-in there (its cell reset in that game, or its save is from before the kill). Told its death again, as
	// the world state would, at most once per Options::remindDeadEvery for each NPC: its game kills its copy (WorldSync's
	// TakeDeath kills one alive here though known dead), so every game has it dead until the host's world brings it
	// back. Before, every report about it was dropped without a word and the game fought a copy alive only there. Not
	// the host's game: its offer to run one that came back is the revival (handleClaims), and a reminder would kill
	// what came back.
	// Not at the first report either: the players mostly walk into a reset camp together, and the host's game offers
	// each raider in the same moment the joiner's does. A reminder sent on the joiner's claim, with the host's offer
	// next in the queue, killed the joiner's copy just before the host's game brought the raider back: a corpse for the
	// joiner, hitting them unseen, for the rest of the session. So the death is told again only once the game has
	// reported about the NPC for Options::aliveAgainGrace, the time the host's game is given to bring one back, with the
	// NPC still dead; then every Options::remindDeadEvery while it keeps reporting. A silence of aliveAgainGrace ends
	// the run: its next report starts the wait again (its cell reset once more, days later).
	// How near a player must be to an NPC to have it loaded in their game, outdoors (an interior is loaded whole).
	constexpr float REVIVE_REACH = 8192.0f;
	const auto remindDead = [&](Player& a_player, std::uint32_t a_refId, Clock::time_point a_now) {
		if (a_player.local || !a_player.welcomed) {
			return;
		}
		auto& reminded = a_player.deadReminded;
		auto  it = reminded.find(a_refId);
		if (it == reminded.end()) {
			if (reminded.size() >= MAX_REMINDED) {
				std::erase_if(reminded, [&](const auto& a_entry) { return a_now - a_entry.second.last >= options.aliveAgainGrace; });
				if (reminded.size() >= MAX_REMINDED) {
					return;
				}
			}
			it = reminded.try_emplace(a_refId, Player::DeadReminder{ a_now, a_now, {} }).first;
		} else if (a_now - it->second.last >= options.aliveAgainGrace) {
			it->second = { a_now, a_now, {} };
		}
		auto& reminder = it->second;
		// A hosted session: the host's game brings a dead NPC back (handleClaims, cameBack) when it has it alive and
		// loaded. A reminder is right only once that game has had the chance for aliveAgainGrace and didn't: its world
		// not stale, its last request older than the grace, its player within loaded-cell reach of where the NPC fell
		// (or of the reporter when the fall isn't known), in the same space. Until then the joiner fights its own copy,
		// as before reminders, and the host's arrival revives it for everyone. On a dedicated server the player who
		// stands for the host (hostPlayer) is the one whose game is waited for. The reporter itself, when it is that
		// player, has no one to wait for.
		const auto      host = hostPlayer();
		const bool      hostHere = host && host != &a_player;
		bool            hostNear = false;
		if (hostHere && !host->worldStale && a_now - host->worldAskedAt >= options.aliveAgainGrace && host->hasState && a_player.hasState) {
			float x = a_player.state.x, y = a_player.state.y, z = a_player.state.z;
			if (const auto fell = deathPositions.find(a_refId); fell != deathPositions.end()) {
				x = fell->second[0], y = fell->second[1], z = fell->second[2];
			}
			const float dx = host->state.x - x, dy = host->state.y - y, dz = host->state.z - z;
			hostNear = host->state.cell == a_player.state.cell && host->state.worldspace == a_player.state.worldspace &&
			           dx * dx + dy * dy + dz * dz <= REVIVE_REACH * REVIVE_REACH;
		}
		if (hostHere && (!hostNear || !reminder.hostSeen)) {
			// The host's grace starts when its game is there to offer the NPC: at the first report that finds it there, not
			// at an earlier one made while it was away (or a sparse reporter would be reminded just as the host arrived).
			reminder.since = a_now;
			reminder.last = a_now;
			reminder.hostSeen = hostNear;
			return;
		}
		reminder.last = a_now;
		if (a_now - reminder.since < options.aliveAgainGrace || (reminder.told != Clock::time_point{} && a_now - reminder.told < options.remindDeadEvery)) {
			return;
		}
		reminder.told = a_now;
		++deadReminders;
		const auto at = deathPositions.find(a_refId);
		Protocol::ActorDeath death{ a_refId, 0, false };
		if (at != deathPositions.end()) {
			death.x = at->second[0];
			death.y = at->second[1];
			death.z = at->second[2];
		}
		send(a_player.key, Protocol::Encode(death, Protocol::MessageType::kActorDied), true);
	};

	// A death the session took (its killerId and playerId set): its killer's kill XP is covered for one kill more
	// (common/XpBook.h), and any of theirs that waited for it goes to the others now.
	const auto creditKill = [&](const Protocol::ActorDeath& a_death) {
		const auto killerId = Protocol::KillerOf(a_death);
		const auto key = killerId != 0 ? keyOfPlayer(killerId) : ConnectionKey{ 0 };
		const auto it = key != 0 ? players.find(key) : players.end();
		if (it == players.end() || !it->second.welcomed) {
			return;
		}
		auto&       killer = it->second;
		const float xp = budgetOf(killer).xp.Kill(Clock::now());
		if (xp >= 1.0f) {
			broadcast(Protocol::Encode(Protocol::XpGain{ killer.id, xp }, Protocol::MessageType::kPartyXp), true, killer.key);
		}
	};

	// Whether a friend may have seen this death of the host's game's: a welcomed player other than the host's game in the
	// same interior cell, or outdoors in the same worldspace within REVIVE_REACH of where it fell (of the host when that
	// isn't known: a found-dead report, a death with no 3D), so their game had it loaded and saw it die. Such a death is
	// a shared event, not the host's world's own (hostDeaths): the host dying mid-fight and loading the newest save, from
	// before it, would otherwise bring the raiders back alive for the friend, whose copies lie as corpses that still shoot
	// (a revival never raises a corpse). With nothing known of where it fell nor of where the host stands, any friend here
	// counts, as does one whose game hasn't said where it is yet.
	const auto friendNear = [&](const Player& a_host, const Protocol::ActorDeath& a_death) {
		const bool placed = a_death.x != 0.0f || a_death.y != 0.0f || a_death.z != 0.0f;
		if (!placed && !a_host.hasState) {
			return std::ranges::any_of(players, [&](const auto& a_entry) { return a_entry.second.welcomed && !a_entry.second.local; });
		}
		const float x = placed ? a_death.x : a_host.state.x, y = placed ? a_death.y : a_host.state.y, z = placed ? a_death.z : a_host.state.z;
		return std::ranges::any_of(players, [&](const auto& a_entry) {
			const auto& other = a_entry.second;
			if (!other.welcomed || other.local) {
				return false;
			}
			if (!other.hasState || !a_host.hasState) {
				return true;
			}
			if (other.state.cell != a_host.state.cell || other.state.worldspace != a_host.state.worldspace) {
				return false;
			}
			const float dx = other.state.x - x, dy = other.state.y - y, dz = other.state.z - z;
			return other.state.cell != 0 || dx * dx + dy * dy + dz * dz <= REVIVE_REACH * REVIVE_REACH;
		});
	};

	// A spawn died: in its owner's game, or in the game of a player fighting their copy of it (they hurt it or tried to
	// take it over within Options::deathGrace, as for any NPC another game runs). Not kept with the session's dead: it is
	// in no save but its owner's, and its id may name another spawn later. Its owner's game kills it (a friend's kill),
	// the others their copies, and then it is nobody's: an owner of 0 ends it everywhere.
	const auto handleSpawnDeath = [&](Player& a_player, Protocol::ActorDeath a_death) {
		const auto it = spawns.find(a_death.refId);
		if (it == spawns.end() || a_death.foundDead) {
			return;
		}
		const auto now = Clock::now();
		if (it->second.playerId != a_player.id && !wasFighting(a_player, a_death.refId, now)) {
			++droppedDeaths;
			if (now - droppedDeathLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				droppedDeathLogged = now;
				log(std::format("server: death of spawn {:08X} from player {} dropped: player {} runs it and the reporter wasn't fighting it ({} dropped since the last such line)",
					a_death.refId, a_player.id, it->second.playerId, std::exchange(droppedDeaths, 0)));
			}
			return;
		}
		// A quest alias's creature (SpawnKind::kQuestActor): its alias goes on the session's list of those whose creature
		// died, so a game that starts the quest again later kills its own new one (src/game/QuestAliasDeaths.h). One the
		// host's game reported with no friend near is its world's own, as an NPC's death is (hostDeaths): its game isn't
		// told it, so a save of the host's from before the fight has its creature alive again, for everyone once shared.
		const bool hostsOwn = a_player.local && !friendNear(a_player, a_death);
		const bool aliasDied = it->second.kind == Protocol::SpawnKind::kQuestActor && it->second.quest != 0 &&
		                       questAliasDeaths.Died({ it->second.quest, it->second.alias }, hostsOwn);
		const Protocol::QuestAliasKey aliasKey{ it->second.quest, it->second.alias };
		spawns.erase(it);
		actorOwners.erase(a_death.refId);
		npcEquipment.erase(a_death.refId);
		npcSeats.Forget(a_death.refId);
		npcBuilds.Forget(a_death.refId);
		npcNames.Forget(a_death.refId);
		npcHealths.Forget(a_death.refId);
		npcIdentities.erase(a_death.refId);
		a_death.killerId = friendsKill(a_player, a_death, now);
		a_death.playerId = a_player.id;
		broadcast(Protocol::Encode(a_death, Protocol::MessageType::kActorDied), true, a_player.key);
		creditKill(a_death);
		sendOwners({ { a_death.refId, 0 } }, 0);
		endLoansOfGoneSpawns();
		if (aliasDied) {
			touched();
			log(std::format("server: spawn {:08X}, quest {:08X}'s creature from alias {}, died: the alias is on the session's list of the dead ({} on it){}", a_death.refId,
				aliasKey.quest, aliasKey.alias, questAliasDeaths.Size(), hostsOwn ? "; the host's world's own, seen by no friend: not told to the host's game" : ""));
			tellAliasDeaths();
		}
	};

	// Whether a spot is within a_range of where the player is, in the same interior cell or worldspace, or of where they
	// were before they last changed place, if that was within LEFT_GRACE (a report their game made as they went). A player
	// who hasn't said where they are yet is near nothing.
	const auto nearLately = [](const Player& a_player, std::uint32_t a_cell, std::uint32_t a_worldspace, float a_x, float a_y, float a_z, float a_range) {
		const auto within = [&](const Protocol::PlayerState& a_state) {
			if (a_state.cell != a_cell || a_state.worldspace != a_worldspace) {
				return false;
			}
			const float dx = a_x - a_state.x, dy = a_y - a_state.y, dz = a_z - a_state.z;
			return dx * dx + dy * dy + dz * dz <= a_range * a_range;  // NaN fails
		};
		if (!a_player.hasState) {
			return false;
		}
		return within(a_player.state) || (a_player.leftAt != Clock::time_point{} && Clock::now() - a_player.leftAt <= LEFT_GRACE && within(a_player.leftState));
	};
	// The same for a spot their game names with no cell or worldspace (where an NPC fell there): its coordinates are those
	// of the space they are in, or were in as they left it, so it is measured from each.
	const auto nearPointLately = [&](const Player& a_player, float a_x, float a_y, float a_z, float a_range) {
		const auto& now = a_player.state;
		const auto& left = a_player.leftState;
		return nearLately(a_player, now.cell, now.worldspace, a_x, a_y, a_z, a_range) || nearLately(a_player, left.cell, left.worldspace, a_x, a_y, a_z, a_range);
	};
	// Whether a_player is, or lately was, within a_range of where a_other is, or lately was (either may have gone through a
	// door as the report was made). Nobody is near a player who hasn't said where they are. Two aboard one bird are beside each
	// other wherever their games fly it (Protocol::RideTogether).
	const auto nearPlayerLately = [&](const Player& a_player, const Player& a_other, float a_range) {
		if (!a_player.hasState || !a_other.hasState) {
			return false;
		}
		if (a_player.ride && a_other.ride && Protocol::RideTogether(*a_player.ride, *a_other.ride)) {
			return true;
		}
		const auto near = [&](const Protocol::PlayerState& a_at) { return nearLately(a_player, a_at.cell, a_at.worldspace, a_at.x, a_at.y, a_at.z, a_range); };
		return near(a_other.state) || (a_other.leftAt != Clock::time_point{} && Clock::now() - a_other.leftAt <= LEFT_GRACE && near(a_other.leftState));
	};

	// A report no honest game makes, refused: logged once a connection for each kind (a_kind), so a modified game's flood
	// is one line, and a game that sends one by mistake is still seen.
	const auto refusedOnce = [&](Player& a_player, std::string_view a_kind, std::string_view a_what) {
		if (a_player.refusalsLogged.size() < 64 && a_player.refusalsLogged.emplace(a_kind).second) {
			log(std::format("server: refused player {}'s {}: {} (said once a connection)", a_player.id, a_kind, a_what));
		}
	};

	// A run-once quest's creature died in the player's game while nothing shared it (Protocol::QuestAliasDeath): its alias goes
	// on the session's list of the dead as a spawn's does (handleSpawnDeath), under the same rule for a death only the host's
	// world has (friendNear). Not while a live spawn of that alias stands: that one's death is the session's. Judged as any
	// death report is: a quest of a plugin the session has, a place near a joiner, and within a joiner's budget of deaths and
	// their share of the list. The host's own game is the session's world.
	const auto handleQuestAliasDeath = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeQuestAliasDeath(a_data);
		if (!report) {
			return;
		}
		const auto                 key = report->key;
		const Protocol::ActorDeath death{ .refId = report->spawnId, .x = report->x, .y = report->y, .z = report->z };
		if (!ofSessionPlugin(key.quest)) {
			refusedOnce(a_player, "death of a quest's creature (no plugin of the session's)", std::format("{:08X} alias {}", key.quest, key.alias));
			return;
		}
		if (!a_player.local) {
			if ((death.x != 0.0f || death.y != 0.0f || death.z != 0.0f) && !nearPointLately(a_player, death.x, death.y, death.z, DEATH_REACH)) {
				refusedOnce(a_player, "death of a quest's creature far from them", std::format("{:08X} alias {} at {:.0f},{:.0f},{:.0f}", key.quest, key.alias, death.x, death.y, death.z));
				return;
			}
			if (!spend(a_player, &RateBudget::deaths, Clock::now())) {
				refusedOnce(a_player, "deaths of quest creatures past their budget", std::format("{:08X} alias {} (and any more until it refills)", key.quest, key.alias));
				return;
			}
		}
		const auto live = std::ranges::find_if(spawns, [&](const auto& a_entry) {
			return a_entry.second.kind == Protocol::SpawnKind::kQuestActor && a_entry.second.quest == key.quest && a_entry.second.alias == key.alias;
		});
		if (live != spawns.end()) {
			// The very one, granted as it died there (its game had not heard so): that spawn's death.
			if (live->first == report->spawnId && live->second.playerId == a_player.id) {
				handleSpawnDeath(a_player, death);
			}
			return;
		}
		auto& budget = budgetOf(a_player);
		if (!a_player.local && !questAliasDeaths.Holds(key)) {
			if (budget.aliasDeathsAdded >= MAX_ALIAS_DEATHS_PER_PLAYER) {
				refusedOnce(a_player, "deaths of quest creatures past their share", std::format("{:08X} alias {} (and any more this run)", key.quest, key.alias));
				return;
			}
			++budget.aliasDeathsAdded;
		}
		const bool hostsOwn = a_player.local && !friendNear(a_player, death);
		if (questAliasDeaths.Died(key, hostsOwn)) {
			touched();
			log(std::format("server: quest {:08X}'s creature from alias {} died unshared in player {}'s game: the alias is on the session's list of the dead ({} on it){}", key.quest,
				key.alias, a_player.id, questAliasDeaths.Size(), hostsOwn ? "; the host's world's own, seen by no friend: not told to the host's game" : ""));
			tellAliasDeaths();
		}
	};

	const auto handleDeath = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto death = Protocol::DecodeActorDeath(a_data);
		if (death && Protocol::IsSpawnRef(death->refId)) {
			handleSpawnDeath(a_player, *death);
			return;
		}
		if (!death || !Protocol::IsShareableRef(death->refId)) {
			return;
		}
		// Dead already. A game reporting it again saw it die (or found it dead): an older build's death is then no
		// mistake, and the host's game can no longer undo it (see handleClaims).
		if (deadActors.contains(death->refId)) {
			if (healable.erase(death->refId)) {
				touched();
			}
			// From the game that reported it as it began to fall: where the corpse came to rest. Kept for joiners and passed
			// on, not as a kill (the kill feed had it with the death). Once, and only soon after the death.
			const bool placed = death->x != 0.0f || death->y != 0.0f || death->z != 0.0f;
			const auto rest = restFrom.find(death->refId);
			if (rest != restFrom.end() && rest->second.playerId == a_player.id && placed && !death->foundDead &&
				Clock::now() - rest->second.at < Protocol::CORPSE_REST_WINDOW) {
				restFrom.erase(rest);
				if (deathPositions.contains(death->refId) || deathPositions.size() < Protocol::MAX_WORLD_STATE_ACTORS) {
					deathPositions[death->refId] = { death->x, death->y, death->z };
				}
				death->killed = false;
				death->killerId = 0;
				death->playerId = a_player.id;
				broadcast(Protocol::Encode(*death, Protocol::MessageType::kActorDied), true, a_player.key);
			}
			return;
		}
		if (deadActors.size() >= maxWorldEntries) {
			return;
		}
		// An NPC another player's game runs dies in that game; a report from anyone else is a mistake
		// or mischief (it would kill the NPC for everyone and be saved). Only the host's game is believed
		// about one, and only that it was already dead in the host's save (a found-dead report: WorldSync's
		// CheckFoundDead): the host's world is the session's, so it is dead for everyone, even though a
		// joiner's game took it over because it was alive there (a joiner's game ran bloatflies the host's
		// save had dead, and they fought the host's stand-in). The host's game sends those only for NPCs its
		// story shares (with everyone on their own story, not a story character: FoundDead::Shared). A death
		// it saw happen is no such report, even one without a corpse position (an NPC with no 3D there, killed
		// by a quest's script): of that, the runner's game is the judge. And a found-dead report counts only
		// while the host's game hasn't had the NPC alive this session; if it has, the NPC died in the host's
		// game during the session, after the runner had it alive, which is again the runner's to judge (the
		// host's copy of an NPC another game runs can fall over by mistake; this report is then the same
		// mistake found again after a reconnect or a load).
		// A kill by a player who was fighting it is believed too: they hurt it or tried to take it over within
		// Options::deathGrace. The takeover is refused for 5 s after the NPC changed hands, so two players
		// fighting one raider used to lose the second one's kill (it lived on in the runner's game). Their
		// game sends the takeover claim the frame it hits and the death a frame later (Session::Frame), on the
		// one reliable channel, so even a one-shot kill finds the claim here first. So is a kill by the player
		// whose game ran it until moments ago (noteRan): the death event comes seconds after the killing blow,
		// and the NPC can change hands in between, while the friend's game, where it still lived, took it over.
		if (const auto owner = actorOwners.find(death->refId); owner != actorOwners.end() && owner->second.playerId != a_player.id) {
			const auto now = Clock::now();
			const bool foundDead = a_player.local && death->foundDead && !hostHadAlive.contains(death->refId);
			const bool fought = !death->foundDead && wasFighting(a_player, death->refId, now);
			if (!foundDead && !fought) {
				noteHostHadAlive(a_player, death->refId);  // the host's game had it alive, or saw it die
				++droppedDeaths;
				if (now - droppedDeathLogged >= DROPPED_DEATH_LOG_INTERVAL) {
					droppedDeathLogged = now;
					log(std::format("server: death of {:08X} from player {} dropped: player {} runs it and the reporter wasn't fighting it ({} dropped since the last such line)",
						death->refId, a_player.id, owner->second.playerId, std::exchange(droppedDeaths, 0)));
				}
				return;
			}
		}
		// Another player's game kills only what it has loaded around its player. Its death is believed only with the reporter
		// within DEATH_REACH of where another game that ran the NPC last had it (a fighter stands near what they fight, and
		// where it stood is that game's word, not the reporter's), and, where it says where the corpse lies, only with that
		// within DEATH_REACH of where they are or lately were. Else a modified game could kill every vendor and quest giver in the session from anywhere
		// (it takes one over, or says it fights it, then reports it dead). One said with no place, of an NPC no other game
		// ran (a script killed one with no 3D there), has nothing to judge it by and is believed as before; every game still
		// judges a story character's death by where the reporter is (RemoteEdits::KillsOurCopy). The host's own game is the
		// session's world and is not judged so.
		if (!a_player.local) {
			const bool  placed = death->x != 0.0f || death->y != 0.0f || death->z != 0.0f;
			const auto  spot = npcSpots.find(death->refId);
			const char* refused = nullptr;
			if (spot != npcSpots.end() && spot->second.from != a_player.id && (spot->second.cell != 0 || spot->second.worldspace != 0) &&
				!nearLately(a_player, spot->second.cell, spot->second.worldspace, spot->second.x, spot->second.y, spot->second.z, DEATH_REACH)) {
				refused = "death far from where it was";
			} else if (placed && !nearPointLately(a_player, death->x, death->y, death->z, DEATH_REACH)) {
				refused = "death far from them";
			}
			if (refused) {
				refusedOnce(a_player, refused, std::format("{:08X} at {:.0f},{:.0f},{:.0f}", death->refId, death->x, death->y, death->z));
				return;
			}
		}
		if (deadActors.contains(death->refId) || !withinShare(a_player, kDeaths)) {
			return;
		}
		// Within the reporter's budget (what was refused or known already above costs nothing). One over it
		// is dropped for good: the reporter's game counts it as sent.
		if (!a_player.local) {
			auto& budget = budgetOf(a_player);
			const auto now = Clock::now();
			if (!spend(a_player, &RateBudget::deaths, now)) {
				++budget.deathsDropped;
				if (now - budget.deathsLogged >= BUDGET_LOG_INTERVAL) {
					budget.deathsLogged = now;
					log(std::format("server: player {} reports deaths faster than any fight; dropping them until their budget refills ({} dropped since the last such line)", a_player.id, std::exchange(budget.deathsDropped, 0)));
				}
				return;
			}
		}
		deadActors.insert(death->refId);
		if (a_player.local && !friendNear(a_player, *death)) {
			hostDeaths.insert(death->refId);  // the host's world's own, seen by no friend: never sent back to it (sendWorldState)
		}
		++budgetOf(a_player).added[kDeaths];
		noteFill(kDeaths, deadActors.size());
		touched();
		// A death older than aliveAgainGrace is the same as one with no entry (see handleClaims): those make room.
		const auto diedNow = Clock::now();
		if (diedAt.size() >= Protocol::MAX_WORLD_STATE_ACTORS) {
			std::erase_if(diedAt, [&](const auto& a_entry) { return diedNow - a_entry.second >= options.aliveAgainGrace; });
		}
		if (diedAt.size() < Protocol::MAX_WORLD_STATE_ACTORS) {
			diedAt[death->refId] = diedNow;
		}
		if ((death->x != 0.0f || death->y != 0.0f || death->z != 0.0f) && deathPositions.size() < Protocol::MAX_WORLD_STATE_ACTORS) {
			deathPositions[death->refId] = { death->x, death->y, death->z };
		}
		if (!death->foundDead) {
			if (restFrom.size() >= Protocol::MAX_WORLD_STATE_ACTORS) {
				std::erase_if(restFrom, [&](const auto& a_entry) { return diedNow - a_entry.second.at >= Protocol::CORPSE_REST_WINDOW; });
			}
			if (restFrom.size() < Protocol::MAX_WORLD_STATE_ACTORS) {
				restFrom[death->refId] = { a_player.id, diedNow };
			}
		}
		if (actorOwners.erase(death->refId)) {
			sendOwners({ { death->refId, 0 } }, 0);
		}
		npcEquipment.erase(death->refId);
		npcSeats.Forget(death->refId);
		npcSpots.erase(death->refId);
		npcBuilds.Forget(death->refId);
		npcNames.Forget(death->refId);
		npcHealths.Forget(death->refId);
		npcIdentities.erase(death->refId);
		death->killerId = friendsKill(a_player, *death, diedNow);
		death->playerId = a_player.id;
		broadcast(Protocol::Encode(*death, Protocol::MessageType::kActorDied), true, a_player.key);
		creditKill(*death);
		// Its next life (a cell reset) is another roll, the same in every game: each is told the count, the reporter too.
		if (const auto life = rollLives.find(death->refId); life != rollLives.end() || rollLives.size() < Protocol::MAX_SESSION_ROLLS) {
			auto& lives = rollLives[death->refId];
			if (lives < 0xFFFF) {
				++lives;
			}
			broadcast(Protocol::Encode(std::vector<Protocol::RollLife>{ { death->refId, lives } }), true, 0);
		}
	};

	// A player's game's numbering of forms against the session's: what of the session's their game can name (the same as its own
	// edge says, FormTranslate.h). None while their list or the session's isn't known: nothing is held against them then. Made
	// once (it changes only as the session's table grows).
	const auto numberingOf = [&](Player& a_player) -> const FormIds::Mapper* {
		if (a_player.plugins.empty() || sessionTable.empty()) {
			return nullptr;
		}
		if (!a_player.numbering || a_player.numberingFor != sessionTableVersion) {
			a_player.numbering.emplace(a_player.plugins, sessionTable);
			a_player.numberingFor = sessionTableVersion;
		}
		return &*a_player.numbering;
	};

	const auto playerById = [&](std::uint32_t a_id) -> Player* {
		const auto key = keyOfPlayer(a_id);
		const auto it = key != 0 ? players.find(key) : players.end();
		return it != players.end() ? &it->second : nullptr;
	};

	// A health report (kReportHealth: its health now, passed on as kActorHealth), or what the sender took off an NPC
	// another game runs (kReportDamage, as kActorDamaged: the game that runs it takes it off). Both tell the server the
	// sender fights it.
	//
	// Damage goes to the game that runs the NPC alone, as the server has it, whatever the sender's own table said: the
	// sender's table can be a round trip behind (a takeover, a hand-off, a release), and up to 0.10.0 the damage went to
	// every other game, where each one judged by its own table; with two tables behind, every game dropped it and the
	// hitter's copy got the health back with the runner's next report, as a heal. And a numbered one (ActorHealth::seq)
	// is answered whatever becomes of it (docs/HEALTH-SYNC.md): the hitter's copy keeps the drop until the answer
	// comes, and gives it back on a refusal, so a hit the session can't deal is a bounce the player sees at once, and
	// the log says why, instead of a heal a second later that nothing explains.
	const auto handleHealth = [&](Player& a_player, std::span<const std::uint8_t> a_data, Protocol::MessageType a_out) {
		const bool                           damage = a_out == Protocol::MessageType::kActorDamaged;
		std::optional<Protocol::ActorHealth> health;
		const auto                           refuse = [&](Protocol::DamageAnswer::Why a_why) {
			if (!damage || !health || health->seq == 0) {
				return;
			}
			++damageRefused;
			const auto now = Clock::now();
			if (now - damageRefusedLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				damageRefusedLogged = now;
				log(std::format("server: damage on {:08X} from player {} refused: {} ({} refused since the last such line)", health->refId, a_player.id, Protocol::Name(a_why),
					std::exchange(damageRefused, 0)));
			}
			send(a_player.key, Protocol::Encode(Protocol::DamageAnswer{ health->refId, health->seq, 0, a_why, std::clamp(health->health, 0.0f, 1.0f) }, Protocol::MessageType::kDamageAnswer), true);
		};
		if (!allowEvent(a_player)) {
			// Damage is still answered, so the hit is not lost without a word: a small packet, to the sender alone, for the
			// first few over the budget each second; past those a flood would only be reflected (the sender's copies give
			// the rest up as lost on their own). Nothing else over the budget is even read.
			if (damage && a_player.welcomed && a_player.rate.events <= MAX_EVENTS_PER_SECOND + OVER_BUDGET_ANSWERS) {
				health = Protocol::DecodeActorHealth(a_data);
				refuse(Protocol::DamageAnswer::Why::kOverBudget);
			}
			return;
		}
		health = Protocol::DecodeActorHealth(a_data);
		// A spawn's health goes to its owner too, whoever hit their copy of it. One the session no longer has (its owner's
		// game let it go: handleRelease) is nobody's to take damage for.
		const bool spawn = health && spawns.contains(health->refId);
		if (!health || (!spawn && !Protocol::IsShareableRef(health->refId))) {
			refuse(Protocol::DamageAnswer::Why::kNobodyRuns);
			return;
		}
		// Dead for the session: nothing to pass on, and the sender's game, which has it alive, is told so (remindDead).
		// A spawn's death ends it (handleSpawnDeath), so this is a plugin's NPC.
		if (deadActors.contains(health->refId)) {
			++deadHealthDropped;
			const auto now = Clock::now();
			if (now - deadHealthLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				deadHealthLogged = now;
				log(std::format("server: {} of {:08X} from player {} dropped: the session has it dead ({} since the last such line)",
					damage ? "damage" : "health", health->refId, a_player.id, std::exchange(deadHealthDropped, 0)));
			}
			remindDead(a_player, health->refId, now);
			refuse(Protocol::DamageAnswer::Why::kDeadInSession);
			return;
		}
		if (damage && !(health->health > 0.0f && health->health <= 1.0f)) {
			refuse(Protocol::DamageAnswer::Why::kNoHealthThere);  // no damage, or more than all of it: no share of a health to send on
			return;
		}
		if (!spawn) {
			noteHostHadAlive(a_player, health->refId);  // hit and still alive
		}
		noteFighting(a_player, health->refId, Clock::now());
		const auto owner = actorOwners.find(health->refId);
		if (damage) {
			if (owner == actorOwners.end()) {
				refuse(Protocol::DamageAnswer::Why::kNobodyRuns);  // the hit's claim (ahead of it) was not granted: its game is told, and offers the NPC as any other
				return;
			}
			if (owner->second.playerId == a_player.id) {
				refuse(Protocol::DamageAnswer::Why::kYouRunIt);  // its claim took the NPC over: the drop on what was its copy is the truth now
				return;
			}
			const auto key = keyOfPlayer(owner->second.playerId);
			if (key == 0) {
				refuse(Protocol::DamageAnswer::Why::kNobodyRuns);  // the runner's connection is gone; its NPCs are released in a moment
				return;
			}
			auto out = *health;
			out.playerId = a_player.id;
			noteRouted(a_player.id, health->seq, health->refId, owner->second.playerId, Clock::now(), health->byKind, health->by);
			send(key, Protocol::Encode(out, Protocol::MessageType::kActorDamaged), true);
			return;
		}
		// Where an NPC's health stands is said by the game that runs it, or by anyone while nobody does. A report from
		// any other game is from before it learnt who runs the NPC now: a takeover by a friend's hit, granted while the
		// game that had run it sent its last report. Passed on, it set the new runner's NPC back to that older health,
		// undoing the very hit that took it over (and the runner then shared that as where it stood): the hit healed.
		// Except the word of the game a takeover took it from, for a moment after (TakeoverWord): what it dealt since its
		// last report reached nobody else, so it goes to the new runner alone, whose game only takes off what it says the
		// NPC lost beyond its own reading (src/game/HandOverWord.h). Not kept for joiners, nor passed on to anyone else.
		if (!spawn && owner != actorOwners.end() && owner->second.playerId != a_player.id) {
			const auto now = Clock::now();
			if (const auto key = takeoverWords.Forward(health->refId, a_player.id, owner->second.playerId, now) ? keyOfPlayer(owner->second.playerId) : 0; key != 0) {
				++takeoverWordsSent;
				if (now - takeoverWordLogged >= DROPPED_DEATH_LOG_INTERVAL) {
					takeoverWordLogged = now;
					log(std::format("server: health of {:08X} from player {}, who ran it until it was taken over, sent to player {} alone ({:.3f}; {} since the last such line)",
						health->refId, a_player.id, owner->second.playerId, health->health, std::exchange(takeoverWordsSent, 0)));
				}
				send(key, Protocol::Encode(*health, a_out), true);
				return;
			}
			++staleHealthDropped;
			if (now - staleHealthLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				staleHealthLogged = now;
				log(std::format("server: health of {:08X} from player {} not passed on: player {} runs it ({} since the last such line)", health->refId, a_player.id,
					owner->second.playerId, std::exchange(staleHealthDropped, 0)));
			}
			return;
		}
		// The runner's word is kept for whoever joins or loads later (NpcHealths). Not one nobody runs (whoever runs it next
		// reports its own), nor a spawn's from any game but its runner's. A joiner hears of a spawn (kSpawned) just after the
		// world state and places its copy some frames later: the health waits for it there (src/game/SpawnHealths.h).
		if (owner != actorOwners.end() && (!spawn || owner->second.playerId == a_player.id)) {
			npcHealths.Heard(health->refId, health->health, health->maximum);
		}
		broadcast(Protocol::Encode(*health, a_out), true, a_player.key);
	};

	// The game a damage report went to answers it (kReportDamageAnswer, playerId whose hit it was): applied, or refused and
	// why. Passed to the hitter as the answer of that game (kDamageAnswer, playerId who answered). One refused as "not the
	// runner" by a game whose table was behind the server's goes on to the runner the server has on record now, at most twice: a
	// release or a takeover crossed the damage on the wire. When the server has nobody on record the hitter is told so
	// ("nobody runs it"), when it has the hitter "you run it", and when it still has the refuser itself (its release is
	// on its way) the refusal goes through as it is. A runner that changed since can't refuse the same hit twice (it is
	// the one on record).
	const auto handleDamageAnswer = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		// Not against the event budget: an answer is a reply to a damage the server itself sent on (bounded by the
		// hitter's budget), and one dropped here would leave the hitter's copy below the NPC for 30 s, then refund it.
		if (!a_player.welcomed) {
			return;
		}
		const auto answer = Protocol::DecodeDamageAnswer(a_data);
		if (!answer || answer->playerId == a_player.id || answer->playerId == 0) {
			return;
		}
		// Only the game the damage was sent to answers it (routedDamage: the runner on record then, whoever runs the NPC
		// now). Anyone else refusing a friend's hit would refund their copy a hit the runner took off, or have it sent
		// on and taken off twice.
		const auto routed = routedDamage.find(routeKey(answer->playerId, answer->seq));
		if (routed == routedDamage.end() || routed->second.to != a_player.id || routed->second.refId != answer->refId) {
			return;
		}
		const auto owner = actorOwners.find(answer->refId);
		const auto now = Clock::now();
		auto       out = *answer;
		out.playerId = a_player.id;
		// Any refusal from a game that no longer runs the NPC is judged by who does now, as "not the runner" is: the
		// hit is theirs to take (sent on), or the hitter's own (its claim took the NPC over meanwhile: the drop on its
		// copy is the truth, and a refund would heal an NPC it shares), or nobody's. A refusal from the runner on record
		// stands as it is.
		const bool runs = owner != actorOwners.end() && owner->second.playerId == a_player.id;
		if (answer->why != Protocol::DamageAnswer::Why::kApplied && (answer->why == Protocol::DamageAnswer::Why::kNotTheRunner || !runs)) {
			if (deadActors.contains(answer->refId)) {
				// Dead for the session since it was sent on: nobody takes it, and the hitter's game is told the death again
				// as for any report about the dead (remindDead).
				out.why = Protocol::DamageAnswer::Why::kDeadInSession;
				if (const auto hitter = playerById(answer->playerId)) {
					remindDead(*hitter, answer->refId, now);
				}
			} else if (owner != actorOwners.end() && owner->second.playerId != a_player.id && owner->second.playerId != answer->playerId) {
				// Sent on to the runner on record, at most MAX_HOPS times (an NPC trading hands fast), and only with the damage
				// echoed (0: the decoder refuses more than all of it).
				const auto key = answer->health > 0.0f && routed->second.hops < MAX_HOPS ? keyOfPlayer(owner->second.playerId) : 0;
				if (key != 0) {
					++routed->second.hops;
					++damageRerouted;
					if (now - damageReroutedLogged >= DROPPED_DEATH_LOG_INTERVAL) {
						damageReroutedLogged = now;
						log(std::format("server: damage on {:08X} from player {} sent on to player {}, who runs it now; player {} no longer does ({} sent on since the last such line)",
							answer->refId, answer->playerId, owner->second.playerId, a_player.id, std::exchange(damageRerouted, 0)));
					}
					routed->second.to = owner->second.playerId;
					routed->second.at = now;
					send(key,
						Protocol::Encode(Protocol::ActorHealth{ .refId = answer->refId, .health = answer->health, .seq = answer->seq, .playerId = answer->playerId, .byKind = routed->second.byKind, .by = routed->second.by },
							Protocol::MessageType::kActorDamaged),
						true);
					return;
				}
				out.why = Protocol::DamageAnswer::Why::kNobodyRuns;  // the runner on record is gone; its NPCs are released in a moment
			} else if (owner == actorOwners.end()) {
				out.why = Protocol::DamageAnswer::Why::kNobodyRuns;
			} else if (owner->second.playerId == answer->playerId) {
				out.why = Protocol::DamageAnswer::Why::kYouRunIt;
			}
			// (the runner on record itself saying "not mine": passed through as it is)
		}
		routedDamage.erase(routed);
		answerDamage(answer->playerId, out);
	};

	// Changes at the sender's own built containers that are never numbered (BuiltStock::Sum), their builders the session's
	// keys: what each piece then has goes to every game but the sender's, which made them.
	const auto sumBuilt = [&](const Player& a_player, std::span<const Protocol::ContainerChange> a_changes) {
		std::map<WorkshopStore::Key, std::map<std::uint32_t, std::int32_t>> now;  // (an item changed twice: the last count)
		for (const auto& change : a_changes) {
			if (const auto has = builtStock.Sum(change)) {
				now[{ change.builder, change.container }][change.item] = *has;
			}
		}
		for (const auto& [piece, items] : now) {
			builtHolders.insert(piece);  // a scrap of the piece empties it (builtGone)
			touched();
			Protocol::BuiltContents contents{ 0, piece.second, static_cast<std::uint32_t>(containerChanges.size()), false, 0, {} };
			for (const auto& [item, count] : items) {
				contents.items.push_back({ item, count });
			}
			for (const auto& [key, other] : players) {
				if (other.id == a_player.id || !other.welcomed || other.worldStateOwed || !other.waitingHello.empty()) {
					continue;  // (one owed the world state gets all of it with that)
				}
				contents.builder = builderFor(piece, other);
				contents.heard = other.containersHeard;
				if (contents.builder != Protocol::BUILT_ELSEWHERE) {
					send(key, Protocol::Encode(contents), true);
				}
			}
		}
	};

	// Container changes are numbered and echoed to their sender too, so every player knows exactly
	// which of them its world contains (see Protocol::WorldRequest).
	// A player's container change, numbered (and sent to every game) if it may be. a_late: a move at storage another game
	// keeps that their game made before its connection went and the session never numbered, sent again with a settle
	// (StorageBook::Book::Check's a_late).
	const auto takeContainerChange = [&](Player& a_player, std::optional<Protocol::ContainerChange> change, bool a_late) {
		// A container a player built (a built holder: Protocol::ContainerChange::builder) is kept under the key its piece is
		// (builtHolderKey). Their game made the move already, and booked it (BuiltHolders::Book): one the session doesn't
		// number is refused, as their game named it (sent), whatever the reason, and their game undoes it. A piece the session
		// doesn't keep as built (scrapped, lost) is refused too: no game has it to put the move into.
		const bool built = change && Protocol::IsValid(*change) && Protocol::IsBuiltHolder(*change);
		const auto sent = change;
		if (built) {
			change->builder = builtHolderKey(a_player, *change);
		}
		// With the rule off the book is only kept for a later run: no container has a keeper. Nor ever a built one: storage
		// is kept by a plugin's reference (StorageBook).
		const auto keeper = options.rules.KeepsStorage() && change && Protocol::IsValid(*change) && !built ? storage.KeeperOf(change->container) : std::nullopt;
		const bool atFriends = keeper && *keeper != a_player.id;
		// The budget first, before the book is asked or anything answered: a friend's moves at storage another game keeps
		// have their own (STORAGE_MOVE_BURST), everything else the event budget.
		const auto now = Clock::now();
		const bool allowed = atFriends || a_late ? budgetOf(a_player).storageMoves.Take(now) : allowEvent(a_player);
		if (!change || (!built && !Protocol::IsValid(*change))) {
			return;
		}
		// A friend's move at storage another game keeps (common/StorageBook.h) goes through only if the book can check it.
		// Whatever doesn't go through is refused to their game, which undoes it: their item left their inventory (or came
		// into it) already, and a move dropped without a word would lose it, or dupe it. Past the refusals' own budget a
		// move gets no answer at all: their game keeps it on its way and sends it again late at its next settle. So is every
		// move at a built holder the session doesn't number (past that budget it stays done in their game alone).
		const auto refuse = [&](Protocol::StorageReason a_reason) {
			if (!budgetOf(a_player).storageRefusals.Take(now)) {
				if (built) {
					++builtHoldersUnanswered;
				} else {
					++storageUnanswered;
				}
				return;
			}
			if (built) {
				++builtHoldersRefused;
				if (!std::exchange(builtRefusedLogged, true)) {
					log(std::format("server: a move of player {}'s at a built container ({:08X}) isn't kept ({}): refused, and their game undoes it", a_player.id, sent->container,
						change->builder == 0 ? "no such piece kept" : "past a budget or a share"));
				}
				send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ sent->container, sent->item, sent->count, Protocol::STORAGE_NOT_NUMBERED, a_reason, sent->builder }), true);
				return;
			}
			++storageRefused;
			send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ change->container, change->item, change->count, Protocol::STORAGE_NOT_NUMBERED, a_reason }), true);
		};
		if (!allowed) {
			if (atFriends || a_late || built) {
				refuse(Protocol::StorageReason::kCantHold);
			}
			return;
		}
		if (built && change->builder == 0) {
			refuse(Protocol::StorageReason::kClosed);  // no such piece kept: nobody's to change
			return;
		}
		// A built piece is emptied by the session alone, as it leaves the building (builtGone); no game reports one (a
		// player's container is storage, never told bare). And a take at a piece someone else built is made at their copy,
		// which holds what the session has in the piece (BuiltStock) and nothing of what its builder keeps there: one of more
		// is refused, so their game undoes it and the builder's own things stay. The host's own game is not judged so.
		if (built && change->item == Protocol::CONTAINER_EMPTIED) {
			refusedOnce(a_player, "emptying of a built container", std::format("{:08X}", change->container));
			return;
		}
		if (built && !a_player.local && sent->builder != a_player.id && !builtStock.TakeFits(*change)) {
			refusedOnce(a_player, "take at a built container past what the session put there",
				std::format("{} of {:08X} at {:08X}, the session has {}", -change->count, change->item, change->container,
					builtStock.Of({ change->builder, change->container }, change->item)));
			refuse(Protocol::StorageReason::kNotHeld);
			return;
		}
		if (a_late && !atFriends) {
			refuse(Protocol::StorageReason::kClosed);  // a late move is only ever one at storage another game keeps
			return;
		}
		// A move at a container the host's game gave back a moment ago, by a player who was viewing it then: made at the true
		// copy as their menu showed it, and on its way as the view closed. Numbered now it would be a move at a container
		// nobody keeps, which no game applies, and the item would be gone: refused, so their game puts it back.
		if (!keeper && options.rules.KeepsStorage() && !built) {
			if (const auto given = storageGivenBack.find(change->container); given != storageGivenBack.end()) {
				if (now - given->second.at >= STORAGE_GIVEN_BACK_FOR) {
					storageGivenBack.erase(given);
				} else if (std::ranges::contains(given->second.viewers, a_player.id)) {
					refuse(Protocol::StorageReason::kClosed);
					return;
				}
			}
		}
		// Their game hasn't settled its moves since their world last loaded (Protocol::StorageSettle): nothing it does at
		// storage another game keeps goes through until it has, so their moves the true copy undoes are still there to undo.
		if (atFriends && !a_late && !a_player.storageSettled) {
			refuse(Protocol::StorageReason::kClosed);
			return;
		}
		const auto verdict = !atFriends ? (keeper ? StorageBook::Verdict::kKeeper : StorageBook::Verdict::kNotStorage) :
		                                  storage.Check(a_player.id, *change, [&](std::uint32_t a_keeper, std::uint32_t a_item) {
			if ((a_item >> 24) == 0xFF) {
				return false;  // made in their game alone: no other has it
			}
			const auto holder = std::ranges::find_if(players, [&](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.id == a_keeper; });
			const auto numbering = holder != players.end() ? numberingOf(holder->second) : nullptr;
			return !numbering || numbering->ToLocal(a_item).has_value();
		}, a_late);
		const bool checked = verdict == StorageBook::Verdict::kAccept;  // (and a built holder's: answered too, below)
		switch (verdict) {
		case StorageBook::Verdict::kClosed:
			refuse(Protocol::StorageReason::kClosed);
			return;
		case StorageBook::Verdict::kNotViewing:
			refuse(Protocol::StorageReason::kNotViewing);
			return;
		case StorageBook::Verdict::kNotHeld:
			refuse(Protocol::StorageReason::kNotHeld);
			return;
		case StorageBook::Verdict::kCantHold:
			refuse(Protocol::StorageReason::kCantHold);
			return;
		default:
			break;
		}
		// The builder's own move at their own piece past the session's table or their share of it: it is made in the piece, and
		// their game never needs it told back, so it is summed as a machine's is. A friend can't take what they took.
		const auto notNumbered = [&] {
			if (built && sent->builder == a_player.id) {
				sumBuilt(a_player, std::span{ &*change, 1 });
			} else if (checked || built) {
				refuse(Protocol::StorageReason::kCantHold);
			}
		};
		if (logFull()) {
			notNumbered();
			return;
		}
		// Their share of the session's table, by player ID (saved with the session) and by budget (this run).
		// The host's own game has none (see withinShare).
		if (!a_player.local && containersAuthored[a_player.id] >= options.maxContainerChangesPerPlayer) {
			if (!std::exchange(budgetOf(a_player).shareLogged[kContainers], true)) {
				log(std::format("server: player {} has made {} container changes this session, their share; no more of theirs are kept", a_player.id, containersAuthored[a_player.id]));
			}
			notNumbered();
			return;
		}
		if (!withinShare(a_player, kContainers)) {
			notNumbered();
			return;
		}
		++containersAuthored[a_player.id];
		++budgetOf(a_player).added[kContainers];
		const auto index = static_cast<std::uint32_t>(containerChanges.size());
		containerChanges.push_back({ index, a_player.id, *change });
		if (!storage.Numbered(containerChanges.back())) {
			// The keeper's own take of what a friend's take, numbered first, had: its game finds the friend's short.
			log(std::format("server: storage {:08X} held less of {:08X} than player {} took", change->container, change->item, a_player.id));
		}
		if (pileKept() && keeper) {
			pileLog();
			pile.Moved(a_player.id, *change, index, heldNow(change->container, change->item));
		}
		noteFill(kContainers, changesUsed());
		touched();
		if (built) {
			builtHolders.insert({ change->builder, change->container });  // a scrap of the piece empties it (handleWorkshopItem)
			builtStock.Numbered(containerChanges.back().change);
		}
		// Not to a player owed the world state: it carries this change, in order after the ones before it.
		// Nor to one whose hello waits for their budget: their game restarted, and the hello's world state
		// carries it. Their new game takes what comes before its Welcome too, and an echo would move its
		// count of what it has past changes its save lacks. A built holder is told each game as its key is to it
		// (containerChangeFor): the builder's own game hears its own piece named as its own.
		const auto packet = Protocol::Encode(containerChanges.back());
		for (const auto& [key, other] : players) {
			if (other.welcomed && !other.worldStateOwed && other.waitingHello.empty()) {
				send(key, built ? Protocol::Encode(containerChangeFor(containerChanges.back(), other)) : packet, true);
			}
		}
	};

	const auto handleContainer = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		takeContainerChange(a_player, a_player.welcomed ? Protocol::DecodeContainerChange(a_data) : std::nullopt, false);
	};

	// What the sender's machines moved in containers of their own (Protocol::MachineMoves). Never refused: past the event
	// budget what came out is counted all the same (or a friend could take it again), and what went in is let go.
	const auto handleMachineMoves = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		const bool allowed = allowEvent(a_player);
		const auto moves = Protocol::DecodeMachineMoves(a_data);
		if (!moves) {
			return;
		}
		std::vector<Protocol::ContainerChange> changes;
		for (const auto& move : moves->moves) {
			Protocol::ContainerChange change{ move.refId, move.item, move.count, a_player.id };
			change.builder = builtHolderKey(a_player, change);
			if (change.builder != 0 && (allowed || change.count < 0)) {  // (0: the session keeps no such piece)
				changes.push_back(change);
			}
		}
		sumBuilt(a_player, changes);
	};

	// A built piece the session's loot named (builtHolders) leaves the session's building, whichever way: its builder's
	// scrap (handleWorkshopItem), or their world lacking it (handleWorkshopGone: a crash, an older save loaded). Its emptying
	// is numbered, by nobody, in order with the changes at it. Every game's book of what the piece holds
	// (BuiltHolders::Book) starts again from it, and its builder's game lets go of what still waits for that ID (LootSync),
	// so a new piece their game gives the same ID later holds nothing of the old one's, in a joiner's game too. (What the
	// piece held is in its builder's world: the engine's scrap puts it in their workbench.)
	const auto builtGone = [&](const WorkshopStore::Key& a_key) {
		if (logFull() || builtHolders.erase(a_key) == 0) {
			return;
		}
		const auto numbered = static_cast<std::uint32_t>(containerChanges.size());
		containerChanges.push_back({ numbered, 0, { a_key.second, Protocol::CONTAINER_EMPTIED, -1, a_key.first } });
		builtStock.Numbered(containerChanges.back().change);
		noteFill(kContainers, changesUsed());
		touched();
		for (const auto& [key, other] : players) {
			if (other.welcomed && !other.worldStateOwed && other.waitingHello.empty()) {
				send(key, Protocol::Encode(containerChangeFor(containerChanges.back(), other)), true);
			}
		}
	};

	// A container gifts may lie in is gone for everyone (a piece players built, scrapped or lost from its builder's world; a
	// piece of the world scrapped): its gifts fall loose where it stood (DropStore::Loosen, a_at its last place if known), the
	// same drops lying loose now, told to every game as such (each game's Gifts lets go of them, its Drops shows them on the
	// ground). Nothing is lost with the container, whether or not the session's loot ever named it.
	const auto giftsHolderGone = [&](std::uint32_t a_holder, std::uint32_t a_builder, const std::optional<std::array<float, 3>>& a_at) {
		const auto loose = drops.Loosen(a_holder, a_builder, a_at);
		if (loose.empty()) {
			return;
		}
		touched();
		saveRequested = true;
		for (const auto& drop : loose) {
			broadcast(Protocol::Encode(drop, Protocol::MessageType::kDropPlaced), true, 0);
		}
		log(std::format("server: a container {:08X} that held {} gifts is gone; they lie loose where it stood", a_holder, loose.size()));
	};
	// A gift laid in the session (confirmed, given back, a record's) whose container is gone lies loose instead: what to tell
	// everyone of it (the drops loosened with it, or it as it is).
	const auto laidDrops = [&](const Protocol::DroppedItem& a_drop) -> std::vector<Protocol::DroppedItem> {
		if (a_drop.holder == 0 || workshop.HolderStands(a_drop.holder, a_drop.holderBuilder)) {
			return { a_drop };
		}
		auto loose = drops.Loosen(a_drop.holder, a_drop.holderBuilder, std::nullopt);
		return loose.empty() ? std::vector<Protocol::DroppedItem>{ a_drop } : loose;
	};

	// Shared storage (common/StorageBook.h). The host's game lists what one of its storage containers holds, and so claims
	// it; any other game's listing is nobody's truth and is ignored. The friends viewing it see it as it is now.
	bool storageFullLogged = false;
	const auto handleReportStorage = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!options.rules.KeepsStorage() || !allowEvent(a_player)) {
			return;
		}
		const auto listing = Protocol::DecodeStorageListing(a_data);
		if (!listing) {
			return;
		}
		bool changed = false;
		const auto listed = storage.List(a_player.id, a_player.local, *listing, containerChanges, &changed);
		const bool claimed = listed == StorageBook::Listed::kClaimed;
		switch (listed) {
		case StorageBook::Listed::kNotHost:
			return;
		case StorageBook::Listed::kFull:
			if (!std::exchange(storageFullLogged, true)) {
				log(std::format("server: {} storage containers are shared, the most there may be; others stay each player's own", storage.Size()));
			}
			return;
		case StorageBook::Listed::kClaimed:
		case StorageBook::Listed::kTaken:
			break;
		}
		if (changed) {
			touched();
			storageGivenBack.erase(listing->container);  // kept again: a move at it is checked by the book
			sendStorageOwners({ { listing->container, a_player.id, storage.Since(listing->container) } }, 0);
		}
		if (claimed) {
			// What friends put in it before (ordinary loot then) comes back out of the true copy, after the games know who keeps
			// it (so theirs skip it) and before anyone views it: those items are in their own copies, or back in a world they
			// loaded, already (StorageBook::BeforeClaim). Numbered as changes by nobody, counted against the friend whose they are.
			std::size_t unput = 0;
			const auto  first = containerChanges.size();
			for (const auto& [change, player] : storage.BeforeClaim(listing->container, containerChanges)) {
				if (logFull()) {
					break;
				}
				++containersAuthored[player];
				const auto numbered = numberByNobody(change);
				if (pileKept()) {
					pile.Unput(numbered, player, -change.count);  // theirs alone now: their game is told, and may put it into the pile
				}
				unput += static_cast<std::size_t>(-static_cast<std::int64_t>(change.count));
			}
			sendNumbered(first);
			if (unput != 0) {
				log(std::format("server: storage {:08X} claimed: {} items friends put in it before go back out of the host's copy", listing->container, unput));
			}
		}
		if (pileKept()) {
			pile.Listed(listing->container, storage.HeldAll(listing->container), a_player.id, (listing->flags & Protocol::StorageListing::kHostUsed) != 0);
			touched();
		}
		const auto viewers = storage.Viewers(listing->container);
		if (!viewers.empty()) {
			const auto packet = Protocol::Encode(storage.ContentsOf(listing->container, static_cast<std::uint32_t>(containerChanges.size())), Protocol::MessageType::kStorageContents);
			for (const auto& [key, other] : players) {
				if (other.welcomed && std::ranges::contains(viewers, other.id)) {
					send(key, packet, true);
				}
			}
		}
	};

	// The host's game gives back a container it kept (a workbench of a settlement its player no longer owns): nobody keeps
	// it from the next change on, the friends viewing it are told it closed, and every game hears it has no owner (an entry
	// of Protocol::StorageOwners with owner 0), the host's too: its game keeps the pile until that word, so what was
	// numbered before it still lands in the true copy. From the host's game alone, for one it keeps.
	const auto releaseStorage = [&](std::uint32_t a_keeper, std::uint32_t a_container) {
		const auto closed = storage.Release(a_keeper, a_container, containerChanges.size());
		if (!closed) {
			return;
		}
		tellViewsClosed(*closed);
		if (benchLinks.erase(a_container) != 0) {
			broadcast(Protocol::Encode(Protocol::BenchLinks{ a_container, {} }, Protocol::MessageType::kBenchLinks), true, keyOfPlayer(a_keeper));
		}
		const auto now = Clock::now();
		std::erase_if(storageGivenBack, [&](const auto& a_entry) { return now - a_entry.second.at >= STORAGE_GIVEN_BACK_FOR; });
		if (!closed->empty() && storageGivenBack.size() < StorageBook::Book::MAX_CONTAINERS) {
			auto& given = storageGivenBack[a_container];
			given.viewers.clear();
			for (const auto& view : *closed) {
				given.viewers.push_back(view.viewer);
			}
			given.at = now;
		}
		touched();
		sendStorageOwners({ { a_container, 0, static_cast<std::uint32_t>(containerChanges.size()) } }, 0);
		log(std::format("server: storage {:08X} given back by the host's game: nobody keeps it from change {} on ({} views closed)", a_container,
			containerChanges.size(), closed->size()));
	};

	const auto handleReleaseStorage = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!options.rules.KeepsStorage() || !allowEvent(a_player)) {
			return;
		}
		const auto release = Protocol::DecodeStorageRelease(a_data);
		if (!release || !a_player.local || storage.KeeperOf(release->container) != a_player.id) {
			return;
		}
		// Friends' shares in it go out first, those of friends who are away too: handing one over is a numbered change, done in
		// their world as they come back (pileWork). Until then nobody views it.
		if (!pile.SharesOf(0, release->container).empty() || pile.Pending(0, release->container, containerChanges) != 0) {
			if (pileReleasing.emplace(release->container, Clock::now()).second) {
				for (const auto viewer : storage.Viewers(release->container)) {
					storage.Close(viewer, release->container);
					send(keyOfPlayer(viewer), Protocol::Encode(Protocol::StorageRefusal{ release->container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
				}
			}
			return;
		}
		pile.Forget(release->container);
		releaseStorage(a_player.id, release->container);
	};

	// The keeper's game named the workbenches its supply lines link to one it keeps: kept, and told the others when it changed.
	// From the workbench's keeper alone (a game can't speak for a workbench it doesn't keep), at most one entry per container
	// the book keeps.
	const auto handleBenchLinks = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!options.rules.KeepsStorage() || !allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeBenchLinks(a_data);
		if (!report || storage.KeeperOf(report->bench) != a_player.id) {
			return;
		}
		const auto it = benchLinks.find(report->bench);
		if (it != benchLinks.end() ? it->second == report->links : report->links.empty()) {
			return;
		}
		if (it == benchLinks.end() && benchLinks.size() >= StorageBook::Book::MAX_CONTAINERS) {
			return;
		}
		if (report->links.empty()) {
			benchLinks.erase(report->bench);
		} else {
			benchLinks[report->bench] = report->links;
		}
		broadcast(Protocol::Encode(*report, Protocol::MessageType::kBenchLinks), true, a_player.key);
	};

	// A friend opened (or closed) their copy of storage another game keeps: what it holds, to show, or that it is closed.
	const auto handleViewStorage = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!options.rules.KeepsStorage() || !allowEvent(a_player)) {
			return;
		}
		const auto view = Protocol::DecodeStorageView(a_data);
		if (!view) {
			return;
		}
		if (!view->open) {
			storage.Close(a_player.id, view->container);
			return;
		}
		// Contents are up to ~8 KB: a few a second at most (their game asks again only once an answer has come). One past
		// that is answered closed, as their game can't be left waiting with its menu open.
		if (!budgetOf(a_player).storageViews.Take(Clock::now()) || !storageViewsAll.Take(Clock::now())) {
			storage.Close(a_player.id, view->container);
			if (budgetOf(a_player).storageRefusals.Take(Clock::now())) {
				send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ view->container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
			}
			return;
		}
		// Their game hasn't settled its moves since their world last loaded: no view until it has (see takeContainerChange).
		// (Nor one whose shares are being handed out: the view would show what is on its way to somebody.)
		const bool open = options.rules.sharedStorage && a_player.storageSettled && !a_player.leavingAt && !pileStopping && !pileReleasing.contains(view->container);
		const auto shown = open ? storage.Open(a_player.id, view->container, static_cast<std::uint32_t>(containerChanges.size())) :
		                                             StorageBook::Viewed{ storage.KeeperOf(view->container) ? StorageBook::Viewed::Kind::kClosed : StorageBook::Viewed::Kind::kNotStorage };
		switch (shown.kind) {
		case StorageBook::Viewed::Kind::kShown:
			// Before the contents: their own stash goes into the pile as those are shown, without what the host's copy has already.
			if (pileOn()) {
				Protocol::StorageListing earlier{ view->container, 0, {} };
				for (const auto& [item, count] : storage.Earlier(view->container, containerChanges, pile.UnputOf(a_player.id))) {
					if (earlier.stacks.size() < Protocol::MAX_STORAGE_STACKS) {
						earlier.stacks.push_back({ item, static_cast<std::int32_t>((std::min<std::int64_t>)(count, Protocol::MAX_ITEM_COUNT)) });
					}
				}
				if (!earlier.stacks.empty()) {
					send(a_player.key, Protocol::Encode(earlier, Protocol::MessageType::kStorageEarlier), true);
				}
			}
			send(a_player.key, Protocol::Encode(shown.contents, Protocol::MessageType::kStorageContents), true);
			break;
		case StorageBook::Viewed::Kind::kClosed:
		case StorageBook::Viewed::Kind::kNotStorage:
			send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ view->container, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
			break;
		case StorageBook::Viewed::Kind::kOwn:
			break;
		}
	};

	// The keeper's game applied a friend's numbered take and its container held less: the friend's game gives back what
	// was missing (its player has an item the session's storage never had).
	const auto handleStorageShort = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if ((!options.rules.KeepsStorage() && pile.Idle()) || !allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeStorageShort(a_data);
		const auto refusal = report ? storage.Short(a_player.id, *report, containerChanges) : std::nullopt;
		if (!refusal) {
			return;
		}
		const auto held = heldNow(refusal->second.container, refusal->second.item);
		if (const auto mark = pile.MarkOf(report->index); mark && mark->kind == Protocol::PileKind::kBack) {
			// A share out of the pile: its owner is handed what there was, no more (StoragePile::Book::Done reads it here).
			pile.Short(report->index, report->missing, false, held, containerChanges);
			containerChanges[report->index].change.count += report->missing;
			touched();
			log(std::format("server: storage {:08X} held {} fewer of {:08X} than player {}'s share of it (change #{}); they get what there was", refusal->second.container,
				report->missing, refusal->second.item, mark->playerId, report->index));
			return;
		}
		pile.Short(report->index, report->missing, storage.Reversed(report->index), held, containerChanges);
		if (refusal->first == 0) {
			log(std::format("server: storage {:08X} held {} fewer of {:08X} than given up for change #{}", refusal->second.container, report->missing, refusal->second.item,
				report->index));
			return;
		}
		// The friend's change as it was in the end: a catch-up (a load, a rejoin) brings the take of what the container had,
		// so a game that applies it again gives no more than that, and the true copy undoing it (a settle) puts back only
		// that. A change by nobody stays as numbered: no game counts it as its own.
		containerChanges[report->index].change.count += report->missing;
		touched();
		// Undone in the true copy already (their game loaded a save from before it): what the container never gave goes out again.
		std::int32_t owed = 0;
		if (const auto change = storage.Unpay(report->index, report->missing, containerChanges, owed); owed > 0) {
			const bool room = change && !logFull();
			if (room) {
				const auto numbered = numberByNobody(*change);
				pile.Unpaid(report->index, *change, heldNow(change->container, change->item));
				sendNumbered(numbered);
			}
			log(std::format("server: player {}'s take #{} was undone before storage {:08X} was found short of it: {} of the {} put back for it go out again", refusal->first,
				report->index, refusal->second.container, room ? -change->count : 0, owed));
		}
		const auto taker = std::ranges::find_if(players, [&](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.id == refusal->first; });
		if (taker == players.end()) {
			log(std::format("server: player {} took {} of {:08X} from storage {:08X} that held less (change #{}); they are away: their game is asked to give it back as they return", refusal->first,
				-refusal->second.count, refusal->second.item, refusal->second.container, refusal->second.index));
			return;
		}
		log(std::format("server: player {} took {} of {:08X} from storage {:08X} that held less (change #{}); their game is asked to give it back", refusal->first,
			-refusal->second.count, refusal->second.item, refusal->second.container, refusal->second.index));
		send(taker->first, Protocol::Encode(refusal->second), true);
	};

	// A friend's game settles its moves at storage another game keeps, once the world state a load or a rejoin asked for
	// has come (Protocol::StorageSettle). The true copy is put right, never their inventory (a player can always move an
	// item out of their own inventory first, never out of the host's container without the server): each of their
	// numbered moves their world lacks is undone there, and each undone before that their world has after all is done
	// again, as changes by nobody (player 0) that every game applies as another's. What goes into the true copy goes
	// first, so what comes out is held back only by what others took meanwhile. Their moves the session never numbered
	// (lost with the connection) go through late. Until it comes, their views and moves there are refused.
	const auto handleStorageSettle = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed || !options.rules.KeepsStorage() || a_player.storageSettled || a_player.worldStateOwed) {
			return;
		}
		const auto settle = Protocol::DecodeStorageSettle(a_data);
		if (!settle || settle->asked != a_player.worldAsked) {
			return;  // a marker for a world state before their last request: the settle for the last comes after it
		}
		const auto to = (std::min<std::uint32_t>)(settle->next, static_cast<std::uint32_t>(containerChanges.size()));
		const auto from = (std::min)(settle->lacksFrom, to);
		std::set<std::uint32_t> lacking;
		for (const auto index : settle->lacking) {
			if (index >= from && index < to) {
				lacking.insert(index);
			}
		}
		std::vector<std::pair<std::uint32_t, bool>> work;  // (index, their world has it)
		for (const auto index : lacking) {
			work.push_back({ index, false });
		}
		for (const auto index : storage.ReversedOf(a_player.id, from, to)) {
			if (!lacking.contains(index)) {
				work.push_back({ index, true });
			}
		}
		// Into the true copy first (a take undone, a put done again), then out of it.
		const auto adds = [&](const std::pair<std::uint32_t, bool>& a_work) { return (containerChanges[a_work.first].change.count < 0) != a_work.second; };
		std::ranges::stable_partition(work, adds);
		std::size_t undone = 0;
		std::size_t redone = 0;
		// Each change is counted against the settler's own share of the log, like their moves: undoing and doing again
		// their moves between two saves can't fill the table for everyone. All of it goes, or none: a settle cut part way
		// could put back a take's items and leave the matching put's in, in two worlds at once. Past their share (or a full
		// log) they stay unsettled (no view, no move at storage others keep) until a later settle, with room, puts it right.
		std::size_t planned = 0;
		for (const auto& [index, has] : work) {
			planned += storage.Settle(a_player.id, index, has, containerChanges, false) ? 1 : 0;
		}
		// What their world owes the one pile of the stash it has in there (StoragePile::Book::Debt).
		std::map<StoragePile::Book::Key, std::int32_t> debts;
		for (const auto& key : pile.DebtsOf(a_player.id)) {
			debts[key] = 0;
		}
		for (const auto& told : settle->debts) {
			debts[{ told.container, told.item }] = told.count;
		}
		for (const auto& [key, owed] : debts) {
			planned += pile.DebtDiffers(a_player.id, key.first, key.second, owed) ? 1 : 0;
		}
		const bool shared = a_player.local || planned == 0 ||
		                    (containersAuthored[a_player.id] + planned <= options.maxContainerChangesPerPlayer &&
								budgetOf(a_player).added[kContainers] + planned <= options.maxContainerChangesPerPlayer);
		const bool cut = !shared || (planned != 0 && logFull(planned));
		if (cut) {
			work.clear();
			debts.clear();
		}
		constexpr std::size_t kShortfallLinesPerSettle = 8;
		std::size_t           shortfalls = 0;
		for (const auto& [index, has] : work) {
			// What the move calls for before the true copy's own count caps it. Nothing for a move already undone (or not the
			// settler's own to undo here): the true copy does nothing for it, and that is no shortfall.
			const auto wanted = storage.Settle(a_player.id, index, has, containerChanges, false);
			// The one pile: a put undone is paid by the shares it became or was used from, and only what they pay comes out.
			const auto move = containerChanges[index].change;
			const bool shares = pile.Knows(move.container);
			if (shares && wanted && move.count > 0 && !has) {
				// Handed back to them already (HandedOver): called back from their stash first, or they had it twice.
				const auto back = (std::min<std::int64_t>)(move.count, pile.HandedOver(a_player.id, move.container, move.item));
				if (back > 0 && !logFull(2)) {
					const Protocol::ContainerChange recall{ move.container, move.item, static_cast<std::int32_t>(back) };
					const auto                      called = numberByNobody(recall);
					pile.Merged(called, a_player.id, recall, heldNow(recall.container, recall.item));
					sendNumbered(called);
				}
			}
			const auto paid = shares && wanted && move.count > 0 && !has ? std::optional{ pile.PutUndone(a_player.id, index, move, -static_cast<std::int64_t>(wanted->count)) } : std::nullopt;
			const auto change = storage.Settle(a_player.id, index, has, containerChanges, true, paid);
			// A settle may hold thousands of moves (MAX_STORAGE_LACKING): the first few get a line each, the rest are counted.
			if (wanted && wanted->count < 0 && (change ? change->count : 0) > wanted->count && ++shortfalls <= kShortfallLinesPerSettle) {
				log(std::format("server: storage {:08X} held {} fewer of {:08X} than {} player {}'s move #{} needed to take out; only what it held went", containerChanges[index].change.container,
					(change ? change->count : 0) - wanted->count, containerChanges[index].change.item, has ? "doing again" : "undoing", a_player.id, index));
			}
			if (!change) {
				continue;
			}
			if (!a_player.local) {
				++containersAuthored[a_player.id];
				++budgetOf(a_player).added[kContainers];
			}
			const auto numbered = numberByNobody(*change);
			if (shares) {
				const auto now = heldNow(change->container, change->item);
				if (move.count > 0 && has) {
					pile.PutRedone(a_player.id, index, move, change->count);
				} else if (move.count < 0 && !has) {
					pile.TakeUndone(a_player.id, index, move, change->count);
				} else if (move.count < 0) {
					pileLog();
					pile.Moved(a_player.id, *change, index, now);
				}
				pile.Fitted(*change, now);
			}
			++(has ? redone : undone);
			sendNumbered(numbered);
		}
		const auto firstDebt = containerChanges.size();
		for (const auto& [key, owed] : debts) {
			std::int64_t unpaid = 0;
			const auto   count = pile.Debt(a_player.id, key.first, key.second, owed, unpaid);
			pileDebt(a_player.id, key.first, key.second, count, unpaid);
		}
		sendNumbered(firstDebt);
		if (shortfalls > kShortfallLinesPerSettle) {
			log(std::format("server: and {} more of player {}'s moves found storage holding less than they needed to take out", shortfalls - kShortfallLinesPerSettle,
				a_player.id));
		}
		a_player.storageSettled = !cut;
		if (cut) {
			log(std::format("server: player {}'s storage moves can't all be put right ({} changes, past their share of the container table or a full one); "
							"none is made, and storage others keep stays closed to them until a later settle can",
				a_player.id, planned));
			// Their game thinks it settled (one settle a catch-up): it is told, once, so its player is too and not left to
			// find every shared chest closed one by one.
			send(a_player.key, Protocol::Encode(Protocol::StorageRefusal{ 0, 0, 0, Protocol::STORAGE_NOT_NUMBERED, Protocol::StorageReason::kClosed }), true);
		}
		if (undone + redone != 0) {
			storageUndone += undone + redone;
			log(std::format("server: storage undid {} and did again {} of player {}'s moves for their loaded world ({} this run)", undone, redone, a_player.id, storageUndone));
		}
		if (!settle->late.empty()) {
			log(std::format("server: player {}'s game sends {} storage moves the session never numbered", a_player.id, settle->late.size()));
		}
		for (const auto& change : settle->late) {
			takeContainerChange(a_player, change, true);
		}
	};

	// A friend's own stash at a container goes into the one pile, all of it at once: each item is numbered as a change by nobody,
	// marked as theirs. What can't go in is refused, and their game puts it back into their own copy.
	const auto handleReportStash = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		const auto report = Protocol::DecodeStashReport(a_data);
		if (!report) {
			return;
		}
		std::map<Protocol::StashReason, std::vector<Protocol::StorageStack>> refused;
		const auto keeper = storage.KeeperOf(report->container);
		// (Past their event budget it is refused, never dropped: the stash left their copy already.)
		if (!allowEvent(a_player) || !pileOn() || a_player.local || !keeper || *keeper == a_player.id || !a_player.storageSettled || a_player.leavingAt || pileStopping ||
			pileReleasing.contains(report->container) || !storage.Fresh(report->container) || !pile.Knows(report->container) ||
			!std::ranges::contains(storage.Viewers(report->container), a_player.id)) {
			refused[Protocol::StashReason::kClosed] = report->stacks;
		} else {
			const auto host = playerById(*keeper);
			const auto numbering = host ? numberingOf(*host) : nullptr;
			const auto first = containerChanges.size();
			for (const auto& stack : report->stacks) {
				if ((stack.item >> 24) == 0xFF || (numbering && !numbering->ToLocal(stack.item)) || !storage.HasPlace(report->container, stack.item)) {
					refused[Protocol::StashReason::kCantHold].push_back(stack);
					continue;
				}
				pileLog();
				if (!pile.MayMerge(a_player.id, report->container, stack.item)) {
					refused[Protocol::StashReason::kPileFull].push_back(stack);
					continue;
				}
				const Protocol::ContainerChange change{ report->container, stack.item, stack.count };
				const auto                      index = numberByNobody(change);
				pile.Merged(index, a_player.id, change, heldNow(change.container, change.item));
				// What their world owed and nobody could pay for comes out of it first.
				if (pile.Owes(a_player.id, change.container, change.item) != 0 && !logFull()) {
					std::int64_t unpaid = 0;
					const auto   paid = pile.Debt(a_player.id, change.container, change.item, unpaid);
					pileDebt(a_player.id, change.container, change.item, paid, unpaid);
				}
				++pileMerged;
			}
			if (containerChanges.size() != first) {
				saveRequested = true;  // the things are in nobody's own copy from here on
				sendNumbered(first);
				log(std::format("server: player {} put their stash into storage {:08X}: {} stacks", a_player.id, report->container, containerChanges.size() - first));
			}
		}
		for (const auto& [reason, stacks] : refused) {
			send(a_player.key, Protocol::Encode(Protocol::StashRefusal{ report->container, reason, stacks }), true);
		}
		if (refused.contains(Protocol::StashReason::kPileFull)) {
			if (!std::exchange(a_player.pileFullTold, true)) {
				log(std::format("server: the shared pile takes no more of player {}'s things: it may use {} of the session's {} container changes; they stay their own", a_player.id,
					maxWorldEntries / 3, maxWorldEntries));
			}
			if (!std::exchange(pileFullToldHost, true)) {
				for (const auto& [key, other] : players) {
					if (other.welcomed && other.local) {
						send(key, Protocol::Encode(Protocol::StashRefusal{ report->container, Protocol::StashReason::kPileFull, {} }), true);
					}
				}
			}
		}
	};

	// The host's game has the numbered changes up to there in its world: the shares those took out of the true copy are handed over.
	// What it found missing came before this, on the same link (handleStorageShort).
	const auto handlePileDone = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed || !a_player.local) {
			return;
		}
		const auto done = Protocol::DecodePileDone(a_data);
		if (!done || done->before > containerChanges.size()) {
			return;
		}
		pileDone = done->before;
		pileWaiting = done->waiting;
		const auto first = containerChanges.size();
		const auto shares = pile.Done(pileDone, containerChanges, pileWaiting);
		for (const auto& share : shares) {
			// (Its place in the log was kept: StoragePile::Book::Reserved.)
			pile.Given(numberByNobody({ share.container, share.item, 0 }), share);
			++pileGiven;
			std::int64_t unpaid = 0;  // their world pays what it owes with it first
			const auto   back = pile.Debt(share.player, share.container, share.item, unpaid);
			pileDebt(share.player, share.container, share.item, back, unpaid);
		}
		if (containerChanges.size() != first) {
			saveRequested = true;
			sendNumbered(first);
		}
		// Once told, a round that came to nothing leaves the log.
		for (const auto& share : shares) {
			for (const auto index : pile.Folded(share, containerChanges)) {
				containerChanges[index] = Protocol::Blank(index);
				++blankChanges;
			}
		}
		touched();
	};

	// What a game's world was made from: the host's goes to every friend who said theirs, now or later, whose own game judges whether
	// its things may go into the pile (StashWorld::Related). One that never gets there keeps them out.
	const auto handleWorldOrigin = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed || !allowEvent(a_player)) {
			return;
		}
		auto origin = Protocol::DecodeWorldOrigin(a_data);
		if (!origin) {
			return;
		}
		a_player.origin = std::move(origin);
		for (const auto& [key, other] : players) {
			if (!other.welcomed || !other.origin) {
				continue;
			}
			if (a_player.local && !other.local) {
				send(key, Protocol::Encode(*a_player.origin), true);
			} else if (!a_player.local && other.local) {
				send(a_player.key, Protocol::Encode(*other.origin), true);
			}
		}
	};

	const auto handleLeaving = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed || a_player.local || a_player.leavingAt || !Protocol::DecodeLeaving(a_data)) {
			return;
		}
		a_player.leavingAt = Clock::now();
		closeOwnViews(a_player);
	};

	// Every tick: shares go out of the pile, to a friend who leaves, to everyone here when the rule is off or the host stops the
	// session, and to everyone, here or away, from a container the host's game gives back. Each goes in two numbered changes: out of the
	// true copy here, and over to its owner once the host's game has done that (handlePileDone). Who left is let go once theirs is
	// out and the host's game has done all their takes: one it finds short is still theirs to give back.
	constexpr auto GOODBYE_HEARD_WITHIN = std::chrono::seconds{ 2 };  // past pileLeaveLimit; under Session's GOING_WITHIN
	const auto     pileWork = [&, GOODBYE_HEARD_WITHIN](Clock::time_point a_now) {
		if (handOutAsked.exchange(false) && !pileStopping) {
			pileStopping = a_now;
			for (auto& [key, player] : players) {
				if (player.welcomed) {
					closeOwnViews(player);
					if (!player.local && !player.leavingAt) {
						player.leavingAt = a_now;
					}
				}
			}
		}
		const bool leaving = std::ranges::any_of(players, [](const auto& a_entry) { return a_entry.second.leavingAt && !a_entry.second.goodbyeSaid; });
		if (!leaving && pileReleasing.empty()) {
			// (A stop closes every link at once and drops what is still on its way: each friend's game says its goodbye back first.)
			const bool unheard = pileStopping && a_now - *pileStopping < options.pileLeaveLimit + GOODBYE_HEARD_WITHIN &&
			                     std::ranges::any_of(players, [](const auto& a_entry) { return a_entry.second.goodbyeSaid && !a_entry.second.goodbyeHeard; });
			if (pileStopping && !handedOut && !unheard) {
				saveRequested = true;
				handedOut = true;  // (what is an absent friend's waits in the session)
			}
			if (pileOn() || pile.Idle()) {
				return;
			}
		}
		const auto host = std::ranges::find_if(players, [](const auto& a_entry) { return a_entry.second.welcomed && a_entry.second.local; });
		const bool hostHere = host != players.end() && !host->second.worldStateOwed && host->second.waitingHello.empty();
		const auto first = containerChanges.size();
		const auto out = [&](const std::vector<StoragePile::Book::Share>& a_shares) {
			for (const auto& share : a_shares) {
				// (With the rule off nobody lists the container, nor one given back since the host loaded a save in which it isn't
				// theirs: what the host's world lacks of it, it says.)
				if (!hostHere || changesUsed() >= maxWorldEntries ||
					(options.rules.KeepsStorage() && !storage.Fresh(share.container) && !pileReleasing.contains(share.container))) {
					continue;
				}
				const Protocol::ContainerChange change{ share.container, share.item, -static_cast<std::int32_t>((std::min<std::int64_t>)(share.count, Protocol::MAX_ITEM_COUNT)) };
				const auto                      index = numberByNobody(change);
				pile.Out(index, share.player, change, heldNow(change.container, change.item));
			}
		};
		for (auto& [key, player] : players) {
			if (player.welcomed && !player.local && player.storageSettled && !player.worldStateOwed && player.waitingHello.empty() && (player.leavingAt || !pileOn())) {
				out(pile.SharesOf(player.id));
			}
		}
		for (const auto& [container, since] : pileReleasing) {
			out(pile.SharesOf(0, container));
		}
		sendNumbered(first);

		for (auto& [key, player] : players) {
			if (!player.welcomed || !player.leavingAt || player.goodbyeSaid) {
				continue;
			}
			const auto all = [&] {
				if (!pile.SharesOf(player.id).empty() || pile.Pending(player.id, 0, containerChanges) != 0) {
					return false;
				}
				if (!pileKept()) {
					return true;
				}
				if (!player.storageSettled || player.worldStateOwed ||
					std::ranges::any_of(pileWaiting, [&](std::uint32_t a_index) { return a_index < containerChanges.size() && containerChanges[a_index].playerId == player.id; })) {
					return false;
				}
				for (std::size_t i = pileDone; i < containerChanges.size(); ++i) {
					const auto& change = containerChanges[i];
					if (change.playerId == player.id && change.change.count < 0 && storage.KeeperOf(change.change.container)) {
						return false;
					}
				}
				return true;
			}();
			if (!all && a_now - *player.leavingAt < options.pileLeaveLimit) {
				continue;
			}
			player.goodbyeSaid = true;
			send(key, Protocol::Encode(Protocol::Goodbye{ all }), true);
			log(all ? std::format("server: player {} leaves with their share of the host's storage handed out", player.id) :
			          std::format("server: player {} leaves before their share of the host's storage was all handed out; the rest waits for them in the session", player.id));
			saveRequested = true;
		}
		for (auto it = pileReleasing.begin(); it != pileReleasing.end();) {
			const bool all = pile.SharesOf(0, it->first).empty() && pile.Pending(0, it->first, containerChanges) == 0;
			if (!all && a_now - it->second < options.pileLeaveLimit) {
				++it;
				continue;
			}
			if (!all) {
				log(std::format("server: storage {:08X} is given back with friends' shares still in it: they stay in the host's container", it->first));
			}
			const auto container = it->first;
			it = pileReleasing.erase(it);
			pile.Forget(container);
			if (const auto keeper = storage.KeeperOf(container)) {
				releaseStorage(*keeper, container);
			}
		}
	};

	// Not counted against the event budget, as a drop's reports aren't: the picker's game has the item already, so a report
	// dropped here leaves it lying in everyone else's world too. A flood is held by the share and the table's own limit.
	const auto handlePickup = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		auto pickup = Protocol::DecodeRefPickedUp(a_data);
		if (!pickup || !Protocol::IsShareableRef(pickup->refId) || pickedUp.size() >= maxWorldEntries || pickedUp.contains(pickup->refId) ||
			!withinShare(a_player, kPickups)) {
			return;
		}
		// The picker is the sender, whatever the report says: each receiving game judges a live pickup by where that player's
		// stand-in is (WorldSync::ApplyRemotePickup). Not judged here: a pickup kept through a lost link comes after its picker
		// has moved on (LinkOutbox), and one dropped here would be dropped from the session for good. The place goes on as
		// the picker's game said it.
		pickup->playerId = a_player.id;
		pickedUp.emplace(pickup->refId, a_player.id);
		objectPlaces.Forget(pickup->refId);  // in someone's pockets now, at no place
		++budgetOf(a_player).added[kPickups];
		noteFill(kPickups, pickedUp.size());
		touched();
		broadcast(Protocol::Encode(*pickup, Protocol::MessageType::kRefPickedUp), true, a_player.key);
	};

	const auto handleRefState = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto state = Protocol::DecodeRefState(a_data);
		if (!state || !Protocol::IsShareableRef(state->refId)) {
			return;
		}
		// Whether it was locked at the session's first word of it, for a session that goes back to before that (RefState::Mark).
		auto mark = Protocol::RefState::kPlain;
		if (const auto known = refStates.find(state->refId); known != refStates.end()) {
			mark = known->second.mark != Protocol::RefState::kPlain ? Protocol::RefState::kWasLocked : Protocol::RefState::kPlain;
		} else if (state->mark == Protocol::RefState::kWasLocked && state->locked == Protocol::RefState::kNo) {
			mark = Protocol::RefState::kWasLocked;
		}
		// A door the session doesn't know yet takes a place in the table, and from the player's share.
		if (!refStates.contains(state->refId)) {
			if (refStates.size() >= maxWorldEntries || !withinShare(a_player, kRefStates)) {
				return;
			}
			++budgetOf(a_player).added[kRefStates];
			noteFill(kRefStates, refStates.size() + 1);
		}
		auto& stored = refStates[state->refId];
		if (stored.SameState(*state)) {
			// An unlock goes to the others all the same. The thing may have locked again in every game since the session heard it
			// was open (a cell reset, a script), and a press on a lock that stays locked is said to nobody (DoorShare::StaysLocked):
			// one player picked it, and it stayed locked for the friend (the Super-Duper Mart's safe, the rig, 2026-12-27).
			if (state->locked == Protocol::RefState::kNo) {
				Protocol::RefState again = *state;
				again.playerId = a_player.id;
				again.mark = Protocol::RefState::kPlain;
				broadcast(Protocol::Encode(again, Protocol::MessageType::kRefStateChanged), true, a_player.key);
			}
			return;
		}
		stored = *state;
		touched();
		stored.playerId = 0;  // a world state names nobody: a joiner takes it as it is
		stored.mark = mark;
		Protocol::RefState relayed = *state;
		relayed.playerId = a_player.id;  // the others take it only if this player is near the thing
		relayed.mark = Protocol::RefState::kPlain;
		broadcast(Protocol::Encode(relayed, Protocol::MessageType::kRefStateChanged), true, a_player.key);
		// The reporter hears the session's answer too, as a world state (nobody's, so their game takes it as it is):
		// two players working the same door at the same moment each hear the other's report after sending their own,
		// and the one the server heard last would otherwise keep the other's state while the session, and everyone
		// else, keeps theirs. A report that stands is a repeat of what their game knows (DoorShare::Book), so it costs
		// them nothing.
		Protocol::RefState answer = stored;
		answer.mark = Protocol::RefState::kPlain;
		send(a_player.key, Protocol::Encode(answer, Protocol::MessageType::kRefStateChanged), true);
	};

	// Who runs an NPC's AI:
	// - nobody yet: the first player to claim it;
	// - a companion follows its player, so that player takes it over, unless it is also another
	//   player's companion (then the first keeps it);
	// - a player fighting or talking to it takes it over, unless it is someone's companion, or it changed hands or
	//   its runner claimed it again (with a hit of theirs, or while they talk to it) within Options::takeoverCooldown:
	//   two players fighting it would otherwise trade it every cooldown, and its AI started over in the taker's game
	//   each time. It stays with whoever hit it first until they stop hitting it; the other's hits reach it as damage
	//   (handleHealth's kReportDamage), as any non-runner's do;
	// - nobody takes over one down in its runner's game (its states say so: Ownership::down), with a companion claim
	//   neither: the taker's copy stood (or lay down for it), the runner's own lay there, and once it changed hands nothing
	//   stood that one up again. Scribe Haylen, knocked down in the host's game, was taken over by the joiner's ghoul's blow
	//   that took its copy down there too (a claim for a kill: CopyHealth::After), and lay down in the host's game for
	//   minutes while she stood and fought in the joiner's (rig, 2026-12-04). Its runner keeps it till it is up (NpcSync
	//   hands it to nobody either); the hitter's claim still notes them fighting it, and their hits reach it as damage;
	// - nobody takes over one its runner's player talks to (their status names it), with a companion claim neither, until
	//   that conversation is over.
	const auto ownedBy = [&](std::uint32_t a_playerId) {
		return static_cast<std::size_t>(std::ranges::count_if(actorOwners, [&](const auto& a_entry) { return a_entry.second.playerId == a_playerId; }));
	};
	const auto companionsOf = [&](std::uint32_t a_playerId) {
		return static_cast<std::size_t>(std::ranges::count_if(actorOwners, [&](const auto& a_entry) {
			return a_entry.second.playerId == a_playerId && a_entry.second.reason == Protocol::ClaimReason::kCompanion;
		}));
	};

	const auto handleClaims = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto claims = Protocol::DecodeClaims(a_data);
		if (!claims) {
			return;
		}
		using Reason = Protocol::ClaimReason;
		const auto                        now = Clock::now();
		std::vector<Protocol::ActorOwner> changed;
		std::vector<Protocol::ActorOwner> current;
		// How many NPCs (and companions) the player runs: counted once a packet, when a claim on an NPC
		// nobody runs needs it, and kept up to date as claims are granted (counting for every claim made a
		// packet of new IDs cost a scan of the whole table each).
		std::optional<std::size_t> owned;
		std::optional<std::size_t> companions;
		// Whether the player may run one more NPC nobody runs.
		const auto roomFor = [&](Reason a_reason) {
			if (!owned) {
				owned = ownedBy(a_player.id);
				companions = companionsOf(a_player.id);
			}
			return actorOwners.size() < Protocol::MAX_WORLD_STATE_ACTORS && *owned < Protocol::MAX_OWNED_PER_PLAYER && (a_reason != Reason::kCompanion || *companions < MAX_COMPANIONS_PER_PLAYER);
		};
		for (const auto& claim : *claims) {
			// A spawn is run by the game that made it, for good: it is in no other game to run. A player fighting their
			// copy of it is noted, so their kill is believed (handleSpawnDeath), and told who runs it.
			if (const auto spawn = spawns.find(claim.refId); spawn != spawns.end()) {
				if (claim.reason == Reason::kInteract) {
					noteFighting(a_player, claim.refId, now);
				}
				if (spawn->second.playerId != a_player.id) {
					current.push_back({ claim.refId, spawn->second.playerId });
				}
				continue;
			}
			if (!Protocol::IsShareableRef(claim.refId)) {
				continue;
			}
			// The dead can't be claimed, except by the host's game when a cell reset brought them back: the raiders of
			// a camp cleared days ago. Its game offers one only alive and loaded (NpcSync, never one it has dead:
			// WorldSync::MayClaim), and the host's world is the session's, so it is alive again for everyone and runs
			// in the host's game. Only well after the host's game last asked for the world and after the death, so a
			// copy alive only in an older save, or one the news of its death has not reached yet, is not taken for it.
			// A joiner's game can't do this (its world is not the session's). On a dedicated server the player here longest
			// does it in the host's place (hostPlayer): there is no other game whose world could be the session's. Nor
			// can the host's game while its last request for the world is unanswered (owed while its budget refills, or
			// dropped): what it has alive may be from the save it loaded.
			// An NPC the claiming game keeps essential never died there (its game holds the death: WorldSync::TryKill), so it
			// can't have come back. Its claim undoes only a death an older build saved by mistake (healable: those builds
			// took Dogmeat going down for dead, and he then went unrun and dead in everyone else's game), and only from the
			// host's game, whose world is the session's, offering to run it (not a hit or a press), with the claim granted:
			// the owner it gets tells every game it lives (WorldSync::OnActorOwners). A death seen in any run of this layout
			// stays: a quest's script kills even an essential NPC, and a friend's game can still keep it essential for a while.
			// Not a death the host's world made itself (hostDeaths): its game, never told it, has the NPC alive from a save from
			// before it (a quest's script killed it there), and that comes back as any other below.
			if (deadActors.contains(claim.refId) && claim.essential && !(a_player.local && hostDeaths.contains(claim.refId))) {
				// With no room to grant it, it stays dead until the host's game offers it again.
				if (!a_player.local || claim.reason == Reason::kInteract || !healable.contains(claim.refId) || !roomFor(claim.reason)) {
					continue;
				}
				deadActors.erase(claim.refId);
				healable.erase(claim.refId);
				hostDeaths.erase(claim.refId);
				deathPositions.erase(claim.refId);
				restFrom.erase(claim.refId);
				diedAt.erase(claim.refId);
				touched();
				log(std::format("server: {:08X}, dead in the saved session, is alive in the host's world and can't die there (essential); no longer dead in the session", claim.refId));
			}
			if (deadActors.contains(claim.refId)) {
				const auto died = diedAt.find(claim.refId);
				const bool cameBack = (a_player.local || &a_player == hostPlayer()) && !a_player.worldStale && claim.reason == Reason::kUnowned && now - a_player.worldAskedAt >= options.aliveAgainGrace &&
				                      (died == diedAt.end() || now - died->second >= options.aliveAgainGrace);
				if (!cameBack) {
					// A joiner's game has it alive (its own cell reset, or an older save): told it is dead, so it kills its copy
					// instead of fighting it alone and offering it every few seconds. The host's game is left to offer it again.
					remindDead(a_player, claim.refId, now);
					continue;
				}
				deadActors.erase(claim.refId);
				healable.erase(claim.refId);
				hostDeaths.erase(claim.refId);
				deathPositions.erase(claim.refId);
				restFrom.erase(claim.refId);
				if (died != diedAt.end()) {
					diedAt.erase(died);
				}
				++aliveAgain;
				touched();
				log(std::format("server: {:08X} is alive again in the host's world (its cell reset); no longer dead in the session", claim.refId));
			}
			const auto holder = companionBook.HolderOf(claim.refId);
			const bool owns = holder && holder->playerId == a_player.id && !holder->gone;
			const auto it = actorOwners.find(claim.refId);
			// A game has loaded, fights and talks to only what is around its player, so a claim is judged by where another game
			// that runs the NPC (or ran it within CLAIM_SPOT_FRESH) last had it: refused with the claimer past CLAIM_REACH of
			// that, and the claimer told who runs it, as for any refusal. Passed with nothing to judge it by: an NPC no other
			// game has sent a place for (first sight), or one long let go (it may have walked on unloaded). Not judged: a
			// runner's claim on its own NPC, an owner's on their companion (the book's word: it follows them through a door the
			// other game's copy has not taken), and the host's own game's, whose world is the session's.
			if (!a_player.local && !owns && (it == actorOwners.end() || it->second.playerId != a_player.id)) {
				const auto spot = npcSpots.find(claim.refId);
				if (spot != npcSpots.end() && spot->second.from != a_player.id && (spot->second.cell != 0 || spot->second.worldspace != 0) &&
					((it != actorOwners.end() && it->second.playerId == spot->second.from) || now - spot->second.at <= CLAIM_SPOT_FRESH) &&
					!nearLately(a_player, spot->second.cell, spot->second.worldspace, spot->second.x, spot->second.y, spot->second.z, CLAIM_REACH)) {
					++farClaimsRefused;
					if (now - farClaimLogged >= DROPPED_DEATH_LOG_INTERVAL) {
						farClaimLogged = now;
						log(std::format("server: player {}'s claim on {:08X} refused: far from where player {}'s game has it ({} refused since the last such line)",
							a_player.id, claim.refId, spot->second.from, std::exchange(farClaimsRefused, 0)));
					}
					if (it != actorOwners.end()) {
						current.push_back({ claim.refId, it->second.playerId });
					}
					continue;
				}
			}
			if (claim.reason != Reason::kInteract) {
				noteHostHadAlive(a_player, claim.refId);  // offered because it is loaded and alive (a hit or a press can be on a corpse)
			} else {
				noteFighting(a_player, claim.refId, now);  // granted or not: a refused takeover is the kill handleDeath must not lose
			}
			// Whose companion the book says it is (protocol 65): its owner's game runs it, whoever runs it now (their claim
			// takes it over, as a companion claim takes over a plain runner), and another game's "it follows me" is a plain
			// offer to run it (a save of theirs from before their copy was dismissed, or their copy's scripts still
			// marking it): it runs their AI only while nobody else does, and never keeps the owner from it.
			const auto reason = claim.reason == Reason::kCompanion && holder && !owns ? Reason::kUnowned : claim.reason;
			bool       grant = false;
			if (it == actorOwners.end()) {
				grant = roomFor(reason);
			} else if (it->second.playerId == a_player.id) {
				if (companions && it->second.reason != Reason::kCompanion && reason == Reason::kCompanion) {
					++*companions;
				}
				it->second.reason = (std::max)(it->second.reason, reason);
				// The owner talking to it, or hitting it (NpcSync::OnLocalInteraction claims it again with each hit, 2 s
				// apart at most): nobody takes it over mid-conversation, nor mid-fight while its runner keeps hitting it.
				if (reason == Reason::kInteract) {
					it->second.since = now;
				}
				continue;
			} else if (it->second.down) {
				// Down in its runner's game: kept there until it is up (see above), and the claimant told who runs it. (A plain
				// offer to run one somebody runs is never granted anyway.)
				if (reason != Reason::kUnowned) {
					++downTakeoversRefused;
					if (now - downTakeoverLogged >= DROPPED_DEATH_LOG_INTERVAL) {
						downTakeoverLogged = now;
						log(std::format("server: player {}'s takeover of {:08X} refused: it is down in player {}'s game, which keeps it till it is up ({} refused since the last such line)",
							a_player.id, claim.refId, it->second.playerId, std::exchange(downTakeoversRefused, 0)));
					}
				}
			} else if (const auto runner = reason != Reason::kUnowned ? playerById(it->second.playerId) : nullptr;
					   runner && runner->status && runner->status->talkingTo == claim.refId && now - runner->statusAt <= TALK_STATUS_STALE) {
				// Its runner's player talks to it (their status names it, as TalkOwner reads it): nobody takes it over, by a hit,
				// a talk or a companion claim, until that conversation is over. Moved mid-conversation, its AI started over in the
				// taker's game, out of the conversation's scene, and the talker was left with a speaker that is a copy with no
				// AI: no line came and no answer could be given (a joiner held in Codsworth's conversation for six minutes).
				// A status not heard for TALK_STATUS_STALE (a game that hung) holds nothing.
				++talkTakeoversRefused;
				if (now - talkTakeoverLogged >= DROPPED_DEATH_LOG_INTERVAL) {
					talkTakeoverLogged = now;
					log(std::format("server: player {}'s takeover of {:08X} refused: player {}, whose game runs it, is talking to it ({} refused since the last such line)",
						a_player.id, claim.refId, it->second.playerId, std::exchange(talkTakeoversRefused, 0)));
				}
			} else if (reason == Reason::kCompanion) {
				grant = it->second.reason != Reason::kCompanion || owns;
			} else if (reason == Reason::kInteract) {
				grant = it->second.reason != Reason::kCompanion && now - it->second.since >= options.takeoverCooldown;
			}
			if (grant) {
				if (it != actorOwners.end()) {
					npcEquipment.erase(claim.refId);  // the old runner's gear report; the new one reports its own
					noteRan(it->second.playerId, claim.refId, now);
					takeoverWords.Granted(claim.refId, it->second.playerId, a_player.id, now);  // its last word goes to the new runner
				}
				npcSeats.Forget(claim.refId);  // the old runner's word: the new one says its own
				actorOwners[claim.refId] = { a_player.id, reason, now };
				changed.push_back({ claim.refId, a_player.id });
				if (owned) {
					++*owned;
					*companions += reason == Reason::kCompanion;
				}
			} else if (it != actorOwners.end()) {
				current.push_back({ claim.refId, it->second.playerId });
			}
		}
		sendOwners(changed, 0);
		sendOwners(current, a_player.key);
	};

	const auto handleFace = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto face = Protocol::DecodeFace(a_data);
		if (!face) {
			return;
		}
		face->playerId = a_player.id;
		a_player.face = *face;  // the latest is what a newcomer gets
		// Every change makes a new base form in each game and respawns the stand-in, so the others hear
		// about a change at most every few seconds; the latest one follows when the time is up (the tick).
		const auto now = Clock::now();
		auto&      budget = budgetOf(a_player);
		// lastFace{} is "never": the steady clock's zero is the machine's boot on Linux, so a server (or a test with a long
		// interval) on a machine up for less than the interval held the first face as if one had just gone.
		if (budget.lastFace != Clock::time_point{} && now - budget.lastFace < options.faceInterval) {
			a_player.faceDirty = true;
			return;
		}
		budget.lastFace = now;
		a_player.faceDirty = false;
		broadcast(Protocol::Encode(*face, Protocol::MessageType::kPlayerFace), true, a_player.key);
	};

	// What waits for the host's game (WaitingBuilds): what a player who is back is told of the pieces in their world. A player
	// whose world isn't known yet hears as it is (handleDropRecord).
	const auto tellWaitingPieces = [&](const Player& a_player, std::uint32_t a_only = 0) {  // (a_only: that piece alone)
		if (!a_player.characterKnown) {
			return;
		}
		auto theirs = waitingBuilds.For(a_player.id, drops.CharacterOf(a_player.id));
		std::erase_if(theirs, [&](const auto& a_piece) { return a_only != 0 && a_piece.piece.ref != a_only; });
		Protocol::ForEachChunk(theirs, Protocol::MAX_WAITING_PIECES_PER_PACKET, [&](auto a_first, auto a_last, bool) {
			Protocol::WaitingPieces word{ hostsPlayerId, {} };
			for (auto it = a_first; it != a_last; ++it) {
				using State = Protocol::WaitingPiece::State;
				word.pieces.push_back({ it->piece.ref, it->gone ? State::kGone : it->made != 0 ? State::kMade : State::kWaits, it->workshop, it->base, it->position, it->rotation, it->made });
			}
			send(a_player.key, Protocol::Encode(word), true);
		});
	};

	// Carries out what a change of the waiting list calls for: the askers answered, the others shown what changed.
	const auto carryOut = [&](const WaitingBuilds::Out& a_out) {
		touched();
		const auto linked = [&](const WaitingBuilds::Asker& a_asker) {
			const auto it = players.find(a_asker.link);
			return a_asker.link != 0 && it != players.end() && it->second.welcomed && !it->second.kicked && it->second.id == a_asker.player;
		};
		// A friend's piece the session keeps as theirs, by the reference in their world (WorkshopStore::BuilderOf: their second
		// character's is kept apart), and a new word of it to everybody.
		const auto say = [&](const WaitingBuilds::Piece& a_piece, bool a_gone, const std::array<float, 3>* a_position, const std::array<float, 3>* a_rotation) {
			const auto kept = workshop.Built().find({ workshop.BuilderOf(a_piece.player, a_piece.character, a_piece.ref), a_piece.ref });
			if (kept == workshop.Built().end() || (a_piece.character != 0 && kept->second.character != 0 && kept->second.character != a_piece.character)) {
				return;
			}
			auto item = kept->second;
			item.playerId = a_piece.player;
			item.op = a_gone ? Protocol::WorkshopOp::kScrapped : Protocol::WorkshopOp::kPlaced;
			if (a_position && a_rotation) {
				std::ranges::copy(*a_position, item.position);
				std::ranges::copy(*a_rotation, item.rotation);
			}
			const auto outcome = workshop.Report(item);
			if (!outcome.relay) {
				return;
			}
			item.playerId = outcome.builder;
			broadcast(Protocol::Encode(item, Protocol::MessageType::kWorkshopItem), true, keyOfPlayer(a_piece.player));  // (its builder hears of it by kWaitingPieces, or an answer)
			if (a_gone) {
				if (const auto known = workshopBudgets.find(a_piece.player); known != workshopBudgets.end()) {
					if (const auto budget = budgets.find(known->second); budget != budgets.end()) {
						auto& theirs = budget->second.added[kWorkshop];
						theirs -= (std::min)(theirs, std::size_t{ 1 });
					}
				}
				builtGone({ item.playerId, item.refId });
				giftsHolderGone(item.refId, item.playerId, std::array<float, 3>{ item.position[0], item.position[1], item.position[2] });
			}
		};
		std::set<std::uint32_t> told;  // players to be told of their pieces by reference: this run of their game never asked for them, or another friend moved them
		for (const auto& owed : a_out.owed) {
			// Answered below, if the game that asked is still here: it takes its own piece over then, and says so.
			const bool heard = std::ranges::any_of(a_out.tells, [&](const auto& a_tell) {
				return a_tell.op == Protocol::WorkshopRequestOp::kBuild && a_tell.asker.player == owed.piece.player && a_tell.ref == owed.made && linked(a_tell.asker);
			});
			// Kept either way until their game says so: it may crash first.
			waitingBuilds.Owe(owed);
			if (!heard) {
				told.insert(owed.piece.player);
			}
			if (!owed.gone) {
				say(owed.piece, true, nullptr, nullptr);  // the host's piece stands for it from now on
			}
		}
		for (const auto& piece : a_out.withdrawn) {
			say(piece, true, nullptr, nullptr);
		}
		for (const auto& moved : a_out.moved) {
			say(moved.piece, false, &moved.position, &moved.rotation);
			told.insert(moved.piece.player);
		}
		for (const auto& shown : a_out.shown) {
			// Only what the host's game built, which the session can show as it is again: a piece the settlement came with changes
			// for everybody once the host's game has done it.
			if (hostsPlayerId == 0 || Protocol::IsShareableRef(shown.ref)) {
				continue;
			}
			const auto kept = workshop.Built().find({ workshop.BuilderOf(hostsPlayerId, drops.CharacterOf(hostsPlayerId), shown.ref), shown.ref });
			if (kept == workshop.Built().end()) {
				continue;
			}
			auto item = kept->second;
			if (!shown.undone && shown.op == Protocol::WorkshopRequestOp::kMove) {
				std::ranges::copy(shown.position, item.position);
				std::ranges::copy(shown.rotation, item.rotation);
			} else if (!shown.undone) {
				item.op = Protocol::WorkshopOp::kScrapped;
			}
			broadcast(Protocol::Encode(item, Protocol::MessageType::kWorkshopItem), true, keyOfPlayer(hostsPlayerId));
		}
		for (const auto& tell : a_out.tells) {
			if (linked(tell.asker)) {
				send(tell.asker.link, Protocol::Encode(Protocol::WorkshopAnswer{ tell.asker.seq, tell.why == Protocol::WorkshopAnswer::Why::kApplied ? hostsPlayerId : 0, tell.op, tell.why, tell.workshop, tell.ref },
					Protocol::MessageType::kWorkshopAnswer), true);
			}
		}
		for (const auto id : told) {
			if (const auto key = keyOfPlayer(id); key != 0) {
				tellWaitingPieces(players.at(key));
			}
		}
	};

	// Something a player built, moved or scrapped at a settlement: everyone else's copy follows.
	const auto handleWorkshopItem = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto item = Protocol::DecodeWorkshopItem(a_data);
		if (!item || item->refId == item->workshop) {
			return;  // a settlement's workbench is never one of its own pieces: kept, it would move or scrap everyone's workbench
		}
		item->playerId = a_player.id;
		// Whose world built it: the one their last record named, or, before their record since their welcome or load came, none
		// yet (tagged when it comes: until then CharacterOf may still be the world they had before the load).
		item->character = a_player.characterKnown ? drops.CharacterOf(a_player.id) : 0;
		// A friend's own piece that waits for the host's game: moved, it is built where it stands now; scrapped or stored, it isn't
		// built at all. One the host's game made meanwhile isn't theirs to report: they are told so again.
		if (!a_player.local && !Protocol::IsShareableRef(item->refId)) {
			const WaitingBuilds::Piece piece{ a_player.id, item->refId, item->character };
			if (item->op == Protocol::WorkshopOp::kPlaced) {
				if (const auto owed = waitingBuilds.OwedOf(piece); owed && owed->base == item->base && WaitingBuilds::Near(owed->position, { item->position[0], item->position[1], item->position[2] })) {
					tellWaitingPieces(a_player, item->refId);
					return;
				}
				if (WaitingBuilds::Out out; waitingBuilds.Moved(piece, item->base, { item->position[0], item->position[1], item->position[2] }, { item->rotation[0], item->rotation[1], item->rotation[2] },
						item->scale, Clock::now(), out)) {
					carryOut(out);
				}
			} else if (WaitingBuilds::Out out; waitingBuilds.Lost(piece, Clock::now(), out)) {
				carryOut(out);
			}
		}
		const bool wasLost = item->op == Protocol::WorkshopOp::kPlaced && workshop.IsLost({ workshop.BuilderOf(item->playerId, item->character, item->refId), item->refId });
		const bool wasApart = WorkshopStore::IsBuilderId(workshop.BuilderOf(a_player.id, item->character, item->refId));
		// Past their share, what they already have kept can still move or go; nothing new is kept.
		if (workshop.Adds(*item) && !withinShare(a_player, kWorkshop)) {
			return;
		}
		// ...and past their share at one settlement (Options::maxWorkshopItemsPerSettlement), nothing new there either.
		if (!a_player.local && workshop.AddsBuilt(*item) &&
			workshop.BuiltAt(a_player.id, item->workshop) >= options.maxWorkshopItemsPerSettlement) {
			refusedOnce(a_player, "building past a settlement's share",
				std::format("{:08X} at workbench {:08X}: {} kept there already", item->refId, item->workshop, options.maxWorkshopItemsPerSettlement));
			return;
		}
		const auto before = workshop.Size();
		const auto outcome = workshop.Report(*item);
		auto&      added = budgetOf(a_player).added[kWorkshop];
		// A move or scrap of a piece of the world took the place of other players' kept moves of it: theirs no longer count
		// against their share, and this one counts against the reporter's (what the store keeps grew by none for it).
		const auto after = workshop.Size() + outcome.replaced.size();
		added = after >= before ? added + (after - before) : added - (std::min)(added, before - after);
		// Theirs is found by the budget they reported with, so one who has left (whose budget is kept for their return) has it
		// back too. The store names a character's builder id; the player is the one it is made from.
		for (const auto owner : outcome.replaced) {
			if (const auto known = workshopBudgets.find(WorkshopStore::PlayerOf(owner)); known != workshopBudgets.end()) {
				if (const auto budget = budgets.find(known->second); budget != budgets.end()) {
					auto& theirs = budget->second.added[kWorkshop];
					theirs -= (std::min)(theirs, std::size_t{ 1 });
				}
			}
		}
		if (outcome.relay && a_player.budgetKey != BudgetKey{}) {
			// At the cap, IDs whose budget is gone make room; then the lowest (the longest-ago joined) goes.
			if (!workshopBudgets.contains(a_player.id) && workshopBudgets.size() >= MAX_BUDGET_KEYS) {
				std::erase_if(workshopBudgets, [&](const auto& a_entry) { return !budgets.contains(a_entry.second); });
				if (workshopBudgets.size() >= MAX_BUDGET_KEYS) {
					workshopBudgets.erase(workshopBudgets.begin());
				}
			}
			workshopBudgets[a_player.id] = a_player.budgetKey;
		}
		// Logged once a run: past the cap, every report would be.
		if (const bool scrap = item->op == Protocol::WorkshopOp::kScrapped; outcome.full && !std::exchange(scrap ? scrapsFullLogged : builtFullLogged, true)) {
			log(std::format("server: the session keeps at most {} {}; not keeping {:08X} from player {}, nor any more", scrap ? MAX_WORLD_SCRAPS : MAX_WORKSHOP_ITEMS,
				scrap ? "scrapped pieces of the world" : "built objects", item->refId, a_player.id));
		}
		if (outcome.relay && item->op == Protocol::WorkshopOp::kPlaced && !a_player.characterKnown && a_player.untagged.size() < MAX_UNTAGGED) {
			a_player.untagged.push_back(item->refId);
		}
		if (outcome.relay && wasLost) {
			log(std::format("server: player {}'s world has {:08X} again, a piece it had lacked: back for everyone", a_player.id, item->refId));
		}
		// A piece whose id a piece of another character of theirs has (the player id is the PC's, and each character's world
		// numbers what it builds on its own) is kept and told apart, as built by that character's builder id: the other
		// character's piece stays everyone's.
		if (outcome.builder != 0) {
			item->playerId = outcome.builder;
		}
		if (!wasApart && outcome.relay && WorkshopStore::IsBuilderId(item->playerId)) {
			log(std::format("server: player {} built {:08X} in another character's world than the piece kept under that id: both are kept, this character's as builder {:08X}",
				a_player.id, item->refId, item->playerId));
		}
		if (outcome.relay) {
			touched();  // relayed: what is kept changed
			// (The host's game telling its pieces again as it comes back doesn't bring one back that friends see moved or gone.)
			if (!a_player.local || item->op != Protocol::WorkshopOp::kPlaced || Protocol::IsShareableRef(item->refId) || !waitingBuilds.ShownOf(item->refId) || waitingBuilds.Asked(item->refId)) {
				broadcast(Protocol::Encode(*item, Protocol::MessageType::kWorkshopItem), true, a_player.key);
			}
		}
		// A container they built that the session's loot named is scrapped: emptied for every game (builtGone).
		if (outcome.relay && item->op == Protocol::WorkshopOp::kScrapped && !Protocol::IsShareableRef(item->refId)) {
			builtGone({ item->playerId, item->refId });
		}
		// The gifts in a container scrapped (one they built, or a piece of the world) fall loose where it stood.
		if (outcome.relay && item->op == Protocol::WorkshopOp::kScrapped) {
			giftsHolderGone(item->refId, Protocol::IsShareableRef(item->refId) ? 0 : item->playerId, std::array<float, 3>{ item->position[0], item->position[1], item->position[2] });
		}
	};

	// Pieces kept as the player's own building that their world no longer has (the answer to kOwnWorkshopItems): gone
	// for everyone, as a scrap of theirs would be. Only their own built pieces: nothing of another player's, no piece of
	// the world, and nothing their game has built since under the same reference ID (WorkshopStore::Gone).
	const auto handleWorkshopGone = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto items = Protocol::DecodeWorkshopItems(a_data);
		if (!items || !a_player.characterKnown) {
			return;  // a world not yet known to be theirs: the answer to a list sent for the world before their load
		}
		const auto                          character = drops.CharacterOf(a_player.id);
		std::vector<Protocol::WorkshopItem> scraps;
		for (auto& item : *items) {
			item.playerId = a_player.id;
			// Theirs waited for the host's game, and the save they play now is from before it: what it cost is theirs again.
			if (WaitingBuilds::Out out; !Protocol::IsShareableRef(item.refId) && waitingBuilds.Lost({ a_player.id, item.refId, character }, Clock::now(), out)) {
				carryOut(out);
			}
			if (auto scrap = workshop.Gone(item, character)) {
				scraps.push_back(*scrap);
			}
		}
		if (scraps.empty()) {
			return;
		}
		auto& added = budgetOf(a_player).added[kWorkshop];
		added -= (std::min)(added, scraps.size());
		touched();
		broadcast(Protocol::Encode(scraps), true, a_player.key);
		log(std::format("server: player {}'s world no longer has {} of the pieces kept as theirs (a save from before they were built): removed for everyone",
			a_player.id, scraps.size()));
		// A container among them that the session's loot named is emptied for every game, as their scrap would (builtGone):
		// their game may give its ID to a new piece (after a crash, an older save loaded).
		for (const auto& scrap : scraps) {
			builtGone({ scrap.playerId, scrap.refId });
			giftsHolderGone(scrap.refId, scrap.playerId, std::array<float, 3>{ scrap.position[0], scrap.position[1], scrap.position[2] });  // its gifts fall loose
		}
	};

	// Items given between players (common/DropStore.h). A drop is offered to its dropper's game first: it swaps the item
	// it dropped for a copy like everyone's, and says so (kPlaced), and only then is the drop told to the others, so nobody
	// can take an item still in its dropper's world. Each change to what lies there is saved right away: an item given lies
	// in no game's save, only in the session file.
	//
	// Reports and claims are not counted against the event budget (as records aren't): a dropped one would leave an item
	// in no inventory, or in two. Each game sends a handful at most (its claims wait for their answers), and the book caps
	// what one player can have lying there.
	const auto dropsChanged = [&] {
		touched();
		saveRequested = true;
	};

	// The check of a real run against the TLA+ model of item pickups (specs/tla/README.md, "Checking a real run"): a line
	// "[tla] s <event> ..." for each step of specs/tla/ItemPickup.tla the server takes, read by tools/tla/logtrace.py. Each
	// is a player's report, claim or record (a few a minute), players by number: no names. Nothing here changes what the
	// server does.
	const auto tlaIds = [](const auto& a_ids, auto a_format) {
		std::string out;
		std::size_t n = 0;
		for (const auto& id : a_ids) {
			if (n++ == 64) {
				return out + std::format(",+{}", a_ids.size() - 64);
			}
			out += (out.empty() ? "" : ",") + a_format(id);
		}
		return out.empty() ? std::string{ "-" } : out;
	};
	const auto tlaNonce = [](std::uint64_t a_nonce) { return std::format("{:016X}", a_nonce); };
	const auto tlaDrop = [](std::uint32_t a_dropId) { return std::to_string(a_dropId); };

	const auto handleReportDrop = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		// A drop, a gift, or an item given to a friend directly (kReportTrade): one more thing to say of the last, who it is for.
		auto item = Protocol::PeekType(a_data) == Protocol::MessageType::kReportTrade ? std::nullopt : Protocol::DecodeDroppedItem(a_data);
		if (const auto trade = item ? std::nullopt : Protocol::DecodeTrade(a_data); trade && Protocol::PeekType(a_data) == Protocol::MessageType::kReportTrade) {
			item = trade->item;
			item->receiverId = trade->receiverId;
		}
		if (!item || item->receiverId == a_player.id) {
			return;  // given to oneself: no game reports that, and none could read an answer (DecodeTrade)
		}
		const auto tlaReport = [&](std::uint32_t a_dropId, std::string_view a_result) {
			log(std::format("[tla] s report player={} nonce={} drop={} gift={} result={}", a_player.id, tlaNonce(item->nonce), a_dropId, DropStore::Loose(*item) ? 0 : 1, a_result));
		};
		const auto refuse = [&] {
			// Not kept: their game keeps the item as it is (an ordinary item on its ground, or in its container). Said by a
			// kDropPlaced with no drop ID.
			auto refused = *item;
			refused.dropId = 0;
			refused.ownerId = a_player.id;
			refused.takerId = 0;
			if (refused.receiverId != 0) {
				sendTrade(a_player, refused);
			} else {
				send(a_player.key, Protocol::Encode(refused, Protocol::MessageType::kDropPlaced), true);
			}
		};
		if (item->receiverId != 0) {
			// Given to a friend: one who is in the session and beside them.
			const auto friendOf = playerById(item->receiverId);
			if (!friendOf || !friendOf->welcomed) {
				tlaReport(0, "refused");
				refuse();  // left meanwhile
				return;
			}
			if (!nearPlayerLately(a_player, *friendOf, TRADE_REACH)) {
				tlaReport(0, "refused");
				refuse();
				refusedOnce(a_player, "item given from far away", std::format("to player {}", friendOf->id));
				return;
			}
		}
		if (item->holder != 0 && !options.rules.containerGifts) {
			tlaReport(0, "refused");
			refuse();  // a gift, without the host's bContainerGifts: the weapon stays in its player's own copy of the container
			return;
		}
		auto kept = *item;
		if (item->holderBuilder != 0) {
			// A gift in a container a player built: kept under the key the session keeps the piece under (builtHolderKey: their
			// own piece under its builder's key, a copy's under its piece's), and only at a piece that stands in the session,
			// which every game has (theirs, or a copy of it). Anything else (another world's piece, one scrapped or lost, one
			// the session never kept: a guest's piece from before the session) stays in their copy of it.
			kept.holderBuilder = builtHolderKey(a_player, Protocol::ContainerChange{ item->holder, item->base, 1, item->holderBuilder });
			if (kept.holderBuilder == 0 || !workshop.HolderStands(kept.holder, kept.holderBuilder)) {
				tlaReport(0, "refused");
				refuse();
				return;
			}
		} else if (item->holder != 0 && !workshop.HolderStands(item->holder, 0)) {
			tlaReport(0, "refused");
			refuse();  // a piece of the world a player scrapped: no game has it
			return;
		}
		// Kept only near where its dropper is (or just was): a drop or a gift is made where they stand, never at another
		// player's feet across the map. Their game keeps the item as it is.
		if (!nearLately(a_player, item->cell, item->worldspace, item->x, item->y, item->z, DROP_REACH)) {
			tlaReport(0, "refused");
			refuse();
			refusedOnce(a_player, item->holder != 0 ? "gift far from them" : "drop far from them", std::format("{:08X} at {:.0f},{:.0f},{:.0f}", item->base, item->x, item->y, item->z));
			return;
		}
		const auto added = drops.Add(a_player.id, kept);
		if (!added.evicted.empty()) {
			// The oldest drops lying there made way for this one (a cap reached): gone for everyone, their copies with them.
			for (const auto& gone : added.evicted) {
				broadcast(Protocol::Encode(gone), true, 0);
			}
			dropsChanged();
			dropsEvicted += added.evicted.size();
			if (!std::exchange(dropsEvictLogged, true)) {
				log(std::format("server: {} items dropped for others lie in the session ({} of player {}); the oldest make way for new ones ({} so far)", drops.LyingCount(),
					drops.LyingOf(a_player.id), a_player.id, dropsEvicted));
			}
		}
		tlaReport(added.drop ? added.drop->dropId : 0,
			added.outcome == DropStore::Outcome::kAdded ? "added" : added.outcome == DropStore::Outcome::kRepeat ? (added.drop ? "repeat" : "taken") : added.outcome == DropStore::Outcome::kInvalid ? "invalid" : "refused");
		switch (added.outcome) {
		case DropStore::Outcome::kAdded:
			if (added.drop->receiverId != 0) {
				sendTrade(a_player, *added.drop);  // the offer
			} else {
				sendDrop(a_player, *added.drop);
			}
			if (!DropStore::Loose(*added.drop)) {
				dropsChanged();  // a gift's or a trade's offer is saved (DropStore::DropOffers)
			}
			break;
		case DropStore::Outcome::kRepeat:
			if (added.drop && added.drop->receiverId != 0) {
				sendTrade(a_player, *added.drop);
			} else if (added.drop) {
				sendDrop(a_player, *added.drop);
			}
			break;
		case DropStore::Outcome::kFull:
		case DropStore::Outcome::kOwnerFull:
			{
				refuse();
				if (!std::exchange(dropsFullLogged, true)) {
					log(std::format("server: {} items dropped for others lie in the session ({} of player {}); not keeping more", drops.LyingCount(), drops.LyingOf(a_player.id),
						a_player.id));
				}
				break;
			}
		case DropStore::Outcome::kInvalid:
			break;
		}
	};

	const auto handleClaimDrop = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		const auto claim = Protocol::DecodeClaimDrop(a_data);
		if (!claim) {
			return;
		}
		const auto tlaClaim = [&](std::string_view a_op, std::string_view a_result) {
			log(std::format("[tla] s claim player={} drop={} op={} result={}", a_player.id, claim->dropId, a_op, a_result));
		};
		// A record of theirs that waits its turn (DROP_RECORD_INTERVAL) was said before this claim, so it learns what the claim
		// changes in their world: else it would lay down again what they just took, or take back what they just gave.
		const auto held = a_player.heldDropRecord ? &*a_player.heldDropRecord : nullptr;
		const auto heldOurs = [&]() -> Protocol::DropRecord& {
			if (held->sessionId != sessionId) {  // of another session: it holds none of this one's
				held->sessionId = sessionId;
				held->made.clear();
				held->taken.clear();
			}
			return *held;
		};
		switch (claim->op) {
		case Protocol::DropClaim::kGiveBack:
			if (const auto back = drops.GiveBack(a_player.id, claim->dropId)) {
				if (held) {
					std::erase(held->taken, claim->dropId);
				}
				tlaClaim("giveback", "laid");
				dropsChanged();
				for (const auto& drop : laidDrops(*back)) {  // loose, if its container is gone
					// A trade isn't told to whoever just gave it back: their game would try again at once, without end. Their
					// next record's list has it.
					announceDrop(drop, drop.receiverId != 0 ? a_player.key : 0);
				}
			} else {
				tlaClaim("giveback", "none");
			}
			return;
		case Protocol::DropClaim::kPlaced:
			// Their game swapped its item for a copy: it lies there for the others now. Their game hears it too: until it does,
			// it gives the item back to its world if it leaves (its kPlaced may have gone with the link, and the offer with it).
			if (const auto laid = drops.Confirm(a_player.id, claim->dropId)) {
				tlaClaim("placed", "laid");
				if (held) {
					heldOurs().made.push_back(laid->nonce);
				}
				dropsChanged();
				for (const auto& drop : laidDrops(*laid)) {  // loose, if its container went while it was offered
					announceDrop(drop, 0);
				}
			} else {
				tlaClaim("placed", "none");
			}
			return;
		case Protocol::DropClaim::kKept:
			tlaClaim("kept", drops.Keep(a_player.id, claim->dropId) ? "kept" : "none");  // nobody else heard of it
			return;
		case Protocol::DropClaim::kTake:
			break;
		}
		if (const auto gone = drops.Take(a_player.id, claim->dropId)) {
			tlaClaim("take", "granted");
			if (held) {
				heldOurs().taken.push_back(claim->dropId);
			}
			dropsChanged();
			if (const auto took = drops.Taken(gone->dropId); took && took->receiverId != 0) {
				tradeGone(*gone, took->ownerId, took->receiverId);
			} else {
				broadcast(Protocol::Encode(*gone), true, 0);
			}
			return;
		}
		// Someone else's already, or gone: their copy goes (naming who has it, as everyone heard).
		const auto taker = drops.TakerFor(claim->dropId, a_player.id);
		tlaClaim("take", std::format("taker{}", taker));
		send(a_player.key, Protocol::Encode(Protocol::DropGone{ claim->dropId, taker }), true);
	};

	const auto answerDropRecord = [&](Player& a_player, const Protocol::DropRecord& a_record, std::uint32_t a_saidBefore, Clock::time_point a_now) {
		a_player.dropRecordAt = a_now;
		if (std::exchange(a_player.ownListOwed, false)) {
			sendOwnWorkshop(a_player);  // whose world it plays is known now (handleDropRecord)
		}
		const auto out = drops.Reconcile(a_player.id, a_record, sessionId, a_saidBefore);
		const bool listNow = !a_player.dropListAt || a_now - *a_player.dropListAt >= DROP_LIST_INTERVAL;
		log(std::format("[tla] s record player={} session={} made={} took={} list={}", a_player.id, a_record.sessionId == sessionId ? 1 : 0, tlaIds(a_record.made, tlaNonce),
			tlaIds(a_record.taken, tlaDrop), listNow ? 1 : 0));
		for (const auto& gone : out.withdrawn) {
			broadcast(Protocol::Encode(gone), true, 0);
		}
		for (const auto& [gone, owner, receiver] : out.tradesWithdrawn) {
			tradeGone(gone, owner, receiver);
		}
		for (const auto& drop : out.returned) {
			for (const auto& laid : laidDrops(drop)) {  // loose, if its container is gone
				announceDrop(laid, 0);
			}
		}
		// Their offers: one their world swapped out lies there for the others now; one it still has never lay anywhere. A gift
		// whose container went meanwhile lies loose, which their game hears too.
		for (const auto& drop : out.confirmed) {
			for (const auto& laid : laidDrops(drop)) {
				announceDrop(laid, laid.holder == drop.holder ? a_player.key : 0);
			}
		}
		for (const auto& gone : out.unoffered) {
			send(a_player.key, Protocol::Encode(gone), true);
		}
		if (out.changed) {
			dropsChanged();
		}
		if (!out.withdrawn.empty() || !out.tradesWithdrawn.empty() || !out.returned.empty()) {
			log(std::format("server: player {}'s world holds {} items that lay in the session (now theirs) and lacks {} it was said to hold (lying there again)", a_player.id,
				out.withdrawn.size() + out.tradesWithdrawn.size(), out.returned.size()));
		}
		if (out.dupRisk != 0) {
			log(std::format("server: player {}'s world holds {} items someone else holds too (a save from before they dropped them)", a_player.id, out.dupRisk));
		}
		// What lies there: after their welcome, and then no more often than DROP_LIST_INTERVAL (see there).
		if (a_player.dropListAt && a_now - *a_player.dropListAt < DROP_LIST_INTERVAL) {
			return;
		}
		a_player.dropListAt = a_now;
		auto lying = drops.Lying();
		for (auto& drop : lying) {
			drop = dropFor(drop, a_player);  // a gift in a built container named as its key is to them
		}
		std::size_t i = 0;
		do {
			const auto end = (std::min)(lying.size(), i + Protocol::MAX_DROPS_PER_PACKET);
			send(a_player.key, Protocol::Encode(Protocol::DropList{ end == lying.size(), { lying.begin() + static_cast<std::ptrdiff_t>(i), lying.begin() + static_cast<std::ptrdiff_t>(end) } }), true);
			i = end;
		} while (i < lying.size());
		// ... and what waits between them and a friend, given or received.
		for (const auto& drop : drops.TradesOf(a_player.id)) {
			sendTrade(a_player, drop);
		}
	};

	// Not counted against the event budget (sent once after a welcome or a load, and a dropped one would leave their game
	// with stale copies); held instead when it comes too often.
	const auto handleDropRecord = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		auto record = Protocol::DecodeDropRecord(a_data);
		if (!record) {
			return;
		}
		drops.SetCharacter(a_player.id, record->character);  // their drops and takes from now on are that world's, held or not
		// And what they built since their welcome or load, before saying so; what they build from now on is tagged as it comes.
		workshop.Tag(a_player.id, a_player.untagged, record->character);
		a_player.untagged.clear();
		a_player.characterKnown = true;
		waitingBuilds.Tag(a_player.id, a_player.key, record->character);
		tellWaitingPieces(a_player);
		if (const auto now = Clock::now(); now - a_player.dropRecordAt >= DROP_RECORD_INTERVAL) {
			a_player.heldDropRecord.reset();
			answerDropRecord(a_player, *record, drops.NextId(), now);
		} else {
			a_player.heldDropRecord = std::move(*record);
			a_player.heldRecordBefore = drops.NextId();
		}
	};

	// What a player's game says of its own workshop pieces (power, damage, what they count for), passed on as theirs: each
	// entry under who its piece is told as built by. A piece kept apart from their other character's (WorkshopStore::
	// BuilderOf) is the others' copy under that builder id, so its entries go in a message of that builder's, and never
	// reach the other character's piece of the same id.
	const auto relayOwnPieces = [&](const Player& a_player, auto& a_states, Protocol::MessageType a_type) {
		a_states.playerId = a_player.id;
		const std::uint64_t character = a_player.characterKnown ? drops.CharacterOf(a_player.id) : 0;
		if (const auto builder = workshop.BuilderIdOf(a_player.id, character); builder != 0) {
			auto apart = a_states;
			apart.playerId = builder;
			apart.entries.clear();
			std::erase_if(a_states.entries, [&](const auto& a_entry) {
				if (workshop.BuilderOf(a_player.id, character, a_entry.refId) != builder) {
					return false;
				}
				apart.entries.push_back(a_entry);
				return true;
			});
			if (!apart.entries.empty()) {
				broadcast(Protocol::Encode(apart, a_type), true, a_player.key);
				if (a_states.entries.empty()) {
					return;
				}
			}
		}
		broadcast(Protocol::Encode(a_states, a_type), true, a_player.key);
	};

	// Which of a player's own workshop pieces their game powers: passed on as theirs, and not kept (the player sends all
	// of them again when someone joins, and now and then). Of a piece the plugins placed, which every game has, only the host's
	// game may speak, and only while the host shares its settlements.
	const auto handleWorkshopPower = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto power = Protocol::DecodePowerStates(a_data);
		if (!power) {
			return;
		}
		if (!a_player.local || !options.rules.sharedWorkshop) {
			std::erase_if(power->entries, [](const Protocol::PowerState& a_entry) { return !Protocol::IsRuntimeRef(a_entry.refId); });
			if (power->entries.empty()) {
				return;
			}
		}
		relayOwnPieces(a_player, *power, Protocol::MessageType::kWorkshopPower);
	};

	// How damaged a player's own workshop pieces are in their game: passed on as theirs, and not kept (the player sends
	// all of them again when someone joins, and now and then). A report names only pieces the sender's own game made, so
	// no game can wreck or mend another's piece with it.
	const auto handleWorkshopDamage = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto damage = Protocol::DecodePieceDamages(a_data);
		if (!damage) {
			return;
		}
		relayOwnPieces(a_player, *damage, Protocol::MessageType::kWorkshopDamage);
	};

	// The armor on a player's own armor racks: passed on as theirs, and not kept (their game says all of it again when someone
	// joins). It names racks as that player's pieces, so no game can dress another's.
	const auto handleRackGear = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto gear = Protocol::DecodeRackGears(a_data);
		if (!gear) {
			return;
		}
		relayOwnPieces(a_player, *gear, Protocol::MessageType::kRackGear);
	};

	// The weapons a player's own weapon racks show in their game: passed on as theirs, and not kept (their game sends the whole
	// list again when someone joins). Each list replaces the last one from that player in every other game, which shows a
	// copy of each that nobody can take (src/game/RackShare.h).
	const auto handleRackWeapons = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto racks = Protocol::DecodeRackWeapons(a_data);
		if (!racks) {
			if (!std::exchange(budgetOf(a_player).racksLogged, true)) {
				log(std::format("server: player {}'s list of the weapons on their racks can't be read; not passed on (said once)", a_player.id));
			}
			return;
		}
		racks->playerId = a_player.id;
		broadcast(Protocol::Encode(*racks, Protocol::MessageType::kRackWeapons), true, a_player.key);
	};

	// The shared workshop (SessionRules::sharedWorkshop): a friend's build or wire at one of the host's settlements, sent to the
	// host's own game alone, which performs it on its pieces and answers. Only the host's own game (local: the game this server
	// runs in) can own a settlement, so with none here (a dedicated server, the host's game not yet in) the friend is told so
	// at once, and their piece stays their own. Against the event budget, as any report; the answer is not (a reply to a
	// request the server itself sent on, bounded by the asker's budget).
	const auto localHost = [&]() -> Player* {
		for (auto& [key, other] : players) {
			if (other.welcomed && other.local) {
				return &other;
			}
		}
		return nullptr;
	};

	const auto handleWorkshopRequest = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		auto request = Protocol::DecodeWorkshopRequest(a_data);
		if (!request || request->seq >= Protocol::WAITING_SEQ) {
			return;  // (those numbers are the server's own)
		}
		const auto refuse = [&](Protocol::WorkshopAnswer::Why a_why, std::uint32_t a_lacked = 0) {
			send(a_player.key, Protocol::Encode(Protocol::WorkshopAnswer{ request->seq, 0, request->op, a_why, request->workshop, a_lacked }, Protocol::MessageType::kWorkshopAnswer), true);
		};
		if (!options.rules.sharedWorkshop) {
			refuse(Protocol::WorkshopAnswer::Why::kOff);
			return;
		}
		if (!allowEvent(a_player)) {
			refuse(Protocol::WorkshopAnswer::Why::kOverBudget);
			return;
		}
		// One who may not build there is refused whatever they ask, before the host's game hears of it.
		if (!mayBuild(a_player)) {
			refuse(Protocol::WorkshopAnswer::Why::kNotAllowed);
			return;
		}
		const auto host = localHost();
		if (!host || host->id == a_player.id) {
			refuse(Protocol::WorkshopAnswer::Why::kHostAway);
			return;
		}
		// Where they stand as they ask, noted for the host's game should it wait: a friend builds from the settlement itself.
		request->playerId = a_player.id;
		request->askedCell = a_player.hasState ? a_player.state.cell : 0;
		request->askedWorldspace = a_player.hasState ? a_player.state.worldspace : 0;
		request->askedAt = a_player.hasState ? std::array{ a_player.state.x, a_player.state.y, a_player.state.z } : std::array<float, 3>{};
		// Asked again after their link failed: what waits, or was answered meanwhile, is told again.
		const WaitingBuilds::Asker asker{ a_player.id, a_player.key, request->seq };
		if (WaitingBuilds::Out again; waitingBuilds.Repeated(*request, asker, again)) {
			carryOut(again);
			return;
		}
		// An end that is a friend's piece: one that waits, or one the host's game made since. By the world it is in, as the
		// session keeps it (a builder id names a second character's).
		const auto endOf = [&](std::uint32_t a_builder, std::uint32_t a_ref) -> WaitingBuilds::Piece {
			if (a_builder == 0 || a_builder == host->id) {
				return { 0, a_ref, 0 };
			}
			WaitingBuilds::Piece piece{ WorkshopStore::PlayerOf(a_builder), a_ref, 0 };
			const auto           character = a_builder == a_player.id && a_player.characterKnown ? drops.CharacterOf(a_player.id) : 0;
			const auto           key = character != 0 ? WorkshopStore::Key{ workshop.BuilderOf(a_player.id, character, a_ref), a_ref } : WorkshopStore::Key{ a_builder, a_ref };
			if (const auto kept = workshop.Built().find(key); kept != workshop.Built().end()) {
				piece.character = kept->second.character;
			} else {
				piece.character = character;
			}
			waitingBuilds.Settle(piece);
			return piece;
		};
		const bool wire = request->op == Protocol::WorkshopRequestOp::kWire;
		const auto from = endOf(request->builder, wire ? request->wireFrom : request->target);
		const auto to = endOf(request->toBuilder, request->wireTo);
		auto       out = *request;
		if (out.op != Protocol::WorkshopRequestOp::kBuild && from.player == 0) {
			(wire ? out.wireFrom : out.target) = from.ref;
			out.builder = 0;
		}
		if (wire && to.player == 0) {
			out.wireTo = to.ref;
			out.toBuilder = 0;
		}
		if (wire && from.player == 0 && to.player == 0 && from.ref == to.ref) {
			refuse(Protocol::WorkshopAnswer::Why::kNoSuchPiece);
			return;
		}
		const auto packet = Protocol::Encode(out, Protocol::MessageType::kWorkshopRequest);
		// The host's game drops a request that names a form of a plugin it lacks (a DLC, a mod) before anything there reads it,
		// and the friend would wait for nothing: read here as it would be there, and answered at once, with the form.
		if (const auto numbering = numberingOf(*host)) {
			const auto there = FormTranslate::Translate(packet, *numbering, FormTranslate::Way::kToLocal);
			if (there.kind == FormTranslate::Result::Kind::kDropped) {
				refuse(Protocol::WorkshopAnswer::Why::kNoSuchForm, there.unmapped.empty() ? 0 : there.unmapped.front());
				return;
			}
		}
		// At a hand's pace, and within a friend's totals at a settlement and in all (WorkshopPace, each back in full over 8 hours): the host's game is
		// never asked for free pieces by the hundred, nor to clear a settlement at once. Past either, refused as over budget:
		// the friend's piece stays their own, the host's as it is.
		if (const auto over = workshopPace.Take(RewardBook::Who(a_player.helloId, a_player.id), request->op, request->workshop, Clock::now()); over != WorkshopPace::Over::kNone) {
			refuse(Protocol::WorkshopAnswer::Why::kOverBudget);
			refusedOnce(a_player, WorkshopPace::Name(over), std::format("{} at workbench {:08X}", Protocol::OpName(request->op), request->workshop));
			return;
		}
		// Something that waits comes first, if this is about the same piece. Anything else goes to the host's game at once.
		const WaitingBuilds::Piece piece{ a_player.id, out.op == Protocol::WorkshopRequestOp::kBuild ? out.target : 0, a_player.characterKnown ? drops.CharacterOf(a_player.id) : 0 };
		if (from.player != 0 || to.player != 0 || waitingBuilds.MustWait(out.op, from, to)) {
			if (Protocol::WorkshopRequestOp::IsEdit(out.op) && !options.rules.sharedWorkshopEdit) {
				refuse(Protocol::WorkshopAnswer::Why::kNotAllowed);
				return;
			}
			WaitingBuilds::Out done;
			if (waitingBuilds.Take(out, *request, asker, piece, from, to, Clock::now(), done) == WaitingBuilds::Taken::kFull) {
				refuse(Protocol::WorkshopAnswer::Why::kOverBudget);
				return;
			}
			carryOut(done);
			return;
		}
		if (piece.ref != 0) {
			waitingBuilds.Forget(piece);  // a new piece of theirs: what an earlier one with its reference was is over
		}
		if (WaitingBuilds::CanWait(out.op) && (askedLive.size() < MAX_ASKED_LIVE || askedLive.contains({ a_player.id, request->seq }))) {
			askedLive.insert_or_assign({ a_player.id, request->seq }, AskedLive{ out, *request, asker, piece });
		}
		send(host->key, packet, true);
	};

	// The host's game answers a friend's request (playerId: whose). Only the host's own game answers; anyone else's answer
	// would turn a friend's piece into a copy of nothing.
	const auto handleWorkshopAnswer = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed || !a_player.local) {
			return;
		}
		const auto answer = Protocol::DecodeWorkshopAnswer(a_data);
		if (!answer || answer->playerId == 0 || answer->playerId == a_player.id || answer->why == Protocol::WorkshopAnswer::Why::kWaits) {
			return;  // (kWaits is the server's to say)
		}
		if (answer->seq >= Protocol::WAITING_SEQ) {
			// One that waited. The host is near when they stand about where the friend stood: the settlement should be loaded then.
			const auto entry = waitingBuilds.Find(answer->seq);
			if (!entry || entry->request.op != answer->op) {
				return;
			}
			const auto& asked = entry->request;
			const float dx = a_player.state.x - asked.askedAt[0], dy = a_player.state.y - asked.askedAt[1];
			const bool  near = a_player.hasState && a_player.state.cell == asked.askedCell && a_player.state.worldspace == asked.askedWorldspace &&
			                  (asked.askedCell != 0 || dx * dx + dy * dy <= HOST_NEAR * HOST_NEAR);
			const auto  text = std::format("server: player {}'s {} at workbench {:08X}, which waited for the host: {}", asked.playerId, Protocol::OpName(asked.op), asked.workshop, Protocol::Name(answer->why));
			const auto  number = answer->seq;
			WaitingBuilds::Out out;
			waitingBuilds.Answered(number, answer->why, answer->refId, near, Clock::now(), out);
			if (!waitingBuilds.Find(number)) {
				log(text);
				carryOut(out);
			}
			return;
		}
		if (const auto live = askedLive.extract({ answer->playerId, answer->seq }); !live.empty() && live.mapped().request.op == answer->op &&
			answer->why == Protocol::WorkshopAnswer::Why::kBenchNotLoaded) {
			const auto& asked = live.mapped();
			const bool  wire = asked.request.op == Protocol::WorkshopRequestOp::kWire;
			const bool  build = asked.request.op == Protocol::WorkshopRequestOp::kBuild;
			if (!Protocol::WorkshopRequestOp::IsEdit(asked.request.op) || options.rules.sharedWorkshopEdit) {
				WaitingBuilds::Out out;
				if (waitingBuilds.Take(asked.request, asked.original, asked.asker, asked.piece, { 0, build ? 0 : wire ? asked.request.wireFrom : asked.request.target, 0 },
						{ 0, wire ? asked.request.wireTo : 0, 0 }, Clock::now(), out) != WaitingBuilds::Taken::kFull) {
					log(std::format("server: player {}'s {} at workbench {:08X} waits for the host ({} waiting)", asked.asker.player, Protocol::OpName(asked.request.op), asked.request.workshop,
						waitingBuilds.Entries().size()));
					carryOut(out);
					return;
				}
			}
		}
		const auto key = keyOfPlayer(answer->playerId);
		if (key == 0) {
			return;  // the asker left: nothing to tell
		}
		auto out = *answer;
		out.playerId = a_player.id;
		send(key, Protocol::Encode(out, Protocol::MessageType::kWorkshopAnswer), true);
	};

	// What a player's own workshop pieces count for in their settlement: passed on as theirs, and not kept (as power: the player
	// sends all of them again when someone joins, and now and then).
	const auto handleWorkshopResources = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto resources = Protocol::DecodeResourceStates(a_data);
		if (!resources) {
			return;
		}
		relayOwnPieces(a_player, *resources, Protocol::MessageType::kWorkshopResources);
	};

	// A player's choice at a quest's terminal (src/game/TerminalRules.h): passed on to the others as theirs, and kept as the
	// session's latest of its row for a joiner.
	const auto handleTerminalChoice = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto choice = Protocol::DecodeTerminalChoice(a_data);
		if (!choice) {
			return;
		}
		// From a game in the world (a terminal is used there, and the others make a choice only near its maker), at a
		// player's pace at a terminal; a row set once is taken once while the last is fresh (the others' games make it once).
		if (!a_player.hasState) {
			refusedOnce(a_player, "terminal choice before their game said where they are", std::format("row {} = {}", choice->row, choice->value));
			return;
		}
		const auto now = Clock::now();
		if (const auto& kept = terminalChoices[choice->row]; Protocol::TERMINAL_VALUES[choice->row].once && kept && now - kept->at < TERMINAL_CHOICE_LIFE) {
			return;  // it happened already
		}
		if (!budgetOf(a_player).terminalChoices.Take(now)) {
			refusedOnce(a_player, "terminal choices faster than a terminal is used", std::format("row {} = {}", choice->row, choice->value));
			return;
		}
		choice->playerId = a_player.id;
		choice->ageSeconds = 0;
		terminalChoices[choice->row] = TerminalRow{ choice->value, a_player.id, Clock::now() };
		broadcast(Protocol::Encode(*choice, Protocol::MessageType::kTerminalChoice), true, a_player.key);
	};

	// An NPC's gear, from the player whose game runs it (each game rolls NPC gear on its own).
	const auto handleNpcEquipment = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto equipment = Protocol::DecodeNpcEquipment(a_data);
		if (!equipment) {
			return;
		}
		const auto owner = actorOwners.find(equipment->refId);
		if (owner == actorOwners.end() || owner->second.playerId != a_player.id) {
			return;
		}
		equipment->playerId = a_player.id;
		// Its own mods (a robot's parts): the session's build goes on, never a later runner's different one (SessionBuilds).
		switch (npcBuilds.Judge(a_player.id, companionBook.Owns(equipment->refId, a_player.id), *equipment)) {
		case SessionBuilds::Verdict::kKept:
			log(std::format("server: {:08X}'s build ({} mods) is player {}'s, the first to run it", equipment->refId, equipment->actorMods.size(), a_player.id));
			break;
		case SessionBuilds::Verdict::kReplaced:
			log(std::format("server: {:08X}'s build is player {}'s now ({} mods{})", equipment->refId, a_player.id, equipment->actorMods.size(),
				equipment->modsChanged ? ", changed in their game" : ""));
			break;
		case SessionBuilds::Verdict::kRefused:
			if (buildsRefusedSaid.insert((std::uint64_t{ equipment->refId } << 32) | a_player.id).second) {
				log(std::format("server: player {}'s game runs {:08X} built otherwise; the session's build ({} mods) goes on in its place", a_player.id, equipment->refId,
					equipment->actorMods.size()));
			}
			break;
		case SessionBuilds::Verdict::kFull:
			if (!std::exchange(buildsFullLogged, true)) {
				log(std::format("server: the session keeps {} robots' builds, its most; a newer one goes on as its runner says it", npcBuilds.Size()));
			}
			break;
		default:
			break;
		}
		npcEquipment[equipment->refId] = *equipment;
		broadcast(Protocol::Encode(*equipment, Protocol::MessageType::kNpcEquipment), true, a_player.key);
	};

	// The furniture an NPC sits or lies in (Protocol::NpcSeat), from the player whose game runs it alone: kept, and passed on
	// when it is news.
	const auto handleNpcSeat = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto report = Protocol::DecodeNpcSeat(a_data);
		if (!report) {
			return;
		}
		const auto owner = actorOwners.find(report->refId);
		if (owner == actorOwners.end() || owner->second.playerId != a_player.id) {
			return;  // a hand-over crossed it, or it is dead or gone
		}
		switch (npcSeats.Judge(*report)) {
		case NpcSeats::Verdict::kSame:
			return;
		case NpcSeats::Verdict::kFull:
			if (!std::exchange(seatsFullLogged, true)) {
				log(std::format("server: {} NPCs sit in the session, its most; a newer one stands in the other games", NpcSeats::MAX_SEATS));
			}
			return;
		default:
			break;
		}
		report->playerId = a_player.id;
		broadcast(Protocol::Encode(*report, Protocol::MessageType::kNpcSeat), true, a_player.key);
	};

	// The name a player gave an NPC (Protocol::NpcName), from the game that runs it or the player whose companion it is:
	// cleaned, kept and passed on. The text is never logged, only its length. A name refused for the session's is answered
	// with the session's, so the sender's copy takes it.
	const auto handleNpcName = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto report = Protocol::DecodeNpcName(a_data);
		if (!report) {
			return;
		}
		const auto owner = actorOwners.find(report->refId);
		const bool runs = owner != actorOwners.end() && owner->second.playerId == a_player.id;
		// (A spawn that is over has no name to keep: the next NPC under its id is another.)
		const bool companions = companionBook.Owns(report->refId, a_player.id) && (!Protocol::IsSpawnRef(report->refId) || spawns.contains(report->refId));
		if (!runs && !companions) {
			return;  // a hand-over crossed it, or it is no NPC of theirs
		}
		if (!budgetOf(a_player).npcNames.Take(Clock::now())) {
			refusedOnce(a_player, "names for NPCs faster than they are typed", std::format("{:08X}", report->refId));
			return;
		}
		if (!Name::ValidUtf8(report->name)) {
			refusedOnce(a_player, "name for an NPC", std::format("{:08X}, not UTF-8", report->refId));
			return;
		}
		const bool named = !report->name.empty();
		report->name = NpcNames::Clean(report->name);
		if (named && report->name.empty()) {
			refusedOnce(a_player, "name for an NPC", std::format("{:08X}, nothing in it can be shown", report->refId));
			return;
		}
		switch (npcNames.Judge(a_player.id, companions, *report)) {
		case NpcNames::Verdict::kSame:
			return;
		case NpcNames::Verdict::kFull:
			refusedOnce(a_player, "name for an NPC", std::format("{:08X}, the session keeps {} names, its most", report->refId, NpcNames::MAX_NAMES));
			return;
		case NpcNames::Verdict::kRefused:
			if (const auto kept = npcNames.Find(report->refId)) {
				send(a_player.key, Protocol::Encode(Protocol::NpcName{ kept->playerId, report->refId, false, kept->name }, Protocol::MessageType::kNpcName), true);
			}
			return;
		case NpcNames::Verdict::kKept: {
			const auto length = Name::Characters(report->name);  // never the name itself: a player typed it
			log(std::format("server: {:08X} has a name of {} characters from player {}", report->refId, length, a_player.id));
			break;
		}
		case NpcNames::Verdict::kCleared:
			log(std::format("server: {:08X} has no name of a player's any more (player {})", report->refId, a_player.id));
			break;
		}
		report->playerId = a_player.id;
		report->changed = false;
		broadcast(Protocol::Encode(*report, Protocol::MessageType::kNpcName), true, a_player.key);
	};

	// What an NPC was rolled as, from the player whose game runs it: kept (the first runner's, see npcIdentities) and
	// passed on. The same report again, or another runner's while the first one's stands, goes no further. A body a
	// quest's globals roll (Curie's, src/game/SharedRoll.h) is never kept or passed on: every game's own globals decide
	// it, and the first runner's report of her robot body, kept until she died, was written back onto her new one in
	// every game that joined after. An entry an older build's session file kept of her is left out at the load.
	const auto handleNpcIdentity = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto identity = Protocol::DecodeNpcIdentity(a_data);
		if (!identity || SharedRoll::RolledByGlobals(identity->refId)) {
			return;
		}
		// A plugin NPC's vendor factions: from any game, not only the one that runs the NPC (settleVendor).
		if (identity->mask == 0 && (identity->flags & Protocol::NpcIdentity::kVendorFactions) != 0) {
			if (!Protocol::IsShareableRef(identity->refId) || (vendorOwn.size() >= Protocol::MAX_SESSION_ROLLS && !vendorOwn.contains(identity->refId))) {
				return;
			}
			if (identity->factions.empty()) {
				if (const auto it = vendorOwn.find(identity->refId); it != vendorOwn.end()) {
					it->second.erase(a_player.id);
				}
			} else {
				vendorOwn[identity->refId][a_player.id] = { identity->factions, identity->level };
			}
			settleVendor(identity->refId, a_player.id);
			if (const auto it = vendorOwn.find(identity->refId); it != vendorOwn.end() && it->second.empty()) {
				vendorOwn.erase(it);
			}
			return;
		}
		const auto owner = actorOwners.find(identity->refId);
		if (owner == actorOwners.end() || owner->second.playerId != a_player.id) {
			return;
		}
		identity->playerId = a_player.id;
		const auto known = npcIdentities.find(identity->refId);
		// A vendor list kept for it (any game's word, settleVendor) gives way to its runner's roll: the roll's rules hold for it from now on.
		const bool vendorOnly = known != npcIdentities.end() && known->second.mask == 0 && (known->second.flags & Protocol::NpcIdentity::kVendorFactions) != 0;
		if (known != npcIdentities.end() && !vendorOnly && (known->second.playerId != a_player.id || known->second == *identity)) {
			return;
		}
		if (known == npcIdentities.end() && npcIdentities.size() >= Protocol::MAX_SESSION_ROLLS) {
			if (!std::exchange(rollsFullLogged, true)) {
				log(std::format("server: the session keeps {} NPC rolls, its most; a newer one goes to the games here now and is not kept", npcIdentities.size()));
			}
			broadcast(Protocol::Encode(*identity, Protocol::MessageType::kNpcIdentity), true, a_player.key);
			return;
		}
		npcIdentities[identity->refId] = *identity;
		touched();
		broadcast(Protocol::Encode(*identity, Protocol::MessageType::kNpcIdentity), true, a_player.key);
	};

	const auto handleRelease = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto refs = Protocol::DecodeRelease(a_data);
		if (!refs) {
			return;
		}
		std::vector<Protocol::ActorOwner> released;
		const auto                        now = Clock::now();
		for (const auto ref : *refs) {
			if (const auto it = actorOwners.find(ref); it != actorOwners.end() && it->second.playerId == a_player.id) {
				actorOwners.erase(it);
				npcSeats.Forget(ref);
				npcEquipment.erase(ref);  // its next runner reports its gear (NpcSync forgets what it sent on a release)
				npcHealths.Forget(ref);   // ... and its health (a first reading)
				// A plugin's NPC keeps the session's roll while nobody runs it (protocol 57): the next game to meet it builds it so.
				if (spawns.erase(ref) != 0) {  // a spawn its owner's game let go of (unloaded) is gone: the copies go
					npcBuilds.Forget(ref);  // another creature may have its id next
					npcNames.Forget(ref);
					npcIdentities.erase(ref);
				}
				noteFighting(a_player, ref, now);  // it ran in their game until now (see noteRan)
				released.push_back({ ref, 0 });
			}
		}
		sendOwners(released, 0);
		endLoansOfGoneSpawns();
	};

	// The player's game reports its Followers aliases hold an NPC (recruited), or no longer do (protocol 65): the book
	// grants the first to recruit one and refuses the rest with the owner's name, and the reporter hears the answer
	// first, then everyone the change (CompanionBook). A dismissal frees it only from its owner.
	const auto handleCompanion = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeCompanionReport(a_data);
		if (!report) {
			return;
		}
		std::vector<CompanionBook::Change> changes;
		if (report->recruited) {
			const auto answer = companionBook.Recruit(report->refId, a_player.id, a_player.helloId, Clock::now(), changes);
			if (answer.state == Protocol::CompanionState::kFull) {
				log(std::format("server: player {} recruited {:08X}: refused, they have {} companions already", a_player.id, report->refId, CompanionBook::MAX_PER_PLAYER));
			} else if (answer.playerId != a_player.id) {
				log(std::format("server: player {} recruited {:08X}: refused, it is player {}'s companion{}", a_player.id, report->refId, answer.playerId,
					answer.state == Protocol::CompanionState::kHeld ? " (held for them while they are away)" : ""));
			}
			send(a_player.key, Protocol::Encode(answer), true);
		} else if (companionBook.Dismiss(report->refId, a_player.id, changes)) {
			log(std::format("server: player {} let {:08X} go", a_player.id, report->refId));
			// Its game may run it still, but no longer as a companion. It is a plain runner now, so the next recruit's companion
			// claim takes it over even when that claim comes before the recruit's report, and a friend's talk or hit may take it
			// over as any NPC's. Kept as a companion's, it refused such an early claim, and NpcClaims::COMPANION_BACKOFF then held the
			// new owner's game back from its companion for 15 s (the host's took Nick only after 5 s and more on the rig).
			if (const auto ran = actorOwners.find(report->refId); ran != actorOwners.end() && ran->second.playerId == a_player.id &&
				ran->second.reason == Protocol::ClaimReason::kCompanion) {
				ran->second.reason = Protocol::ClaimReason::kUnowned;
			}
		}
		tellCompanions(changes, report->recruited ? a_player.key : 0);  // a recruit's reporter had its answer; a dismissal's hears it free with everyone
	};

	// An attack on a settlement in the player's game (common/AttackBook.h). The host's game reports its own attacks, each
	// phase, and the others hear them (their games mirror them). A friend's game reports a roll of its own (kRolled alone)
	// as a question, whose settlement it is: answered at once only when the host's game said "the host's" within
	// AttackBook::OWNER_FOR; otherwise asked of the host's game (at most once per AttackBook::Book::ASK_EVERY a settlement),
	// whose answer reaches the friend: a "not the host's" said before may be stale (the host can take a settlement later);
	// at a workbench of a plugin the host's game lacks the answer is "not the host's", at once;
	// with no host's game (a dedicated server) every settlement is the friend's own. The host's game away from a hosted
	// server: no answer, and the friend's game keeps its attack.
	const auto handleSettlementAttack = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto attack = Protocol::DecodeSettlementAttack(a_data);
		if (!attack) {
			return;
		}
		if (a_player.local) {
			if (attack->quest == 0) {
				return;  // only a question names no quest; the host's game always names its own
			}
			if (attackBook.OnHostAttack(*attack, Clock::now())) {
				log(std::format("server: the host's attack {:08X} on settlement {:08X}: phase {} outcome {}", attack->quest, attack->workshop, std::to_underlying(attack->phase),
					std::to_underlying(attack->outcome)));
				broadcast(Protocol::Encode(*attack, Protocol::MessageType::kSettlementAttack), true, a_player.key);
			}
			return;
		}
		if (attack->phase != Protocol::AttackPhase::kRolled) {
			return;  // a friend's game's attacks are its own business; only its question is taken
		}
		const auto now = Clock::now();
		if (attackBook.OwnerOf(attack->workshop, now) == true) {
			send(a_player.key, Protocol::Encode(Protocol::SettlementOwner{ attack->workshop, true }, Protocol::MessageType::kSettlementOwner), true);
			return;
		}
		if (options.hostIdentity == 0) {
			send(a_player.key, Protocol::Encode(Protocol::SettlementOwner{ attack->workshop, false }, Protocol::MessageType::kSettlementOwner), true);
			return;
		}
		const auto host = hostPlayer();
		if (!host) {
			return;
		}
		// A workbench of a plugin the host's game lacks is not the host's, and its game would never see the question.
		if (const auto numbering = numberingOf(players.at(host->key)); numbering && !numbering->ToLocal(attack->workshop)) {
			send(a_player.key, Protocol::Encode(Protocol::SettlementOwner{ attack->workshop, false }, Protocol::MessageType::kSettlementOwner), true);
			return;
		}
		attackBook.Awaits(attack->workshop, a_player.id);  // the answer reaches them, asked now or by an earlier question
		if (!attackBook.Ask(attack->workshop, now)) {
			return;
		}
		log(std::format("server: player {} rolled attack {:08X} on settlement {:08X}: the host's game is asked whose it is", a_player.id, attack->quest, attack->workshop));
		send(host->key, Protocol::Encode(*attack, Protocol::MessageType::kSettlementAttack), true);
	};

	// The host's game says whether a settlement is the host's (an answer to a friend's question, with its own attack, or a
	// change of owner it noticed): kept, and everyone else told when it is news; when it isn't, the friends who asked are
	// told. From the host's game alone.
	const auto handleSettlementOwner = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player) || !a_player.local) {
			return;
		}
		const auto owner = Protocol::DecodeSettlementOwner(a_data);
		if (!owner || owner->workshop == 0) {
			return;
		}
		attackBook.Answered(owner->workshop);
		const auto waiting = attackBook.TakeAwaiting(owner->workshop);
		const auto packet = Protocol::Encode(*owner, Protocol::MessageType::kSettlementOwner);
		if (attackBook.SetOwner(owner->workshop, owner->hostOwned, Clock::now())) {
			log(std::format("server: settlement {:08X} is {}the host's", owner->workshop, owner->hostOwned ? "" : "not "));
			broadcast(packet, true, a_player.key);
			return;
		}
		for (const auto id : waiting) {
			if (const auto asker = playerById(id); asker && asker->welcomed && !asker->local) {
				send(asker->key, packet, true);
			}
		}
	};

	// The host's game says what its settlements' workshop bars show (src/game/WorkshopNumbers.h; protocol 74): those that
	// changed, once a second at most, and all of them again now and then. Kept per workbench, and the others told what
	// differs from what is kept (a telling-again of the same is told to nobody). From the host's game alone, and only
	// while the host shares its settlements (SessionRules::sharedWorkshop): a friend's game has no say in them.
	const auto handleBenchNumbers = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player) || !a_player.local || !options.rules.sharedWorkshop) {
			return;
		}
		const auto report = Protocol::DecodeBenchNumbers(a_data);
		if (!report) {
			return;
		}
		if (const auto changed = benchNumbers.Take(*report)) {
			broadcast(Protocol::Encode(*changed, Protocol::MessageType::kBenchNumbers), true, a_player.key);
		}
	};

	// The host's game names the settlers it has loaded at one of its settlements (common/SettlerRoster.h; protocol 76), when
	// they change, or forgets them all (workbench 0: its world was loaded). Kept per workbench, and the others told what
	// changed (a telling-again of the same is told to nobody). From the host's own game alone, and only while the host
	// shares its settlements (SessionRules::sharedWorkshop): a friend's game has no say in who is the host's settler.
	// Outside the event budget, as the host's answers are: the host's game tells only a change, paced by its own rounds,
	// so one dropped in a flood (a load's catch-up traffic) left friends a stale list until the next change.
	const auto handleSettlers = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		// The host's own game alone, under the rule.
		if (!a_player.welcomed || !a_player.local || !options.rules.sharedWorkshop) {
			return;
		}
		const auto report = Protocol::DecodeBenchSettlers(a_data);
		if (!report || !settlerRoster.Take(*report)) {
			return;
		}
		const auto settlers = settlerRoster.Of(report->bench);
		const Protocol::BenchSettlers told{ report->bench, { settlers.begin(), settlers.end() } };
		broadcast(Protocol::Encode(told, Protocol::MessageType::kSettlers), true, a_player.key);
	};

	// The host's game says which pieces of one of its settlements have a settler (common/TakenPieces.h). From the host's own
	// game alone, under the rule and outside the event budget, as its settlers are.
	const auto handleTakenPieces = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed || !a_player.local || !options.rules.sharedWorkshop) {
			return;
		}
		const auto report = Protocol::DecodeTakenPieces(a_data);
		if (report && takenPieces.Take(*report)) {
			broadcast(Protocol::Encode(*report, Protocol::MessageType::kTakenPieces), true, a_player.key);
		}
	};

	// The host's game names every settlement its player owns, and its Local Leader rank (src/game/SettlerTransfers.h;
	// protocol 76), when either changes; none: forget them. Kept, and the others told a change. From the host's own game
	// alone, under the rule and outside the event budget, as its settlers are.
	const auto handleHostSettlements = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed || !a_player.local || !options.rules.sharedWorkshop) {
			return;
		}
		const auto report = Protocol::DecodeHostSettlements(a_data);
		if (!report || !hostSettlements.Take(*report)) {
			return;
		}
		log(std::format("server: the host's game owns {} settlement{} (Local Leader {})", hostSettlements.Owned().size(), hostSettlements.Owned().size() == 1 ? "" : "s",
			hostSettlements.LocalLeader().value_or(0)));
		broadcast(Protocol::Encode(hostSettlements.Message(), Protocol::MessageType::kHostSettlements), true, a_player.key);
	};

	// The player's game is in VATS or not, and runs at this time multiplier (src/game/VatsTime.h): the table goes to the
	// others on each change. Their game paces it (at once for VATS up or down, else ten a second at most) and says it
	// again every few seconds, so one the event cap dropped is not lost; the same word again is told to nobody.
	const auto handleTimeScale = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed || !allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeTimeScale(a_data);
		if (!report) {
			return;
		}
		const auto before = timeScales.Table(groupVatsSpeed);
		const auto old = std::ranges::find(before.players, a_player.id, &Protocol::TimeScale::playerId);
		const bool wasVats = old != before.players.end() && (old->flags & Protocol::kTimeVats) != 0;
		if (!timeScales.Report(a_player.id, report->flags, report->multiplier, report->playerFactor)) {
			return;
		}
		if (const bool vats = (report->flags & Protocol::kTimeVats) != 0; vats != wasVats) {
			log(std::format("server: player {} {} VATS (x{:.2f}; {} in VATS{})", a_player.id, vats ? "in" : "out of", report->multiplier, timeScales.InVats(),
				groupVatsSpeed > 0.0f ? std::format(", group slow motion {}", timeScales.InVats() ? "on" : "off") : ""));
		}
		broadcast(Protocol::Encode(timeScales.Table(groupVatsSpeed)), true, a_player.key);
	};

	// An NPC the player's game made at runtime (a random encounter's raider, an ambush): every other game places a copy
	// of it, and the game that made it runs it for good. Under the spawn id its game picked: one another player's spawn
	// has is refused (the answer names that player, and the game picks another id), and so is one past the player's or the
	// session's share, or past their budget (the answer names nobody, and the game asks again later). A granted one is
	// answered to everyone with its owner, after the copy's details have gone to the others.
	const auto handleSpawn = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto spawn = Protocol::DecodeSpawn(a_data);
		if (!spawn) {
			return;
		}
		spawn->playerId = a_player.id;
		// A settler (protocol 76, src/game/SettlerSpawns.h) is the host's own game's word under the shared workshop's rule:
		// only that game runs a settlement. Anyone else's is a plain spawn, with a plain spawn's share.
		*spawn = SettlerSpawns::Taken(*spawn, options.rules.sharedWorkshop && a_player.local);
		if (const auto it = spawns.find(spawn->refId); it != spawns.end()) {
			// Its owner shares an encounter's actor on plain, under its id: its encounter is over (protocol 63,
			// src/game/Encounters.h). The record takes the new kind, and the others hear it again (their copies stay). Any
			// other report of a held id is answered with its owner alone.
			if (it->second.playerId == a_player.id && it->second.kind == Protocol::SpawnKind::kEncounter && spawn->kind == Protocol::SpawnKind::kPlain) {
				log(std::format("server: spawn {:08X} of player {} is shared on plain: its encounter {:08X} is over", spawn->refId, a_player.id, it->second.quest));
				it->second = *spawn;
				broadcast(Protocol::Encode(*spawn, Protocol::MessageType::kSpawned), true, a_player.key);
			}
			sendOwners({ { spawn->refId, it->second.playerId } }, a_player.key);
			return;
		}
		// A quest alias's creature another game shares already (protocol 61): each game's run of the quest created its own,
		// and the sender's pairs with that one (src/game/QuestActors.h). Refused, naming nobody (the id is free): their
		// game asks again later, and by then holds the other's spawn and asks no more. Not an encounter's actor (protocol
		// 63, src/game/Encounters.h): an encounter quest is repeatable and each game's run of it is its own, so two games
		// running the same one at two ends of the map both share theirs, and where they meet the games settle it.
		if (spawn->quest != 0 && spawn->kind == Protocol::SpawnKind::kQuestActor) {
			const auto twin = std::ranges::find_if(spawns, [&](const auto& a_entry) {
				return a_entry.second.playerId != a_player.id && a_entry.second.quest == spawn->quest && a_entry.second.alias == spawn->alias;
			});
			if (twin != spawns.end()) {
				log(std::format("server: spawn {:08X} from player {} refused: player {}'s {:08X} is the same quest alias's ({:08X} alias {})", spawn->refId, a_player.id, twin->second.playerId,
					twin->first, spawn->quest, spawn->alias));
				sendOwners({ { spawn->refId, 0 } }, a_player.key);
				return;
			}
		}
		const auto now = Clock::now();
		auto&      budget = budgetOf(a_player);
		// Each takes one of its group's places, the player's and the session's.
		const auto        group = SpawnPlaces::GroupOf(spawn->kind);
		SpawnPlaces::Held places;
		for (const auto& [id, held] : spawns) {
			places.Add(SpawnPlaces::GroupOf(held.kind), held.playerId == a_player.id);
		}
		const bool room = SpawnPlaces::Room(group, places) && actorOwners.size() < Protocol::MAX_WORLD_STATE_ACTORS && !actorOwners.contains(spawn->refId);
		if (!room || !budget.spawns[SpawnPlaces::IndexOf(group)].Take(now)) {
			++budget.spawnsRefused;
			// Frames stand there for good and are asked for again and again: said once, until one has a place again.
			const bool framesFull = group == Group::kFrame && SpawnPlaces::SessionFull(group, places);
			if (framesFull && !std::exchange(framesFullSaid, true)) {
				log(std::format("server: the session shares {} power armor frames made during play, as many as it may: player {}'s {:08X} and any more wait", places.session[SpawnPlaces::IndexOf(group)],
					a_player.id, spawn->refId));
			}
			if (!framesFull && now - budget.spawnsLogged >= BUDGET_LOG_INTERVAL) {
				budget.spawnsLogged = now;
				log(std::format("server: spawn {:08X} from player {} refused: {} ({} refused since the last such line)", spawn->refId, a_player.id,
					room ? "they share them faster than any fight makes them" : "they or the session share as many as they may", std::exchange(budget.spawnsRefused, 0)));
			}
			sendOwners({ { spawn->refId, 0 } }, a_player.key);
			return;
		}
		framesFullSaid = framesFullSaid && group != Group::kFrame;
		spawns[spawn->refId] = *spawn;
		spawnOrder[spawn->refId] = ++spawnsGranted;
		frameKits.erase(spawn->refId);  // a kit an ended spawn under this id left is not this one's
		npcSeats.Forget(spawn->refId);  // nor is the seat of an ended spawn under this id
		actorOwners[spawn->refId] = { a_player.id, Protocol::ClaimReason::kUnowned, now };
		broadcast(Protocol::Encode(*spawn, Protocol::MessageType::kSpawned), true, a_player.key);
		sendOwners({ { spawn->refId, a_player.id } }, 0);
		// A live creature of a quest alias on the list of the dead (a respawn of a fight still on, a new run, or the host's game's
		// own made anew from a save before the fight): off it.
		if (spawn->kind == Protocol::SpawnKind::kQuestActor && questAliasDeaths.Granted({ spawn->quest, spawn->alias })) {
			touched();
			tellAliasDeaths();
		}
	};

	// The pieces on a frame the player's game made and shares as a spawn (Protocol::FrameKit, 0.33.0, src/game/FrameKit.h).
	// Only the spawn's owner's word counts. It is kept with the spawn, for a joiner, and passed on to the others, reliably.
	// A kit for a spawn that is not theirs (one that ended a moment ago, or anyone else's) is dropped.
	const auto handleFrameKit = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto kit = Protocol::DecodeFrameKit(a_data);
		if (!kit) {
			return;
		}
		kit->playerId = a_player.id;
		const auto spawn = spawns.find(kit->spawnId);
		if (spawn == spawns.end() || spawn->second.playerId != a_player.id) {
			return;
		}
		std::erase_if(frameKits, [&](const auto& a_entry) { return !spawns.contains(a_entry.first); });
		frameKits[kit->spawnId] = *kit;
		broadcast(Protocol::Encode(*kit, Protocol::MessageType::kFrameKit), true, a_player.key);
	};

	// A friend asks to borrow a frame another game shares as a spawn (src/game/FrameLoan.h). Passed on to the frame's owner
	// alone, when their latest status says they lend, nobody else has asked for or holds that frame, and the friend has no
	// other: else the friend is told why not. The owner's game answers with kLendFrame.
	const auto handleBorrow = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto ask = Protocol::DecodeFrameBorrow(a_data);
		if (!ask) {
			return;
		}
		const auto refuse = [&](std::uint32_t a_owner, Protocol::LoanRefusal a_why) {
			send(a_player.key, Protocol::Encode(Protocol::FrameLending{ a_owner, a_player.id, ask->spawnId, a_why, {} }, Protocol::MessageType::kFrameLent), true);
		};
		const auto spawn = spawns.find(ask->spawnId);
		const auto ownerId = spawn != spawns.end() ? spawn->second.playerId : 0;
		const auto ownerKey = ownerId != 0 && ownerId != a_player.id ? keyOfPlayer(ownerId) : 0;
		if (!ownerKey) {
			refuse(ownerId, Protocol::LoanRefusal::kUnavailable);
			return;
		}
		const auto& owner = players.at(ownerKey);
		if (!owner.status || !owner.status->lends) {
			refuse(ownerId, Protocol::LoanRefusal::kNotLending);
			return;
		}
		const auto held = loans.find(ask->spawnId);
		const bool another = std::ranges::any_of(loans, [&](const auto& a_entry) { return a_entry.first != ask->spawnId && a_entry.second.lending.borrowerId == a_player.id; });
		if (another || (held != loans.end() && held->second.lending.borrowerId != a_player.id)) {
			refuse(ownerId, Protocol::LoanRefusal::kLent);
			return;
		}
		if (held != loans.end() && held->second.granted) {
			// Theirs already (their game missed the grant): told again.
			send(a_player.key, Protocol::Encode(held->second.lending, Protocol::MessageType::kFrameLent), true);
			return;
		}
		loans[ask->spawnId].lending = Protocol::FrameLending{ ownerId, a_player.id, ask->spawnId, Protocol::LoanRefusal::kNone, {} };
		send(ownerKey, Protocol::Encode(Protocol::FrameBorrow{ a_player.id, ask->spawnId }, Protocol::MessageType::kLoanAsked), true);
	};

	// The owner's game answers a friend's ask: the frame lent, with its kit (to everyone: the borrower fills its copy, every
	// game hides its own of the frame while the borrower wears it), or refused (to the friend who asked alone). Only an
	// answer to an ask the server passed on, for a spawn still theirs.
	// Not on the event budget: one answer per ask the server passed on counts (any other is dropped below), and a dropped
	// one would leave the ask, and the owner's frame, waiting for good.
	const auto handleLend = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		auto lending = Protocol::DecodeFrameLending(a_data);
		if (!lending) {
			return;
		}
		lending->ownerId = a_player.id;
		const auto it = loans.find(lending->spawnId);
		const auto spawn = spawns.find(lending->spawnId);
		if (it == loans.end() || it->second.granted || it->second.lending.ownerId != a_player.id || it->second.lending.borrowerId != lending->borrowerId ||
			spawn == spawns.end() || spawn->second.playerId != a_player.id) {
			// An answer to an ask that is over: whatever ended that ask told the owner's game so already (tellAskOver), on
			// the same reliable channel and after the ask it answers.
			return;
		}
		if (lending->refusal != Protocol::LoanRefusal::kNone) {
			loans.erase(it);
			if (const auto asker = keyOfPlayer(lending->borrowerId)) {
				send(asker, Protocol::Encode(*lending, Protocol::MessageType::kFrameLent), true);
			}
			return;
		}
		if (!keyOfPlayer(lending->borrowerId)) {
			loans.erase(it);  // gone since they asked: the owner's game hears the loan ended
			broadcast(Protocol::Encode(Protocol::FrameReturn{ lending->borrowerId, a_player.id, lending->spawnId, true }, Protocol::MessageType::kFrameReturned), true, 0);
			return;
		}
		it->second.lending = *lending;
		it->second.granted = true;
		log(std::format("server: player {} lent frame {:08X} ({} items) to player {}", a_player.id, lending->spawnId, lending->kit.size(), lending->borrowerId));
		broadcast(Protocol::Encode(*lending, Protocol::MessageType::kFrameLent), true, 0);
	};

	// The borrower got out of a frame lent to them (or gave it up unworn): the loan is over, and everyone hears where the
	// frame stands and what came back of its pieces. Only the borrower's word for it counts.
	// Not on the event budget either: one return per loan counts (a second finds none), and a dropped one would leave the
	// loan, and the owner's frame hidden, for as long as the borrower stays.
	const auto handleReturn = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		auto back = Protocol::DecodeFrameReturn(a_data);
		if (!back) {
			return;
		}
		const auto it = loans.find(back->spawnId);
		if (it == loans.end() || it->second.lending.borrowerId != a_player.id) {
			return;
		}
		back->borrowerId = a_player.id;
		back->ownerId = it->second.lending.ownerId;
		const bool granted = it->second.granted;
		const auto asked = it->second.lending;
		loans.erase(it);
		if (!granted) {
			tellAskOver(asked);  // an ask taken back: the owner's game forgets it (an answer to it is dropped: handleLend finds no ask)
			return;
		}
		if (!back->ended) {
			// The frame is moved to where the borrower says they left it, but only near where they were last seen: a
			// spot far off, or in another place, is moved to their last state; with no state at all it stays put.
			if (!a_player.hasState) {
				back->cell = 0;
				back->worldspace = 0;
			} else {
				const auto& seen = a_player.state;
				const float dx = back->x - seen.x;
				const float dy = back->y - seen.y;
				const float dz = back->z - seen.z;
				const bool  samePlace = back->cell == seen.cell && back->worldspace == seen.worldspace;
				if (!samePlace || !(dx * dx + dy * dy + dz * dz <= RETURN_REACH * RETURN_REACH)) {
					back->cell = seen.cell;
					back->worldspace = seen.worldspace;
					back->x = seen.x;
					back->y = seen.y;
					back->z = seen.z;
				}
			}
		}
		log(std::format("server: player {} returned frame {:08X} to player {}{}", a_player.id, back->spawnId, back->ownerId, back->ended ? " (unworn)" : ""));
		broadcast(Protocol::Encode(*back, Protocol::MessageType::kFrameReturned), true, 0);
	};

	const auto handleActorStates = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		const auto now = Clock::now();
		a_player.rate.Roll(now);
		// Owners send one batch per 64 NPCs up to 20 times a second.
		if (++a_player.rate.actorStates > MAX_ACTOR_BATCHES_PER_SECOND) {
			return;
		}
		auto states = Protocol::DecodeActorStates(a_data);
		if (!states) {
			return;
		}
		// Only the owner's view of an NPC counts. Whether it says the NPC is down there is kept (Ownership::down): nobody
		// takes it over till a state says it is up (handleClaims).
		std::erase_if(*states, [&](const Protocol::ActorState& a_state) {
			const auto it = actorOwners.find(a_state.refId);
			if (it == actorOwners.end() || it->second.playerId != a_player.id) {
				return true;
			}
			it->second.down = a_state.life == Protocol::ActorLife::kDown;
			// Where it is, for a death another player reports of it (handleDeath). NPCs nobody runs now make room first.
			if (npcSpots.size() >= MAX_NPC_SPOTS && !npcSpots.contains(a_state.refId)) {
				std::erase_if(npcSpots, [&](const auto& a_entry) { return !actorOwners.contains(a_entry.first); });
			}
			if (npcSpots.size() < MAX_NPC_SPOTS || npcSpots.contains(a_state.refId)) {
				npcSpots[a_state.refId] = { a_player.id, a_state.cell, a_state.worldspace, a_state.x, a_state.y, a_state.z, now };
			}
			return false;
		});
		if (!states->empty()) {
			broadcast(Protocol::Encode(*states, Protocol::MessageType::kActorStatesRelay), false, a_player.key);
		}
	};

	const auto handlePlayerHit = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto hit = Protocol::DecodePlayerHit(a_data);
		if (!hit || hit->playerId == a_player.id || (hit->byPlayer && !options.friendlyFire)) {
			return;
		}
		// A dead NPC hurts nobody. One the session knows is dead can still be alive for a moment in the
		// reporter's game (dead in the host's save, alive in a joiner's until the news reaches it), or for good (its
		// cell reset there): the reporter's game is told again (remindDead). An attacker of 0 is one the reporter's
		// game can't name on the wire (a plugin the session's table lacks): passed on, the victim judges it by the
		// reporter's distance.
		if (!hit->byPlayer && deadActors.contains(hit->attacker)) {
			++deadHitsDropped;
			const auto now = Clock::now();
			if (now - deadHitLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				deadHitLogged = now;
				log(std::format("server: a hit by {:08X} from player {} dropped: the session has it dead ({} since the last such line)", hit->attacker, a_player.id,
					std::exchange(deadHitsDropped, 0)));
			}
			remindDead(a_player, hit->attacker, now);
			return;
		}
		// A spawn hits a stand-in only in its owner's game: the reporter's own (the victim's game has a copy of it).
		if (!hit->byPlayer && Protocol::IsSpawnRef(hit->attacker)) {
			const auto spawn = spawns.find(hit->attacker);
			if (spawn == spawns.end() || spawn->second.playerId != a_player.id) {
				return;
			}
		}
		// A plugin's NPC hurts a friend through their stand-in only from the game that runs it: every other game's copy is a
		// puppet that hurts nobody, or acts on its own (nobody runs it, a takeover's news crossing, its runner's states
		// silent there), and then the victim's own copy hurts them in their game (PlayerHits; specs/tla/NpcAttack.tla).
		// Passed on, they took the same NPC's blows twice. Attacker 0 (a plugin the reporter's game can't name) is let by.
		else if (!hit->byPlayer && hit->attacker != 0) {
			const auto owner = actorOwners.find(hit->attacker);
			if (!PlayerHits::FromRunner(false, owner != actorOwners.end() ? owner->second.playerId : 0, a_player.id)) {
				++notRunnersHitsDropped;
				if (const auto now = Clock::now(); now - notRunnersHitLogged >= DROPPED_DEATH_LOG_INTERVAL) {
					notRunnersHitLogged = now;
					log(std::format("server: a hit by {:08X} on a stand-in from player {} not passed on: {} ({} since the last such line)", hit->attacker, a_player.id,
						owner != actorOwners.end() ? std::format("player {} runs it", owner->second.playerId) : std::string{ "nobody runs it" }, std::exchange(notRunnersHitsDropped, 0)));
				}
				return;
			}
		}
		// A hit lands on the victim's stand-in in the reporter's game, which has it loaded around its player: believed only
		// from within HIT_REACH of the victim (either may have gone through a door as it landed). Else a modified game could
		// name any NPC and hurt any player wherever they are.
		const auto victim = playerById(hit->playerId);
		if (!victim || !victim->welcomed) {
			return;
		}
		if (!nearPlayerLately(a_player, *victim, HIT_REACH)) {
			refusedOnce(a_player, "hit far from its victim", std::format("on player {} by {:08X}", victim->id, hit->attacker));
			return;
		}
		// No single hit beyond what the strongest weapon does, and no more per second from one
		// reporter than a fight can produce; the rest is dropped.
		const float damage = (std::min)(hit->damage, MAX_HIT_DAMAGE);
		if (a_player.rate.hitDamage + damage > MAX_HIT_DAMAGE_PER_SECOND) {
			++hitBudgetDropped;
			if (const auto now = Clock::now(); now - hitBudgetLogged >= DROPPED_DEATH_LOG_INTERVAL) {
				hitBudgetLogged = now;
				log(std::format("server: a hit from player {} dropped: more damage a second than a fight deals ({} since the last such line)", a_player.id,
					std::exchange(hitBudgetDropped, 0)));
			}
			return;
		}
		a_player.rate.hitDamage += damage;
		// What the hit was goes with it (the victim's game makes it a real hit from its own copy of the NPC), its raw
		// damage held to the same bound.
		auto damaged = *hit;
		damaged.playerId = a_player.id;
		damaged.damage = damage;
		damaged.rawDamage = (std::min)(hit->rawDamage, MAX_HIT_DAMAGE);
		for (const auto& [key, other] : players) {
			if (other.welcomed && other.id == hit->playerId) {
				send(key, Protocol::Encode(damaged, Protocol::MessageType::kPlayerDamaged), true);
			}
		}
	};

	// Shots by the player, or by an NPC they run (anyone else's view of that NPC doesn't count).
	const auto handleShot = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		a_player.rate.Roll(Clock::now());
		if (++a_player.rate.shots > MAX_SHOTS_PER_SECOND) {
			return;
		}
		const auto shot = Protocol::DecodeShot(a_data);
		if (!shot) {
			return;
		}
		if (shot->refId != 0) {
			const auto it = actorOwners.find(shot->refId);
			if (it == actorOwners.end() || it->second.playerId != a_player.id) {
				return;
			}
		}
		broadcast(Protocol::Encode(Protocol::Shot{ a_player.id, shot->refId, shot->action, shot->sound, shot->heading, shot->pitch, shot->projectile }, Protocol::MessageType::kShotFired), false, a_player.key);
	};

	// A kill move by the player, or by an NPC they run, on an NPC that isn't dead: relayed to everyone else, who play it on
	// their copies and hold the victim's death until it ends. The victim stands beside the attacker: where another game
	// that ran it last had it is within KILL_MOVE_REACH of the reporter (or lately was), as a death is judged, so a
	// modified game can't play kill moves on, or hold the deaths of, NPCs across the map.
	const auto handleKillMove = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto move = Protocol::DecodeKillMove(a_data);
		if (!move || deadActors.contains(move->victim)) {
			return;
		}
		if (move->attacker != 0) {
			const auto it = actorOwners.find(move->attacker);
			if (it == actorOwners.end() || it->second.playerId != a_player.id) {
				refusedOnce(a_player, "kill move by an NPC they don't run", std::format("{:08X}", move->attacker));
				return;
			}
		}
		const auto spot = npcSpots.find(move->victim);
		if (!a_player.local && spot != npcSpots.end() && spot->second.from != a_player.id && (spot->second.cell != 0 || spot->second.worldspace != 0) &&
			!nearLately(a_player, spot->second.cell, spot->second.worldspace, spot->second.x, spot->second.y, spot->second.z, KILL_MOVE_REACH)) {
			refusedOnce(a_player, "kill move far from its victim", std::format("{:08X}", move->victim));
			return;
		}
		// The player's own kill move is their fight with the victim: the engine's pair kills it in the game that runs it with
		// no damage of theirs, and that game's death report names them (ActorDeath::killerId, friendsKill), which is believed
		// only of a player fighting it. Their kill XP is then covered (creditKill).
		if (move->attacker == 0) {
			noteFighting(a_player, move->victim, Clock::now());
		}
		// With no other game's word on where the victim is (nobody else ran it), there is nothing to judge it by, as for a
		// death said with no place: it is passed on. Each receiver still plays it only on its own copies, loaded, alive and
		// side by side (KillMoves::MAX_APART), and holds a death for it 8 s at most.
		broadcast(Protocol::Encode(Protocol::KillMove{ a_player.id, move->attacker, move->victim, move->idle }, Protocol::MessageType::kKillMove), true, a_player.key);
	};

	// A grab or throw of a player by an NPC the reporter's game runs: relayed to everyone else. The victim's own game plays it
	// on their player, so it is believed only as a hit is: from the NPC's runner, near the victim. The
	// victim can be the reporter's own player: the others see it on their two copies. Its end is always passed on (the NPC may be dead or someone else's by then): it can only let go of
	// a grab the same player reported.
	const auto handlePlayerGrab = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto grab = Protocol::DecodePlayerGrab(a_data);
		if (!grab) {
			return;
		}
		// The victim's own game won't play a kill move: the runner alone is told, and lets go of it in every game.
		if (grab->over == Protocol::PlayerGrab::REFUSED) {
			const auto runner = playerById(grab->playerId);
			if (grab->victim != a_player.id) {
				refusedOnce(a_player, "word on another player's kill move", std::format("player {}'s", grab->victim));
			} else if (runner && runner->welcomed && runner != &a_player) {
				grab->playerId = a_player.id;
				send(runner->key, Protocol::Encode(*grab, Protocol::MessageType::kPlayerGrab), true);
			}
			return;
		}
		if (grab->blow && !options.rules.creatureKillMoves) {
			refusedOnce(a_player, "kill move on a player", "the host has them off");
			return;
		}
		if (grab->over == 0) {
			const auto victim = playerById(grab->victim);
			if (!victim || !victim->welcomed) {
				return;
			}
			const auto owner = actorOwners.find(grab->attacker);  // a dead NPC has none
			if (owner == actorOwners.end() || owner->second.playerId != a_player.id) {
				refusedOnce(a_player, "grab by an NPC they don't run", std::format("{:08X}", grab->attacker));
				return;
			}
			if (!nearPlayerLately(a_player, *victim, HIT_REACH)) {
				refusedOnce(a_player, "grab far from its victim", std::format("of player {} by {:08X}", victim->id, grab->attacker));
				return;
			}
		}
		grab->playerId = a_player.id;
		broadcast(Protocol::Encode(*grab, Protocol::MessageType::kPlayerGrab), true, a_player.key);
	};

	const auto handleVitals = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto vitals = Protocol::DecodePlayerVitals(a_data);
		if (!vitals || !options.rules.creatureKillMoves) {
			return;
		}
		vitals->playerId = a_player.id;
		broadcast(Protocol::Encode(*vitals, Protocol::MessageType::kPlayerVitals), true, a_player.key);
	};

	const auto handleStatus = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto status = Protocol::DecodePlayerStatus(a_data);
		if (!status) {
			return;
		}
		status->playerId = a_player.id;
		// The session's NPC level and legendary chance follow the players' levels and difficulties: looked at again only
		// when this status brings a new one (a status comes several times a second from each player).
		const bool levelled = !a_player.status || a_player.status->level != status->level || a_player.status->legendaryMult != status->legendaryMult;
		const bool wasDown = a_player.status && a_player.status->downed;
		a_player.status = *status;
		a_player.statusAt = Clock::now();
		a_player.healthTold = !a_player.Loads(a_player.statusAt);
		if (status->downed && !wasDown) {
			a_player.downedAt = a_player.statusAt;
			a_player.downedFor = std::chrono::seconds{ options.rules.Clamped().bleedOutSeconds };  // a down ends under the rules it began with
		} else if (!status->downed && wasDown) {
			groupDown.Up(a_player.id);
		}
		broadcast(Protocol::Encode(*status, Protocol::MessageType::kPlayerStatus), true, a_player.key);
		if (levelled) {
			updateSessionLevel(0);
		}
	};

	// A player's game starts a load (Protocol::Loading): passed on to the others as theirs, reliably, and kept nowhere. The
	// kind and the state's number are the sender's own business (a wrong one holds only that sender's NPCs still, for
	// LoadingNotice::LIMIT at most): not checked against the states this server has had, since the last state before the
	// load can still be on its way here when the notice comes (states are unreliable, the notice is not).
	const auto handleLoading = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto loading = Protocol::DecodeLoading(a_data);
		if (!loading) {
			return;
		}
		endTogether(a_player, 0);
		if (!a_player.hasState || a_player.state.sequence <= loading->lastSequence) {  // else they are back from it already
			a_player.loadAfter = loading->lastSequence;
			a_player.loadAt = Clock::now();
			a_player.healthTold = false;
		}
		loading->playerId = a_player.id;
		broadcast(Protocol::Encode(*loading, Protocol::MessageType::kPlayerLoading), true, a_player.key);
	};

	// What a player rides (Protocol::Ride): passed on as theirs, reliably, and kept for who joins while they ride.
	const auto handleRide = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto ride = Protocol::DecodeRide(a_data);
		if (!ride) {
			return;
		}
		ride->playerId = a_player.id;
		if (ride->seat == Protocol::RideSeat::kNone) {
			a_player.ride.reset();
		} else {
			a_player.ride = *ride;
		}
		broadcast(Protocol::Encode(*ride, Protocol::MessageType::kPlayerRide), true, a_player.key);
	};

	// The session's clock is the host's: the host's own game, else the player here longest.
	const auto handleTime = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const bool named = !a_player.local && clockKeeper && std::ranges::any_of(players, [&](const auto& a_entry) {
			return a_entry.second.welcomed && a_entry.second.id == *clockKeeper;
		});
		for (const auto& [key, other] : players) {
			if (!other.welcomed || key == a_player.key) {
				continue;
			}
			if (other.local > a_player.local) {
				return;  // the host's own game is here: its clock is the session's
			}
			if (other.local == a_player.local && (named ? other.id == *clockKeeper : other.id < a_player.id)) {
				return;
			}
		}
		auto time = Protocol::DecodeWorldTime(a_data);
		if (!time) {
			return;
		}
		time->playerId = a_player.id;
		if (a_player.local) {
			clockPace.Took(a_player.id, *time);
		} else {
			const auto clamped = clockPace.Clamped();
			*time = clockPace.Take(a_player.id, *time, Clock::now());
			if (clockPace.Clamped() != clamped) {
				refusedOnce(a_player, "clock moving on faster than sleeping does", std::format("day {:.2f} hour {:.2f}: the others follow it at most a day in ten minutes",
					time->daysPassed, time->gameHour));
			}
		}
		worldTime = *time;
		broadcast(Protocol::Encode(*time, Protocol::MessageType::kWorldTime), false, a_player.key);
	};

	// How a radio station is in the player's game, and what it plays there if it leads (common/RadioBook.h). Their game says it again
	// every few seconds, so one the event cap dropped is not lost.
	const auto handleRadio = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		// With the shared radio off the Pip-Boys are only written down, for when the host turns it on.
		const auto report = Protocol::DecodeRadioState(a_data);
		if (report && report->kind == Protocol::RadioState::kPipBoy) {
			if (const auto told = pipBoys.Report(a_player.id, *report); told && options.sharedRadio) {
				broadcast(Protocol::Encode(*told, Protocol::MessageType::kRadio), true, a_player.key);
			}
			return;
		}
		if (report && report->kind == Protocol::RadioState::kTape) {
			if (const auto told = tapes.Report(a_player.id, *report, Clock::now()); told && options.sharedRadio) {
				broadcast(Protocol::Encode(*told, Protocol::MessageType::kRadio), true, a_player.key);
			}
			return;
		}
		if (!report || !options.sharedRadio) {
			return;
		}
		std::vector<RadioBook::Word> words;
		if (!radio.Report(a_player.id, a_player.local, *report, Clock::now(), words)) {
			refusedOnce(a_player, "radio station", std::format("{:08X}: they listen to {} already", report->source, Protocol::MAX_RADIO_STATIONS_PER_PLAYER));
			return;
		}
		tellRadio(words);
	};

	const auto handlePing = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		a_player.pingRefused = true;  // until it goes on
		if (!allowEvent(a_player)) {
			return;
		}
		auto ping = Protocol::DecodePing(a_data);
		if (!ping || !a_player.pings.Take(Clock::now())) {
			return;
		}
		a_player.pinged = true;
		a_player.pingAnswered.clear();
		a_player.pingRefused = false;
		ping->playerId = a_player.id;
		broadcast(Protocol::Encode(*ping, Protocol::MessageType::kPinged), true, a_player.key);
	};

	// How the sender sneaks goes to everyone else, named by the server. What an NPC has noticed goes to the one who sneaks
	// alone, and only from the game that runs that NPC, by the server's own book: a word decides their sneak attack.
	const auto flushSneaks = [&](Player& a_player, Clock::time_point a_now) {
		if (a_player.sneakOwed && a_player.sneaks && a_player.sneakSays.Take(a_now)) {
			a_player.sneakOwed = false;
			broadcast(Protocol::Encode(Protocol::Sneak{ Protocol::Sneak::kSelf, a_player.id, *a_player.sneaks, {} }), true, a_player.key);
		}
	};
	const auto handleSneak = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto msg = Protocol::DecodeSneak(a_data);
		if (!msg) {
			return;
		}
		const auto now = Clock::now();
		if (msg->kind == Protocol::Sneak::kSelf) {
			a_player.sneaks = msg->self;
			a_player.sneakOwed = true;
			flushSneaks(a_player, now);
			return;
		}
		const auto to = msg->playerId != a_player.id ? keyOfPlayer(msg->playerId) : 0;
		if (to == 0) {
			return;
		}
		std::erase_if(msg->npcs, [&](const Protocol::SneakSight& a_npc) {
			const auto owner = actorOwners.find(a_npc.refId);
			return owner == actorOwners.end() || owner->second.playerId != a_player.id || deadActors.contains(a_npc.refId) || !a_player.sneakSights.Take(now);
		});
		if (!msg->npcs.empty()) {
			msg->playerId = a_player.id;
			send(to, Protocol::Encode(*msg), true);
		}
	};

	// How his shield stands is said by the game that runs him alone, by the server's own book, and goes to everyone else.
	const auto handleBossShield = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto msg = Protocol::DecodeBossShield(a_data);
		const auto owner = msg ? actorOwners.find(msg->refId) : actorOwners.end();
		if (owner == actorOwners.end() || owner->second.playerId != a_player.id || deadActors.contains(msg->refId)) {
			return;
		}
		broadcast(Protocol::Encode(*msg), true, a_player.key);
	};

	// About the sender's own ping, whoever the message names. What a refused ping means says nothing of the one the others
	// still show; that it is gone does, as the sender shows neither.
	const auto handlePingWord = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto word = Protocol::DecodePingWord(a_data);
		if (word && (word->about != 0 || word->word == Protocol::PingWord::ON_MY_WAY)) {
			// An answer to somebody else's ping: once for each ping that is up. It goes to its sender too, whose game shows it
			// only then, so one that crosses with the ping's end or with the next ping reads the same on every screen.
			const auto pinger = word->about != 0 && word->about != a_player.id && word->word == Protocol::PingWord::ON_MY_WAY ? playerById(word->about) : nullptr;
			if (!pinger || !pinger->pinged || pinger->pingAnswered.contains(a_player.id) || !a_player.pingWords.Take(Clock::now())) {
				return;
			}
			pinger->pingAnswered.insert(a_player.id);
			word->playerId = a_player.id;
			broadcast(Protocol::Encode(*word, Protocol::MessageType::kPingWordOf), true, 0);
			return;
		}
		const bool gone = word && word->word == Protocol::PingWord::GONE;
		if (!word || !a_player.pinged || (a_player.pingRefused && !gone) || !a_player.pingWords.Take(Clock::now())) {
			return;
		}
		a_player.pinged = !gone;
		word->playerId = a_player.id;
		broadcast(Protocol::Encode(*word, Protocol::MessageType::kPingWordOf), true, a_player.key);
	};

	// A line of text chat goes to everyone else in the session, wherever and however they are, and is kept nowhere: not for
	// who joins later, not in the session file, and never in the log.
	const auto handleChat = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto line = Protocol::DecodeChat(a_data);
		if (!line) {
			return;
		}
		line->playerId = a_player.id;
		line->text = ChatRules::Cleaned(line->text);
		if (line->text.empty() || !a_player.chatLines.Take(Clock::now())) {
			return;
		}
		broadcast(Protocol::Encode(*line, Protocol::MessageType::kChat), true, a_player.key);
	};

	// Only an ask counts against what a player may send: an answer and a stop always get through, so nobody is left in one.
	const auto handleTogether = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		const auto message = Protocol::DecodeTogether(a_data);
		const auto now = Clock::now();
		if (!message || (message->word == Protocol::TogetherWord::kAsk && (!allowEvent(a_player) || !a_player.togetherAsks.Take(now)))) {
			return;
		}
		std::vector<TogetherBook::Word> words;
		together.Hear(a_player.id, *message, now, words);
		sayTogether(words, 0);
	};

	// Where a downed player lies and the safe spot their game knows. No budget of its own: a game says it only when it has
	// changed, so one dropped after a stall would stay lost, and taking one is no more than keeping it.
	const auto handleGroupDown = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		if (const auto word = Protocol::DecodeGroupDown(a_data); word && word->kind == Protocol::GroupDown::kOffer) {
			groupDown.Offer(a_player.id, *word);
		}
	};

	// Everybody down, and nobody left to help: each one's own game is told where they start again.
	const auto startGroupAgain = [&](Clock::time_point a_now) {
		if (!options.rules.groupRestart || !options.rules.revive) {
			groupDown.Clear();
			return;
		}
		std::vector<GroupBook::Seen> seen;
		for (const auto& [key, player] : players) {
			if (!player.welcomed || player.kicked) {
				continue;
			}
			GroupBook::Seen one{ .player = player.id, .inWorld = player.hasState && player.status.has_value() };
			const bool      known = player.status && player.healthTold && !player.Loads(a_now);
			one.waiting = known && player.status->downed;
			one.dead = known && !player.status->downed && player.status->health == 0;
			one.away = !known || player.status->menu != Protocol::MenuKind::kNone;
			if (one.waiting) {
				one.left = std::chrono::duration_cast<std::chrono::seconds>(player.downedFor - (a_now - player.downedAt));
			}
			seen.push_back(one);
		}
		for (const auto& start : groupDown.Tick(seen, a_now)) {
			if (const auto to = playerById(start.player)) {
				log(std::format("server: everybody is down: player {} starts again {}", start.player, start.word.spot ? "at a safe spot" : "where they lie"));
				send(to->key, Protocol::Encode(start.word), true);
			}
		}
	};

	// The piece a player holds in workshop mode, passed on to the others as theirs and not kept. It has a budget of its own, as
	// it comes ten times a second while they move it. The end of one that is shown always goes on: it costs nothing to say
	// again, as the next one shown is paid for.
	const auto handlePlacing = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		auto word = a_player.welcomed ? Protocol::DecodePlacing(a_data) : std::nullopt;
		if (!word || (a_player.placingSequence && !Protocol::IsNewerSequence(word->sequence, *a_player.placingSequence))) {
			return;
		}
		const bool ends = word->base == 0;
		if (ends ? !a_player.placing : !a_player.placings.Take(Clock::now())) {
			return;
		}
		a_player.placingSequence = word->sequence;
		const bool turns = std::exchange(a_player.placing, !ends) == ends;  // the first word of a piece, or its end
		word->playerId = a_player.id;
		broadcast(Protocol::Encode(*word), turns, a_player.key);
	};

	const auto handleVehicle = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		auto word = a_player.welcomed ? Protocol::DecodeVehicle(a_data) : std::nullopt;
		if (!word || (a_player.vehicle && !Protocol::IsNewerSequence(word->sequence, a_player.vehicle->sequence))) {
			return;
		}
		if (word->base == 0 ? !a_player.vehicle || a_player.vehicle->base == 0 : !a_player.vehicles.Take(Clock::now())) {
			return;  // (the end of one always gets through, once)
		}
		word->playerId = a_player.id;
		a_player.vehicle = *word;
		a_player.vehicleAt = Clock::now();
		broadcast(Protocol::Encode(*word), true, a_player.key);
	};

	// The name a player asked for last (pendingName) becomes theirs and is told to the others, two a second at most:
	// one that comes sooner waits for the tick that may send it, so the last name sent is always the one that stays,
	// even when the network brings two of a game's once-a-second changes together. A flood costs the others two
	// renames a second. A name that cleans to the one they have already changes nothing.
	const auto flushRename = [&](Player& a_player, Clock::time_point a_now) {
		if (!a_player.welcomed || !a_player.pendingName || a_now - a_player.lastRename < RENAME_INTERVAL) {
			return;
		}
		auto name = *std::exchange(a_player.pendingName, std::nullopt);
		if (name == a_player.name) {
			return;
		}
		a_player.lastRename = a_now;
		a_player.name = std::move(name);
		log(std::format("server: player {} renamed", a_player.id));  // never the name: the log is public
		broadcast(Protocol::Encode(Protocol::Rename{ a_player.id, a_player.name }, Protocol::MessageType::kRenamed), true, a_player.key);
	};

	// Their name changed (a joiner named their new character in the opening after connecting): cleaned as a hello's
	// name is, kept for later joiners' welcomes, and told to the others (flushRename).
	const auto handleRename = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto rename = Protocol::DecodeRename(a_data);
		if (!rename) {
			return;
		}
		a_player.pendingName = Name::Shown(rename->name, a_player.id);
		flushRename(a_player, Clock::now());
	};

	const auto handleActivation = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto activation = Protocol::DecodeActivation(a_data);
		if (!activation) {
			return;
		}
		activation->playerId = a_player.id;
		if (!Protocol::IsRuntimeRef(activation->refId)) {
			broadcast(Protocol::Encode(*activation, Protocol::MessageType::kActivation), true, a_player.key);
			return;
		}
		// A press on a copy of someone's built piece (src/game/BuiltUse.h), named by the key the session keeps the piece
		// under: to the builder's game alone, which presses its own piece. Never one of the sender's own (their game uses
		// it itself), one the session doesn't keep as built, or one of another world of the builder's (WorkshopStore::
		// BuilderFor names it so to them: their game has nothing of it).
		const auto key = activation->builder;
		if (key == Protocol::BUILT_ELSEWHERE || WorkshopStore::PlayerOf(key) == a_player.id || !workshop.Built().contains({ key, activation->refId })) {
			return;
		}
		Player* const builder = playerById(WorkshopStore::PlayerOf(key));
		if (!builder || !builder->welcomed) {
			return;
		}
		activation->builder = workshop.BuilderFor({ key, activation->refId }, builder->id, builder->characterKnown ? drops.CharacterOf(builder->id) : 0);
		if (activation->builder != builder->id) {
			return;
		}
		send(builder->key, Protocol::Encode(*activation, Protocol::MessageType::kActivation), true);
	};

	// The open state of a player's own switches and built doors: passed on as theirs, and not kept (their game sends all of
	// them again when someone joins, and now and then). Their copies in each other game are set so (src/game/BuiltUse.h).
	const auto handleBuiltStates = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto states = Protocol::DecodeBuiltStates(a_data);
		if (!states) {
			return;
		}
		relayOwnPieces(a_player, *states, Protocol::MessageType::kBuiltStates);
	};

	// The animation a player's own built machines were last given: passed on as theirs, and not kept, as their states are.
	const auto handleBuiltAnims = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto anims = Protocol::DecodeBuiltAnims(a_data);
		if (!anims) {
			return;
		}
		relayOwnPieces(a_player, *anims, Protocol::MessageType::kBuiltAnims);
	};

	// A loose object in the player's hands (ObjectMovers: the first grab wins). Refused, they are told who holds it, so
	// their game lets go of its copy. Unreliable, on a budget of its own: a game sends 15 a second while holding.
	const auto handleObjectHold = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		const auto now = Clock::now();
		a_player.rate.Roll(now);
		if (++a_player.rate.objectHolds > Protocol::HOLDS_PER_SECOND) {
			return;
		}
		auto hold = Protocol::DecodeObjectHold(a_data);
		if (!hold) {
			return;
		}
		hold->playerId = a_player.id;
		switch (objectMovers.Hold(*hold, a_player.id, now)) {
		case ObjectMovers::Verdict::kRelay:
			broadcast(Protocol::Encode(*hold, Protocol::MessageType::kObjectHeld), false, a_player.key);
			break;
		case ObjectMovers::Verdict::kRefused:
			if (const auto holder = objectMovers.Holder(hold->refId, now)) {
				send(a_player.key, Protocol::Encode(*holder, Protocol::MessageType::kObjectHeld), true);
			}
			break;
		case ObjectMovers::Verdict::kDropped:
			break;
		}
	};

	// An object the player let go of, or that came to rest after they moved it: to the others, unless another player
	// moves it now (ObjectMovers). A joiner's budget (kept across rejoining) bounds a flood of made-up ones. Where it came
	// to rest is kept (objectPlaces), for a game that loads it later. An object the session has no place for yet takes one
	// from the player's share: a full Places forgets the one moved longest ago, so past it a joiner's made-up objects
	// would push out the host's. Theirs past it still go to the others, as a door's state does.
	// A rest refused for another player's (two games claimed one rest: a friend stood in the pile a grenade threw about,
	// and their copy went on moving after the first rest placed it) is answered with the first player's rest, to this
	// player alone, so their copy goes where the session has it; one refused for a hold is answered as a refused grab is.
	const auto handleObjectRest = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto rest = Protocol::DecodeObjectRest(a_data);
		const auto now = Clock::now();
		if (!rest || !budgetOf(a_player).objectRests.Take(now)) {
			return;
		}
		rest->playerId = a_player.id;
		switch (objectMovers.Rest(*rest, a_player.id, now)) {
		case ObjectMovers::Verdict::kRelay:
			broadcast(Protocol::Encode(*rest, Protocol::MessageType::kObjectRested), true, a_player.key);
			if (rest->kind != Protocol::ObjectRestKind::kRest || pickedUp.contains(rest->refId)) {
				return;
			}
			// Only an object this player's share has not paid for before is charged: one the table forgot (a full Places
			// drops the one moved longest ago, and a grenade's blast adds dozens) comes back for nothing.
			if (!objectPlaces.Find(rest->refId)) {
				auto& budget = budgetOf(a_player);
				if (!a_player.local && !budget.placedObjects.contains(rest->refId)) {
					if (!withinShare(a_player, kObjectPlaces)) {
						return;
					}
					budget.placedObjects.insert(rest->refId);
					++budget.added[kObjectPlaces];
				}
			}
			objectPlaces.Rested(*rest);
			touched();
			break;
		case ObjectMovers::Verdict::kRefused:
			if (rest->kind != Protocol::ObjectRestKind::kRest) {
				break;
			}
			if (const auto theirs = objectMovers.LastRest(rest->refId, now)) {
				send(a_player.key, Protocol::Encode(*theirs, Protocol::MessageType::kObjectRested), true);
			} else if (const auto holder = objectMovers.Holder(rest->refId, now)) {
				send(a_player.key, Protocol::Encode(*holder, Protocol::MessageType::kObjectHeld), true);
			}
			break;
		case ObjectMovers::Verdict::kDropped:
			break;
		}
	};

	const auto handleExplosion = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto explosion = Protocol::DecodeExplosion(a_data);
		if (!explosion) {
			return;
		}
		// Only near where the reporter is, or near another player in the same space: an explosion an NPC of the reporter's
		// game set off far from its own player but beside a friend's hurts that friend in their game alone (only a player's
		// own game deals their blows), so the reporter sends it wherever any player could be hit (WeaponFire's
		// NearestPlayer). Far from everyone it is no report: one is otherwise a way to set off anything anywhere. A player
		// who hasn't said where they are yet is near nothing. (Each game also judges the explosion itself: WeaponFire's
		// ApplyExplosion.)
		const auto now = Clock::now();
		if (!a_player.hasState) {
			return;
		}
		const auto near = [&](const Player& a_near, bool a_sameSpace) {
			if (!a_near.hasState || (a_sameSpace && (a_near.state.cell != explosion->cell || a_near.state.worldspace != explosion->worldspace))) {
				return false;
			}
			const float dx = explosion->x - a_near.state.x;
			const float dy = explosion->y - a_near.state.y;
			const float dz = explosion->z - a_near.state.z;
			return dx * dx + dy * dy + dz * dz <= EXPLOSION_RANGE * EXPLOSION_RANGE;  // NaN fails
		};
		if (!near(a_player, false) && std::ranges::none_of(players, [&](const auto& a_entry) { return a_entry.first != a_player.key && a_entry.second.welcomed && near(a_entry.second, true); })) {
			return;
		}
		if (!a_player.local) {
			if (!budgetOf(a_player).rates.explosions.Take(now) || !joinersExplosions.Take(now)) {
				auto& budget = budgetOf(a_player);
				++budget.explosionsDropped;
				if (now - budget.explosionsLogged >= BUDGET_LOG_INTERVAL) {
					budget.explosionsLogged = now;
					log(std::format("server: player {} reports explosions faster than anyone throws; dropping them until their budget refills ({} dropped since the last such line)", a_player.id, std::exchange(budget.explosionsDropped, 0)));
				}
				return;
			}
		}
		explosion->playerId = a_player.id;
		broadcast(Protocol::Encode(*explosion, Protocol::MessageType::kExplosion), true, a_player.key);  // reliable: see EXPLOSION_RANGE
	};

	// Whether a spot is within a_range of where the player last said they were, in the same interior cell or worldspace. A
	// player who hasn't said where they are yet is near nothing.
	const auto nearPlayer = [](const Player& a_player, std::uint32_t a_cell, std::uint32_t a_worldspace, float a_x, float a_y, float a_z, float a_range) {
		if (!a_player.hasState || a_player.state.cell != a_cell || a_player.state.worldspace != a_worldspace) {
			return false;
		}
		const float dx = a_x - a_player.state.x;
		const float dy = a_y - a_player.state.y;
		const float dz = a_z - a_player.state.z;
		return dx * dx + dy * dy + dz * dz <= a_range * a_range;  // NaN fails
	};

	// Destructible objects the player's game damaged past a stage (a car they shot, a barrel their grenade blew). The
	// session keeps each one's lowest health and destroyed for good; only news is relayed (one a friend's report already
	// took further is dropped), so a wreck is never mended and the same stage never comes twice. Each new object takes a
	// place in the table, and from the player's share. Its explosion goes with it whoever reports it, with no window after
	// a shot and the explosion budget not spent: each game sets its own off with the stage, and deals its blows on the
	// NPCs it runs, so a stage passed on without it was a blow dealt nowhere (docs/DESIGN.md, "Who sets off an
	// explosion"). A generous budget of its own (STAGE_EXPLOSIONS_PER_SECOND) bounds only a broken or modified game. A
	// stage comes once in the session, for an object near its reporter (each game's copy of a burning car burns on its
	// own, so a friend who never shot can pass a stage first).
	const auto handleDestruction = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeDestructions(a_data);
		if (!report || !a_player.hasState) {
			return;
		}
		const auto now = Clock::now();
		Protocol::Destructions relayed{ a_player.id, {} };
		for (const auto& entry : report->entries) {
			// Only an object near where the reporter is (where the session first heard it stands, once it has): a report
			// is otherwise a way to wreck any car, and set it off, at anyone.
			auto       it = destructions.find(entry.refId);
			const bool placed = it != destructions.end() && (it->second.cell != 0 || it->second.worldspace != 0);
			const auto& at = placed ? it->second : entry;
			if (!nearPlayer(a_player, at.cell, at.worldspace, at.x, at.y, at.z, DESTRUCTION_RANGE)) {
				continue;
			}
			if (it == destructions.end()) {
				if (destructions.size() >= maxWorldEntries || !withinShare(a_player, kDestructions)) {
					continue;
				}
				++budgetOf(a_player).added[kDestructions];
				noteFill(kDestructions, destructions.size() + 1);
				it = destructions.emplace(entry.refId, Protocol::Destruction{ entry.refId, entry.health, entry.destroyed, false, entry.cell, entry.worldspace, entry.x, entry.y, entry.z }).first;
			} else {
				auto& stored = it->second;
				const bool lower = entry.health < stored.health;
				const bool newlyDestroyed = entry.destroyed && !stored.destroyed;
				if (!placed) {
					// Known from the session file, which keeps no positions: where it stands from now on.
					stored.cell = entry.cell, stored.worldspace = entry.worldspace, stored.x = entry.x, stored.y = entry.y, stored.z = entry.z;
				}
				if (!lower && !newlyDestroyed) {
					continue;
				}
				stored.health = (std::min)(stored.health, entry.health);
				stored.destroyed = stored.destroyed || entry.destroyed;
			}
			touched();
			auto out = it->second;
			out.explode = entry.explode && (a_player.local || budgetOf(a_player).rates.stageExplosions.Take(now));
			relayed.entries.push_back(out);
		}
		if (!relayed.entries.empty()) {
			broadcast(Protocol::Encode(relayed, Protocol::MessageType::kDestructions), true, a_player.key);
		}
	};

	// A world trap spent in the reporter's game (TrapState): kept, first come first kept (a take still replaces a disarm),
	// and passed on to everyone else live, so each game whose copy is still armed sets it off there. Only one near where
	// the reporter is (where the session has it, once it has it): a report is otherwise a way to set off any mine at
	// anyone. One taken or disarmed is one the reporter stood at. (Each game judges it again: TrapRules::Live, from where
	// the trap and the reporter's stand-in are there.)
	const auto handleTrap = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto trap = Protocol::DecodeTrapState(a_data);
		if (!trap || !a_player.hasState) {
			return;
		}
		const auto  known = traps.find(trap->refId);
		const auto& at = known != traps.end() ? known->second : *trap;
		const float reach = trap->state == Protocol::TrapState::kFired ? TRAP_RANGE : TRAP_REACH;
		if (!nearPlayer(a_player, at.cell, at.worldspace, at.x, at.y, at.z, reach)) {
			return;
		}
		if (!Protocol::TrapSupersedes(trap->state, known != traps.end() ? std::optional{ known->second.state } : std::nullopt)) {
			return;
		}
		if (known == traps.end()) {
			if (traps.size() >= maxWorldEntries || !withinShare(a_player, kTraps)) {
				return;
			}
			++budgetOf(a_player).added[kTraps];
			noteFill(kTraps, traps.size() + 1);
		} else {
			trap->cell = at.cell, trap->worldspace = at.worldspace, trap->x = at.x, trap->y = at.y, trap->z = at.z;  // where it is stays where it was
		}
		trap->playerId = a_player.id;
		traps[trap->refId] = *trap;
		touched();
		broadcast(Protocol::Encode(Protocol::TrapStates{ true, { *trap } }), true, a_player.key);
	};

	const auto handleLine = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		const auto now = Clock::now();
		if (!allowEvent(a_player) || now - budgetOf(a_player).lastLine < std::chrono::milliseconds(250)) {
			return;
		}
		auto line = Protocol::DecodeLine(a_data);
		if (!line) {
			return;
		}
		// A spawn's line comes from the game that shares it (protocol 63, src/game/Encounters.h): one naming another
		// player's spawn, or one the server doesn't hold, is dropped, so no game is made to play a line at an NPC of its own.
		if (Protocol::IsSpawnRef(line->speaker)) {
			const auto spawn = spawns.find(line->speaker);
			if (spawn == spawns.end() || spawn->second.playerId != a_player.id) {
				return;
			}
		}
		budgetOf(a_player).lastLine = now;
		line->playerId = a_player.id;
		broadcast(Protocol::Encode(*line, Protocol::MessageType::kLineSpoken), true, a_player.key);
	};

	const auto handleXp = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto gain = Protocol::DecodeXpGain(a_data);
		if (!gain) {
			return;
		}
		// Only as far as kills the session took from them cover it (common/XpBook.h); the account is kept across a reconnect:
		// leaving and coming back doesn't refill it.
		auto&       account = budgetOf(a_player).xp;
		const float requested = gain->xp;
		const float droppedBefore = account.Dropped();
		gain->xp = account.Report(requested, Clock::now());
		if (account.Dropped() > droppedBefore) {
			refusedOnce(a_player, "kill XP past their kills or its pace", std::format("{:.0f} XP reported, {:.0f} passed on, {:.0f} kept for kills to come",
				requested, gain->xp, account.Pending()));
		}
		if (gain->xp < 1.0f) {
			return;
		}
		gain->playerId = a_player.id;
		broadcast(Protocol::Encode(*gain, Protocol::MessageType::kPartyXp), true, a_player.key);
	};

	// Map markers: only what's new to the session is passed on, and only what a game in play could have found. The server
	// has no game data, so it can't tell a map marker from another reference: each game applies only references that are
	// map markers there (MapShare's ApplyNow). What it checks: the reporter's game is in the world (it said where it is; a
	// game reports only while it plays), each reference is of a plugin the session has, and a joiner adds new places and
	// flags at play's pace and up to their share (MARKER_BURST, Protocol::MAX_MARKERS_PER_PLAYER).
	const auto handleMarkers = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto found = Protocol::DecodeMarkers(a_data);
		if (!found) {
			return;
		}
		if (!a_player.hasState) {
			refusedOnce(a_player, "map markers before their game said where they are", std::format("{} marker(s)", found->markers.size()));
			return;
		}
		const auto             now = Clock::now();
		auto&                  budget = budgetOf(a_player);
		Protocol::MarkersFound news{ a_player.id, {} };
		for (const auto& marker : found->markers) {
			const auto it = markers.find(marker.refId);
			const bool known = it != markers.end();
			if (known && (marker.flags & ~it->second) == 0) {
				continue;  // nothing new: costs nothing
			}
			if (!known && markers.size() >= Protocol::MAX_SESSION_MARKERS) {
				continue;
			}
			if (!ofSessionPlugin(marker.refId)) {
				refusedOnce(a_player, "map marker of a plugin the session doesn't have", std::format("{:08X}", marker.refId));
				continue;
			}
			if (!a_player.local) {
				if (!known && budget.markersAdded >= Protocol::MAX_MARKERS_PER_PLAYER) {
					refusedOnce(a_player, "map markers past their share", std::format("{:08X} (they added {} this run)", marker.refId, budget.markersAdded));
					continue;
				}
				if (!spend(a_player, &RateBudget::markers, now)) {
					refusedOnce(a_player, "map markers past their budget", std::format("{:08X} (and any more until it refills)", marker.refId));
					continue;
				}
				budget.markersAdded += known ? 0 : 1;
			}
			auto& flags = markers[marker.refId];
			flags |= marker.flags;
			touched();
			news.markers.push_back({ marker.refId, flags });
		}
		if (!news.markers.empty()) {
			broadcast(Protocol::Encode(news, Protocol::MessageType::kMarkersFound), true, a_player.key);
		}
	};

	// Voice goes to everyone else; each listener sets the volume by distance.
	const auto handleVoice = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		a_player.rate.Roll(Clock::now());
		a_player.rate.voiceBytes += static_cast<int>(a_data.size());
		if (a_player.rate.voiceBytes > MAX_VOICE_BYTES_PER_SECOND) {
			return;
		}
		auto voice = Protocol::DecodeVoice(a_data);
		if (!voice) {
			return;
		}
		voice->playerId = a_player.id;
		broadcast(Protocol::Encode(*voice, Protocol::MessageType::kVoiceRelay), false, a_player.key);
	};

	// Friends' logs in one bug report (common/ReportBook.h).
	const auto sayReports = [&](const std::vector<ReportBook::Word>& a_words) {
		for (const auto& word : a_words) {
			if (const auto to = playerById(word.to); to && to->welcomed) {
				send(to->key, Protocol::Encode(word.answer), true);
			}
		}
	};

	const auto handleAskReports = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player) || !Protocol::DecodeReportAsk(a_data)) {
			return;
		}
		const auto now = Clock::now();
		auto&      last = budgetOf(a_player).reportAskAt;
		if (reports.Open() || (last && now - *last < ReportBook::ASK_EVERY)) {
			send(a_player.key, Protocol::Encode(Protocol::ReportAnswer{ 0, a_player.id, Protocol::ReportWord::kRefused }), true);
			return;
		}
		last = now;
		std::vector<ReportBook::Friend> friends;
		for (auto& [key, other] : players) {
			if (other.welcomed && !other.kicked && other.id != a_player.id) {
				const auto& no = budgetOf(other).reportNoAt;
				friends.push_back({ other.id, no && now - *no < ReportBook::NO_HOLDS });
			}
		}
		std::vector<ReportBook::Word> words;
		const auto                    ask = reports.Ask(a_player.id, friends, now, words);
		log(std::format("Bug report mark {}, asked by player {}", ask, a_player.id));
		for (const auto& [key, other] : players) {
			if (other.welcomed && !other.kicked) {
				send(key, Protocol::Encode(Protocol::ReportAsked{ ask, a_player.id, reports.Asks(other.id) }), true);
			}
		}
		sayReports(words);
	};

	const auto handleReportAnswer = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto answer = Protocol::DecodeReportAnswer(a_data);
		if (!answer) {
			return;
		}
		const auto                    now = Clock::now();
		std::vector<ReportBook::Word> words;
		if (reports.Answer(a_player.id, *answer, now, words) && answer->word == Protocol::ReportWord::kNo) {
			budgetOf(a_player).reportNoAt = now;
		}
		sayReports(words);
	};

	// Own budget (the book's): only the one player whose turn it is may send any, and nothing of it is kept.
	const auto handleReportPiece = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed || !reports.Sends(a_player.id)) {
			return;
		}
		auto                          piece = Protocol::DecodeReportPiece(a_data);
		std::vector<ReportBook::Word> words;
		if (const auto to = reports.Piece(a_player.id, piece ? &*piece : nullptr, Clock::now(), words); to != 0) {
			if (const auto asker = playerById(to)) {
				piece->playerId = a_player.id;
				send(asker->key, Protocol::Encode(*piece), true);
			}
		}
		sayReports(words);
	};

	const auto handleRevive = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto revive = Protocol::DecodeRevive(a_data);
		if (!revive || revive->playerId == a_player.id) {
			return;
		}
		// A friend helps up a player whose game said they are down, from beside them (HELP_UP_REACH). Each help-up uses one of
		// the downed player's revives (the host's rules), so one from anywhere else, or of a player who isn't down, is
		// refused: else a modified game could use them all up from across the map.
		const auto downed = playerById(revive->playerId);
		if (!downed || !downed->welcomed) {
			return;
		}
		if (!downed->status || !downed->status->downed) {
			refusedOnce(a_player, "help-up of a player who isn't down", std::format("player {}", downed->id));
			return;
		}
		if (!nearPlayerLately(a_player, *downed, HELP_UP_REACH)) {
			refusedOnce(a_player, "help-up from far away", std::format("player {}", downed->id));
			return;
		}
		send(downed->key, Protocol::Encode(Protocol::Revive{ a_player.id }, Protocol::MessageType::kRevived), true);
	};

	const auto handleQuestDone = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto done = Protocol::DecodeQuestDone(a_data);
		if (!done || !Protocol::IsShareableRef(done->quest)) {
			return;  // a game's own runtime quest is in no other game
		}
		// A completion is told once, at the pace quests are completed: the same quest again soon is a repeat.
		auto&      budget = budgetOf(a_player);
		const auto now = Clock::now();
		if (const auto it = budget.questDoneAt.find(done->quest); it != budget.questDoneAt.end() && now - it->second < QUEST_DONE_AGAIN) {
			refusedOnce(a_player, "quest completed again", std::format("{:08X}", done->quest));
			return;
		}
		if (!budget.questDones.Take(now)) {
			refusedOnce(a_player, "quests completed faster than play completes them", std::format("{:08X}", done->quest));
			return;
		}
		if (budget.questDoneAt.size() >= MAX_QUEST_DONES_KEPT) {
			std::erase_if(budget.questDoneAt, [&](const auto& a_entry) { return now - a_entry.second >= QUEST_DONE_AGAIN; });
			if (budget.questDoneAt.size() >= MAX_QUEST_DONES_KEPT) {
				budget.questDoneAt.clear();
			}
		}
		budget.questDoneAt[done->quest] = now;
		done->playerId = a_player.id;
		broadcast(Protocol::Encode(*done, Protocol::MessageType::kQuestDone), true, a_player.key);
	};

	// A shared quest reward our player's game claimed (RewardBook): kept for the run and sent to everyone else here now, once;
	// one who joins later gets it with their welcome. The same line or stage from another player within
	// RewardBook::SAME_TURN_IN is refused: both turned it in at once, and each game gave its own.
	const auto handleQuestReward = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto report = Protocol::DecodeQuestReward(a_data);
		if (!report) {
			return;
		}
		const auto          who = RewardBook::Who(a_player.helloId, a_player.id);
		const auto          now = Clock::now();
		RewardBook::Claimed reward{ report->kind, report->quest, report->source, report->xp, report->items };
		// What no honest turn-in gives, a stage's reward for a stage their game never said it did, or rewards at a pace no
		// turn-ins come at (RewardBook::Gate): refused, and nobody is sent it.
		if (const auto doubt = rewardGate.Check(who, reward, now); doubt != RewardBook::Doubt::kNone) {
			refusedOnce(a_player, std::format("quest reward ({})", RewardBook::Why(doubt)),
				std::format("{:08X} {} {}, {} item(s), {} XP", report->quest, report->kind == Protocol::RewardKind::kLine ? "line" : "stage", report->source, report->items.size(), report->xp));
			return;
		}
		const auto [entry, refusal] = rewardLedger.Add(a_player.id, who, reward, now);
		if (entry) {
			rewardGate.Took(who, reward, now);
		}
		if (!entry) {
			log(std::format("server: player {}'s reward ({:08X} {} {}) refused: {}", a_player.id, report->quest, report->kind == Protocol::RewardKind::kLine ? "line" : "stage",
				report->source, refusal == RewardBook::Ledger::Refusal::kRepeat ? "they reported it already" : "another player turned the same in just before"));
			return;
		}
		log(std::format("server: player {} turned in {:08X} ({} {}): reward {}, {} item(s), {} XP", a_player.id, report->quest, report->kind == Protocol::RewardKind::kLine ? "line" : "stage",
			report->source, entry->id, report->items.size(), report->xp));
		const auto packet = Protocol::Encode(Protocol::QuestReward{ entry->id, a_player.id, report->kind, report->quest, report->source, report->xp, report->items, rewardLedger.Run() },
			Protocol::MessageType::kQuestReward);
		const auto id = entry->id;
		for (const auto& [key, other] : players) {
			if (other.welcomed && key != a_player.key) {
				send(key, packet, true);
				rewardLedger.Sent(id, RewardBook::Who(other.helloId, other.id), Clock::now());
			}
		}
	};

	// The plan is whole: the stages of its quests an earlier run of the session kept count again, and go to everyone here.
	const auto takeUpStoryStages = [&] {
		std::vector<Protocol::QuestStage> back;
		std::erase_if(storyStagesKept, [&](const Protocol::QuestStage& a_stage) {
			if (stories.Judge(a_stage.quest, questOf(a_stage.quest), a_stage.stage, true) != StageAuthority::Refusal::kNone) {
				return false;
			}
			if (questStages.size() < maxWorldEntries && questStageKeys.insert(questKey(a_stage)).second) {
				questStages.push_back(a_stage);
				back.push_back(a_stage);
			}
			return true;
		});
		if (!back.empty()) {
			log(std::format("server: {} stage(s) of quest mods' stories kept from an earlier run of the session count again", back.size()));
		}
		// An official add-on's (Vault-Tec Workshop's) went out with the welcome, before the plan. The games here then, the host's
		// among them, knew the quest for each player's own and let its stages go, so they are told again. One done already is
		// done no second time there.
		const auto told = back.size();
		for (const auto& stage : back) {
			storyStagesTold.insert(questKey(stage));
		}
		for (const auto& stage : questStages) {
			if (const auto* quest = stories.Find(stage.quest); quest && (quest->flags & Protocol::StoryQuest::kOverRows) == 0 && storyStagesTold.insert(questKey(stage)).second) {
				back.push_back(stage);
			}
		}
		if (back.empty()) {
			return;
		}
		if (back.size() > told) {
			log(std::format("server: {} stage(s) the session had before the plan are told again now it shares their quests", back.size() - told));
		}
		Protocol::ForEachChunk(back, Protocol::WORLD_STATE_CHUNK, [&](auto a_first, auto a_last, bool) {
			Protocol::WorldState world;
			world.containerFirstIndex = static_cast<std::uint32_t>(containerChanges.size());
			world.questStages.assign(a_first, a_last);
			broadcast(Protocol::Encode(world), true, 0);
		});
	};

	// The plan is whole: what the session has of its quests may have been done in another version of their mod, where the numbers
	// may stand for something else. That is set aside, and what was set aside of the version played now counts again
	// (StoryBook::Turn). Where nobody can say in which version stages were done, they are dropped. Not a moment before the plan
	// is whole: one half sent, by a player who leaves, changes nothing. Everyone is
	// told how many began afresh.
	const auto turnStories = [&] {
		std::uint16_t afresh = 0;
		std::vector<std::uint32_t> changed;  // a quest of each plugin that is another version now
		for (const auto& quest : stories.Quests()) {
			const auto is = stories.VersionIs(quest);
			if (is == StoryBook::Is::kSame) {
				continue;
			}
			std::vector<Protocol::QuestStage> old;
			const auto take = [&](std::vector<Protocol::QuestStage>& a_from, bool a_told) {
				std::erase_if(a_from, [&](const Protocol::QuestStage& s) {
					if (s.quest != quest.quest) {
						return false;
					}
					if (a_told) {
						questStageKeys.erase(questKey(s));
						storyStagesTold.erase(questKey(s));
					}
					old.push_back(s);
					return true;
				});
			};
			take(storyStagesKept, false);
			if (is == StoryBook::Is::kChanged) {
				if (std::ranges::none_of(changed, [&](std::uint32_t a_other) { return FormIds::SamePlugin(a_other, quest.quest); })) {
					changed.push_back(quest.quest);
				}
				take(questStages, true);
				storyPicksTold.erase(quest.quest);
			}
			const auto  stages = old.size();
			const auto* picks = stories.Picks(quest.quest);
			const bool  picked = picks && !picks->fills.empty();
			const auto turned = stories.Turn(quest, std::move(old));
			++revision;
			for (const auto& gone : turned.forgotten) {
				log(std::format("server: {:08X}: {} stage(s){} of an older version set aside are forgotten, as more versions' were set aside than are kept", gone.quest, gone.stages.size(),
					gone.picks.fills.empty() ? "" : " and the picks"));
			}
			if (is == StoryBook::Is::kUnknown) {
				if (stages != 0) {
					log(std::format("server: {:08X} is of a session file that doesn't say which version its stages are of: {} stage(s) the session had of it are dropped", quest.quest, stages));
					++afresh;
				}
				continue;
			}
			if (turned.aside) {
				log(std::format("server: {:08X} is another version's than when the session was last played: {} stage(s){} the session had of it are set aside until that version is back", quest.quest, stages, picked ? " and the picks" : ""));
			}
			if (turned.back) {
				log(std::format("server: {:08X} is of a version the session was played in before: {} stage(s){} set aside then count again", quest.quest, turned.back->stages.size(),
					turned.back->picks.fills.empty() ? "" : " and the picks"));
				storyStagesKept.insert(storyStagesKept.end(), turned.back->stages.begin(), turned.back->stages.end());
			} else if (turned.aside) {
				++afresh;
			}
		}
		// The dead creatures of such a plugin's quests, in the plan or not: the alias one is listed under may be someone else's
		// in this version, and a game would kill whoever its quest makes there (QuestAliasDeaths.h). Let go for good, not set
		// aside: at worst one stands alive again.
		if (const auto dead = questAliasDeaths.Forget([&](std::uint32_t a_quest) {
				return std::ranges::any_of(changed, [&](std::uint32_t a_other) { return FormIds::SamePlugin(a_other, a_quest); });
			});
			dead != 0) {
			++revision;
			log(std::format("server: {} dead creature(s) of quests are off the session's list, as their mod is another version's than when they died", dead));
			tellAliasDeaths();
		}
		if (afresh != 0) {
			broadcast(Protocol::Encode(Protocol::StoryOffer{ afresh }, Protocol::MessageType::kStoryAsk), true, 0);
		}
		for (const auto& picks : stories.AllPicks()) {
			if (stories.Find(picks.quest) && storyPicksTold.insert(picks.quest).second) {
				broadcast(Protocol::Encode(picks, Protocol::MessageType::kStoryPicks), true, 0);
			}
		}
	};

	// One quest of the host's plan of quest mods' stories: kept, and told to everyone else as it comes.
	const auto handleStoryPlan = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		// A plan goes out at once, up to more quests than a second's events: its maker's isn't cut short. It is one plan an ask
		// (StoryBook::Take), and what is refused counts as an event of theirs like any.
		if (!a_player.welcomed || (!a_player.local && !stories.Makes(a_player.id) && !allowEvent(a_player))) {
			return;
		}
		auto quest = Protocol::DecodeStoryQuest(a_data);
		if (!quest) {
			return;
		}
		if (const auto took = stories.Take(*quest, questOf(quest->quest).plugin, a_player.local, a_player.id); took != StoryBook::Took::kYes) {
			static_cast<void>(stories.Makes(a_player.id) && allowEvent(a_player));
			refusedOnce(a_player, std::format("story plan ({})", StoryBook::Why(took)), std::format("{:08X}, {} of {}", quest->quest, quest->index + 1, quest->count));
			return;
		}
		quest->plan = stories.Number();  // every game counts its own plans from 1
		if (quest->IsEnd()) {
			const auto who = a_player.local ? std::string{ "the host" } : std::format("player {}", a_player.id);
			log(quest->count == 0 ? std::format("server: {} shares no quest mods' stories", who) : std::format("server: {} shares {} quest(s) of other plugins", who, quest->count));
		}
		// As the book took it, which leaves out what no rules file may change.
		const auto* taken = quest->IsEnd() ? nullptr : stories.Find(quest->quest);
		if (taken && taken->stages.size() != quest->stages.size()) {
			log(std::format("server: {} stage(s) of {:08X} in the plan are none a rules file may change, and are left out of it", quest->stages.size() - taken->stages.size(), quest->quest));
		}
		broadcast(Protocol::Encode(taken ? *taken : *quest, Protocol::MessageType::kStoryPlan), true, a_player.key);
		if (quest->IsEnd() && quest->count != 0) {
			turnStories();
			takeUpStoryStages();
		}
	};

	// Their game would make the plan (kStoryOffer): only where no game hosts, and asked in turn (the tick).
	const auto handleStoryOffer = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (allowEvent(a_player) && options.hostIdentity == 0 && options.sharedStory && Protocol::DecodeStoryOffer(a_data)) {
			stories.Offer(a_player.id);
		}
	};

	// The places and people a planned quest picked in the game that started it, or a game's question whether it may pick. The first
	// set is everyone's; one who comes later with another, or with a question, is told that one.
	const auto handleStoryPicks = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		const auto picks = Protocol::DecodeStoryPicks(a_data);
		if (!picks) {
			return;
		}
		const auto took = stories.TakePicks(*picks, a_player.id);
		if (took == StoryBook::Picked::kRefused) {
			refusedOnce(a_player, "story picks (not those of a quest of the host's plan that runs once)", std::format("{:08X}", picks->quest));
			return;
		}
		const auto packet = Protocol::Encode(*stories.Picks(picks->quest), Protocol::MessageType::kStoryPicks);
		if (took == StoryBook::Picked::kOther) {
			send(a_player.key, packet, true);
			return;
		}
		if (took == StoryBook::Picked::kKept) {
			++revision;  // saved with the session
		}
		log(took == StoryBook::Picked::kKept ? std::format("server: player {}'s picks for quest {:08X} are everyone's", a_player.id, picks->quest) :
											   std::format("server: player {} picks for quest {:08X}", a_player.id, picks->quest));
		storyPicksTold.insert(picks->quest);
		broadcast(packet, true, a_player.key);
		send(a_player.key, packet, true);
	};

	// A planned story's scene or line takes a player somewhere: told to the others, who go with them (each game judges when).
	const auto handleStoryMove = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto move = Protocol::DecodeStoryMove(a_data);
		if (!move) {
			return;
		}
		if (!stories.TakesMove(*move)) {
			refusedOnce(a_player, "story move (not of a quest of the host's plan, or a rules file keeps the others)", std::format("{:08X} of {:08X}", move->source, move->quest));
			return;
		}
		// Everyone is taken to where it landed: that is where the one who sends it stands, and nowhere else.
		if (move->step == Protocol::StoryStep::kLanded && !nearLately(a_player, move->cell, move->worldspace, move->x, move->y, move->z, STORY_LANDING)) {
			refusedOnce(a_player, "story move (its landing isn't where they are)", std::format("{:08X} of {:08X}: cell {:08X}, worldspace {:08X}", move->source, move->quest, move->cell, move->worldspace));
			return;
		}
		// The end of a wait goes through whatever the budget says: the others would wait for good.
		if (!a_player.local && !(move->IsStage() && !stories.Opens(*move)) && !spend(a_player, &RateBudget::storyMoves, Clock::now())) {
			refusedOnce(a_player, "story moves past their budget", std::format("{:08X} of {:08X} (and any more until it refills)", move->source, move->quest));
			return;
		}
		move->playerId = a_player.id;
		if (move->IsStage() && !stories.TakeStage(a_player.id, *move)) {
			return;
		}
		broadcast(Protocol::Encode(*move, Protocol::MessageType::kStoryMove), true, a_player.key);
	};

	const auto handleQuestStage = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto stage = Protocol::DecodeQuestStage(a_data);
		if (!stage || !Protocol::IsShareableRef(stage->quest)) {
			return;
		}
		// What no game in play reports, or none but the host's (StageAuthority): taken from nobody else, kept for nobody,
		// and no turn-in of it either.
		if (const auto refusal = stories.Judge(stage->quest, questOf(stage->quest), stage->stage, a_player.local); refusal != StageAuthority::Refusal::kNone) {
			refusedOnce(a_player, std::format("quest stage ({})", StageAuthority::Why(refusal)), std::format("{:08X} stage {}", stage->quest, stage->stage));
			return;
		}
		const auto now = Clock::now();
		const bool known = questStageKeys.contains(questKey(*stage));
		if (!known && !a_player.local && now - a_player.connectedAt < UNDONE_FOR && options.undoneStages.contains({ stage->quest, static_cast<std::uint32_t>(stage->stage) })) {
			log(std::format("server: player {} did {:08X} stage {} before the session went back with the host's save; not taken", a_player.id, stage->quest, stage->stage));
			return;
		}
		// A joiner's new stages within their budget and all joiners' (QUEST_STAGE_BURST); one the session has costs nothing.
		if (!known && !a_player.local && !spend(a_player, &RateBudget::questStages, now)) {
			refusedOnce(a_player, "quest stages past their budget", std::format("{:08X} stage {} (and any more until it refills)", stage->quest, stage->stage));
			return;
		}
		// Theirs to turn in: a stage's reward is taken from a game that said it did the stage (RewardBook::Gate), whoever's
		// report of it the session kept.
		// Not a mark, which is no stage and gives nothing.
		if (!QuestTally::IsMarkNumber(stage->stage)) {
			rewardGate.Stage(RewardBook::Who(a_player.helloId, a_player.id), stage->quest, stage->stage, now);
		}
		if (!withinShare(a_player, kQuestStages)) {
			return;
		}
		if (known) {
			// Kept already: the first report stays, but one kept bare (a session from before stages carried globals,
			// Protocol 70, or a reporter whose game lacked one) takes the globals a later report of it carries, so a
			// joiner's game sets it as the chooser's instead of skipping it. Not told to those in the session (they
			// had it bare); a stage kept with globals keeps them, whatever comes after.
			if (!stage->globals.empty()) {
				const auto kept = std::ranges::find_if(questStages, [&](const Protocol::QuestStage& a_kept) { return a_kept.quest == stage->quest && a_kept.stage == stage->stage; });
				if (kept != questStages.end() && kept->globals.empty()) {
					kept->globals = stage->globals;
					touched();
					log(std::format("server: {:08X} stage {} was kept without its globals; player {}'s report of it fills in {}", stage->quest, stage->stage, a_player.id, kept->globals.size()));
				}
			}
			return;
		}
		if (questStages.size() >= maxWorldEntries) {
			return;
		}
		// Kept without a reporter: a WorldState (and so the session file) carries none, and a stage caught
		// up from the session moves nobody along with whoever did it.
		const bool earlier = stage->playerId == Protocol::QUEST_STAGE_EARLIER;
		stage->playerId = 0;
		questStages.push_back(*stage);
		questStageKeys.insert(questKey(*stage));
		// Who did it, stamped whatever the sender said: a stage that moves the player is only followed by a
		// friend standing with the one who did it. Nobody did an earlier one just now.
		stage->playerId = earlier ? 0 : a_player.id;
		++budgetOf(a_player).added[kQuestStages];
		noteFill(kQuestStages, questStages.size());
		touched();
		broadcast(Protocol::Encode(*stage, Protocol::MessageType::kQuestStage), true, a_player.key);
	};

	// A radiant quest's run (RadiantRules) is relayed as it comes and not kept: each run has its own fills, and a
	// stage of one run isn't a stage of the next (a radiant runs again and again), so neither goes in the session's
	// state, whose stages are kept once per quest. A player who joins later doesn't share a run already going.
	const auto handleRadiantStart = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto start = Protocol::DecodeRadiantStart(a_data);
		if (!start) {
			return;
		}
		// A settlement attack's run is the host's game's alone to share (StageAuthority::TakesRadiantStart).
		if (!StageAuthority::TakesRadiantStart(questOf(start->quest), a_player.local)) {
			refusedOnce(a_player, "settlement attack's run (only the host's game shares one)", std::format("{:08X}", start->quest));
			return;
		}
		start->playerId = a_player.id;  // the run's origin
		broadcast(Protocol::Encode(*start, Protocol::MessageType::kRadiantStarted), true, a_player.key);
	};

	const auto handleRadiantStage = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto stage = Protocol::DecodeRadiantStage(a_data);
		if (!stage) {
			return;
		}
		// A stage of a settlement attack's run only of the host's game's run (StageAuthority::TakesRadiantStage): each game
		// that follows it reports its stages too. The host's game's player ID is its identity's, here now or not.
		if (const auto host = options.hostIdentity != 0 ? identities.find(options.hostIdentity) : identities.end();
			!StageAuthority::TakesRadiantStage(questOf(stage->quest), stage->origin, host != identities.end() ? host->second : 0)) {
			refusedOnce(a_player, "stage of a settlement attack's run that isn't the host's game's", std::format("{:08X} stage {} of player {}'s run", stage->quest, stage->stage, stage->origin));
			return;
		}
		stage->playerId = a_player.id;
		broadcast(Protocol::Encode(*stage, Protocol::MessageType::kRadiantStage), true, a_player.key);
	};

	const auto handleEquipment = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto equipment = Protocol::DecodeEquipment(a_data);
		if (!equipment) {
			return;
		}
		// The same as they reported last: nothing to tell anyone (a game sending it over and over had everyone else
		// dress its stand-in again each time). A newcomer is sent their last report as they join.
		if (a_player.equipmentReported && a_player.equipment == equipment->items && a_player.equipmentMods == equipment->mods) {
			return;
		}
		equipment->playerId = a_player.id;
		a_player.equipment = equipment->items;
		a_player.equipmentMods = equipment->mods;
		a_player.equipmentReported = true;
		broadcast(Protocol::Encode(*equipment, Protocol::MessageType::kPlayerEquipment), true, a_player.key);
	};

	// The factions the sender's player is in, to everyone else, and kept for a newcomer. The same again goes no further: a game
	// says them now and then unchanged.
	const auto handlePlayerFactions = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!allowEvent(a_player)) {
			return;
		}
		auto factions = Protocol::DecodePlayerFactions(a_data);
		if (!factions) {
			return;
		}
		factions->playerId = a_player.id;
		if (a_player.factions == factions) {
			return;
		}
		a_player.factions = std::move(factions);
		broadcast(Protocol::Encode(*a_player.factions), true, a_player.key);
	};

	// Tells the others a player loaded a save (kPlayerReloaded), or owes it until Options::reloadToldEvery after the last.
	const auto tellReloaded = [&](Player& a_player, Clock::time_point a_now) {
		if (a_player.reloadToldAt != Clock::time_point{} && a_now - a_player.reloadToldAt < options.reloadToldEvery) {
			a_player.reloadOwed = true;
			return;
		}
		a_player.reloadOwed = false;
		a_player.reloadToldAt = a_now;
		broadcast(Protocol::Encode(Protocol::PlayerReloaded{ a_player.id }), true, a_player.key);
	};

	const auto handleWorldRequest = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		// Its world was just loaded, and is stale until a world state is sent to it (see handleClaims).
		if (!a_player.welcomed) {
			return;
		}
		a_player.worldAskedAt = Clock::now();
		a_player.worldStale = true;
		const auto request = Protocol::DecodeWorldRequest(a_data);
		// A gap asked for again (a change still missing) leaves its world as it is: what its game lists stays fresh, and nothing
		// it did at storage others keep is left unsettled.
		const bool gap = request && request->reason == Protocol::WorldRequest::kGap;
		if (!gap) {
			// What its game keeps in storage closes to friends until its loaded world lists it again (StorageBook::Stale), and
			// what it does at storage others keep waits for its settle after this world state (handleStorageSettle).
			forgetLinks(a_player);
			tellViewsClosed(storage.Stale(a_player.id));
			closeOwnViews(a_player);
		}
		++a_player.worldAsked;  // the world state that answers it carries the count either way (Protocol::StorageCaughtUp)
		if (!gap) {  // a load (or a request that doesn't decode)
			endTogether(a_player, 0);
			a_player.storageSettled = !options.rules.KeepsStorage();
			// The others' games send their radiant runs going again: the loaded game knows none of them now. At most once in
			// Options::reloadToldEvery for a player (a game asking over and over has every other game resend its runs); one asked
			// for sooner goes when that time is up (a second load at once threw away what the first had resent).
			tellReloaded(a_player, Clock::now());
			// A frame lent to them goes back as it was lent: the loaded game no longer wears it (FrameLoan::AfterLoad). Not at a
			// gap: its game still wears the frame, and an ended loan would leave the frame its owner's no more under them.
			endLoans([&](const Protocol::FrameLending& a_loan) { return a_loan.borrowerId == a_player.id; });
			// A plugin NPC's vendor factions: what its game said was of the world it threw away (its game tells the loaded
			// world's afresh, NpcSync::SendVendors), and it forgot the others' word at the load (NpcSync::OnGameLoaded): told
			// the union again, so a friend's store is on its settler once more.
			forgetVendorWord(a_player.id);
			std::vector<Protocol::NpcIdentity> vendorLists;
			for (const auto& [ref, identity] : npcIdentities) {
				if (identity.mask == 0 && (identity.flags & Protocol::NpcIdentity::kVendorFactions) != 0) {
					vendorLists.push_back(identity);
					if (vendorLists.size() == Protocol::MAX_IDENTITIES_PER_PACKET) {
						send(a_player.key, Protocol::Encode(vendorLists), true);
						vendorLists.clear();
					}
				}
			}
			if (!vendorLists.empty()) {
				send(a_player.key, Protocol::Encode(vendorLists), true);
			}
		}
		// Not counted against the event budget: its game asks once after a load and never again, so one dropped
		// in a busy second (a scrap-all, a big "take all") left its world without the session's changes and
		// the others' building until it rejoined. The world-state budget holds a game asking too often.
		if (request && !gap) {
			// A loaded world: whose it is, their record (sent after this request, not after a gap's) says.
			a_player.characterKnown = false;
			a_player.untagged.clear();
			a_player.ownListOwed = true;
			if (a_player.local) {
				pile.HostLoaded(request->sessionId == sessionId ? request->containerFrom : 0, containerChanges);
				pileDone = 0;
				pileWaiting.clear();
			}
		}
		if (request) {
			giveWorldState(a_player, request->sessionId == sessionId ? request->containerFrom : 0);
			// The copies of what others built went with the world the game threw away: they come with the
			// world state, and wait with it while it is owed.
			if (a_player.worldStateOwed) {
				a_player.workshopOwed = true;
			} else {
				sendWorkshop(a_player);
			}
		}
	};

	const auto welcome = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		const bool again = a_player.welcomed;
		if (a_player.welcomed) {
			// Hello again on the same connection: their game restarted before it timed out
			// (Steam keeps one connection per friend). Start over as a new arrival.
			leave(a_player);
			Player fresh;
			fresh.key = a_player.key;
			fresh.id = a_player.id;
			fresh.budgetKey = a_player.budgetKey;  // saying hello again doesn't refill the budgets
			fresh.connectedAt = Clock::now();
			fresh.rate = a_player.rate;
			fresh.transportId = a_player.transportId;
			fresh.source = a_player.source;
			fresh.hostRefusedLogged = a_player.hostRefusedLogged;
			fresh.hostRefused = a_player.hostRefused;
			a_player = std::move(fresh);
		}
		handleHello(a_player, a_data, again);
		if (a_player.welcomed) {
			log(std::format("[tla] s hello player={} again={}", a_player.id, again ? 1 : 0));  // the TLA+ check of a run (tlaDrop below)
		}
	};

	// --- Host controls: the host's own game (kHostCommand) or the dedicated server's console. a_by says which, in the
	// log ("the host", "the console"). Every line names players by number and bans by alias, never by name.

	const auto nowUnix = [] {
		return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
	};

	// Drops the player of that number with the reason (and, a_ban, bans them first, with every other connection of theirs).
	const auto removePlayer = [&](std::uint32_t a_id, bool a_ban, std::string_view a_by) {
		using Protocol::HostResult;
		const auto it = std::ranges::find_if(players, [&](const auto& a_entry) { return a_entry.second.welcomed && !a_entry.second.kicked && a_entry.second.id == a_id; });
		if (it == players.end()) {
			return HostResult::kNoSuchPlayer;
		}
		if (it->second.local) {
			return HostResult::kNotTheHost;
		}
		auto& target = it->second;
		auto  result = HostResult::kDone;
		// Removed, not dropped: a locked session doesn't take them back (see handleHello).
		if (target.helloId != 0) {
			removed.insert(target.helloId);
		}
		if (target.transportId != 0) {
			removedAccounts.insert(target.transportId);
		}
		if (!a_ban) {
			log(std::format("server: player {} was kicked by {}", target.id, a_by));
		} else if (const auto entry = bans.Add(target.transportId, target.helloId, nowUnix(), target.name); !entry) {
			log(std::format("server: player {} could not be banned (their game and connection name no account{}); kicked instead", target.id,
				bans.Size() >= BanList::MAX_BANS ? ", or the ban list is full" : ""));
			result = HostResult::kNoIdentity;
		} else {
			log(std::format("server: player {} was banned by {} ({}; {} banned)", target.id, a_by, entry->Alias(), bans.Size()));
			if (target.source != 0 && target.transportId == 0) {
				bannedSources[entry->Id()] = target.source;  // a joiner by address: their address too, for this run
			}
			if (!saveBans()) {
				result = HostResult::kNotSaved;
			}
		}
		const auto reason = a_ban && result != HostResult::kNoIdentity ? Protocol::RemovedReason::kBanned : Protocol::RemovedReason::kKicked;
		const auto tell = [&](Player& a_player) {
			send(a_player.key, Protocol::Encode(Protocol::Removed{ reason }), true);
			disconnect(a_player);
		};
		// Their other connections (the same account, still connected another way) go with a ban.
		if (reason == Protocol::RemovedReason::kBanned) {
			for (auto& [key, other] : players) {
				if (key != target.key && !other.local && !other.kicked && other.welcomed && bans.Find(other.transportId, other.helloId)) {
					log(std::format("server: player {} is the same account; dropped with the ban", other.id));
					tell(other);
				}
			}
		}
		tell(target);
		return result;
	};

	const auto unban = [&](std::uint64_t a_id, std::string_view a_by) {
		if (a_id == 0) {
			const auto lifted = bans.Clear();
			bannedSources.clear();
			log(std::format("server: every ban lifted by {} ({})", a_by, lifted));
		} else {
			const auto alias = BanList::AliasOf(a_id);
			if (!bans.Remove(a_id)) {
				return Protocol::HostResult::kNoSuchBan;
			}
			bannedSources.erase(a_id);
			log(std::format("server: {} unbanned by {} ({} banned)", alias, a_by, bans.Size()));
		}
		return saveBans() ? Protocol::HostResult::kDone : Protocol::HostResult::kNotSaved;
	};

	const auto setLocked = [&](bool a_locked, std::string_view a_by) {
		if (std::exchange(locked, a_locked) != a_locked) {
			log(a_locked ? std::format("server: the session was locked by {}: nobody new can join", a_by) : std::format("server: the session was unlocked by {}", a_by));
		}
		return Protocol::HostResult::kDone;
	};

	// Never the password itself in the log.
	const auto setPassword = [&](std::string_view a_password, std::string_view a_by) {
		password = std::string{ a_password.substr(0, Protocol::MAX_PASSWORD_LENGTH) };
		joinKey.reset();  // made again, under the new password, at the next challenge
		log(password.empty() ? std::format("server: the password was removed by {}", a_by) : std::format("server: the password was changed by {}", a_by));
		return Protocol::HostResult::kDone;
	};

	// The host's answer for a joiner by address who waits (a_askId: HostInfo::Waiting::id).
	const auto decideJoin = [&](std::uint32_t a_askId, bool a_admit, std::string_view a_by) {
		const auto it = std::ranges::find_if(players, [&](const auto& a_entry) { return a_entry.second.awaiting && !a_entry.second.kicked && a_entry.second.askId == a_askId; });
		if (it == players.end()) {
			return Protocol::HostResult::kNoSuchPlayer;
		}
		auto& player = it->second;
		player.awaiting = false;
		auto hello = std::exchange(player.askHello, {});
		if (a_admit) {
			log(std::format("server: {} let a joiner by address in", a_by));
			player.approved = true;
			welcome(player, hello);
		} else {
			log(std::format("server: {} turned a joiner by address away", a_by));
			reject(player, Protocol::REJECT_JOIN_REFUSED);
		}
		return Protocol::HostResult::kDone;
	};

	// What a player's Pip-Boy plays, told to the others: as it is, or silent (the shared radio turned off; the books keep it).
	const auto tellPipBoy = [&](const Player& a_player, bool a_plays) {
		const auto tell = [&](const std::optional<Protocol::RadioState>& a_state) {
			if (a_state) {
				broadcast(Protocol::Encode(*a_state, Protocol::MessageType::kRadio), true, a_player.key);
			}
		};
		if (!a_plays) {
			auto silentRadio = pipBoys;
			auto silentTape = tapes;
			tell(silentRadio.Left(a_player.id));
			tell(silentTape.Left(a_player.id));
			return;
		}
		for (const auto& states : { pipBoys.All(), tapes.All(Clock::now()) }) {
			for (const auto& state : states) {
				if (state.playerId == a_player.id) {
					tell(state);
				}
			}
		}
	};

	// Shared storage goes on or off as the session runs (the host's menu, the dev channel), before the games are told: a_rules, still
	// the old ones, takes it. Off, friends' views close, a move at one still on its way is refused, and each friend here is handed
	// their share (pileWork); the session goes on keeping storage (SessionRules::storageKept). True when it keeps storage only from
	// here on, and storageBegins is to follow once the games were told.
	const auto turnStorage = [&](Protocol::SessionRules& a_rules, bool a_on) {
		const bool begins = !a_rules.KeepsStorage();
		if (!a_on) {
			for (const auto& [key, player] : players) {
				if (player.welcomed) {
					closeOwnViews(player);
				}
			}
		}
		a_rules.sharedStorage = a_on;
		a_rules.storageKept = true;
		log(std::format("server: shared storage {} as the session runs", a_on ? "on" : "off"));
		return begins;
	};
	// A welcome's storage part for everyone here: the owner table and the bench links, then the catch-up marker their game settles its
	// moves against (handleStorageSettle), as after a hello's world state.
	const auto storageBegins = [&] {
		for (auto& [key, player] : players) {
			if (!player.welcomed) {
				continue;
			}
			player.storageSettled = false;
			sendStorageOwners(storage.Owners(), key);
			for (const auto& [bench, links] : benchLinks) {
				send(key, Protocol::Encode(Protocol::BenchLinks{ bench, links }, Protocol::MessageType::kBenchLinks), true);
			}
			if (!player.worldStateOwed) {
				sendCaughtUp(player);  // owed: it goes with the world state they are owed
			}
		}
	};

	// The host changed the rules that may change as the session runs (Protocol::LiveRules): played by from here, and every
	// game told of what it plays by itself.
	const auto setRules = [&](const Protocol::LiveRules& a_asked, std::string_view a_by) {
		auto       rules = options.rules.Clamped().WithLive(a_asked.rules);
		const bool on = rules.sharedStorage;
		rules.sharedStorage = options.rules.sharedStorage;
		const bool begins = on != rules.sharedStorage && turnStorage(rules, on);
		const bool fire = std::exchange(options.friendlyFire, a_asked.friendlyFire) != a_asked.friendlyFire;
		const auto before = std::exchange(options.rules, rules);
		if (fire || before != rules) {
			broadcast(Protocol::Encode(Protocol::SessionRulesChanged{ rules, options.friendlyFire }), true, 0);
			log(std::format("server: {} changed the rules as the session runs{}", a_by, fire ? options.friendlyFire ? ": friendly fire is on" : ": friendly fire is off" : ""));
		}
		if (begins) {
			storageBegins();
		}
		if (before.npcLevel != rules.npcLevel || before.legendary != rules.legendary) {
			updateSessionLevel(0);  // for the enemies rolled from now on
		}
		if (const auto speed = TimeScaleBook::GroupSpeed(a_asked.groupVatsSpeed > 0.0f, a_asked.groupVatsSpeed); speed != groupVatsSpeed) {
			groupVatsSpeed = speed;
			broadcast(Protocol::Encode(timeScales.Table(groupVatsSpeed)), true, 0);
			log(std::format("server: {} set group VATS slow motion to {}", a_by, speed > 0.0f ? std::format("x{:.2f}", speed) : std::string{ "off" }));
		}
		if (const auto most = std::clamp<std::size_t>(a_asked.maxPlayers, 1, options.Seats()); most != options.maxPlayers) {
			options.maxPlayers = most;
			log(std::format("server: {} set the most players to {}", a_by, most));
		}
		if (options.sharedRadio != a_asked.sharedRadio) {
			// The Pip-Boys' books go on as they are, so turned on again it is all told; the stations' games say theirs again.
			if (options.sharedRadio) {
				std::vector<RadioBook::Word> words;
				for (const auto& [key, player] : players) {
					radio.Left(player.id, words);
				}
				tellRadio(words);
			}
			options.sharedRadio = a_asked.sharedRadio;
			for (const auto& [key, player] : players) {
				tellPipBoy(player, options.sharedRadio);
			}
			log(std::format("server: {} turned the shared radio {}", a_by, options.sharedRadio ? "on" : "off"));
		}
		if (options.saveSession != a_asked.saveSession) {
			options.saveSession = a_asked.saveSession;
			if (options.saveSession) {
				saveRequested = true;  // all the server holds, this tick: what changed while it was off too
			} else {
				(void)saveRetry.Succeeded();  // a save that kept failing is not tried again
			}
			log(std::format("server: {} turned keeping the session {}", a_by, options.saveSession ? "on: saved from now on" : "off: its file stays as last saved"));
		}
		return Protocol::HostResult::kDone;
	};

	const auto hostCommand = [&](const Protocol::HostCommand& a_command, std::string_view a_by) {
		using Protocol::HostAction;
		switch (a_command.action) {
		case HostAction::kKick:
			return removePlayer(a_command.playerId, false, a_by);
		case HostAction::kBan:
			return removePlayer(a_command.playerId, true, a_by);
		case HostAction::kUnban:
			return unban(a_command.ban, a_by);
		case HostAction::kLock:
			return setLocked(true, a_by);
		case HostAction::kUnlock:
			return setLocked(false, a_by);
		case HostAction::kSetPassword:
			return setPassword(a_command.password, a_by);
		case HostAction::kAdmit:
			return decideJoin(a_command.playerId, true, a_by);
		case HostAction::kRefuse:
			return decideJoin(a_command.playerId, false, a_by);
		case HostAction::kSetRules:
			return setRules(a_command.rules, a_by);
		}
		return Protocol::HostResult::kNone;
	};

	// A host command or request from someone other than the host: refused, and said in the log (at most once per
	// BUDGET_LOG_INTERVAL a player, with how many came since).
	const auto refuseNotHost = [&](Player& a_player) {
		++a_player.hostRefused;
		if (const auto now = Clock::now(); a_player.hostRefusedLogged == Clock::time_point{} || now - a_player.hostRefusedLogged >= BUDGET_LOG_INTERVAL) {
			log(std::format("server: player {} is not the host: their host command{} refused", a_player.id,
				a_player.hostRefused > 1 ? std::format("s ({} since the last line) were", a_player.hostRefused) : std::string{ " was" }));
			a_player.hostRefusedLogged = now;
			a_player.hostRefused = 0;
		}
	};

	const auto handleHostCommand = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		if (!a_player.local) {
			refuseNotHost(a_player);
			return;
		}
		if (const auto command = Protocol::DecodeHostCommand(a_data)) {
			tellHost(hostCommand(*command, "the host"), command->action);
		}
	};

	// The host's own game says who may build at its settlements. A friend is named by player id and kept by their identity,
	// here or away; one it doesn't name stays as they were. Everyone here then hears whether they may.
	const auto handleSetBuilders = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		if (!a_player.welcomed) {
			return;
		}
		if (!a_player.local) {
			refuseNotHost(a_player);
			return;
		}
		const auto set = Protocol::DecodeSetBuilders(a_data);
		if (!set) {
			return;
		}
		bool changed = false;
		for (const auto& change : set->changes) {
			const auto known = std::ranges::find_if(identities, [&](const auto& a_entry) { return a_entry.second == change.playerId; });
			if (known == identities.end() || known->first == options.hostIdentity) {
				log(std::format("server: player {} can't be chosen to build: {}", change.playerId, known == identities.end() ? "the session keeps no identity of theirs" : "the host always may"));
				continue;
			}
			changed |= change.chosen ? builders.insert(known->first).second : builders.erase(known->first) != 0;
		}
		if (changed) {
			touched();
		}
		const bool ruled = std::exchange(options.rules.whoBuilds, set->rule) != set->rule;
		if (!ruled && !changed) {
			return;
		}
		if (ruled) {
			broadcast(Protocol::Encode(Protocol::SessionRulesChanged{ options.rules.Clamped(), options.friendlyFire }), true, 0);
		}
		for (const auto& [key, other] : players) {
			if (other.welcomed && !other.kicked) {
				tellBuildRight(other);
			}
		}
		log(std::format("server: who may build at the host's settlements: {}, {} chosen",
			set->rule == Protocol::BuildRule::kEveryone ? "everyone" : set->rule == Protocol::BuildRule::kChosen ? "the chosen friends" : "the host alone", builders.size()));
	};

	// The dedicated server's console (Server::Console). The answers go to the log, so they name nobody.
	// The dev channel's rule change (Server::DevRule): the rule set for the session as it runs, and every game told.
	const auto devRule = [&](std::string_view a_rule, bool a_on) {
		auto& rules = options.rules;
		bool  begins = false;
		if (a_rule == "perPlayerLoot") {
			rules.perPlayerLoot = a_on;
		} else if (a_rule == "sharedStorage") {
			begins = rules.sharedStorage != a_on && turnStorage(rules, a_on);
		} else {
			log(std::format("server: dev: no rule '{}' to set (perPlayerLoot, sharedStorage)", a_rule));
			return;
		}
		broadcast(Protocol::Encode(Protocol::SessionRulesChanged{ rules.Clamped(), options.friendlyFire }), true, 0);
		if (begins) {
			storageBegins();
		}
		log(std::format("server: dev: {} {} for the session as it runs; every game told", a_rule, a_on ? "on" : "off"));
	};

	// The allowed addresses changed (the host's menu, the console): every UDP listener takes them for its next connection.
	// Players already in stay. A list that would let in nobody but this machine is refused and the old one kept.
	const auto setAllowed = [&](const std::string& a_text, std::string_view a_who) {
		const auto allow = AddressAllowList::Parse(a_text);
		if (!allow.Usable()) {
			log(std::format("server: {} gave allowed addresses none of which can be read; the list stays as it was", a_who));
			return false;
		}
		options.allowedAddresses = a_text;
		for (auto& transport : transports) {
			if (const auto enet = dynamic_cast<EnetServerTransport*>(transport.get())) {
				enet->SetAllowList(allow, log);
			}
		}
		if (allow.AllowsAll()) {
			log(std::format("server: {} turned the allowed addresses off: every address can join", a_who));
		} else {
			log(std::format("server: {} set the allowed addresses: {} (and this machine)", a_who, allow.Ranges().size()));
		}
		return true;
	};

	const auto console = [&](std::string_view a_line) {
		std::vector<std::string_view> words;
		for (std::string_view rest = a_line; !rest.empty();) {
			const auto start = rest.find_first_not_of(" \t\r\n");
			if (start == std::string_view::npos) {
				break;
			}
			rest.remove_prefix(start);
			const auto end = rest.find_first_of(" \t\r\n");
			words.push_back(rest.substr(0, end));
			rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end);
		}
		if (words.empty()) {
			return;
		}
		const auto command = words[0];
		const auto number = [&](std::uint32_t& a_out) {
			return words.size() == 2 && std::from_chars(words[1].data(), words[1].data() + words[1].size(), a_out).ec == std::errc{};
		};
		const auto said = [&](Protocol::HostResult a_result, std::string_view a_what) {
			switch (a_result) {
			case Protocol::HostResult::kNoSuchPlayer:
				log(std::format("server: console: no player {} in the session (players lists them)", a_what));
				break;
			case Protocol::HostResult::kNotTheHost:
				log("server: console: that is the host's own game");
				break;
			case Protocol::HostResult::kNoSuchBan:
				log(std::format("server: console: no ban {} (bans lists them)", a_what));
				break;
			default:
				break;
			}
		};
		std::uint32_t id = 0;
		if (command == "help") {
			log("server: console: players | kick <n> | ban <n> | bans | unban <n | ~alias | all> | password <text> (- removes it) | lock | unlock | "
				"allowed | allow <address | range | all> | disallow <n | address | range> | clock <n | auto>");
		} else if (command == "clock" && words.size() == 2 && words[1] == "auto") {
			clockKeeper.reset();
			log("server: console: the session's clock is the host's game's, else the lowest player number's");
		} else if (command == "clock" && number(id)) {
			clockKeeper = id;
			log(std::format("server: console: player {}'s game keeps the session's clock while they are here (unless the host's game is)", id));
		} else if (command == "players") {
			log(std::format("server: console: {} in the session{}{}", welcomedCount(), locked ? ", locked" : "", password.empty() ? ", no password" : ", password set"));
			const auto now = Clock::now();
			for (const auto& [key, player] : players) {
				if (player.welcomed && !player.kicked) {
					log(std::format("server: console: player {}{}: {}, here {} min", player.id, player.local ? " (the host)" : "", describe(key),
						std::chrono::duration_cast<std::chrono::minutes>(now - player.connectedAt).count()));
				}
			}
		} else if ((command == "kick" || command == "ban") && number(id)) {
			const auto result = removePlayer(id, command == "ban", "the console");
			said(result, words[1]);
			tellHost(Protocol::HostResult::kNone, command == "ban" ? Protocol::HostAction::kBan : Protocol::HostAction::kKick);
		} else if (command == "bans" || (command == "unban" && words.size() == 1)) {
			log(std::format("server: console: {} banned{}", bans.Size(), bans.Size() ? " (unban <n> lifts one)" : ""));
			for (std::size_t i = 0; i < bans.Entries().size(); ++i) {
				const auto& entry = bans.Entries()[i];
				const std::chrono::year_month_day day{ std::chrono::floor<std::chrono::days>(std::chrono::sys_seconds{ std::chrono::seconds{ entry.bannedAt } }) };
				log(std::format("server: console: ban {}: {}, banned {:04}-{:02}-{:02}", i + 1, entry.Alias(), static_cast<int>(day.year()), static_cast<unsigned>(day.month()),
					static_cast<unsigned>(day.day())));
			}
		} else if (command == "unban" && words.size() == 2) {
			std::uint64_t target = 0;
			if (words[1] == "all") {
				target = 0;
			} else if (const auto entry = bans.FindAlias(words[1])) {
				target = entry->Id();
			} else if (std::uint32_t index = 0; std::from_chars(words[1].data(), words[1].data() + words[1].size(), index).ec == std::errc{} && index >= 1 && index <= bans.Size()) {
				target = bans.Entries()[index - 1].Id();
			} else {
				said(Protocol::HostResult::kNoSuchBan, words[1]);
				return;
			}
			unban(target, "the console");
			tellHost(Protocol::HostResult::kNone, Protocol::HostAction::kUnban);
		} else if (command == "password") {
			if (words.size() == 1) {
				log(password.empty() ? "server: console: no password (password <text> sets one)" : "server: console: a password is set (password - removes it)");
				return;
			}
			// The rest of the line, as typed (spaces and all).
			auto text = a_line.substr(a_line.find("password") + 8);
			text.remove_prefix((std::min)(text.size(), text.find_first_not_of(" \t")));
			while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n')) {
				text.remove_suffix(1);
			}
			setPassword(text == "-" ? std::string_view{} : text, "the console");
			tellHost(Protocol::HostResult::kNone, Protocol::HostAction::kSetPassword);
		} else if ((command == "lock" || command == "unlock") && words.size() == 1) {
			setLocked(command == "lock", "the console");
			tellHost(Protocol::HostResult::kNone, command == "lock" ? Protocol::HostAction::kLock : Protocol::HostAction::kUnlock);
		} else if (command == "allowed" && words.size() == 1) {
			// Masked, as every address in this output is: an entry is named by its number for disallow.
			const auto allow = AddressAllowList::Parse(options.allowedAddresses);
			if (allow.AllowsAll()) {
				log("server: console: every address can join (allow <address or range> starts a list)");
				return;
			}
			log(std::format("server: console: {} allowed, and this machine (disallow <n> takes one off)", allow.Ranges().size()));
			for (std::size_t i = 0; i < allow.Ranges().size(); ++i) {
				log(std::format("server: console: allowed {}: {}", i + 1, AddressAllowList::Masked(allow.Ranges()[i])));
			}
		} else if ((command == "allow" || command == "disallow") && words.size() == 2) {
			auto allow = AddressAllowList::Parse(options.allowedAddresses);
			if (command == "allow" && words[1] == "all") {
				setAllowed({}, "the console");
				return;
			}
			std::optional<AddressAllowList::Range> range;
			std::uint32_t index = 0;
			const auto [indexEnd, indexError] = std::from_chars(words[1].data(), words[1].data() + words[1].size(), index);
			if (command == "disallow" && indexError == std::errc{} && indexEnd == words[1].data() + words[1].size()) {
				if (index >= 1 && index <= allow.Ranges().size()) {
					range = allow.Ranges()[index - 1];
				} else {
					log("server: console: no such entry (allowed lists them)");
					return;
				}
			} else {
				std::string reason;
				range = AddressAllowList::ParseOne(words[1], reason);
				if (!range) {
					log("server: console: " + reason);
					return;
				}
			}
			if (command == "allow" ? !allow.Add(*range) : !allow.Remove(*range)) {
				log(command == "allow" ? "server: console: that is on the list already" : "server: console: that is not on the list (allowed lists it)");
				return;
			}
			if (command == "disallow" && allow.AllowsAll()) {
				log("server: console: that was the last one, so the list is off: every address can join again");
			}
			setAllowed(allow.ToText(), "the console");
		} else {
			log("server: console: unknown command (help lists them)");
		}
	};

	const auto handlePacket = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		using Protocol::MessageType;
		// On its way out (refused, kicked or banned): nothing more of theirs is taken.
		if (a_player.kicked) {
			return;
		}
		const auto type = Protocol::PeekType(a_data).value_or(MessageType{});
		// Not in the session yet: only a hello is read (common/WelcomeGate.h). The rest is dropped unread; a count of what a
		// game wouldn't send then is logged once a minute at most.
		if (!a_player.welcomed && !WelcomeGate::ServerReads(type)) {
			if (!WelcomeGate::ServerExpects(type)) {
				++unwelcomed;
				if (const auto now = Clock::now(); now - unwelcomedLogged >= std::chrono::minutes(1)) {
					log(std::format("server: messages dropped unread from connections not in the session yet: {}", std::exchange(unwelcomed, 0)));
					unwelcomedLogged = now;
				}
			}
			return;
		}
		switch (type) {
		case MessageType::kHello:
			a_player.containersHeard = 0;
			if (a_player.welcomed) {
				endTogether(a_player, 0);  // its game restarted, also when its hello waits below
			}
			// Waiting for the host's answer: their hello is kept, and says no more.
			if (a_player.awaiting) {
				break;
			}
			// Every hello brings a world state and the rest of a welcome. A game saying hello again and again
			// (rejoining in a loop) gets that no more often than its budget has world states: the latest
			// hello waits until it refills (the tick). When the transport can't name them (UDP), the budget is the
			// one kept for the identity their game says hello with, from their first hello on this connection
			// (a new connection doesn't come with a fresh one; saying hello again under another identity
			// doesn't renew it).
			if (a_player.budgetKey.first == BudgetKind::kConnection) {
				if (const auto hello = Protocol::DecodeHello(a_data); hello && hello->identity != 0) {
					bindBudget(a_player, { BudgetKind::kHello, hello->identity });
				}
			}
			if (!a_player.waitingHello.empty() || !worldStateReady(a_player)) {
				if (a_player.welcomed) {
					a_player.worldStale = true;  // its game restarted and has its own save's world now (see handleClaims)
					a_player.worldAskedAt = Clock::now();
					a_player.storageSettled = !options.rules.KeepsStorage();  // and settles again once its hello is answered
				}
				if (a_player.waitingHello.empty()) {
					log(std::format("server: {} says hello too often; answering when their budget refills", describe(a_player.key)));
				}
				a_player.waitingHello.assign(a_data.begin(), a_data.end());
				break;
			}
			welcome(a_player, a_data);
			break;
		case MessageType::kPlayerState:
			handleState(a_player, a_data);
			break;
		case MessageType::kReportDeath:
			handleDeath(a_player, a_data);
			break;
		case MessageType::kReportHealth:
			handleHealth(a_player, a_data, MessageType::kActorHealth);
			break;
		case MessageType::kReportDamage:
			handleHealth(a_player, a_data, MessageType::kActorDamaged);
			break;
		case MessageType::kReportDamageAnswer:
			handleDamageAnswer(a_player, a_data);
			break;
		case MessageType::kReportContainer:
			++a_player.containersHeard;
			handleContainer(a_player, a_data);
			break;
		case MessageType::kReportStorage:
			handleReportStorage(a_player, a_data);
			break;
		case MessageType::kReleaseStorage:
			handleReleaseStorage(a_player, a_data);
			break;
		case MessageType::kViewStorage:
			handleViewStorage(a_player, a_data);
			break;
		case MessageType::kReportBenchLinks:
			handleBenchLinks(a_player, a_data);
			break;
		case MessageType::kReportStorageShort:
			handleStorageShort(a_player, a_data);
			break;
		case MessageType::kStorageSettle:
			handleStorageSettle(a_player, a_data);
			break;
		case MessageType::kReportStash:
			handleReportStash(a_player, a_data);
			break;
		case MessageType::kReportPileDone:
			handlePileDone(a_player, a_data);
			break;
		case MessageType::kLeaving:
			handleLeaving(a_player, a_data);
			break;
		case MessageType::kGoodbye:
			if (a_player.goodbyeSaid && Protocol::DecodeGoodbye(a_data)) {
				a_player.goodbyeHeard = true;
			}
			break;
		case MessageType::kWorldOrigin:
			handleWorldOrigin(a_player, a_data);
			break;
		case MessageType::kReportPickup:
			handlePickup(a_player, a_data);
			break;
		case MessageType::kReportRefState:
			handleRefState(a_player, a_data);
			break;
		case MessageType::kEquipment:
			handleEquipment(a_player, a_data);
			break;
		case MessageType::kClaimActors:
			handleClaims(a_player, a_data);
			break;
		case MessageType::kReleaseActors:
			handleRelease(a_player, a_data);
			break;
		case MessageType::kReportCompanion:
			handleCompanion(a_player, a_data);
			break;
		case MessageType::kReportSettlementAttack:
			handleSettlementAttack(a_player, a_data);
			break;
		case MessageType::kReportSettlementOwner:
			handleSettlementOwner(a_player, a_data);
			break;
		case MessageType::kReportBenchNumbers:
			handleBenchNumbers(a_player, a_data);
			break;
		case MessageType::kReportSettlers:
			handleSettlers(a_player, a_data);
			break;
		case MessageType::kReportTakenPieces:
			handleTakenPieces(a_player, a_data);
			break;
		case MessageType::kReportHostSettlements:
			handleHostSettlements(a_player, a_data);
			break;
		case MessageType::kReportTimeScale:
			handleTimeScale(a_player, a_data);
			break;
		case MessageType::kReportNpcEquipment:
			handleNpcEquipment(a_player, a_data);
			break;
		case MessageType::kReportNpcSeat:
			handleNpcSeat(a_player, a_data);
			break;
		case MessageType::kReportNpcName:
			handleNpcName(a_player, a_data);
			break;
		case MessageType::kReportNpcIdentity:
			handleNpcIdentity(a_player, a_data);
			break;
		case MessageType::kReportFace:
			handleFace(a_player, a_data);
			break;
		case MessageType::kReportWorkshopItem:
			handleWorkshopItem(a_player, a_data);
			break;
		case MessageType::kReportWorkshopGone:
			handleWorkshopGone(a_player, a_data);
			break;
		case MessageType::kReportDrop:
		case MessageType::kReportTrade:
			handleReportDrop(a_player, a_data);
			break;
		case MessageType::kClaimDrop:
			handleClaimDrop(a_player, a_data);
			break;
		case MessageType::kDropRecord:
			handleDropRecord(a_player, a_data);
			break;
		case MessageType::kReportWorkshopPower:
			handleWorkshopPower(a_player, a_data);
			break;
		case MessageType::kReportBuiltStates:
			handleBuiltStates(a_player, a_data);
			break;
		case MessageType::kReportMachineMoves:
			handleMachineMoves(a_player, a_data);
			break;
		case MessageType::kReportBuiltAnims:
			handleBuiltAnims(a_player, a_data);
			break;
		case MessageType::kReportWorkshopDamage:
			handleWorkshopDamage(a_player, a_data);
			break;
		case MessageType::kReportRackGear:
			handleRackGear(a_player, a_data);
			break;
		case MessageType::kReportRackWeapons:
			handleRackWeapons(a_player, a_data);
			break;
		case MessageType::kReportWorkshopRequest:
			handleWorkshopRequest(a_player, a_data);
			break;
		case MessageType::kReportWorkshopAnswer:
			handleWorkshopAnswer(a_player, a_data);
			break;
		case MessageType::kReportWorkshopResources:
			handleWorkshopResources(a_player, a_data);
			break;
		case MessageType::kReportTerminalChoice:
			handleTerminalChoice(a_player, a_data);
			break;
		case MessageType::kActorStates:
			handleActorStates(a_player, a_data);
			break;
		case MessageType::kPlayerHit:
			handlePlayerHit(a_player, a_data);
			break;
		case MessageType::kReportStoryPlan:
			handleStoryPlan(a_player, a_data);
			break;
		case MessageType::kStoryOffer:
			handleStoryOffer(a_player, a_data);
			break;
		case MessageType::kReportStoryMove:
			handleStoryMove(a_player, a_data);
			break;
		case MessageType::kReportStoryPicks:
			handleStoryPicks(a_player, a_data);
			break;
		case MessageType::kReportQuestStage:
			handleQuestStage(a_player, a_data);
			break;
		case MessageType::kReportRadiantStart:
			handleRadiantStart(a_player, a_data);
			break;
		case MessageType::kReportRadiantStage:
			handleRadiantStage(a_player, a_data);
			break;
		case MessageType::kRequestWorldState:
			handleWorldRequest(a_player, a_data);
			break;
		case MessageType::kReportShot:
			handleShot(a_player, a_data);
			break;
		case MessageType::kReportPlayerGrab:
			handlePlayerGrab(a_player, a_data);
			break;
		case MessageType::kReportVitals:
			handleVitals(a_player, a_data);
			break;
		case MessageType::kReportKillMove:
			handleKillMove(a_player, a_data);
			break;
		case MessageType::kReportStatus:
			handleStatus(a_player, a_data);
			break;
		case MessageType::kReportLoading:
			handleLoading(a_player, a_data);
			break;
		case MessageType::kReportRide:
			handleRide(a_player, a_data);
			break;
		case MessageType::kReportTime:
			handleTime(a_player, a_data);
			break;
		case MessageType::kReportRadio:
			handleRadio(a_player, a_data);
			break;
		case MessageType::kPing:
			handlePing(a_player, a_data);
			break;
		case MessageType::kPingWord:
			handlePingWord(a_player, a_data);
			break;
		case MessageType::kSneak:
			handleSneak(a_player, a_data);
			break;
		case MessageType::kPlayerFactions:
			handlePlayerFactions(a_player, a_data);
			break;
		case MessageType::kBossShield:
			handleBossShield(a_player, a_data);
			break;
		case MessageType::kPlacing:
			handlePlacing(a_player, a_data);
			break;
		case MessageType::kVehicle:
			handleVehicle(a_player, a_data);
			break;
		case MessageType::kReportLine:
			handleLine(a_player, a_data);
			break;
		case MessageType::kReportExplosion:
			handleExplosion(a_player, a_data);
			break;
		case MessageType::kReportDestruction:
			handleDestruction(a_player, a_data);
			break;
		case MessageType::kReportTrap:
			handleTrap(a_player, a_data);
			break;
		case MessageType::kReportActivation:
			handleActivation(a_player, a_data);
			break;
		case MessageType::kReportObjectHold:
			handleObjectHold(a_player, a_data);
			break;
		case MessageType::kReportObjectRest:
			handleObjectRest(a_player, a_data);
			break;
		case MessageType::kReportSpawn:
			handleSpawn(a_player, a_data);
			break;
		case MessageType::kReportQuestAliasDeath:
			handleQuestAliasDeath(a_player, a_data);
			break;
		case MessageType::kBorrowFrame:
			handleBorrow(a_player, a_data);
			break;
		case MessageType::kLendFrame:
			handleLend(a_player, a_data);
			break;
		case MessageType::kReportFrameKit:
			handleFrameKit(a_player, a_data);
			break;
		case MessageType::kReturnFrame:
			handleReturn(a_player, a_data);
			break;
		case MessageType::kRename:
			handleRename(a_player, a_data);
			break;
		case MessageType::kRequestLoadOrder:
			// A player in the session asks to compare their mods with the host's again. Big: once in a while only.
			if (const auto now = Clock::now(); a_player.welcomed && Protocol::DecodeLoadOrderRequest(a_data) &&
			                                   (a_player.loadOrderSent == Clock::time_point{} || now - a_player.loadOrderSent >= LOAD_ORDER_INTERVAL)) {
				sendLoadOrder(a_player, now);
			}
			break;
		case MessageType::kHostCommand:
			handleHostCommand(a_player, a_data);
			break;
		case MessageType::kSetBuilders:
			handleSetBuilders(a_player, a_data);
			break;
		case MessageType::kRequestHostInfo:
			if (!a_player.welcomed || !Protocol::DecodeHostInfoRequest(a_data)) {
				break;
			}
			if (!a_player.local) {
				refuseNotHost(a_player);
				break;
			}
			++a_player.hostInfoAsks;
			send(a_player.key, Protocol::Encode(hostInfo(Protocol::HostResult::kNone, Protocol::HostAction::kKick)), true);
			break;
		case MessageType::kReportXp:
			handleXp(a_player, a_data);
			break;
		case MessageType::kReportQuestDone:
			handleQuestDone(a_player, a_data);
			break;
		case MessageType::kReportQuestReward:
			handleQuestReward(a_player, a_data);
			break;
		case MessageType::kRevive:
			handleRevive(a_player, a_data);
			break;
		case MessageType::kVoice:
			handleVoice(a_player, a_data);
			break;
		case MessageType::kAskReports:
			handleAskReports(a_player, a_data);
			break;
		case MessageType::kReportAnswer:
			handleReportAnswer(a_player, a_data);
			break;
		case MessageType::kReportPiece:
			handleReportPiece(a_player, a_data);
			break;
		case MessageType::kGroupDown:
			handleGroupDown(a_player, a_data);
			break;
		case MessageType::kReportTogether:
			handleTogether(a_player, a_data);
			break;
		case MessageType::kReportChat:
			handleChat(a_player, a_data);
			break;
		case MessageType::kReportMarkers:
			handleMarkers(a_player, a_data);
			break;
		case MessageType::kHeartbeat:
			// Own budget: players send one a second, and the answer must not wait behind events.
			if (const auto beat = Protocol::DecodeHeartbeat(a_data); beat && a_player.welcomed) {
				a_player.rate.Roll(Clock::now());
				if (++a_player.rate.heartbeats <= 10) {
					send(a_player.key, Protocol::Encode(*beat, Protocol::MessageType::kHeartbeatAck), true);
				}
			}
			break;
		default:
			break;
		}
	};

	// Joins by address (SetDirect): the port opened on this machine's addresses beside the other transports. Each is a
	// transport of its own, so the connections of the others (Steam friends, the host's own game) are never touched.
	std::vector<std::size_t> directSlots;
	const auto               applyDirect = [&] {
        std::shared_ptr<DirectRequest> request;
        {
            std::lock_guard lock{ directMutex };
            request = directRequest;
        }
        if (!request || request->done) {
            return;
        }
        // Closes what is open: the players who came in over it go (as a dropped link), every other connection stays.
        const auto closeAll = [&] {
            std::size_t dropped = 0;
            for (const auto slot : directSlots) {
                std::vector<ConnectionKey> keys;
                for (const auto& [key, player] : players) {
                    if ((key >> 32) == slot) {
                        keys.push_back(key);
                    }
                }
                for (const auto key : keys) {
                    const auto it = players.find(key);
                    leave(it->second);
                    settle(it->second);
                    unbindBudget(it->second);
                    players.erase(it);
                    ++dropped;
                }
                transports[slot] = std::make_unique<ClosedTransport>();
            }
            directSlots.clear();
            directOpen = false;
            return dropped;
        };
        if (!request->open) {
            const auto dropped = closeAll();
            log(std::format("server: joins by address closed ({} dropped)", dropped));
        } else if (!directSlots.empty()) {
            log("server: joins by address are open already");
        } else {
            for (const auto& ip : request->ips) {
                std::string error;
                auto        transport = EnetServerTransport::Create(options.port, options.Seats() + 8, false, error, ip);
                if (!transport) {
                    request->error = std::move(error);
                    break;
                }
                // The allowed addresses hold here too (Start said what it left out, and refused a list it can't use).
                transport->SetAllowList(AddressAllowList::Parse(options.allowedAddresses), log);
                // A slot a closed listener left is used again.
                std::size_t slot = 0;
                while (slot < transports.size() && !dynamic_cast<ClosedTransport*>(transports[slot].get())) {
                    ++slot;
                }
                if (slot == transports.size()) {
                    transports.push_back(std::move(transport));
                } else {
                    transports[slot] = std::move(transport);
                }
                directSlots.push_back(slot);
            }
            if (request->ips.empty()) {
                request->error = "no network address found";
            }
            if (!request->error.empty()) {
                closeAll();
            } else {
                directOpen = true;
                log(std::format("server: joins by address open on UDP port {} ({} address(es))", options.port, directSlots.size()));
            }
        }
        std::lock_guard lock{ directMutex };
        request->done = true;
        directDone.notify_all();
    };

	std::map<Protocol::MessageType, PartGuard::Watch>         messageWatches;  // those of a type that failed
	std::unordered_set<std::uint64_t>                         joinedForLoss;   // who was let go once for a Loss::kJoinAgain
	std::unordered_map<std::uint64_t, PartGuard::LetGo>       lettingGo;       // by the identity their game says hello with
	// Their game joins again by itself and is given the session's whole world. One for whom that doesn't help is refused.
	const auto letGo = [&](Player& a_player) {
		if (!a_player.kicked) {
			if (lettingGo.size() >= 1024) {
				lettingGo.clear();  // (nobody has that many friends)
			}
			if (a_player.helloId != 0 && lettingGo[a_player.helloId].TooOften(Clock::now())) {
				if (a_player.local) {
					log("server: joining again does not help the host's own game; the server stops");
					broken = true;
					return;
				}
				log(std::format("server: joining again does not help player {}; they are refused", a_player.id));
				if (!step("refusing a player", [&] { reject(a_player, Protocol::REJECT_FAULT); })) {
					step("closing a player's connection", [&] { disconnect(a_player); });
				}
				return;
			}
			log(std::format("server: player {}'s connection is closed, so that their game joins again for the session's world", a_player.id));
			step("closing a player's connection", [&] { disconnect(a_player); });
		}
	};
	const auto takeMessage = [&](Player& a_player, std::span<const std::uint8_t> a_data) {
		std::string what;
		try {
			handlePacket(a_player, a_data);
			return;
		} catch (...) {
			what = PartGuard::What();
		}
		const auto type = Protocol::PeekType(a_data).value_or(Protocol::MessageType{});
		auto&      watch = messageWatches[type];
		if (watch.Failed(Clock::now()).say) {
			log(std::format("server: a message of type {} from player {} could not be taken in ({} so far): {}", static_cast<int>(type), a_player.id, watch.Failures(), what));
		}
		if (!a_player.welcomed) {
			letGo(a_player);
			return;
		}
		switch (PartGuard::ServerLossOf(type)) {
		case PartGuard::Loss::kMustHave:
			letGo(a_player);
			break;
		case PartGuard::Loss::kJoinAgain:
			// Once: some of these their game sends again after joining, and would be let go for again and again.
			if (joinedForLoss.insert(a_player.helloId != 0 ? a_player.helloId : a_player.id).second) {
				letGo(a_player);
			}
			break;
		case PartGuard::Loss::kNothing:
			break;
		}
	};

	auto                        nextTick = Clock::now();
	std::vector<TransportEvent> events;
	while (!stopRequested && !broken) {
		step("opening joins by address", applyDirect);
		for (std::size_t t = 0; t < transports.size(); ++t) {
			events.clear();
			// Only the first transport waits; the rest are checked without blocking.
			step("hearing the connections", [&] { transports[t]->Poll(events, t == 0 ? 2 : 0); }, Need::kSession, t);
			for (auto& event : events) {
				const auto key = MakeKey(t, event.peer);
				switch (event.type) {
				case TransportEvent::Type::kConnect:
					if (!step("a new connection", [&] {
						if (const auto old = players.find(key); old != players.end()) {
							settle(old->second);
							unbindBudget(old->second);
						}
						Player player;
						player.source = transports[t]->Source(event.peer);
						if (!joinGuard.MayConnect(player.source, Clock::now())) {
							// Too many from one address at once or in a minute: turned away before it costs anything.
							transports[t]->Disconnect(event.peer);
							++turnedAway;
							if (const auto when = Clock::now(); when - turnedAwayLogged >= std::chrono::minutes(1)) {
								log(std::format("server: turned away {} connections from addresses that connect too often", std::exchange(turnedAway, 0)));
								turnedAwayLogged = when;
							}
							return;
						}
						player.guardOpen = player.source != 0;
						player.key = key;
						player.id = nextId++;
						player.connectedAt = Clock::now();
						const auto identity = transports[t]->Identity(event.peer);
						player.transportId = identity;
						bindBudget(player, identity ? BudgetKey{ BudgetKind::kTransport, identity } : BudgetKey{ BudgetKind::kConnection, key });
						players.insert_or_assign(key, std::move(player));
					})) {
						step("turning a connection away", [&] { transports[t]->Disconnect(event.peer); });
					}
					break;
				case TransportEvent::Type::kPacket:
					if (const auto it = players.find(key); it != players.end()) {
						takeMessage(it->second, event.data);
					}
					break;
				case TransportEvent::Type::kDisconnect:
					if (const auto it = players.find(key); it != players.end()) {
						// The host's game going: it may be quitting, so what it did is written now.
						if (it->second.local && it->second.welcomed) {
							saveRequested = true;
							step("the saves' copies", [&] { keepCopies(Clock::now()); });  // the copy of a save made just before, whose moment came: none is written once they are gone
						}
						const bool wasAwaiting = it->second.awaiting;
						leave(it->second);
						settle(it->second);
						unbindBudget(it->second);
						players.erase(it);
						if (wasAwaiting) {
							step("the host's list", [&] { tellHost(Protocol::HostResult::kNone, Protocol::HostAction::kKick); });  // one fewer waits
						}
						// The clock belonged to someone who's gone; the next player brings their own.
						if (welcomedCount() == 0) {
							worldTime.reset();
							clockPace.Forget();
						}
					}
					break;
				}
			}
		}

		const auto now = Clock::now();
		if (now < nextTick) {
			continue;
		}
		nextTick = now + TICK_INTERVAL;
		++tick;
		step("the stories", [&] {
			if (const auto maker = stories.Ask(now)) {
				for (const auto& [key, player] : players) {
					if (player.id == *maker && player.welcomed) {
						log(std::format("server: player {}'s game is asked for the plan of quest mods' stories", player.id));
						send(key, Protocol::Encode(Protocol::StoryOffer{}, Protocol::MessageType::kStoryAsk), true);
					}
				}
			}
		});
		step("companions", [&] {
			// Companions held for players gone CompanionBook::HOLD are free (a second's lateness is nothing to a 5-minute hold).
			std::vector<CompanionBook::Change> freed;
			companionBook.Expire(now, freed);
			tellCompanions(freed, 0);
		});
		step("the radio", [&] {
			// A leader paused past the end of its song leads that station no more.
			std::vector<RadioBook::Word> words;
			radio.Tick(now, words);
			tellRadio(words);
		});
		step("bug reports", [&] {
			// Questions nobody answered lapse, and a sender gone silent loses their turn.
			std::vector<ReportBook::Word> words;
			reports.Tick(now, words);
			sayReports(words);
		});
		step("playing together", [&] {
			// Whoever is down, away or too far from the other is in one no more, whatever else was missed.
			std::vector<TogetherBook::Word> words;
			together.Tick(now, words);
			sayTogether(words, 0);
		});
		step("starting the group again", [&] { startGroupAgain(now); });
		if (now >= waitingNext) {
			step("builds waiting for the host", [&] {
				// What waits for the host's game, asked of it again: one thing at a time at each settlement.
				waitingNext = now + WaitingBuilds::PACE;
				if (const auto host = !waitingBuilds.Entries().empty() && options.rules.sharedWorkshop ? localHost() : nullptr) {
					WaitingBuilds::Out givenUp;
					const auto         requests = waitingBuilds.Next(now, givenUp);
					if (!givenUp.tells.empty() || !givenUp.shown.empty()) {
						log(std::format("server: {} waiting request(s) the host's game never answered are given up", givenUp.tells.size()));
						carryOut(givenUp);
					}
					for (const auto& request : requests) {
						// (Each on its own: one that can't be asked holds up none after it.)
						step("a build waiting for the host", [&] {
							const auto packet = Protocol::Encode(request, Protocol::MessageType::kWorkshopRequest);
							// What its game lacks the plugin of by now it would never see: refused for good, as when it was asked.
							const auto numbering = numberingOf(*host);
							if (numbering && FormTranslate::Translate(packet, *numbering, FormTranslate::Way::kToLocal).kind == FormTranslate::Result::Kind::kDropped) {
								WaitingBuilds::Out out;
								waitingBuilds.Answered(request.seq, Protocol::WorkshopAnswer::Why::kNoSuchForm, 0, false, now, out);
								carryOut(out);
								return;
							}
							send(host->key, packet, true);
						});
					}
				}
			});
		}
		step("the settlements' attacks", [&] {
			if (const auto dropped = attackBook.Expire(now); dropped != 0) {
				log(std::format("server: {} of the host's attacks never told over in {} h are forgotten", dropped, std::chrono::duration_cast<std::chrono::hours>(AttackBook::Book::LIVE_FOR).count()));
			}
		});
		if (tick % 64 == 0) {
			step("the upkeep", [&] {
				objectMovers.Prune(now);  // moves over (about once a second)
				// Packets the encrypted links dropped (changed, replayed or forged on the way): counted, said at most once a minute.
				for (const auto& transport : transports) {
					forgedPackets += transport->TakeForged();
				}
				if (forgedPackets != 0 && (!forgedLogged || now - *forgedLogged >= std::chrono::minutes(1))) {
					log(std::format("server: dropped {} packets over UDP that failed the connection's check", std::exchange(forgedPackets, 0)));
					forgedLogged = now;
				}
			});
		}

		for (const auto& line : TakeConsole()) {
			step("a console line", [&] { console(line); });
		}
		for (const auto& rule : TakeDevRules()) {
			step("a rule set", [&] { devRule(rule.first, rule.second); });
		}
		if (const auto allowed = TakeAllowChange()) {
			step("the allowed addresses", [&] { setAllowed(*allowed, "the host"); });
		}

		step("connections without a hello", [&] {
			for (auto& [key, player] : players) {
				if (!player.welcomed && !player.kicked && !player.awaiting && player.waitingHello.empty() && now - (player.challenged ? player.challengedAt : player.connectedAt) > HELLO_TIMEOUT) {
					log(std::format("server: dropping {} (no hello)", describe(key)));
					disconnect(player);
				}
			}
		});
		// Joiners the host hasn't answered: turned away, said to them, and the host's list shrinks.
		step("joiners waiting", [&] {
			bool changed = false;
			for (auto& [key, player] : players) {
				if (player.awaiting && !player.kicked && now - player.askedAt > APPROVAL_TIMEOUT) {
					log("server: a joiner by address was not answered in time");
					player.awaiting = false;
					player.askHello.clear();
					reject(player, Protocol::REJECT_JOIN_TIMEOUT);
					changed = true;
				}
			}
			if (changed) {
				tellHost(Protocol::HostResult::kNone, Protocol::HostAction::kKick);
			}
		});

		// What waits for a player's budget to refill: a hello, the world state, their latest face.
		{
			std::vector<ConnectionKey> waiting;
			for (const auto& [key, player] : players) {
				if (!player.waitingHello.empty()) {
					waiting.push_back(key);
				}
			}
			// (A hello can drop another connection, so each is looked up again.)
			for (const auto key : waiting) {
				if (const auto it = players.find(key); it != players.end() && !it->second.kicked && worldStateReady(it->second)) {
					const auto hello = std::exchange(it->second.waitingHello, {});
					if (!step("a hello that waited", [&] { welcome(it->second, hello); })) {
						letGo(it->second);
					}
				}
			}
		}
		step("shared storage", [&] { pileWork(Clock::now()); }, Need::kSession);
		// (Each player on their own: what can't be done for one holds up nobody else.)
		for (auto& entry : players) {
			const auto key = entry.first;
			auto&      player = entry.second;
			if (!step("the world a player asked for", [&] {
				if (player.welcomed && player.worldStateOwed && allowWorldState(player)) {
					player.worldStateOwed = false;
					sendWorldState(key, player.owedFrom);
					sendCaughtUp(player);
					sendShorts(player, player.owedFrom);
					player.worldStale = false;
					if (std::exchange(player.workshopOwed, false)) {
						sendWorkshop(player);
					}
					log(std::format("server: sent player {} the world they asked for", player.id));
				}
			})) {
				letGo(player);  // (it is marked sent)
			}
			step("a player's news", [&] {
				if (player.welcomed && player.faceDirty && player.face && now - budgetOf(player).lastFace >= options.faceInterval) {
					player.faceDirty = false;
					budgetOf(player).lastFace = now;
					broadcast(Protocol::Encode(*player.face, Protocol::MessageType::kPlayerFace), true, key);
				}
				flushRename(player, now);
				flushSneaks(player, now);
				if (player.welcomed && player.reloadOwed && now - player.reloadToldAt >= options.reloadToldEvery) {
					tellReloaded(player, now);
				}
				if (player.welcomed && player.heldDropRecord && now - player.dropRecordAt >= DROP_RECORD_INTERVAL) {
					const auto record = std::exchange(player.heldDropRecord, std::nullopt);
					answerDropRecord(player, *record, player.heldRecordBefore, now);
				}
			});
		}

		// Relay changed player states to everyone else.
		for (const auto& entry : players) {
			const auto  key = entry.first;
			const auto& receiver = entry.second;
			if (!receiver.welcomed) {
				continue;
			}
			step("the players' states", [&] {
				Protocol::PlayerStates batch{ tick, {} };
				for (const auto& [otherKey, other] : players) {
					if (otherKey != key && other.welcomed && other.hasState && other.stateDirty) {
						batch.players.push_back({ other.id, other.state });
					}
				}
				if (!batch.players.empty()) {
					send(key, Protocol::Encode(batch), false);
				}
			});
		}
		for (auto& [key, player] : players) {
			player.stateDirty = false;
		}

		step("the saves' copies", [&] { keepCopies(now); });
		step("the look at a loaded save", checkBack);  // after them: the loaded save may be one just made
		// The session goes to disk when it changed (checked every saveInterval), when asked (the host's game
		// saves, or its connection goes), when a save failed and its wait is over, and when the server stops.
		if (saveRequested.exchange(false)) {
			nextSave = now + options.saveInterval;
			step("saving the session", [&] { saveSession(); });
		} else if (saveRetry.Due(now)) {
			nextSave = now + options.saveInterval;
			step("saving the session", [&] { saveSession(); });
		} else if (now >= nextSave) {
			nextSave = now + options.saveInterval;
			// While a save is failing the retry above decides when to try, not each check.
			if (revision != lastSavedRevision && !saveRetry.Failing()) {
				step("saving the session", [&] { saveSession(); });
			}
		}
	}
	step("the saves' copies", [&] { keepCopies(Clock::now()); });  // (a save just before the game quit)
	if (!copiesOwed.empty()) {
		log(std::format("server: {} saves have no copy of the session: hosting stopped before the host's last moves were in", copiesOwed.size()));
	}
	// One last try, whatever the wait: the file may be free again by now.
	bool saved = false;
	step("saving the session", [&] { saved = saveSession(true); });
	if (!saved) {
		log("server: could not save the session when the server stopped; the last save that worked is what it keeps");
	}

	for (auto& transport : transports) {
		step("closing the connections", [&] { transport->Close(); });
	}
}
