#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

// The NPCs our player put something on that lasts: a perk's activation (Intimidation, Animal Friend and Wasteland
// Whisperer pacify the target, Robotics Expert's hack shuts a robot down, sets it to self-destruct, sets it on its own
// side or takes it into the player's command), a spell or a weapon's effect our player cast on it (the Mesmetron's
// frenzy, the Cryolator's freeze, Iron Fist's paralysis), or such an effect the NPC cast on itself right after our
// player's touch (Intimidation's hold-up spell is the target's own cast; the hacked robot's meltdown cloak is its own
// ability). Such an effect holds only in the game that runs the NPC: in any other game the NPC is a copy, with its AI
// off and its state mirrored from the runner's, whose NPC never had the effect. A player hacked a robot to
// self-destruct and it blew up for them only: the robot's death came from a game that no longer ran it, and not within
// the server's 10 s of a fight (the hack's terminal on the Pip-Boy, then the countdown), so it was dropped.
//
// So our game takes such an NPC over and keeps it for as long as the effect lasts, as it keeps one our player hits or
// talks to: claimed again every CLAIM_INTERVAL (NpcSync::OnLocalInteraction: a takeover of a friend's NPC, a claim of
// ours that refuses a friend's hit the takeover, and NpcHold's fight, so no hand-off gives it away), and its death,
// whenever it comes, from the game that runs it. Held while any of these lasts:
//   - TOUCH_HOLD after our player's last touch (an activation, an effect of ours), not counting time our game stood
//     stopped by a menu (the hack's terminal is on the Pip-Boy, however long the player reads it);
//   - an effect booked as ours is still on it (EffectBegan; the game reads the NPC's active effects);
//   - it went unconscious after our touch (Robotics Expert's shutdown is SetUnconscious, no effect);
//   - it became a commanded actor after our touch (Intimidation's command, Robotics Expert's);
//   - it was hostile to our player at or after our touch and no longer is (a turret a hacked terminal turned to our
//     side: its factions, no effect; a pacified raider).
// Never for one gone from our loaded world or dead (NpcHold keeps one falling until its death is reported). A spawn a
// friend's game made is never handed over (the server keeps it with its maker): the claims still note us fighting it,
// so a death of ours (the self-destruct) is believed; its effect stays ours alone.
//
// Pure, so it is tested (tests/EffectHoldTests.cpp); NpcSync feeds it and acts on its verdicts.
namespace EffectHold
{
	using Clock = std::chrono::steady_clock;

	constexpr auto        TOUCH_HOLD = std::chrono::seconds(10);       // as long as a hit keeps one (NpcHold::FOUGHT)
	constexpr auto        ATTRIBUTE_WINDOW = std::chrono::seconds(5);  // a self-cast effect this soon after our touch is the touch's
	constexpr auto        CLAIM_INTERVAL = std::chrono::seconds(2);    // as a talk's (NpcSync's TALK_CLAIM_INTERVAL)
	constexpr std::size_t MAX_NPCS = 64;                               // a crowd pacified at once is a handful
	constexpr std::size_t MAX_EFFECTS = 8;                             // effects booked per NPC

	// Who cast an effect that began on an NPC, as our game sees it.
	enum class Caster : std::uint8_t
	{
		kOurPlayer,  // our player (a spell, a weapon's enchantment, a perk's hit spell)
		kItself,     // the NPC on itself, or nobody named (a script's Cast with the NPC as source, an ability added)
		kOther,      // anyone else: an NPC, a friend's stand-in (their game deals with their own effects)
	};

	// What our game sees of a held NPC as it is judged.
	struct Facts
	{
		bool here = false;         // loaded, not deleted or disabled
		bool dead = false;         // dead or dying
		bool effectOn = false;     // an effect booked for it (Effects) is still on it and active
		bool unconscious = false;  // its life state is unconscious
		bool commanded = false;    // the engine has it as a commanded actor
		bool hostileToUs = false;  // it is hostile to our player
	};

	enum class Why : std::uint8_t
	{
		kNone,         // not held (forgotten)
		kTouch,        // our player's touch, within TOUCH_HOLD
		kEffect,       // an effect of ours is on it
		kUnconscious,  // it went unconscious after our touch
		kCommanded,    // it became a commanded actor after our touch
		kCalmed,       // hostile to our player at or after our touch, and no longer
	};

	struct Verdict
	{
		Why  why = Why::kNone;
		bool claim = false;  // claim it now (OnLocalInteraction)
		bool began = false;  // the first verdict of this hold: log it
	};

	class Book
	{
	public:
		// Our player touched the NPC: activated it (a talk or a perk's activation) or cast an effect on it.
		void Touched(std::uint32_t a_id, Clock::time_point a_now)
		{
			if (auto* entry = Make(a_id, a_now)) {
				entry->touchedAt = a_now;
			}
		}

		// An effect began on the NPC: booked as ours when our player cast it (a touch too), or when the NPC cast it on
		// itself within ATTRIBUTE_WINDOW of our touch. True if booked.
		bool EffectBegan(std::uint32_t a_id, std::uint32_t a_effect, Caster a_caster, Clock::time_point a_now)
		{
			if (a_effect == 0 || a_caster == Caster::kOther) {
				return false;
			}
			Entry* entry = nullptr;
			if (a_caster == Caster::kOurPlayer) {
				entry = Make(a_id, a_now);
				if (entry) {
					entry->touchedAt = a_now;
				}
			} else if (const auto it = entries.find(a_id); it != entries.end() && a_now - it->second.touchedAt < ATTRIBUTE_WINDOW) {
				entry = &it->second;
			}
			if (!entry) {
				return false;
			}
			if (std::ranges::contains(entry->effects, a_effect)) {
				return true;
			}
			if (entry->effects.size() >= MAX_EFFECTS) {
				return false;
			}
			entry->effects.push_back(a_effect);
			return true;
		}

		// Our game is stopped by a menu this frame (GameStop::Now): a touch that is still holding does not age meanwhile.
		void Stopped(Clock::time_point a_now)
		{
			for (auto& [id, entry] : entries) {
				if (a_now - entry.touchedAt < TOUCH_HOLD) {
					entry.touchedAt = a_now;
				}
			}
		}

		// The effects booked for an NPC, for the game to look for among its active effects.
		[[nodiscard]] const std::vector<std::uint32_t>& Effects(std::uint32_t a_id) const
		{
			static const std::vector<std::uint32_t> none;
			const auto it = entries.find(a_id);
			return it == entries.end() ? none : it->second.effects;
		}

		// The NPCs in the book, to judge each scan.
		[[nodiscard]] std::vector<std::uint32_t> Ids() const
		{
			std::vector<std::uint32_t> ids;
			ids.reserve(entries.size());
			for (const auto& [id, entry] : entries) {
				ids.push_back(id);
			}
			return ids;
		}

		// Whether the NPC is still held, and whether to claim it now. One not held is forgotten.
		Verdict Judge(std::uint32_t a_id, const Facts& a_facts, Clock::time_point a_now)
		{
			const auto it = entries.find(a_id);
			if (it == entries.end()) {
				return {};
			}
			auto& entry = it->second;
			if (!a_facts.here || a_facts.dead) {
				entries.erase(it);
				return {};
			}
			// The states count only once they came after the touch: a robot already down that our player woke, an NPC some
			// quest commands, are not ours to hold.
			if (!entry.judged) {
				entry.judged = true;
				entry.wasUnconscious = a_facts.unconscious;
				entry.wasCommanded = a_facts.commanded;
			}
			if (!a_facts.unconscious) {
				entry.wasUnconscious = false;
			}
			if (!a_facts.commanded) {
				entry.wasCommanded = false;
			}
			if (a_facts.hostileToUs) {
				entry.wasHostile = true;
			}
			Verdict verdict;
			if (a_now - entry.touchedAt < TOUCH_HOLD) {
				verdict.why = Why::kTouch;
			} else if (a_facts.effectOn && !entry.effects.empty()) {
				verdict.why = Why::kEffect;
			} else if (a_facts.unconscious && !entry.wasUnconscious) {
				verdict.why = Why::kUnconscious;
			} else if (a_facts.commanded && !entry.wasCommanded) {
				verdict.why = Why::kCommanded;
			} else if (entry.wasHostile && !a_facts.hostileToUs) {
				verdict.why = Why::kCalmed;
			} else {
				entries.erase(it);
				return {};
			}
			verdict.began = !entry.logged;
			entry.logged = true;
			if (a_now >= entry.nextClaim) {
				entry.nextClaim = a_now + CLAIM_INTERVAL;
				verdict.claim = true;
			}
			return verdict;
		}

		void Forget(std::uint32_t a_id) { entries.erase(a_id); }
		void Clear() { entries.clear(); }
		[[nodiscard]] std::size_t Size() const { return entries.size(); }
		[[nodiscard]] bool        Holds(std::uint32_t a_id) const { return entries.contains(a_id); }

	private:
		struct Entry
		{
			Clock::time_point          touchedAt{};
			Clock::time_point          nextClaim{};
			std::vector<std::uint32_t> effects;  // magic effects booked as ours (EffectSetting form IDs)
			bool                       judged = false;
			bool                       wasUnconscious = false;
			bool                       wasCommanded = false;
			bool                       wasHostile = false;  // seen hostile to our player since the touch
			bool                       logged = false;
		};

		// The NPC's entry, made if there is room: a full book makes room from touches long over with no effect booked.
		Entry* Make(std::uint32_t a_id, Clock::time_point a_now)
		{
			if (const auto it = entries.find(a_id); it != entries.end()) {
				return &it->second;
			}
			if (entries.size() >= MAX_NPCS) {
				std::erase_if(entries, [&](const auto& a_entry) { return a_entry.second.effects.empty() && a_now - a_entry.second.touchedAt >= TOUCH_HOLD; });
				if (entries.size() >= MAX_NPCS) {
					return nullptr;
				}
			}
			auto& entry = entries[a_id];
			entry.touchedAt = a_now;
			return &entry;
		}

		std::unordered_map<std::uint32_t, Entry> entries;
	};
}
