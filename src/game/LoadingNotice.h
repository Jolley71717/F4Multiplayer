#pragma once

#include "Protocol.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>

// A game that loads tells its friends first (Protocol::Loading, 0.33.0). While a player's game loads (a load door, a
// fast travel, a coc, a save's load) its main thread stops and it sends nothing. Up to 0.32 a friend's game could not
// tell that from a game that runs on and has gone quiet: after NpcPlace::LOST_AFTER of silence it ran the loader's NPCs
// on its own AI (a companion told to wait walked off), and kept their stand-in standing frozen at the door. Now the
// loader's game says so before it stops, and its next state, numbered after the last one before the load, says it is
// back. Meanwhile each friend's game holds the NPCs the loader runs still where their last states left them, as for a
// menu that stops the loader's game (NpcPlace::WhileSilent, PauseHandOff::Stopped), and takes the loader's stand-in
// away at once (RemotePlayers): its next state puts it where they arrive.
//
// Where the engine's loads start (Fallout4.exe 1.11.240):
// - A door, a fast travel, a coc. Each queues the move in PlayerCharacter::queuedTargetLoc (+8E8, a PLAYER_TARGET_LOC;
//   isValid at +58 of it) through +D579C0 (ID 2232913): the door's Activate (TESObjectDOOR's slot 64, +469410, ID
//   2198689), PlayerCharacter_QueueFastTravel (+D58CF0, ID 2232918), the console's move (+C2FFF0, ID 2228907) and a
//   queued task's move (+5CC3D0, ID 2204669) among them. Main::OnIdle (+C339D0, ID 2228917) then calls
//   PositionPlayerJob::Run (+C3B030, ID 2228998) every frame once the game's data is loaded, at +37F; it hands the
//   engine's jobs PlayerCharacter_HandlePositionPlayerRequest (+D56330, ID 2232905, through +C3AFF0, ID 2228997) and
//   pumps window messages until the job ends: the main thread does nothing else meanwhile, and the loading screen comes
//   up from inside that job. TextureWait already sits in front of that call, on the main thread; the notice goes out
//   from there, before runPump.
//   The door's Activate queues its move on one of two paths, and only its walk-through path names the door
//   (walkThroughDoor, +30), and then only for a door without flag 2 (+469410's second call of +D579C0). Its instant path
//   (the first call, taken for one already opening or closing, among others) leaves walkThroughDoor empty. A load door
//   used on the rig (Diamond City's) left it empty and was told as a coc. So LoadStart also hooks the door's Activate
//   (slot 64) and notes a move it queued (Queued::byDoor). A door that fades the screen first queues its move later,
//   from its fade's callback (+46F380, ID 2198765) or its other path (+46B090, ID 2198694), both through its teleport
//   (+46AA10, ID 2198691). The rig's office door went that way and was told as a coc, so LoadStart wraps those calls too.
//   The handler leaves the move queued while a MessageBoxMenu is open (+D56330's first test, through +1A87BE0, ID
//   2284881, and +1A80320, ID 2284747), and drops a move to a map marker unmade when the player's cell has form flag
//   0x10 (its second test). Neither is a load: no notice (Sender).
// - A save's load. F4SE's kPreLoadGame, on the load's own thread: Session::OnBeforeLoad, run on the main thread when it
//   answers in time (main.cpp's RunBeforeSaveOrLoad).
//
// The send can't be stuck behind the load: the main thread only queues the message (ClientConnection::Send), and the
// network thread (NetClient, SteamClient) sends it within milliseconds, the game's main thread stopped or not.
//
// Kept free of the game so it can be tested.
namespace LoadingNotice
{
	using Clock = std::chrono::steady_clock;

	// A notice no state of theirs ended in this long is let go: their game hung or crashed in the load (a connection
	// that drops ends it sooner, as they leave). A loading owner's copies are held while it lasts (NpcSync), so it bounds that hold.
	constexpr Clock::duration LIMIT = std::chrono::seconds{ 60 };

	// The kind of a load, for logs and for why a stand-in is missing (RemotePlayers' noStandIn). A kind a later version
	// sends is a load all the same.
	constexpr const char* KindName(std::uint8_t a_kind)
	{
		using namespace Protocol::LoadingKind;
		switch (a_kind) {
		case kDoor:
			return "a load door";
		case kFastTravel:
			return "a fast travel";
		case kSaveLoad:
			return "a save's load";
		case kOther:
			return "a move to another place (a coc, a script's move)";
		default:
			return "a load";
		}
	}

	// Why a friend has no stand-in while they load.
	constexpr const char* WhyNoStandIn(std::uint8_t a_kind)
	{
		using namespace Protocol::LoadingKind;
		switch (a_kind) {
		case kDoor:
			return "they are loading (a load door)";
		case kFastTravel:
			return "they are loading (a fast travel)";
		case kSaveLoad:
			return "they are loading (a save)";
		case kOther:
			return "they are loading (a move to another place)";
		default:
			return "they are loading";
		}
	}

	// Our player's queued move, as the engine has it right before Main::OnIdle runs PositionPlayerJob.
	struct Queued
	{
		bool valid = false;              // queuedTargetLoc.isValid
		bool messageBox = false;         // a MessageBoxMenu is open: the engine leaves the move queued for a later frame
		bool door = false;               // walkThroughDoor names a door
		bool byDoor = false;             // a door's Activate queued it (LoadStart's hook), walkThroughDoor named or not
		bool marker = false;             // fastTravelMarker names a map marker
		bool cellRefusesMarker = false;  // our player's cell has form flag 0x10: a move to a marker is dropped unmade
	};

	// What kind of load a queued move is.
	constexpr std::uint8_t KindOf(const Queued& a_queued)
	{
		using namespace Protocol::LoadingKind;
		return a_queued.door || a_queued.byDoor ? kDoor : a_queued.marker ? kFastTravel : kOther;
	}

	// Whether the engine makes the queued move in this frame's PositionPlayerJob (+D56330's first two tests).
	constexpr bool MovesNow(const Queued& a_queued)
	{
		return a_queued.valid && !a_queued.messageBox && !(a_queued.marker && a_queued.cellRefusesMarker);
	}

	// Our side: one notice per queued move, in the frame the engine makes it. A move the engine leaves queued (a
	// message box) is told once it goes; the queue emptied, the next move is a new one.
	class Sender
	{
	public:
		// Each frame right before PositionPlayerJob: the kind of load to tell the others now, or none.
		std::optional<std::uint8_t> Frame(const Queued& a_queued)
		{
			if (!a_queued.valid) {
				told = false;
				return std::nullopt;
			}
			if (told || !MovesNow(a_queued)) {
				return std::nullopt;
			}
			told = true;
			return KindOf(a_queued);
		}

	private:
		bool told = false;
	};

	// A friend's load, as their notice said.
	struct Heard
	{
		std::uint8_t      kind = Protocol::LoadingKind::kOther;
		std::uint32_t     lastSequence = 0;  // their last state before it: one numbered after it ends the load
		Clock::time_point at{};              // when the notice came
	};

	// Their side, one per friend in our game (RemotePlayers): whether they are loading now.
	class Track
	{
	public:
		// Their notice came. a_newest: the number of their newest state we have. One already past the notice's
		// lastSequence (the notice came late, after their first state from the other side of the load) means they are
		// back already: false, nothing kept.
		bool Start(std::uint8_t a_kind, std::uint32_t a_lastSequence, std::optional<std::uint32_t> a_newest, Clock::time_point a_now)
		{
			if (a_newest && *a_newest > a_lastSequence) {
				heard.reset();
				return false;
			}
			heard = Heard{ a_kind, a_lastSequence, a_now };
			return true;
		}

		// One of their states came in: the load it ends (numbered after the notice's lastSequence), or none. A state
		// from before the load (the last one can come after the notice: states go unreliably, the notice reliably)
		// ends nothing.
		std::optional<Heard> OnState(std::uint32_t a_sequence)
		{
			if (!heard || a_sequence <= heard->lastSequence) {
				return std::nullopt;
			}
			return std::exchange(heard, std::nullopt);
		}

		// Each frame: the load that ran out (LIMIT) with no state ending it, once, or none.
		std::optional<Heard> RanOut(Clock::time_point a_now)
		{
			if (!heard || a_now - heard->at <= LIMIT) {
				return std::nullopt;
			}
			return std::exchange(heard, std::nullopt);
		}

		// The load they are in now, if any.
		[[nodiscard]] std::optional<Heard> Now(Clock::time_point a_now) const
		{
			if (!heard || a_now - heard->at > LIMIT) {
				return std::nullopt;
			}
			return heard;
		}

	private:
		std::optional<Heard> heard;
	};
}
