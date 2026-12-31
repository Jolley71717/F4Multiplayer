#pragma once

#include "Protocol.h"
#include "net/ModDiff.h"

#include <chrono>

// Ties the network client, optional hosted server and remote players together.
// All functions run on the game's main thread.
namespace Session
{
	// Called once game data is loaded: computes the load-order hash. With bHost, Frame starts hosting once
	// the player is in the world and out of the opening.
	void Initialize();

	// Per-frame update: connection management, sending our state, applying remote states.
	void Frame();

	// Before a save is written or another save is loaded (a_load).
	// a_save: the save's name, for the copy of the session kept with it.
	void OnBeforeSaveOrLoad(bool a_load, std::string_view a_save = {});

	// The co-save's 'BACK' record: the key of the copy of the session kept with the save (common/SessionBack.h). Empty: none.
	[[nodiscard]] std::vector<std::uint8_t> SaveBackRecord();
	void                                    LoadBackRecord(std::span<const std::uint8_t> a_bytes);
	void                                    RevertBackRecord();
	// Hosting waits for the player's answer whether the session goes back with the loaded save, or whether to share more
	// quests (StartHosting returned "").
	[[nodiscard]] bool AsksToGoBack();
	// Dev (`net back [carry | go | yes | no]`): the questions' state, or an answer as a press of the box (yes and no: more quests).
	[[nodiscard]] std::string DevBack(std::string_view a_answer);

	// A load begins (before OnBeforeSaveOrLoad): from here on the character's ID is the save's (CharacterBinding). The
	// others are told first (OnLoadStarting, a save's load).
	void OnBeforeLoad(std::string_view a_save);

	// Our game starts a load (a_kind: Protocol::LoadingKind) and its main thread is about to stop in it: everyone in the
	// session is told (kReportLoading, with the number of our last state; our next state says we are back), so their
	// games hold the NPCs ours runs still and take our stand-in away (game/LoadingNotice.h). Nothing when not in a session.
	void OnLoadStarting(std::uint8_t a_kind);

	// The game is quitting (its shutdown stage, on the main thread, before the world is deleted): the hosted
	// server writes the session file and stops, and the connections close while Steam and the network are
	// still there. Nothing else runs after it.
	void Shutdown();

	// A save was loaded (or, a_newGame, a new game started): the world went back in time, so the session's
	// changes are requested and applied again. Another character's save (or a new game) leaves the session first.
	void OnGameLoaded(bool a_newGame);

	[[nodiscard]] std::string Describe();

	// The in-game menu: hosting and leaving while playing, and what to show.
	// Starts the session server in this game (as bHost does once in the world) and connects to it. Returns
	// what went wrong, or "" when it's up. Not in the opening. a_remember (the menu's Host a session): bHost = true is
	// written to the ini once our own game is welcomed by the server, so the next launch hosts again; never before, so a
	// start that crashes leaves bHost as it was (net/HostStart.h).
	// The loaded save may be an earlier one of this character with the session moved on since: then the player is asked first,
	// "" is returned with nothing started, and hosting starts from Frame with the answer (AsksToGoBack).
	[[nodiscard]] std::string StartHosting(bool a_remember = false);
	// Stops the hosted server; everyone in it is disconnected. a_byPlayer: the player's Stop hosting (a menu Host whose
	// start hasn't worked yet is then never remembered); false: the game's own stop (another character), whose next start
	// still remembers it.
	// By the player, friends are first handed their share of the shared containers: the session stops a moment later, or at once
	// when asked again.
	void StopHosting(bool a_byPlayer = true);

	// Turns "join by address" on or off for a host who uses Steam: while hosting, the UDP port is opened (or closed) on this
	// PC's addresses beside the running session, so nobody in it is dropped but those who came in by address. Written to the
	// ini (bDirectJoin) either way. Returns "" or why it failed (nothing changed). Without Steam the port is always open.
	[[nodiscard]] std::string SetDirectJoin(bool a_on);
	// The allowed addresses (sAllowedAddresses, common/AddressAllowList.h) as a_text, from the host controls: written to the ini,
	// and while we host, our server takes them for every new connection at once (players already in stay).
	void SetAllowedAddresses(std::string a_text);
	// The dev channel's `rules set`: a_rule (perPlayerLoot or sharedStorage) set to a_on for the session we host, as it runs
	// (Server::DevRule; the ini is left as it is). Returns "" or why not (we don't host).
	[[nodiscard]] std::string DevSetRule(std::string a_rule, bool a_on);
	// Whether the server we host takes weapons and armor in shared storage (Server::DevGearOn).
	[[nodiscard]] bool DevGearOn();
	// Leaves the session we joined (and its Steam lobby) and stops reconnecting: once our share of the host's shared containers is
	// back in our own (a moment), or at once when asked again.
	void Leave();
	// Dev only (`net drop`): as the link to the server dropping: the session ends here and the connection is tried again
	// (the server sees us go). Whether we were connected.
	bool DropConnection();

	// Host controls, while we host: the server's last word on its lock, password and bans (none before it came), and a
	// count that grows with each (the menu waits for the answer to a command by it).
	[[nodiscard]] std::optional<Protocol::HostInfo> HostControls();
	[[nodiscard]] std::uint32_t                     HostControlsSerial();
	// Kick, ban, unban, lock, unlock or a new password, to our own server (it takes them from the host's game only).
	// False when we aren't hosting and in our own session.
	bool SendHostCommand(const Protocol::HostCommand& a_command);
	// The settings of ours that may change as the session runs, to our own server (HostRules::LiveFrom). False: not hosting,
	// and the next session hosted starts with them.
	bool SendRules();
	// Who may build at our settlements, to our own server while we host: the rule as the settings have it now (sWhoBuilds) and
	// the friends chosen or no longer chosen. False when we aren't hosting and in our own session: the rule then goes with the
	// next session hosted.
	bool SendBuilders(std::vector<Protocol::SetBuilders::Change> a_changes);
	// Whether we chose that player, as our server last said, and a count that grows with each of its words (the menu redraws by it).
	[[nodiscard]] bool          IsChosenBuilder(std::uint32_t a_player);
	[[nodiscard]] std::uint32_t BuildersSerial();
	// Asks our server for the state again (the answer comes as HostControls).
	void AskHostControls();
	// Dev: the host controls' state on one line, bans by alias.
	[[nodiscard]] std::string DescribeHostControls();

	struct Status
	{
		enum class Link
		{
			kNone,        // not trying to reach anyone
			kConnecting,  // trying (or waiting to retry)
			kConnected,   // transport up, waiting for the welcome
			kJoined,      // welcomed: in the session
		};
		Link          link = Link::kNone;
		bool          hosting = false;
		bool          steam = false;  // friends come through Steam (invites, Join Game)
		bool          direct = false;  // hosting, and the UDP port is open to others (joins by address)
		std::string   address;        // the server we're set to reach ("" = none)
		std::string   rejectReason;   // why the last join was refused ("" = it wasn't)
		bool          retrySoon = false;    // the next try comes in a few seconds (the host isn't in yet), not in a minute
		bool          inWorld = false;      // a game is loaded: no connection is tried before that
		// Why no connection came up yet, for an address typed in the menu: the name was not found, or nothing answered.
		enum class Failure
		{
			kNone,
			kBadName,
			kNoAnswer
		};
		Failure failure = Failure::kNone;
		bool          hostWaiting = false;  // bHost, but not hosting yet: it starts once we're in the world, out of Vault 111
		std::uint32_t localId = 0;          // our player number, once welcomed
		std::uint32_t hostId = 0;           // the host's game's player number; 0: none (a dedicated server), or not welcomed
		std::chrono::steady_clock::time_point heardAt{};  // when the last packet came from the server (never: the epoch)
	};
	[[nodiscard]] Status GetStatus();
	// Whether a form can be named in the session: the plugin it comes from is in the session's table. Main thread.
	[[nodiscard]] bool NamesForm(std::uint32_t a_id);
	[[nodiscard]] std::uint32_t LocalId();  // our player number in the session; 0: not in one

	// Our mods compared with the host's, once the host's list came: with a refusal for the load order, with the welcome
	// when ours differs only in plugins the host lets differ, or after AskHostMods. None otherwise (our load order is
	// the host's, or nothing came yet).
	[[nodiscard]] std::optional<ModDiff::Difference> HostMods();
	// Asks the host for its list again (the answer is told on the HUD whatever it says): not when not in a session we
	// joined, nor within a few seconds of the last list or ask (the server would not answer: the HUD says to wait).
	enum class AskResult
	{
		kAsked,
		kTooSoon,
		kNotJoined,
	};
	AskResult AskHostMods();
	// Dev: what is known of the host's mods, on one line.
	[[nodiscard]] std::string DescribeMods();
	// Dev: our form IDs against the session's plugin table (FormIds.h), what was skipped either way, and a_id as ours
	// in the session's numbering and as the session's in ours.
	[[nodiscard]] std::string DescribeForms(std::optional<std::uint32_t> a_id);

	// Test mode: shows a puppet that copies the local player's movement, offset to the side.
	void SetEcho(bool a_enabled, float a_offsetX = 150.0f, float a_offsetY = 0.0f);

	// Dev (the trace probe's sme rows): the heading (radians) and legs' Direction our last state carried, and whether
	// they were shaped (game/BodyFacing.h: in first person, what a third-person body would do) rather than our own; none
	// before the first state.
	struct SentFacing
	{
		float heading = 0.0f;
		float direction = 0.0f;
		bool  shaped = false;
	};
	[[nodiscard]] std::optional<SentFacing> LastSentFacing();

	// The menu's "join by address": leaves a Steam lobby or another session first, and joins the address (one
	// UiAddressEntry::Valid took). It is remembered (Config::RememberAddress) once the host's welcome comes, not before.
	enum class JoinError
	{
		kNone,
		kHosting,   // our game hosts: it would be pointed away from its own server
		kHostWaits  // bHost is on and hosting starts in the world
	};
	JoinError JoinAddress(std::string a_address);
	// The next connection try comes now (after the password was typed), not when a refusal's wait ends.
	void RetryNow();
	// The password typed for the join by address under way ("Type the host's password"): kept in memory for that address only,
	// never in the ini, and never used for hosting or another server. False (nothing kept) when the join under way isn't by
	// address (a Steam friend's session answers with sPassword, as before) or we host.
	bool SetJoinPassword(std::string a_password);
	// Test: leaves the current session and connects to another address ("ip[:port]" or "steam:<id>").
	void ConnectTo(std::string a_address);
	// Test: handles these bytes as if the server had sent them (the dev "fuzz" command), in our own numbering: they are
	// not translated from the session's.
	void InjectPacket(std::span<const std::uint8_t> a_data);
}
