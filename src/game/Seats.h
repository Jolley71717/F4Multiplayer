#pragma once

#include "game/ArmorFrames.h"
#include "game/NpcSeatCopy.h"
#include "game/StandInSeat.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>

// The engine's half of furniture two kinds of copies are put in: a friend's stand-in (RemotePlayers' UpdateSeat) and an NPC
// another game runs (NpcSync's StepSeat). What an actor of ours sits in, whether furniture here is a seat a copy can take, which
// of it is the one another game names, and whether a copy can be sent in. The rules are StandInSeat's and NpcSeatRules'. Main
// thread.
namespace Seats
{
	using Clock = std::chrono::steady_clock;

	constexpr auto LOOK_INTERVAL = std::chrono::seconds(1);  // none found: looked for again this often (its 3D may still be coming)
	constexpr int  LOOKS_SAID = 3;                           // looks that found none before that is logged

	// The furniture an actor uses, as StandInSeat::Tell and NpcSeatRules::Tell take it.
	struct Used
	{
		StandInSeat::Own own;
		bool             rests = false;  // a chair, a couch, a bed: NpcSeatCopy::Kinds::Rests of its base
	};
	[[nodiscard]] Used Read(RE::Actor* a_actor, bool a_powerArmor);

	// A plain seat or bed: never a terminal, a workbench, a station or a power armor frame.
	[[nodiscard]] bool IsSeatBase(const RE::TESBoundObject* a_base);

	// Furniture the copy can be put in: a seat, enabled, its 3D in, and where the copy is.
	[[nodiscard]] bool Usable(RE::TESObjectREFR* a_ref, const RE::Actor* a_actor);

	// The furniture classes a base carries (its FurnitureClass* keywords: Relaxation, Work, ...), for the log.
	[[nodiscard]] std::string Classes(const RE::TESBoundObject* a_base);

	// A copy's search for its seat, started afresh ({}) for another one.
	struct Search
	{
		RE::ObjectRefHandle ref;       // ours of it, once found (StandInSeat::Pick)
		Clock::time_point   lookAt{};  // none found yet: looked for again then
		int                 looks = 0;  // looks that found none
	};
	// Our copy of the furniture another game names (StandInSeat::Pick), kept once found.
	[[nodiscard]] RE::NiPointer<RE::TESObjectREFR> Find(Search& a_search, const Protocol::Seat& a_seat, const RE::Actor* a_actor, Clock::time_point a_now);

	// Before a copy is sent into furniture with no marker free: a marker whose user isn't in it is given back, and a copy that lies
	// in it against its owner's word (a_mirrored says which are such) is stood up (NpcSeatCopy::RoomFrom). What was done, for
	// the log; empty with a marker free, or nothing to do.
	[[nodiscard]] std::string MakeRoom(RE::TESObjectREFR* a_furniture, const std::function<bool(RE::Actor*)>& a_mirrored = {});

	// Whether a marker of it is free, and who has the others, for the log.
	[[nodiscard]] std::string UsersOf(RE::TESObjectREFR* a_furniture);

	// The copy can be sent into furniture: its 3D is in and it has the AI process furniture use works on (Puppets::FurnitureOf
	// reads the seat from it), and has had both StandInSeat::READY_AFTER of play. a_since: since when, kept for that copy.
	[[nodiscard]] bool Ready(std::optional<ArmorFrames::PlayTime>& a_since, RE::Actor* a_actor, ArmorFrames::PlayTime a_played);
}
