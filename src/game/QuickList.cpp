#include "game/QuickList.h"

namespace QuickList
{
	// Read from the copy of its state the game keeps for the favorites' keys (it is set and cleared with the list: +A0FE40 tells
	// +A05910, from the list's own refresh, +A07610), so with no hook.
	std::uint32_t Container()
	{
		const auto favorites = RE::FavoritesManager::GetSingleton();
		if (!favorites) {
			return 0;
		}
		RE::ObjectRefHandle shown;
		{
			auto&            sink = favorites->quickContainerMode;
			RE::BSAutoLock   l{ sink.dataLock };
			const auto&      state = sink.eventDataStruct.optionalValue;
			if (!state.has_value()) {
				return 0;
			}
			const auto& list = state.value();
			const auto  mode = list.mode.get();
			// A take goes by containerRef, the rows by inventoryRef: another reference is a settlement's workbench or the like.
			if ((mode != RE::QuickContainerMode::kLoot && mode != RE::QuickContainerMode::kStealing) || list.isLocked || list.containerRef != list.inventoryRef) {
				return 0;
			}
			shown = list.containerRef;
		}
		const auto ref = shown.get();
		return ref && !ref->IsDeleted() ? ref->GetFormID() : 0;
	}
}
