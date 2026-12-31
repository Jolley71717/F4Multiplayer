#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>

// Who owns a conversation with an NPC: one player at a time. Whoever starts first owns it; a friend who presses E on an
// NPC another player already talks to gets no conversation of their own (the engine opens one on their copy: NpcSync ends
// it, with a notice, and their game goes on mirroring the NPC, so they hear the owner's lines, Conversations::Apply).
//
// Each game says whom it talks to in its status (PlayerStatus::talkingTo, the NPC's id as claims name it, protocol 86),
// only while the conversation is its own. A friend's status that names the NPC is their claim on it. Pure, so it can be
// tested with the server.
namespace TalkOwner
{
	using Clock = std::chrono::steady_clock;

	// A status comes at least every 2 s (Party's STATUS_INTERVAL) while the game runs. One not heard for this long is no
	// claim any more: the friend's game stopped or hung, or they left without the server's word reaching us. Their claim
	// ends sooner when their status stops naming the NPC (their menu closed) or they leave (Gone).
	constexpr auto STALE = std::chrono::seconds(8);
	constexpr std::size_t MAX_PLAYERS = 64;

	class Book
	{
	public:
		// A friend's status: the NPC they talk to (0: none).
		void Heard(std::uint32_t a_player, std::uint32_t a_talkingTo, Clock::time_point a_now)
		{
			if (a_talkingTo == 0) {
				talks.erase(a_player);
				return;
			}
			if (talks.size() >= MAX_PLAYERS && !talks.contains(a_player)) {
				return;
			}
			talks[a_player] = { a_talkingTo, a_now };
		}

		void Gone(std::uint32_t a_player)
		{
			talks.erase(a_player);
		}

		void Clear()
		{
			talks.clear();
		}

		// The player with the lowest id who talks to a_npc (their status heard within STALE), a_self left out; none when
		// nobody does.
		[[nodiscard]] std::optional<std::uint32_t> Holder(std::uint32_t a_npc, std::uint32_t a_self, Clock::time_point a_now) const
		{
			for (const auto& [player, talk] : talks) {  // ordered by id
				if (player != a_self && talk.npc == a_npc && a_now - talk.at <= STALE) {
					return player;
				}
			}
			return std::nullopt;
		}

		// Whom a player talks to, as last heard (0: none or stale): for the log.
		[[nodiscard]] std::uint32_t NpcOf(std::uint32_t a_player, Clock::time_point a_now) const
		{
			const auto it = talks.find(a_player);
			return it != talks.end() && a_now - it->second.at <= STALE ? it->second.npc : 0;
		}

	private:
		struct Talk
		{
			std::uint32_t     npc = 0;
			Clock::time_point at{};
		};
		std::map<std::uint32_t, Talk> talks;
	};

	// The id a conversation is claimed under: the speaker's in the session, which is another than its reference's in this game
	// for an NPC made at run time (a recruited settler, a robot companion: each game's copy has its own). a_session gives the
	// session's id for a reference (0: none), a_known says whether the session has a game that runs it. 0: no claim.
	template <class Session, class Known>
	[[nodiscard]] std::uint32_t Named(std::uint32_t a_speaker, Session&& a_session, Known&& a_known)
	{
		const std::uint32_t id = a_speaker ? a_session(a_speaker) : 0;
		return id && a_known(id) ? id : 0;
	}

	struct Verdict
	{
		bool          ours = true;  // the conversation is ours: go on, and say we talk to it
		std::uint32_t owner = 0;    // else: the friend who owns it
	};

	// Whether our conversation with a_npc is ours. a_claimed: our status already names it (we have been the one it was
	// reported for), so a friend's claim on it too is a race: both pressed E before either status arrived. The lower
	// player id keeps it, the same answer in both games, so exactly one conversation stays. Not claimed yet (the engine
	// just opened it): a friend who has claimed it started first, whatever their id.
	[[nodiscard]] inline Verdict Decide(const Book& a_book, std::uint32_t a_self, std::uint32_t a_npc, bool a_claimed, Clock::time_point a_now)
	{
		const auto holder = a_book.Holder(a_npc, a_self, a_now);
		if (!holder) {
			return {};
		}
		if (a_claimed && a_self < *holder) {
			return {};
		}
		return { .ours = false, .owner = *holder };
	}

	// Whether our game goes on claiming a_npc, which holds our player in a scene of ours (Dialogue::Holds, a town scene of
	// PlacedScenes), so nobody takes it over mid-scene. Not while a friend is in a conversation with it (their status names
	// it) and it is no conversation of ours (a_ourTalk: our dialogue menu is open with it as the engine's speaker): the
	// friend's game opened that conversation on its copy, which runs no AI there and says nothing, and only the takeover
	// their game asks for lets it talk. Our claim, made again every 2 s, kept the server's 5 s takeover cooldown from ever
	// running out: both games had Austin's greeting in Vault 81 going (one scene per game, the quest shared by neither), and
	// the friend's game was held in its conversation with a silent Austin until it was restarted. One conversation per NPC:
	// a conversation beats a scene that only holds it, as the first to start one beats the second (Decide).
	// Not a scene of a quest the session shares that our player and the NPC are in (a_sharedQuest): that scene is the quest's
	// progress. With the NPC taken over, our copy of it would say nothing more, the scene would stall, and our own escape
	// (StalledDialogue) would stop it. The friend's conversation is the one let go instead, by their escape.
	[[nodiscard]] inline bool KeepsHold(const Book& a_book, std::uint32_t a_self, std::uint32_t a_npc, bool a_ourTalk, bool a_sharedQuest, Clock::time_point a_now)
	{
		return a_ourTalk || a_sharedQuest || !a_book.Holder(a_npc, a_self, a_now);
	}
}
