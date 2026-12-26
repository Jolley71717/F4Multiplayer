#include "game/ShutdownStage.h"

namespace ShutdownStage
{
	namespace
	{
		// MainStatus::StageEvent, which CommonLibF4 does not have. The game sends 0 and 1 while it starts, 2 when
		// its data is loaded or reset (once from the thread that loads it, +0xC4189E), and 3 only from
		// Main::Shutdown (Fallout4+0xC3180C), on the main thread, before that deletes the region state
		// (+0xC319F2), shuts the audio down (+0xC31A20, +0xC31A2D) and deletes TES (+0xC31AAF). Every way out
		// of the game (qqq, the menus' Quit through Main::RequestQuitGame, Debug.QuitGame, closing the window)
		// sets the flag that ends Main::Run, and WinMain then runs Main::Shutdown.
		struct StageEvent
		{
			std::uint32_t stage;  // 00
		};

		constexpr std::uint32_t STAGE_SHUTDOWN = 3;

		// void(BSTEventSink<MainStatus::StageEvent>*): adds the sink to the stage event source, a game
		// singleton that is never deleted. Nothing takes the sink off again, so it is a static.
		constexpr REL::ID REGISTER_FOR_STAGE_EVENTS{ 2228981 };

		void (*work)() = nullptr;

		class Watcher :
			public RE::BSTEventSink<StageEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const StageEvent& a_event, RE::BSTEventSource<StageEvent>*) override
			{
				if (a_event.stage == STAGE_SHUTDOWN) {
					work();
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		Watcher watcher;
	}

	void Install(void (*a_work)())
	{
		const bool again = work != nullptr;
		work = a_work;
		if (again) {
			return;
		}
		REL::Relocation<void (*)(RE::BSTEventSink<StageEvent>*)> registerForStageEvents{ REGISTER_FOR_STAGE_EVENTS };
		registerForStageEvents(&watcher);
	}
}
