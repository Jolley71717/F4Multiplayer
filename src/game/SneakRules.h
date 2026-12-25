#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// Sneaking as two (docs/DESIGN.md, "Sneaking as two"): every NPC notices each player by that player's own sneaking,
// whichever game runs the NPC, and a sneak attack counts for the player the real NPC has not noticed. The game's own sum
// stays; only what it reads of a friend's stand-in, and what our own player's sneak attack is told of a copy, comes from the
// game that knows. The game's side is Sneaking.cpp. No game here: tests/SneakTests.cpp.
//
// What the engine's detection job reads is ready in fixed tables of atomics (Friends, Sights): no lock, no memory taken,
// no form looked up. They are written on the main thread alone.
namespace SneakRules
{
	using Clock = std::chrono::steady_clock;
	using namespace std::chrono_literals;

	inline constexpr auto LOOK_EVERY = 250ms;  // our own player, and the NPCs we run near a friend who sneaks
	inline constexpr auto SAY_AGAIN = 2000ms;  // a word on an NPC that has not changed, so one that is not said again is over
	inline constexpr auto KEEP = 5000ms;       // how long a runner's word holds
	inline constexpr int  WORTH_LEVEL = 10;    // a level this much another is said at once (the eye opens by it)
	// The engine's answer when it has nothing worked out (+C97060, ID 2230190), and also for an NPC too far off to notice anybody: only
	// after so many in a row is it the second.
	inline constexpr int NO_LEVEL = -1000;
	inline constexpr int SURE_AFTER = 3;

	// ---- our own player, said to the others ----

	// Whether a player's numbers changed enough to be said: by less, no NPC notices them any differently.
	[[nodiscard]] inline bool Worth(const Protocol::SneakSelf& a_was, const Protocol::SneakSelf& a_now)
	{
		const auto moved = [](float a_a, float a_b, float a_by) { return std::fabs(a_a - a_b) >= a_by; };
		return a_was.lightFoot != a_now.lightFoot || a_was.moves != a_now.moves || a_was.runs != a_now.runs || moved(a_was.agility, a_now.agility, 0.5f) || moved(a_was.sneak, a_now.sneak, 0.5f) ||
		       moved(a_was.noise, a_now.noise, 0.02f) || moved(a_was.weight, a_now.weight, 0.5f) || moved(a_was.light, a_now.light, 3.0f) ||
		       moved(a_was.lightTimes, a_now.lightTimes, 0.01f) || moved(a_was.lightPlus, a_now.lightPlus, 0.5f) || moved(a_was.moving, a_now.moving, 0.01f) ||
		       moved(a_was.unseen, a_now.unseen, 1.0f);
	}

	// A number as it may be said: one the game has as none is a_else.
	[[nodiscard]] inline float Sound(float a_v, float a_else)
	{
		return std::isfinite(a_v) ? std::clamp(a_v, -Protocol::SneakSelf::MOST, Protocol::SneakSelf::MOST) : a_else;
	}

	class SelfTeller
	{
	public:
		// Whether to say it: the first, and each change worth it.
		[[nodiscard]] bool Say(const Protocol::SneakSelf& a_self)
		{
			if (said && !Worth(*said, a_self)) {
				return false;
			}
			said = a_self;
			return true;
		}
		void Clear() { *this = {}; }

	private:
		std::optional<Protocol::SneakSelf> said;
	};

	// ---- the engine's sum, asked of a friend's stand-in ----

	// What the sum is given of the one who may be noticed (RE::DetectionFormulaData, filled by +CC00C0, ID 2230824).
	struct Asked
	{
		float agility = 0;
		float sneak = 0;
		float light = 0;       // on them
		float seenLight = 0;   // the same as this observer has it (one who sees in the dark: more)
		float weight = 0;
		float noise = 0;
		float visibility = 1;  // of 1: the weather, a cover, an invisibility that is not whole
		float sightRange = 0;  // how far off this observer would see them, the visibility reckoned in
		bool  unseen = false;
		bool  moving = false;
		bool  running = false;
		bool  sneaking = false;
		bool  operator==(const Asked&) const = default;
	};

	// The same with the friend's own numbers. Their perks were reckoned in their own game, where the perks' conditions hold.
	// How much seen moving counts (SneakSelf::moving) is asked by the sum itself, and answered there.
	[[nodiscard]] inline Asked Theirs(const Protocol::SneakSelf& a_self, Asked a_asked)
	{
		a_asked.agility = a_self.agility;
		a_asked.sneak = a_self.sneak;
		const auto night = a_asked.light > 0.0f ? a_asked.seenLight / a_asked.light : 1.0f;
		a_asked.light = a_self.light;
		a_asked.seenLight = (std::max)(0.0f, a_self.light * night * a_self.lightTimes + a_self.lightPlus);
		a_asked.weight = a_self.weight;
		a_asked.noise = a_self.noise;
		a_asked.unseen = a_self.unseen >= 100.0f;
		if (!a_asked.unseen) {  // whole, the sum has a number of its own for it
			const auto clear = 1.0f - a_self.unseen / 100.0f;
			a_asked.visibility *= clear;
			a_asked.sightRange *= clear;
		}
		// The engine asks the stand-in's movement controller how fast it goes (5 a second and more is moving), and a stand-in is
		// placed where its friend is, so the answer is always that it stands.
		a_asked.moving = a_self.moves;
		a_asked.running = a_self.runs;
		if (a_self.lightFoot) {
			a_asked.running = false;  // as the engine does for entry point 0F
			if (a_asked.sneaking) {
				a_asked.moving = false;
			}
		}
		return a_asked;
	}

	// The friends' numbers by their stand-ins, for the engine's job. One writer; a reader that meets a write tries again a
	// few times and then has none, which is the engine's own answer once.
	class Friends
	{
	public:
		static constexpr std::size_t MOST = 32;  // a session has eight players at most from the menu; past this a stand-in is noticed as the engine has it

		struct Entry
		{
			std::uint32_t       id = 0;  // the stand-in's form
			Protocol::SneakSelf self;
		};

		// The table becomes a_entries (at most MOST).
		void Assign(std::span<const Entry> a_entries) noexcept
		{
			for (std::size_t i = 0; i < slots.size(); ++i) {
				slots[i].Write(i < a_entries.size() ? a_entries[i] : Entry{});
			}
		}
		[[nodiscard]] std::optional<Protocol::SneakSelf> Of(std::uint32_t a_id) const noexcept
		{
			if (a_id == 0) {
				return std::nullopt;
			}
			for (const auto& slot : slots) {
				// The id alone first: nearly every actor asked about is nobody here. Read() has the last word on it.
				if (slot.id.load(std::memory_order_relaxed) == a_id) {
					if (const auto entry = slot.Read(); entry && entry->id == a_id) {
						return entry->self;
					}
				}
			}
			return std::nullopt;
		}

	private:
		struct Slot
		{
			std::atomic<std::uint32_t>        turn{ 0 };  // odd: being written
			std::atomic<std::uint32_t>        id{ 0 };
			std::array<std::atomic<float>, 9> numbers{};
			std::atomic<bool>                 lightFoot{ false };
			std::atomic<bool>                 moves{ false };
			std::atomic<bool>                 runs{ false };

			void Write(const Entry& a_entry) noexcept
			{
				const auto was = turn.load(std::memory_order_relaxed);
				turn.store(was + 1, std::memory_order_relaxed);
				std::atomic_thread_fence(std::memory_order_release);
				id.store(a_entry.id, std::memory_order_relaxed);
				const auto& s = a_entry.self;
				const std::array<float, 9> from{ s.agility, s.sneak, s.noise, s.weight, s.light, s.lightTimes, s.lightPlus, s.moving, s.unseen };
				for (std::size_t i = 0; i < from.size(); ++i) {
					numbers[i].store(from[i], std::memory_order_relaxed);
				}
				lightFoot.store(s.lightFoot, std::memory_order_relaxed);
				moves.store(s.moves, std::memory_order_relaxed);
				runs.store(s.runs, std::memory_order_relaxed);
				turn.store(was + 2, std::memory_order_release);
			}

			[[nodiscard]] std::optional<Entry> Read() const noexcept
			{
				for (int tries = 0; tries < 4; ++tries) {
					const auto before = turn.load(std::memory_order_acquire);
					Entry      out;
					out.id = id.load(std::memory_order_relaxed);
					auto& s = out.self;
					const std::array<float*, 9> to{ &s.agility, &s.sneak, &s.noise, &s.weight, &s.light, &s.lightTimes, &s.lightPlus, &s.moving, &s.unseen };
					for (std::size_t i = 0; i < to.size(); ++i) {
						*to[i] = numbers[i].load(std::memory_order_relaxed);
					}
					s.lightFoot = lightFoot.load(std::memory_order_relaxed);
					s.moves = moves.load(std::memory_order_relaxed);
					s.runs = runs.load(std::memory_order_relaxed);
					std::atomic_thread_fence(std::memory_order_acquire);
					if ((before & 1) == 0 && turn.load(std::memory_order_relaxed) == before) {
						return out;
					}
				}
				return std::nullopt;
			}
		};

		std::array<Slot, MOST> slots;
	};

	// ---- who counts ----

	// An NPC as the HIDDEN line's own look goes through them (+DB66B0, ID 2234111).
	struct Onlooker
	{
		bool dead = false;
		bool teammate = false;     // a player's companion
		bool commanded = false;    // does what a player told them to (a tamed creature)
		bool keptOffLine = false;  // marked not to show there
	};

	// Whether what they have noticed says anything: a companion beside the one who sneaks always knows where they are, and the
	// engine skips them. A companion is one in their player's game alone, so the game that runs an NPC and the game of the one
	// who sneaks each ask, of their own, and the runner says so (Protocol::SNEAK_ASIDE): the copy at the friend's side counts
	// for nothing there either.
	[[nodiscard]] constexpr bool Counts(const Onlooker& a_npc) { return !a_npc.dead && !a_npc.teammate && !a_npc.commanded && !a_npc.keptOffLine; }

	// ---- the runner: what an NPC of ours has noticed of a friend who sneaks ----

	class Watch
	{
	public:
		// a_level: the engine's answer now, or SNEAK_ASIDE for one that does not count here. The level to say, or none: nothing sure yet, or nothing new.
		[[nodiscard]] std::optional<std::int8_t> Look(std::uint32_t a_player, std::uint32_t a_ref, int a_level, Clock::time_point a_now)
		{
			auto& one = seen[{ a_player, a_ref }];
			one.looked = a_now;
			one.nones = a_level == NO_LEVEL ? one.nones + 1 : 0;
			if (a_level == NO_LEVEL && one.nones < SURE_AFTER) {
				return std::nullopt;
			}
			const bool aside = a_level == Protocol::SNEAK_ASIDE;
			const auto level = aside ? Protocol::SNEAK_ASIDE : static_cast<std::int8_t>(std::clamp(a_level, -Protocol::MAX_SNEAK_LEVEL, Protocol::MAX_SNEAK_LEVEL));
			if (one.said && (*one.said == Protocol::SNEAK_ASIDE) == aside && (*one.said > 0) == (level > 0) && std::abs(*one.said - level) < WORTH_LEVEL && a_now - one.saidAt < SAY_AGAIN) {
				return std::nullopt;
			}
			one.said = level;
			one.saidAt = a_now;
			return level;
		}
		// Those not looked at any more (the friend stands up or is gone, the NPC is dead or another's): begun anew.
		void Forget(Clock::time_point a_now)
		{
			std::erase_if(seen, [&](const auto& a_entry) { return a_now - a_entry.second.looked > 2 * LOOK_EVERY; });
		}
		void                      Clear() { seen.clear(); }
		[[nodiscard]] std::size_t Size() const { return seen.size(); }

	private:
		struct One
		{
			std::optional<std::int8_t> said;
			Clock::time_point          saidAt{};
			Clock::time_point          looked{};
			int                        nones = 0;
		};
		std::map<std::pair<std::uint32_t, std::uint32_t>, One> seen;
	};

	// ---- the one who sneaks: what the runners said of their NPCs ----

	class Words
	{
	public:
		void Heard(const Protocol::Sneak& a_msg, Clock::time_point a_now)
		{
			for (const auto& npc : a_msg.npcs) {
				words[npc.refId] = { a_msg.playerId, npc.level, a_now };
			}
		}
		// The words that hold: said lately, by who runs the NPC now (a_runnerOf: 0, nobody). The rest are dropped, so an NPC
		// that changed hands, or whose runner left, has none until its new runner says one.
		template <class RunnerOf>
		[[nodiscard]] std::vector<std::pair<std::uint32_t, std::int8_t>> Live(Clock::time_point a_now, RunnerOf a_runnerOf)
		{
			std::erase_if(words, [&](const auto& a_word) {
				return a_now - a_word.second.at > KEEP || a_word.second.by == 0 || a_runnerOf(a_word.first) != a_word.second.by;
			});
			std::vector<std::pair<std::uint32_t, std::int8_t>> out;
			out.reserve(words.size());
			for (const auto& [ref, word] : words) {
				out.emplace_back(ref, word.level);
			}
			return out;
		}
		void Clear() { words.clear(); }

	private:
		struct Word
		{
			std::uint32_t     by = 0;
			std::int8_t       level = 0;
			Clock::time_point at{};
		};
		std::map<std::uint32_t, Word> words;
	};

	// The same by the copies' forms, for the engine's threads: an id and its level are one number, so never half of each.
	class Sights
	{
	public:
		static constexpr std::size_t MOST = 256;

		// The table becomes a_words (at most MOST). One that stays is never missing in between.
		void Assign(std::span<const std::pair<std::uint32_t, std::int8_t>> a_words) noexcept
		{
			const auto of = [&](std::uint32_t a_id) { return std::ranges::find(a_words, a_id, &std::pair<std::uint32_t, std::int8_t>::first); };
			for (auto& slot : slots) {
				const auto id = IdOf(slot.load(std::memory_order_relaxed));
				if (id == 0) {
					continue;
				}
				const auto it = of(id);
				slot.store(it == a_words.end() ? 0 : Pack(it->first, it->second), std::memory_order_release);
			}
			for (const auto& [id, level] : a_words) {
				if (id == 0 || Held(id)) {
					continue;
				}
				const auto empty = std::ranges::find_if(slots, [](const auto& a_slot) { return a_slot.load(std::memory_order_relaxed) == 0; });
				if (empty == slots.end()) {
					return;
				}
				empty->store(Pack(id, level), std::memory_order_release);
			}
		}
		// The level its runner says. None: no word, or it is one that counts for nothing.
		[[nodiscard]] std::optional<int> Of(std::uint32_t a_id) const noexcept
		{
			const auto level = Held(a_id);
			return level == Protocol::SNEAK_ASIDE ? std::nullopt : level;
		}
		// Its runner says it counts for nothing: the copy here is left out of the HIDDEN line's look.
		[[nodiscard]] bool Aside(std::uint32_t a_id) const noexcept { return Held(a_id) == Protocol::SNEAK_ASIDE; }

		// The highest there is, for the HIDDEN line. None: no word at all.
		[[nodiscard]] std::optional<int> Most() const noexcept
		{
			std::optional<int> most;
			for (const auto& slot : slots) {
				const auto word = slot.load(std::memory_order_acquire);
				const auto level = static_cast<std::int8_t>(word & 0xFF);
				if (IdOf(word) != 0 && level != Protocol::SNEAK_ASIDE) {
					most = (std::max)(most.value_or(-Protocol::MAX_SNEAK_LEVEL), static_cast<int>(level));
				}
			}
			return most;
		}

	private:
		[[nodiscard]] std::optional<int> Held(std::uint32_t a_id) const noexcept
		{
			if (a_id != 0) {
				for (const auto& slot : slots) {
					if (const auto word = slot.load(std::memory_order_acquire); IdOf(word) == a_id) {
						return static_cast<std::int8_t>(word & 0xFF);
					}
				}
			}
			return std::nullopt;
		}

		[[nodiscard]] static constexpr std::uint32_t IdOf(std::uint64_t a_word) { return static_cast<std::uint32_t>(a_word >> 32); }
		[[nodiscard]] static constexpr std::uint64_t Pack(std::uint32_t a_id, std::int8_t a_level)
		{
			return (std::uint64_t{ a_id } << 32) | static_cast<std::uint8_t>(a_level);
		}

		std::array<std::atomic<std::uint64_t>, MOST> slots{};
	};

	// ---- where a runner's word counts ----

	// Whether the copy our player strikes has noticed them, for the sneak attack: its runner's word before the copy's own.
	[[nodiscard]] constexpr int ForSneakAttack(int a_own, std::optional<int> a_word) { return a_word.value_or(a_own); }
	// For the HIDDEN line: whichever noticed our player more. A theft is still judged by the copy here (its own detection,
	// untouched), so the line never says hidden while a witness here sees them.
	[[nodiscard]] constexpr int ForEye(int a_own, std::optional<int> a_word) { return a_word ? (std::max)(a_own, *a_word) : a_own; }
}
