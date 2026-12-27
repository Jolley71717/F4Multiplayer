#pragma once

#include "oldgame/EnemyRules.h"

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

// Shared deaths and health of enemies on old Fallout 4, the game's side. What is decided is in oldgame/EnemyRules.h. This reads
// the actors loaded here, hears whom our player hits, and kills or changes the health of one when told to. No hook, and no
// virtual function replaced. Off, with a reason in the log, unless every address it needs is there (oldgame/Parts.h).
//
// All of it on the main thread between frames or under the core's lock, but for the hit event, which comes on any thread and
// only leaves a number behind.
namespace OldGame::Enemies
{
	using Clock = EnemyRules::Clock;

	// Our sink on the game's hit event, once the game's data is there. False: it can't be, and the part stays off.
	bool Install();

	void Welcomed(std::uint32_t a_local, std::uint64_t a_session, Clock::time_point a_now);
	void Left(Clock::time_point a_now);
	void Hear(std::span<const std::uint8_t> a_data, Clock::time_point a_now);

	void BeforeLoad(Clock::time_point a_now);
	void Loaded(Clock::time_point a_now);

	// One frame in the world.
	void Frame(Clock::time_point a_now);

	// For the test build's dev channel (oldgame/Dev.cpp): the ones known here, bodies too, and whether one is shared.
	[[nodiscard]] std::vector<RE::ActorHandle> Handles();
	[[nodiscard]] std::string_view             Describe(std::uint32_t a_id);

	// What is to be sent, reliably and in order.
	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOut();
}
