#pragma once

#include "server/ServerParts.h"

// One run of the server's thread (Server::Run): everything the session holds while it is up, and a handler for each message.
// It lives as long as the run does and only its thread uses it. The handlers are by subject, each in a file of its own:
//
//   ServerSession.cpp    The saved session: read as the server starts, written as it changes, its copies beside the host's saves, and a fresh one.
//   ServerSending.cpp    Sending to one or all, each player's budgets, and finding a player.
//   ServerWorld.cpp      What a joiner is sent of the world, and the world's own things: doors, traps, objects, markers, time, radio.
//   ServerJoin.cpp       Coming in and going: the challenge, the hello, the welcome, and what a player who leaves lets go of.
//   ServerPlayers.cpp    The players themselves: where they are, how they look, what they say and do to each other.
//   ServerDeaths.cpp     Hits on NPCs and their deaths: health, damage sent on to whoever runs one, and who killed it.
//   ServerNpcs.cpp       Who runs each NPC, its gear, name, seat and rolls, companions, and the power armor frames lent.
//   ServerItems.cpp      Containers, and items dropped for others.
//   ServerStorage.cpp    Shared storage: who keeps each container, views of it, and the one pile (StorageBook.h, StoragePile.h).
//   ServerChoices.cpp    Story choices that shut each other out (StoryChoices.h): the first to ask makes one for the session.
//   ServerAccess.cpp     Who may use a container of shared storage (StorageAccess.h), and what the others are told and handed.
//   ServerWorkshop.cpp   Settlements: building, what waits for the host, power, damage, racks, settlers and attacks.
//   ServerQuests.cpp     Quests: stages, stories, rewards, quest terminals, and the deaths quests count.
//   ServerHost.cpp       What the host decides: kicks, bans, the lock, the password, the rules, the console, and bug reports.
//   ServerLoop.cpp       The server's thread: each message to its handler (handlePacket), and what is done by time (Run).
//
// A message comes in through takeMessage and handlePacket (ServerLoop.cpp), which names its handler. What is written to the
// session file is read and written in ServerSession.cpp.

namespace ServerParts
{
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

	// Power armor frames lent between players (src/game/FrameLoan.h), by spawn id, or a placed frame's own: a frame its owner's
	// game shares, asked for by a friend (granted false) or lent to them, with the kit lent. One loan per frame and one per
	// borrower. Each ends with a return, the borrower leaving or loading a save, or the spawn ending. Not saved, as spawns are not.
	struct Loan
	{
		Protocol::FrameLending lending;  // ownerId, borrowerId, spawnId; the kit once granted
		bool                   granted = false;
	};

	// A plugin NPC's vendor factions (protocol 86), as each game's own scripts put it in them: the games are told the union, kept as its
	// entry in npcIdentities (a vendor list with no roll in it), which is never saved: the games say it again.
	struct VendorWord
	{
		std::vector<Protocol::FactionRank> factions;
		std::uint16_t                      chests = 0;  // how many level chests its store sells from there (NpcIdentity::level)
	};

	// The containers the host's game gave back a moment ago (StorageBook::Release), with the players who were viewing each:
	// their moves still on the way are refused for STORAGE_GIVEN_BACK_FOR (takeContainerChange). Not saved.
	struct StorageGivenBack
	{
		std::vector<std::uint32_t> viewers;
		Clock::time_point          at;
	};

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

	// Who reported each death this run, and when: that player alone may say once where its corpse came to rest
	// (Protocol::CORPSE_REST_WINDOW). Not saved.
	struct RestFrom
	{
		std::uint32_t     playerId = 0;
		Clock::time_point at{};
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

	enum class Need
	{
		kNo,
		kSession,  // the server stops, saved, when it fails every time for PartGuard::GIVE_UP_AFTER
	};

	class ServerRun
	{
	public:
		explicit ServerRun(Server& a_server) :
			server(a_server)
		{}

		void Run();

	private:
		using DirectRequest = Server::DirectRequest;
		using CopyRequest = Server::CopyRequest;

		// The server's own, which other threads set or read (Server.h).
		Server&                                              server;
		Server::LogFn&                                       log = server.log;
		Server::Options&                                     options = server.options;
		std::vector<std::unique_ptr<ServerTransport>>&       transports = server.transports;
		const std::array<std::uint8_t, Protocol::PROOF_SIZE>& hostToken = server.hostToken;
		const bool&                                          hasHostToken = server.hasHostToken;
		std::atomic<bool>&                                   stopRequested = server.stopRequested;
		std::atomic<bool>&                                   saveRequested = server.saveRequested;
		std::atomic<bool>&                                   handOutAsked = server.handOutAsked;
		std::atomic<bool>&                                   handedOut = server.handedOut;
		std::mutex&                                          directMutex = server.directMutex;
		std::condition_variable&                             directDone = server.directDone;
		std::shared_ptr<DirectRequest>&                      directRequest = server.directRequest;
		std::atomic<bool>&                                   directOpen = server.directOpen;

		// ---- What the session holds ----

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
		std::uint64_t                             sessionId = NewSessionId();
		RadiantRuns                               radiantRuns;  // the radiants' runs passed on, by whose they are
		// The password as clients can send it (the wire format caps its length). The host can change it (HostCommand).
		std::string password{ options.password.substr(0, Protocol::MAX_PASSWORD_LENGTH) };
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
		// Host controls: nobody new joins while locked (not saved: a restart opens it again) but those who joined during
		// this server run and dropped out, and the host's bans.
		bool                        locked = false;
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
		// A world state can't carry more of a table than this.
		const std::size_t maxWorldEntries = (std::min)(options.maxWorldEntries, Protocol::MAX_WORLD_STATE_ACTORS);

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
		BenchNumbersBook::Book                                benchNumbers;   // what each settlement's workshop bar shows, as the game that runs it said (protocol 74; not saved: that game says again)
		SettlerRoster::Book                                   settlerRoster;  // the settlers of the host's settlements, as its game said (protocol 76; not saved: its game says again)
		TakenPieces::Book                                     takenPieces;    // the pieces there that have a settler (0.43.0; the same)
		SettlerJobs::Book                                     settlerJobs;    // the settlers there, loaded or not, and their jobs (the same)
		SettlementRunners::Book                               settlementRunners;  // whose game runs each settlement (those friends run are saved; what each player owns their game says again)
		ClearedJunk::Book                                     clearedPieces;      // what those friends had scrapped there before the session (not saved: their games say again)
		bool                                                  clearedFullLogged = false;
		RaidBook::Book                                        raidBook;  // the players' raids on settlements, and who died in them (dead for the raiders alone; saved)
		RaidGoals::Book                                       raidGoals;  // what those raids ask of their raiders (not saved: their games say again)
		bool                                                  raidGoalsRefusedLogged = false;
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
		const std::size_t                                            maxObjectPlaces = (std::min)(options.maxObjectPlaces, ObjectMovers::MAX_PLACES);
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
		static constexpr auto TERMINAL_CHOICE_LIFE = std::chrono::minutes{ 10 };
		std::array<std::optional<TerminalRow>, Protocol::TERMINAL_ROWS> terminalChoices;
		std::unordered_map<std::uint32_t, Loan> loans;
		// Who last used each frame a plugin placed (common/FrameUseBook.h): whose suit it is, and so who may take it over by what
		// their save remembers and who may lend it. Saved (layout 63).
		FrameUseBook::Book                      frameUses;
		// Placed frames their owner's game let go of while they were lent or asked for: released once that is over.
		std::unordered_set<std::uint32_t>       heldReleases;
		// The pieces on each frame a game made and shares as a spawn (Protocol::FrameKit, 0.33.0), by spawn id, and on each a
		// plugin placed, by its own (0.46.0): its owner's latest word, told to a joiner after the spawns. One its teller runs no
		// more is dropped as a joiner is welcomed and as a kit comes (forgetFrameKits).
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
		// The numbers of the weapons and armor in it (Options::storageGear), and how many each friend's game added in this run, by player
		// id: a number is never given back, so no friend may use them all up. The host has no limit. The numbers are saved with the session.
		struct GearAdded
		{
			std::size_t classes = 0;
			bool        fullLogged = false;
		};
		GearTable::Table                                      gear;
		bool                                                  gearKept = false;  // the session file had numbers
		bool                                                  gearFullLogged = false;  // the whole table is full
		bool                                                  giftsWait = false;  // gifts and the pile are put right once the session can be saved again
		bool                                                  giftStaysLogged = false;  // the first gift the pile couldn't take in is logged
		// Who may use its containers, and when the shares of those who may not are looked for next (handOutShut).
		StorageAccess::Book                                   storageAccess;
		Clock::time_point                                     storageShutLook{};
		// ... and only if something of this isn't as at the last look, or storageShutDue says so.
		struct ShutSeen
		{
			struct Who
			{
				ConnectionKey key = 0;
				std::uint64_t identity = 0;
				bool          here = false;     // welcomed, and in the world the session has
				bool          settled = false;  // storageSettled

				bool operator==(const Who&) const = default;
			};
			std::uint64_t    shares = 0;  // StoragePile::Book::Changes
			bool             full = false;     // no room in the log for a change of the host's own
			bool             noWay = false;    // ... nor for a share's way back, which room is kept for
			std::vector<Who> players;

			bool operator==(const ShutSeen&) const = default;
		};
		ShutSeen                                              storageShutSeen;
		bool                                                  storageShutDue = true;  // a rule, a keeper, a listing, a settle, the switch, a session read
		static constexpr auto                                 STORAGE_SHUT_LOOK = std::chrono::milliseconds{ 250 };
		std::unordered_map<std::uint32_t, GearAdded>          gearAdded;
		static constexpr std::size_t                          MAX_GEAR_ADDED = Protocol::MAX_GEAR_NUMBERS / 4;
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
		std::unordered_map<std::uint32_t, StorageGivenBack>   storageGivenBack;
		TokenBucket                                          storageViewsAll{ STORAGE_VIEW_TOTAL_BURST, STORAGE_VIEWS_TOTAL_PER_SECOND };  // every player's views' contents
		bool                                                  aheadLogged = false;  // a player counting more container changes than we have
		// The container changes read back from the session file at this run's start (none: a session this run began). The
		// changes past them in a game's count that this run hasn't sent it are the last run's, lost with its end (sendWorldState).
		std::optional<std::size_t>                            changesReadBack;
		std::unordered_set<std::uint64_t>                     countedThisRun;  // Hello::identity of the games sent a world state this run
		std::vector<Protocol::QuestStage>                     questStages;  // in order, no repeats
		StoryBook                                             stories;      // the host's plan of quest mods' stories (0.35.0)
		StoryChoices::Book                                    storyChoices;  // who may make which story choice; not in the session file: its stages settle one
		AliasPieces::Book                                     aliasPieces;  // the built pieces its quests' aliases hold in the host's game; not in the session file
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
		std::unordered_map<std::uint32_t, NpcSpot> npcSpots;
		FarNpcs::Book                              farNpcs;  // which NPCs' states each player is sent less often (FarNpcs.h); not saved
		std::unordered_map<std::uint32_t, RestFrom> restFrom;
		static constexpr std::size_t MAX_DEATH_POSITIONS_SENT = 500;  // the same, for the repeat check (quest << 16 | stage)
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
		static constexpr std::size_t kMaxBlanks = std::size_t{ 1 } << 20;
		std::size_t           blankChanges = 0;

		// A full table stops that kind of sharing for everyone (until the session file goes), so the log says
		// when one gets near, once at 80% and once full.
		std::array<bool, kTables> nearFullLogged{};
		std::array<bool, kTables> fullLogged{};

		// The saved session, if any: adopted as this run's session (the first player's load order must
		// match, or the hello path starts a fresh one). Saved again every few seconds while it changes.
		const std::filesystem::path sessionPath{ options.sessionFile };
		// Counts every change to what is saved, so one that leaves the counts as they were (a door closed again, a
		// settlement object moved) is saved too. The time of day isn't counted: it changes every second, and is
		// written with any other change, on the host's game saves and when the server stops.
		std::uint64_t revision = 0;
		std::uint64_t lastSavedRevision = 0;
		// A save that failed is tried again on its own, with a growing wait, whether or not anything else changed since:
		// the time of day alone is never a change, so a save the host's game asked for would otherwise be lost.
		SaveRetry  saveRetry{ options.saveInterval };
		// Whether the file at sessionPath is this session's to replace: not one kept before a session that began unsaved.
		bool       fileIsOurs = options.saveSession;
		Clock::time_point nextSave{};

		// The copies the host's saves asked for (KeepCopy). One whose moment never comes (the host's connection went) is given up:
		// a copy without the host's last moves would hand them out twice. That save then has none, and loading it carries on.
		static constexpr auto COPY_WITHIN = std::chrono::seconds{ 10 };
		std::vector<std::pair<CopyRequest, Clock::time_point>> copiesOwed;

		// The answer to a player's numbered damage report (Protocol::DamageAnswer), to that player if they are still here.
		std::size_t       damageRefused = 0;  // by the server itself, since the last line about them
		Clock::time_point damageRefusedLogged{};
		std::size_t       damageRerouted = 0;  // sent on to the runner on record after the game it went to said it doesn't run the NPC, since the last line
		Clock::time_point damageReroutedLogged{};
		static constexpr std::size_t                        MAX_ROUTED_DAMAGE = 8192;
		static constexpr std::uint8_t                       MAX_HOPS = 2;
		static constexpr auto                               ROUTE_KEEP = std::chrono::minutes{ 3 };
		std::unordered_map<std::uint64_t, Routed>    routedDamage;

		// High fives, hugs and holding hands (common/TogetherBook.h), with each player where their game last said.
		TogetherBook::Book together{ [&](std::uint32_t a_id) -> std::optional<TogetherBook::Place> {
			for (const auto& [key, player] : players) {
				if (player.id == a_id && player.welcomed && !player.kicked && player.hasState && player.status) {
					return TogetherBook::Place{ !player.status->downed && player.status->health > 0, player.state.cell, player.state.worldspace, player.state.x, player.state.y, player.state.z };
				}
			}
			return std::nullopt;
		} };
		// The whole group down (common/GroupBook.h): where each downed player's game would start them again.
		GroupBook groupDown;

		// Each message and each timed step of the server's thread runs under a guard of its own (game/PartGuard.h):
		// one that throws is logged by what it is, and the rest goes on for everyone.
		std::map<std::pair<std::string_view, std::size_t>, PartGuard::Watch> stepWatches;  // those that failed: one that works costs nothing more
		bool                                                      broken = false;  // a step the session can't do without fails every time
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
		// How near a player must be to an NPC to have it loaded in their game, outdoors (an interior is loaded whole).
		static constexpr float REVIVE_REACH = 8192.0f;
		bool storageFullLogged = false;
		bool putBackFullLogged = false;  // what an NPC took of friends' shares waits for room in the log
		static constexpr auto GOODBYE_HEARD_WITHIN = std::chrono::seconds{ 2 };  // past pileLeaveLimit; under Session's GOING_WITHIN
		std::vector<std::size_t> directSlots;

		std::map<Protocol::MessageType, PartGuard::Watch>         messageWatches;  // those of a type that failed
		std::unordered_set<std::uint64_t>                         joinedForLoss;   // who was let go once for a Loss::kJoinAgain
		std::unordered_map<std::uint64_t, PartGuard::LetGo>       lettingGo;       // by the identity their game says hello with

		// ---- ServerSession.cpp ----
		void Begin();
		StageAuthority::Quest questOf(std::uint32_t a_quest);
		bool ofSessionPlugin(std::uint32_t a_id);
		std::size_t changesUsed();
		void noteFill(Table a_table, std::size_t a_size);
		void touched();
		SessionFile::Snapshot snapshotNow();
		bool saveSession(bool a_stopping = false);
		void keepCopies(Clock::time_point a_now);
		void checkBack();
		void resetWorld();

		// ---- ServerSending.cpp ----
		void send(ConnectionKey a_key, const std::vector<std::uint8_t>& a_packet, bool a_reliable);
		void settle(Player& a_player);
		void disconnect(Player& a_player);
		std::string describe(ConnectionKey a_key);
		void unbindBudget(Player& a_player);
		void bindBudget(Player& a_player, BudgetKey a_key);
		Budget& budgetOf(Player& a_player);
		void broadcast(const std::vector<std::uint8_t>& a_packet, bool a_reliable, ConnectionKey a_except);
		std::size_t welcomedCount();
		void reject(Player& a_player, std::string_view a_reason);
		bool allowEvent(Player& a_player);
		bool spend(Player& a_player, TokenBucket RateBudget::*a_kind, Clock::time_point a_now);
		bool worldStateReady(Player& a_player);
		bool allowWorldState(Player& a_player);
		bool withinShare(Player& a_player, Table a_table);
		ConnectionKey keyOfPlayer(std::uint32_t a_id);
		const Player* hostPlayer();
		static bool nearLately(const Player& a_player, std::uint32_t a_cell, std::uint32_t a_worldspace, float a_x, float a_y, float a_z, float a_range);
		bool nearPointLately(const Player& a_player, float a_x, float a_y, float a_z, float a_range);
		bool nearPlayerLately(const Player& a_player, const Player& a_other, float a_range);
		void refusedOnce(Player& a_player, std::string_view a_kind, std::string_view a_what);
		const FormIds::Mapper* numberingOf(Player& a_player);
		Player* playerById(std::uint32_t a_id);
		static std::string tlaNonce(std::uint64_t a_nonce);
		static std::string tlaDrop(std::uint32_t a_dropId);
		Player* localHost();
		static bool nearPlayer(const Player& a_player, std::uint32_t a_cell, std::uint32_t a_worldspace, float a_x, float a_y, float a_z, float a_range);
		static std::uint64_t nowUnix();

		// The check of a real run against the TLA+ model of item pickups (specs/tla/README.md, "Checking a real run"): a line
		// "[tla] s <event> ..." for each step of specs/tla/ItemPickup.tla the server takes, read by tools/tla/logtrace.py. Each
		// is a player's report, claim or record (a few a minute), players by number: no names. Nothing here changes what the
		// server does.
		static std::string tlaIds(const auto& a_ids, auto a_format)
		{
			std::string out;
			std::size_t n = 0;
			for (const auto& id : a_ids) {
				if (n++ == 64) {
					return out + std::format(",+{}", a_ids.size() - 64);
				}
				out += (out.empty() ? "" : ",") + a_format(id);
			}
			return out.empty() ? std::string{ "-" } : out;
		}

		// ---- ServerWorld.cpp ----
		void tellRadio(const std::vector<RadioBook::Word>& a_words);
		void sendMarkers(ConnectionKey a_to);
		void sendWorldState(ConnectionKey a_to, std::uint32_t a_containerFrom);
		void sendCaughtUp(const Player& a_player);
		void sendShorts(Player& a_player, std::uint32_t a_containerFrom);
		void giveWorldState(Player& a_player, std::uint32_t a_containerFrom);
		void handleWorldOrigin(Player& a_player, std::span<const std::uint8_t> a_data);
		void handlePickup(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleRefState(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleTimeScale(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleTime(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleRadio(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleActivation(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleObjectHold(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleObjectRest(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleExplosion(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleDestruction(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleTrap(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleMarkers(Player& a_player, std::span<const std::uint8_t> a_data);
		void tellReloaded(Player& a_player, Clock::time_point a_now);
		void handleWorldRequest(Player& a_player, std::span<const std::uint8_t> a_data);
		void tellPipBoy(const Player& a_player, bool a_plays);

		// ---- ServerJoin.cpp ----
		void sendLoadOrder(Player& a_player, Clock::time_point a_now);
		void leave(const Player& a_player);
		void sendChallenge(Player& a_player, Clock::time_point a_now);
		void handleHello(Player& a_player, std::span<const std::uint8_t> a_data, bool a_again);
		void handleLeaving(Player& a_player, std::span<const std::uint8_t> a_data);
		void welcome(Player& a_player, std::span<const std::uint8_t> a_data);

		// ---- ServerPlayers.cpp ----
		void sayTogether(const std::vector<TogetherBook::Word>& a_words, ConnectionKey a_except);
		void endTogether(const Player& a_player, ConnectionKey a_except);
		void handleState(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleFace(Player& a_player, std::span<const std::uint8_t> a_data);
		void handlePlayerHit(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleShot(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleKillMove(Player& a_player, std::span<const std::uint8_t> a_data);
		void handlePlayerGrab(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleVitals(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleStatus(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleLoading(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleRide(Player& a_player, std::span<const std::uint8_t> a_data);
		void handlePing(Player& a_player, std::span<const std::uint8_t> a_data);
		void flushSneaks(Player& a_player, Clock::time_point a_now);
		void handleSneak(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleBossShield(Player& a_player, std::span<const std::uint8_t> a_data);
		void handlePingWord(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleChat(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleTogether(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleGroupDown(Player& a_player, std::span<const std::uint8_t> a_data);
		void startGroupAgain(Clock::time_point a_now);
		void handlePlacing(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleVehicle(Player& a_player, std::span<const std::uint8_t> a_data);
		void flushRename(Player& a_player, Clock::time_point a_now);
		void handleRename(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleLine(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleXp(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleVoice(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleRevive(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleEquipment(Player& a_player, std::span<const std::uint8_t> a_data);
		void handlePlayerFactions(Player& a_player, std::span<const std::uint8_t> a_data);

		// ---- ServerDeaths.cpp ----
		void answerDamage(std::uint32_t a_hitter, const Protocol::DamageAnswer& a_answer);
		static std::uint64_t routeKey(std::uint32_t a_hitter, std::uint32_t a_seq);
		void noteRouted(std::uint32_t a_hitter, std::uint32_t a_seq, std::uint32_t a_refId, std::uint32_t a_to, Clock::time_point a_now,
			Protocol::BlowBy a_byKind = Protocol::BlowBy::kPlayer, std::uint32_t a_by = 0);
		void answerRoutedTo(std::uint32_t a_gone);
		void noteHostHadAlive(const Player& a_player, std::uint32_t a_refId);
		void noteFighting(Player& a_player, std::uint32_t a_refId, Clock::time_point a_now);
		bool wasFighting(const Player& a_player, std::uint32_t a_refId, Clock::time_point a_now);
		void noteRan(std::uint32_t a_playerId, std::uint32_t a_refId, Clock::time_point a_now);
		std::uint32_t friendsKill(const Player& a_reporter, const Protocol::ActorDeath& a_death, Clock::time_point a_now);
		void remindDead(Player& a_player, std::uint32_t a_refId, Clock::time_point a_now);
		void creditKill(const Protocol::ActorDeath& a_death);
		bool friendNear(const Player& a_host, const Protocol::ActorDeath& a_death);
		void handleSpawnDeath(Player& a_player, Protocol::ActorDeath a_death);
		void handleDeath(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleHealth(Player& a_player, std::span<const std::uint8_t> a_data, Protocol::MessageType a_out);
		void handleDamageAnswer(Player& a_player, std::span<const std::uint8_t> a_data);

		// ---- ServerNpcs.cpp ----
		void updateSessionLevel(ConnectionKey a_leaving);
		void sendOwners(const std::vector<Protocol::ActorOwner>& a_owners, ConnectionKey a_to);
		void settleVendor(std::uint32_t a_ref, std::uint32_t a_by);
		void forgetVendorWord(std::uint32_t a_playerId);
		// Whether the frame is that player's to tell of: a spawn of theirs, or a frame a plugin placed that their game runs.
		bool runsFrame(std::uint32_t a_ref, std::uint32_t a_playerId) const;
		// A kit lasts as long as the one who told it runs the frame: the next to run it tells its own.
		void forgetFrameKits();
		void releaseAll(std::uint32_t a_playerId);
		void tellCompanions(const std::vector<CompanionBook::Change>& a_changes, ConnectionKey a_except);
		void tellAskOver(const Protocol::FrameLending& a_loan);
		void endLoansOfGoneSpawns();
		std::size_t ownedBy(std::uint32_t a_playerId);
		std::size_t companionsOf(std::uint32_t a_playerId);
		void handleClaims(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleNpcEquipment(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleNpcSeat(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleNpcName(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleNpcIdentity(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleRelease(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleCompanion(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleSpawn(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleFrameKit(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleFrameUses(Player& a_player, std::span<const std::uint8_t> a_data);
		void judgeFrameUses(ConnectionKey a_leaving = 0);
		void useFrames(Player& a_player, const std::vector<Protocol::FrameUse>& a_uses, bool a_live);
		std::uint32_t frameLender(std::uint32_t a_frame);
		void releaseHeld();
		void handleBorrow(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleLend(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleReturn(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleActorStates(Player& a_player, std::span<const std::uint8_t> a_data);
		static std::optional<FarNpcs::Place> placeOf(const Player& a_player);
		void relayActorStates(const Player& a_runner, const std::vector<Protocol::ActorState>& a_states, Clock::time_point a_now);
		void sendFarNpcs(const Player& a_to, Clock::time_point a_now);

		// Loans a_ends picks end: a lent one with kFrameReturned (ended) to everyone, so the owner's game shows its frame where
		// it stood; one only asked for with a refusal to whoever asked, when they are still here, and its end to the owner.
		void endLoans(auto a_ends)
		{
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
			releaseHeld();
		}

		// ---- ServerItems.cpp ----
		std::uint32_t builtHolderKey(const Player& a_player, const Protocol::ContainerChange& a_change);
		std::uint32_t builderFor(const WorkshopStore::Key& a_key, const Player& a_to);
		Protocol::IndexedContainerChange containerChangeFor(const Protocol::IndexedContainerChange& a_change, const Player& a_to);
		Protocol::DroppedItem dropFor(const Protocol::DroppedItem& a_drop, const Player& a_to);
		void sendDrop(const Player& a_to, const Protocol::DroppedItem& a_drop);
		void broadcastDrop(const Protocol::DroppedItem& a_drop, ConnectionKey a_except);
		void sendTrade(const Player& a_to, const Protocol::DroppedItem& a_drop);
		void announceDrop(const Protocol::DroppedItem& a_drop, ConnectionKey a_except);
		void tradeGone(const Protocol::DropGone& a_gone, std::uint32_t a_owner, std::uint32_t a_receiver);
		std::uint32_t numberByNobody(const Protocol::ContainerChange& a_change);
		void sumBuilt(const Player& a_player, std::span<const Protocol::ContainerChange> a_changes);
		void takeContainerChange(Player& a_player, std::optional<Protocol::ContainerChange> change, bool a_late);
		void handleContainer(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleMachineMoves(Player& a_player, std::span<const std::uint8_t> a_data);
		void builtGone(const WorkshopStore::Key& a_key);
		void giftsHolderGone(std::uint32_t a_holder, std::uint32_t a_builder, const std::optional<std::array<float, 3>>& a_at);
		std::vector<Protocol::DroppedItem> laidDrops(const Protocol::DroppedItem& a_drop);
		void dropsChanged();
		void handleReportDrop(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleClaimDrop(Player& a_player, std::span<const std::uint8_t> a_data);
		void answerDropRecord(Player& a_player, const Protocol::DropRecord& a_record, std::uint32_t a_saidBefore, Clock::time_point a_now);
		void handleDropRecord(Player& a_player, std::span<const std::uint8_t> a_data);

		// ---- ServerStorage.cpp ----
		void tellViewsClosed(const std::vector<StorageBook::Closed>& a_closed);
		void forgetLinks(const Player& a_player);
		void closeOwnViews(const Player& a_player);
		void sendStorageOwners(const std::vector<Protocol::StorageOwner>& a_owners, ConnectionKey a_to);
		bool pileOn();
		bool pileKept();
		void pileLog();
		bool logFull(std::size_t a_more = 1);
		std::optional<std::int64_t> heldNow(std::uint32_t a_container, std::uint32_t a_item);
		void sendNumbered(std::size_t a_first);
		void pileDebt(std::uint32_t a_player, std::uint32_t a_container, std::uint32_t a_item, std::int32_t a_count, std::int64_t a_unpaid);
		bool gearOn();
		bool gearOpen();
		void openGear();
		void handleNameGear(Player& a_player, std::span<const std::uint8_t> a_data);
		[[nodiscard]] bool listGear(Player& a_player, Protocol::StorageListing& a_listing);
		std::uint32_t sessionGear(const Player& a_player, std::uint32_t a_item);
		bool canHold(std::uint32_t a_player, std::uint32_t a_item);
		bool canHoldGear(std::uint32_t a_player, const Protocol::GearEntry& a_entry);
		std::uint32_t giftGear(const Protocol::DroppedItem& a_gift);
		void settleGifts();
		void tellGear(Player& a_player, const std::set<std::uint32_t>& a_items);
		void tellGearIn(Player& a_player, std::span<const Protocol::IndexedContainerChange> a_changes);
		// ... and among what a message lists (stacks, totals).
		template <class Entries>
		void tellGearOf(Player& a_player, const Entries& a_entries)
		{
			if (!gearOn()) {
				return;
			}
			std::set<std::uint32_t> items;
			for (const auto& entry : a_entries) {
				if (Protocol::IsGearNumber(entry.item)) {
					items.insert(entry.item);
				}
			}
			tellGear(a_player, items);
		}
		void showContents(Player& a_player, const Protocol::StorageListing& a_contents);
		void handleReportStorage(Player& a_player, std::span<const std::uint8_t> a_data);
		void tellViewers(std::uint32_t a_container);
		void handleOthersTook(Player& a_player, std::span<const std::uint8_t> a_data);
		void putBackTaken();
		void releaseStorage(std::uint32_t a_keeper, std::uint32_t a_container);
		void handleReleaseStorage(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleBenchLinks(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleViewStorage(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleStorageShort(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleStorageSettle(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleReportStash(Player& a_player, std::span<const std::uint8_t> a_data);
		void handlePileDone(Player& a_player, std::span<const std::uint8_t> a_data);
		void sharesOut(const std::vector<StoragePile::Book::Share>& a_shares);
		void pileWork(Clock::time_point a_now);
		bool turnStorage(Protocol::SessionRules& a_rules, bool a_on);
		void storageBegins();

		// ---- ServerAccess.cpp ----
		bool mayUse(const Player& a_player, std::uint32_t a_container);
		bool seesInside(const Player& a_player, std::uint32_t a_container);
		bool hidesChange(const Player& a_player, const Protocol::IndexedContainerChange& a_change);
		void hideMarks(const Player& a_player, std::vector<Protocol::PileMark>& a_marks);
		bool hidesGift(const Player& a_player, const Protocol::DroppedItem& a_drop);
		bool ownsContainer(const Player& a_player, std::uint32_t a_container);
		void tellAccess(const Player& a_player, std::uint32_t a_container);
		void welcomeAccess(Player& a_player);
		std::set<std::uint32_t> shutFrom(const Player& a_player);
		void accessChanged();
		void setStorageAccess(Player& a_player, std::uint32_t a_container, Protocol::AccessRule a_rule, std::span<const Protocol::SetStorageAccess::Change> a_changes);
		void handleSetStorageAccess(Player& a_player, std::span<const std::uint8_t> a_data);
		void handOutShut(Clock::time_point a_now);

		// ---- ServerWorkshop.cpp ----
		bool chosenBuilder(const Player& a_player);
		bool mayBuild(const Player& a_player);
		void tellBuildRight(const Player& a_player);
		void sendWorkshop(const Player& a_player);
		void sendOwnWorkshop(const Player& a_player);
		void tellWaitingPieces(const Player& a_player, std::uint32_t a_only = 0);
		void carryOut(const WaitingBuilds::Out& a_out);
		void handleWorkshopItem(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleWorkshopGone(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleWorkshopPower(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleWorkshopDamage(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleRackGear(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleRackWeapons(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleWorkshopRequest(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleWorkshopAnswer(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleWorkshopResources(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleSettlementAttack(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleSettlementOwner(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleBenchNumbers(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleSettlers(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleSettlerJobs(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleTakenPieces(Player& a_player, std::span<const std::uint8_t> a_data);
		// What the game that runs a settlement says of it, the host's or a friend's: its figures, its settlers' jobs, which pieces
		// have one. Which: the settlements meant.
		using Which = std::function<bool(std::uint32_t a_bench)>;
		bool  speaksFor(const Player& a_player, std::uint32_t a_bench) const;
		Which toldBy(const Player& a_player) const;
		void  forgetNumbers(const Which& a_which, ConnectionKey a_except);
		void  forgetJobs(const Which& a_which, ConnectionKey a_except);
		void  forgetTaken(const Which& a_which, ConnectionKey a_except);
		void  forgetTold(const Which& a_which, ConnectionKey a_except);  // all three
		void handleHostSettlements(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleOwnSettlements(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleRaidGoals(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleClearedPieces(Player& a_player, std::span<const std::uint8_t> a_data);
		void decideRunners();
		[[nodiscard]] Protocol::SettlementRunners runnersAndRaids() const;
		void sayRaids(const Player& a_player, const std::vector<Protocol::SettlementRaid>& a_raids);
		[[nodiscard]] bool isDead(std::uint32_t a_refId) const;
		void takeOutPieces(std::uint32_t a_runner, std::uint32_t a_bench);
		void takeOutPiecesOf(std::uint32_t a_player, std::uint32_t a_bench, const std::vector<Protocol::WorkshopItem>& a_gone);
		void handleBuiltStates(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleBuiltAnims(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleSetBuilders(Player& a_player, std::span<const std::uint8_t> a_data);

		// What a player's game says of its own workshop pieces (power, damage, what they count for), passed on as theirs: each
		// entry under who its piece is told as built by. A piece kept apart from their other character's (WorkshopStore::
		// BuilderOf) is the others' copy under that builder id, so its entries go in a message of that builder's, and never
		// reach the other character's piece of the same id.
		void relayOwnPieces(const Player& a_player, auto& a_states, Protocol::MessageType a_type)
		{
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
		}

		// ---- ServerQuests.cpp ----
		static std::uint64_t questKey(const Protocol::QuestStage& a_stage);
		std::vector<std::uint8_t> aliasDeathsFor(const Player& a_player);
		void tellAliasDeaths();
		void handleQuestAliasDeath(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleTerminalChoice(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleQuestDone(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleQuestReward(Player& a_player, std::span<const std::uint8_t> a_data);
		void takeUpStoryStages();
		void handleAliasPiece(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleAskChoice(Player& a_player, std::span<const std::uint8_t> a_data);
		std::function<bool(std::uint32_t, std::uint16_t)> sessionHasStage();
		[[nodiscard]] StoryChoices::Numbers choiceNumbers();
		const FormIds::Table& pluginTable();
		void tellChoiceOpen(const StoryChoices::Freed& a_freed);
		void freeChoicesOf(std::uint32_t a_player);
		void settleChoice(const Player& a_player, const Protocol::QuestStage& a_stage);
		void turnStories();
		void handleStoryPlan(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleStoryOffer(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleStoryPicks(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleStoryMove(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleQuestStage(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleRadiantStart(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleRadiantStage(Player& a_player, std::span<const std::uint8_t> a_data);

		// ---- ServerHost.cpp ----
		bool saveBans();
		Protocol::HostInfo hostInfo(Protocol::HostResult a_result, Protocol::HostAction a_action);
		void tellHost(Protocol::HostResult a_result, Protocol::HostAction a_action);
		void sayReports(const std::vector<ReportBook::Word>& a_words);
		void handleAskReports(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleReportAnswer(Player& a_player, std::span<const std::uint8_t> a_data);
		void handleReportPiece(Player& a_player, std::span<const std::uint8_t> a_data);
		Protocol::HostResult removePlayer(std::uint32_t a_id, bool a_ban, std::string_view a_by);
		Protocol::HostResult unban(std::uint64_t a_id, std::string_view a_by);
		Protocol::HostResult setLocked(bool a_locked, std::string_view a_by);
		Protocol::HostResult setPassword(std::string_view a_password, std::string_view a_by);
		Protocol::HostResult decideJoin(std::uint32_t a_askId, bool a_admit, std::string_view a_by);
		Protocol::HostResult setRules(const Protocol::LiveRules& a_asked, std::string_view a_by);
		Protocol::HostResult hostCommand(const Protocol::HostCommand& a_command, std::string_view a_by);
		void refuseNotHost(Player& a_player);
		void handleHostCommand(Player& a_player, std::span<const std::uint8_t> a_data);
		void devRule(std::string_view a_rule, bool a_on);
		bool setAllowed(const std::string& a_text, std::string_view a_who);
		void console(std::string_view a_line);

		// ---- ServerLoop.cpp ----
		void handlePacket(Player& a_player, std::span<const std::uint8_t> a_data);
		void applyDirect();
		void letGo(Player& a_player);
		void takeMessage(Player& a_player, std::span<const std::uint8_t> a_data);

		// Whether a_work got to its end. a_which: of several that fail or work each on their own (the transports).
		bool step(std::string_view a_label, auto&& a_work, Need a_need = Need::kNo, std::size_t a_which = 0)
		{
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
		}
	};
}
