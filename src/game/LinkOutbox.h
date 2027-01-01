#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <optional>
#include <utility>
#include <vector>

// Reports of what our player did in the world, on their way to the server: the quests' stages (QuestSync) and the
// world's pickups and container moves (Session::SendWorldEvents). Kept free of the game so it can be tested.
namespace LinkOutbox
{
	using Clock = std::chrono::steady_clock;

	// A change our game made is seen only once, so a report of it that never reaches the server is never made again,
	// and the session stays without it for good: the other worlds keep the item our player carries, or a quest a stage
	// behind. Two windows lose reports that way, both around a link failure:
	//
	// - The link is down in a session (the welcome still to come, a reconnect): a report made then is kept for when it
	//   is back. That holds for the story's stages too, although the story is the player's own while the connection is
	//   down (Story::SetShared(false)): they are kept marked as the story's, and go only if the welcome says the session
	//   shares the story.
	// - The server stopped hearing us before our game noticed (each end gives up after 20 s of silence): what went out
	//   in that time went into a link the server had dropped. A report the server takes only once (it drops a repeat:
	//   a pickup, a quest stage) is marked a_resend: one sent within RESEND_WINDOW before the game notices the failure
	//   is sent again after the next welcome, unless the session went back to an earlier save (DropResent). One the server would take twice (a container move, numbered again) isn't.
	//
	// One made in no session, playing alone, is no session's: it is dropped, so a session joined later doesn't take the
	// player's solo progress for a friend's and set it in everyone's game. So is what was kept for a session the player
	// then left for another (NewSession: a friend's invite accepted while the last host was being retried, or a welcome
	// into another session), and what a connection down for RECONNECT_GRACE kept: past that, the player is playing alone
	// (their host quit), and nothing of it goes when the host is back. A load drops everything (Clear): the reports were
	// of the world before it.
	//
	// They go at most a_perSecond a second, oldest first (the quests' stages: the server drops whatever a player sends
	// past its per-second budget of events, and a stage dropped there is never reported again).
	template <class Report>
	class Outbox
	{
	public:
		static constexpr std::size_t MAX_UNSENT = 1024;  // kept, the oldest first (what came first starts what came after)
		static constexpr auto        RECONNECT_GRACE = std::chrono::minutes(5);
		static constexpr std::size_t MAX_PER_SECOND = 200;  // the server's budget is 500 events a second, all kinds together
		// Sent this long before the game noticed a link failure: maybe into a link the server had dropped (it gives up
		// after 20 s of silence, and our game up to 20 s after it last heard the server).
		static constexpr auto        RESEND_WINDOW = std::chrono::seconds(60);
		static constexpr std::size_t UNLIMITED = static_cast<std::size_t>(-1);

		// The connection, as the reports see it.
		struct Link
		{
			bool sending = false;      // connected and welcomed
			bool inSession = false;    // in a session, or joining or rejoining one (a host's own game hosting one)
			bool sharedStory = false;  // the session shares the story (the welcome says)
			bool safeQuests = false;   // ... and the quests QuestFilter::SAFE holds (the welcome's sQuests = safe)
		};

		explicit Outbox(std::size_t a_perSecond = MAX_PER_SECOND) :
			perSecond(a_perSecond)
		{}

		// a_story: a stage of the main story or of a faction's quest, for a session that shares the story only. a_safe: of a
		// quest QuestFilter::SAFE holds, for a session that shares those (and the story) only. a_resend: the server takes it
		// once whatever comes again, so it is sent again after a link failure our game noticed late. a_must: another report
		// opened something that the others wait on and only this one ends (StageMoves.h): never dropped for room or by a load.
		void Add(Report a_report, bool a_story = false, bool a_safe = false, bool a_resend = false, bool a_must = false)
		{
			if (a_must || reports.size() < MAX_UNSENT) {
				reports.push_back({ std::move(a_report), a_story, a_safe, a_resend, a_must });
			}
		}

		// The reports to send now.
		std::vector<Report> Take(Clock::time_point a_now, const Link& a_link)
		{
			if (!a_link.sending) {
				if (!a_link.inSession) {
					reports.clear();
					recent.clear();
					downSince.reset();
				} else if (!downSince) {
					downSince = a_now;
					Resend(a_now);
				} else if (a_now - *downSince >= RECONNECT_GRACE) {
					reports.clear();
				}
				return {};
			}
			downSince.reset();
			std::erase_if(reports, [&](const Entry& a_entry) {
				return (a_entry.story && !a_link.sharedStory) || (a_entry.safe && !(a_link.sharedStory && a_link.safeQuests));
			});
			if (a_now - windowStart >= std::chrono::seconds(1)) {
				windowStart = a_now;
				sentThisSecond = 0;
			}
			while (!recent.empty() && a_now - recent.front().sentAt >= RESEND_WINDOW) {
				recent.pop_front();
			}
			const auto          count = (std::min)(reports.size(), perSecond - (std::min)(perSecond, sentThisSecond));
			std::vector<Report> out;
			out.reserve(count);
			for (std::size_t i = 0; i < count; ++i) {
				if (reports[i].resend) {
					if (recent.size() >= MAX_UNSENT) {
						recent.pop_front();
					}
					recent.push_back({ reports[i], a_now });
				}
				out.push_back(std::move(reports[i].report));
			}
			reports.erase(reports.begin(), reports.begin() + static_cast<std::ptrdiff_t>(count));
			sentThisSecond += count;
			return out;
		}

		// Progress of the game before a load. What must go does: the server still has what it ends.
		void Clear()
		{
			std::erase_if(reports, [](const Entry& a_entry) { return !a_entry.must; });
			recent.clear();
		}

		// The server address changed (an invite accepted, hosting started or stopped, leaving), or a welcome is into
		// another session than the last (Sessions, for both outboxes): nothing kept for the last session goes to the next.
		void NewSession()
		{
			reports.clear();
			recent.clear();
			downSince.reset();
		}

		// The session went back to an earlier save: what was sent before that and waits to go again is undone in it. What was made
		// since the link went is new to it, and goes. Returns how many were dropped.
		std::size_t DropResent()
		{
			recent.clear();
			return std::erase_if(reports, [](const Entry& a_entry) { return a_entry.again && !a_entry.must; });
		}

		[[nodiscard]] std::size_t Size() const { return reports.size(); }

		// Reports put back to go again after a link failure, all told.
		[[nodiscard]] std::size_t Resent() const { return resentCount; }

	private:
		struct Entry
		{
			Report report;
			bool   story = false;
			bool   safe = false;
			bool   resend = false;
			bool   must = false;
			bool   again = false;  // put back after a link failure
		};

		struct Sent
		{
			Entry             entry;
			Clock::time_point sentAt;
		};

		// The link failed (our game noticed now): what went out within RESEND_WINDOW goes again, ahead of what waits.
		void Resend(Clock::time_point a_now)
		{
			std::vector<Entry> again;
			for (auto& sent : recent) {
				if (a_now - sent.sentAt < RESEND_WINDOW) {
					again.push_back(std::move(sent.entry));
					again.back().again = true;
				}
			}
			recent.clear();
			resentCount += again.size();
			reports.insert(reports.begin(), std::make_move_iterator(again.begin()), std::make_move_iterator(again.end()));
			for (auto i = reports.size(); i-- > 0 && reports.size() > MAX_UNSENT;) {  // the newest go, but for what must
				if (!reports[i].must) {
					reports.erase(reports.begin() + static_cast<std::ptrdiff_t>(i));
				}
			}
		}

		std::size_t                      perSecond;
		std::vector<Entry>               reports;
		std::deque<Sent>                 recent;     // sent (only those marked a_resend), oldest first
		std::optional<Clock::time_point> downSince;  // not sending since, in a session
		Clock::time_point                windowStart{};
		std::size_t                      sentThisSecond = 0;
		std::size_t                      resentCount = 0;
	};

	// The session the kept reports are for (Session: each welcome, and SwitchServer). A welcome into another session than
	// the last one (the host started a new session at the same address while our link was down) empties both outboxes:
	// what they kept was the last session's. The world's is emptied at a first welcome too, after joining or switching:
	// only a reconnect into the same session sends what our world did while the link was down (a move made before the
	// welcome of a join was made in the player's own world). The quests' isn't: a stage made while connecting goes to the
	// session joined, as it always has. Left (leaving, switching) starts over.
	class Sessions
	{
	public:
		struct Empty
		{
			bool world = false;
			bool quests = false;
		};

		Empty Welcome(std::uint64_t a_session)
		{
			const auto last = std::exchange(session, a_session);
			return { last != a_session, last != 0 && last != a_session };
		}

		void Left() { session = 0; }

	private:
		std::uint64_t session = 0;  // the last welcome's; none since leaving or switching
	};
}
