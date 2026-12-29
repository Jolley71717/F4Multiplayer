#pragma once

#include "Protocol.h"

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

// The session went back with an earlier save of the host's (common/SessionBack.h) while a friend's game ran on: what that game
// puts back of it, and when it tells its player that a save of theirs is needed. Kept free of the game so it can be tested.
namespace WentBack
{
	// The locks opened since that save, which the session has locked again (Protocol::RefState::kWentBack). A safe or a box is
	// locked as soon as it is here. A door could shut our player in (a rejoin or a load in the very room it closes), so it is
	// locked as it next loads: only once it was seen gone, by a look with our player settled in the world. One that stands open
	// is left, and starts over. Until then the door is as it was, and a use of it is told as any other.
	class Locks
	{
	public:
		struct Look
		{
			bool here = false;     // loaded, in an attached cell
			bool door = false;
			bool open = false;     // it stands open, or is opening
			bool settled = false;  // our player has been in the world for a while: what isn't loaded now is somewhere else
		};

		void Told(const Protocol::RefState& a_state) { waiting.insert_or_assign(a_state.refId, Entry{ a_state, false }); }

		// Another word on it since, ours or a friend's.
		void Drop(std::uint32_t a_id) { waiting.erase(a_id); }
		void Clear() { waiting.clear(); }

		[[nodiscard]] bool        Empty() const { return waiting.empty(); }
		[[nodiscard]] std::size_t Size() const { return waiting.size(); }

		// The locks to put on now, each once. a_look: how our game has a reference.
		template <class Look_>
		std::vector<Protocol::RefState> Due(Look_&& a_look)
		{
			std::vector<Protocol::RefState> due;
			for (auto it = waiting.begin(); it != waiting.end();) {
				auto&      entry = it->second;
				const Look look = a_look(it->first);
				if (!look.here) {
					entry.away = entry.away || look.settled;
				} else if (look.door && (!entry.away || look.open)) {
					entry.away = false;
				} else {
					due.push_back(entry.state);
					it = waiting.erase(it);
					continue;
				}
				++it;
			}
			return due;
		}

	private:
		struct Entry
		{
			Protocol::RefState state;
			bool               away = false;  // seen gone since it was told
		};

		std::unordered_map<std::uint32_t, Entry> waiting;
	};

	// Whether our player is told to load a save of theirs from before: when their world stood through a going back that undid
	// something it can't take back (Protocol::Welcome::wentBackBeyond), or that leaves a character of a story lying dead here.
	// Once for each time. A world loaded since is as its save has it: nothing is told.
	class Notice
	{
	public:
		// Welcomed. True: tell them now.
		[[nodiscard]] bool OnWelcome(bool a_hosting, std::uint64_t a_session, std::uint32_t a_wentBack, std::uint32_t a_beyond)
		{
			const bool stood = !a_hosting && stands && a_session == session && a_wentBack > count;
			const bool tell = stood && a_beyond > count;
			through = stood && !tell;
			stands = true;
			session = a_session;
			count = a_wentBack;
			return tell;
		}

		// A character of a story the session had dead before is alive in the host's game, and stays dead here. True: tell them now.
		[[nodiscard]] bool OnStoryBody()
		{
			const bool tell = through;
			through = false;
			return tell;
		}

		// A save was loaded. In the session its world is brought up to it as any, so it stands in it from there.
		void OnLoad(bool a_inSession)
		{
			stands = stands && a_inSession;
			through = false;
		}

	private:
		bool          stands = false;   // our world was in `session` when it had gone back `count` times
		bool          through = false;  // it stood through a going back, and nothing was told of it
		std::uint64_t session = 0;
		std::uint32_t count = 0;
	};
}
