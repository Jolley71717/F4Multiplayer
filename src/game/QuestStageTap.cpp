#include "game/QuestStageTap.h"

#include "MainThread.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>

namespace QuestStageTap
{
	namespace
	{
		// 1.11.240, by Address Library ID (read from the game's own executable).
		constexpr REL::ID QUEST_EVENT_SOURCE{ 2208010 };  // TESQuestEvent::QEventSource (+6807B0): () -> BSTEventSource<TESQuestEvent::Event>*
		// TESQuest::SetStage (+66B550, ID 2207743) sends the type-2 event through
		// BSTEventSource<TESQuestEvent::Event>::Notify (+6802E0, ID 2208001), which calls our sink on the game's thread.
		constexpr std::array<std::uint8_t, 16> SOURCE_BEGINS{
			0x48, 0x83, 0xEC, 0x28, 0x65, 0x48, 0x8B, 0x04, 0x25, 0x58, 0x00, 0x00, 0x00, 0x8B, 0x0D, 0x55
		};

		using SourceFn = RE::BSTEventSource<RE::TESQuestEvent::Event>* (*)();

		std::atomic<std::uint64_t> received{ 0 };

		struct Sink : RE::BSTEventSink<RE::TESQuestEvent::Event>
		{
			RE::BSEventNotifyControl ProcessEvent(const RE::TESQuestEvent::Event& a_event, RE::BSTEventSource<RE::TESQuestEvent::Event>*) override
			{
				++received;
				const auto quest = a_event.quest;
				Watch().OnEvent(quest ? quest->GetFormID() : 0, static_cast<std::uint8_t>(a_event.changeType));
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		QuestStageWatch::Watch watch;
		Sink                   sink;
		// 0: not registered yet (the source singleton may not exist before the game loads, so Listen tries again);
		// 1: registered; 2: given up (the game's bytes are not what they should be, or the source never appeared).
		std::atomic<int> state{ 0 };

		bool AsRead()
		{
			std::array<std::uint8_t, SOURCE_BEGINS.size()> begins{};
			std::memcpy(begins.data(), reinterpret_cast<const void*>(QUEST_EVENT_SOURCE.address()), begins.size());
			return begins == SOURCE_BEGINS;
		}
	}

	QuestStageWatch::Watch& Watch() { return watch; }

	void Listen()
	{
		if (state.load(std::memory_order_relaxed) != 0) {
			return;
		}
		MainThread::Assert("QuestStageTap::Listen");
		if (!AsRead()) {
			// Not this game's code (another version, or a patch): give up and leave the 500 ms sweep to find stages.
			state.store(2);
			REX::WARN("QuestStageTap: TESQuestEvent's source (+{:X}) is not as 1.11.240 has it; quest stages are found by the reconciliation sweep alone",
				QUEST_EVENT_SOURCE.offset());
			return;
		}
		static REL::Relocation<SourceFn> source{ QUEST_EVENT_SOURCE };
		RE::BSTEventSource<RE::TESQuestEvent::Event>* at = source();
		if (at == nullptr) {
			return;  // the source's singleton is not built yet (before the game loads); try again next frame
		}
		at->RegisterSink(&sink);
		state.store(1);
		REX::INFO("QuestStageTap: listening to TESQuestEvent (+{:X}, notify +6802E0 / ID 2208001)", QUEST_EVENT_SOURCE.offset());
	}

	std::uint64_t Received() { return received.load(); }
}
