#include "game/StageBoxes.h"

#include "game/ChoiceAsk.h"
#include "game/StoryNatives.h"

#include <array>
#include <atomic>
#include <cstring>
#include <mutex>

// Message.Show's function object gets a copy of its vtable with MarshallAndDispatch (slot 0x16) wrapped, as StoryNatives.cpp
// does for its calls: no code is written, and every other native keeps the engine's. The native is latent (+11155E0, ID
// 2252176, sets its flag at +42): its script sleeps before the call, so one left out is woken from inside it.
namespace StageBoxes
{
	namespace
	{
		using RE::BSScript::NF_util::NativeFunctionBase;
		using Marshall = bool (*)(const NativeFunctionBase*, RE::BSScript::Variable&, RE::BSScript::Internal::VirtualMachine&, std::uint32_t, RE::BSScript::Variable&, const RE::BSScript::StackFrame&);

		constexpr std::size_t SLOTS = 0x17;          // those NativeFunctionBase declares
		constexpr std::size_t MARSHALL_SLOT = 0x16;  // MarshallAndDispatch
		constexpr auto        LOOK_EVERY = std::chrono::seconds(10);

		std::array<std::uintptr_t, SLOTS + 1> vtable{};  // [0]: the RTTI locator, then the slots
		Marshall                              original = nullptr;
		Clock::time_point                     nextLook{};
		bool                                  said = false;

		std::mutex lock;  // the call may come on a script thread
		Marks      marks;

		// Its buttons, as Message.Show itself walks them (+1114F30: a node's value, then the next node, up to an empty value).
		// CommonLibF4's own walk doesn't compile (BSSimpleList::begin returns nothing).
		struct ButtonNode
		{
			const void*       button;  // 00
			const ButtonNode* next;    // 08
		};
		static_assert(sizeof(ButtonNode) == sizeof(RE::BSSimpleList<RE::MESSAGEBOX_BUTTON*>));
		static_assert(offsetof(RE::BGSMessage, buttonList) == 0x58);

		std::size_t ButtonsOf(const RE::BGSMessage& a_message)
		{
			std::size_t count = 0;
			for (auto node = reinterpret_cast<const ButtonNode*>(&a_message.buttonList); node && node->button && count < 2; node = node->next) {
				++count;  // two are a choice: no need to know of more
			}
			return count;
		}

		bool Dispatched(const NativeFunctionBase* a_this, RE::BSScript::Variable& a_self, RE::BSScript::Internal::VirtualMachine& a_vm, std::uint32_t a_stackId, RE::BSScript::Variable& a_ret,
			const RE::BSScript::StackFrame& a_frame)
		{
			const auto stage = StoryNatives::StageCalling(a_frame);
			bool       friends = false;
			if (stage) {
				const std::lock_guard l{ lock };
				friends = marks.Friends(stage->quest, stage->stage, Clock::now());
			}
			if (friends && a_this->isLatent) {
				const auto message = RE::TESForm::GetFormByID<RE::BGSMessage>(StoryNatives::FormOf(a_self));
				if (message && AsksNothing(message->flags, ButtonsOf(*message))) {
					REX::INFO("StageBoxes: {:08X}'s box {:08X} left out: a friend did its stage {}, and it asks nothing", stage->quest, message->GetFormID(), stage->stage);
					RE::BSScript::Variable pressed;
					pressed = std::int32_t{ 0 };
					a_vm.ReturnFromLatent(a_stackId, pressed);
					a_ret = true;  // the wake has been given
					return true;
				}
			}
			// The box that makes a story choice: its first button waits for the server's word (ChoiceAsk.h).
			if (a_this->isLatent && ChoiceAsk::WrapsBox(StoryNatives::FormOf(a_self), StoryNatives::ScriptCalling(a_frame))) {
				const auto before = ChoiceAsk::BoxesNow();
				const bool done = original(a_this, a_self, a_vm, a_stackId, a_ret, a_frame);
				ChoiceAsk::WrapBox(before);
				return done;
			}
			return original(a_this, a_self, a_vm, a_stackId, a_ret, a_frame);
		}
	}

	void StageSet(std::uint32_t a_quest, std::uint16_t a_stage)
	{
		const std::lock_guard l{ lock };
		marks.Set(a_quest, a_stage, Clock::now());
	}

	void OnGameLoaded()
	{
		nextLook = {};
		const std::lock_guard l{ lock };
		marks.Clear();
	}

	void Keep()
	{
		const auto now = Clock::now();
		if (now < nextLook) {
			return;
		}
		nextLook = now + LOOK_EVERY;
		const auto function = StoryNatives::FindNative("Message", "Show");
		if (!function) {
			return;  // no script that names the type is loaded yet
		}
		auto&      slot = *reinterpret_cast<std::uintptr_t**>(function);
		const auto theirs = std::atomic_ref<std::uintptr_t*>{ slot }.load();
		if (theirs == &vtable[1]) {
			return;
		}
		if (!original) {
			vtable[0] = theirs[-1];
			std::memcpy(&vtable[1], theirs, sizeof(std::uintptr_t) * SLOTS);
			original = reinterpret_cast<Marshall>(theirs[MARSHALL_SLOT]);
			vtable[1 + MARSHALL_SLOT] = reinterpret_cast<std::uintptr_t>(&Dispatched);
		} else if (theirs[MARSHALL_SLOT] != reinterpret_cast<std::uintptr_t>(original)) {
			if (!std::exchange(said, true)) {
				REX::WARN("StageBoxes: Message.Show is another plugin's now: a friend's quest stage may open a message box here");
			}
			return;
		}
		std::atomic_ref<std::uintptr_t*>{ slot }.store(&vtable[1]);
		REX::INFO("StageBoxes: Message.Show watched: a box that asks nothing isn't shown for a friend's quest stage");
	}
}
