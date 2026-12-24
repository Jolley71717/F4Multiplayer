#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// What a host's Steam lobby and connections do while the game is listed for anyone to find (common/SessionListing.h). Free of
// Steam and of the game, so the tests run all of it; Steam.cpp and SteamTransport.cpp do what is decided here.

// Which accounts are friends of the host's. Steam is asked on the main thread (Steam.cpp), the server asks on its own
// (SteamServerTransport::IsFriend). An account nobody noted is no friend.
class FriendBook
{
public:
	static constexpr std::size_t MAX_ACCOUNTS = 4096;  // strangers are forgotten past it, friends never

	void Note(std::uint64_t a_account, bool a_friend)
	{
		std::scoped_lock l{ lock };
		if (const auto it = accounts.find(a_account); it != accounts.end()) {
			it->second = a_friend;
			return;
		}
		if (accounts.size() >= MAX_ACCOUNTS) {
			std::erase_if(accounts, [](const auto& a_entry) { return !a_entry.second; });
		}
		accounts.emplace(a_account, a_friend);
	}

	[[nodiscard]] bool IsFriend(std::uint64_t a_account) const
	{
		std::scoped_lock l{ lock };
		const auto       it = accounts.find(a_account);
		return it != accounts.end() && it->second;
	}

	// Everyone noted: asked about again now and then, as friendships come and go while the game runs.
	[[nodiscard]] std::vector<std::uint64_t> Accounts() const
	{
		std::scoped_lock           l{ lock };
		std::vector<std::uint64_t> out;
		out.reserve(accounts.size());
		for (const auto& [account, isFriend] : accounts) {
			out.push_back(account);
		}
		return out;
	}

private:
	mutable std::mutex                      lock;
	std::unordered_map<std::uint64_t, bool> accounts;
};

namespace LobbyRules
{
	// The host's Steam connections, friends and strangers counted apart, so that no number of strangers keeps a friend out.
	// Each may be a few more than the session has players: a full server can still say so, and strangers wait for the host's
	// word (as many as the host's game is shown: Protocol::MAX_WAITING_SENT).
	inline constexpr std::size_t FRIEND_ROOM = 2;
	inline constexpr std::size_t STRANGER_ROOM = 8;

	// Whether one more friend (or stranger) may connect, a_connected of the same kind being there already.
	[[nodiscard]] constexpr bool TakesConnection(std::size_t a_connected, std::size_t a_maxPlayers, bool a_friend)
	{
		return a_connected < a_maxPlayers + (a_friend ? FRIEND_ROOM : STRANGER_ROOM);
	}

	// A public lobby holds as many as Steam allows: nobody can be sent away from one, and one that strangers filled would keep
	// the host's friends out. Who plays is the server's to say.
	inline constexpr int PUBLIC_MEMBERS = 250;

	// A lobby's data: texts under keys (SessionListing::Write).
	using Texts = std::vector<std::pair<std::string, std::string>>;

	// A game that joined a_lobby (doesn't host) and finds itself its owner: the host is gone from it, by a crash or a lost link
	// to Steam, without having closed it. It is closed and left: who would join it finds nobody hosting. a_owner 0: not known.
	[[nodiscard]] constexpr bool Inherited(bool a_hosting, std::uint64_t a_lobby, std::uint64_t a_owner, std::uint64_t a_self)
	{
		return !a_hosting && a_lobby != 0 && a_owner != 0 && a_owner == a_self;
	}

	// Whether Steam names an owner of a lobby who isn't us. a_owner 0: not known, which is said of a lobby just made too.
	[[nodiscard]] constexpr bool SomebodyElses(std::uint64_t a_owner, std::uint64_t a_self)
	{
		return a_owner != 0 && a_owner != a_self;
	}

	// The lobby our player asked to join, until Steam answers. Steam turns down one that is gone, full or closed, and may not
	// answer at all: the player is told either way, once (Failed).
	class Joining
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr std::chrono::seconds ANSWER_WAIT{ 20 };

		void Asked(std::uint64_t a_lobby, Clock::time_point a_now)  // instead of one asked for before
		{
			lobby = a_lobby;
			asked = a_now;
			failed = false;
		}

		[[nodiscard]] std::uint64_t Lobby() const { return lobby; }  // 0: none is waited for

		// Steam's answer for a_lobby (0: it didn't say which). true: it is the one waited for, which it is no longer.
		bool Answered(std::uint64_t a_lobby, bool a_entered)
		{
			if (lobby == 0 || (a_lobby != lobby && (a_entered || a_lobby != 0))) {
				return false;
			}
			lobby = 0;
			failed = !a_entered;
			return true;
		}

		// Entered, and nobody hosts there.
		void NobodyHosts() { failed = true; }

		// true: no answer came in time, and none is waited for any more.
		bool GiveUp(Clock::time_point a_now)
		{
			if (lobby == 0 || a_now - asked < ANSWER_WAIT) {
				return false;
			}
			lobby = 0;
			failed = true;
			return true;
		}

		[[nodiscard]] bool TakeFailed() { return std::exchange(failed, false); }

	private:
		std::uint64_t     lobby = 0;
		Clock::time_point asked{};
		bool              failed = false;
	};

	// Keeps the host's lobby as it should be: friends only, or public with a listing. Say what is wanted each frame; Next says
	// what to do now, if anything, and is told by Done whether Steam took it. The listing is there before the lobby is public,
	// and the lobby is friends only again before the listing goes. Changes go out EVERY at most (Steam asks for no more); the
	// lobby is closed at once.
	class Publisher
	{
	public:
		using Clock = std::chrono::steady_clock;
		static constexpr std::chrono::seconds EVERY{ 5 };
		static constexpr std::chrono::seconds RETRY{ 30 };  // after Steam refused

		enum class Step : std::uint8_t
		{
			kNone,
			kWrite,    // write the listing's texts
			kOpen,     // make the lobby public
			kClose,    // make it friends only
			kErase,    // take the listing's texts out
		};

		// a_lobby: the lobby we hold (0: none yet; another one starts friends only, with nothing written).
		[[nodiscard]] Step Next(std::uint64_t a_lobby, const std::optional<Texts>& a_wanted, Clock::time_point a_now)
		{
			if (a_lobby != lobby) {
				lobby = a_lobby;
				open = false;
				written.reset();
				next = {};
			}
			if (lobby == 0) {
				return Step::kNone;
			}
			if (!a_wanted) {
				if (open) {
					return a_now >= closeAgain ? Step::kClose : Step::kNone;
				}
				return written && a_now >= next ? Step::kErase : Step::kNone;
			}
			if (a_now < next) {
				return Step::kNone;
			}
			if (written != a_wanted) {
				return Step::kWrite;
			}
			return open ? Step::kNone : Step::kOpen;
		}

		// a_step was done for the lobby of the last Next, or Steam refused it (tried again after RETRY; closing every second).
		void Done(Step a_step, bool a_ok, const std::optional<Texts>& a_wanted, Clock::time_point a_now)
		{
			switch (a_step) {
			case Step::kWrite:
				// Half written counts as written, to be taken out again: but not as what was wanted, so it is written anew.
				written = a_ok ? a_wanted : std::optional<Texts>{ Texts{} };
				next = a_now + (a_ok ? (open ? std::chrono::seconds{ EVERY } : std::chrono::seconds{ 0 }) : RETRY);
				break;
			case Step::kOpen:
				open = a_ok;
				next = a_now + (a_ok ? EVERY : RETRY);
				break;
			case Step::kClose:
				open = !a_ok;
				closeAgain = a_ok ? Clock::time_point{} : a_now + std::chrono::seconds{ 1 };
				next = a_ok ? Clock::time_point{} : next;
				break;
			case Step::kErase:
				written.reset();  // friends only by now: nobody looks for it
				break;
			default:
				break;
			}
		}

		// What to do to a_lobby before it is let go of, in this order: whoever is left in it inherits it as it is, and a public one
		// would show the game on with nobody hosting. Nothing for a lobby that never was more than friends only.
		[[nodiscard]] std::vector<Step> Leaving(std::uint64_t a_lobby) const
		{
			std::vector<Step> out;
			if (a_lobby != 0 && a_lobby == lobby) {
				if (open) {
					out.push_back(Step::kClose);
				}
				if (written) {
					out.push_back(Step::kErase);
				}
			}
			return out;
		}

		[[nodiscard]] bool Open() const { return open; }

	private:
		std::uint64_t        lobby = 0;
		bool                 open = false;
		std::optional<Texts> written;
		Clock::time_point    next{};
		Clock::time_point    closeAgain{};
	};
}
