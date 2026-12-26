#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <unordered_map>

// Whether our game offers to run an NPC nobody runs while friends' stages of the NPC's quest still wait here. Such a
// stage may be the one that moves the NPC. Until it is set our copy stands where the quest had it before, and run by us
// that place would become the place for everyone. MS09, 00022A00: its 750 moves Edward Deegan (00047EC1) from Cabot House
// to Parsons and restrains him there. A friend whose 750 waited for a conversation to end ran him in Cabot House, and a
// player past 750 who walked in had theirs pulled back out of Parsons (NpcPlace::Decide, one interior for both), where
// nothing in the game puts him again.
//
// So no offer is made while a stage waits, for LIMIT at most. After that our game offers as it always did, and says why in
// the log. The catch-up of a join or a load needs no rule of its own: nothing is offered before the session's state is in
// (SessionDeaths::MayClaim), and its stages are queued in that same call (WorldSync::ApplyWorldState). Kept free of the game
// so it can be tested.
namespace QuestNpcHold
{
	using Clock = std::chrono::steady_clock;

	// How long an NPC is left to nobody for a waiting stage. A stage held by a scene comes within 30 s (SceneHold::MAX_HOLD);
	// a conversation has no end of its own.
	inline constexpr auto LIMIT = std::chrono::seconds(60);
	// Not asked about for this long (unloaded, or run by a friend meanwhile), its time starts again.
	inline constexpr auto GAP = std::chrono::seconds(5);

	// What an NPC waits for: a shared quest with an alias that holds it, and the first stage waiting there.
	struct Cause
	{
		std::uint32_t quest = 0;
		std::uint16_t stage = 0;
		bool          talk = false;  // our player's conversation or scene is what holds the stages back now
	};

	enum class Say : std::uint8_t
	{
		kNothing,
		kHeld,    // the first time it is held back
		kGaveUp,  // LIMIT is up: offered from now on, whatever still waits
	};

	struct Answer
	{
		bool hold = false;
		Say  say = Say::kNothing;
	};

	class Book
	{
	public:
		// One scan's look at an NPC nobody runs, that isn't our companion and isn't busy with our player.
		Answer Ask(std::uint32_t a_npc, const std::optional<Cause>& a_cause, Clock::time_point a_now)
		{
			if (!a_cause) {
				npcs.erase(a_npc);
				return {};
			}
			const auto [it, fresh] = npcs.try_emplace(a_npc, Entry{ a_now, a_now, false });
			auto& entry = it->second;
			if (entry.gaveUp) {
				return {};
			}
			if (a_now - entry.asked >= GAP) {
				entry.since = a_now;
			}
			entry.asked = a_now;
			if (a_now - entry.since >= LIMIT) {
				entry.gaveUp = true;
				return { false, Say::kGaveUp };
			}
			return { true, fresh ? Say::kHeld : Say::kNothing };
		}

		// Forgets every NPC a_waits says no stage waits for any more, so a later wait counts from its own start.
		template <class Waits>
		void Keep(Waits&& a_waits)
		{
			std::erase_if(npcs, [&](const auto& a_entry) { return !a_waits(a_entry.first); });
		}

		void Clear() { npcs.clear(); }

		[[nodiscard]] std::size_t Size() const { return npcs.size(); }

	private:
		struct Entry
		{
			Clock::time_point since;
			Clock::time_point asked;
			bool              gaveUp = false;
		};

		std::unordered_map<std::uint32_t, Entry> npcs;
	};
}
