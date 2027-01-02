#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// The parts of the Steamworks flat API we use, resolved at runtime from the game's own
// steam_api64.dll (we ship no Steam files). Types are declared here to match the Steamworks ABI
// (8-byte packing on Windows).
namespace SteamApi
{
	using SteamId = std::uint64_t;

#pragma pack(push, 8)
	struct NetworkingIdentity
	{
		std::int32_t type = 0;
		std::int32_t size = 0;
		union
		{
			std::uint64_t steamId64;
			char          raw[128];
		};
	};
	static_assert(sizeof(NetworkingIdentity) == 136);

	struct NetworkingMessage
	{
		void*              data;
		std::int32_t       size;
		std::uint32_t      connection;
		NetworkingIdentity peer;
		std::int64_t       connectionUserData;
		std::int64_t       timeReceived;
		std::int64_t       messageNumber;
		void*              freeData;
		void*              release;
		std::int32_t       channel;
		std::int32_t       flags;
		std::int64_t       userData;
		std::uint16_t      lane;
	};
	static_assert(offsetof(NetworkingMessage, channel) == 192);

	// Callback payloads.
	struct LobbyEnter  // 504
	{
		std::uint64_t lobby;
		std::uint32_t chatPermissions;
		bool          locked;
		std::uint32_t response;  // 1 = success
	};
	static_assert(sizeof(LobbyEnter) == 24);

	struct SteamServersDisconnected  // 103 (SteamServersConnected, 101, carries nothing)
	{
		std::int32_t result;  // EResult
	};
	static_assert(sizeof(SteamServersDisconnected) == 4);

	struct LobbyChatUpdate  // 506
	{
		std::uint64_t lobby;
		std::uint64_t userChanged;
		std::uint64_t makingChange;
		std::uint32_t stateChange;
	};

	struct GameLobbyJoinRequested  // 333
	{
		std::uint64_t lobby;
		std::uint64_t friendId;
	};

	struct GameRichPresenceJoinRequested  // 337
	{
		std::uint64_t friendId;
		char          connect[256];
	};

	struct SessionRequest  // 1251
	{
		NetworkingIdentity remote;
	};

	struct FriendRichPresenceUpdate  // 336
	{
		std::uint64_t friendId;
		std::uint32_t appId;
	};
	static_assert(sizeof(FriendRichPresenceUpdate) == 16);

	// FriendGameInfo_t: what a friend is playing, and the lobby they're in (0 = none).
	struct FriendGameInfo
	{
		std::uint64_t gameId;  // CGameID; a plain Steam app is its app ID in the low 32 bits
		std::uint32_t gameIp;
		std::uint16_t gamePort;
		std::uint16_t queryPort;
		std::uint64_t lobby;
	};
	static_assert(sizeof(FriendGameInfo) == 24);
#pragma pack(pop)

	// Matches CCallbackBase. Both Run overloads do the same thing, so their vtable order doesn't matter.
	class CallbackBase
	{
	public:
		virtual void Run(void* a_param) = 0;
		virtual void Run(void* a_param, bool a_ioFailure, std::uint64_t a_call) = 0;
		virtual int  GetCallbackSizeBytes() = 0;

	protected:
		std::uint8_t flags = 0;
		int          callbackId = 0;
	};

	enum Callback : int
	{
		kSteamServersConnected = 101,
		kSteamServersDisconnected = 103,
		kGameLobbyJoinRequested = 333,
		kFriendRichPresenceUpdate = 336,
		kGameRichPresenceJoinRequested = 337,
		kLobbyEnter = 504,
		kLobbyChatUpdate = 506,
		kSessionRequest = 1251,
		kSessionFailed = 1252,
	};

	// Two of Steam's answers to a message (k_EResultOK, k_EResultLimitExceeded: more waits for that player than it lets).
	constexpr int RESULT_OK = 1;
	constexpr int RESULT_LIMIT_EXCEEDED = 25;

	// Send flags.
	constexpr int SEND_UNRELIABLE = 0;
	constexpr int SEND_NO_NAGLE = 1;
	constexpr int SEND_RELIABLE = 8;
	constexpr int SEND_AUTO_RESTART_BROKEN_SESSION = 32;

	constexpr int LOBBY_FRIENDS_ONLY = 1;
	constexpr int FRIEND_RELATIONSHIP_FRIEND = 3;
	constexpr int FRIEND_FLAG_IMMEDIATE = 4;  // "regular" friends, for GetFriendCount/GetFriendByIndex
	constexpr int RELAY_AVAILABLE = 100;
	// Which of our addresses a peer may be told (k_ESteamNetworkingConfig_P2P_Transport_ICE_Enable): none, so that all goes
	// through Valve's relays, or as the player's own Steam settings say.
	constexpr int          CONFIG_ICE_ENABLE = 104;
	// What a connection may have waiting to go out, in bytes, and how much it sends a second at least and at most
	// (k_ESteamNetworkingConfig_SendBufferSize, _SendRateMin, _SendRateMax in Valve's steamnetworkingtypes.h). Read for
	// the log, and their defaults are kept: only a developer command sets the first (Steam::SetSendBuffer). Valve's own words there: the two rates do anything only when set to the same value.
	constexpr int          CONFIG_SEND_BUFFER = 9;
	constexpr int          CONFIG_SEND_RATE_MIN = 10;
	constexpr int          CONFIG_SEND_RATE_MAX = 11;
	// How long a connection that was up may hear nothing before Steam gives it up, in milliseconds
	// (k_ESteamNetworkingConfig_TimeoutConnected, 10 s by itself).
	constexpr int          CONFIG_TIMEOUT_CONNECTED = 25;
	constexpr int          CONFIG_SCOPE_GLOBAL = 1;
	constexpr int          CONFIG_TYPE_INT32 = 1;
	constexpr std::int32_t ICE_DISABLE = 0;
	constexpr std::int32_t ICE_DEFAULT = -1;

	// SteamNetConnectionRealTimeStatus_t (steamnetworkingtypes.h; SteamNetworkingQuickConnectionStatus before it, the same to
	// here), as far as it is read, with room to spare for what a later Steam library may add to it.
	struct ConnectionStatus
	{
		int           state = 0;  // ESteamNetworkingConnectionState: 3 = connected
		int           ping = 0;
		float         qualityLocal = 0.0f, qualityRemote = 0.0f;
		float         outPackets = 0.0f, outBytes = 0.0f, inPackets = 0.0f, inBytes = 0.0f;  // a second
		int           sendRate = 0;
		int           pendingUnreliable = 0;
		int           pendingReliable = 0;      // bytes not on the wire yet, or to be sent again
		int           sentUnackedReliable = 0;  // bytes on the wire, not acknowledged
		std::int64_t  queueTime = 0;
		std::uint32_t rest[64]{};
	};
	static_assert(offsetof(ConnectionStatus, pendingReliable) == 40);
	static_assert(offsetof(ConnectionStatus, sentUnackedReliable) == 44);
	static_assert(offsetof(ConnectionStatus, queueTime) == 48);
	constexpr int CONNECTION_CONNECTED = 3;

	// SteamNetConnectionInfo_t (steamnetworkingtypes.h), as far as it is read.
	struct ConnectionInfo
	{
		NetworkingIdentity remote;
		std::uint8_t       unread[40]{};  // user data, listen socket, address, data centers
		int                state = 0;
		int                endReason = 0;      // ESteamNetConnectionEnd
		char               endDebug[128]{};
		char               description[128]{};  // "#<number of the connection> ...", then whom it is with: only the number is ever shown
		std::uint32_t      rest[64]{};
	};
	static_assert(offsetof(ConnectionInfo, state) == 176);
	static_assert(offsetof(ConnectionInfo, description) == 312);
	static_assert(sizeof(ConnectionInfo) == 696);

	struct Api
	{
		void* user = nullptr;
		void* friends = nullptr;
		void* matchmaking = nullptr;
		void* messages = nullptr;
		void* utils = nullptr;

		SteamId (*GetSteamID)(void*) = nullptr;
		const char* (*GetPersonaName)(void*) = nullptr;
		const char* (*GetFriendPersonaName)(void*, SteamId) = nullptr;
		int (*GetFriendRelationship)(void*, SteamId) = nullptr;
		bool (*SetRichPresence)(void*, const char*, const char*) = nullptr;
		void (*ClearRichPresence)(void*) = nullptr;
		void (*ActivateGameOverlayInviteDialog)(void*, SteamId) = nullptr;

		std::uint64_t (*CreateLobby)(void*, int, int) = nullptr;
		std::uint64_t (*JoinLobby)(void*, SteamId) = nullptr;
		void (*LeaveLobby)(void*, SteamId) = nullptr;
		bool (*SetLobbyData)(void*, SteamId, const char*, const char*) = nullptr;
		const char* (*GetLobbyData)(void*, SteamId, const char*) = nullptr;
		SteamId (*GetLobbyOwner)(void*, SteamId) = nullptr;
		int (*GetNumLobbyMembers)(void*, SteamId) = nullptr;
		SteamId (*GetLobbyMemberByIndex)(void*, SteamId, int) = nullptr;

		int (*SendMessageToUser)(void*, const NetworkingIdentity*, const void*, std::uint32_t, int, int) = nullptr;
		int (*ReceiveMessagesOnChannel)(void*, int, NetworkingMessage**, int) = nullptr;
		bool (*AcceptSessionWithUser)(void*, const NetworkingIdentity*) = nullptr;
		bool (*CloseSessionWithUser)(void*, const NetworkingIdentity*) = nullptr;
		void (*ReleaseMessage)(NetworkingMessage*) = nullptr;
		// Optional: nullptr if this Steam library lacks it. The last two may be null.
		int (*GetSessionConnectionInfo)(void*, const NetworkingIdentity*, ConnectionInfo*, ConnectionStatus*) = nullptr;

		void (*InitRelayNetworkAccess)(void*) = nullptr;
		int (*GetRelayNetworkStatus)(void*, void*) = nullptr;
		// Optional: nullptr if this Steam library lacks it. Then no connection that must hide our address is made.
		bool (*SetConfigValue)(void*, int, int, std::intptr_t, int, const void*) = nullptr;

		// Optional: nullptr if this Steam library lacks it. On old Fallout 4 (OldLibrary.h) the relay-only rule is read back with
		// it each time it is set; elsewhere it only tells the log what Steam's limits are.
		int (*GetConfigValue)(void*, int, int, std::intptr_t, int*, void*, std::size_t*) = nullptr;

		void (*RegisterCallback)(CallbackBase*, int) = nullptr;
		void (*UnregisterCallback)(CallbackBase*) = nullptr;

		// Voice (optional: nullptr if this Steam library lacks them). Results are EVoiceResult.
		void (*StartVoiceRecording)(void*) = nullptr;
		void (*StopVoiceRecording)(void*) = nullptr;
		int (*GetAvailableVoice)(void*, std::uint32_t*, std::uint32_t*, std::uint32_t) = nullptr;
		int (*GetVoice)(void*, bool, void*, std::uint32_t, std::uint32_t*, bool, void*, std::uint32_t, std::uint32_t*, std::uint32_t) = nullptr;
		int (*DecompressVoice)(void*, const void*, std::uint32_t, void*, std::uint32_t, std::uint32_t*, std::uint32_t) = nullptr;
		void (*SetInGameVoiceSpeaking)(void*, SteamId, bool) = nullptr;

		// The friends list, for the in-game menu's "join a friend" page (optional: nullptr if this
		// Steam library lacks them; the page then only offers the configured address).
		int (*GetFriendCount)(void*, int) = nullptr;
		SteamId (*GetFriendByIndex)(void*, int, int) = nullptr;
		int (*GetFriendPersonaState)(void*, SteamId) = nullptr;  // EPersonaState: 0 = offline
		const char* (*GetFriendRichPresence)(void*, SteamId, const char*) = nullptr;
		// Asks Steam for a friend's rich presence; it arrives through FriendRichPresenceUpdate.
		void (*RequestFriendRichPresence)(void*, SteamId) = nullptr;
		bool (*GetFriendGamePlayed)(void*, SteamId, FriendGameInfo*) = nullptr;

		// This player's achievements, for the log (optional: userStats is nullptr if this Steam library
		// lacks them). The game asks Steam for them at startup; until they arrive, every call fails.
		void* userStats = nullptr;
		bool (*GetAchievementAndUnlockTime)(void*, const char*, bool*, std::uint32_t*) = nullptr;

		// For the log: the app id Steam runs the game as, whether its overlay is in the game (the overlay's invite
		// dialog and Shift+Tab need it; a game not started by Steam, on Linux, has none), and the Steam Deck.
		// Optional: steamUtils is nullptr if this Steam library lacks them.
		void* steamUtils = nullptr;
		std::uint32_t (*GetAppID)(void*) = nullptr;
		bool (*IsOverlayEnabled)(void*) = nullptr;
		bool (*IsSteamRunningOnSteamDeck)(void*) = nullptr;
	};

	constexpr int VOICE_OK = 0;
	constexpr int VOICE_NO_DATA = 3;

	// The game is old Fallout 4: its library's own names are asked for, and the Steam client for what that library lacks
	// (OldLibrary.h). Before the first Get.
	void UseOldLibrary();

	// On old Fallout 4: something is missing, so Get gives nullptr for the rest of the run (Unavailable says what).
	[[nodiscard]] bool GivenUp();

	// Resolves everything once Steam is running in the game. Returns nullptr until then (or if this
	// game's Steam library lacks something we need). Call from the main thread; the returned table
	// never changes afterwards, and the networking functions may then be used from any thread.
	const Api* Get();

	// The resolved table, or nullptr if Get() hasn't succeeded yet. Safe from any thread.
	const Api* Loaded();

	// Why the last Get() returned nullptr, for the log ("" once it has succeeded). Main thread, like Get.
	[[nodiscard]] std::string Unavailable();

	[[nodiscard]] inline NetworkingIdentity IdentityOf(SteamId a_id)
	{
		NetworkingIdentity identity;
		identity.type = 16;  // k_ESteamNetworkingIdentityType_SteamID
		identity.size = sizeof(std::uint64_t);
		identity.steamId64 = a_id;
		return identity;
	}

	[[nodiscard]] inline SteamId SteamIdOf(const NetworkingIdentity& a_identity)
	{
		return a_identity.type == 16 ? a_identity.steamId64 : 0;
	}
}
