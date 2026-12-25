#pragma once

#include <cstdint>
#include <string>

namespace RE
{
	class NiPoint3;
}

// Overboss Colter's fight for every player in the arena (OverbossRules.h says what and why). Main thread.
namespace Overboss
{
	// Every frame in play; a_active: in a session.
	void Frame(bool a_active);

	// A friend's own shot burst in our game (WeaponFire::ApplyExplosion): a Thirst Zapper's on him is told to the shield's script.
	void OnFriendsBurst(std::uint32_t a_playerId, std::uint32_t a_explosion, const RE::NiPoint3& a_at);

	// For `net status`.
	[[nodiscard]] std::string Describe();
}
