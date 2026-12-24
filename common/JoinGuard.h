#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <unordered_map>

// What keeps strangers from wearing a reachable UDP port out: per remote address (ServerTransport::Source, a salted
// mix that is never logged or saved), a growing wait after each wrong password, a limit on connections that aren't in
// yet and on connects a minute. Kept in memory only: a server restart forgets it. Used on the server thread only. A
// source of 0 (this machine, Steam) is never limited.
class JoinGuard
{
public:
	using Clock = std::chrono::steady_clock;

	// After a wrong password the source is refused for FIRST_WAIT, twice as long after each further one, until MAX_WRONG of
	// them in a row: from then on it is refused for BLOCK after each. One address gets about six guesses an hour.
	static constexpr std::chrono::seconds FIRST_WAIT{ 1 };
	static constexpr int                  MAX_WRONG = 10;
	static constexpr std::chrono::minutes BLOCK{ 10 };
	// A source with no wrong password for this long, or that gets it right, starts again from FIRST_WAIT.
	static constexpr std::chrono::hours FORGET{ 1 };
	static constexpr int                  MAX_PENDING = 2;  // connections of one source not yet welcomed (or refused)
	static constexpr int                  MAX_CONNECTS = 20;  // connects of one source ...
	static constexpr std::chrono::seconds CONNECT_WINDOW{ 60 };  // ... within this
	static constexpr std::size_t          MAX_SOURCES = 1024;  // the one longest unheard of is forgotten

	// Counts a connect; false = turn it away (too many open, or too many a minute).
	[[nodiscard]] bool MayConnect(std::uint64_t a_source, Clock::time_point a_now)
	{
		if (a_source == 0) {
			return true;
		}
		auto& entry = Touch(a_source, a_now);
		while (!entry.connects.empty() && a_now - entry.connects.front() >= CONNECT_WINDOW) {
			entry.connects.pop_front();
		}
		if (entry.pending >= MAX_PENDING || static_cast<int>(entry.connects.size()) >= MAX_CONNECTS) {
			return false;
		}
		entry.connects.push_back(a_now);
		++entry.pending;
		return true;
	}

	// A connection that counted in MayConnect is in the session (or gone): one fewer waiting. Called once for each.
	void OnSettled(std::uint64_t a_source)
	{
		if (const auto it = sources.find(a_source); a_source != 0 && it != sources.end() && it->second.pending > 0) {
			--it->second.pending;
		}
	}

	// Still waiting after a wrong password: the source is refused without its password being looked at.
	[[nodiscard]] bool Blocked(std::uint64_t a_source, Clock::time_point a_now) const
	{
		const auto it = sources.find(a_source);
		return a_source != 0 && it != sources.end() && it->second.blockedUntil > a_now;
	}

	// How long a source is refused after its a_count-th wrong password in a row.
	[[nodiscard]] static constexpr Clock::duration WaitAfter(int a_count)
	{
		if (a_count <= 0) {
			return Clock::duration::zero();
		}
		if (a_count >= MAX_WRONG) {
			return std::chrono::duration_cast<Clock::duration>(BLOCK);
		}
		return std::chrono::duration_cast<Clock::duration>(FIRST_WAIT) * (std::int64_t{ 1 } << (a_count - 1));
	}

	// A wrong password: the source is refused for WaitAfter of its count. Returns that count, wrong passwords in a row (1 for
	// the first, MAX_WRONG when the long waits start), or 0 for a source of 0.
	int OnWrongPassword(std::uint64_t a_source, Clock::time_point a_now)
	{
		if (a_source == 0) {
			return 0;
		}
		auto& entry = Touch(a_source, a_now);
		if (entry.wrong != 0 && a_now - entry.lastWrong >= FORGET) {
			entry.wrong = 0;
		}
		entry.wrong = (std::min)(entry.wrong + 1, 1 << 30);
		entry.lastWrong = a_now;
		entry.blockedUntil = a_now + WaitAfter(entry.wrong);
		return entry.wrong;
	}

	// The right password: the source's wrong ones are forgotten.
	void OnPasswordOk(std::uint64_t a_source)
	{
		if (const auto it = sources.find(a_source); a_source != 0 && it != sources.end()) {
			it->second.wrong = 0;
			it->second.blockedUntil = {};
		}
	}

	[[nodiscard]] std::size_t Size() const { return sources.size(); }

private:
	struct Entry
	{
		int                           pending = 0;
		std::deque<Clock::time_point> connects;
		int                           wrong = 0;  // wrong passwords in a row
		Clock::time_point             lastWrong{};
		Clock::time_point             blockedUntil{};
		Clock::time_point             lastSeen{};
	};

	Entry& Touch(std::uint64_t a_source, Clock::time_point a_now)
	{
		if (sources.size() >= MAX_SOURCES && !sources.contains(a_source)) {
			// Forget the one unheard of longest that has nobody waiting, isn't refused and has no wrong passwords to
			// remember, else the longest.
			const auto quiet = [&](const Entry& a_entry) {
				return a_entry.pending == 0 && a_entry.blockedUntil <= a_now && (a_entry.wrong == 0 || a_now - a_entry.lastWrong >= FORGET);
			};
			auto oldest = sources.end();
			for (auto it = sources.begin(); it != sources.end(); ++it) {
				const bool itQuiet = quiet(it->second);
				const bool oldestQuiet = oldest != sources.end() && quiet(oldest->second);
				if (oldest == sources.end() || (itQuiet && !oldestQuiet) || (itQuiet == oldestQuiet && it->second.lastSeen < oldest->second.lastSeen)) {
					oldest = it;
				}
			}
			if (oldest != sources.end()) {
				sources.erase(oldest);
			}
		}
		auto& entry = sources[a_source];
		entry.lastSeen = a_now;
		return entry;
	}

	std::unordered_map<std::uint64_t, Entry> sources;
};
