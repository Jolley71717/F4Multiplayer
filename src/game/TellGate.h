#pragma once

#include "DoorShare.h"
#include "ScriptDoors.h"

#include <chrono>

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

		// A load or a lost link: what was found is forgotten with its books, and the session's word is to come again.
		void Expect(Clock::time_point a_now)
		{
			stateTaken = false;
			expectedAt = a_now;
		}

		// The server let us in. a_sameSession: into the session we were in before the link failed (LinkOutbox's Sessions).
		// True when what waits is to be emptied: it was found in a world of our own, or is another session's.
		[[nodiscard]] bool Welcome(bool a_sameSession, Clock::time_point a_now)
		{
			Expect(a_now);
			return !a_sameSession;
		}

		// The session's world state was applied.
		void StateTaken() { stateTaken = true; }

		// a_inSession: the server let us in, and the link stands (we have a player id).
		[[nodiscard]] bool MaySay(bool a_inSession, Clock::time_point a_now) const
		{
			return a_inSession && (stateTaken || a_now - expectedAt >= STATE_WITHIN);
		}

	private:
		Clock::time_point expectedAt{};
		bool              stateTaken = false;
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
