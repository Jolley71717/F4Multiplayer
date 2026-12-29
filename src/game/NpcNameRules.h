#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

// When our game says the name a player gave an NPC, and when it puts the session's on it (common/NpcNames.h). Looked at
// once a second for each NPC our game runs that is of the companions' kind (MadeCompanions.h), and for our companion
// while another game runs it. A friend's copy we mirror is simply given the session's name whenever it shows another.
//
// These are the rules, game-free, for the tests.
namespace NpcNameRules
{
	using Clock = std::chrono::steady_clock;

	// Our companion's name the session has otherwise is said again after this. The server takes a companion owner's word,
	// and our first may have come before it knew whose companion this is.
	inline constexpr auto SAY_AGAIN = std::chrono::seconds(10);

	// What we know of one NPC's name in this run of it.
	struct Look
	{
		std::optional<std::string> last;  // the name it had at the last look, none before the first
		Clock::time_point          saidAt{};
	};

	enum class Do : std::uint8_t
	{
		kNothing,
		kSay,         // report a_now
		kSayChanged,  // report a_now as our player's change: the session's gives way to it
		kPut,         // the session's name goes on our reference
	};

	// a_now: the cleaned name on our reference ("" none). a_session: the session's as we last heard or said it ("" none).
	[[nodiscard]] inline Do Decide(Look& a_look, const std::string& a_now, const std::string& a_session, bool a_ourCompanion, Clock::time_point a_time)
	{
		const bool first = !a_look.last;
		const bool changed = !first && *a_look.last != a_now;
		a_look.last = a_now;
		// A name is said once in each run of the NPC even when the session has the same as far as we know: the server forgets
		// a spawn's with the spawn, and one said twice goes no further there.
		if (first && !a_now.empty()) {
			a_look.saidAt = a_time;
			return Do::kSay;
		}
		if (a_now == a_session) {
			return Do::kNothing;
		}
		if (changed) {
			a_look.saidAt = a_time;
			return Do::kSayChanged;
		}
		// Our companion's is the one our player gave it. One of ours without a name, and anyone else's, takes the session's.
		if (a_ourCompanion && !a_now.empty()) {
			if (a_time - a_look.saidAt < SAY_AGAIN) {
				return Do::kNothing;
			}
			a_look.saidAt = a_time;
			return Do::kSay;
		}
		a_look.last = a_session;  // our own doing, never taken for a change of our player's
		return Do::kPut;
	}
}
