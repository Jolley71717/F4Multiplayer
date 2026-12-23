#pragma once

#include "Protocol.h"
#include "Transport.h"

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

// The session server: relays player state and keeps the shared world state (kills, loot, doors,
// quests, NPC ownership). Runs on its own thread; used by the standalone F4MPServer.exe and by
// the game plugin when a player hosts.
class Server
{
public:
	struct Options
	{
		std::uint16_t port = 7779;
		std::size_t   maxPlayers = 4;
		std::string   password;  // empty = no password

		// The only source addresses that may connect over UDP, as the setting is written (common/AddressAllowList.h: IPv4
		// addresses and CIDR ranges, split by commas or spaces). Empty = every address. This machine is always let in,
		// and Steam connections don't come through it. Start refuses a list that names entries but none it can read.
		std::string allowedAddresses;

		// A joiner who comes by address (over a UDP connection from another machine: ServerTransport::Source) waits
		// until the host's own game lets them in (HostAction::kAdmit), is turned away (kRefuse) or it takes too long.
		// Steam friends, the host's own game and anyone returning to the session are never asked about. Off on a
		// dedicated server, which has no host.
		bool approveJoins = false;

		// The game is listed for anyone to find (common/SessionListing.h). While it is, whoever the transport doesn't know as
		// a friend of the host's (ServerTransport::IsFriend) is a stranger: they wait for the host's word whatever
		// approveJoins says, are known by their connection and never by what their game says it is, and can't ask again and
		// again (common/StrangerBook.h). A stranger stays one for the run, and once the game was listed newcomers are asked
		// about until the run ends: who found it while it was may still come. Only with a transport that can tell friends
		// apart (ServerTransport::TellsFriends). SetListed changes it as the server runs.
		bool listed = false;

		// Strangers may build, and use the storage the host's game keeps. Off: the server refuses all of it, and their games
		// are told (SessionRules::mayBuild).
		bool strangersBuild = false;

		// Accept UDP connections only from this machine (the host's own game), e.g. when friends
		// connect through Steam instead.
		bool udpLoopbackOnly = false;

		// The Hello::identity of the game this server runs in (0: none, a dedicated server). That game, connecting from
		// this machine and showing this run's host token (HostToken), is the host: its clock is the session's, and an NPC
		// it finds already dead in its save is dead for everyone. Any other connection from this machine (a bot, a tunnel
		// to another PC) is an ordinary player, and any other hello with this identity, from anywhere, is refused.
		std::uint64_t hostIdentity = 0;

		// Players can hurt each other (their hits on each other's stand-ins are passed on).
		bool friendlyFire = false;

		// Main story and faction quest progress is shared too, not just side quests (each
		// player's game decides what to apply; this only tells them the host's choice).
		bool sharedStory = false;

		// The host's rules for everyone (revive, real-time VATS and menus), sent with each welcome.
		Protocol::SessionRules rules;

		// The host's group VATS speed (bGroupVatsSlowdown, fGroupVatsSpeed; common/TimeScaleBook.h GroupSpeed): while anyone
		// is in VATS, every game runs at this time multiplier. 0: off (the default), each game keeps its own time. Sent in
		// kTimeScales, not the welcome, so the welcome's bytes stay as they are.
		float groupVatsSpeed = 0.0f;

		// Container changes one player may author in a session: one client cannot fill the shared table
		// (60,000) on its own. Held per player ID and, for the server's run, per budget (a reconnect with a
		// made-up identity doesn't renew it). Tests lower it.
		std::size_t maxContainerChangesPerPlayer = 30000;

		// The size of each of the session's shared tables (deaths, container changes, pickups, door
		// states, quest stages); at most, and by default, Protocol::MAX_WORLD_STATE_ACTORS. Tests lower it.
		std::size_t maxWorldEntries = 60000;

		// What one player's game may add to each of those tables (container changes: the setting above)
		// and to the settlements' built objects in one server run (until the host quits). The host's own
		// game has no limit. Generous: a player picks up and kills a few hundred things an hour.
		std::size_t maxWorldEntriesPerPlayer = 15000;
		std::size_t maxWorkshopItemsPerPlayer = 10000;
		// Of those, what one player's game may keep at one settlement (its workbench): every other game places a copy of each
		// piece there, in one place. Room for a very big settlement (a few thousand pieces); the host's own game has no limit.
		// --max-share scales it with the share (SettlementShareOf).
		std::size_t maxWorkshopItemsPerSettlement = 4000;
		// What a player's share of built objects gives them at one settlement: the same part of it as the defaults (4000 of
		// 10000), and room for one piece at least.
		[[nodiscard]] static constexpr std::size_t SettlementShareOf(std::size_t a_share)
		{
			const std::size_t part = a_share / 5 * 2 + a_share % 5 * 2 / 5;
			return part > 0 ? part : 1;
		}
		// Objects one player's game may give a kept place to (ObjectMovers::Places) in one server run. Well under its
		// 2048 (MAX_PLACES): a full Places forgets the place kept longest, so a joiner's made-up objects can't push out
		// the host's places. Held to at most a quarter of maxObjectPlaces (512) whatever is set (--max-share sets it with
		// the other shares).
		std::size_t maxObjectPlacesPerPlayer = 512;
		// How many objects' places the session keeps; at most, and by default, ObjectMovers::MAX_PLACES. Tests lower it.
		std::size_t maxObjectPlaces = 2048;

		// A player asking for the world state again (a reload, a rejoin) has a bucket of three, refilled
		// one per this. Past it, theirs is sent when the bucket refills. Tests shorten it.
		std::chrono::milliseconds worldStateRefill{ 10000 };

		// The others are told a player loaded a save (kPlayerReloaded) at most this often: each time, every game sends its
		// radiant runs going again. One asked for sooner goes when the time is up. Tests shorten it.
		std::chrono::milliseconds reloadToldEvery{ 2000 };

		// A player's face goes to the others at most this often (each change makes a new base form in
		// every game); the latest one follows when the time is up. Tests shorten it.
		std::chrono::milliseconds faceInterval{ 5000 };

		// A player who hurt an NPC, or tried to take it over, within this long is believed about killing it while
		// another player's game runs it (the takeover is refused for 5 s after one, and a kill in that time used to
		// be lost). Tests shorten it.
		std::chrono::milliseconds deathGrace{ 10000 };

		// A player who hits or talks to an NPC another player's game runs takes it over, unless it changed hands, or
		// its runner claimed it again (their game does with each hit of theirs on it, and every 2 s while they talk to
		// it), within this long: two players shooting one raider leave it with whoever hit it first, as long as they
		// keep hitting it, instead of trading it every few seconds and restarting its AI each time. Tests shorten it.
		std::chrono::milliseconds takeoverCooldown{ 5000 };

		// The host's game offering to run an NPC the session has dead brings it back for everyone (its cell reset:
		// the raiders of a camp cleared days ago). Believed only once this long has passed since the host's game
		// last asked for the session's world, and since the death: before that, its game may still have it alive
		// from a save older than the kill, or not have heard of the kill yet. Tests shorten it.
		std::chrono::milliseconds aliveAgainGrace{ 10000 };

		// A joiner's game that has an NPC alive which the session has dead (it offered to run it, hit it, or the NPC hit a
		// stand-in there: its cell reset in that game alone) is told the death again, so it kills its copy: first once
		// it has reported about the NPC for aliveAgainGrace (the host's game, walking in beside it, is given that long to
		// bring the NPC back for everyone instead), then at most this often for each NPC. Tests shorten it.
		std::chrono::milliseconds remindDeadEvery{ 5000 };

		// Plugins that may differ between players (texture, sound or UI mods): left out of what a joiner is
		// told differs. (Since protocol 36 any load order is let in and translated; a hello without a plugin
		// list still needs the session's, once these are left out.)
		std::vector<std::string> ignoredPlugins;

		// Where the session's world is saved (and loaded from at start), so it survives the host
		// quitting. Empty = not saved.
		std::string sessionFile;

		// How often the session file is checked for changes to write. Tests shorten it.
		std::chrono::milliseconds saveInterval{ 15000 };

		// Where the host's bans are kept (common/BanList.h), read at start and written at each change, so a ban outlives
		// the server. Empty = bans last until the server stops.
		std::string banFile;
	};

	// The refusal of a hello with Options::hostIdentity that isn't the host's own game (no host token, or not from this
	// machine): another game sharing that player.id file, which makes a new one once the file is gone.
	static constexpr std::string_view HOST_IDENTITY_REFUSAL = "This game has the host's identity: on this PC, delete F4Multiplayer_player.id and join again";

	using LogFn = std::function<void(std::string_view)>;

	explicit Server(LogFn a_log);
	~Server();

	Server(const Server&) = delete;
	Server& operator=(const Server&) = delete;

	// Binds the UDP port and starts the server thread. Players can also arrive through any extra
	// transports (e.g. Steam). Returns false if the port can't be bound.
	bool Start(const Options& a_options, std::vector<std::unique_ptr<ServerTransport>> a_extraTransports = {});
	// Stops the server thread; the session file is written first.
	void Stop();

	// The host's token for this run (Options::hostIdentity set): Protocol::PROOF_SIZE random bytes made by Start, which the
	// host's own game, in this process, puts in its hello's proof to its own server over this machine's loopback. Empty on
	// a dedicated server or before Start. Set before the server thread starts, read-only while it runs. Never logged.
	[[nodiscard]] std::span<const std::uint8_t> HostToken() const;

	// Writes the session file on the server thread's next tick, changed or not (the host's game is saving:
	// the file is then never older than the host's save). Any thread.
	void RequestSave() { saveRequested = true; }

	// A line typed at the dedicated server's console (help, players, kick <n>, ban <n>, bans, unban <n|alias|all>,
	// password [<text> | -], lock, unlock, allow <address | range | all>, disallow <n | address | range>, allowed): carried out
	// on the server thread's next tick, the answer in the log. The console is the server's owner, as the host's own game is
	// in a hosted one. Any thread.
	void Console(std::string a_line)
	{
		std::lock_guard lock{ consoleMutex };
		if (consoleLines.size() < 64) {
			consoleLines.push_back(std::move(a_line));
		}
	}

	// The host's own game changed the allowed addresses (its menu, Host controls): a_text, as Options::allowedAddresses is
	// written, holds for every new UDP connection from the server thread's next tick on; players already in stay. A list
	// that names entries but none that can be read is refused (logged) and the old one kept. In-process only, never from a
	// packet. Any thread.
	void SetAllowedAddresses(std::string a_text)
	{
		std::lock_guard lock{ consoleMutex };
		allowChange = std::move(a_text);
	}

	// The game is listed for anyone to find from the server thread's next tick on, or no longer (Options::listed). Players
	// already in stay as they are. In-process only, never from a packet. Any thread.
	void SetListed(bool a_listed)
	{
		std::lock_guard lock{ consoleMutex };
		listedChange = a_listed;
	}

	// Strangers are asked about by now: the game may be shown to them (Options::listed, taken over by the server's own
	// thread). False from the moment SetListed(false) is called. Any thread.
	[[nodiscard]] bool Listed()
	{
		std::lock_guard lock{ consoleMutex };
		return running && listedNow && listedChange.value_or(true);
	}

	// The dev channel's `rules set` on the host (the rig: a rule tried both ways in one session): a_rule ("perPlayerLoot" or
	// "sharedStorage") set to a_on for the session as it runs, on the server thread's next tick, and every game told
	// (kSessionRules). Shared storage turned on: each game is given the owner table and settles its moves, as a welcome
	// does; turned off: views of others' storage close. The book of who keeps what is kept either way, as a run with the rule
	// off keeps it. The answer is in the log. Never from the console or a player's packet. Any thread.
	void DevRule(std::string a_rule, bool a_on)
	{
		std::lock_guard lock{ consoleMutex };
		if (devRules.size() < 16) {
			devRules.emplace_back(std::move(a_rule), a_on);
		}
	}

	// The server's clock, which a test can move on (AdvanceClock) or stop (HoldClock). Nanoseconds.
	struct ClockControl
	{
		std::atomic<std::int64_t> skew{ 0 };  // added to the machine's steady clock
		std::atomic<std::int64_t> held{ 0 };  // the steady clock's reading the clock was stopped at; 0 while it runs
	};

	// For tests: moves the server's clock on by a_by, as if that long had passed (a cooldown, a refill, a grace period),
	// without waiting. Unless it is held, time still passes on its own as well. Any thread.
	void AdvanceClock(std::chrono::milliseconds a_by)
	{
		testClock.skew += std::chrono::duration_cast<std::chrono::nanoseconds>(a_by).count();
	}

	// For tests: stops the server's clock where it is, so it moves only by AdvanceClock. A test of what happens inside a
	// window (a rate limit's second) then can't be made late by a busy PC, and lets the window out by advancing, not by
	// sleeping. What the server does by time alone (dropping a connection that never said hello, rolling a second's
	// budgets) waits for the advance, so a test that holds the clock sends few heartbeats (ten a second are answered).
	void HoldClock()
	{
		const auto now = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
		testClock.held = now != 0 ? now : 1;
	}

	[[nodiscard]] bool Running() const { return running; }

	// How many are in the session, the host included. Any thread.
	[[nodiscard]] std::size_t PlayersIn() const { return playersIn; }

	// Opens the UDP port on each of a_ips (addresses of this machine) beside the running transports, or closes those
	// listeners again, without touching anyone else's connection (a Steam friend stays). Closing drops only the players who
	// came in over them. Done on the server thread; waits for it (a few seconds at most). Returns "" or why it failed (then
	// none is left open). Any thread but the server's.
	std::string SetDirect(bool a_open, std::vector<std::string> a_ips);

	// The port is open on this machine's addresses (SetDirect).
	[[nodiscard]] bool DirectOpen() const { return directOpen; }

private:
	void Run();

	struct DirectRequest
	{
		bool                     open = false;
		std::vector<std::string> ips;
		std::string              error;
		bool                     done = false;
	};
	std::mutex                     directMutex;
	std::condition_variable        directDone;
	std::shared_ptr<DirectRequest> directRequest;
	std::atomic<bool>              directOpen{ false };

	std::vector<std::string> TakeConsole()
	{
		std::lock_guard lock{ consoleMutex };
		return std::exchange(consoleLines, {});
	}
	std::vector<std::pair<std::string, bool>> TakeDevRules()
	{
		std::lock_guard lock{ consoleMutex };
		return std::exchange(devRules, {});
	}
	std::optional<std::string> TakeAllowChange()
	{
		std::lock_guard lock{ consoleMutex };
		return std::exchange(allowChange, std::nullopt);
	}
	[[nodiscard]] bool tellsFriends() const;
	std::optional<bool> TakeListed()
	{
		std::lock_guard lock{ consoleMutex };
		return std::exchange(listedChange, std::nullopt);
	}

	LogFn                                         log;
	Options                                       options;
	std::array<std::uint8_t, Protocol::PROOF_SIZE> hostToken{};  // HostToken, while hasHostToken
	bool                                          hasHostToken = false;
	std::vector<std::unique_ptr<ServerTransport>> transports;
	std::thread                                   thread;
	std::atomic<bool>                             running{ false };
	std::atomic<bool>                             stopRequested{ false };
	std::atomic<std::size_t>                      playersIn{ 0 };
	std::atomic<bool>                             saveRequested{ false };
	ClockControl                                  testClock;
	std::mutex                                    consoleMutex;
	std::vector<std::string>                      consoleLines;
	std::vector<std::pair<std::string, bool>>     devRules;
	std::optional<std::string>                    allowChange;
	std::optional<bool>                           listedChange;
	bool                                          listedNow = false;  // Options::listed as the server's thread goes by it (consoleMutex)
};
