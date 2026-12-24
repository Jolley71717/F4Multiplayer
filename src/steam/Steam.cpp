#include "steam/Steam.h"

#include "BugReport.h"
#include "Redact.h"
#include "Text.h"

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
		constexpr auto LOBBY_KEY = "f4mp";  // every lobby of ours has it, listed or not
		static_assert(SessionListing::KEY_FORMAT == LOBBY_KEY && SessionListing::FORMAT == "1");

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
		// The answer to our search for listed games.
		struct GamesFound
		{
			std::uint64_t call;
			std::uint32_t count;
			bool          failed;
		};
		using Event = std::variant<GamesFound, LobbyEntered, JoinRequested, ConnectRequested, SessionRequested, PresenceUpdated, ServersLost, ServersBack>;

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

		// Registered for each search (RegisterCallResult), not for good as the callbacks are.
		class SearchAnswer final : public SteamApi::CallbackBase
		{
		public:
			SearchAnswer() { callbackId = SteamApi::kLobbyMatchList; }

			void Run(void* a_param) override { Run(a_param, false, 0); }
			void Run(void* a_param, bool a_ioFailure, std::uint64_t a_call) override
			{
				++callbacksSeen;
				const bool failed = a_ioFailure || !a_param;
				Push(GamesFound{ a_call, failed ? 0 : static_cast<const SteamApi::LobbyMatchList*>(a_param)->count, failed });
			}
			int GetCallbackSizeBytes() override { return sizeof(SteamApi::LobbyMatchList); }
		};
		SearchAnswer searchAnswer;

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

		std::optional<SteamId> joinTarget;
		std::string            lastEvent;

		// Listed for anyone to find: what the lobby is to show, and how far it is with that.
		std::optional<LobbyRules::Texts> listing;
		LobbyRules::Publisher            publisher;

		constexpr auto    FRIENDS_AGAIN = 5s;  // how often those who connected are looked at again
		FriendBook        friendBook;
		Clock::time_point nextFriendLook{};
		constexpr auto    OWNER_AGAIN = 1s;  // how often a joined lobby is looked at for its host
		Clock::time_point nextOwnerLook{};

		// Every connection made from now on goes through Valve's relays only (a_on), or as the player chose in Steam.
		bool relayOnly = false;
		bool SetRelayOnly(bool a_on)
		{
			if (relayOnly == a_on) {
				return true;
			}
			const std::int32_t value = a_on ? SteamApi::ICE_DISABLE : SteamApi::ICE_DEFAULT;
			if (!api || !api->RequestLobbyList ||
				!api->SetConfigValue(api->utils, SteamApi::CONFIG_ICE_ENABLE, SteamApi::CONFIG_SCOPE_GLOBAL, 0, SteamApi::CONFIG_TYPE_INT32, &value)) {
				REX::WARN("Steam: connections could not be set to {}", a_on ? "relays only" : "Steam's own choice again");
				return false;
			}
			relayOnly = a_on;
			REX::INFO("Steam: new connections go {}", a_on ? "through Steam's relays only: no address is told" : "as Steam chooses again");
			return true;
		}

		// The search for listed games. Steam's own limit for an answer is 20 s.
		constexpr auto                 SEARCH_ANSWER_WAIT = 25s;
		SessionListing::SearchPace     searchPace;
		SearchResult                   found;
		std::uint64_t                  searchCall = 0;
		std::string                    searchFormat;
		Clock::time_point              searchedAt{};

		bool IsLobbyId(SteamId a_id) { return ((a_id >> 52) & 0xF) == 8; }  // k_EAccountTypeChat
		bool IsUserId(SteamId a_id) { return ((a_id >> 52) & 0xF) == 1; }   // k_EAccountTypeIndividual

		void Note(std::string a_text)
		{
			REX::INFO("Steam: {}", a_text);
			lastEvent = std::move(a_text);
		}

		bool CloseLobby() { return api->SetLobbyType(api->matchmaking, lobby, SteamApi::LOBBY_FRIENDS_ONLY); }

		void EraseListing()
		{
			for (const auto& [key, text] : SessionListing::Write({})) {
				if (key != LOBBY_KEY) {  // a friends-only lobby has that one too
					api->DeleteLobbyData(api->matchmaking, lobby, key.c_str());
				} else {
					api->SetLobbyData(api->matchmaking, lobby, key.c_str(), text.c_str());  // a test listing's was another
				}
			}
		}

		void LeaveLobby()
		{
			if (lobby) {
				for (const auto step : publisher.Leaving(lobby)) {
					if (step == LobbyRules::Publisher::Step::kClose) {
						const bool closed = CloseLobby();
						Note(std::format("lobby {} is let go of, listed no longer{}", lobby, closed ? "" : ": Steam refused to close it"));
					} else {
						EraseListing();
					}
				}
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

		bool IsFriend(SteamId a_user) { return api->GetFriendRelationship(api->friends, a_user) == SteamApi::FRIEND_RELATIONSHIP_FRIEND; }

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

		// a_listed: one a search found. Its host is a stranger, who isn't told our address.
		void JoinLobby(SteamId a_lobby, bool a_listed = false)
		{
			if (a_lobby == lobby) {
				return;
			}
			if (hosting) {
				Note("can't join another game while hosting (Stop hosting first)");
				refusedWhileHosting = true;  // the player is told (Session), not only the log
				return;
			}
			if (!SetRelayOnly(a_listed) && a_listed) {
				Note("can't join a listed game: this Steam library can't keep our address from its host");
				return;
			}
			joining.Asked(a_lobby, Clock::now());
			api->JoinLobby(api->matchmaking, a_lobby);
			Note(std::format("joining lobby {}", a_lobby));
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
				api->SetLobbyData(api->matchmaking, lobby, LOBBY_KEY, "1");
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
					api->SetLobbyData(api->matchmaking, lobby, LOBBY_KEY, "1");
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

			if (lobby) {
				api->LeaveLobby(api->matchmaking, lobby);
			}
			lobby = a_event.lobby;
			// A friend's "Join Game" can lead to a stranger's game too: no address is told to a host who is no friend of ours.
			if (!IsFriend(owner)) {
				SetRelayOnly(true);
			}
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

		// Whoever may is noted as a friend or not first: the server asks as soon as they connect.
		bool MayConnect(SteamId a_user)
		{
			if (!hosting || a_user == 0) {
				return false;
			}
			const bool isFriend = IsFriend(a_user);
			if (!isFriend && !IsLobbyMember(a_user)) {
				return false;
			}
			friendBook.Note(a_user, isFriend);
			return true;
		}

		void Handle(const GamesFound& a_event)
		{
			if (found.state != SearchResult::State::kSearching || (a_event.call != 0 && a_event.call != searchCall)) {
				return;  // given up on, or an older search's
			}
			if (a_event.failed) {
				found.state = SearchResult::State::kFailed;
				Note("the search for games failed");
				return;
			}
			const auto                                                     count = (std::min)(a_event.count, static_cast<std::uint32_t>(SessionListing::MAX_FOUND));
			std::vector<std::pair<std::uint64_t, SessionListing::Listing>> games;
			for (std::uint32_t i = 0; i < count; ++i) {
				const auto id = api->GetLobbyByIndex(api->matchmaking, static_cast<int>(i));
				if (!IsLobbyId(id) || id == lobby) {
					continue;
				}
				if (auto game = SessionListing::Read([&](std::string_view a_key) {
						const auto text = api->GetLobbyData(api->matchmaking, id, std::string{ a_key }.c_str());
						return std::string{ text ? text : "" };
					}, searchFormat)) {
					games.emplace_back(id, std::move(*game));
				}
			}
			found.games = SessionListing::Ordered(games, *VersionCheck::Parse(VersionCheck::OWN));
			found.state = SearchResult::State::kDone;
			Note(std::format("the search found {} games, {} of them readable", count, found.games.size()));
		}

		// The lobby made public or for friends only, and its listing written, as LobbyRules::Publisher says.
		void PublishListing()
		{
			using Step = LobbyRules::Publisher::Step;
			const auto now = Clock::now();
			for (int i = 0; i < 4; ++i) {
				const auto step = publisher.Next(hosting ? lobby : 0, listing, now);
				bool       ok = true;
				switch (step) {
				case Step::kNone:
					return;
				case Step::kWrite:
					for (const auto& [key, text] : *listing) {
						ok = api->SetLobbyData(api->matchmaking, lobby, key.c_str(), text.c_str()) && ok;
					}
					break;
				case Step::kOpen:
					ok = api->SetLobbyMemberLimit(api->matchmaking, lobby, LobbyRules::PUBLIC_MEMBERS) &&
					     api->SetLobbyType(api->matchmaking, lobby, SteamApi::LOBBY_PUBLIC);
					break;
				case Step::kClose:
					ok = CloseLobby();
					break;
				case Step::kErase:
					EraseListing();
					break;
				}
				publisher.Done(step, ok, listing, now);
				if (!ok || step == Step::kOpen || step == Step::kClose) {
					Note(std::format("{} lobby {}{}", step == Step::kOpen ? "listing for anyone to find:" : step == Step::kClose ? "listed no longer, friends only:" : "writing the listing of", lobby,
						ok ? "" : ": Steam refused, trying again"));
				}
			}
		}

		void Accept(SteamId a_user)
		{
			const auto identity = SteamApi::IdentityOf(a_user);
			api->AcceptSessionWithUser(api->messages, &identity);
		}

		void Handle(const SessionRequested& a_event)
		{
			// Only the host accepts connections: from players in its lobby and from Steam friends.
			// Players connecting to a host accept the host's replies implicitly by sending first.
			const bool allowed = MayConnect(a_event.user);
			if (allowed) {
				Accept(a_event.user);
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
					Accept(a_entry.first);
					Note(std::format("accepted connection from {}", Redact::Alias(a_entry.first)));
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
			api = SteamApi::Get();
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
			api->InitRelayNetworkAccess(api->utils);
			setUp = true;
			BugReport::Note(PersonaName(), BugReport::Name::kOwn);  // taken out of the bug report (old logs named it)
			const auto overlay = Overlay();
			REX::INFO("Steam: ready ({}); app {}, overlay {}{}", Redact::Alias(LocalId()), api->steamUtils ? api->GetAppID(api->steamUtils) : 0,
				!overlay ? "unknown" : *overlay ? "in the game" : "not in the game yet",
				api->steamUtils && api->IsSteamRunningOnSteamDeck && api->IsSteamRunningOnSteamDeck(api->steamUtils) ? ", on a Steam Deck" : "");
			return true;
		}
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
		const auto now = Clock::now();
		if (hosting && now >= nextFriendLook) {
			nextFriendLook = now + FRIENDS_AGAIN;  // before anyone new is let through below
			for (const auto account : friendBook.Accounts()) {
				friendBook.Note(account, IsFriend(account));
			}
		}
		RecheckUndecided();
		PublishListing();
		if (lobby && !hosting && now >= nextOwnerLook) {
			nextOwnerLook = now + OWNER_AGAIN;
			if (LobbyRules::Inherited(hosting, lobby, api->GetLobbyOwner(api->matchmaking, lobby), LocalId())) {
				if (api->RequestLobbyList) {
					CloseLobby();
					EraseListing();
				}
				Note(std::format("lobby {} has lost its host: closed and left (the game we joined goes on)", lobby));
				LeaveLobby();
			}
		}
		if (found.state == SearchResult::State::kSearching && now - searchedAt >= SEARCH_ANSWER_WAIT) {
			found.state = SearchResult::State::kFailed;
			Note("no answer to the search for games");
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
		return Available() ? std::string{} : SteamApi::Unavailable();
	}

	bool TakeRefusedJoin()
	{
		return std::exchange(refusedWhileHosting, false);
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

	void StartHosting(std::size_t a_maxPlayers)
	{
		hosting = true;
		listing.reset();
		maxMembers = static_cast<int>(std::clamp<std::size_t>(a_maxPlayers, 2, 250));
		nextLobbyAttempt = {};
		if (Available() && lobby) {
			// We were in someone else's lobby.
			LeaveLobby();
		}
		SetRelayOnly(false);  // until the game is listed (AllowListing)
	}

	void StopHosting()
	{
		hosting = false;
		listing.reset();
		if (Available()) {
			LeaveLobby();
			SetRelayOnly(false);
		}
	}

	const FriendBook& Friends()
	{
		return friendBook;
	}

	bool AllowListing()
	{
		return Available() && hosting && api->RequestLobbyList && SetRelayOnly(true);
	}

	void SetListing(std::optional<LobbyRules::Texts> a_texts)
	{
		listing = hosting && relayOnly ? std::move(a_texts) : std::nullopt;
	}

	bool Search(std::string a_format)
	{
		if (!Available() || !api->RequestLobbyList || found.state == SearchResult::State::kSearching || !searchPace.Take(Clock::now())) {
			return false;
		}
		api->AddRequestLobbyListStringFilter(api->matchmaking, LOBBY_KEY, a_format.c_str(), SteamApi::LOBBY_COMPARE_EQUAL);
		api->AddRequestLobbyListDistanceFilter(api->matchmaking, SteamApi::LOBBY_DISTANCE_WORLDWIDE);
		api->AddRequestLobbyListResultCountFilter(api->matchmaking, static_cast<int>(SessionListing::MAX_FOUND));
		searchCall = api->RequestLobbyList(api->matchmaking);
		searchedAt = Clock::now();
		searchFormat = std::move(a_format);
		if (searchCall == 0) {
			found.state = SearchResult::State::kFailed;
			return false;
		}
		found.state = SearchResult::State::kSearching;
		api->RegisterCallResult(&searchAnswer, searchCall);
		return true;
	}

	std::chrono::milliseconds SearchWait()
	{
		return std::chrono::ceil<std::chrono::milliseconds>(searchPace.Wait(Clock::now()));
	}

	const SearchResult& Found()
	{
		return found;
	}

	bool JoinListed(SteamApi::SteamId a_lobby)
	{
		if (!Available() || hosting || std::ranges::none_of(found.games, [&](const auto& a_game) { return a_game.id == a_lobby; })) {
			return false;
		}
		JoinLobby(a_lobby, true);
		return joining.Lobby() == a_lobby || lobby == a_lobby;
	}

	std::optional<SteamApi::SteamId> TakeJoinTarget()
	{
		return std::exchange(joinTarget, std::nullopt);
	}

	bool TakeFailedJoin()
	{
		return joining.TakeFailed();
	}

	bool IsFriendsGame(SteamApi::SteamId a_host)
	{
		return Available() && IsFriend(a_host);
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
			SetRelayOnly(false);
			joinTarget = a_id;
		}
	}

	void Leave()
	{
		if (Available() && !hosting) {
			LeaveLobby();
			SetRelayOnly(false);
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

	std::string Describe()
	{
		if (!Available()) {
			return "steam=unavailable";
		}
		// Our own rich presence, read back the way friends read it: shows whether the lobby is still
		// advertised (LeaveLobby clears it).
		const char* const ownConnect = api->GetFriendRichPresence ? api->GetFriendRichPresence(api->friends, LocalId(), "connect") : nullptr;
		const char* const ownStatus = api->GetFriendRichPresence ? api->GetFriendRichPresence(api->friends, LocalId(), "status") : nullptr;
		return std::format("steam={} name='{}' relay={} hosting={} lobby={} members={} ownConnect='{}' ownStatus='{}' presenceUpdates={} callbacks={} last='{}'",
			LocalId(), PersonaName(), api->GetRelayNetworkStatus(api->utils, nullptr), hosting, lobby,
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
