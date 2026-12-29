#pragma once

#include "game/StandInSeat.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <string_view>

// What NpcSync reads and decides around NpcSeatRules (an NPC in furniture, shown in the other games): which NPCs of ours are
// looked at, whose word a change of owner ends, whether its owner's copy walks, and whose hold of a copy it is. Kept free of
// the game so it can be tested.
namespace NpcSeatCopy
{
	using Clock = std::chrono::steady_clock;

	// ---- the game that runs the NPC ----------------------------------------------------------------------------

	// What kind of furniture it is, by its base's keywords (editor ids): one an NPC rests in is told of (NpcSeatRules::Run::rests).
	// The chairs, couches and stools copies got into have StandInSeat::RELAXATION_CLASS, and no bed at all has: of the 62 bases in
	// Fallout4.esm an actor sleeps in that are no ambush hole, not one is of that class. A bed is known by the way one lies in
	// it, so a cryo pod, a raider's kneeling ambush and a mole rat's spot on the ground, sleep furniture all the same, are none.
	class Kinds
	{
	public:
		void Keyword(std::string_view a_editorId)
		{
			work = work || a_editorId == StandInSeat::WORK_CLASS;
			relaxation = relaxation || a_editorId == StandInSeat::RELAXATION_CLASS;
			sleeps = sleeps || a_editorId == "IsSleepFurniture";
			bed = bed || a_editorId == "AnimFurnBedAnims" || a_editorId == "AnimFurnFloorBedAnims";
			watches = watches || a_editorId == "DetectWhileSleepingKeyword";  // what lies in it waits for the player (AmbushShare.h)
		}

		[[nodiscard]] bool WorkOnly() const { return StandInSeat::WorkOnly(work, relaxation); }
		[[nodiscard]] bool Rests() const { return !watches && (relaxation || (sleeps && bed && !work)); }

	private:
		bool work = false;
		bool relaxation = false;
		bool sleeps = false;
		bool bed = false;
		bool watches = false;
	};

	enum class Look
	{
		kLeave,   // not here to look at (unloaded, or still a copy): what was told of it stands
		kTell,    // looked at: a change is told
		kForget,  // dead: the server dropped its seat with its life
	};
	// a_down: down and getting up again (CopyDown). The engine calls it dead, but it lives on, and is told out of its seat.
	constexpr Look LookAt(bool a_here, bool a_isDead, bool a_down)
	{
		return !a_here ? Look::kLeave : a_isDead && !a_down ? Look::kForget : Look::kTell;
	}

	// ---- the other games ---------------------------------------------------------------------------------------

	// What a word of who runs an NPC (kActorOwners) does to the seat told of it.
	enum class Change
	{
		kNone,      // the owner it had: the seat they told stands (the server tells owners again, to one whose claim it refused)
		kOurs,      // our game runs it now
		kAnothers,  // another game does, or none
	};
	constexpr Change OwnerWord(std::uint32_t a_before, std::uint32_t a_now, std::uint32_t a_us)
	{
		return a_now != 0 && a_now == a_us ? Change::kOurs : a_now == a_before ? Change::kNone : Change::kAnothers;
	}

	// A new owner tells the seat of an NPC they found sitting at their next look (NpcSync::SEAT_INTERVAL), a moment after the
	// word that they run it. A copy that sits is left as it is that long, rather than stood up and seated again.
	constexpr auto WORD_WAIT = std::chrono::seconds(1);
	constexpr bool WaitsForWord(bool a_told, Clock::duration a_sinceChange, bool a_walks)
	{
		return !a_told && !a_walks && a_sinceChange < WORD_WAIT;
	}

	// Whether its owner's copy walks, by the last of the places their states gave it (oldest first, each with at, x and y).
	// Not by the speed they say: a graph's own number, which nothing says is 0 in every chair. A copy that sits is walked off
	// only by an owner's that goes away from the seat: theirs can still be getting in (its entry moves it onto the seat) when
	// ours, put straight in, sits already.
	constexpr auto  WALK_SPAN = std::chrono::milliseconds(300);  // looked back over
	constexpr auto  WALK_LEAST = std::chrono::milliseconds(80);  // less than this between the first and the last says nothing
	constexpr float WALK_SPEED = 25.0f;                          // units a second
	template <class Points>
	bool Walks(const Points& a_points, float a_seatX, float a_seatY, bool a_sits)
	{
		if (a_points.empty()) {
			return false;
		}
		const auto& last = a_points.back();
		auto        first = last;
		for (const auto& point : a_points) {
			if (last.at - point.at <= WALK_SPAN) {
				first = point;
				break;
			}
		}
		const auto span = last.at - first.at;
		if (span < WALK_LEAST) {
			return false;
		}
		if (std::hypot(last.x - first.x, last.y - first.y) < WALK_SPEED * std::chrono::duration<float>(span).count()) {
			return false;
		}
		return !a_sits || std::hypot(last.x - a_seatX, last.y - a_seatY) > std::hypot(first.x - a_seatX, first.y - a_seatY);
	}

	// Which furniture a copy counts as in. One getting up already (its own AI had it a moment, around a save) is on its way
	// out: it is taken out and put in afresh, never held in the middle of that.
	struct In
	{
		bool target = false;
		bool other = false;
	};
	constexpr In InFurniture(bool a_in, bool a_isTarget, bool a_onActor, std::int32_t a_sitState)
	{
		if (!a_in || a_onActor) {
			return {};
		}
		using enum StandInSeat::SitState;
		const auto state = static_cast<StandInSeat::SitState>(a_sitState);
		const bool target = a_isTarget && state != kWantToStand && state != kWantToWake;
		return { .target = target, .other = !target };
	}

	// Who has a marker of the furniture a copy is to go into, when none is free (Seats::MakeRoom). The engine turns the copy away
	// while anyone has it (SnapIntoInteraction asks HasFreeMarker first, +BB33A0), and says nothing.
	struct User
	{
		bool player = false;    // our own player
		bool gone = false;      // disabled, deleted, or a copy of ours on its way out
		bool inIt = false;      // the furniture its AI process has is this one
		bool up = false;        // its sit state is none at all
		bool mirrored = false;  // a copy of an NPC another game runs, whose owner told of no seat, with nothing else holding it here
	};
	enum class Room
	{
		kLeave,    // theirs
		kFree,     // nobody is in it: the marker is given back
		kStandUp,  // our copy lay down in it by its own AI (after a load, before its owner's states came), and its owner's is up
	};
	constexpr Room RoomFrom(const User& a_user)
	{
		if (a_user.player) {
			return Room::kLeave;
		}
		if (a_user.gone || (!a_user.inIt && a_user.up)) {
			return Room::kFree;
		}
		return a_user.inIt && a_user.mirrored ? Room::kStandUp : Room::kLeave;
	}

	// What a step does to Puppets::Hold. a_ours: the hold is the seat's. A kill move, a grab or a frame copy holds a copy too
	// (such a one counts as busy), and theirs is never let go of here.
	enum class Grip
	{
		kKeep,
		kTake,
		kLetGo,
	};
	constexpr Grip GripFor(StandInSeat::Act a_act, bool a_ours)
	{
		using enum StandInSeat::Act;
		return a_act == kHold && !a_ours ? Grip::kTake : a_act == kFollow && a_ours ? Grip::kLetGo : Grip::kKeep;
	}
}
