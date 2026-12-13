#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <unordered_map>

// Who runs each NPC, as the server tells it (NpcSync::ApplyOwners), and how often that changes. Every change of hands
// restarts the NPC's AI in the game that takes it, from where that game's copy stood (a delay and a trip behind the
// game that had it), and makes a copy of the one that had it, which then jumps to where the new runner's stands: an
// NPC two players both shoot used to (each hit took it over, Server.cpp's cooldown between: now the runner's own hits
// claim it again and keep it, NpcSync::OnLocalInteraction), and one on the edge of a distance hand-off still does,
// stopping and setting off again at each change. Counted for `net status` (`hands=`) and the log: a change
// within QUICK of the last is a quick one. A release (nobody runs it) is remembered for QUICK, so the claim that follows
// a hand-off counts as the change it is: from the game that ran it before the release, timed from when that game got
// it. Timed from the release, every hand-off was a quick change "0.1 s after the last time (player 0 -> N)", and the
// quick count of a long session meant nothing (a three-player session logged 100 of them, Codsworth's among them, for
// hand-offs minutes apart). A claim by the game that let it go is no change of hands: it ran on there. Pure, so it can
// be tested.
namespace NpcHands
{
	using Clock = std::chrono::steady_clock;

	constexpr auto        QUICK = std::chrono::seconds(10);  // twice the server's cooldown between takeovers
	constexpr std::size_t MAX_TRACKED = 4096;                // NPCs remembered: as many as one game may run

	// The hold after a change of hands: a game that just got an NPC keeps it MIN_HOLD before our game lets it go or asks
	// for it (NpcSync's hand-offs and takeovers), twice as long for each further change within CALM of the last, up to
	// MAX_HOLD. The hand-offs each have their own hysteresis (distances, DWELL, SETTLED, HandOffClaim::RETRY), but only
	// against our own last hand-off of it: three games passed one NPC on in turn (a nearer player, a friend beside it, a
	// paused game's hand-off) with nothing to say it had just changed hands.
	constexpr auto MIN_HOLD = std::chrono::seconds(15);
	constexpr auto MAX_HOLD = std::chrono::seconds(120);
	constexpr auto CALM = std::chrono::seconds(60);

	enum class Change
	{
		kNone,     // the same runner as before, or nobody for one never run
		kFirst,    // its first runner in this session
		kChanged,  // another runner
		kQuick,    // another runner within QUICK of the last change
		kFreed,    // nobody runs it now
	};

	struct Turn
	{
		Change          change = Change::kNone;
		std::uint32_t   from = 0;  // who ran it before (a release between is passed over)
		Clock::duration since{};   // since that runner got it, for kChanged, kQuick and kFreed
	};

	class Book
	{
	public:
		// The server named a_owner (0: nobody) for a_id at a_now.
		Turn Note(std::uint32_t a_id, std::uint32_t a_owner, Clock::time_point a_now)
		{
			const auto it = hands.find(a_id);
			if (it == hands.end()) {
				if (a_owner == 0 || hands.size() >= MAX_TRACKED) {
					return {};
				}
				hands.emplace(a_id, Hands{ .owner = a_owner, .runner = a_owner, .at = a_now });
				return { Change::kFirst };
			}
			auto& entry = it->second;
			if (entry.owner == a_owner) {
				return {};
			}
			if (a_owner == 0) {
				entry.owner = 0;
				entry.freedAt = a_now;
				return { Change::kFreed, entry.runner, a_now - entry.at };
			}
			entry.owner = a_owner;
			if (a_owner == entry.runner) {
				return {};  // let go and claimed back by the same game: it ran on there
			}
			Turn turn{ Change::kChanged, entry.runner, a_now - entry.at };
			const bool quick = turn.since < QUICK;
			turn.change = quick ? Change::kQuick : Change::kChanged;
			++changes;
			quickOnes += quick;
			entry.streak = entry.streak > 0 && turn.since < CALM ? entry.streak + 1 : 1;
			entry.runner = a_owner;
			entry.at = a_now;
			return turn;
		}

		// How long a_id is held where it runs after its last change of hands (MIN_HOLD, doubled for each change within CALM
		// of the one before, MAX_HOLD at most); zero for one that never changed hands, or is not known.
		[[nodiscard]] Clock::duration HoldOf(std::uint32_t a_id) const
		{
			const auto it = hands.find(a_id);
			if (it == hands.end() || it->second.streak == 0) {
				return {};
			}
			Clock::duration hold = MIN_HOLD;
			for (std::uint32_t i = 1; i < it->second.streak && hold < MAX_HOLD; ++i) {
				hold *= 2;
			}
			return (std::min)(hold, Clock::duration{ MAX_HOLD });
		}

		// Whether a_id changed hands within its hold: it stays where it runs for now.
		[[nodiscard]] bool Settling(std::uint32_t a_id, Clock::time_point a_now) const
		{
			const auto it = hands.find(a_id);
			return it != hands.end() && it->second.streak > 0 && a_now - it->second.at < HoldOf(a_id);
		}

		// Drops releases long past: nothing of those is a change any more.
		void Expire(Clock::time_point a_now)
		{
			std::erase_if(hands, [&](const auto& a_entry) { return a_entry.second.owner == 0 && a_now - a_entry.second.freedAt >= QUICK; });
		}

		void Clear()
		{
			hands.clear();
			changes = 0;
			quickOnes = 0;
		}

		[[nodiscard]] std::uint32_t Changes() const { return changes; }
		[[nodiscard]] std::uint32_t Quick() const { return quickOnes; }
		[[nodiscard]] std::size_t   Tracked() const { return hands.size(); }

	private:
		struct Hands
		{
			std::uint32_t     owner = 0;    // who runs it now (0: nobody: let go)
			std::uint32_t     runner = 0;   // who ran it last, kept through a release
			Clock::time_point at{};         // when that runner got it
			Clock::time_point freedAt{};    // when it was let go, while nobody runs it
			std::uint32_t     streak = 0;   // changes of hands in a row, each within CALM of the one before
		};

		std::unordered_map<std::uint32_t, Hands> hands;
		std::uint32_t                            changes = 0;
		std::uint32_t                            quickOnes = 0;
	};

	// Why NpcSync leaves an NPC with the game that runs it, as it decides on a hand-off of one of ours or a takeover of a
	// friend's: one in a conversation or a scene, in any game we know of, stays where its conversation or scene runs (moved,
	// its AI starts over in the other game, out of the scene, and the conversation's speaker is a copy there with no AI: a
	// joiner was left in a conversation with no way to answer or leave for six minutes), and so does one that just changed
	// hands (Book::Settling). kFree: it may move.
	enum class Stay
	{
		kFree,
		kTalk,      // a player talks to it: ours (our conversation's speaker) or a friend's (their status names it: TalkOwner)
		kScene,     // in a scene where it runs (our game's word, for one we run) or holding our player in ours
		kSettling,  // it changed hands within its hold
	};

	struct Busy
	{
		bool talk = false;      // our player or a friend talks to it
		bool scene = false;     // in a scene (see Stay::kScene)
		bool settling = false;  // Book::Settling
	};

	[[nodiscard]] constexpr Stay Judge(const Busy& a_busy)
	{
		if (a_busy.talk) {
			return Stay::kTalk;
		}
		if (a_busy.scene) {
			return Stay::kScene;
		}
		return a_busy.settling ? Stay::kSettling : Stay::kFree;
	}
}
