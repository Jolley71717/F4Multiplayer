#pragma once

#include "game/Slices.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <set>
#include <span>
#include <utility>
#include <vector>

// Reads what the game keeps under its quests (scenes, topics, lines) in slices, while the game may load and free it between
// two of them. Free of the game.
//
// Only form IDs are kept from one slice to the next. A freed scene's memory is given to the next one at once, so a pointer kept
// over a frame may lead to nothing, to another form, or to the middle of one. The source is asked by ID each time, looks each
// form up again, and leaves nothing of the game's in the caller's hands.
namespace ChildWalk
{
	using Form = std::uint32_t;

	enum class State : std::uint8_t
	{
		kHere,  // the quest's children are in memory, whole, and stay so while they are read
		kAway,  // they aren't: the quest isn't running, or its place isn't loaded
		kBusy,  // they are being loaded or freed now, or it can't be told: ask again
	};

	// One try at a lock of the game's (BSSpinLock: the thread that has it, and how often), as +49DE10 takes it: 0 to 1, then the
	// owner. Not BSSpinLock::try_lock (+1659680, ID 2267902), which counts from 0x80000001 as a read-write lock's writer does:
	// neither the game's inlined unlock nor CommonLibF4's ever lets that go.
	inline bool TryLock(std::uint32_t& a_owner, std::uint32_t& a_count, std::uint32_t a_us)
	{
		if (std::atomic_ref{ a_owner }.load() == a_us) {
			++std::atomic_ref{ a_count };
			return true;
		}
		std::uint32_t none = 0;
		if (!std::atomic_ref{ a_count }.compare_exchange_strong(none, 1)) {
			return false;
		}
		std::atomic_ref{ a_owner }.store(a_us);
		return true;
	}

	// Whether a quest's children may be read now (QuestChildren::Held), and whether its location's lock was taken for it, which
	// then has to be let go whatever the state is. a_promoting: a start of the quest is still loading them. a_owner, a_count: that
	// lock, or none for a quest with no location. a_here: whether the quest says it has some, asked with the lock held.
	struct Entered
	{
		State state = State::kAway;
		bool  locked = false;
	};
	template <class Here>
	Entered Enter(bool a_promoting, std::uint32_t* a_owner, std::uint32_t* a_count, std::uint32_t a_us, Here&& a_here)
	{
		if (a_promoting) {
			return { State::kBusy, false };
		}
		const bool lock = a_owner && a_count;
		if (lock && !TryLock(*a_owner, *a_count, a_us)) {
			return { State::kBusy, false };
		}
		return { a_here() ? State::kHere : State::kAway, lock };
	}

	constexpr int BUSY_ROUNDS = 120;  // frames a quest that stays busy is asked again before it is left as away

	struct Result
	{
		std::set<Form> away;       // quests whose children weren't all read
		std::size_t    busy = 0;   // of them, those that stayed busy to the end
		std::size_t    gone = 0;   // scenes and topics that went away between two slices
	};

	// Source: State List(Form a_quest, std::vector<Form>& a_children), its children's IDs, and
	//         State Read(Form a_quest, std::span<const Form> a_children, std::size_t& a_gone), those of them that are still there
	//         (a_gone counts the others). A quest found busy half way is read again from its start.
	// a_source and a_result outlive the work.
	template <class Source>
	Slices::Work Walk(Source& a_source, std::vector<Form> a_quests, std::size_t a_slice, Result& a_result)
	{
		std::size_t since = 0;
		for (int round = 1; !a_quests.empty(); ++round) {
			std::vector<Form> busy;
			for (std::size_t q = 0; q < a_quests.size(); ++q) {
				if (++since >= a_slice) {
					since = 0;
					co_yield Slices::Next{};
				}
				const Form        quest = a_quests[q];
				std::vector<Form> children;
				std::size_t       gone = 0;
				State             state = a_source.List(quest, children);
				for (std::size_t at = 0; state == State::kHere && at < children.size();) {
					if (since >= a_slice) {
						since = 0;
						co_yield Slices::Next{};
					}
					const auto count = (std::min)(a_slice - since, children.size() - at);
					state = a_source.Read(quest, std::span<const Form>{ children }.subspan(at, count), gone);
					since += count;
					at += count;
				}
				a_result.gone += gone;
				if (state == State::kBusy) {
					busy.push_back(quest);
				} else if (state == State::kAway || gone > 0) {
					a_result.away.insert(quest);
				}
			}
			if (busy.empty()) {
				break;
			}
			if (round >= BUSY_ROUNDS) {
				a_result.busy = busy.size();
				a_result.away.insert(busy.begin(), busy.end());
				break;
			}
			co_yield Slices::Next{ true };  // the game's loader needs time, not our next slice
			a_quests = std::move(busy);
		}
	}
}
