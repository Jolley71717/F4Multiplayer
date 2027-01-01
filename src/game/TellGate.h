#pragma once

#include "DoorShare.h"
#include "LinkOutbox.h"
#include "ScriptDoors.h"

#include <chrono>
#include <optional>

// When what our game finds of the world's doors may be said (WorldSync). Its looks go on without a session: between the
// link coming up and the server's welcome, and while a failed link is made again. What is said then reaches nobody
// (Session::SendWorldEvents drops a door's state), but it was noted as said, so it was never said again: a door that stood
// open in one game stayed shut in the others. So nothing is said, nor noted as said, until the server has let us in and
// the session's own word of its doors has come. A change waits as one read from too far does (DoorShare::Look::kHold), and
// goes then, if the session's word hasn't settled it: said before that, the older word would undo it here for a moment.
// Kept free of the game so it can be tested.
namespace TellGate
{
	class Gate
	{
	public:
		using Clock = std::chrono::steady_clock;

		// The session's world state follows every welcome, and every request after a load. If it never comes (the server
		// refuses one asked for too often) we speak all the same after this.
		static constexpr auto STATE_WITHIN = std::chrono::seconds(15);
		// A link down this long: the player is playing alone, as for what else is kept for the session.
		static constexpr auto RECONNECT_GRACE = LinkOutbox::Outbox<Protocol::RefState>::RECONNECT_GRACE;

		// The link failed, or an attempt to make it again did (each ends as a lost link does, every few seconds). True when
		// what was found is to be forgotten: at the first only, or what waits would be gone with the next attempt.
		[[nodiscard]] bool Lost(Clock::time_point a_now)
		{
			if (!in) {
				return false;
			}
			in = false;
			downSince = a_now;
			return true;
		}

		// A save was loaded: what was found was in the world before it, and a session's word is to come again. The time a
		// link has been down goes on.
		void Loaded(Clock::time_point a_now)
		{
			stateTaken = false;
			expectedAt = a_now;
		}

		// The server let us in. a_sameSession: into the session we were in before the link failed (LinkOutbox's Sessions).
		// True when what waits, and what was noted as said, is to be forgotten: it is of a world of our own, or another
		// session's.
		[[nodiscard]] bool Welcome(bool a_sameSession, Clock::time_point a_now)
		{
			const bool alone = Alone(a_now);
			in = true;
			stateTaken = false;
			expectedAt = a_now;
			return alone || !a_sameSession;
		}

		// The session's world state was applied.
		void StateTaken() { stateTaken = true; }

		// Whether what is found goes out now, and is noted as said. Alone it is noted too, though nobody hears it, so that
		// nothing piles up: the next welcome forgets it.
		[[nodiscard]] bool MaySay(Clock::time_point a_now) const
		{
			return in ? stateTaken || a_now - expectedAt >= STATE_WITHIN : Alone(a_now);
		}

	private:
		[[nodiscard]] bool Alone(Clock::time_point a_now) const
		{
			return !in && (!downSince || a_now - *downSince >= RECONNECT_GRACE);
		}

		bool                             in = false;  // the server let us in, and the link stands
		std::optional<Clock::time_point> downSince;   // the last link's failure; none before the first welcome
		Clock::time_point                expectedAt{};
		bool                             stateTaken = false;
	};

	// A look at a watched reference, as DoorShare::OnLook is to judge it: while nothing may be said, no friend can take it,
	// just as from too far away.
	[[nodiscard]] constexpr DoorShare::Watch Held(DoorShare::Watch a_look, bool a_maySay)
	{
		a_look.near = a_look.near && a_maySay;
		return a_look;
	}

	// What to do about a door a quest locks (ScriptDoors::StoryDoor): one open here is told at a later look.
	[[nodiscard]] constexpr ScriptDoors::StoryDoor::Do Held(ScriptDoors::StoryDoor::Do a_do, bool a_maySay)
	{
		using Do = ScriptDoors::StoryDoor::Do;
		return a_do == Do::kTell && !a_maySay ? Do::kNothing : a_do;
	}
}
