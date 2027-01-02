#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Settings read from Data/F4SE/Plugins/F4Multiplayer.ini (simple "key = value" lines,
// '#' or ';' start a comment). Missing keys keep their defaults. The file is the player's: the zip ships none,
// Load writes one from the compiled-in defaults (dist/F4Multiplayer.ini) when there is none, and appends the keys an
// older file lacks, with their explanations, leaving every value and comment it has as it is (IniFile::AddMissing).
// The reading is Config::Read (ConfigRead.h).
namespace Config
{
	struct Settings
	{
		// Name shown to other players: a name, "character" (the name of the character you play; your Steam name until it
		// has one) or empty (your Steam name, as older ini files have it). See net/NameChoice.h.
		std::string playerName;

		// Language of the mod's own texts (HUD notices, the F1 menu): a game language code ("de", "ru", "ptbr", "ja", "cn"...) or the
		// code of a file in the lang folder ("en-gb"). Empty = the game's own sLanguage (Fallout4.ini); English when there is
		// no file for it (see Text.h).
		std::string language;

		// Host a session on this machine. The host also plays; friends join through Steam
		// (invite, or "Join Game" in the friends list) or connect to the host's IP.
		bool host = false;

		// How friends connect: "steam" (Steam invites and relays; no ports to open), "enet" (direct
		// UDP to the host's IP and port) or "auto" (Steam when it's available, else UDP).
		std::string transport = "auto";

		// Address of the host to join: "ip", "ip:port" or "steam:<host's Steam ID>". Empty = wait for
		// a Steam invite. Ignored when hosting.
		std::string serverAddress;

		std::uint16_t port = 7779;
		std::size_t   maxPlayers = 4;
		std::string   password;

		// sAllowedAddresses, hosting: the only addresses that may join over UDP (Server::Options::allowedAddresses, IPv4
		// addresses and ranges). Empty = every address. Steam friends and this PC are never kept out. Host controls edit it.
		std::string allowedAddresses;

		// When hosting: players can hurt each other.
		bool friendlyFire = false;

		// When hosting: the main story and faction quests are shared too ("shared", the default), or each
		// player plays their own ("own"; side quests are shared either way).
		bool sharedStory = true;

		// When hosting, with the story shared: the story's quests only ("story"), or also every quest a rule
		// finds the same in every game ("safe", what a new settings file has since 0.44.0: misc quests, Far Harbor's and Nuka-World's quests under no type;
		// src/game/QuestFilter.h SAFE). Sent to everyone in the welcome (Protocol::SessionRules::quests).
		// False here is what a file without the key means: one from before 0.14.0, whose host is asked too.
		bool safeQuests = false;
		// Whether the host has been asked about safeQuests (MoreQuestsQuestion below; bMoreQuestsAsked, written by the mod). A
		// file from before 0.44.0 has "story" written out whether anybody chose it or not, and lacks this key.
		bool moreQuestsAsked = false;
		// The stories of quest mods the session's players all have, and of the add-ons' quests filed under no type (Vault-Tec
		// Workshop's), are shared too, by a plan the host's game makes (StoryShare). The host's, read as hosting starts.
		bool shareModQuests = true;

		// ... but those of these plugins (comma-separated file names), which each player keeps to themselves. The host's.
		std::vector<std::string> questModsLeftOut;

		// When hosting: plugins that may differ between players (comma-separated file names).
		std::vector<std::string> ignoredPlugins;

		// NPC base form used for other players' characters. It should belong to no factions,
		// or hitting another player can count as a crime against that faction.
		std::uint32_t puppetBaseForm = 0x0020A578;  // Settler (female, fixed look, no factions)

		// NPC base form other players should see for *you*. 0 = let them use their default.
		std::uint32_t myAppearance = 0;

		// Friends' stand-ins wear their own face (head parts, hair, complexion, sculpting, skin tone and face paint)
		// on a copy of the settler, built by the engine as the stand-in loads, the way it builds the player's head
		// (game/FaceHeads.h). Off: the settler's face with their sex and body shape, as 0.8.8 and earlier showed everyone
		// (and what a stand-in falls back to when the engine builds no head, or when the engine could not be patched).
		bool friendFaces = true;

		// A friend's grenade, mine or Molotov is seen in their stand-in's hand through the throw's wind-up: the engine
		// hangs it there but never draws it on a throw it did not start itself, so it is drawn for it (game/HandThrowable.h).
		// Off: the stand-in throws from an empty fist, as 0.8.11 and earlier showed it.
		bool grenadeInHand = true;

		// A friend's plain bullet (a tracer) or laser beam is seen in flight: their stand-in's shot is launched from a copy of
		// its projectile record with no damage and the aim its friend had (game/InertShot.h). Off: those shots stay held, as
		// 0.13.1 and earlier showed them (only the muzzle flash and the sound).
		bool friendShotTrails = true;

		// Your own (not the host's): VATS never targets a friend's stand-in, so it locks onto the enemies behind one
		// (game/VatsTargetRules.h). Shooting a friend without VATS is as before. Off: VATS treats a stand-in as any NPC.
		bool vatsSkipsFriends = true;

		// Your own (not the host's): VATS never targets a friend's companion (Dogmeat, Codsworth, Ada or any other the
		// server says follows another player), unless it is hostile to you (game/VatsTargetRules.h). Your own companion is
		// never a VATS target anyway (the game's rule). Off: VATS can pick a friend's companion like any NPC.
		bool vatsSkipsFriendsCompanions = true;

		// Turn vsync off during loading screens so they finish faster.
		bool fastLoading = true;

		// For this many seconds of a loading screen at most: then vsync goes back while the screen stays up, so a
		// loading screen that never ends (a hang) stops drawing at 1800 fps. Any real load is done well within them.
		std::uint32_t fastLoadingSeconds = 20;

		// While a session runs, or from the moment a host or join starts, keep the game running while its window is not
		// focused (the game's own bAlwaysActive), so a player who alt-tabs keeps their stand-in, and the NPCs their game
		// runs, going for friends, and a host or join started at the main menu goes on loading. Their character stays live
		// meanwhile (it can be hurt while alt-tabbed) and the sound plays on. Always with the developer channel on (the
		// rig). Playing alone with nothing pending, or off, the game's setting is as the player has it (see Background).
		bool runInBackground = true;

		// Friends' markers on the compass (bCompassMarkers). Off to test whether writing to the HUD
		// is behind loading-screen crashes.
		bool compassMarkers = true;

		// Live numbers at the top right of the screen (bDeveloperHud; UiDevHud).
		bool developerHud = false;

		// A microphone and its level near the bottom of the screen while transmitting (bTalkHud; UiTalkHud).
		bool talkHud = true;

		// An icon over a friend's stand-in while they are in the Pip-Boy or another menu (bMenuIcons; MenuIcons). Off, and
		// not in the shipped ini: on the rig the HUD showed it only in part, or where it was first drawn (docs/DESIGN.md,
		// Menus). Their stand-in raises its Pip-Boy and its name tag says so either way.
		bool menuIcons = false;

		// A Pip-Boy over the nearest friend's stand-in while they are in theirs, hung in the world from its 3D rather than
		// drawn on the HUD (bMenuBadges; MenuBadges, StandInBadge.h). Off until it is seen on the rig: the Pip-Boy's world
		// model, the engine's one node for it, has never been drawn this way.
		bool menuBadges = false;

		// Friends on the Pip-Boy's world and local maps, in their color and shape (bFriendsOnMap; FriendMap), with their
		// name beside them (bFriendsOnMapNames).
		bool friendsOnMap = true;
		bool friendsOnMapNames = true;
		// The size of a friend's mark and name there, against the map's own markers (fFriendsOnMapScale, 0.25 to 3; 1.6
		// up to 0.24.0, when they covered our own arrow). Our own arrow is drawn over them whatever the size.
		float friendsOnMapScale = 1.0f;

		// Follow the first player's (the host's) time of day and weather.
		bool syncTime = true;

		// When hosting: the shared world is saved to disk and carried on next time (same load order).
		bool saveSession = true;

		// bDirectJoin: hosting with Steam, friends can also join with this PC's address (UDP iPort). Off: only Steam friends.
		bool directJoin = false;

		// bSpokenLines: the lines a friend's NPCs and a friend's own character say are heard, in the
		// speaker's recorded voice, from your copy of the speaker (a plain sound there, never the
		// dialogue system). Off: you see them as text only. The old keys for the console's Say
		// (bVoiceLines, bExperimentalVoiceLines, both off by now in most ini files) are not read.
		bool spokenLines = true;

		// Share of a friend's kill XP you get (0 = off, 1 = all of it).
		float xpShare = 0.5f;

		// Hotkeys (Windows virtual-key codes, hex). 0 = off.
		std::uint32_t keyMenu = 0x70;        // F1: the multiplayer menu (host, join, who's here, settings)
		std::uint32_t keyPlayerList = 0x75;  // F6: where everyone is
		std::uint32_t keyTeleport = 0x76;    // F7: tap to choose a friend, hold to teleport to them
		std::uint32_t keyPing = 0x77;        // F8: ping what the crosshair is on (tap, tap twice or hold: PingGestures)
		bool          pingHintShown = false;  // the hint about it was shown, once ever (bPingHintShown, written by the mod)
		std::uint32_t keyWhere = 0x79;       // F10: how far and which way each friend is (F5 and F9 are the game's quicksave and quickload)
		std::uint32_t keyEmotePoint = 0x71;  // F2: point (F9 is the game's quickload)
		std::uint32_t keyEmoteCheer = 0x72;  // F3: cheer
		std::uint32_t keyEmoteClap = 0x73;   // F4: clap
		std::uint32_t keyDevHud = 0x7A;      // F11: the developer HUD on or off (F12 is Steam's screenshot key)

		// Text chat with everybody in the session (Chat.h): off, the key does nothing and no line is shown.
		bool          textChat = true;
		std::uint32_t keyChat = 0x59;        // Y: type a line to everybody
		std::uint32_t keyTogether = 0x48;    // H: tap to ask the friend looked at for a hug (or to say yes), hold for the list (Together.h)

		// Every Steam connection, joining or hosting, goes through Valve's relays, so nobody is told our IP address
		// (net/RelayRule.h). Off, that holds only with players who are no Steam friends of ours.
		bool forceSteamRelay = false;

		// Proximity voice chat through Steam: hold keyVoice to talk (or always, with an open mic).
		// You hear a friend at full volume within 8 m, fading out at voiceRange meters (0 = you hear
		// everyone, wherever they are). Only incoming voices use it.
		bool          voiceChat = true;
		bool          voiceOpenMic = false;
		std::uint32_t keyVoice = 0x05;  // mouse side button (back)
		float         voiceRange = 60.0f;
		std::uint32_t voiceVolume = 100;  // percent, friends' voices
		std::uint32_t friendRadioVolume = 50;  // percent, the radios and holotapes on friends' Pip-Boys (0: none is heard)
		std::string   voiceOutput;        // the device they play on, by name; "" = the system's default

		// Share story/faction/side quest progress between players.
		bool syncQuests = true;

		// Share the Minutemen's radiant quests by their run (RadiantSync): a friend's settlement request starts
		// here with the same settlement and place, and pays its reward once in each game. Needs syncQuests and a
		// shared story.
		bool sharedRadiants = true;

		// Hosting: attacks on the host's settlements are the host's (SettlementAttacks): the host's game tells the friends'
		// games of each, which run it as a mirror that never fights or rolls damage on its own, and stop a roll of their own
		// at a settlement of the host's. Off: the host's game tells nothing and says no settlement is the host's, so every
		// game keeps its own attacks (as 0.16.1 and earlier). Joining, the host's says.
		bool sharedAttacks = true;

		// When hosting, the session's rules for everyone (Protocol::SessionRules, sent with the welcome; joining, the
		// host's apply and these are not used).
		// With friends in the session, a lethal hit knocks you down; a friend who stays next to
		// you for reviveSeconds helps you up. Otherwise you die after bleedOutSeconds (or when you give up).
		bool          revive = true;
		std::uint32_t bleedOutSeconds = 45;
		float         reviveSeconds = 2.0f;
		std::uint32_t reviveHealth = 30;           // percent of the maximum a player gets up with
		std::uint32_t maxRevives = 0;              // times one player can be helped up per window; 0 = no limit
		std::uint32_t reviveWindowMinutes = 0;     // that window; 0 = per fight
		std::uint32_t reviveCooldownSeconds = 0;   // helped up, a lethal hit within this long kills instead of downing
		bool          reviveOutOfCombat = false;   // friends can help only while they are not in a fight
		bool          downedCrawl = true;          // down, a player crawls slowly with their movement keys
		// Whether downedCrawl in the file is the host's own choice (bDownedCrawlChosen, written by the mod). A file from before
		// 0.49.3 has "false", the default then, written out, and lacks this key: SettleCrawl (ConfigRead.h) turns it on, once.
		bool downedCrawlChosen = false;
		// In a session, VATS runs in real time, as in Fallout 76, instead of slowing the world almost to a stop.
		bool realTimeVats = true;
		// While anyone in the session is in VATS, every game runs at groupVatsSpeed (game/VatsTime.h): everyone sees the
		// same slow motion. Over realTimeVats while it lasts. The host's (its server sends it in kTimeScales).
		bool  groupVatsSlowdown = false;
		float groupVatsSpeed = 0.3f;  // the time multiplier then (Jet's): 0.05 to 1; 1 slows nothing
		// What a guest built in their own save before joining is shared too, not only the host's (BuiltWalk.h).
		bool shareGuestBuilds = false;
		// A home's or a settlement's storage has one true copy, the host's game's, that friends take from and put into (StorageView.h).
		bool sharedStorage = true;
		// Whether sharedStorage in the file is the host's own choice (bSharedStorageChosen, written by the mod). A file from
		// before 0.45.0 has "false", the default then, written out whether anybody chose it or not, and lacks this key:
		// SettleStorage (ConfigRead.h) turns it on, once.
		bool sharedStorageChosen = false;
		// Not in the file: SettleStorage turned it on in this run, and the host is told as hosting starts.
		bool sharedStorageTurnedOn = false;
		// Weapons and armor in it too (Protocol::SessionRules::storageGear). Turned off, it counts from the next time we host.
		bool sharedStorageGear = true;
		// At a settlement the host owns, what a friend builds or wires is made by the host's game as the host's own piece, on the
		// host's power grid; the friend sees a copy, as of any of the host's pieces (SharedWorkshop.h). Off: a friend's piece
		// there stays their own, which can't be wired to the host's.
		bool sharedWorkshop = true;
		// ...and friends may scrap or store the host's pieces there (the host's game scraps or stores them: the yield into the
		// host's settlement workbench, which friends see only with sharedStorage; a stored piece into the host's stored list, the
		// host's to place again free), as any player does in the vanilla game. Not wires. Off: friends build and wire there,
		// nothing more.
		bool sharedWorkshopEdit = true;
		// A weapon or armor put in a container (a plugin's, or one a player built) is given: any friend can take it from their
		// copy of it, once (GiftBook.h). On by default since 0.32.0.
		bool containerGifts = true;
		// A radio station plays the same song and the same DJ's line for everyone who listens to it (RadioTogether.h).
		bool sharedRadio = true;
		// A player's game makes an autosave as they go down, so a bleed-out loads that moment, not an older save (AutoSaveRules.h).
		bool saveOnDown = false;
		// Which level every game rolls a leveled NPC at (sNpcLevel, Protocol::NpcLevelRule): 3 average (of the players
		// there now), 1 highest (the highest any player has had in the session), 2 host (the host's), 0 own (each game its
		// own player's, as before 0.10.2).
		std::uint8_t npcLevel = 3;
		// Whose difficulty's legendary chance every game rolls them with (sLegendaryDifficulty, Protocol::LegendaryRule):
		// 1 average (of the games there now), 2 host, 0 own.
		std::uint8_t legendary = 1;
		// Catch-up XP (iCatchUpXp, common/CatchUpXp.h): the percent of extra kill XP a player earns for each level they
		// are below the players' average level, and the percent less of friends' kill XP for each level above. 0: off.
		std::uint8_t catchUpXp = 10;
		// Group difficulty (iGroupDifficulty, common/GroupDifficulty.h): the percent tougher enemies are for each player
		// in the session beyond the first. 0: off.
		std::uint8_t groupDifficulty = 0;

		// Not a host's rule: leveled NPCs are made with the session's roll (docs/SHARED-ROLLS.md). Off only to rule the
		// hooks out when something goes wrong (bSharedRolls).
		bool sharedRolls = true;

		// Not a host's rule: a hook on a call another plugin hooked first goes in front of that plugin's hook and calls it
		// (docs/HOOKS.md). Off: such a call is left to the other plugin, with a warning, and that feature of ours stays out,
		// for a player whose other mod reads where its hook was called from (bChainHooks).
		bool chainHooks = true;

		// Not a host's rule: at a settlement the host owns, your own pieces built before the session are put away for the session
		// (hidden, solid unless bPutAwayWalkThrough, never deleted, moved or disabled: PutAway.h), so the host's version of it is the one in the way
		// of nothing. Off: both versions stand superimposed, as before (bPutAwayOwnSettlements).
		bool putAwayOwnSettlements = true;
		// ...and, with the one above, also walk-through: their collision is switched off too. Off by default: a loose object resting on
		// one (a mug on a table) then falls, and where it lands is saved in your game (measured on the rig). Off, the pieces are
		// hidden but stay solid (bPutAwayWalkThrough).
		bool putAwayWalkThrough = false;

		// Not a host's rule: in a session, the game's tutorial hints (its help messages) stay hidden (bShowTutorials).
		bool hideTutorials = true;

		// Locations a friend discovers show up on your map, ready for fast travel.
		bool shareMap = true;

		// Not a host's rule: a friend may borrow a power armor frame of yours your game made (one you found or looted), parked
		// where they can reach it: they wear your pieces and core, and it comes back to you where they get out, with the
		// wear they put on it (FrameLoans). Off: your frames are yours alone.
		bool lendPowerArmor = true;

		// The host's rule (bPerPlayerLoot; Protocol::SessionRules::perPlayerLoot, in the welcome): every player loots on their
		// own. In a session hosted with it, no game reports its player's moves at a holder shared storage doesn't keep and no
		// player built (a chest, a corpse, a home's or a settlement's container while shared storage is off: LootSync's
		// PerPlayerHolder, judged by what every game knows alike) or in the world (loose items and plants), nor applies
		// friends' moves and emptyings there, so each game keeps its own copy of the loot. Containers players built, shared
		// storage, gifts (Drops), quests, doors, terminals, locks and kills sync as before. Only the host's
		// value counts: a friend's own is never read in a session (WorldSync takes the welcome's), so the whole session runs
		// one loot model; one player's switch would otherwise split everyone's loot.
		bool perPlayerLoot = false;

		// The host's rule (bCreatureKillMoves; Protocol::SessionRules::creatureKillMoves): a creature's kill move plays on a
		// player whom its blow would put down anyway (KillPairs.h). They go down as the move ends, for friends to help up.
		bool creatureKillMoves = true;
		// Who may build at the host's settlements (sWhoBuilds, Protocol::BuildRule): 0 everyone, 1 the friends the host chose
		// (Host controls; the session keeps them), 2 the host alone. The host's rule, and it counts at once as it changes.
		std::uint8_t whoBuilds = 0;
		// The host's rule (bGroupRestart; Protocol::SessionRules::groupRestart): with everybody down, the group starts again
		// together at the last safe spot, with no death and no load.
		bool groupRestart = true;

		// A freeze this long (seconds without the game reading its window messages; a save, a load or a
		// loading screen gets four times as long) is logged with a short report of where the game was
		// stuck (HangWatch.h). 0 = off.
		std::uint32_t hangSeconds = 15;
		// Also write a minidump of every thread with each report. Off by default: writing it can turn a
		// freeze the game would come out of into a permanent one, and it holds paths and the Windows user name.
		bool hangDump = false;

		// A crash to desktop is written up before the game closes (CrashReport.h): what the exception was and where,
		// module+offset only, to F4Multiplayer-crash-<date>_<time>.txt next to the log and to the log (bCrashReport).
		bool crashReport = true;

		// The mod's calls into Windows' network and timer functions, and Steam's, go through the call guard
		// (common/CallGuard.h): a register one of them changes and does not put back, which crashed a player's network
		// thread, is put back and logged (bCallGuard). Off only to rule the guard out.
		bool callGuard = true;

		// What the log holds (sLogLevel): "info" (the default) or "debug", which adds the friend scans (by
		// alias) and the lines characters say. HUD messages name players and are never logged. Applied by
		// Load.
		std::string logLevel = "info";

		// [beta] New movement for other players (bEngineMovement, the menu's Friends you see page): a friend's stand-in and
		// the NPCs mirrored from their game are moved by the engine's own movement step with our step, not put on their path
		// every frame (game/EngineDrive.h; Puppets::SetEngineDriven, what the dev command puppetdrive move on|off sets). Only
		// how this game draws others: nothing is sent, so friends need not match. Applied at once; off by default.
		bool engineMovement = false;

		// The quest classifier in shadow mode (QuestClassifierGame.h, bQuestClassifierShadow): at the first game loaded it judges
		// the other plugins' shared quests and logs each stage's verdict, applying none. Off by default; the menu's [beta] Quest
		// classifier row (the Game page) turns it on, from the next game loaded (it runs once a start of the game).
		bool questClassifierShadow = false;

		// Developer control channel (see DevChannel.h). Off unless explicitly enabled.
		bool          devChannel = false;
		std::uint16_t devChannelPort = 7790;

		// The engine trace's probes put in at the first frame and recorded from then (sEngineTrace: a comma list of
		// trace/Probes.h's names, or all; docs/ENGINE-TRACE.md). A rig and developer key, not in the shipped ini, and
		// honoured only with bDevChannel: otherwise nothing is patched until the dev channel's `enginetrace on`.
		std::string engineTrace;

		// Two sets of settings are the same when every one of them is (the tests: a key at its default reads as a missing key).
		bool operator==(const Settings&) const = default;
	};

	void            Load();
	const Settings& Get();

	// The in-game menu changes settings while playing: the change applies to the running game
	// through Mutable() and is kept for next time with Write() (one "key = value" line of the ini;
	// the rest of the file, comments included, stays as the player left it). Main thread only.
	Settings& Mutable();
	bool      Write(std::string_view a_key, std::string_view a_value);

	// The addresses joined from the menu, newest first (at most five), kept in a file of their own beside the settings
	// file (F4Multiplayer_recent.txt), not in it: sharing the ini never shares an address. No password is kept anywhere,
	// and none is rejoined at the next start. Main thread only. The log says only how many.
	const std::vector<std::string>& RecentAddresses();
	void                            RememberAddress(std::string_view a_address);
	void                            ForgetAddresses();
}
