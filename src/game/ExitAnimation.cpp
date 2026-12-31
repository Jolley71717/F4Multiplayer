#include "game/ExitAnimation.h"

#include "game/HookChain.h"

namespace ExitAnimation
{
	namespace
	{
		// 1.11.240, by Address Library ID (ExitAnimation.h: how each was read).
		constexpr REL::ID     FURNITURE_GONE{ 2202575 };  // +55F7B0: sends out whoever is in a piece of furniture that goes
		constexpr REL::ID     QUEUE_SEND_OUT{ 2229314 };  // +C4CC60: void(task queue, const ActorHandle*, bool, bool)
		constexpr REL::ID     VATS_SINGLETON{ 4797733 };  // VATS* (+30F9FD0): null once Main::Shutdown deleted it
		constexpr REL::ID     STEP_LIST{ 2665471 };       // the static list (+2F3D390)
		constexpr std::size_t CALL = 0x12B;               // the one call of QUEUE_SEND_OUT there (+55F8DB)
		constexpr std::size_t CALL_STUB = 14;             // what a write_call<5> takes of the trampoline

		using SendOutFn = void (*)(void*, const std::uint32_t*, bool, bool);
		SendOutFn originalSendOut = nullptr;
		void**    vats = nullptr;
		StepList* list = nullptr;

		void SendOutHook(void* a_queue, const std::uint32_t* a_actor, bool a_first, bool a_second)
		{
			if (*vats) {
				originalSendOut(a_queue, a_actor, a_first, a_second);
				return;
			}
			static bool said = false;  // the main thread's alone: the game is closing
			if (!std::exchange(said, true)) {
				REX::INFO("ExitAnimation: furniture went with somebody in it after VATS was gone (the game is closing); they are not sent out of it");
			}
		}

		// The game's own release of a counted object: the count at +8, and the destructor with it freed when it was the last.
		void Release(void* a_graph)
		{
			const auto count = reinterpret_cast<volatile long*>(static_cast<std::byte*>(a_graph) + 8);
			if (_InterlockedDecrement(count) == 0) {
				using DestroyFn = void* (*)(void*, std::uint32_t);
				(*static_cast<DestroyFn**>(a_graph))[0](a_graph, 1);
			}
		}
	}

	bool Install()
	{
		if (originalSendOut) {
			return true;
		}
		list = REL::Relocation<StepList*>{ STEP_LIST }.get();
		vats = REL::Relocation<void**>{ VATS_SINGLETON }.get();
		auto& trampoline = REL::GetTrampoline();
		if (trampoline.free_size() < CALL_STUB) {
			REX::WARN("ExitAnimation: no room for the hook ({} bytes free); quitting with somebody in furniture can still crash as the game closes", trampoline.free_size());
			return false;
		}
		const auto site = HookChain::Site(FURNITURE_GONE.id(), CALL, QUEUE_SEND_OUT.address());
		if (!HookChain::Note(HookChain::AtCall(site, QUEUE_SEND_OUT.address()), "ExitAnimation: the send-out from furniture that goes")) {
			REX::WARN("ExitAnimation: the send-out from furniture isn't called where 1.11.240 does it (another plugin's patch?); left as it is");
			return false;
		}
		originalSendOut = reinterpret_cast<SendOutFn>(trampoline.write_call<5>(site, &SendOutHook));
		REX::INFO("ExitAnimation: nobody is sent out of furniture once VATS is gone as the game closes");
		return true;
	}

	void AtShutdown()
	{
		if (!list) {
			return;
		}
		std::vector<void*> graphs;
		{
			// The lock the game fills the list under (+132F680, ID 2257028).
			const RE::BSAutoLock l{ *reinterpret_cast<RE::BSSpinLock*>(&list->lockThread) };
			graphs = TakeAll(*list);
		}
		for (const auto graph : graphs) {
			Release(graph);
		}
		REX::INFO("ExitAnimation: shutting down; {} animation graphs were still waiting for a physics step, let go of now", graphs.size());
	}
}
