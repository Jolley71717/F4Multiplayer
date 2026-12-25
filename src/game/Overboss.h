#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace Protocol
{
	struct BossShield;
}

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

	// How his shield stands in the game that runs him, for our copy to follow (OverbossRules::ShieldFollower).
	void OnShield(const Protocol::BossShield& a_shield);

	// Where it stands in ours, to tell the others, when our game runs him and there is something to say.
	[[nodiscard]] std::optional<Protocol::BossShield> TakeShield();

	// The session is over.
	void Reset();

	// For `net status`.
	[[nodiscard]] std::string Describe();
}
