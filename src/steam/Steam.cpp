#include "steam/Steam.h"

#include "BugReport.h"
#include "Redact.h"
#include "Text.h"
#include "Transport.h"
#include "steam/LobbyRules.h"
#include "steam/OldLibrary.h"
#include "net/RelayRule.h"

namespace Steam
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		using SteamApi::SteamId;

		constexpr auto LOBBY_RETRY = 30s;
		// A lobby asked for and not entered by then is asked for again: a request sent as our Steam loses its link to Steam's
		// servers may never be answered, and the host would then never advertise a lobby again.
		constexpr auto LOBBY_ANSWER_WAIT = 60s;
		constexpr auto LOBBY_KEY = "f4mp";

		// Steam reports callbacks on the thread that runs SteamAPI_RunCallbacks (the game's main
		// thread); they're queued and handled in Frame.
		struct LobbyEntered
		{
			SteamId       lobby;
			std::uint32_t response;
		};
		struct JoinRequested
		{
			SteamId lobby;
		};
		struct ConnectRequested
		{
			std::string connect;
		};
		struct SessionRequested
		{
			SteamId user;
		};
		struct PresenceUpdated
		{
			SteamId       user;
			std::uint32_t appId;
		};
		// Our Steam client lost its link to Steam's servers, or made it again. A client cut off from Steam is dropped
		// from every lobby it was in, and logging on again doesn't put it back (2026-11-12: the host's Steam
		// reconnected after 11 s, its game kept advertising the old lobby, and every join after got "doesn't exist").
		struct ServersLost
		{
			std::int32_t result;
		};
		struct ServersBack
		{
		};
		// A connection over Steam failed. Whose is not read: the transport notices its own (STEAM_TIMEOUT).
		struct SessionFailed
		{
			SteamId with = 0;
			int     reason = 0;  // ESteamNetConnectionEnd
		};
		using Event = std::variant<LobbyEntered, JoinRequested, ConnectRequested, SessionRequested, PresenceUpdated, ServersLost, ServersBack, SessionFailed>;

		constexpr std::uint64_t FALLOUT4_APP_ID = 377160;

		std::mutex         eventLock;
		std::vector<Event> events;
		std::atomic<int>   callbacksSeen{ 0 };

		class Callback final : public SteamApi::CallbackBase
		{
		public:
			using Handler = void (*)(void*);

			Callback(int a_id, int a_size, Handler a_handler) :
				size(a_size),
				handler(a_handler)
			{
				callbackId = a_id;
			}

			void Run(void* a_param) override { Handle(a_param); }
			void Run(void* a_param, bool, std::uint64_t) override { Handle(a_param); }
			int  GetCallbackSizeBytes() override { return size; }

		private:
			void Handle(void* a_param)
			{
				++callbacksSeen;
				if (a_param) {
					handler(a_param);
				}
			}

			int     size;
			Handler handler;
		};

		void Push(Event a_event)
		{
			std::scoped_lock l{ eventLock };
			events.push_back(std::move(a_event));
		}

		Callback lobbyEnterCallback{ SteamApi::kLobbyEnter, sizeof(SteamApi::LobbyEnter), [](void* a_param) {
										const auto data = static_cast<const SteamApi::LobbyEnter*>(a_param);
										Push(LobbyEntered{ data->lobby, data->response });
									} };
		Callback lobbyJoinCallback{ SteamApi::kGameLobbyJoinRequested, sizeof(SteamApi::GameLobbyJoinRequested), [](void* a_param) {
									   Push(JoinRequested{ static_cast<const SteamApi::GameLobbyJoinRequested*>(a_param)->lobby });
								   } };
		Callback richPresenceJoinCallback{ SteamApi::kGameRichPresenceJoinRequested, sizeof(SteamApi::GameRichPresenceJoinRequested), [](void* a_param) {
											  const auto data = static_cast<const SteamApi::GameRichPresenceJoinRequested*>(a_param);
											  Push(ConnectRequested{ std::string(data->connect, strnlen(data->connect, sizeof(data->connect))) });
										  } };
		Callback sessionRequestCallback{ SteamApi::kSessionRequest, sizeof(SteamApi::SessionRequest), [](void* a_param) {
											Push(SessionRequested{ SteamApi::SteamIdOf(static_cast<const SteamApi::SessionRequest*>(a_param)->remote) });
										} };
		Callback presenceCallback{ SteamApi::kFriendRichPresenceUpdate, sizeof(SteamApi::FriendRichPresenceUpdate), [](void* a_param) {
									  const auto data = static_cast<const SteamApi::FriendRichPresenceUpdate*>(a_param);
									  Push(PresenceUpdated{ data->friendId, data->appId });
								  } };
		Callback serversLostCallback{ SteamApi::kSteamServersDisconnected, sizeof(SteamApi::SteamServersDisconnected), [](void* a_param) {
										 Push(ServersLost{ static_cast<const SteamApi::SteamServersDisconnected*>(a_param)->result });
									 } };
		Callback serversBackCallback{ SteamApi::kSteamServersConnected, 1, [](void*) { Push(ServersBack{}); } };

		Callback sessionFailedCallback{ SteamApi::kSessionFailed, sizeof(SteamApi::ConnectionInfo), [](void* a_param) {
										   const auto info = static_cast<const SteamApi::ConnectionInfo*>(a_param);
										   Push(SessionFailed{ SteamApi::SteamIdOf(info->remote), info->endReason });
									   } };

		// UseForOldGame's version, or empty on every other game.
		std::string                oldGame;
		std::string                offFor;     // there: why Steam is off for the rest of the run
		std::optional<std::string> otherGame;  // there: the version of a lobby left for it

		const SteamApi::Api* api = nullptr;
		bool                 setUp = false;
		std::string          lastUnavailable;  // why Steam isn't up, as last logged

		// A friend's invite or Join Game came while we host: refused (see JoinLobby), and the session tells the player.
		bool refusedWhileHosting = false;

		// Whether Steam's overlay is in the game (nullopt: this Steam library can't say).
		std::optional<bool> Overlay()
		{
			if (!api || !api->steamUtils || !api->IsOverlayEnabled) {
				return std::nullopt;
			}
			return api->IsOverlayEnabled(api->steamUtils);
		}

		// The overlay's state for the log, once it matters: hosting has begun, or an invite dialog is asked for. Each
		// state is said once.
		void LogOverlay(std::string_view a_when)
		{
			static std::optional<bool> told;
			const auto                 overlay = Overlay();
			if (!overlay || told == overlay) {
				return;
			}
			told = overlay;
			if (*overlay) {
				REX::INFO("Steam: the overlay is in the game ({})", a_when);
			} else {
				REX::WARN("Steam: the overlay is not in the game ({}): Shift+Tab, Invite to Game and the F1 menu's invite won't open. Friends can still "
						  "right-click you in their Steam friends list and pick Join Game. On Linux, start the game through Steam (INSTALL.md)",
					a_when);
			}
		}

		bool              hosting = false;
		int               maxMembers = 4;
		bool              creatingLobby = false;
		Clock::time_point lobbyAskedAt{};  // when creatingLobby was set
		Clock::time_point nextLobbyAttempt{};
		SteamId           lobby = 0;  // the lobby we're in (ours when hosting)

		LobbyRules::Joining joining;  // the lobby our player asked to join

		constexpr auto    OWNER_AGAIN = 1s;  // how often a joined lobby is looked at for its host
		Clock::time_point nextOwnerLook{};

		std::optional<SteamId> joinTarget;
		std::string            lastEvent;

		bool IsLobbyId(SteamId a_id) { return ((a_id >> 52) & 0xF) == 8; }  // k_EAccountTypeChat
		bool IsUserId(SteamId a_id) { return ((a_id >> 52) & 0xF) == 1; }   // k_EAccountTypeIndividual

		void Note(std::string a_text)
		{
			REX::INFO("Steam: {}", a_text);
			lastEvent = std::move(a_text);
		}

		void LeaveLobby()
		{
			if (lobby) {
				api->LeaveLobby(api->matchmaking, lobby);
				lobby = 0;
			}
			api->ClearRichPresence(api->friends);
		}

		// Our friends see "Join Game" for the lobby we're in, and a status line in our language (Steam shows it as we
		// set it, whatever language the friend reads).
		void AdvertiseLobby()
		{
			const auto connect = std::format("+f4mp_lobby {}", lobby);
			api->SetRichPresence(api->friends, "connect", connect.c_str());
			const auto status = Text::Get(hosting ? "steam.status_hosting" : "steam.status_playing");
			api->SetRichPresence(api->friends, "status", status.c_str());
		}

		bool IsFriend(SteamId a_user)
		{
			return api->GetFriendRelationship(api->friends, a_user) == SteamApi::FRIEND_RELATIONSHIP_FRIEND;
		}

		// Connections made or accepted from now on go through Valve's relays only (a_on), or as the player's Steam settings
		// say. Steam holds what a connection began with (net/RelayRule.h).
		bool relayOnly = false;
		bool SetRelayOnly(bool a_on)
		{
			if (!oldGame.empty()) {
				const bool holds = HoldRelayOnly();
				if (!holds) {
					REX::WARN("Steam: new connections could not be set to go through Steam's relays only, or it did not read back");
				}
				return holds;
			}
			if (relayOnly == a_on) {
				return true;
			}
			const std::int32_t value = a_on ? SteamApi::ICE_DISABLE : SteamApi::ICE_DEFAULT;
			if (!api->SetConfigValue ||
				!api->SetConfigValue(api->utils, SteamApi::CONFIG_ICE_ENABLE, SteamApi::CONFIG_SCOPE_GLOBAL, 0, SteamApi::CONFIG_TYPE_INT32, &value)) {
				REX::WARN("Steam: new connections could not be set to go {}", a_on ? "through Steam's relays only" : "as Steam chooses again");
				return false;
			}
			relayOnly = a_on;
			REX::INFO("Steam: new connections go {}", a_on ? "through Steam's relays only: no IP address is told" : "as Steam chooses");
			return true;
		}

		// Steam gives a connection up after 10 s without a word, we after STEAM_TIMEOUT. What was on its way is lost with it, so
		// Steam's has to be the longer one: then a short break ends with the same connection, and Steam sends again what didn't
		// arrive. Set before any connection is made. Each side has its own: an older version's still gives up after 10 s.
		void HoldLonger()
		{
			constexpr std::int32_t HOLD = 25'000;
			static_assert(std::chrono::milliseconds{ HOLD } > STEAM_TIMEOUT);
			std::int32_t back = 0;
			int          type = 0;
			std::size_t  size = sizeof(back);
			const bool   set = api->SetConfigValue &&
			                 api->SetConfigValue(api->utils, SteamApi::CONFIG_TIMEOUT_CONNECTED, SteamApi::CONFIG_SCOPE_GLOBAL, 0, SteamApi::CONFIG_TYPE_INT32, &HOLD);
			const bool read = set && api->GetConfigValue && api->GetConfigValue(api->utils, SteamApi::CONFIG_TIMEOUT_CONNECTED, SteamApi::CONFIG_SCOPE_GLOBAL, 0, &type, &back, &size) > 0 &&
			                  type == SteamApi::CONFIG_TYPE_INT32;
			if (!read || back != HOLD) {
				REX::WARN("Steam: how long it holds a silent connection could not be set ({}): a break of 10 s ends it, and the player joins again", !set ? "refused"s : !read ? "not read back"s : std::format("it says {} ms", back));
			}
		}

		RelayRule::Hosting hostingRelay;
		// Those we may have a direct connection with. Steam keeps one for a while after its last message, and would use it again.
		std::set<SteamId> direct;

		void CloseDirect(SteamId a_user)
		{
			if (direct.erase(a_user) != 0) {
				const auto identity = SteamApi::IdentityOf(a_user);
				api->CloseSessionWithUser(api->messages, &identity);
			}
		}

		bool IsLobbyMember(SteamId a_user)
		{
			if (!lobby) {
				return false;
			}
			const int count = api->GetNumLobbyMembers(api->matchmaking, lobby);
			for (int i = 0; i < count; ++i) {
				if (api->GetLobbyMemberByIndex(api->matchmaking, lobby, i) == a_user) {
					return true;
				}
			}
			return false;
		}

		void JoinLobby(SteamId a_lobby)
		{
			if (a_lobby == lobby) {
				return;
			}
			if (hosting) {
				Note("can't join another game while hosting (Stop hosting first)");
				refusedWhileHosting = true;  // the player is told (Session), not only the log
				return;
			}
			joining.Asked(a_lobby, Clock::now());
			api->JoinLobby(api->matchmaking, a_lobby);
			Note(std::format("joining lobby {}", a_lobby));
		}

		// What tells a friend's game that this is a co-op game's lobby, and on old Fallout 4 which game's. That goes first, so no
		// lobby is seen without it.
		void MarkLobby()
		{
			if (!oldGame.empty()) {
				api->SetLobbyData(api->matchmaking, lobby, LobbyRules::GAME_KEY, oldGame.c_str());
			}
			api->SetLobbyData(api->matchmaking, lobby, LOBBY_KEY, "1");
		}

		void Handle(const LobbyEntered& a_event)
		{
			if (a_event.response != 1) {
				Note(std::format("could not enter lobby {} (response {})", a_event.lobby, a_event.response));
				if (creatingLobby) {
					creatingLobby = false;
					nextLobbyAttempt = Clock::now() + LOBBY_RETRY;
				}
				joining.Answered(a_event.lobby, false);
				return;
			}

			// Asked for before our player began to host: never taken for the lobby we make, and nobody is left waiting in it.
			if (hosting && a_event.lobby == joining.Lobby()) {
				joining.Answered(a_event.lobby, true);
				api->LeaveLobby(api->matchmaking, a_event.lobby);
				Note(std::format("left lobby {}: we host now", a_event.lobby));
				return;
			}

			// Nor is one that somebody else owns, asked for and given up on before that. The lobby we make is still to come.
			if (creatingLobby && a_event.lobby != joining.Lobby() && LobbyRules::SomebodyElses(api->GetLobbyOwner(api->matchmaking, a_event.lobby), LocalId())) {
				api->LeaveLobby(api->matchmaking, a_event.lobby);
				Note(std::format("left lobby {}: it is somebody else's, and its answer came after we had stopped waiting for it", a_event.lobby));
				return;
			}

			if (creatingLobby && a_event.lobby != joining.Lobby()) {
				creatingLobby = false;
				if (!hosting) {
					api->LeaveLobby(api->matchmaking, a_event.lobby);
					return;
				}
				lobby = a_event.lobby;
				MarkLobby();
				AdvertiseLobby();
				Note(std::format("hosting lobby {}", lobby));
				LogOverlay("hosting");
				return;
			}

			if (!joining.Answered(a_event.lobby, true)) {
				// One we made whose answer came after we had given up on it (LOBBY_ANSWER_WAIT, or our Steam's link coming
				// back): let go of, not kept as a second lobby nobody is told of. But while we host with no lobby and none
				// asked for, it is the one we want: a request asked again after LOBBY_ANSWER_WAIT, whose wait a late failure
				// answer to the first request ended (Steam can't say which request a failure answers), is kept, not left for
				// a third one LOBBY_RETRY later.
				if (hosting && !lobby && a_event.lobby != 0 && api->GetLobbyOwner(api->matchmaking, a_event.lobby) == LocalId()) {
					lobby = a_event.lobby;
					MarkLobby();
					AdvertiseLobby();
					Note(std::format("hosting lobby {} (its answer came after we had stopped waiting for it)", lobby));
					LogOverlay("hosting");
					return;
				}
				// So is one our player asked to join, whose answer came after we had given up on it or asked for another.
				if (a_event.lobby != 0 && a_event.lobby != lobby) {
					api->LeaveLobby(api->matchmaking, a_event.lobby);
					Note(std::format("left lobby {}: its answer came after we had stopped waiting for it", a_event.lobby));
				}
				return;
			}

			const auto owner = api->GetLobbyOwner(api->matchmaking, a_event.lobby);
			const auto tag = api->GetLobbyData(api->matchmaking, a_event.lobby, LOBBY_KEY);
			if (!tag || !*tag || owner == 0 || owner == LocalId()) {
				Note(std::format("lobby {} is not a Fallout 4 co-op game", a_event.lobby));
				joining.NobodyHosts();
				api->LeaveLobby(api->matchmaking, a_event.lobby);
				return;
			}

			if (!oldGame.empty()) {
				const char* const mark = api->GetLobbyData(api->matchmaking, a_event.lobby, LobbyRules::GAME_KEY);
				if (!LobbyRules::SameGame(mark ? mark : "", oldGame)) {
					otherGame = LobbyRules::GameOf(mark ? mark : "");
					Note(std::format("left lobby {}: it plays Fallout 4 {}", a_event.lobby, *otherGame));
					api->LeaveLobby(api->matchmaking, a_event.lobby);
					return;
				}
			}

			if (lobby) {
				api->LeaveLobby(api->matchmaking, lobby);
			}
			lobby = a_event.lobby;
			AdvertiseLobby();
			joinTarget = owner;
			Note(std::format("joined lobby {}; host is {}", lobby, Redact::Alias(owner)));
		}

		void Handle(const JoinRequested& a_event)
		{
			JoinLobby(a_event.lobby);
		}

		std::uint32_t presenceUpdates = 0;

		void Handle(const PresenceUpdated& a_event)
		{
			++presenceUpdates;
			if (a_event.appId == FALLOUT4_APP_ID) {
				REX::INFO("Steam: rich presence from {} arrived", Redact::Alias(a_event.user));
			}
		}

		bool serversLost = false;  // a ServersLost came and no ServersBack since

		void Handle(const ServersLost& a_event)
		{
			serversLost = true;
			Note(std::format("our Steam lost its link to Steam's servers (result {}){}", a_event.result,
				lobby ? ": Steam drops our lobby with it" : ""));
		}

		// Back on Steam's servers: the lobby we held is gone (Steam dropped us from it with the link), so it is let go of here
		// too, and a host makes a new one in Frame and advertises it. Players already in the game stay: their links are
		// peer to peer, not the lobby's.
		void Handle(const ServersBack&)
		{
			if (!std::exchange(serversLost, false)) {
				return;
			}
			if (creatingLobby) {
				// Asked for around the loss: its answer may never come. Asked for again now (a late one is let go of).
				creatingLobby = false;
				nextLobbyAttempt = {};
			}
			if (!lobby) {
				Note("our Steam is back on Steam's servers");
				return;
			}
			const auto old = lobby;
			LeaveLobby();
			if (hosting) {
				nextLobbyAttempt = {};
				Note(std::format("our Steam is back on Steam's servers; lobby {} was lost with the link: hosting a new one", old));
			} else {
				Note(std::format("our Steam is back on Steam's servers; lobby {} was lost with the link (the game we joined goes on)", old));
			}
		}

		// The lobby a rich presence "connect" string (see AdvertiseLobby) points at, if it's one of ours.
		std::optional<SteamId> LobbyFromConnect(std::string_view a_connect)
		{
			constexpr auto PREFIX = "+f4mp_lobby "sv;
			const auto     start = a_connect.find(PREFIX);
			if (start == std::string_view::npos) {
				return std::nullopt;
			}
			std::uint64_t id = 0;
			const auto    digits = a_connect.substr(start + PREFIX.size());
			std::from_chars(digits.data(), digits.data() + digits.size(), id);
			return IsLobbyId(id) ? std::optional{ id } : std::nullopt;
		}

		void Handle(const ConnectRequested& a_event)
		{
			if (const auto id = LobbyFromConnect(a_event.connect)) {
				JoinLobby(*id);
			} else {
				Note("ignored a join request that names no lobby of ours");
			}
		}

		// Requests from players who may still be entering our lobby get another look for a while.
		constexpr auto                                 RECHECK_WINDOW = 10s;
		std::unordered_map<SteamId, Clock::time_point> undecided;

		bool MayConnect(SteamId a_user)
		{
			return hosting && a_user != 0 &&
			       (IsLobbyMember(a_user) || IsFriend(a_user));
		}

		// False: this one must go through the relays, and Steam couldn't be set to it. They aren't let in.
		bool Accept(SteamId a_user)
		{
			const bool relay = hostingRelay.ForJoiner(IsFriend(a_user));
			if (!SetRelayOnly(relay) && relay) {
				return false;
			}
			if (!relay) {
				direct.insert(a_user);
			}
			const auto identity = SteamApi::IdentityOf(a_user);
			api->AcceptSessionWithUser(api->messages, &identity);
			return true;
		}

		void Handle(const SessionFailed& a_event)
		{
			Note(std::format("Steam says the connection with {} failed (reason {})", Redact::Alias(a_event.with), a_event.reason));
		}

		void Handle(const SessionRequested& a_event)
		{
			// Only the host accepts connections: from players in its lobby and from Steam friends.
			// Players connecting to a host accept the host's replies implicitly by sending first.
			const bool may = MayConnect(a_event.user);
			const bool allowed = may && Accept(a_event.user);
			if (may) {
				undecided.erase(a_event.user);
			} else if (hosting && a_event.user != 0) {
				undecided.try_emplace(a_event.user, Clock::now() + RECHECK_WINDOW);
			}
			// Requests repeat (for every message while connecting to ourselves); report each user once.
			static std::set<std::pair<SteamId, bool>> reported;
			if (reported.insert({ a_event.user, allowed }).second) {
				Note(std::format("{} connection from {}", allowed ? "accepted" : "ignored", Redact::Alias(a_event.user)));
			}
		}

		void RecheckUndecided()
		{
			const auto now = Clock::now();
			std::erase_if(undecided, [&](const auto& a_entry) {
				if (MayConnect(a_entry.first)) {
					const bool accepted = Accept(a_entry.first);
					Note(std::format("{} connection from {}", accepted ? "accepted" : "ignored", Redact::Alias(a_entry.first)));
					return true;
				}
				return now >= a_entry.second;
			});
		}

		bool SetUp()
		{
			if (setUp) {
				return true;
			}
			if (!offFor.empty()) {
				return false;
			}
			api = SteamApi::Get();
			if (!oldGame.empty()) {
				if (!api && SteamApi::GivenUp()) {
					offFor = SteamApi::Unavailable();
				} else if (api && !HoldRelayOnly()) {
					offFor = "it could not be set to use its relays only, and without them the others could see our IP address";
				}
				if (!offFor.empty()) {
					api = nullptr;
					REX::WARN("Steam: off this run: {}", offFor);
					return false;
				}
			}
			if (!api) {
				// Said each time the reason changes: no library, the game not starting Steam... Looked at every few seconds
				// at most (finding out asks Steam's library whether Steam runs; this is asked many times a frame).
				static Clock::time_point nextWhy{};
				if (const auto now = Clock::now(); now >= nextWhy) {
					nextWhy = now + 10s;
					if (auto why = SteamApi::Unavailable(); why != lastUnavailable) {
						REX::INFO("Steam: not available yet: {}", why);
						lastUnavailable = std::move(why);
					}
				}
				return false;
			}
			api->RegisterCallback(&lobbyEnterCallback, SteamApi::kLobbyEnter);
			api->RegisterCallback(&lobbyJoinCallback, SteamApi::kGameLobbyJoinRequested);
			api->RegisterCallback(&richPresenceJoinCallback, SteamApi::kGameRichPresenceJoinRequested);
			api->RegisterCallback(&sessionRequestCallback, SteamApi::kSessionRequest);
			api->RegisterCallback(&presenceCallback, SteamApi::kFriendRichPresenceUpdate);
			api->RegisterCallback(&serversLostCallback, SteamApi::kSteamServersDisconnected);
			api->RegisterCallback(&serversBackCallback, SteamApi::kSteamServersConnected);
			api->RegisterCallback(&sessionFailedCallback, SteamApi::kSessionFailed);
			api->InitRelayNetworkAccess(api->utils);
			HoldLonger();
			setUp = true;
			BugReport::Note(PersonaName(), BugReport::Name::kOwn);  // taken out of the bug report (old logs named it)
			const auto overlay = Overlay();
			REX::INFO("Steam: ready ({}); app {}, overlay {}{}", Redact::Alias(LocalId()), api->steamUtils ? api->GetAppID(api->steamUtils) : 0,
				!overlay ? "unknown" : *overlay ? "in the game" : "not in the game yet",
				api->steamUtils && api->IsSteamRunningOnSteamDeck && api->IsSteamRunningOnSteamDeck(api->steamUtils) ? ", on a Steam Deck" : "");
			return true;
		}
	}

	void UseForOldGame(std::string_view a_version)
	{
		oldGame = a_version;
		SteamApi::UseOldLibrary();
	}

	void Frame()
	{
		if (!SetUp()) {
			return;
		}

		std::vector<Event> pending;
		{
			std::scoped_lock l{ eventLock };
			pending.swap(events);
		}
		for (const auto& event : pending) {
			std::visit([](const auto& a_event) { Handle(a_event); }, event);
		}
		RecheckUndecided();

		const auto now = Clock::now();
		if (lobby && !hosting && now >= nextOwnerLook) {
			nextOwnerLook = now + OWNER_AGAIN;
			if (LobbyRules::Inherited(hosting, lobby, api->GetLobbyOwner(api->matchmaking, lobby), LocalId())) {
				Note(std::format("lobby {} has lost its host: left (the game we joined goes on)", lobby));
				LeaveLobby();
			}
		}
		if (const auto asked = joining.Lobby(); joining.GiveUp(now)) {
			Note(std::format("no answer from Steam for lobby {} in {} s", asked, LobbyRules::Joining::ANSWER_WAIT.count()));
		}
		if (creatingLobby && Clock::now() - lobbyAskedAt >= LOBBY_ANSWER_WAIT) {
			creatingLobby = false;
			nextLobbyAttempt = {};
			Note(std::format("no answer to our lobby request in {} s: asking again", LOBBY_ANSWER_WAIT.count()));
		}
		if (hosting && !lobby && !creatingLobby && Clock::now() >= nextLobbyAttempt) {
			creatingLobby = true;
			lobbyAskedAt = Clock::now();
			api->CreateLobby(api->matchmaking, SteamApi::LOBBY_FRIENDS_ONLY, maxMembers);
		}
	}

	bool Available()
	{
		return SetUp();
	}

	std::string Unavailable()
	{
		return Available() ? std::string{} : !offFor.empty() ? offFor : SteamApi::Unavailable();
	}

	bool TakeRefusedJoin()
	{
		return std::exchange(refusedWhileHosting, false);
	}

	bool TakeFailedJoin()
	{
		return joining.TakeFailed();
	}

	std::optional<std::string> TakeOtherGame()
	{
		return std::exchange(otherGame, std::nullopt);
	}

	bool HoldRelayOnly()
	{
		if (!api || !api->SetConfigValue || !api->GetConfigValue) {
			return false;
		}
		const std::int32_t             off = SteamApi::ICE_DISABLE;
		const bool                     set = api->SetConfigValue(api->utils, SteamApi::CONFIG_ICE_ENABLE, SteamApi::CONFIG_SCOPE_GLOBAL, 0, SteamApi::CONFIG_TYPE_INT32, &off);
		SteamApi::OldLibrary::ReadBack back;
		back.size = sizeof(back.value);
		back.result = api->GetConfigValue(api->utils, SteamApi::CONFIG_ICE_ENABLE, SteamApi::CONFIG_SCOPE_GLOBAL, 0, &back.type, &back.value, &back.size);
		const bool holds = SteamApi::OldLibrary::RelayOnlyHolds(set, back);
		if (holds && !std::exchange(relayOnly, true)) {
			REX::INFO("Steam: new connections go through Steam's relays only: no IP address is told");
		}
		return holds;
	}

	SteamApi::SteamId LocalId()
	{
		return Available() ? api->GetSteamID(api->user) : 0;
	}

	std::string PersonaName()
	{
		const auto name = Available() ? api->GetPersonaName(api->friends) : nullptr;
		return name ? name : "";
	}

	std::string NameOf(SteamApi::SteamId a_id)
	{
		const auto name = Available() && a_id != 0 ? api->GetFriendPersonaName(api->friends, a_id) : nullptr;
		return name ? name : "";
	}

	void StartHosting(std::size_t a_maxPlayers, bool a_forceRelay)
	{
		hosting = true;
		hostingRelay.Start(a_forceRelay);
		if (a_forceRelay && Available()) {
			for (const auto user : std::set{ direct }) {
				CloseDirect(user);
			}
		}
		maxMembers = static_cast<int>(std::clamp<std::size_t>(a_maxPlayers, 2, 250));
		nextLobbyAttempt = {};
		if (Available() && lobby) {
			// We were in someone else's lobby.
			LeaveLobby();
		}
	}

	void StopHosting()
	{
		hosting = false;
		if (Available()) {
			LeaveLobby();
		}
	}

	std::optional<SteamApi::SteamId> TakeJoinTarget()
	{
		return std::exchange(joinTarget, std::nullopt);
	}

	bool Reach(SteamApi::SteamId a_host, bool a_forceRelay)
	{
		if (!Available()) {
			return true;  // no connection comes of it: SteamClient says why
		}
		const bool relay = RelayRule::ForHost(a_forceRelay, IsFriend(a_host));
		if (!SetRelayOnly(relay) && relay) {
			Note(std::format("not connecting to {}: they would be told our IP address", Redact::Alias(a_host)));
			return false;
		}
		if (relay) {
			CloseDirect(a_host);
		} else {
			direct.insert(a_host);
		}
		return true;
	}

	bool OpenInviteDialog()
	{
		if (!Available() || !lobby) {
			return false;
		}
		LogOverlay("an invite dialog was asked for");
		api->ActivateGameOverlayInviteDialog(api->friends, lobby);
		return true;
	}

	void Join(SteamApi::SteamId a_id)
	{
		if (!Available()) {
			return;
		}
		if (IsLobbyId(a_id)) {
			JoinLobby(a_id);
		} else if (IsUserId(a_id) && a_id != LocalId()) {
			joinTarget = a_id;
		}
	}

	void Leave()
	{
		if (Available() && !hosting) {
			LeaveLobby();
		}
	}

	bool LobbyOpen()
	{
		return hosting && lobby != 0;
	}

	namespace
	{
		// What Steam tells us about one friend.
		struct FriendInfo
		{
			SteamId       id = 0;
			std::string   name;
			int           state = 0;   // EPersonaState: 0 = offline
			std::uint64_t gameId = 0;  // 0 = not in a game (or not shared with us)
			SteamId       gameLobby = 0;
			std::string   connect;     // their "connect" rich presence
			SteamId       lobby = 0;   // the lobby they host, from either source
		};

		// Walks the friends list (immediate friends only) while a_each returns true.
		void ForEachFriend(const std::function<bool(const FriendInfo&)>& a_each)
		{
			if (!Available() || !api->GetFriendCount) {
				return;
			}
			const int count = api->GetFriendCount(api->friends, SteamApi::FRIEND_FLAG_IMMEDIATE);
			for (int i = 0; i < count; ++i) {
				FriendInfo info;
				info.id = api->GetFriendByIndex(api->friends, i, SteamApi::FRIEND_FLAG_IMMEDIATE);
				if (info.id == 0 || info.id == LocalId()) {
					continue;
				}
				const char* name = api->GetFriendPersonaName(api->friends, info.id);
				info.name = name && *name ? name : std::format("Friend {}", info.id);
				info.state = api->GetFriendPersonaState(api->friends, info.id);
				SteamApi::FriendGameInfo game{};
				if (api->GetFriendGamePlayed(api->friends, info.id, &game)) {
					info.gameId = game.gameId;
					info.gameLobby = game.lobby;
				}
				// Hosts advertise their lobby in their rich presence (what "Join Game" uses); Steam also
				// knows the lobby a friend in the same game is in, which covers a host whose presence
				// hasn't reached us (yet).
				const char* const connect = api->GetFriendRichPresence(api->friends, info.id, "connect");
				info.connect = connect ? connect : "";
				if (const auto fromPresence = LobbyFromConnect(info.connect)) {
					info.lobby = *fromPresence;
				} else if (info.gameId == FALLOUT4_APP_ID && IsLobbyId(info.gameLobby)) {
					info.lobby = info.gameLobby;
				}
				if (!a_each(info)) {
					return;
				}
			}
		}
	}

	FriendScan ScanFriends()
	{
		constexpr std::size_t MAX_LISTED = 12;  // the menu pages through them two or three at a time
		FriendScan            scan;
		ForEachFriend([&](const FriendInfo& a_friend) {
			++scan.friends;
			scan.online += a_friend.state != 0;
			scan.inGame += a_friend.gameId == FALLOUT4_APP_ID;
			if (a_friend.lobby != 0 && scan.hosting.size() < MAX_LISTED) {
				scan.hosting.push_back({ a_friend.id, a_friend.lobby, a_friend.name });
				BugReport::Note(a_friend.name, BugReport::Name::kFriend);  // shown on the join page: taken out of the bug report
			}
			// Online friends only, and only with sLogLevel = debug: the join page is the one place this runs.
			// By alias, never by name, and not what else they play: inF4 is what the join page's advice is about.
			if (a_friend.state != 0) {
				REX::DEBUG("Steam: friend {} state={} inF4={} gameLobby={} -> lobby={}", Redact::Alias(a_friend.id), a_friend.state,
					a_friend.gameId == FALLOUT4_APP_ID, a_friend.gameLobby, a_friend.lobby);
			}
			return true;
		});
		// The owner of the lobby we're in (joined through an invite or Join Game) hosts for sure,
		// whatever their presence says; "Join someone else" can still pick them again.
		if (lobby && !hosting && Available()) {
			const auto owner = api->GetLobbyOwner(api->matchmaking, lobby);
			if (owner != 0 && owner != LocalId() && std::ranges::none_of(scan.hosting, [&](const auto& a_host) { return a_host.id == owner; })) {
				auto name = NameOf(owner);
				scan.hosting.insert(scan.hosting.begin(), { owner, lobby, name.empty() ? std::format("Steam user {}", owner) : std::move(name) });
			}
		}
		REX::INFO("Steam: friends scanned: {} total, {} online, {} in Fallout 4, {} hosting", scan.friends, scan.online, scan.inGame, scan.hosting.size());
		return scan;
	}

	std::vector<JoinableFriend> JoinableFriends()
	{
		return ScanFriends().hosting;
	}

	std::size_t RefreshFriends()
	{
		std::size_t asked = 0;
		ForEachFriend([&](const FriendInfo& a_friend) {
			// Offline friends have nothing to tell; everyone else is asked (a host whose game details
			// are private shows as online with no game, so "in Fallout 4" would miss them).
			if (a_friend.state != 0) {
				api->RequestFriendRichPresence(api->friends, a_friend.id);
				++asked;
			}
			return true;
		});
		Note(std::format("asked {} friends for their rich presence", asked));
		return asked;
	}

	std::uint32_t PresenceUpdates()
	{
		return presenceUpdates;
	}

	std::string DescribeFriends()
	{
		if (!Available()) {
			return "steam=unavailable";
		}
		if (!api->GetFriendCount) {
			return "friends list: this Steam library lacks the friends functions";
		}
		// One line: the dev channel's reply is a line, so a second line never reaches the caller.
		// Every friend, raw, without the skips ForEachFriend makes, so a wrong count or flag shows.
		const int   count = api->GetFriendCount(api->friends, SteamApi::FRIEND_FLAG_IMMEDIATE);
		std::string out = std::format("presenceUpdates={} self={} count={} flags={} friends:", presenceUpdates, LocalId(), count, SteamApi::FRIEND_FLAG_IMMEDIATE);
		for (int i = 0; i < count; ++i) {
			const auto               id = api->GetFriendByIndex(api->friends, i, SteamApi::FRIEND_FLAG_IMMEDIATE);
			const char* const        name = api->GetFriendPersonaName(api->friends, id);
			const char* const        connect = api->GetFriendRichPresence(api->friends, id, "connect");
			const char* const        status = api->GetFriendRichPresence(api->friends, id, "status");
			SteamApi::FriendGameInfo game{};
			const bool               inGame = api->GetFriendGamePlayed(api->friends, id, &game);
			out += std::format(" | '{}' {} state={} inGame={} app={} gameLobby={} connect='{}' status='{}' lobby={}", name ? name : "", id,
				api->GetFriendPersonaState(api->friends, id), inGame, game.gameId, game.lobby, connect ? connect : "", status ? status : "",
				LobbyFromConnect(connect ? connect : "").value_or(game.gameId == FALLOUT4_APP_ID && IsLobbyId(game.lobby) ? game.lobby : 0));
		}
		return out;
	}

	namespace
	{
		// Sets one of Steam's numbers for every connection (none: Steam's own default again) and reads it back.
		std::optional<std::int32_t> SetForAll(int a_setting, std::optional<std::int32_t> a_value, std::string& a_error)
		{
			// (None given to Steam: its own default again, as isteamnetworkingutils.h has it.)
			if (!api->SetConfigValue(api->utils, a_setting, SteamApi::CONFIG_SCOPE_GLOBAL, 0, SteamApi::CONFIG_TYPE_INT32, a_value ? &*a_value : nullptr)) {
				a_error = "error: Steam didn't take it";
				return std::nullopt;
			}
			std::int32_t back = 0;
			int          type = 0;
			std::size_t  size = sizeof(back);
			if (api->GetConfigValue(api->utils, a_setting, SteamApi::CONFIG_SCOPE_GLOBAL, 0, &type, &back, &size) <= 0 || type != SteamApi::CONFIG_TYPE_INT32) {
				a_error = "error: set, but it did not read back";
				return std::nullopt;
			}
			return back;
		}

		// What is wrong with a developer command that sets kilobytes in Steam; empty if nothing.
		std::string WrongKilobytes(std::optional<std::int32_t> a_kilobytes)
		{
			if (!Available()) {
				return "error: Steam unavailable";
			}
			if (!api->SetConfigValue || !api->GetConfigValue) {
				return "error: this Steam library can't set it";
			}
			return a_kilobytes && (*a_kilobytes < 1 || *a_kilobytes > 512) ? "error: 1 to 512 KB, or default" : "";
		}

		std::optional<std::int32_t> Bytes(std::optional<std::int32_t> a_kilobytes) { return a_kilobytes ? std::optional{ *a_kilobytes * 1024 } : std::nullopt; }
	}

	std::string SetSendBuffer(std::optional<std::int32_t> a_kilobytes)
	{
		auto wrong = WrongKilobytes(a_kilobytes);
		if (!wrong.empty()) {
			return wrong;
		}
		const auto back = SetForAll(SteamApi::CONFIG_SEND_BUFFER, Bytes(a_kilobytes), wrong);
		if (!back) {
			return wrong;
		}
		REX::INFO("Steam: a developer command set what may wait for one player to {} bytes", *back);
		return std::format("sendBuffer={} bytes (a message larger than that never goes: see largest= in `net status`)", *back);
	}

	std::string SetSendRate(std::optional<std::int32_t> a_kilobytes)
	{
		auto wrong = WrongKilobytes(a_kilobytes);
		if (!wrong.empty()) {
			return wrong;
		}
		// The same for both, as steamnetworkingtypes.h asks.
		const auto lowest = SetForAll(SteamApi::CONFIG_SEND_RATE_MIN, Bytes(a_kilobytes), wrong);
		const auto highest = lowest ? SetForAll(SteamApi::CONFIG_SEND_RATE_MAX, Bytes(a_kilobytes), wrong) : std::nullopt;
		if (!highest) {
			return wrong;
		}
		REX::INFO("Steam: a developer command set what goes to one player to {} to {} bytes a second", *lowest, *highest);
		return std::format("sendRate={} to {} bytes a second", *lowest, *highest);
	}

	std::string Describe()
	{
		if (!Available()) {
			return "steam=unavailable";
		}
		// Our own rich presence, read back the way friends read it: shows whether the lobby is still
		// advertised (LeaveLobby clears it).
		const char* const ownConnect = api->GetFriendRichPresence ? api->GetFriendRichPresence(api->friends, LocalId(), "connect") : nullptr;
		const char* const ownStatus = api->GetFriendRichPresence ? api->GetFriendRichPresence(api->friends, LocalId(), "status") : nullptr;
		return std::format("steam={} name='{}' relay={} relayOnly={} hosting={} lobby={} members={} ownConnect='{}' ownStatus='{}' presenceUpdates={} callbacks={} last='{}'",
			LocalId(), PersonaName(), api->GetRelayNetworkStatus(api->utils, nullptr), relayOnly, hosting, lobby,
			lobby ? api->GetNumLobbyMembers(api->matchmaking, lobby) : 0, ownConnect ? ownConnect : "", ownStatus ? ownStatus : "", presenceUpdates,
			callbacksSeen.load(), lastEvent);
	}
}

namespace Steam
{
	std::string SelfTest(bool a_send)
	{
		if (!Available()) {
			return "error: Steam unavailable";
		}
		constexpr int CHANNEL = 9;
		const auto    identity = SteamApi::IdentityOf(LocalId());
		if (a_send) {
			constexpr char TEXT[] = "f4mp self test";
			const int      result = api->SendMessageToUser(api->messages, &identity, TEXT, sizeof(TEXT), SteamApi::SEND_RELIABLE, CHANNEL);
			return std::format("send result {}", result);
		}
		SteamApi::NetworkingMessage* messages[8];
		const int                    count = api->ReceiveMessagesOnChannel(api->messages, CHANNEL, messages, 8);
		std::string                  out = std::format("received {}", count);
		for (int i = 0; i < count; ++i) {
			out += std::format(" [{} bytes from {}]", messages[i]->size, SteamApi::SteamIdOf(messages[i]->peer));
			api->ReleaseMessage(messages[i]);
		}
		return out;
	}
}
