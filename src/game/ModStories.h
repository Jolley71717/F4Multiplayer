#pragma once

#include "PluginTalks.h"
#include "game/QuestFilter.h"

#include <cstdint>
#include <functional>
#include <istream>
#include <map>
#include <memory>
#include <string>
#include <vector>

// Which of the other plugins' quests have the player answer in a scene, whatever the load order (docs/MOD-QUEST-SHARING.md).
namespace ModStories
{
	struct Asked
	{
		std::string           plugin;
		std::uint32_t         local = 0;  // its ID within the plugin
		QuestFilter::Untyped* quest = nullptr;
	};

	// a_quests: with `talks` set for those the game holds such a scene of. For one that only a conversation makes a story,
	// and that has none in memory, the plugin's file is asked: its scenes may come with its start (common/PluginTalks.h).
	// a_found is told of each quest the file settled, a_unread of a file that can't be read to its end.
	inline void NoteTalks(const std::vector<Asked>& a_quests, const std::function<std::unique_ptr<std::istream>(const std::string&)>& a_open,
		const std::function<void(const Asked&)>& a_found = {}, const std::function<void(const std::string&)>& a_unread = {})
	{
		std::map<std::string, std::vector<const Asked*>> files;
		for (const auto& asked : a_quests) {
			auto quest = *asked.quest;
			quest.type = 0;
			if (asked.plugin.empty() || quest.talks || QuestFilter::IsUntypedStory(quest) || QuestFilter::IsJob(quest)) {
				continue;
			}
			quest.talks = true;
			if (QuestFilter::IsUntypedStory(quest) || QuestFilter::IsJob(quest)) {
				files[asked.plugin].push_back(&asked);
			}
		}
		for (const auto& [plugin, quests] : files) {
			const auto file = a_open(plugin);
			const auto found = file ? PluginTalks::Read(*file) : PluginTalks::Found{};
			if (!found.whole && a_unread) {
				a_unread(plugin);
			}
			for (const auto* asked : quests) {
				if (found.quests.contains(asked->local)) {
					asked->quest->talks = true;
					if (a_found) {
						a_found(*asked);
					}
				}
			}
		}
	}
}
