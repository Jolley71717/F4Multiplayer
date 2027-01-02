#include "net/Session.h"
#include "net/FriendReports.h"

#include "BugReport.h"
#include "Config.h"
#include "FormIds.h"
#include "FormTranslate.h"
#include "JoinProof.h"
#include "MainThread.h"
#include "Name.h"
#include "Protocol.h"
#include "Redact.h"
#include <mutex>
#include <set>
#include "game/PassengerSeat.h"
#include "game/Trades.h"
#include "game/UiAddressEntry.h"
#include "AddressAllowList.h"
#include "LocalAddress.h"
#include "Server.h"
#include "TimeScaleBook.h"
#include "Text.h"
#include "WelcomeGate.h"
#include "game/Achievements.h"
#include "game/AimPoint.h"
#include "game/AutoSave.h"
#include "game/AutoSaveRules.h"
#include "game/BodyFacing.h"
#include "game/CellEffects.h"
#include "game/CharacterBinding.h"
#include "game/ClickWatch.h"
#include "game/CombatReactions.h"
#include "game/ConsoleQueue.h"
#include "game/EffectTasks.h"
#include "game/EventTap.h"
#include "CallGuard.h"
#include "CallGuardSetup.h"
#include "CrashWatch.h"
#include "game/Compass.h"
#include "game/CreatureKills.h"
#include "game/GrabSync.h"
#include "game/KillMoveSync.h"
#include "game/Sneaking.h"
#include "game/SyncAnimProbe.h"
#include "game/ExitInventory.h"
#include "game/FadeWatch.h"
#include "game/FrameLoans.h"
#include "game/GameClock.h"
#include "game/Lifts.h"
#include "game/LinkOutbox.h"
#include "game/MenuBadges.h"
#include "game/FriendMap.h"
#include "game/MenuIcons.h"
#include "game/MirrorFrames.h"
#include "game/Companions.h"
#include "game/SettlementAttacks.h"
#include "game/SettlementGoals.h"
#include "game/RadioTogether.h"
#include "game/RealHits.h"
#include "game/RealTime.h"
#include "game/Rolls.h"
#include "game/StandInFactions.h"
#include "game/Conversations.h"
#include "game/CopyWatch.h"
#include "game/Downed.h"
#include "game/Drops.h"
#include "game/EncounterRuns.h"
#include "game/Gifts.h"
#include "game/Equipment.h"
#include "game/Drop3D.h"
#include "game/Face.h"
#include "game/FrameClock.h"
#include "game/Gait.h"
#include "game/GameStop.h"
#include "game/HostRules.h"
#include "game/Hud.h"
#include "game/InertShots.h"
#include "game/FriendBlasts.h"
#include "game/DeathDrops.h"
#include "game/KillBlasts.h"
#include "game/LoadingNotice.h"
#include "game/LogPace.h"
#include "game/LooksMenu.h"
#include "game/MapShare.h"
#include "game/Destructibles.h"
#include "game/MovedObjects.h"
#include "game/WorkshopCleared.h"
#include "game/WorkshopSync.h"
#include "game/PickPastHook.h"
#include "game/PlacingPreview.h"
#include "game/VehicleModels.h"
#include "game/Voice.h"
#include "game/Overboss.h"
#include "game/ParkedSuits.h"
#include "game/Party.h"
#include "game/WentBack.h"
#include "game/WorldClock.h"
#include "game/NpcSync.h"
#include "game/PartGuard.h"
#include "game/Perf.h"
#include "game/OpenMenus.h"
#include "game/QuestRewards.h"
#include "game/QuestSync.h"
#include "game/QuestTallies.h"
#include "game/QuestWatch.h"
#include "game/RackDisplays.h"
#include "game/RadiantSync.h"
#include "game/PlatformRide.h"
#include "game/Puppets.h"
#include "game/RemotePlayers.h"
#include "game/ItemRollHook.h"
#include "game/Rides.h"
#include "game/RollHook.h"
#include "game/SaveGuard.h"
#include "game/SaveHistory.h"
#include "game/SaveReload.h"
#include "game/StandInSeat.h"
#include "game/Spawns.h"
#include "game/UnseenAttacker.h"
#include "game/StageBoxes.h"
#include "game/Storage.h"
#include "game/StorageGuard.h"
#include "game/Story.h"
#include "game/StoryAliases.h"
#include "game/StoryShare.h"
#include "game/TerminalSync.h"
#include "game/Together.h"
#include "game/Chat.h"
#include "game/Traps.h"
#include "game/UiKeyNames.h"
#include "game/UiPanel.h"
#include "game/VatsTargets.h"
#include "game/VaultShare.h"
#include "game/WeaponFire.h"
#include "game/WeaponOut.h"
#include "game/WorldSync.h"
#include "Log.h"
#include "SessionBack.h"
#include "Startup.h"
#include "net/BlastCasts.h"
#include "net/HostStart.h"
#include "net/Identity.h"
#include "net/JoinPassword.h"
#include "net/ModDiff.h"
#include "net/NameChoice.h"
#include "net/NetClient.h"
#include "net/PlayerHitRules.h"
#include "net/Refusals.h"
#include "net/SessionSteps.h"
#include "steam/Steam.h"
#include "steam/SteamTransport.h"

#include <mutex>
#include <random>
#include <set>
#include <unordered_set>

namespace Session
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr auto SEND_INTERVAL = 33ms;  // 30 Hz
		constexpr auto RECONNECT_DELAY = 5s;

		std::uint32_t           contentHash = 0;
		std::vector<std::string> plugins;  // the load order, sent with the hello
		std::unique_ptr<Server> hostedServer;
		bool                    steamMode = false;  // friends connect through Steam

		// The connection in use: UDP for "ip[:port]" addresses (and the host's own game), Steam for
		// "steam:<id>".
		NetClient         udpClient;
		SteamClient       steamClient;
		ClientConnection* client = &udpClient;
		std::string       serverAddress;

		bool              welcomed = false;
		std::uint64_t     welcomedTo = 0;  // the session of this connection's welcome (kSessionRules changes its rules)
		// Our world's events on their way to the server (SendWorldEvents): the player's pickups and container moves made
		// while the link is down in a session are kept for the next welcome into the same session, and the pickups and the
		// door's quest stages sent just before a failure our game noticed late go again (LinkOutbox).
		LinkOutbox::Outbox<std::vector<std::uint8_t>> worldOut{ LinkOutbox::Outbox<std::vector<std::uint8_t>>::UNLIMITED };
		LinkOutbox::Sessions keptFor;  // the session what worldOut and the quests' outbox keep is for
		std::uint32_t     localId = 0;
		std::uint32_t     hostId = 0;    // the welcome's: the host's game's player number (0: a dedicated server)
		Clock::time_point heardAt{};     // the last packet from the server, for the developer HUD
		std::uint32_t     sequence = 0;
		std::uint32_t     loadsTold = 0;  // our loads the others were told of (OnLoadStarting)
		Clock::time_point nextSend{};
		// The name our hello went out with, or our last rename: the name is looked at once a second while in the
		// session (with the character check) and sent again (kRename) when it differs, which it does when a joiner
		// names a new character in the opening after connecting (the hello went with the Steam name).
		std::string       sentName;

		// Equipment is checked once a second and sent when it changes (and after joining).
		constexpr auto                            EQUIPMENT_INTERVAL = 1s;
		Clock::time_point                         nextEquipmentCheck{};
		bool                                      enteringFrame = false;  // our player was getting into a power armor frame last frame
		std::optional<Protocol::Equipment>        sentEquipment;  // with its mods
		std::optional<Protocol::Face>             sentFace;
		std::optional<StandInFactions::Said>      saidFactions;   // the factions our player is in, as the others were last told
		Clock::time_point nextConnectAttempt{};
		Refusals          refusals;  // why the server last turned us away, and when to try again
		// The connection to a typed address: why none came up (told once on the HUD), and whether the welcome puts it in the recent list.
		ClientConnection::Failure lastFailure = ClientConnection::Failure::kNone;
		bool                      failureTold = false;
		bool                      joiningTyped = false;
		ModDiff::Tracker  hostMods;  // our mods compared with the host's, once its list came (kLoadOrder)
		bool              shuttingDown = false;  // the game is quitting (Shutdown): nothing more is done
		// Host controls: the server's last word on its lock, password and bans (kHostInfo, to our own game only while we
		// host), counted so the menu sees a new one; and the host removed us, or refused us for a ban (Leave after the poll).
		std::optional<Protocol::HostInfo> hostInfo;
		std::uint32_t                     hostInfoSerial = 0;
		// A friend's game: the host changed the rules as the session runs, said once they have settled if they read otherwise.
		constexpr auto                   RULES_SETTLE = std::chrono::seconds{ 3 };
		std::optional<Clock::time_point> rulesSayAt;
		std::string                      rulesBefore;
		// Connections our server has room for whatever iMaxPlayers says: the menu's most (UiSettingsRows::MAX_PLAYERS).
		constexpr std::size_t HOST_SEATS = 8;
		// The host's game: whom the host chose to build, by player id, of those here (kBuildRight), and a count of the changes.
		std::map<std::uint32_t, bool>     buildersHere;
		std::uint32_t                     buildersSerial = 0;
		std::set<std::uint32_t>           joinersToldOf;  // the waiting joiners (HostInfo::Waiting::id) the HUD already said so for
		// The hello we sent the connection that is up, kept to say again with the answer to a password challenge (kChallenge).
		Protocol::Hello                   sentHello;
		// Our answers to the password's challenges, and whether the server proved the password back on this connection: a
		// server that asked and didn't is not the host whose password we have, and none of its session is taken.
		JoinProof::Joiner                 joiner;
		bool                              unprovenAfterPoll = false;
		// The password typed for this join by address (the menu's "Type the host's password"): kept in memory only, for the
		// address it was typed for, never written to the ini or the log, and never our own host password. Forgotten once that
		// server says it is wrong (net/JoinPassword.h).
		JoinPassword joinPassword;
		bool                              removedAfterPoll = false;
		// A message that matters could not be taken in (PartGuard::LossOf): joined again after the poll, for the whole world, or
		// the session is left when that didn't help.
		bool                              rejoinAfterPoll = false;
		bool                              faultAfterPoll = false;
		PartGuard::Losses                 losses;
		std::unordered_map<Protocol::MessageType, PartGuard::Watch> messageFailures;
		Clock::time_point nextHostAttempt{};  // bHost: when Frame may try to start the server again
		std::string       lastHostError;      // what went wrong the last time (said once, not at every try)
		// Going back to an earlier save (common/SessionBack.h): the loaded world's key, the question hosting waits for, and what a
		// yes does.
		SessionBack::World                                backWorld;
		SessionBack::Question                             backQuestion;
		std::optional<SessionBack::Offer>                 backOffer;
		bool                                              backRemember = false;  // the menu's Host started it (StartHosting's a_remember)
		std::string                                       backSilent;            // why hosting asked nothing, said once for each load
		SessionBack::LoadAsk                              backAsk;               // a load in the middle of hosting
		SessionBack::LoadAgain                            backAgain;             // ... whose host goes back: the same save once more
		bool                                              backHosted = false;    // the question open is about such a load, and hosting goes on behind it
		std::string                                       loadedSave;            // the file our world was loaded from; "": a new game
		bool                                              startAgain = false;    // hosting stopped to go back with it, and starts again once we are in it
		WentBack::Notice                                  wentBackNotice;        // a friend's session that went back while our world stood
		WentBack::Offer                                   friendBack;            // ... and the quests it has no more failed, to be asked about
		std::optional<WentBack::Save>                     friendBackSave;        // the save its box offers
		std::optional<WentBack::Save>                     loadedFile;            // loadedSave's file as our world was loaded from it
		WentBack::Time                                    loadedAt{};            // when our world was loaded, or its new game begun
		std::set<std::pair<std::uint32_t, std::uint32_t>> backUndone;            // for the next server started
		std::uint32_t                                     hostInfoAsked = 0;     // our kRequestHostInfo of this connection (Server::KeepCopy)

		// The question whether to share more quests (HostRules::AsksForMoreQuests), which hosting waits for too. Its first
		// button is yes.
		SessionBack::Question          questsQuestion;
		bool                           questsRemember = false;  // as backRemember
		bool                           questsLeft = false;      // no answer in time: not asked again until the next launch
		constexpr std::uint32_t        MORE_QUESTS_YES = SessionBack::Question::CARRY_ON;
		constexpr std::uint32_t        MORE_QUESTS_NO = SessionBack::Question::GO_BACK;

		// A box's press, on whichever thread runs the menu; it waits for Frame. One kind for each question.
		template <int Which>
		class BoxCallback final : public RE::IMessageBoxCallback
		{
		public:
			explicit BoxCallback(std::uint32_t a_serial) :
				serial(a_serial)
			{}

			void operator()(std::uint8_t a_button) override
			{
				std::scoped_lock l{ lock };
				pressed = { serial, a_button };
			}

			static inline std::mutex                                            lock;
			static inline std::optional<std::pair<std::uint32_t, std::uint32_t>> pressed;

		private:
			std::uint32_t serial;
		};
		using BackCallback = BoxCallback<0>;
		using QuestsCallback = BoxCallback<1>;
		using FriendBackCallback = BoxCallback<2>;

		std::uint64_t RandomKey()
		{
			std::random_device random;
			std::uint64_t      key = 0;
			while (key == 0) {
				key = (std::uint64_t{ random() } << 32) | random();
			}
			return key;
		}

		void DropBackQuestion()
		{
			backQuestion.Drop();
			backHosted = false;
			backOffer.reset();
			questsQuestion.Drop();
			friendBack.Drop();
			friendBackSave.reset();
		}
		// bHost is written only once hosting works, and a start leaves a marker until then (HostStart.h).
		HostStart::Tracker hostStart;

		// Who we are to a server: a number for each Steam account that plays on this PC. Without Steam there is no account to
		// go by.
		std::uint64_t OurIdentity()
		{
			return Identity::Get(steamMode ? Steam::LocalId() : 0);
		}

		std::optional<std::filesystem::path> HostMarker()
		{
			const auto folder = Identity::DataFolder();
			return folder ? std::optional{ HostStart::MarkerPath(*folder, Config::Get().devChannel) } : std::nullopt;
		}

		// The character whose session we host, and the one our game joined with (see CharacterBinding).
		constexpr auto                    CHARACTER_CHECK_INTERVAL = 1s;
		Clock::time_point                 nextCharacterCheck{};
		CharacterBinding::Tracker         binding;
		bool                              leaveAfterPoll = false;  // let back into another session than the one we joined
		std::unordered_set<std::uint64_t> legacyTold;              // characters told about the old shared session file
		std::uint64_t                     rulesToldFor = 0;        // the session whose rules for being down the HUD has told
		// A new character with no name yet outside Vault 111 (an alternate start): told once per new game that the session
		// waits for the name, if it takes this long.
		constexpr auto                    UNNAMED_NOTICE_AFTER = 2min;
		std::optional<Clock::time_point>  unnamedSince;
		bool                              unnamedTold = false;

		RE::NiPoint3      lastPosition;
		Clock::time_point lastPositionTime{};

		// What our player stands on, named in our state (PlatformRide), with its node: the last named is held for a hop.
		struct Standing
		{
			RE::NiPointer<RE::NiAVObject> node;
			PlatformRide::Support         support;
		};
		PlatformRide::Sender platformRide;
		Standing             platformNamed;
		std::uint32_t        platformStates = 0;  // states that named one
		std::uint32_t        platformLast = 0;    // the last one named, for the log

		// The body the character controller stands on (bhkCharacterController::supportBody, +390, set by +1897140, ID 2278217, from
		// the player's own contacts), its node, and the reference that is. Nothing in a seat (a chair, a vertibird's): whatever they
		// sit in has their stand-in. Nothing on a character, a runtime reference or the ground.
		Standing SupportOf(RE::PlayerCharacter* a_player)
		{
			const auto process = a_player->currentProcess;
			const auto controller = process && process->middleHigh ? process->middleHigh->charController.get() : nullptr;
			if (!controller || StandInSeat::InFurniture(static_cast<std::int32_t>(a_player->DoGetSitSleepState()))) {
				platformRide.Drop();
				return {};
			}
			const auto body = controller->supportBody;  // held: the physics step sets it anew
			if (!body) {
				return {};
			}
			auto       node = body->GetSceneGraphObject();
			const auto havok = body->GetBody();
			const auto kind = havok ? PlatformRide::BodyOf(havok->m_collisionFilterInfo & 0x7F) : PlatformRide::Body::kOther;
			const auto ref = node && kind != PlatformRide::Body::kOther ? RE::TESObjectREFR::FindReferenceFor3D(node) : nullptr;
			const auto root = ref && Protocol::IsShareableRef(ref->GetFormID()) && !ref->As<RE::Actor>() ? ref->Get3D() : nullptr;
			if (!root) {
				return {};
			}
			// A static that hangs on another reference (its record's XATR, ExtraAttachRef, type 0xAC: read at +276791 by +281320) is a
			// moving part from the start, as a car hangs on its platform helper: named before it goes, like an animated static.
			const bool hangs = ref->extraList && ref->extraList->HasType(RE::EXTRA_DATA_TYPE::kAttachRef);
			// The nearest node up from the body a friend's game finds by its name (the first of that name, one with none can't be
			// asked for); else the root of its 3D.
			std::string name;
			for (; node && node != root; node = node->parent) {
				const char* own = node->name.c_str();
				if (own && *own && std::string_view{ own }.size() <= Protocol::PlayerState::MAX_PLATFORM_NODE && root->GetObjectByName(node->name) == node &&
					std::ranges::all_of(std::string_view{ own }, [](char a_c) { return a_c >= 0x20 && a_c < 0x7F; })) {
					name = own;
					break;
				}
			}
			if (!node) {
				node = root;
			}
			const auto& at = node->world.translate;
			return { RE::NiPointer<RE::NiAVObject>{ node },
				{ .ref = ref->GetFormID(), .node = std::move(name), .x = at.x, .y = at.y, .z = at.z, .body = hangs ? PlatformRide::Body::kAnimated : kind } };
		}

		// What our state names this time: what they stand on, or for a moment what they stood on last, from where it is now.
		PlatformRide::Report PlatformUnder(RE::PlayerCharacter* a_player, const RE::NiPoint3& a_pos, Clock::time_point a_now)
		{
			auto standing = SupportOf(a_player);
			if (auto report = platformRide.Sample(standing.support, a_pos.x, a_pos.y, a_pos.z, a_now); report.ref != 0) {
				platformNamed = std::move(standing);
				return report;
			}
			const auto ref = platformNamed.node ? SaveGuard::LookUp<RE::TESObjectREFR>(platformNamed.support.ref) : nullptr;
			const bool there = ref && !ref->IsDeleted() && ref->Get3D();
			if (there) {
				const auto& at = platformNamed.node->world.translate;
				platformNamed.support.x = at.x;
				platformNamed.support.y = at.y;
				platformNamed.support.z = at.z;
			}
			auto report = platformRide.Held(there ? std::addressof(platformNamed.support) : nullptr, a_pos.x, a_pos.y, a_pos.z, a_now);
			if (report.ref == 0) {
				platformNamed = {};
			}
			return report;
		}

		// The facing and legs' Direction our states carry: in first person what a third-person body would do (BodyFacing.h),
		// and what the last one carried, for the trace probe (LastSentFacing).
		BodyFacing::Body               sentBody;
		std::mutex                     sentFacingLock;
		std::optional<SentFacing>      sentFacing;

		// The session's own messages (connected, refused and why, disconnected) name nobody, so they go to
		// the log at INFO too; players joining and leaving go to the HUD by name and to the log by ID. A
		// refusal's reason is the host's text: Redact::OneLine keeps it one line (the wire drops control
		// characters too, but not every message here came over it). The player reads a_shown in their language; the
		// log gets a_logged, in English.
		void Say(const std::string& a_shown, const std::string& a_logged)
		{
			REX::INFO("Session: {}", Redact::OneLine(a_logged));
			Hud::Notify(a_shown);
		}

		void Notify(std::string_view a_key, std::initializer_list<Text::Arg> a_args = {})
		{
			Say(Text::Format(a_key, a_args), Text::FormatEnglish(a_key, a_args));
		}

		void DoHostSteps(const HostStart::Steps& a_steps)
		{
			if (a_steps.writeMarker) {
				if (const auto marker = HostMarker(); !marker || !HostStart::WriteMarker(*marker)) {
					REX::WARN("Session: the hosting marker could not be written; a crash while hosting starts would leave bHost as it is");
				}
			}
			if (a_steps.removeMarker) {
				if (const auto marker = HostMarker(); marker && !HostStart::RemoveMarker(*marker)) {
					REX::WARN("Session: the hosting marker could not be removed; the next launch will turn bHost off");
				}
			}
			if (a_steps.rememberHost) {
				// Hosting works: the next launch hosts again (Host a session's wish, kept until now).
				Config::Mutable().host = true;
				Config::Write("bHost", "true");
				REX::INFO("Session: hosting works; bHost = true written, so the next launch hosts again");
			}
		}

		// At launch, before anything hosts: bHost from a start that never got going goes off (HostStart::Decide).
		void CheckLastHostStart()
		{
			const auto marker = HostMarker();
			const bool markerThere = marker && HostStart::MarkerThere(*marker);
			std::optional<std::string> lastCrash;
			if (const auto& log = Log::Path(); !log.empty()) {
				try {
					lastCrash = HostStart::LastLaunchCrash(log.parent_path(), ReportBundle::Utf8(log.filename()));
				} catch (const std::exception& e) {
					REX::WARN("Session: couldn't look for the last launch's crash report ({})", e.what());
				}
			}
			const auto decided = HostStart::Decide(Config::Get().host, markerThere, lastCrash);
			if (markerThere) {
				REX::INFO("Session: the last launch's hosting never got going (its marker is there){}", Config::Get().host ? "" : "; bHost was off");
				HostStart::RemoveMarker(*marker);
			}
			if (decided == HostStart::AtLaunch::kAsSet) {
				return;
			}
			Config::Mutable().host = false;
			Config::Write("bHost", "false");
			const bool unfinished = decided == HostStart::AtLaunch::kUnfinished;
			REX::WARN("Session: bHost turned off: {}. Host a session in the menu hosts again, and is remembered once it works",
				unfinished ? "the last launch closed while hosting started" : "the last launch, of an older version, crashed with bHost on and no friend in the session");
			Notify(unfinished ? "session.host_off_unfinished" : "session.host_off_after_crash", { { "key", UiKeyNames::Display(Config::Get().keyMenu) } });
		}

		// FNV-1a over the load order, so players with different mods are told up front. The free high-resolution
		// texture pack is textures only (its plugin is empty), so a player without it can play with one who has it;
		// unless other plugins load after it, whose form IDs it moves up a place (Protocol::ComparedFullPlugins).
		std::uint32_t ComputeContentHash()
		{
			const auto               data = RE::TESDataHandler::GetSingleton();
			std::vector<std::string> full;
			std::vector<std::string> light;
			for (const auto file : data->compiledFileCollection.files) {
				full.emplace_back(file->GetFilename());
			}
			for (const auto file : data->compiledFileCollection.smallFiles) {
				light.emplace_back(file->GetFilename());
			}
			plugins = Protocol::ComparedLoadOrder(std::move(full), light);
			if (std::ranges::any_of(plugins, [](const std::string& a_name) { return Protocol::SamePluginName(a_name, Protocol::TEXTURE_PACK); })) {
				REX::INFO("Session: the HD texture pack counts in the load order: the plugins after it have other form IDs without it");
			}
			return Protocol::LoadOrderHash(plugins);
		}

		// The name we say hello with (NameChoice::Choose), and the one Frame compares once a second while we are in the
		// session and in the world (kRename when it changed: a new character named in the opening after connecting).
		// Cleaned as the server cleans it (common/Name.h), so what the wire's bytes hold is the shown name, not
		// characters the server would drop anyway.
		std::string PlayerName()
		{
			const auto& ini = Config::Get().playerName;
			std::string character;
			if (NameChoice::WantsCharacter(ini)) {
				// The player's name in the game: it is empty (or absent) until a new character has confirmed one in the opening.
				if (const auto player = RE::PlayerCharacter::GetSingleton()) {
					if (const char* name = player->GetDisplayFullName()) {
						character = name;
					}
				}
			}
			auto chosen = NameChoice::Choose(ini, character, Steam::PersonaName());
			auto shown = Name::Sanitize(chosen);
			return shown.empty() ? chosen : shown;  // an ini name nothing is left of: the server makes it "Player N"
		}

		bool InGame()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			return player && player->GetParentCell();
		}

		// The loaded character's ID: the game makes it when the player confirms the name in the opening and
		// keeps it in every save of that character. 0 is an ordinary ID (a character from coc at the main menu
		// has it, and many saves do). Its low half only (CharacterBinding::Character): a quickload of the same
		// character can bring another high half.
		std::uint64_t CurrentCharacter()
		{
			const auto saves = RE::BGSSaveLoadManager::GetSingleton();
			return saves ? CharacterBinding::Character(saves->currentPlayerID) : 0;
		}

		// What CharacterBinding needs to know of us. Joining: set to reach a friend's server, whether in it, connecting
		// or waiting to try again.
		CharacterBinding::Link LinkNow()
		{
			return { Config::Get().host, hostedServer != nullptr, !hostedServer && !serverAddress.empty() };
		}

		std::uint32_t hitsTaken = 0;
		std::uint32_t hitsIgnored = 0;
		std::uint32_t hitsUnseen = 0;      // taken though our copy of the NPC wasn't there to see (PlayerHits): the reporter was near
		LogPace::Pace ignoredHitLog, unseenHitLog, heldHitLog;
		BlastCasts    blastCasts;  // explosions' enchantments waiting to be cast on our player (CastBlasts)
		UnseenAttacker::Said   unseenSaid;
		UnseenAttacker::Lacked lackedSpawns;  // friends' spawns our game heard nothing of for want of a plugin (Receive)
		// The attacker of the hit being read, when it is a plugin's that our game lacks: the session's id for it, and the plugin.
		std::pair<std::uint32_t, std::string> lackedAttacker;
		std::unordered_set<std::uint32_t> farHitLogged;  // players a hit from past PlayerHits::HIT_REACH was ignored from (logged once each)
		float         lastHitMult = 1.0f;  // how much the last hit was scaled (difficulty, VATS)
		float         hitsDealt = 0.0f;    // the health the hits taken cost our player, all told (one made real: before our difficulty)

		// Our copy of the NPC a hit names, if we have one.
		RE::Actor* LocalAttacker(std::uint32_t a_attacker)
		{
			// A friend's spawn (made in their game at runtime) is here as our copy of it, if we placed one; so is a plugin's
			// NPC our game has no reference of (Spawns::Absent: a random encounter's Mr Gutsy out of its holding cell).
			const auto local = a_attacker ? NpcSync::LocalRef(a_attacker) : 0;
			return local ? SaveGuard::LookUp<RE::Actor>(local) : nullptr;
		}

		// Our copy of the NPC that hit our stand-in, as our world has it (PlayerHits::Attacker): there to see (loaded,
		// alive, in our cell or worldspace, within weapon range), or why not.
		PlayerHits::Attacker AttackerState(const RE::PlayerCharacter* a_player, std::uint32_t a_attacker)
		{
			if (a_attacker == 0) {
				return PlayerHits::Attacker::kUnnamed;  // an NPC of a plugin our game (or the session's table) lacks
			}
			const auto actor = LocalAttacker(a_attacker);
			if (!actor || !actor->Get3D()) {
				return PlayerHits::Attacker::kNotHere;
			}
			if (actor->IsDead(false)) {
				return PlayerHits::Attacker::kDead;
			}
			const auto here = a_player->GetParentCell();
			const auto there = actor->GetParentCell();
			if (!here || !there || (here->IsInterior() || there->IsInterior() ? here != there : here->worldSpace != there->worldSpace)) {
				return PlayerHits::Attacker::kElsewhere;
			}
			if (actor->data.location.GetDistance(a_player->data.location) >= PlayerHits::RANGE) {
				return PlayerHits::Attacker::kFar;
			}
			// Ours runs its own AI here (we run it, nobody does, or it is let go while its runner is silent): its own blows
			// reach our player here, and the friend's report of theirs would be the same NPC's blows a second time.
			return NpcSync::ActsHere(a_attacker) ? PlayerHits::Attacker::kActsHere : PlayerHits::Attacker::kHere;
		}

		// Why the NPC a hit names is not to be seen here, in words, and whether that was not said of it yet.
		std::pair<std::string, bool> WhyUnseen(const Protocol::PlayerHit& a_hit, PlayerHits::Attacker a_state)
		{
			UnseenAttacker::Facts facts{ .attacker = a_hit.attacker, .state = a_state };
			if (a_hit.attacker == 0) {
				facts.attacker = lackedAttacker.first;
				facts.lacked = lackedAttacker.second;
			} else {
				facts.lacked = lackedSpawns.PluginOf(a_hit.attacker);
				facts.copy = Spawns::CopyState(a_hit.attacker);
			}
			return { UnseenAttacker::Text(facts), unseenSaid.First(facts.attacker, UnseenAttacker::Of(facts)) };
		}

		// Menus that stop the game (pause menu, Pip-Boy, ...): no damage lands while it's stopped.
		bool GamePaused()
		{
			return GameStop::Now();
		}

		// Something hit our stand-in in another player's world.
		void ApplyDamageToPlayer(const Protocol::PlayerHit& a_hit)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto values = RE::ActorValue::GetSingleton();
			if (!WorldSync::InWorld() || !player || !values || !values->health || player->IsDead(false) || a_hit.damage <= 0.0f) {
				return;
			}
			if (const bool paused = GamePaused(); paused || Story::InOpening()) {
				++hitsIgnored;
				// Said, paced: a game brought to Vault 111 by console is in the opening and drops every hit (three rig runs
				// went by with no hit and no word of why, 2026-11-21).
				if (heldHitLog.Due(Clock::now())) {
					REX::INFO("Session: a hit by {:08X} on our stand-in in player {}'s game ignored: {} ({} such since the last line)", a_hit.attacker, a_hit.playerId,
						paused ? "our game is paused (a menu)" : "we are in the game's opening (Vault 111 before Out of Time)", heldHitLog.Since());
				}
				return;
			}
			// The creature's kill move plays on our player: that is the blow (KillPairs.h).
			if (!a_hit.byPlayer && GrabSync::LeavesOut(a_hit.attacker)) {
				return;
			}
			// The NPC that hit our stand-in there may not be here to see: dead here (the session had it dead, the host's
			// game has it back), on the other side of a door, not loaded yet, or one our game can't name (attacker 0). The
			// hit counts all the same when the friend who reported it (a_hit.playerId) is near us: it stands beside our
			// stand-in in their game (PlayerHits). Before, every such hit was ignored, and the enemy couldn't hurt us at all.
			PlayerHits::Facts facts;
			facts.byPlayer = a_hit.byPlayer;
			facts.attacker = a_hit.byPlayer ? PlayerHits::Attacker::kUnnamed : AttackerState(player, a_hit.attacker);
			if (const auto reporter = RemotePlayers::PositionOf(a_hit.playerId)) {
				facts.reporterApart = Rides::RidesWithUs(a_hit.playerId) ? 0.0f : reporter->GetDistance(player->data.location);
			}
			const auto now = Clock::now();
			const auto verdict = PlayerHits::Judge(facts);
			switch (verdict) {
			case PlayerHits::Verdict::kFarOff:
				++hitsIgnored;
				if (farHitLogged.insert(a_hit.playerId).second) {
					REX::WARN("Session: a hit on our stand-in in player {}'s game ignored: they are {:.0f} units from us, past anything their game reaches (said once a player)",
						a_hit.playerId, *facts.reporterApart);
				}
				return;
			case PlayerHits::Verdict::kIgnore:
				++hitsIgnored;
				REX::DEBUG("Session: a hit by {:08X} from player {} ignored (it is {}; damage {:.1f})", a_hit.attacker, a_hit.playerId, PlayerHits::Name(facts.attacker), a_hit.damage);
				if (const auto [why, first] = facts.attacker == PlayerHits::Attacker::kActsHere ? std::pair{ std::string{ PlayerHits::Name(facts.attacker) }, false } : WhyUnseen(a_hit, facts.attacker);
					ignoredHitLog.Due(now) || first) {
					REX::INFO("Session: a hit by {:08X} on our stand-in in player {}'s game ignored: {}, and they are {} ({} ignored since the last line)", a_hit.attacker,
						a_hit.playerId, why, facts.reporterApart ? std::format("{:.0f} units away", *facts.reporterApart) : "not in our cell",
						ignoredHitLog.Since());
				}
				return;
			case PlayerHits::Verdict::kTakeUnseen:
				++hitsUnseen;
				if (const auto [why, first] = WhyUnseen(a_hit, facts.attacker); unseenHitLog.Due(now) || first) {
					REX::INFO("Session: a hit by {:08X} on our stand-in in player {}'s game taken though it is not to be seen here: {}; they are {:.0f} units from us ({} such since the last line)",
						a_hit.attacker, a_hit.playerId, why, *facts.reporterApart, unseenHitLog.Since());
				}
				break;
			case PlayerHits::Verdict::kTake:
				break;
			}
			++hitsTaken;
			// An NPC's hit with its copy here to strike with is made a real hit on our player (RealHits): our perks,
			// armor, limbs and stagger apply, and the engine scales it by our difficulty and VATS itself.
			if (PlayerHits::MakeReal(verdict, a_hit.byPlayer, a_hit.kind)) {
				if (const auto health = RealHits::Strike(player, LocalAttacker(a_hit.attacker), a_hit)) {
					lastHitMult = 1.0f;
					hitsDealt += *health;  // before our difficulty, which the engine applies as the hit lands
					// An explosion that went off there alone: its own enchantment is cast in a moment (CastBlasts).
					if (a_hit.kind == Protocol::HitKind::kExplosion && RealHits::BlastHasEffect(a_hit.explosion)) {
						blastCasts.Hear({ a_hit.playerId, a_hit.blast, a_hit.explosion, a_hit.attacker }, GameClock::Now());
					}
					return;
				}
			}
			lastHitMult = RealHits::TakenMult(player, a_hit.byPlayer);
			const float damage = (std::min)(a_hit.damage * lastHitMult, 1000.0f);
			static_cast<RE::ActorValueOwner&>(*player).ModActorValue(RE::ACTOR_VALUE_MODIFIER::kDamage, *values->health, -damage);
			hitsDealt += damage;
			REX::DEBUG("Session: a hit by {:08X} from player {} taken ({}; damage {:.1f} x {:.2f} = {:.1f})", a_hit.attacker, a_hit.playerId, PlayerHits::Name(facts.attacker), a_hit.damage,
				lastHitMult, damage);
		}

		// The enchantments of explosions that went off in a friend's game alone and struck our stand-in there, cast on our
		// player once each, when none like it is about here (BlastCasts). Every frame.
		void CastBlasts()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!WorldSync::InWorld() || !player || player->IsDead(false) || Story::InOpening()) {
				blastCasts.Clear();
				return;
			}
			for (const auto& cast : blastCasts.Late(GameClock::Now(), WeaponFire::ExplosionHere)) {
				REX::WARN("Session: an explosion {:08X} is here after we cast the one player {}'s game kept: if it is our copy of it, its effect came twice", cast.base, cast.reporter);
			}
			for (const auto& cast : blastCasts.Due(GameClock::Now(), WeaponFire::ExplosionHere)) {
				if (AttackerState(player, cast.attacker) == PlayerHits::Attacker::kHere) {
					RealHits::CastBlast(player, LocalAttacker(cast.attacker), cast.base);
				}
			}
		}

		// What the HUD says of our mods compared with the host's (ModDiff::Tracker decides when): the plugins only one of us
		// has, or, refused for our load order, the moved ones too.
		void NotifyMods(bool a_refused = false)
		{
			if (const auto count = hostMods.Differing(a_refused); count == 0) {
				Notify("mods.match");
			} else {
				Notify("mods.differ", { { "n", count }, { "key", UiKeyNames::Display(Config::Get().keyMenu) } });
			}
		}

		// The session's load order came (kLoadOrder: our hello's differed, or we asked): ours compared with it, the
		// plugins the host lets differ left out, goes to the log name by name, and to the HUD when it is news
		// (ModDiff::Tracker). Whatever it says we are let in (form IDs are translated by plugin name), unless our hello or
		// the session's first sent no list.
		void OnHostLoadOrder(const Protocol::LoadOrder& a_hosts)
		{
			auto       diff = ModDiff::Compare(plugins, a_hosts.plugins, a_hosts.ignored);
			const bool same = diff == hostMods.Known();
			if (same) {
				REX::INFO("Session: mods: the host's load order again, {} differ as before", diff.Count());
			} else {
				for (const auto& line : ModDiff::LogLines(diff)) {
					REX::INFO("Session: mods: {}", Redact::OneLine(line));
				}
				if (!a_hosts.ignored.empty()) {
					std::string names;
					for (const auto& name : a_hosts.ignored) {
						names += (names.empty() ? "" : ", ") + name;
					}
					REX::INFO("Session: mods: the host lets these differ where they move no other plugin: {}", Redact::OneLine(names));
				}
			}
			if (hostMods.OnList(std::move(diff), Clock::now())) {
				NotifyMods();
			}
		}

		// Our form IDs and the session's (common/FormIds.h): the identity until the server's plugin table comes (just
		// before the welcome), and again once we leave. Every packet we send and get goes through FormTranslate on the
		// way (SendOut, Receive), so the rest of the game only sees our own IDs. What had no ID on the other side is
		// counted, and the plugin it was of named once in the log.
		FormIds::Mapper forms;
		bool            tableThisConnection = false;
		// Messages the server sent this connection before its welcome that the join doesn't need (WelcomeGate): dropped, and
		// logged once a connection.
		bool unwelcomedLogged = false;
		struct FormSkips
		{
			std::uint32_t packets = 0;  // messages dropped
			std::uint32_t entries = 0;  // list entries left out (and container changes emptied)
			std::uint32_t fields = 0;   // details set to none
		};
		FormSkips                       skippedOut;
		FormSkips                       skippedIn;
		std::unordered_set<std::string> formPluginsLogged;  // "<" or ">" and the plugin's name
		constexpr std::size_t           MAX_FORM_PLUGINS_LOGGED = 256;

		void NoteSkips(const FormTranslate::Result& a_result, FormTranslate::Way a_way, std::span<const std::uint8_t> a_packet)
		{
			const bool out = a_way == FormTranslate::Way::kToSession;
			auto&      skips = out ? skippedOut : skippedIn;
			skips.packets += a_result.kind == FormTranslate::Result::Kind::kDropped ? 1 : 0;
			skips.entries += a_result.entries;
			skips.fields += a_result.fields;
			const auto type = static_cast<int>(Protocol::PeekType(a_packet).value_or(Protocol::MessageType{}));
			for (const auto id : a_result.unmapped) {
				auto plugin = out ? forms.LocalPlugin(id) : forms.SessionPlugin(id);
				if (plugin.empty()) {
					plugin = "a plugin past the table's end";
				}
				if (formPluginsLogged.size() >= MAX_FORM_PLUGINS_LOGGED || !formPluginsLogged.insert((out ? ">" : "<") + plugin).second) {
					continue;
				}
				if (out) {
					REX::INFO("Session: forms: {} is not in the session's plugin table; what of ours comes from it is not shared (first: {:08X}, message {})", Redact::OneLine(plugin), id, type);
				} else {
					REX::INFO("Session: forms: {} is not in our game; what comes from it is skipped here (first: {:08X}, message {})", Redact::OneLine(plugin), id, type);
				}
			}
		}

		// What our game made, which won't go: a move of ours at a friend's storage is undone, and one at a container a player built,
		// and a request of the host is answered here (a_lacked: the form the session has no ID for).
		void NotSent(const std::vector<std::uint8_t>& a_packet, std::uint32_t a_lacked)
		{
			Storage::Unsent(a_packet);
			WorldSync::Unsent(a_packet);
			WorkshopSync::Unsent(a_packet, a_lacked);
			if (const auto type = Protocol::PeekType(a_packet); type && *type == Protocol::MessageType::kReportSpawn) {
				if (const auto spawn = Protocol::DecodeSpawn(a_packet)) {
					Spawns::Unsent(*spawn, !forms.ToSession(spawn->base));
				}
			}
		}

		// Every packet we send: weapons and armor by our names for them, which go first (GearWire.h), then in the session's numbering,
		// or not at all when what it is about has none there. The rest of our game knows it as it was made.
		void SendOut(std::vector<std::uint8_t> a_packet, bool a_reliable)
		{
			auto gear = Storage::Gear().ToServer(a_packet);
			for (auto& names : gear.names) {
				auto result = FormTranslate::Translate(names, forms, FormTranslate::Way::kToSession);  // (one of a mod the session lacks goes blank)
				client->Send(result.kind == FormTranslate::Result::Kind::kChanged ? std::move(result.packet) : std::move(names), true);
			}
			if (gear.dropped) {
				Storage::GearUnsent(a_packet);
				NotSent(a_packet, 0);
				return;
			}
			auto said = gear.packet ? std::move(*gear.packet) : a_packet;
			if (!forms.Identity()) {
				auto result = FormTranslate::Translate(said, forms, FormTranslate::Way::kToSession);
				NoteSkips(result, FormTranslate::Way::kToSession, said);
				if (result.kind == FormTranslate::Result::Kind::kDropped) {
					NotSent(a_packet, result.unmapped.empty() ? 0 : result.unmapped.front());
					return;
				}
				if (result.kind == FormTranslate::Result::Kind::kChanged) {
					said = std::move(result.packet);
				}
			}
			WorldSync::Sent(a_packet);
			client->Send(std::move(said), a_reliable);
		}

		// The session's plugin table came (before the welcome, or grown by a joiner's plugins).
		void OnPluginTable(const Protocol::PluginTable& a_table)
		{
			const bool grew = std::exchange(tableThisConnection, true);
			forms = FormIds::Mapper(plugins, a_table.plugins);
			Spawns::PluginsChanged();
			if (forms.Identity()) {
				REX::INFO("Session: forms: the session's plugin table is our load order ({} plugins): nothing to translate", forms.Session().Size());
			} else {
				REX::INFO("Session: forms: the session's plugin table has {} plugins, our load order {}: form IDs are translated by plugin name "
						  "({} of ours are not in it, {} of its are not in our game){}",
					forms.Session().Size(), forms.Local().Size(), forms.OursOnly(), forms.SessionsOnly(), grew ? " (grown by a joiner's plugins)" : "");
			}
		}

		// What answers a server's password challenge. Our own server: our host password (sPassword). A Steam friend's
		// session: sPassword too, as before (friends who share one password over Steam keep doing so). A server joined by
		// address: only what was typed for that address, so a server run by someone else never gets an answer made from our
		// own host password; with nothing typed the answer is an empty password's, the server refuses it, and the menu asks
		// for the host's password.
		std::string AnswerPassword()
		{
			if (hostedServer || client != &udpClient) {
				return Config::Get().password;
			}
			return joinPassword.For(serverAddress);
		}

		// Whether the server's welcome or wait may be taken. A password typed for a join by address has to be proved by that
		// server; our own server never asks us, and a Steam friend's session may have none.
		bool MayEnter() { return joiner.MayEnter(!hostedServer && client == &udpClient && !joinPassword.For(serverAddress).empty()); }

		void HandlePacket(std::span<const std::uint8_t> a_data);

		// Weapons and armor by the numbers our game has for them (GearWire.h).
		void ReadGear(std::span<const std::uint8_t> a_data)
		{
			const auto gear = Storage::Gear().FromServer(a_data);
			if (!gear.dropped) {
				HandlePacket(gear.packet ? std::span<const std::uint8_t>{ *gear.packet } : a_data);
			}
		}

		std::string LackedPlugin(std::uint32_t a_session)
		{
			auto plugin = forms.SessionPlugin(a_session);
			return plugin.empty() ? std::string{ "(past the table's end)" } : Redact::OneLine(plugin);
		}

		// A friend's spawn our game can't read, for its base or its place: kept by its id, for the hits it may deal us.
		void NoteLackedSpawn(std::span<const std::uint8_t> a_data)
		{
			const auto type = Protocol::PeekType(a_data);
			const auto spawn = type && *type == Protocol::MessageType::kSpawned ? Protocol::DecodeSpawn(a_data) : std::nullopt;
			if (!spawn) {
				return;
			}
			for (const auto id : { spawn->base, spawn->cell, spawn->worldspace }) {
				if (id != 0 && !forms.ToLocal(id)) {
					lackedSpawns.Dropped(spawn->refId, LackedPlugin(id));
					return;
				}
			}
		}

		// A hit by a plugin's NPC our game lacks names nobody once it is in our numbering: who it was, until the hit is read.
		void NoteLackedAttacker(std::span<const std::uint8_t> a_data)
		{
			const auto type = Protocol::PeekType(a_data);
			if (const auto hit = type && *type == Protocol::MessageType::kPlayerDamaged ? Protocol::DecodePlayerHit(a_data) : std::nullopt; hit && hit->attacker != 0 && !forms.ToLocal(hit->attacker)) {
				lackedAttacker = { hit->attacker, LackedPlugin(hit->attacker) };
			}
		}

		// Every packet we get: in our numbering, or not at all when what it is about has none here.
		void Receive(std::span<const std::uint8_t> a_data)
		{
			heardAt = Clock::now();
			// Before our welcome only what the join needs is read (common/WelcomeGate.h): anything else is not the server's
			// answer to our hello.
			if (!welcomed) {
				if (const auto type = Protocol::PeekType(a_data); !type || !WelcomeGate::ClientReads(*type)) {
					if (!std::exchange(unwelcomedLogged, true)) {
						REX::WARN("Session: a message came before our welcome and was dropped (type {})", type ? static_cast<int>(*type) : -1);
					}
					return;
				}
			}
			if (!forms.Identity()) {
				auto result = FormTranslate::Translate(a_data, forms, FormTranslate::Way::kToLocal);
				NoteSkips(result, FormTranslate::Way::kToLocal, a_data);
				if (result.kind == FormTranslate::Result::Kind::kDropped) {
					if (const auto lacked = FormTranslate::LackedDropOf(a_data, forms)) {
						Drops::OnLacked(lacked->item, Redact::OneLine(forms.SessionPlugin(lacked->form)));
					}
					NoteLackedSpawn(a_data);
					return;
				}
				// A friend whose state named a place our game lacks (a DLC or mod): somewhere we cannot reach, not where
				// their last readable state was. A state of theirs we can read after this undoes it (RemotePlayers).
				for (const auto id : result.placeless) {
					if (id != localId) {
						RemotePlayers::NoteUnplaced(id);
					}
				}
				if (result.kind == FormTranslate::Result::Kind::kChanged) {
					NoteLackedAttacker(a_data);
					ReadGear(result.packet);
					lackedAttacker = {};
					return;
				}
			}
			ReadGear(a_data);
		}

		void HandlePacket(std::span<const std::uint8_t> a_data)
		{
			using Protocol::MessageType;
			switch (Protocol::PeekType(a_data).value_or(MessageType{})) {
			case MessageType::kPluginTable:
				if (const auto msg = Protocol::DecodePluginTable(a_data)) {
					OnPluginTable(*msg);
				}
				break;
			case MessageType::kWelcome:
				if (welcomed) {
					break;  // one welcome per connection: a second would reset the world counters mid-session
				}
				if (!MayEnter()) {
					unprovenAfterPoll = true;  // it never proved the password we answered with, or typed
					break;
				}
				if (const auto msg = Protocol::DecodeWelcome(a_data)) {
					if (SessionSteps::OnWelcome(binding, WorldSync::Loot(), hostedServer != nullptr, *msg) == CharacterBinding::Step::kLeave) {
						leaveAfterPoll = true;  // nothing more of this connection is taken (see Frame)
						break;
					}
					welcomed = true;
					welcomedTo = msg->sessionId;
					if (hostedServer) {
						DoHostSteps(hostStart.Welcomed());  // our own server let our game in: hosting works, and is remembered
					}
					const auto empty = keptFor.Welcome(msg->sessionId);  // what was kept is another session's: none of it goes here
					if (empty.world) {
						worldOut.NewSession();
						Chat::Reset();
					}
					if (empty.quests) {
						QuestSync::OnSessionChanged();
						friendBack.Drop();  // its question was about the last session
						friendBackSave.reset();
					}
					if (std::exchange(joiningTyped, false)) {
						Config::RememberAddress(serverAddress);  // only an address that was joined is kept
					}
					sentEquipment.reset();
					sentFace.reset();
					saidFactions.reset();
					localId = msg->playerId;
					hostId = msg->hostId;
					NpcSync::SetLocalPlayer(localId);
					NpcSync::OnWelcome(msg->sessionId);
					Sneaking::Started();
					Party::SetLocalPlayer(localId);
					RadiantSync::SetLocalPlayer(localId);
					StoryShare::OnWelcome(localId, msg->hostId);
					StoryAliases::OnWelcome();
					EncounterRuns::SetLocalPlayer(localId);
					Spawns::OnWelcome(msg->sessionId, msg->wentBack, hostedServer != nullptr);  // a quest alias's creature waits for the session's list of the dead (the world state brings it)
					WorldSync::OnWelcome(msg->friendlyFire, msg->rules.perPlayerLoot, msg->hostId, !empty.world);  // the host's loot rule, not our ini's
					Drops::OnWelcome(msg->sessionId, msg->playerId);
					Gifts::OnWelcome(msg->playerId, msg->sessionId, msg->rules.containerGifts);
					Trades::OnWelcome(msg->playerId);
					Equipment::OnSessionStart();
					Story::SetShared(msg->sharedStory);
					RadiantSync::OnWelcome(msg->sessionId);  // after the story's sharing: the runs this world shared in the session
					HostRules::Set(msg->rules, msg->sessionId);
					WorkshopSync::OnWelcome(msg->hostId, msg->playerId, !empty.world);  // whose game the shared workshop asks (none on a dedicated server)
					RollHook::OnWelcome(msg->sessionId, msg->rules.npcLevel);  // its level follows (kSessionWorld)
					StorageGuard::Clear();  // whose containers are shut comes again, after the welcome
					Storage::OnWelcome(msg->rules, hostedServer != nullptr, msg->sessionId);
					SettlementAttacks::OnWelcome(hostedServer != nullptr);
					refusals.Clear();
					const bool tellMods = hostMods.OnWelcome();
					Notify(msg->sharedStory ? (msg->friendlyFire ? "session.connected_shared_fire" : "session.connected_shared") :
					                          (msg->friendlyFire ? "session.connected_own_fire" : "session.connected_own"));
					if (tellMods) {
						NotifyMods();  // the list that came before the welcome, after the line saying we are in
					}
					// (The player is told once its list of quests is in: FriendBackFrame.)
					const bool undid = wentBackNotice.OnWelcome(hostedServer != nullptr, msg->sessionId, msg->wentBack, msg->wentBackBeyond);
					if (undid) {
						REX::INFO("Session: the session went back with a save of the host's, further than our world can follow");
					}
					QuestSync::OnWelcome(msg->sessionId, wentBackNotice.Rose(), undid);
					rulesSayAt.reset();
					// A joiner is told the host's rules for being down and per-player loot, once a session (not again at each
					// rejoin), and only when they are not the defaults. The host set them.
					if (!hostedServer && msg->sessionId != rulesToldFor) {
						rulesToldFor = msg->sessionId;
						if (const auto summary = HostRules::Summary(msg->rules); !summary.empty()) {
							Hud::Notify(summary);
						}
						// With no revives a lethal hit kills, and a death loads the newest save, which can be minutes old.
						if (const auto warning = AutoSaveRules::DeathWarning({ .reviveOff = !msg->rules.revive }); !warning.empty()) {
							Hud::Notify(Text::Get(warning));
						}
					}
				}
				break;
			case MessageType::kSessionRules:
				// The rules changed as the session runs (the host's menu, or the dev channel's `rules set`): played by from here, as a
				// welcome that carried them would have set them. Shared storage opens or closes (Storage::OnRuleChanged).
				if (const auto msg = Protocol::DecodeSessionRules(a_data); msg && welcomed) {
					if (!hostedServer) {
						// The host may press through several values: said once they have settled.
						if (!rulesSayAt) {
							rulesBefore = HostRules::Summary(HostRules::Get());
						}
						rulesSayAt = Clock::now() + RULES_SETTLE;
					}
					WorldSync::OnRules(msg->rules.perPlayerLoot);
					HostRules::Set(msg->rules, welcomedTo);
					RollHook::OnRule(msg->rules.npcLevel);
					if (Storage::OnRuleChanged(msg->rules)) {
						Notify(msg->rules.sharedStorage ? "session.storage_on" : "session.storage_off");  // everyone, the host included
					}
					if (WorldSync::OnFriendlyFire(msg->friendlyFire)) {
						Notify(msg->friendlyFire ? "session.friendly_fire_on" : "session.friendly_fire_off");  // everyone, the host included
					}
					REX::INFO("Session: the host changed the session's rules as it runs: friendlyFire={} {}", msg->friendlyFire, HostRules::Describe(msg->rules));
				}
				break;
			case MessageType::kLoadOrder:
				if (const auto msg = Protocol::DecodeLoadOrder(a_data)) {
					OnHostLoadOrder(*msg);
				}
				break;
			case MessageType::kReject:
				if (const auto msg = Protocol::DecodeReject(a_data)) {
					if (msg->reason == Protocol::REJECT_FAULT) {
						faultAfterPoll = true;  // left for good, and said so there
						break;
					}
					const auto answer = refusals.OnReject(msg->reason);
					// Refused for our load order: the list just before it names every plugin that differs, so the HUD says
					// that (one message) in place of the refusal's text.
					const bool modsDiffer = hostMods.OnRefused() && msg->reason.starts_with(Protocol::REJECT_LOAD_ORDER);
					if (answer.notify && modsDiffer) {
						REX::INFO("Session: refused: {}", Redact::OneLine(msg->reason));
						NotifyMods(true);
					} else if (answer.notify) {
						Say(Text::Format("session.notice", { { "text", Text::Reject(msg->reason) } }),
							Text::FormatEnglish("session.notice", { { "text", Text::Reject(msg->reason, Text::OwnVersion(), true) } }));
					}
					nextConnectAttempt = Clock::now() + answer.retryIn;
					// A join by address answered with a wrong typed password: it isn't tried again on its own (each wrong guess
					// makes our address wait longer); the menu asks for it again.
					if (msg->reason == "Wrong password") {
						joinPassword.OnWrong();
					}
					// Banned: trying again would be refused every time (and fill the host's log); the player joins again
					// from the menu once the host has unbanned them.
					// Turned away by the host's hand (or not answered in time): the same, the host would be asked every minute.
					if (msg->reason == Protocol::REJECT_BANNED || msg->reason == Protocol::REJECT_JOIN_REFUSED || msg->reason == Protocol::REJECT_JOIN_TIMEOUT) {
						removedAfterPoll = true;
					}
				}
				break;
			case MessageType::kChallenge:
				// The server wants the password proved: our hello again, with the answer in it (the password never leaves).
				// The answer is tied to this connection, and the server must prove the password back (kPasswordProof).
				if (const auto msg = Protocol::DecodeChallenge(a_data); msg && !welcomed) {
					const auto answer = joiner.Answer(AnswerPassword(), msg->salt, msg->nonce, client->ChannelBinding());
					if (answer) {
						auto hello = sentHello;
						hello.password.clear();
						hello.proof.assign(answer->begin(), answer->end());
						SendOut(Protocol::Encode(hello), true);
						REX::INFO("[tla] g hello proof=1");  // the same hello, answering the challenge
						if (!hostedServer && client == &udpClient) {
							joinPassword.Answered(serverAddress);  // forgotten if the server says it is wrong (kReject)
						}
					} else {
						REX::WARN("Session: the password challenge could not be answered");
						unprovenAfterPoll = unprovenAfterPoll || joiner.AskedTooOften();
					}
				}
				break;
			case MessageType::kPasswordProof:
				if (const auto msg = Protocol::DecodePasswordProof(a_data); msg && !welcomed && !joiner.OnServerProof(msg->proof)) {
					unprovenAfterPoll = true;  // not the proof of the password we answered with
				}
				break;
			case MessageType::kJoinWait:
				if (Protocol::DecodeJoinWait(a_data) && !welcomed) {
					if (!MayEnter()) {
						unprovenAfterPoll = true;
						break;
					}
					Notify("session.join_waiting");
				}
				break;
			case MessageType::kRemoved:
				// The host kicked or banned us: said in our language, and we stop reconnecting (the connection closes next).
				if (const auto msg = Protocol::DecodeRemoved(a_data)) {
					Notify(msg->reason == Protocol::RemovedReason::kBanned ? "session.banned" : "session.kicked");
					removedAfterPoll = true;
				}
				break;
			case MessageType::kBuildRight:
				// Our own right to build at the host's settlements; the host's game hears everyone's, for its menu.
				if (const auto msg = Protocol::DecodeBuildRight(a_data); msg && welcomed) {
					if (msg->playerId == localId) {
						WorkshopSync::OnBuildRight(msg->mayBuild);
					} else if (hostedServer) {
						buildersHere[msg->playerId] = msg->chosen;
						++buildersSerial;
					}
				}
				break;
			case MessageType::kHostInfo:
				// Only our own server sends it, to the host's game.
				if (const auto msg = Protocol::DecodeHostInfo(a_data); msg && hostedServer) {
					hostInfo = *msg;
					++hostInfoSerial;
					// Someone by address waits for the host's word: said once on the HUD (the host controls list them).
					std::set<std::uint32_t> still;
					for (const auto& waiting : msg->waiting) {
						still.insert(waiting.id);
						BugReport::Note(waiting.name, BugReport::Name::kPlayer);  // shown in the host controls: out of the bug report
						if (joinersToldOf.insert(waiting.id).second) {
							Hud::Notify(Text::Format("session.join_asks", { { "name", waiting.name } }));
						}
					}
					joinersToldOf = std::move(still);
				}
				break;
			case MessageType::kPlayerJoined:
				if (const auto msg = Protocol::DecodePlayerJoined(a_data)) {
					// The server cleaned the name; cleaned again here, so a changed server's name can't reach the HUD's text
					// fields with markup or bytes that aren't UTF-8 in it (common/Name.h).
					const auto name = Name::Shown(msg->name, msg->playerId);
					BugReport::Note(msg->name, BugReport::Name::kPlayer, Name::Sanitize(msg->name));  // as sent and as shown: out of the bug report
					RemotePlayers::Add(msg->playerId, name, msg->appearance);
					WorkshopSync::OnPlayerJoined();  // our pieces' power, for their copies of them
					REX::INFO("Session: player {} joined", msg->playerId);
					RadiantSync::OnPlayerJoined();  // our radiants' runs, for them
					StoryShare::OnPlayerJoined();  // a story quest this game refused to start is asked again
					EncounterRuns::OnPlayerJoined();  // our encounters' runs, for them
					RackDisplays::OnPlayerJoined();   // our racks' weapons, for them
					Hud::Notify(Text::Format("session.player_joined", { { "player", name } }));
				}
				break;
			case MessageType::kRenamed:
				if (const auto msg = Protocol::DecodeRename(a_data)) {
					const auto before = RemotePlayers::NameOf(msg->playerId);
					const auto name = Name::Shown(msg->name, msg->playerId);
					BugReport::Note(msg->name, BugReport::Name::kPlayer, Name::Sanitize(msg->name));
					if (!before.empty() && name != before) {
						RemotePlayers::Rename(msg->playerId, name);  // their name tag and the player list follow
						REX::INFO("Session: player {} renamed", msg->playerId);
						Hud::Notify(Text::Format("session.player_renamed", { { "player", before }, { "name", name } }));
					}
				}
				break;
			case MessageType::kPlayerLeft:
				if (const auto msg = Protocol::DecodePlayerLeft(a_data)) {
					const auto name = RemotePlayers::NameOf(msg->playerId);
					RemotePlayers::Remove(msg->playerId);
					buildersSerial += static_cast<std::uint32_t>(buildersHere.erase(msg->playerId));
					Party::OnPlayerLeft(msg->playerId);
					Together::OnPlayerLeft(msg->playerId);
					Sneaking::OnPlayerLeft(msg->playerId);
					FrameLoans::OnPlayerLeft(msg->playerId);
					Voice::OnPlayerLeft(msg->playerId);
					Rides::Left(msg->playerId);
					WorkshopSync::OnPlayerLeft(msg->playerId);  // their copies' power, shown no more
					PlacingPreview::OnPlayerLeft(msg->playerId);  // the piece they held
					VehicleModels::OnPlayerLeft(msg->playerId);   // and the vehicle they drove
					MovedObjects::OnPlayerLeft(msg->playerId);
					EncounterRuns::OnPlayerLeft(msg->playerId);  // their encounters' runs we follow end here
					StoryShare::OnPlayerLeft(msg->playerId);
					RadiantSync::OnPlayerLeft(msg->playerId);    // their radiants' runs we follow with their actors are followed no more
					QuestSync::OnPlayerLeft(msg->playerId);      // their stages still waiting here are nobody's now
					RackDisplays::OnPlayerLeft(msg->playerId);  // their racks' weapons go
					REX::INFO("Session: player {} left", msg->playerId);
					Chat::OnPlayerLeft(name);
					Hud::Notify(name.empty() ? Text::Get("session.someone_left") : Text::Format("session.player_left", { { "player", name } }));
				}
				break;
			case MessageType::kPlayerReloaded:
				if (const auto msg = Protocol::DecodePlayerReloaded(a_data)) {
					RadiantSync::OnPlayerReloaded(msg->playerId);  // our radiants' runs, which their game knows no more
					EncounterRuns::OnPlayerReloaded(msg->playerId);  // their encounters' runs we follow end here; ours go again
				}
				break;
			case MessageType::kPlayerLoading:
				if (const auto msg = Protocol::DecodeLoading(a_data); msg && msg->playerId != localId) {
					RemotePlayers::SetLoading(*msg);  // their stand-in goes, and the NPCs their game runs are held still (LoadingNotice.h)
				}
				break;
			case MessageType::kPlayerRide:
				if (const auto msg = Protocol::DecodeRide(a_data); msg && msg->playerId != localId) {
					if (msg->seat != Protocol::RideSeat::kNone) {
						Together::OnFriendRides(msg->playerId);
					}
					Rides::Set(*msg);
				}
				break;
			case MessageType::kExplosion:
				if (const auto msg = Protocol::DecodeExplosion(a_data)) {
					WeaponFire::ApplyExplosion(*msg, true);  // a friend's own report: kept from our player with friendly fire off (FriendBlasts)
				}
				break;
			case MessageType::kStorageOwners:
				if (const auto msg = Protocol::DecodeStorageOwners(a_data)) {
					Storage::OnOwners(*msg);
				}
				break;
			case MessageType::kBenchLinks:
				if (const auto msg = Protocol::DecodeBenchLinks(a_data)) {
					Storage::OnBenchLinks(*msg);  // the host's supply lines: viewed with the workbench at our builds there
				}
				break;
			case MessageType::kStorageEarlier:
				if (const auto msg = Protocol::DecodeStorageListing(a_data)) {
					Storage::OnEarlier(*msg);
				}
				break;
			case MessageType::kStorageContents:
				if (const auto msg = Protocol::DecodeStorageListing(a_data)) {
					Storage::OnContents(*msg);
				}
				break;
			case MessageType::kStorageRefused:
				if (const auto msg = Protocol::DecodeStorageRefusal(a_data)) {
					if (Protocol::IsBuiltHolderRef(msg->container) && msg->builder != 0) {
						WorldSync::OnBuiltRefused(*msg);  // a move at a container a player built: undone in its book or its piece
					} else {
						Storage::OnRefused(*msg);
					}
				}
				break;
			case MessageType::kPileMarks:
				if (const auto msg = Protocol::DecodePileMarks(a_data)) {
					Storage::OnMarks(*msg);  // which of the changes that follow are the shared pile's
				}
				break;
			case MessageType::kPileTotals:
				if (const auto msg = Protocol::DecodePileTotals(a_data)) {
					Storage::OnTotals(*msg);
				}
				break;
			case MessageType::kStashRefused:
				if (const auto msg = Protocol::DecodeStashRefusal(a_data)) {
					Storage::OnStashRefused(*msg);
				}
				break;
			case MessageType::kStorageAccess:
				if (const auto msg = Protocol::DecodeStorageAccessRight(a_data)) {
					Storage::OnAccess(*msg);
				}
				break;
			case MessageType::kGoodbye:
				if (const auto msg = Protocol::DecodeGoodbye(a_data)) {
					Storage::OnGoodbye(*msg);
				}
				break;
			case MessageType::kWorldOrigin:
				if (const auto msg = Protocol::DecodeWorldOrigin(a_data)) {
					Storage::OnWorldOrigin(*msg);
				}
				break;
			case MessageType::kStorageCaughtUp:
				if (const auto msg = Protocol::DecodeStorageCaughtUp(a_data)) {
					Storage::OnCaughtUp(*msg);  // after the world state it follows: our moves at a friend's storage settle
				}
				break;
			case MessageType::kDestructions:
				if (const auto msg = Protocol::DecodeDestructions(a_data)) {
					Destructibles::Apply(*msg);
				}
				break;
			case MessageType::kObjectHeld:
				if (const auto msg = Protocol::DecodeObjectHold(a_data)) {
					MovedObjects::OnHeld(*msg);
				}
				break;
			case MessageType::kObjectRested:
				if (const auto msg = Protocol::DecodeObjectRest(a_data)) {
					MovedObjects::OnRested(*msg);
				}
				break;
			case MessageType::kActivation:
				if (const auto msg = Protocol::DecodeActivation(a_data)) {
					if (msg->builder != 0) {
						WorkshopSync::ApplyBuiltPress(*msg);  // a friend pressed their copy of one of our built pieces
					} else {
						WorldSync::ApplyRemoteActivation(msg->refId, msg->playerId, msg->floor);
					}
				}
				break;
			case MessageType::kActorDied:
				if (const auto msg = Protocol::DecodeActorDeath(a_data)) {
					// Before the kill: the victim's name is still readable either way. A spawn's is our NPC under it.
					if (!Protocol::IsSpawnRef(msg->refId) && !Spawns::IsAbsent(msg->refId)) {
						Party::OnActorDied(*msg);
					} else if (const auto local = Spawns::LocalOf(msg->refId)) {
						auto named = *msg;
						named.refId = local;
						Party::OnActorDied(named);
					}
					WorldSync::ApplyRemoteDeath(*msg);
				}
				break;
			case MessageType::kActorHealth:
				if (const auto msg = Protocol::DecodeActorHealth(a_data)) {
					WorldSync::ApplyRemoteHealth(msg->refId, msg->health, msg->maximum);
				}
				break;
			case MessageType::kActorDamaged:
				if (const auto msg = Protocol::DecodeActorHealth(a_data)) {
					WorldSync::ApplyRemoteDamage(msg->refId, msg->health, msg->seq, msg->playerId, msg->byKind, msg->by);
				}
				break;
			case MessageType::kDamageAnswer:
				if (const auto msg = Protocol::DecodeDamageAnswer(a_data)) {
					WorldSync::OnDamageAnswer(*msg);
				}
				break;
			case MessageType::kContainerChanged:
				if (const auto msg = Protocol::DecodeIndexedContainerChange(a_data)) {
					WorldSync::ApplyContainerChange(*msg);
				}
				break;
			case MessageType::kRefPickedUp:
				if (const auto msg = Protocol::DecodeRefPickedUp(a_data)) {
					WorldSync::ApplyRemotePickup(*msg);
				}
				break;
			case MessageType::kQuestStage:
				if (const auto msg = Protocol::DecodeQuestStage(a_data)) {
					if (!WorldSync::ApplyScriptDoor(*msg)) {  // a stage that opens a door (ScriptDoors), not one QuestSync shares
						QuestSync::Apply(*msg, true);
					}
				}
				break;
			case MessageType::kStoryPlan:
				if (const auto msg = Protocol::DecodeStoryQuest(a_data)) {
					StoryShare::OnPlan(*msg);
				}
				break;
			case MessageType::kStoryAsk:
				if (const auto msg = Protocol::DecodeStoryOffer(a_data)) {
					if (msg->changed != 0) {
						StoryShare::OnChanged(msg->changed);
					} else {
						StoryShare::OnAsk();
					}
				}
				break;
			case MessageType::kStoryMove:
				if (const auto msg = Protocol::DecodeStoryMove(a_data)) {
					StoryShare::OnMove(*msg);
				}
				break;
			case MessageType::kStoryPicks:
				if (const auto msg = Protocol::DecodeStoryPicks(a_data)) {
					StoryShare::OnPicks(*msg);
				}
				break;
			case MessageType::kRadiantStarted:
				if (const auto msg = Protocol::DecodeRadiantStart(a_data)) {
					if (!EncounterRuns::OnStart(*msg)) {  // an encounter's run, or a radiant's
						if (!StoryShare::Keeps(*msg)) {
							RadiantSync::OnStart(*msg);
						}
					}
				}
				break;
			case MessageType::kRadiantStage:
				if (const auto msg = Protocol::DecodeRadiantStage(a_data)) {
					if (!EncounterRuns::OnStage(*msg)) {
						if (!StoryShare::Keeps(*msg)) {
							RadiantSync::OnStage(*msg);
						}
					}
				}
				break;
			case MessageType::kActorOwners:
				if (const auto msg = Protocol::DecodeOwners(a_data)) {
					Spawns::OnOwners(*msg);  // first: NpcSync finds our spawns under the ids granted here
					WorldSync::BeforeOwners(*msg);  // while NpcSync's table still names who ran each one
					NpcSync::ApplyOwners(*msg);
					WorldSync::OnActorOwners(*msg);
				}
				break;
			case MessageType::kCompanionOwner:
				if (const auto msg = Protocol::DecodeCompanionOwner(a_data)) {
					Companions::OnOwner(*msg);
				}
				break;
			case MessageType::kSettlementAttack:
				if (const auto msg = Protocol::DecodeSettlementAttack(a_data)) {
					SettlementAttacks::OnAttack(*msg);
				}
				break;
			case MessageType::kSettlementOwner:
				if (const auto msg = Protocol::DecodeSettlementOwner(a_data)) {
					SettlementAttacks::OnOwner(*msg);
				}
				break;
			case MessageType::kBenchNumbers:
				if (const auto msg = Protocol::DecodeBenchNumbers(a_data)) {
					WorkshopSync::OnBenchNumbers(*msg);
				}
				break;
			case MessageType::kSettlers:
				if (const auto msg = Protocol::DecodeBenchSettlers(a_data)) {
					WorkshopSync::OnSettlers(*msg);  // the host's settlers: workshop mode offers Command on them there
				}
				break;
			case MessageType::kSettlerJobs:
				if (const auto msg = Protocol::DecodeSettlerJobs(a_data)) {
					WorkshopSync::OnSettlerJobs(*msg);  // the host's settlers: the workshop card names their jobs, and a recruit asks nobody again
				}
				break;
			case MessageType::kAliasPiece:
				if (const auto msg = Protocol::DecodeAliasPiece(a_data)) {
					StoryAliases::OnAliasPiece(*msg);
				}
				break;
			case MessageType::kTakenPieces:
				if (const auto msg = Protocol::DecodeTakenPieces(a_data)) {
					WorkshopSync::OnTakenPieces(*msg);  // the host's pieces with a settler: the workshop card doesn't warn of those
				}
				break;
			case MessageType::kHostSettlements:
				if (const auto msg = Protocol::DecodeHostSettlements(a_data)) {
					WorkshopSync::OnHostSettlements(*msg);  // the host's settlements: a supply line's or a move's list there
				}
				break;
			case MessageType::kSettlementRunners:
				if (const auto msg = Protocol::DecodeSettlementRunners(a_data)) {
					WorkshopSync::OnSettlementRunners(*msg);  // the settlements a friend's game runs: whose pieces stand there
				}
				break;
			case MessageType::kClearedPieces:
				if (const auto msg = Protocol::DecodeClearedPieces(a_data)) {
					WorkshopCleared::OnCleared(*msg);  // what a friend had scrapped at a settlement their game runs
				}
				break;
			case MessageType::kTimeScales:
				if (const auto msg = Protocol::DecodeTimeScales(a_data)) {
					RealTime::OnTimeScales(*msg, localId);
				}
				break;
			case MessageType::kSpawned:
				if (const auto msg = Protocol::DecodeSpawn(a_data)) {
					lackedSpawns.Forget(msg->refId);
					Spawns::Add(*msg);
				}
				break;
			case MessageType::kQuestAliasDeaths:
				if (const auto msg = Protocol::DecodeQuestAliasDeaths(a_data)) {
					Spawns::OnAliasDeaths(*msg);
				}
				break;
			case MessageType::kLoanAsked:
				if (const auto msg = Protocol::DecodeFrameBorrow(a_data)) {
					FrameLoans::OnLoanAsked(*msg);
				}
				break;
			case MessageType::kFrameLent:
				if (const auto msg = Protocol::DecodeFrameLending(a_data)) {
					FrameLoans::OnFrameLent(*msg);
				}
				break;
			case MessageType::kFrameReturned:
				if (const auto msg = Protocol::DecodeFrameReturn(a_data)) {
					FrameLoans::OnFrameReturned(*msg);
				}
				break;
			case MessageType::kFrameKit:
				if (const auto msg = Protocol::DecodeFrameKit(a_data); msg && msg->playerId != localId) {
					if (Protocol::IsSpawnRef(msg->spawnId)) {
						Spawns::OnFrameKit(*msg);
					} else {
						ParkedSuits::OnFrameKit(*msg);
					}
				}
				break;
			case MessageType::kActorStatesRelay:
				if (const auto msg = Protocol::DecodeActorStates(a_data)) {
					NpcSync::ApplyStates(*msg);
				}
				break;
			case MessageType::kPlayerDamaged:
				if (const auto msg = Protocol::DecodePlayerHit(a_data)) {
					ApplyDamageToPlayer(*msg);
				}
				break;
			case MessageType::kPlayerStatus:
				if (const auto msg = Protocol::DecodePlayerStatus(a_data)) {
					Party::ApplyStatus(*msg);
				}
				break;
			case MessageType::kWorldTime:
				if (const auto msg = Protocol::DecodeWorldTime(a_data)) {
					WorldClock::Apply(*msg);
				}
				break;
			case MessageType::kPinged:
				if (const auto msg = Protocol::DecodePing(a_data)) {
					Party::ApplyPing(*msg);
				}
				break;
			case MessageType::kSneak:
				if (const auto msg = Protocol::DecodeSneak(a_data)) {
					Sneaking::Apply(*msg);
				}
				break;
			case MessageType::kPlayerFactions:
				if (auto msg = Protocol::DecodePlayerFactions(a_data)) {
					RemotePlayers::SetFactions(msg->playerId, std::move(msg->factions));
				}
				break;
			case MessageType::kBossShield:
				if (const auto msg = Protocol::DecodeBossShield(a_data)) {
					Overboss::OnShield(*msg);
				}
				break;
			case MessageType::kPlacing:
				if (const auto msg = Protocol::DecodePlacing(a_data)) {
					PlacingPreview::Hear(*msg);
				}
				break;
			case MessageType::kVehicle:
				if (const auto msg = Protocol::DecodeVehicle(a_data)) {
					VehicleModels::Hear(*msg);
				}
				break;
			case MessageType::kPingWordOf:
				if (const auto msg = Protocol::DecodePingWord(a_data)) {
					Party::ApplyPingWord(*msg);
				}
				break;
			case MessageType::kPartyXp:
				if (const auto msg = Protocol::DecodeXpGain(a_data)) {
					Party::ApplyXp(*msg);
				}
				break;
			case MessageType::kDropPlaced:
				if (const auto msg = Protocol::DecodeDroppedItem(a_data)) {
					// A gift, in a container, is Gifts'; a loose drop is Drops', and so is a gift whose container went (lying
					// loose now: Gifts lets go of it first), unless our take of it waits for its answer (Gifts settles that).
					if (!Gifts::OnPlaced(*msg)) {
						Drops::OnPlaced(*msg);
					}
				}
				break;
			case MessageType::kDropGone:
				if (const auto msg = Protocol::DecodeDropGone(a_data)) {
					if (!Trades::OnGone(*msg) && !Gifts::OnGone(*msg)) {
						Drops::OnGone(*msg);
					}
				}
				break;
			case MessageType::kTrade:
				if (const auto msg = Protocol::DecodeTrade(a_data)) {
					Trades::OnTrade(*msg);
				}
				break;
			case MessageType::kDropList:
				if (auto msg = Protocol::DecodeDropList(a_data)) {
					Gifts::OnList(*msg);  // each takes its own: the gifts, and the loose drops but one our take of a gift waits for
					std::erase_if(msg->drops, [](const Protocol::DroppedItem& a_drop) { return a_drop.holder == 0 && Gifts::Claiming(a_drop.dropId); });
					Drops::OnList(*msg);
					if (msg->last) {
						WorkshopSync::OnCaughtUp();  // sent after the welcome's building, on the same ordered link
					}
				}
				break;
			case MessageType::kMarkersFound:
				if (const auto msg = Protocol::DecodeMarkers(a_data)) {
					MapShare::Apply(*msg);
				}
				break;
			case MessageType::kRadio:
				if (const auto msg = Protocol::DecodeRadioState(a_data)) {
					RadioTogether::OnWord(*msg);
				}
				break;
			case MessageType::kLineSpoken:
				if (const auto msg = Protocol::DecodeLine(a_data)) {
					Conversations::Apply(*msg);
				}
				break;
			case MessageType::kNpcEquipment:
				if (const auto msg = Protocol::DecodeNpcEquipment(a_data)) {
					NpcSync::ApplyEquipment(*msg);
				}
				break;
			case MessageType::kNpcName:
				if (const auto msg = Protocol::DecodeNpcName(a_data)) {
					NpcSync::ApplyName(*msg);
				}
				break;
			case MessageType::kNpcSeat:
				if (const auto msg = Protocol::DecodeNpcSeat(a_data)) {
					NpcSync::ApplySeat(*msg);
				}
				break;
			case MessageType::kNpcIdentity:
				if (const auto msg = Protocol::DecodeNpcIdentity(a_data)) {
					NpcSync::ApplyIdentity(*msg);
				}
				break;
			case MessageType::kNpcIdentities:
				if (const auto msg = Protocol::DecodeNpcIdentities(a_data)) {
					for (const auto& identity : *msg) {
						NpcSync::ApplyIdentity(identity);
					}
				}
				break;
			case MessageType::kRollLives:
				if (const auto msg = Protocol::DecodeRollLives(a_data)) {
					// A death the session took: that NPC's roll is over, its next life another (RollHook), reported anew by its runner.
					for (const auto& life : *msg) {
						if (RollHook::SetLives(life)) {
							NpcSync::ForgetRoll(life.refId);
						}
					}
				}
				break;
			case MessageType::kSessionWorld:
				if (const auto msg = Protocol::DecodeSessionWorld(a_data)) {
					RollHook::SetSessionWorld(*msg);
				}
				break;
			case MessageType::kPlayerFace:
				if (auto msg = Protocol::DecodeFace(a_data)) {
					RemotePlayers::SetFace(msg->playerId, std::move(*msg));
				}
				break;
			case MessageType::kWorkshopItem:
				if (const auto msg = Protocol::DecodeWorkshopItem(a_data)) {
					WorkshopSync::Apply(*msg, true);
				}
				break;
			case MessageType::kWorkshopItems:
				if (const auto msg = Protocol::DecodeWorkshopItems(a_data)) {
					for (const auto& item : *msg) {
						WorkshopSync::Apply(item);
					}
				}
				break;
			case MessageType::kOwnWorkshopItems:
				if (const auto msg = Protocol::DecodeWorkshopItems(a_data)) {
					WorkshopSync::AuditOwn(*msg);
				}
				break;
			case MessageType::kWorkshopPower:
				if (const auto msg = Protocol::DecodePowerStates(a_data)) {
					WorkshopSync::ApplyPower(*msg);
				}
				break;
			case MessageType::kBuiltContents:
				if (const auto msg = Protocol::DecodeBuiltContents(a_data)) {
					WorldSync::ApplyBuiltContents(*msg);
				}
				break;
			case MessageType::kBuiltAnims:
				if (const auto msg = Protocol::DecodeBuiltAnims(a_data)) {
					WorkshopSync::ApplyBuiltAnims(*msg);
				}
				break;
			case MessageType::kBuiltStates:
				if (const auto msg = Protocol::DecodeBuiltStates(a_data)) {
					WorkshopSync::ApplyBuiltStates(*msg);
				}
				break;
			case MessageType::kWorkshopDamage:
				if (const auto msg = Protocol::DecodePieceDamages(a_data)) {
					WorkshopSync::ApplyDamage(*msg);
				}
				break;
			case MessageType::kRackGear:
				if (const auto msg = Protocol::DecodeRackGears(a_data)) {
					WorkshopSync::ApplyRackGear(*msg, LocalId());
				}
				break;
			case MessageType::kWorkshopRequest:
				if (const auto msg = Protocol::DecodeWorkshopRequest(a_data)) {
					WorkshopSync::OnRequest(*msg);
				}
				break;
			case MessageType::kWorkshopAnswer:
				if (const auto msg = Protocol::DecodeWorkshopAnswer(a_data)) {
					WorkshopSync::OnAnswer(*msg);
				}
				break;
			case MessageType::kWaitingPieces:
				if (const auto msg = Protocol::DecodeWaitingPieces(a_data)) {
					WorkshopSync::OnWaitingPieces(*msg);
				}
				break;
			case MessageType::kWorkshopResources:
				if (const auto msg = Protocol::DecodeResourceStates(a_data)) {
					WorkshopSync::ApplyResources(*msg);
				}
				break;
			case MessageType::kTerminalChoice:
				if (const auto msg = Protocol::DecodeTerminalChoice(a_data)) {
					TerminalSync::Apply(*msg);
				}
				break;
			case MessageType::kReportAsked:
				if (const auto msg = Protocol::DecodeReportAsked(a_data)) {
					FriendReports::OnAsked(*msg, localId);
				}
				break;
			case MessageType::kReportAnswer:
				if (const auto msg = Protocol::DecodeReportAnswer(a_data)) {
					FriendReports::OnAnswer(*msg, localId);
				}
				break;
			case MessageType::kReportPiece:
				if (const auto msg = Protocol::DecodeReportPiece(a_data)) {
					FriendReports::OnPiece(*msg);
				}
				break;
			case MessageType::kVoiceRelay:
				if (const auto msg = Protocol::DecodeVoice(a_data)) {
					Voice::Apply(*msg);
				}
				break;
			case MessageType::kRevived:
				if (const auto msg = Protocol::DecodeRevive(a_data)) {
					Downed::ApplyRevive(*msg);
				}
				break;
			case MessageType::kChat:
				if (const auto msg = Protocol::DecodeChat(a_data)) {
					Chat::Hear(*msg);
				}
				break;
			case MessageType::kTogether:
				if (const auto msg = Protocol::DecodeTogether(a_data)) {
					Together::Hear(*msg);
				}
				break;
			case MessageType::kGroupDown:
				if (const auto msg = Protocol::DecodeGroupDown(a_data)) {
					Downed::StartAgain(*msg);
				}
				break;
			case MessageType::kQuestDone:
				if (const auto msg = Protocol::DecodeQuestDone(a_data)) {
					QuestSync::ApplyDone(*msg);
				}
				break;
			case MessageType::kQuestReward:
				if (const auto msg = Protocol::DecodeQuestReward(a_data)) {
					QuestRewards::OnReward(*msg);
				}
				break;
			case MessageType::kHeartbeatAck:
				if (const auto msg = Protocol::DecodeHeartbeat(a_data)) {
					Party::ApplyHeartbeatAck(*msg);
				}
				break;
			case MessageType::kKillMove:
				if (const auto msg = Protocol::DecodeKillMove(a_data)) {
					KillMoveSync::Apply(*msg);
				}
				break;
			case MessageType::kPlayerGrab:
				if (const auto msg = Protocol::DecodePlayerGrab(a_data)) {
					GrabSync::Apply(*msg, localId);
				}
				break;
			case MessageType::kPlayerVitals:
				if (const auto msg = Protocol::DecodePlayerVitals(a_data)) {
					CreatureKills::OnVitals(*msg);
				}
				break;
			case MessageType::kShotFired:
				if (const auto msg = Protocol::DecodeShot(a_data)) {
					if (msg->refId == 0) {
						msg->action == Protocol::ShotAction::kShot ? RemotePlayers::PlayShot(msg->playerId, msg->sound, ShotAim::Sent{ .heading = msg->heading, .pitch = msg->pitch }, msg->projectile) : RemotePlayers::PlayAction(msg->playerId, msg->action);
					} else {
						msg->action == Protocol::ShotAction::kShot ? NpcSync::ApplyShot(msg->refId, msg->sound) : NpcSync::ApplyAction(msg->refId, msg->action);
					}
				}
				break;
			case MessageType::kPlayerEquipment:
				if (auto msg = Protocol::DecodeEquipment(a_data)) {
					RemotePlayers::SetEquipment(msg->playerId, std::move(msg->items), std::move(msg->mods));
				}
				break;
			case MessageType::kRefStateChanged:
				if (const auto msg = Protocol::DecodeRefState(a_data)) {
					WorldSync::ApplyRemoteRefState(*msg);
				}
				break;
			case MessageType::kTraps:
				if (const auto msg = Protocol::DecodeTrapStates(a_data)) {
					Traps::Apply(*msg);
				}
				break;
			case MessageType::kRackWeapons:
				if (const auto msg = Protocol::DecodeRackWeapons(a_data)) {
					RackDisplays::OnList(*msg);
				} else {
					RackDisplays::OnUnread();
				}
				break;
			case MessageType::kWorldState:
				if (const auto msg = Protocol::DecodeWorldState(a_data)) {
					WorldSync::ApplyWorldState(*msg);
				}
				break;
			case MessageType::kPlayerStates:
				if (const auto msg = Protocol::DecodePlayerStates(a_data)) {
					for (const auto& entry : msg->players) {
						if (entry.playerId != localId) {
							RemotePlayers::PushState(entry.playerId, entry.state);
						}
					}
				}
				break;
			default:
				break;
			}
		}

		std::optional<Protocol::PlayerState> SampleLocalState(Clock::time_point a_now)
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell) {
				return std::nullopt;
			}

			// Stamped with the time of the engine's last frame (FrameClock.h, EngineClock.h), which moved the player here,
			// rather than this moment of our work, which comes up to a frame off that pace in a game that skips frames
			// unevenly: so stamped, an even run went out as a stand and a leap.
			const auto  at = FrameClock::StampAt(a_now);
			const auto& pos = player->data.location;
			float       speed = 0.0f;
			float       seconds = 0.0f;
			float       vx = 0.0f;
			float       vy = 0.0f;
			if (lastPositionTime != Clock::time_point{}) {
				const float dt = std::chrono::duration<float>(at - lastPositionTime).count();
				if (dt > 0.0f) {
					const float dx = pos.x - lastPosition.x;
					const float dy = pos.y - lastPosition.y;
					speed = std::sqrt(dx * dx + dy * dy) / dt;
					seconds = dt;
					// Not a way anyone goes: a load, a door, a fast travel or a console move (BodyFacing's travel).
					if (speed < BodyFacing::JUMPED) {
						vx = dx / dt;
						vy = dy / dt;
					}
				}
			}
			lastPosition = pos;
			lastPositionTime = at;
			// On a friend's vehicle (VehicleRide): their own way is the one they went on it, not the vehicle's.
			std::optional<Protocol::VehicleRide> onVehicle;
			if (welcomed) {
				const auto seated = PassengerSeat::SayRide();
				if (const auto said = seated ? seated : VehicleModels::SayRide(*player, { pos.x, pos.y, pos.z })) {
					onVehicle = said->ride;
					const bool walked = said->walked && seconds > 0.0f;
					vx = walked ? (*said->walked)[0] / seconds : 0.0f;
					vy = walked ? (*said->walked)[1] / seconds : 0.0f;
					speed = std::hypot(vx, vy);
				}
			}

			Protocol::PlayerState state;
			state.ride = onVehicle;
			state.sequence = ++sequence;
			state.cell = cell->IsInterior() ? cell->GetFormID() : 0;
			state.worldspace = !cell->IsInterior() && cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
			state.x = pos.x;
			state.y = pos.y;
			state.z = pos.z;
			state.heading = player->data.angle.z;
			const auto process = player->currentProcess;
			state.speed = Gait::Reported(process && process->middleHigh ? process->middleHigh->animationSpeed : 0.0f, speed);
			state.moveMode = static_cast<std::uint16_t>(static_cast<const RE::ActorState&>(*player).moveMode);
			state.sentMs = Protocol::SentMs(at);
			// Where the player's own graph has them go, rather than guessed from their path by friends, and where they
			// look: their angle x, which their own game aims their arms by (AimPoint.h). The graph's Pitch only read
			// +-25.5 looking all the way up and down.
			// In first person, not the camera's yaw and our graph's Direction as they are but what a third-person body would do
			// with them (BodyFacing.h, public issue #704): facing the aim with the weapon out, turned to run where it goes with
			// it away, backpedalling when it goes back, and the legs' Direction the way it goes against that, continuous.
			// With the weapon out or an object held, our yaw exactly: MovedObjects sends a held object in our yaw's frame and the
			// friend's game draws it in the stand-in's heading, and aims its arms and unaimed shots along it (FacesLook).
			{
				static const RE::BSFixedString& directionVar = *new RE::BSFixedString{ "Direction" };
				const auto graph = static_cast<const RE::IAnimationGraphManagerHolder*>(player);
				float      direction = 0.0f;
				const bool read = graph->GetGraphVariableImplFloat(directionVar, direction);
				const auto camera = RE::PlayerCamera::GetSingleton();
				// First person, or aiming down the sights from it (the iron sights' own camera state).
				const int  view = camera && camera->currentState ? static_cast<int>(camera->currentState->id.underlying()) : -1;
				const bool first = view == RE::CameraStates::kFirstPerson || view == RE::CameraStates::kIronSights;
				const auto body = sentBody.Next({ .yaw = player->data.angle.z,
					.graphDirection = read ? direction : -1.0f,
					.vx = vx,
					.vy = vy,
					.speed = state.speed,
					.firstPerson = first,
					.weaponDrawn = WeaponOut(*player),
					.holding = static_cast<bool>(player->grabbedObject.get()),
					.sprinting = (state.moveMode & Gait::MOVE_SPRINTING) != 0,
					.seconds = seconds });
				state.heading = body.heading;
				state.direction = Protocol::PackDirection(body.direction);
				state.pitch = Protocol::PackPitch(AimPoint::PitchFromLooking(player->data.angle.x));
				std::scoped_lock l{ sentFacingLock };
				sentFacing = SentFacing{ .heading = body.heading, .direction = body.direction, .shaped = body.shaped };
			}
			// What they stand on, if a friend's copy of it moves apart from ours (a lift's car): their stand-in goes with the friend's.
			{
				auto ride = PlatformUnder(player, pos, at);
				platformStates += ride.ref != 0;
				if (ride.ref == 0 && platformLast != 0) {
					REX::INFO("Session: our player stands on {:08X} no more", platformLast);
				}
				if (ride.ref != 0 && ride.ref != platformLast) {
					REX::INFO("Session: our player stands on {:08X} (node '{}'), named in our state", ride.ref, ride.node);
				}
				platformLast = ride.ref;
				state.platform = ride.ref;
				state.platformNode = std::move(ride.node);
				state.px = ride.dx;
				state.py = ride.dy;
				state.pz = ride.dz;
			}
			// Not while on the ground: a downed player's stand-in lies down by their status (DownRules::StandInDown), and the
			// sneak stance the down leaves is stood out of as they get up (DownRules::Self). Sent for being down, as it once
			// was to crouch the stand-in, it crouched it as it got up, and a stop the graph refused then left it crouched
			// until its friend sneaked and stood again themselves.
			if (player->IsSneaking() && !Downed::IsDown()) {
				state.flags |= Protocol::kSneaking;
			}
			if (WeaponOut(*player)) {
				state.flags |= Protocol::kWeaponDrawn;
			}
			using CharacterState = RE::IMovementState::CHARACTER_STATE;
			switch (static_cast<const RE::IMovementState&>(*player).DoGetCharacterState()) {
			case CharacterState::kJumping:
				state.flags |= Protocol::kInAir | Protocol::kJumping;
				break;
			case CharacterState::kInAir:
				state.flags |= Protocol::kInAir;
				break;
			case CharacterState::kSwimming:
				state.flags |= Protocol::kSwimming;
				break;
			default:
				break;
			}
			// A position, heading or speed the engine hands us as no finite number (or far outside any world) is not sent:
			// friends' games would refuse it, and the next sample, a twentieth of a second on, will do.
			if (!state.IsFinite()) {
				return std::nullopt;
			}
			return state;
		}

		// A settler of the same sex as our character, unless the ini picks someone.
		std::uint32_t DefaultAppearance()
		{
			constexpr std::uint32_t FEMALE_SETTLER = 0x0020A578;
			constexpr std::uint32_t MALE_SETTLER = 0x0020A57B;
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto npc = player ? player->GetNPC() : nullptr;
			return npc && npc->IsFemale() ? FEMALE_SETTLER : MALE_SETTLER;
		}

		// When a packet of the session last came (none since the last disconnect: empty). A link that fails is noticed
		// only after a silence (SteamTransport's TIMEOUT): our encounter runs' windows don't count it (Spawns::Reset).
		std::optional<std::chrono::steady_clock::time_point> lastHeard;

		// Echo test mode (see SetEcho).
		constexpr std::uint32_t ECHO_ID = 0xFFFFFFFF;
		bool                    echo = false;
		float                   echoOffsetX = 0.0f;
		float                   echoOffsetY = 0.0f;

		// The clean-up lists: OnDisconnected and SwitchServer (the session is left), OnBeforeSaveOrLoad, OnGameLoaded. Each part has a
		// step of its own there, so one that throws doesn't keep the rest from running, which would leave a session's state in a
		// solo game or the old world's in the loaded one. A part that runs each frame is on all three, or tests/CleanUpListsTests.cpp
		// says why it isn't.
		constexpr std::string_view LEAVE = "leaving the session";
		constexpr std::string_view LOADED = "after the load";

		template <class Work>
		void Guarded(std::string_view a_list, std::string_view a_part, Work&& a_work)
		{
			try {
				std::forward<Work>(a_work)();
			} catch (...) {
				REX::ERROR("Session: {}, {}: {}", a_list, a_part, PartGuard::What());
			}
		}

		void OnDisconnected()
		{
			if (welcomed) {
				Notify("session.disconnected");
			}
			welcomed = false;
			hostMods.OnDisconnected();  // an ask out on this connection gets no answer
			hostInfo.reset();
			buildersHere.clear();
			++buildersSerial;
			forms = {};                 // our own IDs again, until the next session's table
			tableThisConnection = false;
			unwelcomedLogged = false;
			formPluginsLogged.clear();
			lackedSpawns.Clear();
			localId = 0;
			hostId = 0;
			hostInfoAsked = 0;
			Guarded(LEAVE, "Drops", [&] { Drops::Reset(); });  // our copies of what lies about go (the record stays: it is our world's)
			Guarded(LEAVE, "Trades", [&] { Trades::Reset(); });  // the window closes, what is in it back with our player; what waits is the server's to keep
			Guarded(LEAVE, "PickPast", [&] { PickPast::Reset(); });
			Guarded(LEAVE, "Gifts", [&] { Gifts::Reset(); });  // our copies of gifts leave the container; nothing is given back (the server waits for our record)
			Guarded(LEAVE, "Traps", [&] { Traps::Reset(); });
			Guarded(LEAVE, "DeathDrops", [&] { DeathDrops::Reset(); });
			Guarded(LEAVE, "RackDisplays", [&] { RackDisplays::Reset(); });
			Guarded(LEAVE, "RadiantSync", [&] { RadiantSync::SetLocalPlayer(0); });
			Guarded(LEAVE, "EncounterRuns", [&] { EncounterRuns::SetLocalPlayer(0); });
			Guarded(LEAVE, "Storage", [&] { Storage::OnDisconnected(); });  // before WorldSync forgets: the session's things leave a friend's copy we view
			Guarded(LEAVE, "RemotePlayers", [&] { RemotePlayers::RemoveAll(); });
			Guarded(LEAVE, "Rides", [&] { Rides::Reset(); });
			Guarded(LEAVE, "WorldSync", [&] { WorldSync::Reset(false); });
			Guarded(LEAVE, "CopyWatch", [&] { CopyWatch::DropPlayerHits(false); });  // the rig's `hitevents off` ends with the session: the next one hears our hits
			Guarded(LEAVE, "SessionSteps", [&] { SessionSteps::OnDisconnected(WorldSync::Loot()); });
			Guarded(LEAVE, "FrameLoans", [&] { FrameLoans::Reset(); });  // before Spawns: a frame lent to us and not worn yet is emptied while our copy of it is there
			Guarded(LEAVE, "Spawns", [&] { Spawns::Reset(std::exchange(lastHeard, std::nullopt).value_or(std::chrono::steady_clock::now())); });  // our copies of friends' spawns go (before NpcSync forgets their mirrors)
			Guarded(LEAVE, "NpcSync", [&] { NpcSync::Reset(); });
			Guarded(LEAVE, "ParkedSuits", [&] { ParkedSuits::Reset(); });  // our own pieces show again on the frames a friend used
			Guarded(LEAVE, "Sneaking", [&] { Sneaking::Reset(); });
			Guarded(LEAVE, "Overboss", [&] { Overboss::Reset(); });
			Guarded(LEAVE, "WeaponFire", [&] { WeaponFire::EndAllShields(); });
			Guarded(LEAVE, "InertShots", [&] { InertShots::ForgetExpected(); });  // no stand-in of this session fires again
			Guarded(LEAVE, "WeaponFire", [&] { WeaponFire::DropHandThrowables(); });
			Guarded(LEAVE, "MenuBadges", [&] { MenuBadges::DropAll(); });
			Guarded(LEAVE, "MenuBadges", [&] { MenuBadges::Release(); });  // the model and our node it hangs under go with the session
			Guarded(LEAVE, "Chat", [&] { Chat::OnDisconnected(); });  // the lines stay to be read (SwitchServer forgets them)
			Guarded(LEAVE, "Together", [&] { Together::Reset(); });  // our player out of a hug, before the friends' figures go
			Guarded(LEAVE, "PlacingPreview", [&] { PlacingPreview::Release(); });  // and the pieces friends were placing
			Guarded(LEAVE, "PassengerSeat", [&] { PassengerSeat::Release(); });  // our player out of a friend's first
			Guarded(LEAVE, "VehicleModels", [&] { VehicleModels::Release(); });  // and the vehicles they drove
			Guarded(LEAVE, "Party", [&] { Party::Reset(); });
			Guarded(LEAVE, "WorldClock", [&] { WorldClock::Reset(); });
			Guarded(LEAVE, "Voice", [&] { Voice::Reset(); });
			Guarded(LEAVE, "FriendReports", [&] { FriendReports::Reset(); });  // no yes outlives the session it was given in
			Guarded(LEAVE, "MapShare", [&] { MapShare::Reset(); });
			Guarded(LEAVE, "StoryAliases", [&] { StoryAliases::OnSessionEnded(); });  // before the copies go
			Guarded(LEAVE, "WorkshopSync", [&] { WorkshopSync::Reset(); });
			Guarded(LEAVE, "Conversations", [&] { Conversations::Reset(); });
			Guarded(LEAVE, "RadioTogether", [&] { RadioTogether::Reset(); });
			Guarded(LEAVE, "Companions", [&] { Companions::Reset(); });
			Guarded(LEAVE, "SettlementAttacks", [&] { SettlementAttacks::Reset(); });  // our mirrors of the host's attacks end, defused, while the world is still ours to change
			Guarded(LEAVE, "RealTime", [&] { RealTime::OnSessionEnded(); });  // friends in VATS and the group's slow motion are forgotten
			Guarded(LEAVE, "MovedObjects", [&] { MovedObjects::Reset(); });
			Guarded(LEAVE, "Destructibles", [&] { Destructibles::Reset(); });
			Guarded(LEAVE, "KillMoveSync", [&] { KillMoveSync::BeforeSaveOrLoad(); });  // replays let go: no copy stays held in a solo game
			Guarded(LEAVE, "GrabSync", [&] { GrabSync::BeforeSaveOrLoad(false); });  // nor our player, nor a stand-in, in a grab
			Guarded(LEAVE, "TerminalSync", [&] { TerminalSync::Reset(); });
			// Nothing of the session reaches a solo game: no stage still waiting is set, and the story is our own.
			Guarded(LEAVE, "QuestSync", [&] { QuestSync::OnSessionEnded(); });
			Guarded(LEAVE, "StoryShare", [&] { StoryShare::OnSessionEnded(); });
			Guarded(LEAVE, "SettlementGoals", [&] { SettlementGoals::OnSessionEnded(); });  // each settlement goal's percent is our own game's again
			Guarded(LEAVE, "QuestRewards", [&] { QuestRewards::OnSessionEnded(); });
			Guarded(LEAVE, "Story", [&] { Story::SetShared(false); });
			Guarded(LEAVE, "HostRules", [&] { HostRules::Clear(); });  // out of a session, nothing of the host's rules applies
			Guarded(LEAVE, "RollHook", [&] { RollHook::Clear(); });   // and every game rolls its own leveled NPCs again
			Guarded(LEAVE, "ItemRollHook", [&] { ItemRollHook::Clear(); });  // and its own leveled items
			if (echo) {
				RemotePlayers::Add(ECHO_ID, "Echo", DefaultAppearance());
				sentEquipment.reset();
				sentFace.reset();
				saidFactions.reset();
			}
		}

		ClientConnection& ConnectionFor(const std::string& a_address)
		{
			if (SteamTransport::ParseAddress(a_address)) {
				return steamClient;
			}
			return udpClient;
		}

		// Our player asked to leave, or to stop hosting: the shares of the shared containers are handed out first (Storage::Leave,
		// Server::HandOut). Asked again, or past `by`, it happens at once.
		struct Going
		{
			Clock::time_point tellAt;
			Clock::time_point by;
			bool              told = false;
		};
		std::optional<Going> going;

		constexpr auto GOING_WITHIN = std::chrono::seconds(14);        // past the server's own limit and the game's (12 s)
		constexpr auto GOING_TOLD_AFTER = std::chrono::milliseconds(600);  // nothing to hand out: over before a notice would show

		void SwitchServer(std::string a_address);

		void LeaveNow()
		{
			Steam::Leave();
			SwitchServer({});
		}

		void StopHostingNow()
		{
			SwitchServer({});  // our own connection first, so the server's stop doesn't count as a drop
			hostedServer->Stop();
			hostedServer.reset();
			if (steamMode) {
				Steam::StopHosting();
			}
		}

		void GoingFrame(Clock::time_point a_now)
		{
			if (!going) {
				return;
			}
			if (hostedServer ? hostedServer->HandedOut() || !hostedServer->Running() || a_now >= going->by : Storage::MayGo() || a_now >= going->by) {
				if (a_now >= going->by) {
					REX::WARN("Session: the shares of the shared containers were not all handed out in time; the rest waits in the session");
				}
				hostedServer ? StopHostingNow() : LeaveNow();
			} else if (a_now >= going->tellAt && !std::exchange(going->told, true)) {
				Notify(hostedServer ? "session.stopping" : "session.leaving");
			}
		}

		// Leaves the current session (if any) and joins another.
		void SwitchServer(std::string a_address)
		{
			going.reset();
			rejoinAfterPoll = false;
			faultAfterPoll = false;
			losses.NewSession();  // a first loss in the next session is one to join again for
			client->Disconnect();
			client->Poll();
			OnDisconnected();
			blastCasts.Clear();
			Guarded(LEAVE, "WorldSync", [&] { WorldSync::OnSessionLeft(); });    // the last session's loot rule (bPerPlayerLoot) holds no more
			Guarded(LEAVE, "WorkshopSync", [&] { WorkshopSync::OnSessionLeft(); });  // nothing asked of the last session's host is asked again (a link failure alone keeps it)
			Guarded(LEAVE, "StoryShare", [&] { StoryShare::OnServerChanged(); });  // ... nor are the stages only that host's game runs
			Guarded(LEAVE, "QuestSync", [&] { QuestSync::OnServerChanged(); });  // what was kept for the last session isn't the next one's
			Guarded(LEAVE, "Spawns", [&] { Spawns::OnServerChanged(); });     // ... nor is the next session a rejoin of our encounter runs
			worldOut.NewSession();         // ... nor what our world did while the link was down
			keptFor.Left();
			friendBack.Drop();  // its question was about the last session
			friendBackSave.reset();
			Guarded(LEAVE, "QuestRewards", [&] { QuestRewards::OnServerChanged(); });
			Guarded(LEAVE, "Chat", [&] { Chat::Reset(); });
			serverAddress = std::move(a_address);
			client = &ConnectionFor(serverAddress);
			nextConnectAttempt = {};
			refusals.Clear();
			lastFailure = ClientConnection::Failure::kNone;
			failureTold = false;
			joiningTyped = false;
			Guarded(LEAVE, "SessionSteps", [&] { SessionSteps::OnServerChanged(binding, WorldSync::Loot()); });
			hostMods.Reset();  // what we knew of the last host's mods
		}

		// A Steam invite or "Join Game" was accepted.
		void HandleSteamJoin()
		{
			// A friend's invite accepted (or Join Game) while we host: Steam turned it down, and only the log said so.
			if (Steam::TakeRefusedJoin()) {
				Notify("session.hosting_cant_join", { { "key", UiKeyNames::Display(Config::Get().keyMenu) } });
			}
			if (Steam::TakeFailedJoin()) {
				Notify("session.cant_enter");
			}
			const auto target = Steam::TakeJoinTarget();
			if (!target) {
				return;
			}
			if (hostedServer) {
				Notify("session.hosting_cant_join", { { "key", UiKeyNames::Display(Config::Get().keyMenu) } });
				return;
			}
			// bHost waiting for our world: the hosting would take us back from the friend's game.
			if (Config::Get().host) {
				Notify("session.host_waits_for_world", { { "key", UiKeyNames::Display(Config::Get().keyMenu) } });
				return;
			}
			const auto address = SteamTransport::FormatAddress(*target);
			if (address != serverAddress) {
				Notify("session.joining_friend");
				SwitchServer(address);
			}
		}

		// What becomes of one of our world's events while the link is down in a session (LinkOutbox). Our player's pickups
		// and container moves are made in our world at once and seen only once: dropped, the other worlds would keep for
		// good the item our player carries. They are kept for the next welcome into the same session. A pickup and a
		// door's quest stage the server takes once whatever comes again (Server.cpp handlePickup, handleQuestStage): one
		// sent just before a failure our game noticed late goes again. A container move it would number twice: never again.
		// The rest (health, hits, activations, deaths, a door's state, a request for the world) is of the moment, or comes
		// again with the world state that follows the welcome, and our game's own door watcher takes the session's state.
		enum class WorldKeep
		{
			kDrop,
			kKeep,
			kResend,
		};

		WorldKeep KeepOf(const std::vector<std::uint8_t>& a_packet)
		{
			switch (Protocol::PeekType(a_packet).value_or(Protocol::MessageType{})) {
			case Protocol::MessageType::kReportPickup:
			case Protocol::MessageType::kReportQuestStage:
				return WorldKeep::kResend;
			case Protocol::MessageType::kReportContainer:
			case Protocol::MessageType::kReportOthersTook:  // in its place among them, and no more told apart if it came twice
				return WorldKeep::kKeep;
			default:
				return WorldKeep::kDrop;
			}
		}

		// Events from our world go to the server while we're in a session, and never from the opening (see
		// Story::InOpening). Those made while the link is down in a session wait for the next welcome (KeepOf).
		void SendWorldEvents()
		{
			const bool opening = Story::InOpening();
			const auto held = worldOut.Size();  // welcomed, the outbox is empty after every frame: these were kept
			for (auto& packet : WorldSync::TakeOutgoing()) {
				if (opening) {
					continue;
				}
				const auto keep = KeepOf(packet);
				if (welcomed || keep != WorldKeep::kDrop) {
					worldOut.Add(std::move(packet), false, false, keep == WorldKeep::kResend);
				}
			}
			if (opening) {
				return;
			}
			const auto resent = worldOut.Resent();
			auto       out = worldOut.Take(Clock::now(), { welcomed, welcomed || !serverAddress.empty(), true, true });
			if (worldOut.Resent() != resent) {
				REX::INFO("Session: the link failed; {} pickups and stages sent in the {} s before go again after the next welcome", worldOut.Resent() - resent,
					std::chrono::duration_cast<std::chrono::seconds>(decltype(worldOut)::RESEND_WINDOW).count());
			}
			if (!welcomed && held == 0 && worldOut.Size() != 0) {
				REX::INFO("Session: our world's pickups or container moves made while the link is down wait for the next welcome");
			}
			if (welcomed && held != 0) {
				REX::INFO("Session: {} of our world's reports kept while the link was down go now", held);
			}
			for (auto& packet : out) {
				SendOut(std::move(packet), true);
			}
			if (welcomed && worldOut.Size() == 0) {
				WorldSync::AllSent();
			}
		}
	}

	namespace
	{
		// Our save asks the server for its copy of the session (Server::KeepCopy), and the save's record gets the copy's key.
		void KeepBackCopy(std::string_view a_save)
		{
			backWorld.Saving(0);
			if (!hostedServer && !backWorld.Hosted()) {
				return;  // nothing hosted since the load: the save carries the loaded one's key on
			}
			const auto& settings = Config::Get();
			const auto  folder = Identity::DataFolder();
			const auto  none = [](std::string_view a_why) { REX::INFO("Session: this save has no copy of the session, so loading it later won't ask: {}", a_why); };
			if (!settings.saveSession) {
				return none("bSaveSession is off");
			}
			if (!folder) {
				return none("the game's folder was not found");
			}
			if (hostedServer && (!hostedServer->Running() || !welcomed)) {
				return none("our own game is not in the session at the moment");
			}
			auto name = a_save.substr(0, a_save.find('\0'));
			if (const auto slash = name.find_last_of("/\\"); slash != std::string_view::npos) {
				name.remove_prefix(slash + 1);
			}
			if (name.ends_with(".fos")) {
				name.remove_suffix(4);
			}
			Server::CopyRequest request;
			request.folder = *folder;
			request.saves = folder->parent_path() / "Saves";
			request.dev = settings.devChannel;
			request.info.character = CharacterBinding::Character(hostedServer ? binding.Hosted() : CurrentCharacter());
			request.info.key = RandomKey();
			request.info.save = std::string{ name };
			if (!hostedServer) {
				// Played on after hosting stopped: the session stands still on disk, and the next hosting moves it on from this save.
				const auto now = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
				const auto path = *folder / CharacterBinding::FileName(request.info.character, request.dev);
				if (!SessionBack::KeepStopped(*folder, request.dev, request.info, path, WorldSync::Loot().Point().sessionId, now, [&](const std::string& a_save) {
						std::error_code error;
						return std::filesystem::exists(request.saves / (a_save + ".fos"), error);
					})) {
					return none("the kept session is another one, or the copy could not be written");
				}
				backWorld.Saving(request.info.key);
				REX::INFO("Session: a copy of the kept session goes with this save ({:016X})", request.info.key);
				return;
			}
			request.after = ++hostInfoAsked;
			backWorld.Saving(request.info.key);
			hostedServer->KeepCopy(std::move(request));
			SendOut(Protocol::Encode(Protocol::HostInfoRequest{}), true);
		}

		// The question before hosting starts: put up once the UI has settled, answered by its box or by time, then hosting starts.
		void BackFrame(Clock::time_point a_now)
		{
			std::optional<std::pair<std::uint32_t, std::uint32_t>> press;
			{
				std::scoped_lock l{ BackCallback::lock };
				press = std::exchange(BackCallback::pressed, std::nullopt);
			}
			if (press && !backQuestion.Answer(press->first, press->second) && press->second == SessionBack::Question::GO_BACK) {
				Notify("back.late");
			}
			using Step = SessionBack::Question::Step;
			const auto step = backQuestion.Next(a_now, InGame() && Hud::IsSettled() && !OpenMenus::Open(OpenMenus::Menu::kMessageBox) && !UiPanel::Showing());
			if (step == Step::kNone) {
				return;
			}
			if (step == Step::kShow) {
				if (const auto manager = RE::MessageMenuManager::GetSingleton(); manager && (backOffer || backHosted)) {
					auto body = Text::Get("back.ask");
					if (const auto n = backOffer ? backOffer->merged.piecesGone : 0; n != 0) {
						body += "\n\n" + Text::Format("back.ask_pieces", { { "n", n } });
					}
					const auto carry = Text::Get("back.carry_on");
					const auto back = Text::Get("back.go_back");
					manager->Create("F4Multiplayer", body.c_str(), new BackCallback(backQuestion.Serial()), RE::WARNING_TYPES::kDefault, carry.c_str(), back.c_str(), nullptr, nullptr);
					REX::INFO("Session: the question whether to go back with the save is shown");
				}
				return;
			}
			if (std::exchange(backHosted, false)) {
				if (step != Step::kGoBack) {
					REX::INFO("Session: the shared session carries on after the load ({})", step == Step::kTimeUp ? "no answer in time" : "the player's answer");
					if (step == Step::kTimeUp) {
						Notify("back.no_answer");
					}
				} else if (hostedServer && !going && backWorld.LoadedKey() != 0 && SaveReload::Queue(loadedSave)) {
					REX::INFO("Session: going back with the save: it is loaded once more, and hosting starts again with it ({:016X})", backWorld.LoadedKey());
					backAgain.Ask(CharacterBinding::Character(CurrentCharacter()), backWorld.LoadedKey(), a_now);
				} else {
					REX::WARN("Session: the save to go back to can't be loaded again: the shared session carries on");
					Notify("back.hosting");
				}
				return;
			}
			const auto offer = std::exchange(backOffer, std::nullopt);
			if (step == Step::kGoBack && offer) {
				bool done = false;
				try {
					done = SessionBack::GoBack(*offer, [](const std::string& a_line) { REX::INFO("Session: {}", a_line); });
				} catch (const std::exception& e) {
					REX::ERROR("Session: going back with the save: {}", e.what());
				}
				// (Only the last rename failed: StartHosting ends it, now or at a later try, and says so while it can't.)
				const bool owed = !done && SessionBack::Owed(offer->session);
				if (done || owed) {
					backUndone = offer->merged.undone;
				}
				if (!owed) {
					Notify(done ? "back.done" : "back.failed");
				}
			} else {
				REX::INFO("Session: the shared session carries on as it is ({})", step == Step::kTimeUp ? "no answer in time" : "the player's answer");
				if (step == Step::kTimeUp) {
					Notify("back.no_answer");
				}
			}
			backWorld.Hosting();  // asked once for each load
			if (auto error = StartHosting(backRemember); !error.empty()) {
				Hud::Notify(Text::Format("session.notice", { { "text", error } }));  // Frame tries again while hosting is wanted
				lastHostError = std::move(error);
			}
		}

		// Whether a box may come up in front of our player: out of fights, talks and every menu.
		bool PlayerIsCalm()
		{
			using enum OpenMenus::Menu;
			const auto player = RE::PlayerCharacter::GetSingleton();
			return InGame() && Hud::IsSettled() && !UiPanel::Showing() && player && !player->IsDead(false) && !player->IsInCombat() && !Downed::IsDown() &&
			       !OpenMenus::AnyOpen({ kConsole, kDialogue, kFader, kLooks, kPause, kPipboy, kPowerArmorMod, kVats, kWorkshop, kBarter, kBook, kContainer, kCooking, kExamine, kHolotape,
				       kLevelUp, kLockpicking, kMessageBox, kSitWait, kSleepWait, kTerminal, kTerminalHolotape, kCaravan, kVignette, kRobotMod, kMultiplayer });
		}

		// The host went back to before quests of ours failed: the box that offers our own save from before that (WentBack::Offer).
		// Without one, or for anything else undone, a line says what to do.
		void FriendBackFrame(Clock::time_point a_now)
		{
			std::optional<std::pair<std::uint32_t, std::uint32_t>> press;
			{
				std::scoped_lock l{ FriendBackCallback::lock };
				press = std::exchange(FriendBackCallback::pressed, std::nullopt);
			}
			if (press && friendBack.Shown() && press->first == friendBack.Serial()) {
				const auto save = std::exchange(friendBackSave, std::nullopt);
				if (!friendBack.Answer(press->first, press->second)) {
					REX::INFO("Session: our player keeps playing with the failed quests");
				} else if (save && SaveHistory::File(save->name) == save && SaveReload::Queue(save->name)) {
					REX::INFO("Session: our player's save from before the failed quests is loaded");
				} else {
					REX::WARN("Session: our player's save from before the failed quests is gone");
					Notify("back.friend_load");
				}
			}
			if (!welcomed || hostedServer) {
				return;
			}
			if (auto undone = QuestSync::TakeUndoneFailures()) {
				if (undone->empty()) {
					Notify("back.friend_load");
				} else {
					for (const auto& failed : *undone) {
						REX::INFO("Session: quest {:08X} failed here by its stage {}, and the session went back to before that", failed.quest, failed.stage);
					}
					friendBack.Ask(std::move(*undone));
				}
			}
			if (!friendBack.Open() || friendBack.Shown() || !friendBack.Show(a_now, PlayerIsCalm())) {
				return;
			}
			// The quests the player knows by name, each once.
			std::vector<std::uint32_t> named;
			std::string                first;
			for (const auto& failed : friendBack.All()) {
				const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(failed.quest);
				const auto name = quest ? quest->GetFullName() : nullptr;
				if (name && *name && std::ranges::find(named, failed.quest) == named.end()) {
					if (named.empty()) {
						first = name;
					}
					named.push_back(failed.quest);
				}
			}
			friendBackSave = WentBack::Before(SaveHistory::Files(), loadedFile, loadedAt, friendBack.All().front().at);
			const auto manager = RE::MessageMenuManager::GetSingleton();
			if (named.empty() || !friendBackSave || !manager) {
				REX::INFO("Session: no box about the failed quests: {}", friendBackSave ? "none has a name" : "no save of ours is from before them");
				friendBack.Drop();
				friendBackSave.reset();
				Notify("back.friend_load");
				return;
			}
			// (No clock_cast: it needs Windows' time zone data.)
			const auto  written = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now() - std::chrono::duration_cast<std::chrono::seconds>(WentBack::Time::clock::now() - friendBackSave->at));
			std::tm     local{};
			std::string when;
			if (localtime_s(&local, &written) == 0) {
				when = std::format("{:04}-{:02}-{:02} {:02}:{:02}", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min);
			}
			auto body = Text::Format("back.friend_ask", { { "quest", first }, { "time", when } });
			if (named.size() > 1) {
				body += "\n\n" + Text::Format("back.friend_ask_more", { { "n", named.size() - 1 } });
			}
			const auto keep = Text::Get("back.friend_keep");
			const auto load = Text::Get("back.friend_go");
			manager->Create("F4Multiplayer", body.c_str(), new FriendBackCallback(friendBack.Serial()), RE::WARNING_TYPES::kDefault, keep.c_str(), load.c_str(), nullptr, nullptr);
			REX::INFO("Session: our player is asked whether to load their save of {} from before {} quest(s) failed", when, named.size());
		}

		// The same for more quests. A yes is written to the settings; either answer is, so it is asked once ever.
		void QuestsFrame(Clock::time_point a_now)
		{
			std::optional<std::pair<std::uint32_t, std::uint32_t>> press;
			{
				std::scoped_lock l{ QuestsCallback::lock };
				press = std::exchange(QuestsCallback::pressed, std::nullopt);
			}
			if (press) {
				static_cast<void>(questsQuestion.Answer(press->first, press->second));  // (too late: the switch is in the menu)
			}
			using Step = SessionBack::Question::Step;
			const auto step = questsQuestion.Next(a_now, InGame() && Hud::IsSettled() && !OpenMenus::Open(OpenMenus::Menu::kMessageBox) && !UiPanel::Showing());
			if (step == Step::kNone) {
				return;
			}
			if (step == Step::kShow) {
				if (const auto manager = RE::MessageMenuManager::GetSingleton()) {
					const auto body = Text::Get("quests.ask");
					const auto yes = Text::Get("quests.ask_yes");
					const auto no = Text::Get("quests.ask_no");
					manager->Create("F4Multiplayer", body.c_str(), new QuestsCallback(questsQuestion.Serial()), RE::WARNING_TYPES::kDefault, yes.c_str(), no.c_str(), nullptr, nullptr);
					REX::INFO("Session: the question whether to share more quests is shown");
				}
				return;
			}
			if (step == Step::kTimeUp) {
				questsLeft = true;
				REX::INFO("Session: no answer in time about more quests; hosting with sQuests = story, asked again after the next launch");
			} else {
				const bool yes = step == Step::kCarryOn;  // the first button's
				REX::INFO("Session: more quests: the host says {}", yes ? "yes" : "no");
				if (yes) {
					Config::Mutable().safeQuests = true;
					Config::Write("sQuests", "safe");
				}
				Config::Mutable().moreQuestsAsked = true;
				Config::Write("bMoreQuestsAsked", "true");
			}
			if (auto error = StartHosting(questsRemember); !error.empty()) {
				Hud::Notify(Text::Format("session.notice", { { "text", error } }));  // Frame tries again while hosting is wanted
				lastHostError = std::move(error);
			}
		}
	}

	void Initialize()
	{
		contentHash = ComputeContentHash();
		WorldSync::Install();
		DeathDrops::Install();
		WorkshopSync::Install();
		WeaponFire::Install();
		QuestRewards::Install();
		REX::INFO("Session: load order hash {:08X}", contentHash);

		const auto& settings = Config::Get();
		const bool  wantSteam = settings.transport == "steam" || settings.transport == "auto";
		steamMode = wantSteam && Steam::Available();
		if (settings.transport == "steam" && !steamMode) {
			Notify("session.no_steam");
		}
		REX::INFO("Session: transport '{}' -> {}", settings.transport, steamMode ? "steam" : "udp");
		if (wantSteam && !steamMode) {
			// Decided once, here: the line a "my invites and Join Game do nothing" report needs first.
			REX::WARN("Session: Steam is not available to the mod: {}. Steam invites, Join Game and Steam's relays are off this run{}", Steam::Unavailable(),
				settings.transport == "auto" ? " (only direct UDP, sTransport = enet, can work)" : "");
		}

		// Before anything reads bHost: a last launch that closed while hosting started turns it off (HostStart.h).
		CheckLastHostStart();
		// With bHost, hosting starts once our own world is there (see Frame), and StartHosting points us at it.
		serverAddress = settings.host ? std::string{} : settings.serverAddress;
		client = &ConnectionFor(serverAddress);
	}

	std::string StartHosting(bool a_remember)
	{
		if (hostedServer && going) {
			StopHostingNow();  // stopping still, and to be hosted again: the stop is finished first
		}
		if (hostedServer) {
			return {};
		}
		// Never at the main menu (the multiplayer menu is open there): no character is loaded, so the server would open the
		// wrong one's session, and a friend could arrive before our own game, and the first arrival decides the session.
		if (!InGame()) {
			REX::INFO("Session: can't host: {}", Text::GetEnglish("host.err_main_menu"));
			return Text::Get("host.err_main_menu");
		}
		// The opening's world isn't the session's: nothing is shared from it (see Story::InOpening).
		if (Story::InOpening()) {
			// A new character with no name yet still has the last character's ID: hosting would open that one's session.
			const auto key = Story::Why() == Story::Opening::kUnnamed ? "host.err_opening_unnamed" : "host.err_opening";
			REX::INFO("Session: can't host: {}", Text::GetEnglish(key));
			return Text::Get(key);
		}
		const auto& settings = Config::Get();
		// An allow list with no entry that can be read would let in nobody: said plainly, rather than as a port that failed
		// (the server would refuse it the same way, and its log line says which entries are wrong).
		if (!AddressAllowList::Parse(settings.allowedAddresses).Usable()) {
			REX::INFO("Session: can't host: {}", Text::GetEnglish("host.err_allowed"));
			return Text::Get("host.err_allowed");
		}
		// A save of this character with the session moved on since it was made: the player says first which it is to be, and
		// nothing is shared before that.
		if (backQuestion.Open() || questsQuestion.Open()) {
			return {};
		}
		const auto notAsked = [](std::string a_why) {
			if (a_why != backSilent) {  // (a port that can't be had is tried every few seconds)
				REX::INFO("Session: not asking whether to go back with the save, the shared session carries on: {}", a_why);
				backSilent = std::move(a_why);
			}
		};
		if (!settings.saveSession) {
			notAsked("bSaveSession is off");
		}
		if (const auto folder = Identity::DataFolder(); folder && settings.saveSession) {
			const auto path = *folder / CharacterBinding::FileName(CurrentCharacter(), settings.devChannel);
			if (!SessionBack::Finish(path)) {
				REX::WARN("Session: can't host yet: the session that went back with a save can't take its place in {}", path.filename().string());
				return Text::Get("host.err_back");
			}
			std::string why;
			try {
				backOffer = SessionBack::Look(*folder, settings.devChannel, CharacterBinding::Character(CurrentCharacter()), backWorld.ToAsk(), path, OurIdentity(), RandomKey, why);
			} catch (const std::filesystem::filesystem_error& e) {
				backOffer.reset();
				why = std::format("the copies could not be read (file error {})", e.code().value());  // (what() has the path)
			} catch (const std::exception&) {
				backOffer.reset();
				why = "the copies could not be read";
			}
			if (!backOffer) {
				notAsked(backWorld.Hosted() ? "this world was hosted or asked about already since its load, or loaded in the middle of hosting" : why);
			}
			if (backOffer) {
				REX::INFO("Session: this save's shared session ({:016X}) is behind the kept one; asking which to host ({} quest stages, {} of our container moves, {} stacks to friends, {} pieces)", backOffer->info.key,
					backOffer->merged.undone.size(), backOffer->merged.reversed, backOffer->merged.returned, backOffer->merged.piecesGone);
				backRemember = a_remember;
				backQuestion.Ask(Clock::now());
				if (backAgain.TakeYes(backOffer->info.key)) {
					static_cast<void>(backQuestion.Answer(backQuestion.Serial(), SessionBack::Question::GO_BACK));  // said before this load
				}
				return {};
			}
		}
		// The session's rules are set as it starts, so this is asked before.
		if (HostRules::AsksForMoreQuests(settings) && !questsLeft) {
			REX::INFO("Session: sQuests = story from an older settings file; asking once whether to share more quests");
			questsRemember = a_remember;
			questsQuestion.Ask(Clock::now());
			return {};
		}
		// From here a crash is a crash while hosting starts: the marker says so to the next launch until our game is in.
		DoHostSteps(hostStart.Starting(a_remember));
		hostedServer = std::make_unique<Server>([](std::string_view a_line) {
			REX::INFO("{}", a_line);
		});
		Server::Options options;
		options.port = settings.port;
		options.maxPlayers = settings.maxPlayers;
		options.seats = HOST_SEATS;
		options.password = settings.password;
		options.allowedAddresses = settings.allowedAddresses;
		options.approveJoins = true;  // a joiner by address waits for our word; Steam friends are not asked about
		// With Steam, friends never connect over UDP, so only our own game may (no firewall prompt).
		options.udpLoopbackOnly = steamMode;
		options.hostIdentity = OurIdentity();  // our Hello says this: the server knows our connection as the host's
		options.friendlyFire = settings.friendlyFire;
		options.sharedStory = settings.sharedStory;
		options.rules = HostRules::FromSettings(settings);
		options.storagePile = true;  // our game knows the one pile (Storage); there is one only while shared storage is on
		options.sharedRadio = settings.sharedRadio;
		options.groupVatsSpeed = TimeScaleBook::GroupSpeed(settings.groupVatsSlowdown, settings.groupVatsSpeed);
		options.ignoredPlugins = settings.ignoredPlugins;
		const auto character = CurrentCharacter();
		binding.OnHostingStarted(character);
		options.saveSession = settings.saveSession;
		options.undoneStages = backUndone;
		if (const auto folder = Identity::DataFolder()) {
			if (!settings.saveSession) {
				// Where it goes if the host turns it on as the session runs: until then nothing there is read or taken over.
				options.sessionFile = (*folder / CharacterBinding::FileName(character, settings.devChannel)).string();
			} else {
				// This character's own session (the old shared file is taken over if the loaded save played in it). Told
				// once per character, not at every start (a port that can't be had is tried every few seconds).
				const auto path = CharacterBinding::PrepareFile(*folder, character, settings.devChannel, WorldSync::Loot().Point().sessionId,
					[character](std::string_view a_key, const std::string& a_logged) {
						REX::INFO("Session: {}", a_logged);
						if (legacyTold.insert(character).second) {
							Hud::Notify(Text::Get(a_key));
						}
					});
				options.sessionFile = path.string();
				REX::INFO("Session: hosting character {:016X}; its session is kept in {}", character, path.filename().string());
			}
		}
		// The host's bans, beside the sessions: one list for every character this PC hosts (the rig's own, apart).
		if (const auto folder = Identity::DataFolder()) {
			options.banFile = (*folder / (settings.devChannel ? "F4Multiplayer.dev.bans" : "F4Multiplayer.bans")).string();
		}
		std::vector<std::unique_ptr<ServerTransport>> extra;
		if (steamMode) {
			extra.push_back(std::make_unique<SteamServerTransport>(options.Seats() + 2));
		}
		if (!hostedServer->Start(options, std::move(extra))) {
			hostedServer.reset();
			DoHostSteps(hostStart.Ended(a_remember));  // no crash: the next launch needn't hear of it
			REX::INFO("Session: can't host: {}", Text::FormatEnglish("host.err_port", { { "port", settings.port } }));
			return Text::Format("host.err_port", { { "port", settings.port } });
		}
		backWorld.Hosting();
		backAsk.Hosting();
		backUndone.clear();
		if (steamMode) {
			Steam::StartHosting(options.Seats(), settings.forceSteamRelay);
		}
		// bDirectJoin: the port opens on this PC's addresses too (a failure leaves Steam hosting as it was, and says so).
		if (steamMode && settings.directJoin) {
			if (const auto error = hostedServer->SetDirect(true, LocalAddress::All()); !error.empty()) {
				REX::WARN("Session: joins by address could not be opened: {}", error);
				Notify("session.direct_failed");
			} else if (settings.password.empty()) {
				REX::WARN("Session: joins by address are open without a password");
			}
		}
		// Connect to our own server, leaving whatever we were joining (started from the menu mid-game).
		// Steam's StartHosting has left any lobby we were in.
		const auto own = std::format("127.0.0.1:{}", settings.port);
		if (serverAddress != own) {
			SwitchServer(own);
		}
		// Shared storage from here on is as the file says: an older file's is written on, and its host told, this once.
		if (!settings.sharedStorageChosen) {
			auto& mine = Config::Mutable();
			if (mine.sharedStorageTurnedOn) {
				Config::Write("bSharedStorage", "true");
				Notify("session.storage_on");
				REX::INFO("Session: shared storage was turned on for a settings file from before it was the default");
			}
			mine.sharedStorageTurnedOn = false;
			mine.sharedStorageChosen = true;
			Config::Write("bSharedStorageChosen", "true");
		}
		// Crawling while down the same way (Config::SettleCrawl), on by now if it was not chosen.
		if (!settings.downedCrawlChosen) {
			Config::Mutable().downedCrawlChosen = true;
			Config::Write("bDownedCrawl", "true");
			Config::Write("bDownedCrawlChosen", "true");
		}
		return {};
	}

	void StopHosting(bool a_byPlayer)
	{
		// The start is over without a crash; by the player, a menu Host not yet remembered is not remembered now.
		DoHostSteps(hostStart.Ended(a_byPlayer));
		DropBackQuestion();
		if (!hostedServer) {
			return;
		}
		if (a_byPlayer && !going && hostedServer->Running()) {
			const auto now = Clock::now();
			going = Going{ now + GOING_TOLD_AFTER, now + GOING_WITHIN };
			hostedServer->HandOut();
			return;
		}
		StopHostingNow();
	}

	std::string SetDirectJoin(bool a_on)
	{
		if (!steamMode) {
			return {};  // without Steam the port is open already
		}
		auto& settings = Config::Mutable();
		if (hostedServer && hostedServer->Running() && hostedServer->DirectOpen() != a_on) {
			if (auto error = hostedServer->SetDirect(a_on, a_on ? LocalAddress::All() : std::vector<std::string>{}); !error.empty()) {
				REX::WARN("Session: joins by address: {}", error);
				return error;
			}
			if (a_on && settings.password.empty()) {
				REX::WARN("Session: joins by address are open without a password");
			}
		}
		settings.directJoin = a_on;
		Config::Write("bDirectJoin", a_on ? "true" : "false");
		return {};
	}

	void SetAllowedAddresses(std::string a_text)
	{
		auto& settings = Config::Mutable();
		settings.allowedAddresses = a_text;
		Config::Write("sAllowedAddresses", a_text);  // the log says only whether there is a list (Config::ShownValue)
		if (hostedServer && hostedServer->Running()) {
			hostedServer->SetAllowedAddresses(std::move(a_text));
		}
	}

	std::string DevSetRule(std::string a_rule, bool a_on)
	{
		if (!hostedServer || !hostedServer->Running()) {
			return "not hosting: only the host's game sets the session's rules";
		}
		hostedServer->DevRule(std::move(a_rule), a_on);
		return {};
	}

	void Leave()
	{
		if (hostedServer) {
			return;  // the host leaves by stopping
		}
		if (welcomed && !going && !Storage::Leave()) {
			const auto now = Clock::now();
			going = Going{ now + GOING_TOLD_AFTER, now + GOING_WITHIN };
			return;
		}
		LeaveNow();
	}

	bool NamesForm(std::uint32_t a_id)
	{
		return forms.Identity() || forms.ToSession(a_id).has_value();
	}

	bool DropConnection()
	{
		if (hostedServer || client->GetStatus() != ClientConnection::Status::kConnected) {
			return false;
		}
		client->Disconnect();
		client->Poll();
		OnDisconnected();
		nextConnectAttempt = {};
		return true;
	}

	std::uint32_t LocalId() { return localId; }

	std::optional<Protocol::HostInfo> HostControls()
	{
		return hostedServer ? hostInfo : std::nullopt;
	}

	std::uint32_t HostControlsSerial()
	{
		return hostInfoSerial;
	}

	bool SendHostCommand(const Protocol::HostCommand& a_command)
	{
		if (!hostedServer || !welcomed) {
			return false;
		}
		SendOut(Protocol::Encode(a_command), true);
		return true;
	}

	bool SendRules()
	{
		return SendHostCommand({ .action = Protocol::HostAction::kSetRules, .rules = HostRules::LiveFrom(Config::Get()) });
	}

	bool SendBuilders(std::vector<Protocol::SetBuilders::Change> a_changes)
	{
		if (!hostedServer || !welcomed) {
			return false;
		}
		SendOut(Protocol::Encode(Protocol::SetBuilders{ static_cast<Protocol::BuildRule>(Config::Get().whoBuilds), std::move(a_changes) }), true);
		return true;
	}

	bool IsChosenBuilder(std::uint32_t a_player)
	{
		const auto it = buildersHere.find(a_player);
		return it != buildersHere.end() && it->second;
	}

	std::uint32_t BuildersSerial()
	{
		return buildersSerial;
	}

	void AskHostControls()
	{
		if (hostedServer && welcomed) {
			++hostInfoAsked;
			SendOut(Protocol::Encode(Protocol::HostInfoRequest{}), true);
		}
	}

	std::string DescribeHostControls()
	{
		if (!hostedServer) {
			return "hostctl: not hosting";
		}
		if (!hostInfo) {
			return std::format("hostctl: hosting, no state from the server yet (welcomed={})", welcomed);
		}
		std::string bans;
		for (const auto& ban : hostInfo->list) {
			bans += (bans.empty() ? "" : ",") + ban.alias;  // aliases only: the dev channel's reply may be pasted anywhere
		}
		return std::format("hostctl: locked={} password={} bans={} [{}] result={} action={} serial={}", hostInfo->locked, hostInfo->password, hostInfo->bans, bans,
			static_cast<int>(hostInfo->result), static_cast<int>(hostInfo->action), hostInfoSerial);
	}

	Status GetStatus()
	{
		Status status;
		switch (client->GetStatus()) {
		case ClientConnection::Status::kConnecting:
			status.link = Status::Link::kConnecting;
			break;
		case ClientConnection::Status::kConnected:
			status.link = welcomed ? Status::Link::kJoined : Status::Link::kConnected;
			break;
		default:
			// Disconnected with an address set: Frame retries it (every 5 s, or a minute after a reject).
			status.link = serverAddress.empty() ? Status::Link::kNone : Status::Link::kConnecting;
			break;
		}
		status.hosting = hostedServer && hostedServer->Running();
		status.steam = steamMode;
		status.direct = status.hosting && (!steamMode || hostedServer->DirectOpen());
		status.address = serverAddress;
		if (status.link == Status::Link::kConnecting && refusals.Last().empty()) {
			status.failure = lastFailure == ClientConnection::Failure::kResolve ? Status::Failure::kBadName :
			                 lastFailure == ClientConnection::Failure::kNoAnswer ? Status::Failure::kNoAnswer : Status::Failure::kNone;
		}
		status.rejectReason = refusals.Last();
		status.retrySoon = refusals.RetrySoon();
		status.inWorld = InGame();
		status.hostWaiting = !hostedServer && Config::Get().host;
		status.localId = welcomed ? localId : 0;
		status.hostId = welcomed ? hostId : 0;
		status.heardAt = heardAt;
		return status;
	}

	namespace
	{
		// A frame's work, part by part, in the order they run (FRAME_PARTS below, which says each part's name).

		// One message, under a guard of its own: one that throws doesn't take the frame's others with it.
		void ReceiveGuarded(std::span<const std::uint8_t> a_data)
		{
			const auto type = Protocol::PeekType(a_data);
			auto&      watch = messageFailures[type.value_or(Protocol::MessageType{})];
			bool       failed = false;
			PartGuard::Run(
				watch, Clock::now(),
				[&] {
					failed = true;
					Receive(a_data);
					failed = false;
				},
				[&](std::string_view a_what, std::uint32_t a_failures) {
					REX::ERROR("Session: a message of type {} could not be taken in ({} so far): {}", type ? static_cast<int>(*type) : -1, a_failures, a_what);
				});
			if (!failed || !type || hostedServer) {
				return;  // (our own server shares this game's world: joining it again would bring nothing new)
			}
			if (rejoinAfterPoll) {
				return;  // several of one poll: one joining again has them all
			}
			switch (losses.Lost(PartGuard::LossOf(*type), Clock::now())) {
			case PartGuard::Remedy::kJoinAgain:
				rejoinAfterPoll = true;
				break;
			case PartGuard::Remedy::kLeave:
				faultAfterPoll = true;
				break;
			case PartGuard::Remedy::kNone:
				break;
			}
		}

		void DoStory(Clock::time_point now)
		{
			WeaponFire::Install();  // no-op once hooked; the player may not exist at startup
			// First: the rest of the session checks it. A new character with no name yet is held wherever it is, but on the dev
			// channel: the rig's coc character never gets a name, and its files are its own.
			Story::Frame(!Config::Get().devChannel && InGame() && binding.Unnamed(CurrentCharacter()));
			if (Story::InVaultStart()) {
				binding.OnVaultOpening();  // a Vault 111 start is held as it always was, and no longer (not a walk into the vault)
			}
			if (Story::Why() != Story::Opening::kUnnamed || Story::InVaultPlaces()) {
				unnamedSince.reset();  // nor in the vault's places: a vanilla start is unnamed there until the Vault-Tec form
			} else if (!unnamedSince) {
				unnamedSince = now;
			} else if (now - *unnamedSince >= UNNAMED_NOTICE_AFTER && (Config::Get().host || !serverAddress.empty()) && !std::exchange(unnamedTold, true)) {
				Notify("session.unnamed_waits");  // a start that never asks for a name: the session would wait for good
			}
		}

		void DoSteam(Clock::time_point)
		{
			if (steamMode) {
				Steam::Frame();
				HandleSteamJoin();
			}
		}

		void DoPackets(Clock::time_point)
		{
			// Our hits on copies the engine has told us of are booked before any packet of this frame is heard: a runner's
			// health report heard first would heal a shot back whose event was not booked yet (CopyHealth::Book::Heard).
			CopyWatch::TakeHits();

			// Events first: reconnecting must not happen before a disconnect has been handled.
			for (auto& event : client->Poll()) {
				if (leaveAfterPoll || unprovenAfterPoll) {
					break;  // nothing more of this connection is taken
				}
				switch (event.type) {
				case ClientConnection::Event::Type::kConnected:
					{
						lastFailure = ClientConnection::Failure::kNone;
						joiner.Reset();
						const auto& settings = Config::Get();
						Protocol::Hello hello;
						hello.contentHash = contentHash;
						hello.name = PlayerName();
						sentName = hello.name;
						BugReport::Note(sentName, BugReport::Name::kOwn);  // the name the others see us by (a character's, or the ini's): out of the bug report
						// The password never travels as typed: it answers the server's challenge (kChallenge), so a server we join
						// never reads it. Our own server (in this game, over this machine's loopback) is shown its host token for
						// this run instead, which makes us the host there and needs no password; read each time, so a server
						// started again has its new one.
						if (hostedServer) {
							const auto token = hostedServer->HostToken();
							hello.proof.assign(token.begin(), token.end());
						}
						hello.appearance = settings.myAppearance ? settings.myAppearance : DefaultAppearance();
						hello.world = SessionSteps::OnHello(binding, WorldSync::Loot(), CurrentCharacter());
						hello.identity = OurIdentity();
						hello.plugins = plugins;
						// Only a game the mod is not built for says its version (Protocol::Hello::gameVersion).
						if (const auto game = Startup::GetGameVersion(); game != StartupCheck::GAME) {
							hello.gameVersion = StartupCheck::Name(game);
						}
						sentHello = hello;
						SendOut(Protocol::Encode(hello), true);
						REX::INFO("[tla] g hello");  // the TLA+ check of a run (Drops.cpp, specs/tla/README.md)
						hostMods.OnConnected();
					}
					break;
				case ClientConnection::Event::Type::kDisconnected:
					{
						const bool wasWelcomed = welcomed;
						OnDisconnected();
						lastFailure = event.failure;
						// The host's allowed addresses keep ours out: said like a refusal (the menu shows it too), and tried again in
						// a minute rather than every few seconds.
						if (lastFailure == ClientConnection::Failure::kNotAllowed && !hostedServer) {
							const auto answer = refusals.OnReject(AddressAllowList::REFUSAL);
							if (answer.notify) {
								Say(Text::Format("session.notice", { { "text", Text::Reject(AddressAllowList::REFUSAL) } }),
									Text::FormatEnglish("session.notice", { { "text", Text::Reject(AddressAllowList::REFUSAL, Text::OwnVersion(), true) } }));
							}
							nextConnectAttempt = Clock::now() + answer.retryIn;
						}
						if (lastFailure == ClientConnection::Failure::kBehind) {
							Notify("session.too_slow");  // and it joins again by itself
						}
						// A friend who typed a wrong address is told once; the game goes on trying every few seconds.
						const bool nothingCame = lastFailure == ClientConnection::Failure::kResolve || lastFailure == ClientConnection::Failure::kNoAnswer;
						if (!wasWelcomed && nothingCame && !failureTold && !hostedServer && !serverAddress.empty() && !SteamTransport::ParseAddress(serverAddress)) {
							failureTold = true;
							std::string_view host;
							std::uint16_t    port = Config::Get().port;
							static_cast<void>(UiAddressEntry::Split(serverAddress, host, port, Config::Get().port));
							Notify(lastFailure == ClientConnection::Failure::kResolve ? "session.bad_name" : "session.no_answer", { { "port", port } });
						}
					}
					break;
				case ClientConnection::Event::Type::kPacket:
					lastHeard = std::chrono::steady_clock::now();
					Spawns::Heard(*lastHeard);
					ReceiveGuarded(event.data);
					break;
				}
			}
		}

		void DoLeaving(Clock::time_point now)
		{
			if (std::exchange(leaveAfterPoll, false)) {
				LeaveNow();
				Notify("session.host_other_session");
			}
			if (std::exchange(removedAfterPoll, false)) {
				REX::INFO("Session: the host removed us or refused us for a ban; not reconnecting");
				LeaveNow();
			}
			if (std::exchange(unprovenAfterPoll, false)) {
				// Someone who doesn't have the password answers at that address (or the host changed it): not joined, not retried.
				REX::WARN("Session: the server did not prove it has the session's password; left, not reconnecting");
				if (!joiner.WasAsked()) {
					joinPassword.NotAsked(serverAddress);  // the host may have taken the password off: joining again is the player's choice
				}
				LeaveNow();
				Notify("session.server_unproven");
			}
			if (std::exchange(faultAfterPoll, false)) {
				rejoinAfterPoll = false;
				REX::ERROR("Session: joining again did not help; leaving the session");
				LeaveNow();
				Notify("session.fault_left");
			}
			// (False when the link is down already: its end was one of the poll's events, and the game joins again by itself.)
			if (std::exchange(rejoinAfterPoll, false) && DropConnection()) {
				REX::WARN("Session: joining again, for the session's whole world");
			}
			if (hostedServer && !hostedServer->Running() && !going) {
				REX::ERROR("Session: our server stopped by itself; hosting stops");
				Config::Mutable().host = false;  // for this run only, as in EndForPart
				StopHostingNow();
				Notify("session.fault_stopped");
			}
			GoingFrame(now);
		}

		void DoHosting(Clock::time_point now)
		{
			BackFrame(now);
			QuestsFrame(now);
			FriendBackFrame(now);
			if (hostedServer) {
				if (const auto answer = hostedServer->TakeBackAnswer(); answer && backAsk.OnAnswer(*answer)) {
					REX::INFO("Session: asking whether the shared session goes back with the save loaded while hosting{}", answer->quests ? " (quests would)" : "");
					backHosted = true;
					backQuestion.Ask(now);
				}
			}
			if (backAgain.Waiting() && OpenMenus::Open(OpenMenus::Menu::kMessageBox)) {
				backAgain.OnBoxOpen(now);
			}
			if (backAgain.Late(now)) {
				REX::WARN("Session: the save to go back to was not loaded in time: the shared session carries on");
				Notify("back.hosting");
			}
			if (startAgain && InGame()) {
				startAgain = false;
				if (auto error = StartHosting(); !error.empty()) {
					Hud::Notify(Text::Format("session.notice", { { "text", error } }));
					lastHostError = std::move(error);
				}
			}
			// Once a second, hosting follows the character that is loaded (CharacterBinding::Tracker::Check). Steam's lobby
			// and rich presence come with the server, so friends can't even try before our own game is in.
			if (now >= nextCharacterCheck) {
				nextCharacterCheck = now + CHARACTER_CHECK_INTERVAL;
				// Our name, once a second while in the session: a joiner who connected before naming a new character
				// in the opening said hello under the Steam name, and sends the character's once it is there. Only in
				// the world: at the main menu or between saves the character's name may be missing, and the others
				// would see us renamed to the Steam name and back.
				if (welcomed && InGame()) {
					if (auto name = PlayerName(); name != sentName) {
						sentName = std::move(name);
						BugReport::Note(sentName, BugReport::Name::kOwn);
						REX::INFO("Session: our name changed; telling the others");
						SendOut(Protocol::Encode(Protocol::Rename{ 0, sentName }, Protocol::MessageType::kRename), true);
					}
				}
				const auto unnamed = binding.UnnamedId();
				const auto step = binding.Check(LinkNow(), { CurrentCharacter(), InGame(), Story::InOpening() });
				if (unnamed && !binding.UnnamedId()) {
					REX::INFO("Session: the new character is named: {:016X} -> {:016X} (in the opening: {})", *unnamed, CurrentCharacter(), Story::Why() == Story::Opening::kVault);
				}
				if (InGame() && !binding.UnnamedId()) {
					Storage::PlayedAs(static_cast<std::uint32_t>(CharacterBinding::Character(CurrentCharacter())));  // before its name the ID is the last character's
				}
				switch (step) {
				case CharacterBinding::Step::kStopHosting:
					StopHosting(false);
					Notify("session.character_changed_host");
					break;
				case CharacterBinding::Step::kStartHosting:
					if (now >= nextHostAttempt) {
						nextHostAttempt = now + RECONNECT_DELAY;
						auto error = StartHosting();
						if (!error.empty() && error != lastHostError) {
							Hud::Notify(Text::Format("session.notice", { { "text", error } }));  // StartHosting logged the English
						}
						lastHostError = std::move(error);
					}
					break;
				default:
					break;
				}
			}

			if (!serverAddress.empty() && client->GetStatus() == ClientConnection::Status::kDisconnected && now >= nextConnectAttempt && InGame()) {
				nextConnectAttempt = now + RECONNECT_DELAY;
				CallGuardSetup::LookForHooks("connecting");  // a hook put on the network functions since the last look
				if (const auto host = SteamTransport::ParseAddress(serverAddress); host != 0 && !Steam::Reach(host, Config::Get().forceSteamRelay)) {
					Leave();
					Notify("session.no_relay");
				} else {
					client->Connect(serverAddress, Config::Get().port);
				}
			}
		}

		void DoOurState(Clock::time_point now)
		{
			if ((welcomed || echo) && now >= nextSend) {
				// On schedule rather than "a full interval after this frame": at 60 fps that would
				// often wait an extra frame and send at 20 Hz.
				nextSend += SEND_INTERVAL;
				if (nextSend <= now) {
					nextSend = now + SEND_INTERVAL;  // fell behind (a hitch or the first send)
				}
				if (auto state = SampleLocalState(now)) {
					if (welcomed) {
						// The vehicle our player drives goes in the same state, so friends never draw the two apart; which one, in a word of its own.
						if (const auto player = RE::PlayerCharacter::GetSingleton()) {
							const auto said = VehicleModels::Say(*player, { state->x, state->y, state->z });
							state->vehicle = said.state;
							if (state->vehicle) {
								state->ride.reset();
							}
							if (!state->IsFinite()) {
								state->vehicle.reset();
							}
							if (said.word) {
								SendOut(Protocol::Encode(*said.word), true);
							}
						}
						SendOut(Protocol::Encode(*state), false);
					}
					if (echo) {
						state->x += echoOffsetX;
						state->y += echoOffsetY;
						RemotePlayers::PushState(ECHO_ID, *state);
					}
				}
			}
		}

		void DoWeapons(Clock::time_point)
		{
			// Shots: ours and those of NPCs we run. Unreliable: a late shot is worse than a lost one. Each
			// carries the shooter's gun sound, which others' copies of the gun can't pick (no mods), and for the same reason
			// what the gun fires (the gun's record at the send, read once for all its shots; a gunshot of ours only: a swing
			// fires nothing); ours say where we aimed as each left too (one entry a shot: ShotAim::Sent, none for a swing).
			const auto shots = WeaponFire::TakeShots();
			if (!shots.aims.empty()) {
				CopyWatch::OurShots();  // a drop on a copy it points at, with no hit event, is the shot's (CopyHealth::SHOT_REACH)
			}
			const auto npcShots = WeaponFire::TakeNpcShots();
			if (rulesSayAt && Clock::now() >= *rulesSayAt) {
				rulesSayAt.reset();
				if (const auto notice = HostRules::ChangeNotice(rulesBefore, HostRules::Get()); HostRules::InSession() && !notice.empty()) {
					Hud::Notify(notice);
				}
			}
			const auto killMoves = KillMoveSync::TakeReports();  // taken out of a session too, so none waits for one
			const auto grabs = GrabSync::TakeReports(localId);
			const auto vitals = CreatureKills::TakeVitals();
			const auto sound = shots.aims.empty() ? 0 : WeaponFire::ShotSound(RE::PlayerCharacter::GetSingleton());
			const auto projectile = shots.fires == 0 ? 0 : WeaponFire::ShotProjectile(RE::PlayerCharacter::GetSingleton());
			if (welcomed) {
				for (const auto& move : killMoves) {
					SendOut(Protocol::Encode(move, Protocol::MessageType::kReportKillMove), true);
				}
				for (const auto& grab : grabs) {
					SendOut(Protocol::Encode(grab, Protocol::MessageType::kReportPlayerGrab), true);
				}
				if (vitals) {
					SendOut(Protocol::Encode(*vitals, Protocol::MessageType::kReportVitals), true);
				}
				for (std::size_t i = 0; i < shots.aims.size(); ++i) {
					const auto& aim = shots.aims[i];
					SendOut(Protocol::Encode(Protocol::Shot{ 0, 0, Protocol::ShotAction::kShot, sound, aim.heading, aim.pitch, ShotAim::ProjectileOf(i, shots.fires, projectile) }, Protocol::MessageType::kReportShot), false);
				}
				// One our game made at runtime fires under the spawn id we share it as.
				for (const auto id : npcShots) {
					const auto wire = Protocol::IsSpawnRef(id) ? Spawns::OwnIdOf(id) : id;
					if (wire && NpcSync::RunsLocally(wire)) {
						const auto npcSound = WeaponFire::ShotSound(SaveGuard::LookUp<RE::Actor>(id));
						SendOut(Protocol::Encode(Protocol::Shot{ 0, wire, Protocol::ShotAction::kShot, npcSound }, Protocol::MessageType::kReportShot), false);
					}
				}
			}
			if (echo) {
				for (std::size_t i = 0; i < shots.aims.size(); ++i) {
					RemotePlayers::PlayShot(ECHO_ID, sound, shots.aims[i], ShotAim::ProjectileOf(i, shots.fires, projectile));
				}
			}

			// The explosions our player and our NPCs set off: the others set them off at the same spot. Reliable, unlike shots:
			// the game that runs an NPC one reaches deals its blow there, and a lost report was a blow dealt nowhere.
			WeaponFire::Frame();
			CastBlasts();
			for (const auto& explosion : WeaponFire::TakeExplosions()) {
				if (welcomed) {
					SendOut(Protocol::Encode(explosion, Protocol::MessageType::kReportExplosion), true);
				}
			}

			// Reloads and aiming (ours and our NPCs'). The Pip-Boy light travels in the status message.
			auto actions = WeaponFire::TakeActions();
			const auto npcActions = WeaponFire::TakeNpcActions();
			if (welcomed) {
				for (const auto action : actions) {
					SendOut(Protocol::Encode(Protocol::Shot{ 0, 0, action }, Protocol::MessageType::kReportShot), false);
				}
				for (const auto& [id, action] : npcActions) {
					const auto wire = Protocol::IsSpawnRef(id) ? Spawns::OwnIdOf(id) : id;
					if (wire && NpcSync::RunsLocally(wire)) {
						SendOut(Protocol::Encode(Protocol::Shot{ 0, wire, action }, Protocol::MessageType::kReportShot), false);
					}
				}
			}
			if (echo) {
				for (const auto action : actions) {
					RemotePlayers::PlayAction(ECHO_ID, action);
				}
			}
		}

		void DoOurLook(Clock::time_point now)
		{
			// Getting into a power armor frame is told at once, not at the next check: friends' stand-ins climb in with them.
			if (const bool entering = (welcomed || echo) && InGame() && Equipment::FrameEntered(RE::PlayerCharacter::GetSingleton()); entering != enteringFrame) {
				enteringFrame = entering;
				if (entering) {
					nextEquipmentCheck = now;
				}
			}
			if ((welcomed || echo) && now >= nextEquipmentCheck && InGame()) {
				nextEquipmentCheck = now + EQUIPMENT_INTERVAL;
				// Our look, once per session (and again after a plastic surgeon: it's compared each time).
				auto face = Face::Read(RE::PlayerCharacter::GetSingleton()->GetNPC());
				// With LooksMenu, its body sliders and overlays too: the face waits for the first read of them (a moment), so
				// that friends do not make our stand-in once without them and again with them.
				face.bodyMorphs = LooksMenu::PlayerMorphs();
				face.overlays = LooksMenu::PlayerOverlays();
				if (face.race != 0 && LooksMenu::Settled() && (!sentFace || *sentFace != face)) {
					if (welcomed) {
						SendOut(Protocol::Encode(face, Protocol::MessageType::kReportFace), true);
					}
					if (echo) {
						RemotePlayers::SetFace(ECHO_ID, face);
					}
					sentFace = std::move(face);
				}
				// The mods too: a barrel swapped at a workbench is a change, and their stand-in's copy is built with them.
				const auto player = RE::PlayerCharacter::GetSingleton();
				Protocol::Equipment equipment{ 0, Equipment::ReadInOrder(player), Equipment::ReadMods(player) };
				Equipment::AddEnteredPieces(player, equipment);
				if (!sentEquipment || *sentEquipment != equipment) {
					if (welcomed) {
						SendOut(Protocol::Encode(equipment, Protocol::MessageType::kEquipment), true);
					}
					if (echo) {
						RemotePlayers::SetEquipment(ECHO_ID, equipment.items, equipment.mods);
					}
					sentEquipment = std::move(equipment);
				}
				// The factions our player is in, for our stand-ins: read each time, so a quest's change and a loaded save's go alike.
				auto factions = StandInFactions::Listed(Rolls::FactionsOf(player));
				if (StandInFactions::SayDue(saidFactions, factions.factions, now)) {
					if (StandInFactions::Changed(saidFactions, factions.factions)) {
						REX::INFO("Session: our player is in factions {}{}", StandInFactions::Text(factions.factions),
							factions.cut ? std::format("; {} more are not told, past the most a message holds", factions.cut) : std::string{});
					}
					if (welcomed) {
						SendOut(Protocol::Encode(Protocol::PlayerFactions{ 0, factions.factions }), true);
					}
					if (echo) {
						RemotePlayers::SetFactions(ECHO_ID, factions.factions);
					}
					saidFactions = StandInFactions::Said{ std::move(factions.factions), now };
				}
			}
		}

		void DoWorldSync(Clock::time_point)
		{
			// Events from our world go to the server only while we're in a session, and not from the
			// opening (see Story::InOpening). Sent before WorldSync::Frame runs: a death it finds this frame
			// leaves next frame, after the takeover claim the same hit makes (NpcSync::OnLocalInteraction, sent
			// below this frame). The server believes our kill of an NPC another game runs only once it has that
			// claim (Server.cpp, handleDeath), so this order is what keeps a one-shot kill.
			SendWorldEvents();
			WorldSync::Frame(welcomed && hostedServer && hostedServer->Running());
			if (WorldSync::TakeStoryBodyLeft() && wentBackNotice.OnStoryBody()) {
				REX::INFO("Session: the session went back with a save of the host's to before the death of a story's character, who stays dead here");
				Notify("back.friend_load");
			}
		}

		void DoStorage(Clock::time_point)
		{
			if (welcomed && !Story::InOpening()) {
				Storage::Frame();
			} else if (!welcomed && InGame()) {
				Storage::IdleFrame();
			}
		}

		void DoNpcSync(Clock::time_point)
		{
			if (welcomed) {
				NpcSync::Frame(hostedServer && hostedServer->Running());
				Sneaking::Frame();  // after the NPCs that changed hands
				RollHook::Frame();  // the session's rolls written on our NPCs that aren't loaded
				ItemRollHook::Frame(hostedServer && hostedServer->Running());  // the respawn epoch leveled items are seeded with
				Spawns::Frame();
				Companions::Frame();  // what our Followers aliases hold, and a refused recruit's dismissal
			} else {
				Spawns::IdleFrame();  // the hits on our player by our encounter actors, taken as they come
			}
			CombatReactions::Frame(welcomed);  // the friends' companions a hit of ours leaves calm
			VatsTargets::Frame(welcomed);  // the friends' companions VATS leaves out (bVatsSkipsFriendsCompanions); none out of a session
			// In a session: the host's attacks reported, a friend's mirrored, a friend's own roll at the host's settlement stopped.
			// Out of one too: what a session left behind (a load's leftovers, the runs being closed down as it ended).
			SettlementAttacks::Frame(welcomed);
			for (auto& packet : Companions::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
			for (auto& packet : SettlementAttacks::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
			for (auto& packet : RealTime::TakeOutgoing()) {  // in VATS or not, and our time multiplier (game/VatsTime.h)
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoQuestSync(Clock::time_point)
		{
			StoryShare::Frame(welcomed, hostedServer && hostedServer->Running());
			for (auto& packet : StoryShare::TakeOutgoing()) {  // the plan ahead of its quests' stages
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
			StoryAliases::Frame(welcomed, hostedServer && hostedServer->Running());
			for (auto& packet : StoryAliases::TakeOutgoing()) {  // after the plan: the server takes them for its quests alone
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
			QuestSync::Frame(welcomed, hostedServer && hostedServer->Running());
			QuestTallies::Frame(welcomed, hostedServer && hostedServer->Running());
			SettlementGoals::Frame(welcomed);
			VaultShare::Frame(welcomed);
			if (welcomed) {
				TerminalSync::Frame();
			}
			for (auto& packet : TerminalSync::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoAchievements(Clock::time_point)
		{
			Achievements::Frame();
			if (WorldSync::InWorld()) {
				StageBoxes::Keep();
			}
		}

		void DoQuestReports(Clock::time_point)
		{
			// Our quest reports wait while we join or rejoin a session (an address to connect to; a host's own
			// server is one), and playing alone they are dropped: a session joined later doesn't get them.
			for (auto& packet : QuestSync::TakeOutgoing(welcomed, welcomed || !serverAddress.empty())) {
				SendOut(std::move(packet), true);
			}
		}

		void DoQuestRewards(Clock::time_point)
		{
			QuestRewards::Frame(welcomed);
			for (auto& packet : QuestRewards::TakeOutgoing(welcomed)) {
				SendOut(std::move(packet), true);
			}
		}

		void DoParkedSuits(Clock::time_point)
		{
			ParkedSuits::Frame(welcomed);  // out of a session too: a suit our player uses alone is theirs in the next one
			for (auto& packet : ParkedSuits::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoNpcReports(Clock::time_point)
		{
			// After NpcSync::Frame and WorldSync::Frame: this frame's takeover claims leave ahead of the deaths
			// WorldSync found this frame (see above). Our runtime NPCs' spawns (and their release after a load) go ahead of
			// NpcSync's states and releases of them.
			for (auto& packet : Spawns::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
			for (auto& packet : NpcSync::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet.data), packet.reliable);
				}
			}

			for (auto& packet : Sneaking::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoPartyClock(Clock::time_point)
		{
			Party::Frame();
			if (welcomed) {
				WorldClock::Frame();
			}
			if (welcomed && InGame()) {
				Together::Frame(localId);
			}
			for (const auto& line : Chat::TakeOutgoing()) {
				if (welcomed) {
					SendOut(Protocol::Encode(line, Protocol::MessageType::kReportChat), true);
				}
			}
			for (const auto& word : Together::TakeOutgoing()) {
				if (welcomed) {
					SendOut(Protocol::Encode(word, Protocol::MessageType::kReportTogether), true);
				}
			}
			for (auto& packet : Party::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
			if (welcomed) {
				Rides::Frame();
			}
			for (auto& packet : Rides::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
			for (auto& packet : WorldClock::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), false);
				}
			}
		}

		void DoMapWorkshop(Clock::time_point)
		{
			if (welcomed) {
				MapShare::Frame();
				WorkshopSync::Frame(hostedServer && hostedServer->Running());
			} else {
				WorkshopSync::Sweep();  // copies left to delete when the session ended go once their cell is loaded
			}
			if (welcomed) {
				if (const auto word = PlacingPreview::Say(InGame() ? WorkshopSync::HeldPiece() : std::nullopt)) {
					SendOut(Protocol::Encode(word->said), word->reliable);
				}
			}
			for (auto& packet : WorkshopSync::TakeOutgoing(welcomed)) {
				SendOut(std::move(packet), true);
			}
			for (auto& packet : MapShare::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoDrops(Clock::time_point)
		{
			if (welcomed && InGame()) {
				Drops::Frame();
			}
			for (auto& packet : Drops::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoGifts(Clock::time_point)
		{
			if (welcomed && InGame()) {
				Gifts::Frame();
			} else if (!welcomed && InGame()) {
				Gifts::AloneFrame();
			}
			for (auto& packet : Gifts::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoTrades(Clock::time_point)
		{
			if (welcomed && InGame()) {
				Trades::Frame();
			} else if (InGame()) {
				Trades::Settle();
			}
			for (auto& packet : Trades::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoTraps(Clock::time_point)
		{
			// The world's traps (out of the opening: its world isn't the session's).
			if (welcomed && InGame() && !Story::InOpening()) {
				Traps::Frame();
			}
			// What a dying NPC drops goes back into its body, as in every game (DeathDropRules.h); not in a game on its own.
			DeathDrops::Frame(welcomed && InGame() && !Story::InOpening());
			for (auto& packet : Traps::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoRacks(Clock::time_point)
		{
			// Weapons on weapon racks: ours told, friends' shown (out of the opening, as the traps).
			if (welcomed && InGame() && !Story::InOpening()) {
				RackDisplays::Frame();
			}
			for (auto& packet : RackDisplays::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoFrameLoans(Clock::time_point)
		{
			// Power armor lent between players: in a session or not, as a loan worn when the session ended, or the clean-up
			// after loading a save made in a borrowed frame, goes on.
			if (InGame()) {
				FrameLoans::Frame();
			}
			for (auto& packet : FrameLoans::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoConversations(Clock::time_point)
		{
			Conversations::Frame(welcomed);
			for (auto& packet : Conversations::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoRadioTogether(Clock::time_point)
		{
			if (welcomed && InGame() && !Story::InOpening()) {
				RadioTogether::Frame(GamePaused());
			}
			for (auto& packet : RadioTogether::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoMovedObjects(Clock::time_point)
		{
			MovedObjects::Frame(welcomed && !Story::InOpening());
			for (auto& packet : MovedObjects::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet.data), packet.reliable);
				}
			}
		}

		void DoDestructibles(Clock::time_point)
		{
			Destructibles::Frame(welcomed && !Story::InOpening());
			for (auto& packet : Destructibles::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoOverboss(Clock::time_point)
		{
			Overboss::Frame(welcomed && !Story::InOpening());
			if (const auto shield = Overboss::TakeShield(); shield && welcomed) {
				SendOut(Protocol::Encode(*shield), true);
			}
		}

		void DoVoice(Clock::time_point)
		{
			Voice::Frame(welcomed);
			for (auto& packet : Voice::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), false);
				}
			}

		}

		void DoFriendReports(Clock::time_point)
		{
			client->WatchQueue(FriendReports::Sending() != 0);
			FriendReports::Frame(client->QueuedReliable());
			for (auto& packet : FriendReports::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		}

		void DoLooksMenu(Clock::time_point)
		{
			if (InGame()) {
				LooksMenu::Frame();
			}
		}

		void DoRemotePlayers(Clock::time_point)
		{
			RemotePlayers::Update();
		}

		void DoCompass(Clock::time_point)
		{
			Compass::Frame();
			MenuIcons::Frame();
			FriendMap::Frame();
			MenuBadges::Frame();
			PlacingPreview::Frame();
		}

		void DoVehicles(Clock::time_point)
		{
			VehicleModels::Frame();
			PassengerSeat::Frame();
			PickPast::Frame();
		}

		void DoAnimations(Clock::time_point)
		{
			if (InGame()) {
				FadeWatch::Frame();
				SyncAnimProbe::Frame();  // dev channel only: the probe's later reads
				KillMoveSync::Frame();   // friends' kill moves played here, let go as they end
				GrabSync::Frame();       // creatures' grabs of players, ours and friends', followed to their end
				Equipment::ClimbFrame(); // a stand-in's climb into its power armor or out of it (RemotePlayers), or the dev channel's paclimb
			}
		}

		void DoPuppets(Clock::time_point)
		{
			Puppets::Tick();
		}

		// A failing part of the world's kind can't be left out for long: a session whose storage, quests or NPCs stand still
		// in one game drifts apart from the others'. The rest (a look, a sound, a mark on the map) can.
		enum class Without : bool
		{
			kLogged,       // it is tried again each frame, and the session goes on
			kEndsSession,  // failing for PartGuard::GIVE_UP_AFTER, it ends the session here, saved as on any other leave
		};

		struct FramePart
		{
			void (*work)(Clock::time_point);
			Perf::Part       perf;  // its name, in the log and in the dev channel's `perf`
			const char*      label;
			Without          without;
			PartGuard::Watch watch{};
		};

		FramePart Part(const char* a_name, void (*a_work)(Clock::time_point), Without a_without)
		{
			return { a_work, Perf::Named(a_name), a_name, a_without };
		}

		// The order matters where a part's comment says so. A new part goes here, with its place, name and kind.
		std::vector<FramePart>& FrameParts()
		{
			using enum Without;
			static std::vector<FramePart> parts{
				Part("Story", &DoStory, kEndsSession),  // first: the rest of the session checks it
				Part("Steam", &DoSteam, kLogged),
				Part("Packets", &DoPackets, kEndsSession),
				Part("Leaving", &DoLeaving, kEndsSession),
				Part("Hosting", &DoHosting, kEndsSession),
				Part("OurState", &DoOurState, kEndsSession),
				Part("Weapons", &DoWeapons, kLogged),
				Part("OurLook", &DoOurLook, kLogged),
				Part("WorldSync", &DoWorldSync, kEndsSession),
				Part("Storage", &DoStorage, kEndsSession),
				Part("NpcSync", &DoNpcSync, kEndsSession),
				Part("QuestSync", &DoQuestSync, kEndsSession),
				Part("Achievements", &DoAchievements, kLogged),
				Part("QuestReports", &DoQuestReports, kEndsSession),
				Part("QuestRewards", &DoQuestRewards, kEndsSession),
				Part("NpcReports", &DoNpcReports, kEndsSession),  // after WorldSync: a claim leaves ahead of the death it goes with
				Part("ParkedSuits", &DoParkedSuits, kLogged),  // after NpcSync: which frames are ours to tell of
				Part("PartyClock", &DoPartyClock, kLogged),
				Part("MapWorkshop", &DoMapWorkshop, kEndsSession),
				Part("Drops", &DoDrops, kEndsSession),
				Part("Gifts", &DoGifts, kEndsSession),
				Part("Trades", &DoTrades, kEndsSession),
				Part("Traps", &DoTraps, kLogged),
				Part("Racks", &DoRacks, kLogged),
				Part("FrameLoans", &DoFrameLoans, kEndsSession),
				Part("Conversations", &DoConversations, kLogged),
				Part("RadioTogether", &DoRadioTogether, kLogged),
				Part("MovedObjects", &DoMovedObjects, kLogged),
				Part("Destructibles", &DoDestructibles, kLogged),
				Part("Overboss", &DoOverboss, kLogged),
				Part("Voice", &DoVoice, kLogged),
				Part("FriendReports", &DoFriendReports, kLogged),
				Part("LooksMenu", &DoLooksMenu, kLogged),
				Part("RemotePlayers", &DoRemotePlayers, kEndsSession),
				Part("Vehicles", &DoVehicles, kLogged),  // after RemotePlayers, which has where their drivers are drawn
				Part("Compass", &DoCompass, kLogged),
				Part("Animations", &DoAnimations, kLogged),
				Part("Puppets", &DoPuppets, kLogged),
			};
			return parts;
		}

		// The part a_name has failed for so long that the session ends here: left, or stopped when we host it, the way the menu
		// does it, so the shared containers' shares are handed out and the session is saved.
		void EndForPart(const char* a_name, Clock::time_point a_now)
		{
			if (!hostedServer && !welcomed) {
				return;
			}
			if (going) {
				// Under way. Its own end (GoingFrame) may be in the very part that fails.
				if (a_now >= going->by) {
					hostedServer ? StopHostingNow() : LeaveNow();
				}
				return;
			}
			REX::ERROR("Session: {} fails every time; the session ends in this game", a_name);
			Notify(hostedServer ? "session.fault_stopped" : "session.fault_left");
			if (hostedServer) {
				Config::Mutable().host = false;  // for this run only: bHost would start it again at once
				// (Should handing out the shares throw, `going` is set by then: the next time this part is given up on, past
				// going->by, stops the hosting above.)
				StopHosting(true);
				return;
			}
			try {
				Leave();
			} catch (const std::exception& e) {
				REX::ERROR("Session: leaving the usual way failed too: {}", e.what());  // the shares may be in the part that fails
				LeaveNow();
			}
		}
	}

	void Frame()
	{
		if (shuttingDown) {
			return;
		}
		const auto now = Clock::now();
		// For the crash report: what the session is, once a second (CrashWatch::SetSession).
		if (static Clock::time_point noted{}; now - noted >= std::chrono::seconds(1)) {
			noted = now;
			const bool hosting = hostedServer && hostedServer->Running();
			CrashWatch::SetSession(hosting ? CrashReport::Session::kHosting : welcomed ? CrashReport::Session::kJoined : CrashReport::Session::kNone,
				static_cast<std::uint32_t>(RemotePlayers::List().size() + 1));
		}
		// A call into Windows or Steam came back with a register changed, which the call guard put back (CallGuard.h): the
		// player is told once for each such call, as the log is.
		if (const auto call = CallGuard::TakeUnshown()) {
			Notify("session.call_guard", { { "call", *call } });
		}
		// Each part under a guard of its own (PartGuard.h), timed for the dev channel's `perf`, the packets it sends included.
		const char* gaveUp = nullptr;
		for (auto& part : FrameParts()) {
			const bool over = PartGuard::Run(
				part.watch, now,
				[&] {
					const Perf::Scope timed{ part.perf };
					part.work(now);
				},
				[&](std::string_view a_what, std::uint32_t a_failures) {
					REX::ERROR("Session: {} failed ({} so far); the other parts go on: {}", part.label, a_failures, a_what);
				});
			if (over && part.without == Without::kEndsSession && !gaveUp) {
				gaveUp = part.label;
			}
		}
		if (gaveUp) {
			EndForPart(gaveUp, now);
		}
	}

	void OnLoadStarting(std::uint8_t a_kind)
	{
		if (!welcomed) {
			return;
		}
		// Only queued: the network thread sends it while our main thread is stopped in the load (ClientConnection::Send).
		SendOut(Protocol::Encode(Protocol::Loading{ 0, a_kind, sequence }, Protocol::MessageType::kReportLoading), true);
		++loadsTold;
		REX::INFO("Session: our game starts {} (our last state before it is {}): the others are told ({} loads told)", LoadingNotice::KindName(a_kind), sequence, loadsTold);
	}

	void OnBeforeLoad(std::string_view a_save)
	{
		loadedSave = a_save.substr(0, a_save.find('\0'));
		loadedFile = SaveHistory::File(loadedSave);
		backAgain.OnLoadBegins(Clock::now());
		startAgain = false;  // for the world that goes now; hosting follows the next one's character as after any load (DoHosting)
		// The others first: what follows can take a while, and our states stop here (the load clears our world).
		OnLoadStarting(Protocol::LoadingKind::kSaveLoad);
		binding.OnLoadStarting();
		DropBackQuestion();  // of the world before
		// Only a world the player is in has a character to compare: at the main menu or at boot the engine's ID may be anything.
		QuestRewards::BeforeLoad(InGame() ? std::optional<std::uint64_t>{ CurrentCharacter() } : std::nullopt);
	}

	std::vector<std::uint8_t> SaveBackRecord() { return backWorld.Save(); }
	void                      LoadBackRecord(std::span<const std::uint8_t> a_bytes) { backWorld.Loaded(a_bytes); }
	void                      RevertBackRecord() { backWorld.Revert(); }
	bool                      AsksToGoBack() { return backQuestion.Open() || questsQuestion.Open(); }

	std::string DevBack(std::string_view a_answer)
	{
		if (a_answer == "carry" || a_answer == "go") {
			if (!backQuestion.Shown()) {
				return "error: no question is shown";
			}
			BackCallback{ backQuestion.Serial() }(a_answer == "go" ? SessionBack::Question::GO_BACK : SessionBack::Question::CARRY_ON);
			return "answered";
		}
		if (a_answer == "yes" || a_answer == "no") {
			if (!questsQuestion.Shown()) {
				return "error: no question is shown";
			}
			QuestsCallback{ questsQuestion.Serial() }(static_cast<std::uint8_t>(a_answer == "yes" ? MORE_QUESTS_YES : MORE_QUESTS_NO));
			return "answered";
		}
		if (a_answer == "keep" || a_answer == "load") {
			if (!friendBack.Shown()) {
				return "error: no question is shown";
			}
			FriendBackCallback{ friendBack.Serial() }(static_cast<std::uint8_t>(a_answer == "load" ? WentBack::Offer::LOAD : WentBack::Offer::KEEP_PLAYING));
			return "answered";
		}
		return std::format("back: friendAsking={} friendShown={} asking={} shown={} hosted={} again={} key={:016X} pieces={} questsAsking={} questsShown={}", friendBack.Open(), friendBack.Shown(), backQuestion.Open(), backQuestion.Shown(), backHosted, backAgain.Waiting(), backWorld.ToAsk(), backOffer ? backOffer->merged.piecesGone : 0,
			questsQuestion.Open(), questsQuestion.Shown());
	}

	void OnBeforeSaveOrLoad(bool a_load, std::string_view a_save)
	{
		// The player's last moves, and what the last frame left to send, go out now, while their world
		// stands: after a load they would be forgotten (WorldSync::Reset), and sent ahead of the load's
		// request they are in its answer, numbered before it.
		// Each step on its own: one that throws must not keep the rest from running, or a friend's stand-in or a copy
		// of an item lying in the session would be written into the save (the save goes on: nothing can stop it here).
		const auto step = [](std::string_view a_what, auto&& a_work) {
			try {
				a_work();
			} catch (const std::exception& e) {
				REX::ERROR("Session: before the save or load, {}: {}", a_what, e.what());
			} catch (...) {
				REX::ERROR("Session: before the save or load, {}: an unknown exception", a_what);
			}
		};
		step("the loot", [] { WorldSync::FlushLoot(); });
		step("the lifted protections", [] { WorldSync::PutBackProtections(); });  // no save holds a protection lifted for a kill
		step("the held NPCs", [] { WorldSync::PutBackHeldForStart(); });  // no save holds one still for a quest's start
		step("the storage", [] { Storage::BeforeSaveOrLoad(); });  // no save holds the session's things in a friend's copy
		if (a_load) {
			step("the held quest starts", [] { StoryShare::BeforeLoad(); });  // none of the save's scripts is held before its world is there
		} else {
			step("the held quest starts", [] { StoryShare::BeforeSave(); });  // no save holds a script that waits for a friend's picks
		}
		step("the world events", [] { SendWorldEvents(); });
		// Before a save, what of ours can stays in the world, drawn as it is, and is kept out of the save all the same
		// (SaveGuard::KeepThroughSave): a friend no longer vanishes for a moment at every save. The rest goes, as before a load.
		const bool save = !a_load;
		step("the drops", [save] {
			Drops::DiscardCopies(save);  // no copy of an item lying in the session is saved (the graveyard DespawnAll empties)
			for (auto& packet : Drops::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);  // a take given back: before the save, as the moves
				}
			}
		});
		step("the rack weapons", [save] { RackDisplays::DiscardCopies(save); });  // no copy of a friend's rack weapon is saved
		if (save) {
			step("the armor racks", [] { WorkshopSync::BeforeSaveRacks(); });  // no copy of a friend's rack is saved with armor on it
		}
		step("the gifts", [] {
			Gifts::BeforeSaveOrLoad();  // no copy of a gift is saved; a take of one our player just made is claimed
			for (auto& packet : Gifts::TakeOutgoing()) {
				if (welcomed) {
					SendOut(std::move(packet), true);
				}
			}
		});
		step("the trade", [] { Trades::CloseNow("a save or a load comes"); });  // its container is never saved: what is in it is back with our player first
		// Each mirror out of the frame copy it was shown in, the copy into the graveyard DespawnAll empties (ReleaseMirrors, after
		// it, would bury it too late: one buried after that flush stood in the save).
		step("the mirrors' frames", [] { MirrorFrames::LeaveAll("a save or a load comes"); });
		// Into the stand-ins' graveyard, which DespawnAll empties: no living copy is saved. One that lies dead is handed to our
		// game before a save, and saved as its own corpses are.
		step("the spawns", [a_load] { Spawns::DiscardCopies(a_load); });
		step("the hug", [] { Together::BeforeSaveOrLoad(); });  // no save holds our player in one
		step("the stand-ins", [save] { RemotePlayers::DespawnAll(save); });
		step("the mirrors", [save] { NpcSync::ReleaseMirrors(save); });
		step("the shields", [] { WeaponFire::EndAllShields(); });  // a ghost made against a friend's explosion is never saved
		step("the throwables", [] { WeaponFire::DropHandThrowables(); });
		step("the menu badge", [] { MenuBadges::DropAll(); });  // a node in a stand-in's 3D, never saved: off before it goes all the same
		step("our seat in one", [] { PassengerSeat::BeforeSaveOrLoad(); });  // no save is made in it; a load ends it
		step("the friends' vehicles", [] { VehicleModels::DropAll(); });  // the same, and their bodies out of the physics world
		step("the pieces being placed", [] { PlacingPreview::DropAll(); });  // our own nodes in the cells' 3D, never saved: off all the same
		step("going down", [] { Downed::OnBeforeSave(); });
		step("the moved objects", [] { MovedObjects::BeforeSaveOrLoad(); });
		step("the destructibles", [] { Destructibles::BeforeSaveOrLoad(); });
		step("the kill moves", [] { KillMoveSync::BeforeSaveOrLoad(); });  // replays let go: no copy is saved held for one
		step("the grabs", [save] { GrabSync::BeforeSaveOrLoad(save); });  // our player is out of any grab before a save
		step("the waived prices", [] { QuestSync::BeforeSaveOrLoad(); });  // no save holds a friend's purchase's price at 0
		step("the settlement goals", [] { SettlementGoals::BeforeSaveOrLoad(); });  // no save holds the session's percent of one
		// The session file is never older than our save. (A load asks too; it costs a write.)
		step("the session file", [] {
			if (hostedServer) {
				hostedServer->RequestSave();
			}
		});
		if (!a_load) {
			step("the session's copy", [a_save] { KeepBackCopy(a_save); });  // behind the last moves above
		}
	}

	void Shutdown()
	{
		if (std::exchange(shuttingDown, true)) {
			return;
		}
		// Only what must happen before the game is gone: the world is being torn down, so no stand-ins or HUD.
		MenuBadges::AtExit();  // first: what the badge holds of the engine's is let go of without being freed
		PlacingPreview::AtExit();  // the same of the pieces friends were placing
		VehicleModels::AtExit();   // and of their vehicles
		client->Disconnect();
		const bool hosting = hostedServer != nullptr;
		if (hostedServer) {
			hostedServer->Stop();  // its thread writes the session file before it ends
			hostedServer.reset();
		}
		DoHostSteps(hostStart.Ended(false));  // quitting while hosting started is no crash: the next launch hosts as set
		if (steamMode) {
			Steam::StopHosting();
		}
		REX::INFO("Session: game shutting down{}", hosting ? "; session saved" : "");
	}

	void OnGameLoaded(bool a_newGame)
	{
		// What we knew about the world described the game before the load.
		Guarded(LOADED, "WorldSync", [&] { WorldSync::Reset(true); });
		worldOut.Clear();  // what our world did while the link was down (sent before the load if we were in): of the world before it
		Guarded(LOADED, "QuestSync", [&] { QuestSync::Rebaseline(); });
		Guarded(LOADED, "StoryShare", [&] { StoryShare::OnGameLoaded(); });
		Guarded(LOADED, "SettlementGoals", [&] { SettlementGoals::OnGameLoaded(); });
		Guarded(LOADED, "QuestRewards", [&] { QuestRewards::OnGameLoaded(a_newGame, CurrentCharacter()); });
		Guarded(LOADED, "Storage", [&] { Storage::OnGameLoaded(); });
		Guarded(LOADED, "Achievements", [&] { Achievements::OnGameLoaded(); });
		Guarded(LOADED, "StageBoxes", [&] { StageBoxes::OnGameLoaded(); });
		Guarded(LOADED, "MapShare", [&] { MapShare::Rebaseline(); });
		Guarded(LOADED, "Downed", [&] { Downed::OnGameLoaded(); });
		Guarded(LOADED, "Party", [&] { Party::OnGameLoaded(); });
		Guarded(LOADED, "Together", [&] { Together::OnGameLoaded(); });
		Guarded(LOADED, "RemotePlayers", [&] { RemotePlayers::OnGameLoaded(); });
		Guarded(LOADED, "Spawns", [&] { Spawns::OnGameLoaded(); });
		Guarded(LOADED, "ParkedSuits", [&] { ParkedSuits::OnGameLoaded(); });
		Guarded(LOADED, "FrameLoans", [&] { FrameLoans::OnGameLoaded(); });  // after Spawns: our frames' spawns are let go
		Guarded(LOADED, "TerminalSync", [&] { TerminalSync::OnGameLoaded(); });
		Guarded(LOADED, "Companions", [&] { Companions::OnGameLoaded(); });
		Guarded(LOADED, "SettlementAttacks", [&] { SettlementAttacks::OnGameLoaded(); });
		Guarded(LOADED, "LooksMenu", [&] { LooksMenu::OnGameLoaded(); });
		Guarded(LOADED, "WorldClock", [&] { WorldClock::Rebaseline(); });
		Guarded(LOADED, "MovedObjects", [&] { MovedObjects::Reset(); });
		Guarded(LOADED, "Destructibles", [&] { Destructibles::Reset(); });
		Guarded(LOADED, "StoryAliases", [&] { StoryAliases::OnGameLoaded(); });
		Guarded(LOADED, "VaultShare", [&] { VaultShare::OnGameLoaded(); });
		Guarded(LOADED, "WorkshopSync", [&] { WorkshopSync::OnGameLoaded(a_newGame); });
		REX::INFO("[tla] g load");  // the TLA+ check of a run (Drops.cpp): a load is outside the model
		Guarded(LOADED, "Drops", [&] { Drops::OnGameLoaded(); });
		Guarded(LOADED, "Drops", [&] { Drops::OnWorldStarted(a_newGame, CurrentCharacter()); });  // whose world the record speaks for (sent below)
		Guarded(LOADED, "Gifts", [&] { Gifts::OnGameLoaded(); });
		Guarded(LOADED, "Trades", [&] { Trades::OnGameLoaded(); });
		Guarded(LOADED, "DeathDrops", [&] { DeathDrops::Reset(); });  // a body watched before the load may stand here alive: nothing is taken from it for a drop of then
		Guarded(LOADED, "Traps", [&] { Traps::OnGameLoaded(); });
		Guarded(LOADED, "RackDisplays", [&] { RackDisplays::OnGameLoaded(); });
		Guarded(LOADED, "NpcSync", [&] { NpcSync::OnGameLoaded(); });  // what it kept of the world before
		Guarded(LOADED, "QuestWatch", [&] { QuestWatch::OnGameLoaded(); });  // the loaded world's quest actors are logged afresh
		blastCasts.Clear();
		Guarded(LOADED, "WeaponFire", [&] { WeaponFire::OnGameLoaded(); });  // a ghost of ours a save brought comes off, once in a session
		Guarded(LOADED, "PlacingPreview", [&] { PlacingPreview::Release(); });   // the pieces friends were placing hung in the cells before
		Guarded(LOADED, "VehicleModels", [&] { VehicleModels::OnGameLoaded(); });  // friends' vehicles stood in the cells before; they are shown again
		Guarded(LOADED, "MenuBadges", [&] { MenuBadges::Release(); });       // a new game comes with no pre-load message: nothing of the badge's is from the world before
		if (a_newGame) {
			unnamedTold = false;  // its own notice if it isn't named (Frame)
		}
		// The save the host goes back to is loaded again: hosting stops before the session's changes are asked for, and Frame starts it
		// with this clean world (StartHosting knows the answer).
		if (a_newGame) {
			loadedSave.clear();
			loadedFile.reset();
		}
		using Again = SessionBack::LoadAgain::Loaded;
		if (const auto again = backAgain.OnLoaded(a_newGame, CharacterBinding::Character(CurrentCharacter()), backWorld.SavedKey()); again == Again::kSame && hostedServer) {
			REX::INFO("Session: the save to go back to is loaded: hosting stops and starts again with it");
			Guarded(LOADED, "going back", [] { StopHosting(false); });
			startAgain = true;
		} else if (again == Again::kOther) {
			REX::WARN("Session: another world was loaded than the save to go back to ({:016X}): the shared session doesn't go back", backWorld.SavedKey());
			Notify("back.hosting");
		}
		// Then whether the loaded world is the session's at all: another character's (or a new game's opening) isn't. The
		// host stops hosting (Frame starts it again with that character's session, out of the opening), and a friend
		// leaves. (After the above: leaving removes stand-ins and copies, and their handles from before the load are let
		// go by then.) Only then is the world bound to the session it is still in, and its changes asked for.
		Guarded(LOADED, "SessionSteps", [&] {
			SessionSteps::OnGameLoaded(
				binding, WorldSync::Loot(), LinkNow(), a_newGame, CurrentCharacter(),
				[a_newGame](CharacterBinding::Step a_step) {
					WorkshopSync::OnWorldGone();
					if (a_step == CharacterBinding::Step::kStopHosting) {
						StopHosting(false);
						Notify(a_newGame ? "session.hosting_resumes" : "session.character_changed_host");
					} else {
						LeaveNow();
						Notify("session.character_changed_left");
					}
				},
				[](const Protocol::WorldRequest& a_request) {
					// What we built, moved or scrapped before the load and haven't sent yet goes first: after the request the server
					// would tag it with the loaded world's character (its next record's), and that world would report it gone. Unless the
					// loaded world is the one the server knows already (a death reload, a quickload): then it waits its turn.
					for (auto& packet : WorkshopSync::TakeFromWorldBefore(Drops::SameWorldAsTold())) {
						SendOut(std::move(packet), true);
					}
					SendOut(Protocol::Encode(a_request), true);
					Drops::SendRecord();  // what the loaded world holds of the items given: the server makes the session agree
					REX::INFO("Session: save loaded; asking for the session's changes since #{}", a_request.containerFrom);
				});
		});
		wentBackNotice.OnLoad(welcomed);
		loadedAt = WentBack::Time::clock::now();
		DropBackQuestion();
		backUndone.clear();  // (a start that failed after a yes: not another world's)
		backSilent.clear();
		backWorld.Started(hostedServer != nullptr);  // (another character's save has stopped hosting by now)
		if (hostedServer) {
			REX::INFO("Session: loaded in the middle of hosting: the shared session carries on, and the player is asked if quests or anything else would go back{}", backWorld.LoadedKey() == 0 ? " (the save has no copy of the session)" : "");
			if (const auto folder = Identity::DataFolder(); folder && backAsk.OnLoad(backWorld.LoadedKey())) {
				// The server's thread compares and Frame asks the player: nothing is read here, at the load.
				hostedServer->CheckBack({ *folder, Config::Get().devChannel, CharacterBinding::Character(CurrentCharacter()), backWorld.LoadedKey() });
			}
		}
	}

	std::string Describe()
	{
		const char* status = "disconnected";
		switch (client->GetStatus()) {
		case ClientConnection::Status::kConnecting:
			status = "connecting";
			break;
		case ClientConnection::Status::kConnected:
			status = welcomed ? "joined" : "connected";
			break;
		default:
			break;
		}
		return std::format("status={} id={} hosting={} direct={} server='{}' hash={:08X} reject='{}' world: {} players: {}",
			       status, localId, hostedServer && hostedServer->Running(), hostedServer && hostedServer->DirectOpen(), serverAddress.empty() ? "" : hostedServer ? "own" : SteamTransport::ParseAddress(serverAddress) ? "steam" : "udp", contentHash,
			       refusals.Last(), SteamTransport::DescribeWaiting() + " " + WorldSync::Describe() + " " + NpcSync::Describe() + " " + RollHook::Describe() + " " + Spawns::Describe() + " " + ParkedSuits::Describe() + " " + QuestSync::Describe() + " " + StoryShare::Describe() + " " + StoryAliases::Describe() + " " + QuestRewards::Describe() + " " + Overboss::Describe() + " " + TerminalSync::Describe() + " " + Companions::Describe() + " " + SettlementAttacks::Describe() + " " + Achievements::Describe() + " " + Story::Describe() + " " + WeaponFire::Describe() + " " + KillMoveSync::Describe() + " " + GrabSync::Describe() + " " + CreatureKills::Describe() + " " + CombatReactions::Describe() + " " + EffectTasks::Describe() + " " + ConsoleQueue::Describe() + " " + EventTap::Describe() + " " + ExitInventory::Describe() + " " + KillBlasts::Describe() + " " + CellEffects::Describe() + " " + DeathDrops::Describe() + " " + FriendBlasts::Describe() + " " + VatsTargets::Describe() + " " + RealTime::Status() + " " + CopyWatch::Describe() + " " + Party::Describe() + " " + Together::Describe() + " " + Chat::Describe() + " " + WorldClock::Describe() + " " + Voice::Describe() + " " + Drops::Describe() + " " + Gifts::Describe() + " " + Trades::Describe() + " " + PickPast::Describe() + " " + Traps::Describe() + " " + RackDisplays::Describe() + " " + MapShare::Describe() + " " + WorkshopSync::Describe() + " " + MovedObjects::Status() + " " + Destructibles::Describe() + " " + Storage::Describe() + " " + StorageGuard::Describe() + " " + Conversations::Describe() + " " + Compass::Describe() + " " + MenuIcons::Describe() + " " + FriendMap::Describe() + " " + FadeWatch::Describe() + " " + Hud::Describe() + " " + ClickWatch::Describe() + " " + LooksMenu::Describe() + " " + Face::Describe() + " " + Drop3D::Describe() + " " + Equipment::DescribeOwnGear() + " " + Rides::Describe(), RemotePlayers::Describe()) +
		       std::format(" hits: taken={} unseen={} ignored={} dealt={:.1f} mult={} forms={} skippedOut={} skippedIn={}", hitsTaken, hitsUnseen, hitsIgnored, hitsDealt, lastHitMult, forms.Identity() ? "same" : "translated", skippedOut.packets + skippedOut.entries + skippedOut.fields, skippedIn.packets + skippedIn.entries + skippedIn.fields) + std::format(" {} {} ridesNamed={} rideHeldMost={} rideDriftMost={:.0f}", Lifts::Describe(), RemotePlayers::DescribeRides(), platformStates, platformRide.heldMost.count(), platformRide.driftMost) + RealHits::Describe() + " " + SaveGuard::Describe() + " " + AutoSave::Describe() + " frameHook=" + MainThread::HookState() + std::format(" postedMost={} loadsTold={} ", MainThread::PostedMost(), loadsTold) + (steamMode ? Steam::Describe() : "steam=off");
	}

	std::optional<ModDiff::Difference> HostMods()
	{
		return hostMods.Known();
	}

	AskResult AskHostMods()
	{
		if (!welcomed || hostedServer || client->GetStatus() != ClientConnection::Status::kConnected) {
			return AskResult::kNotJoined;
		}
		if (!hostMods.OnAsk(Clock::now())) {
			Notify("mods.ask_wait");  // the server would not answer yet (ModDiff::Tracker::ASK_INTERVAL)
			return AskResult::kTooSoon;
		}
		SendOut(Protocol::Encode(Protocol::LoadOrderRequest{}), true);
		return AskResult::kAsked;
	}

	std::string DescribeMods()
	{
		const auto& known = hostMods.Known();
		const bool  asking = hostMods.Asking(Clock::now());
		if (!known) {
			return std::format("mods: plugins={} nothing known of the host's (asking={})", plugins.size(), asking);
		}
		std::string out = std::format("mods: asking={}", asking);
		for (const auto& line : ModDiff::LogLines(*known)) {
			out += " | " + line;
		}
		return out;
	}

	std::string DescribeForms(std::optional<std::uint32_t> a_id)
	{
		const auto skips = [](const FormSkips& a_skips) { return std::format("{}/{}/{}", a_skips.packets, a_skips.entries, a_skips.fields); };
		std::string out = std::format("forms: {} table={} ours={} oursOnly={} tableOnly={} skipped(messages/entries/details) out={} in={}",
			forms.Identity() ? (tableThisConnection ? "same" : "none") : "translated", forms.Session().Size(), FormIds::Table::Of(plugins).Size(), forms.OursOnly(), forms.SessionsOnly(),
			skips(skippedOut), skips(skippedIn));
		if (a_id) {
			const auto name = [](const std::string& a_plugin) { return a_plugin.empty() ? std::string{ "?" } : a_plugin; };
			const auto hex = [](std::optional<std::uint32_t> a_v) { return a_v ? std::format("{:08X}", *a_v) : std::string{ "none" }; };
			const auto toSession = forms.ToSession(*a_id);
			const auto toLocal = forms.ToLocal(*a_id);
			out += std::format(" | ours {:08X} ({}) is the session's {} | the session's {:08X} ({}) is our {}", *a_id, name(forms.LocalPlugin(*a_id)), hex(toSession), *a_id,
				name(forms.SessionPlugin(*a_id)), hex(toLocal));
		}
		return out;
	}

	JoinError JoinAddress(std::string a_address)
	{
		if (hostedServer) {
			return JoinError::kHosting;
		}
		// (As for a Steam join: with bHost, our hosting starts once we're in the world, and would take us back.)
		if (Config::Get().host) {
			return JoinError::kHostWaits;
		}
		Steam::Leave();
		SwitchServer(std::move(a_address));
		joiningTyped = true;
		return JoinError::kNone;
	}

	void RetryNow()
	{
		refusals.Clear();
		nextConnectAttempt = {};
	}

	bool SetJoinPassword(std::string a_password)
	{
		if (hostedServer || client != &udpClient || serverAddress.empty()) {
			return false;
		}
		joinPassword.Set(std::move(a_password), serverAddress);
		return true;
	}

	void ConnectTo(std::string a_address)
	{
		// Our own game would be pointed away from its own server.
		if (hostedServer) {
			Notify("session.hosting_cant_join", { { "key", UiKeyNames::Display(Config::Get().keyMenu) } });
			return;
		}
		// (As for a Steam join: with bHost, our hosting starts once we're in the world, and would take us back.)
		if (Config::Get().host) {
			Notify("session.host_waits_for_world", { { "key", UiKeyNames::Display(Config::Get().keyMenu) } });
			return;
		}
		SwitchServer(std::move(a_address));
	}

	void SetEcho(bool a_enabled, float a_offsetX, float a_offsetY)
	{
		echo = a_enabled;
		echoOffsetX = a_offsetX;
		echoOffsetY = a_offsetY;
		if (a_enabled) {
			RemotePlayers::Add(ECHO_ID, "Echo", DefaultAppearance());
			sentEquipment.reset();
			sentFace.reset();
			saidFactions.reset();
		} else {
			RemotePlayers::Remove(ECHO_ID);
		}
	}

	void InjectPacket(std::span<const std::uint8_t> a_data)
	{
		HandlePacket(a_data);
	}

	std::optional<SentFacing> LastSentFacing()
	{
		std::scoped_lock l{ sentFacingLock };
		return sentFacing;
	}
}
