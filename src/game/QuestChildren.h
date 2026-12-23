#pragma once

#include "game/ChildWalk.h"

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

// A quest's scenes, topics and lines, while they are kept where they are. Main thread only.
//
// The game loads them when it needs them and frees them after, both while a world is played:
// - loaded by +673430 (ID 2207830): as the quest starts, on the loader's thread (QueuedPromoteQuestTask, +681C10 ID 2208034),
//   and as the quest's location is loaded (BGSLocation::LoadLocation +49DE10 ID 2199634 -> +66A950 ID 2207728), on the main
//   thread or, for a cell that streams in (CellLoaderTask +4A96E0 ID 2199857), on the loader's.
// - freed by +673900 (ID 2207832): as the quest stops, on the main thread, and as its location is unloaded (+49E1A0 ID
//   2199636), on the main thread or, when a cell's load is given up, on the loader's. Each form leaves the game's lists
//   (+2DF910 ID 2192272) and the form map, and then its memory is freed.
// Bit 15 of the quest's flags says some are there, not that all are: each scene and topic sets it as it is added (+66A760 ID
// 2207725, +674C50 ID 2207835). What says the rest is what the game itself goes by: a start's task is still the quest's
// (+2D0, which +8011F0 ID 2214231 waits for), and a location is loaded and unloaded under its own lock (+128).
namespace QuestChildren
{
	constexpr std::uint16_t CHILDREN_LOADED = 0x8000;

	static_assert(offsetof(RE::TESQuest, data) + offsetof(RE::QUEST_DATA, flags) == 0xF4);
	static_assert(offsetof(RE::TESQuest, nonDormantLocation) == 0xD8);
	static_assert(offsetof(RE::TESQuest, scenes) == 0x290);
	static_assert(offsetof(RE::TESQuest, promoteTask) == 0x2D0);
	static_assert(offsetof(RE::BGSLocation, locLoadedLock) == 0x128);

	// While it lives, State() kHere means the children are whole and stay. Never kept over a frame: the loader waits for it.
	// It never waits itself, so it can't hold up the main thread or lock it against the loader.
	class Held
	{
	public:
		explicit Held(RE::TESQuest* a_quest) :
			quest(a_quest)
		{
			if (!quest) {
				return;
			}
			if (quest->promoteTask.get() != nullptr) {
				state = ChildWalk::State::kBusy;
				return;
			}
			if (quest->nonDormantLocation) {
				if (!TryLock(quest->nonDormantLocation->locLoadedLock)) {
					state = ChildWalk::State::kBusy;
					return;
				}
				lock = &quest->nonDormantLocation->locLoadedLock;
			}
			const volatile auto& flags = quest->data.flags;
			if ((flags & CHILDREN_LOADED) != 0) {
				state = ChildWalk::State::kHere;
			}
		}
		~Held()
		{
			if (lock) {
				lock->unlock();
			}
		}
		Held(const Held&) = delete;
		Held& operator=(const Held&) = delete;

		ChildWalk::State State() const { return state; }

		const std::vector<const RE::TESTopic*>& Topics()
		{
			if (!topicsRead && state == ChildWalk::State::kHere) {
				topicsRead = true;
				const auto add = [&](const RE::BSTArray<RE::TESTopic*>& a_list) {
					for (const auto* topic : a_list) {
						if (topic) {
							topics.push_back(topic);
						}
					}
				};
				for (const auto& list : quest->topics) {
					add(list);
				}
				for (auto& branches : quest->branchedDialogues) {
					for (const auto& [branch, list] : branches) {
						if (list) {
							add(*list);
						}
					}
				}
				Sort(topics);
			}
			return topics;
		}

		// Whether an address is one of the quest's own children now: nothing is read through it before that is known. A link to
		// another quest's scene or line is not put right when that quest's are freed.
		bool Has(const RE::BGSScene* a_scene) const
		{
			return a_scene && state == ChildWalk::State::kHere && std::ranges::find(quest->scenes, a_scene) != quest->scenes.end();
		}
		bool Has(const RE::TESTopic* a_topic) { return a_topic && Holds(Topics(), a_topic); }
		bool Has(const RE::TESTopicInfo* a_line)
		{
			if (!linesRead) {
				linesRead = true;
				for (const auto* topic : Topics()) {
					for (std::uint32_t k = 0; topic->topicInfos && k < topic->numTopicInfos; ++k) {
						if (const auto* line = topic->topicInfos[k]) {
							lines.push_back(line);
						}
					}
				}
				Sort(lines);
			}
			return a_line && Holds(lines, a_line);
		}

	private:
		// As +49DE10 takes it: 0 to 1, then the owner. Not BSSpinLock::try_lock (+1659680, ID 2267902), which counts from
		// 0x80000001 as a read-write lock's writer does: neither the game's inlined unlock nor CommonLibF4's ever lets that go.
		static bool TryLock(RE::BSSpinLock& a_lock)
		{
			static_assert(sizeof(RE::BSSpinLock) == 0x8);
			auto&      owner = reinterpret_cast<std::uint32_t*>(&a_lock)[0];
			auto&      count = reinterpret_cast<std::uint32_t*>(&a_lock)[1];
			const auto us = static_cast<std::uint32_t>(REX::W32::GetCurrentThreadId());
			if (std::atomic_ref{ owner }.load() == us) {
				++std::atomic_ref{ count };
				return true;
			}
			std::uint32_t none = 0;
			if (!std::atomic_ref{ count }.compare_exchange_strong(none, 1)) {
				return false;
			}
			std::atomic_ref{ owner }.store(us);
			return true;
		}

		template <class T>
		static void Sort(std::vector<const T*>& a_list)
		{
			std::ranges::sort(a_list, std::less<const T*>{});
			a_list.erase(std::ranges::unique(a_list).begin(), a_list.end());
		}
		template <class T>
		static bool Holds(const std::vector<const T*>& a_list, const T* a_one)
		{
			return std::ranges::binary_search(a_list, a_one, std::less<const T*>{});
		}

		RE::TESQuest*                        quest = nullptr;
		RE::BSSpinLock*                      lock = nullptr;
		ChildWalk::State                     state = ChildWalk::State::kAway;
		bool                                 topicsRead = false, linesRead = false;
		std::vector<const RE::TESTopic*>     topics;
		std::vector<const RE::TESTopicInfo*> lines;
	};
}
