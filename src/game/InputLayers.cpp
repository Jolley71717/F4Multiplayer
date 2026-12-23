#include "game/InputLayers.h"

#include <chrono>

namespace InputLayers
{
	namespace
	{
		using Manager = RE::BSInputEnableManager;

		// What the library's class has right: read through it.
		static_assert(offsetof(Manager, layers) == 0x130);
		static_assert(offsetof(Manager, layerWrappers) == 0x148);
		static_assert(offsetof(Manager, debugNames) == 0x160);
		// What it has wrong, 4 bytes below the game's (InputLayersLayout.h). If one of these fails, the library was changed:
		// check it against the game's offsets, and read through the class again if they agree.
		static_assert(offsetof(Manager, cacheLock) == offsetof(ManagerHead, cacheLock) - 4);
		static_assert(offsetof(Manager, cachedInputUserEventsFlags) == offsetof(ManagerHead, masks) + offsetof(Masks, cachedUser) - 4);
		static_assert(offsetof(Manager, cachedOtherInputEventsFlags) == offsetof(ManagerHead, masks) + offsetof(Masks, cachedOther) - 4);
		static_assert(offsetof(Manager, forceEnableInputUserEventsFlags) == offsetof(ManagerHead, masks) + offsetof(Masks, forcedUser) - 4);
		static_assert(offsetof(Manager, forceOtherInputEventsFlags) == offsetof(ManagerHead, masks) + offsetof(Masks, forcedOther) - 4);
		static_assert(offsetof(Manager, layerLock) == offsetof(ManagerHead, layerLock) - 4);
		static_assert(sizeof(RE::BSSpinLock) == sizeof(Lock));

		RE::BSSpinLock& LockAt(Manager* a_manager, std::size_t a_offset)
		{
			return *reinterpret_cast<RE::BSSpinLock*>(reinterpret_cast<std::byte*>(a_manager) + a_offset);
		}

		RE::BSSpinLock& CacheLock(Manager* a_manager) { return LockAt(a_manager, offsetof(ManagerHead, cacheLock)); }
		RE::BSSpinLock& LayerLock(Manager* a_manager) { return LockAt(a_manager, offsetof(ManagerHead, layerLock)); }

		// BSInputEnableManager's check of a user event (+1668C20, ID 2268248): takes the masks' lock itself.
		bool GameLets(Manager* a_manager, std::uint32_t a_event)
		{
			static REL::Relocation<bool (*)(Manager*, std::uint32_t)> check{ REL::ID{ 2268248 } };
			return check(a_manager, a_event);
		}

		// Under the layers' lock.
		void EachLocked(Manager* a_manager, const std::function<void(const Layer&)>& a_look)
		{
			for (std::uint32_t i = 0; i < a_manager->layers.size(); ++i) {
				const auto name = i < a_manager->debugNames.size() ? a_manager->debugNames[i].c_str() : nullptr;
				const auto holder = i < a_manager->layerWrappers.size() ? a_manager->layerWrappers[i].get() : nullptr;
				a_look({ .index = i,
					.name = name ? name : "",
					.held = holder && SneakKey::LayerCounts(holder->refCount),
					.user = a_manager->layers[i].inputUserEvents.underlying(),
					.other = a_manager->layers[i].otherInputEvents.underlying() });
			}
		}
	}

	bool Lets(RE::UserEvents::USER_EVENT_FLAG a_event)
	{
		const auto manager = Manager::GetSingleton();
		return !manager || GameLets(manager, static_cast<std::uint32_t>(a_event));
	}

	Masks Read()
	{
		const auto manager = Manager::GetSingleton();
		if (!manager) {
			return {};
		}
		RE::BSAutoLock l{ CacheLock(manager) };
		return MasksOf(manager);
	}

	std::uint32_t Each(const std::function<void(const Layer&)>& a_look)
	{
		const auto manager = Manager::GetSingleton();
		if (!manager) {
			return 0;
		}
		RE::BSAutoLock l{ LayerLock(manager) };
		EachLocked(manager, a_look);
		return manager->layers.size();
	}

	void CheckDrift()
	{
		using Clock = std::chrono::steady_clock;
		constexpr auto           EVERY = std::chrono::seconds(5);
		constexpr auto           MOVEMENT = static_cast<std::uint32_t>(RE::UserEvents::USER_EVENT_FLAG::kMovement);
		static Clock::time_point next;
		static DriftWatch        watch;
		const auto               manager = Manager::GetSingleton();
		const auto               now = Clock::now();
		if (!manager || now < next) {
			return;
		}
		next = now + EVERY;
		DriftWatch::Look look;
		{
			// Both locks, in the game's order: nothing is changed or rebuilt while this looks.
			RE::BSAutoLock layers{ LayerLock(manager) };
			RE::BSAutoLock cache{ CacheLock(manager) };
			EachLocked(manager, [&](const Layer& a_layer) {
				if (a_layer.held) {
					look.layersUser &= a_layer.user;
					look.layersOther &= a_layer.other;
				}
			});
			const auto masks = MasksOf(manager);
			look.cachedUser = masks.cachedUser;
			look.cachedOther = masks.cachedOther;
			look.readLets = masks.Lets(MOVEMENT);
			look.gameLets = GameLets(manager, MOVEMENT);
		}
		if (watch.Saw(look)) {
			REX::ERROR("InputLayers: the input masks read are not the game's (cached {:08X}/{:08X}, the layers in use {:08X}/{:08X}, movement on by the masks read {}, by the game's check {}): taken controls may not be seen",
				look.cachedUser, look.cachedOther, look.layersUser, look.layersOther, look.readLets, look.gameLets);
		}
	}
}
