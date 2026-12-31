#include "game/SaveReload.h"

#include <string>
#include <string_view>

namespace SaveReload
{
	namespace
	{
		std::string_view Bare(std::string_view a_name)
		{
			a_name = a_name.substr(0, a_name.find('\0'));
			if (const auto slash = a_name.find_last_of("/\\"); slash != std::string_view::npos) {
				a_name.remove_prefix(slash + 1);
			}
			if (a_name.size() > 4 && _strnicmp(a_name.data() + a_name.size() - 4, ".fos", 4) == 0) {
				a_name.remove_suffix(4);
			}
			return a_name;
		}
	}

	bool Queue(std::string_view a_name)
	{
		const auto manager = RE::BGSSaveLoadManager::GetSingleton();
		const auto wanted = Bare(a_name);
		if (!manager || wanted.empty()) {
			return false;
		}
		// The list is the character's saves as they lie in the folder now (+BFBBB0). The load menu names its entry and sets the
		// load's task (+BFFEB0), and the manager's own update loads it on the main thread (+BFED40).
		manager->BuildSaveGameList(manager->currentPlayerID);
		for (const auto entry : manager->saveGameList) {
			if (entry && entry->fileName) {
				const auto name = Bare(entry->fileName);
				if (name.size() == wanted.size() && _strnicmp(name.data(), wanted.data(), name.size()) == 0) {
					manager->queuedEntryToLoad = entry;
					manager->queuedTasks |= static_cast<std::uint32_t>(RE::BGSSaveLoadManager::QUEUED_TASK::kLoadGame);
					return true;
				}
			}
		}
		return false;
	}
}
