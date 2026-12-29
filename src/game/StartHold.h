#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

// An NPC that is on and loaded here, died in a friend's game, and is needed alive by a quest of ours that starts as our player
// comes to its place: Quincy's Clint, Tessa and Baker (DN109, which takes no dead one and gives Clint and Tessa what they drop).
// They load before our player crosses into Quincy, and killed at once the quest could never start. So the kill waits, the NPC
// held still meanwhile (StartHolds.cpp), until the quest runs and has taken it, our player leaves, or they have been in the
// place a while with no quest. The game's story manager gets the event as our player's cell changes (+D5C4D0, ID 2232940), on
// foot and by fast travel alike (+D56330, ID 2232905, puts our player in the cell in the same call that loads it), and works
// it off over later frames. Kept free of the game so it can be tested.
namespace StartHold
{
	using Duration = std::chrono::steady_clock::duration;

	// How long our player is in the place before a quest that hasn't started is taken not to.
	inline constexpr Duration START_WAIT = std::chrono::seconds(10);
	// How long a quest that started has to take the NPC.
	inline constexpr Duration TAKE_WAIT = std::chrono::seconds(5);
	// How long it has with the NPC, its start-up stage's work done (Quincy's gives them their items), before the kill.
	inline constexpr Duration SETTLE = std::chrono::seconds(2);
	// The most one look counts: a pause or a loading screen between two of them is no time in the place.
	inline constexpr Duration LONGEST_LOOK = std::chrono::milliseconds(250);

	struct Facts
	{
		bool here = false;     // the NPC stands loaded here, alive
		bool wanted = false;   // its death still waits to be done here
		bool started = false;  // the quest runs, or has run
		bool taken = false;    // ... and has the NPC in an alias
		bool inPlace = false;  // our player is in the place it starts at
	};

	enum class Verdict : std::uint8_t
	{
		kHold,        // still
		kLetGo,       // our player left it, or it isn't to die here after all: as it was, and no kill now
		kStarted,     // the quest has it: killed
		kNotStarted,  // no quest came of it: killed
	};

	class Book
	{
	public:
		void Hold(std::uint32_t a_ref, std::uint32_t a_quest) { held.try_emplace(a_ref, Held{ .quest = a_quest }); }

		// Held, and not to be killed yet.
		[[nodiscard]] bool Holds(std::uint32_t a_ref) const { return held.contains(a_ref); }
		// Held once with nothing come of it: not held again.
		[[nodiscard]] bool GaveUp(std::uint32_t a_ref) const { return gaveUp.contains(a_ref); }

		[[nodiscard]] std::uint32_t QuestOf(std::uint32_t a_ref) const
		{
			const auto it = held.find(a_ref);
			return it != held.end() ? it->second.quest : 0;
		}

		[[nodiscard]] std::vector<std::uint32_t> Ids() const
		{
			std::vector<std::uint32_t> ids;
			ids.reserve(held.size());
			for (const auto& [id, entry] : held) {
				ids.push_back(id);
			}
			std::ranges::sort(ids);
			return ids;
		}

		// One look at a held one in the world, a_since after the last. Any verdict but kHold ends the hold.
		Verdict Judge(std::uint32_t a_ref, const Facts& a_facts, Duration a_since)
		{
			const auto it = held.find(a_ref);
			if (it == held.end()) {
				return Verdict::kLetGo;
			}
			auto&      entry = it->second;
			const auto since = std::clamp(a_since, Duration::zero(), LONGEST_LOOK);
			auto       verdict = Verdict::kHold;
			if (!a_facts.here || !a_facts.wanted) {
				verdict = Verdict::kLetGo;
			} else if (a_facts.started) {
				entry.taken = a_facts.taken ? entry.taken + since : Duration::zero();
				entry.started += since;
				if (entry.taken >= SETTLE) {
					verdict = Verdict::kStarted;
				} else if (!a_facts.taken && entry.started >= TAKE_WAIT) {
					verdict = Verdict::kNotStarted;
				}
			} else {
				entry.inPlace = a_facts.inPlace ? entry.inPlace + since : Duration::zero();
				if (entry.inPlace >= START_WAIT) {
					verdict = Verdict::kNotStarted;
				}
			}
			if (verdict == Verdict::kNotStarted) {
				gaveUp.insert(a_ref);
			}
			if (verdict != Verdict::kHold) {
				held.erase(it);
			}
			return verdict;
		}

		void Clear()
		{
			held.clear();
			gaveUp.clear();
		}

		[[nodiscard]] bool        Empty() const { return held.empty(); }
		[[nodiscard]] std::size_t Size() const { return held.size(); }

	private:
		struct Held
		{
			std::uint32_t quest = 0;
			Duration      inPlace{};
			Duration      started{};
			Duration      taken{};
		};
		std::unordered_map<std::uint32_t, Held> held;
		std::unordered_set<std::uint32_t>       gaveUp;
	};

	// What makes an NPC still, each part put on only where it wasn't so already, and taken off only where we put it on.
	struct Stillness
	{
		bool  aiOff = false;
		bool  ghost = false;
		float aggression = 0.0f;  // taken off its aggression (a temporary modifier)

		[[nodiscard]] bool Any() const { return aiOff || ghost || aggression != 0.0f; }
	};

	// An aggression no actor is hostile with: the engine's test (Actor::GetHostileToActor +C7BBA0, ID 2229968, and +C7B260, ID
	// 2229965) answers no for -1 before it looks at factions.
	inline constexpr float NOT_HOSTILE = -1.0f;

	[[nodiscard]] constexpr Stillness ToStill(bool a_aiOn, bool a_ghost, float a_aggression)
	{
		return { .aiOff = a_aiOn, .ghost = !a_ghost, .aggression = a_aggression > NOT_HOSTILE ? a_aggression - NOT_HOSTILE : 0.0f };
	}
}
