#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

// When a friend's stand-in is told to the game as loaded again, once it is dressed (RemotePlayers). The send is the
// engine's own, the call the game makes as a reference's 3D comes in (Equipment::SendLoaded, +52D9A0, ID 2201668).
//
// Mods that change how a character looks act on the game's load event (TESObjectLoadedEvent) and on its equip event. A
// stand-in's 3D comes in naked. Its base has no outfit (Face::MakeBase), and its friend's clothes go on only once that 3D
// is loaded and settled (Equipment::ReadyForItems), a moment later. So at its load event such a mod saw a stand-in in
// nothing. At each equip event it saw no better, because the engine sends that event as it takes the item (+CAD0A0, ID
// 2230478, its send through +52CBC0), before the item's model is in the actor's biped. High Heels System, for one, reads
// the height to lift a character by from the models in its biped. It updates the player's own biped by hand first, so
// heels showed in the wearer's own game, and a friend in heels stood on the ground in every other game.
//
// So once a stand-in is dressed (Dressed), and its biped holds the clothes it was given or SETTLE_WAIT has passed (an item
// with no model for its race never shows there), the load event is sent for it once more. It is the same event the engine
// sends as a reference comes into an attached cell (TESObjectREFR::MoveRefToNewSpace, +514F80, sends it with no unload
// before it), so every listener already takes it for a character it knows. It goes out once for each dressing, and a
// dressing that lands before the last one was told starts the wait again. Kept free of the game so it can be tested.
namespace StandInLoaded
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	// Longest wait for the biped to hold the clothes, after which the event goes out whatever it holds.
	inline constexpr auto SETTLE_WAIT = 3s;

	struct State
	{
		std::uint64_t                    dressings = 0;  // dressings put on the stand-in
		std::uint64_t                    told = 0;       // the dressing the last event was sent for
		std::optional<Clock::time_point> dressedAt;      // when the last dressing was put on
		std::vector<std::uint32_t>       armor;          // the armor of the last dressing, sorted
	};

	// A dressing was put on the stand-in now, a_armor being the armor in it (sorted). A fresh one (its clothes given to an
	// emptied stand-in) always counts. A change put on over what it wears counts only when its armor differs from the last
	// dressing's, so a gun or a grenade changed alone sends nothing.
	inline void Dressed(State& a_state, Clock::time_point a_now, std::vector<std::uint32_t> a_armor, bool a_fresh)
	{
		if (!a_fresh && a_armor == a_state.armor) {
			return;
		}
		a_state.armor = std::move(a_armor);
		++a_state.dressings;
		a_state.dressedAt = a_now;
	}

	// Whether a dressing waits to be told. Only then is its biped looked at.
	inline bool Pending(const State& a_state)
	{
		return a_state.told < a_state.dressings;
	}

	// Whether to send the load event for the stand-in now. It needs 3D and a dressing not yet told, and its biped has to
	// hold what it was given or SETTLE_WAIT has to have passed since. Marks the dressing told when it says yes.
	inline bool Due(State& a_state, bool a_has3D, bool a_bipedHolds, Clock::time_point a_now)
	{
		if (!a_has3D || a_state.told >= a_state.dressings || !a_state.dressedAt) {
			return false;
		}
		if (!a_bipedHolds && a_now - *a_state.dressedAt < SETTLE_WAIT) {
			return false;
		}
		a_state.told = a_state.dressings;
		return true;
	}
}
