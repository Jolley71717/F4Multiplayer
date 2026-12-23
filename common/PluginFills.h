#pragma once

#include "PluginDoors.h"

#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// How the aliases of a plugin's own quests are filled, read from the plugin's file, so the same in every game with it.
//
// An alias filled from the event that starts the quest, or by conditions, holds what this game found: a settlement that
// asked, a dungeon to clear. Another game's may hold something else. So may one made at or found from such an alias. A
// quest that runs again and again with such aliases is a job each game fills its own way, and a friend's stage of it would
// land on another place (what the lists RadiantRules::RADIANTS and QuestFilter::PER_GAME say of the game's own by hand).
namespace PluginFills
{
	struct Quest
	{
		std::uint16_t flags = 0;       // DNAM's: 0x1 starts with the game, 0x100 runs once
		std::int8_t   type = 0;
		std::size_t   objectives = 0;
		std::size_t   picks = 0;       // aliases that hold what this game found, those created aside
		std::size_t   made = 0;        // aliases whose reference is made as the quest starts

		// Neither started with the game nor run once: it can run again.
		bool Repeats() const { return (flags & 0x101) == 0; }
		// Each run has places and people of its own, and each game's differ.
		bool EachGames() const { return Repeats() && picks > 0; }
	};

	// By their ID within the plugin. None: the file can't be read to its end.
	inline std::optional<std::map<std::uint32_t, Quest>> Read(std::istream& a_file, const std::string& a_plugin)
	{
		using namespace PluginDoors::Detail;
		enum class Fill
		{
			kFixed,
			kFound,  // from the event or by conditions
			kFrom,   // from another alias
			kMade,
		};
		struct Alias
		{
			Fill fill = Fill::kFixed;
			int  source = -1;
			bool forced = false, event = false, near = false, from = false, made = false;
		};
		std::map<std::uint32_t, Quest> quests;
		const auto                     plugin = Lower(a_plugin);
		const bool whole = Records(a_file, plugin, { "QUST" }, { "QUST" }, [&](const std::string&, const PluginDoors::Key& a_self, const std::vector<char>* a_data, const auto&) {
			if (!a_data || a_self.plugin != plugin) {
				return;
			}
			Quest                quest;
			std::map<int, Alias> aliases;
			Alias*               alias = nullptr;
			Fields(*a_data, [&](std::string_view a_field, const char* a_bytes, std::size_t a_size) {
				const auto number = [&] { return a_size >= 4 ? static_cast<int>(U32At(a_bytes)) : -1; };
				if (a_field == "ALST" || a_field == "ALLS" || a_field == "ALCS") {
					alias = &aliases[number()];
				} else if (a_field == "ALED") {
					alias = nullptr;
				} else if (!alias) {
					if (a_field == "DNAM" && a_size >= 12) {
						quest.flags = static_cast<std::uint16_t>(U32At(a_bytes));
						quest.type = static_cast<std::int8_t>(a_bytes[8]);
					} else if (a_field == "QOBJ") {
						++quest.objectives;
					}
				} else if (a_field == "ALFR" || a_field == "ALFL" || a_field == "ALUA" || a_field == "ALEQ") {
					alias->forced = true;  // a reference or a place, a unique actor, another quest's alias
				} else if (a_field == "ALCO") {
					alias->made = true;
				} else if (a_field == "ALCA" && a_size >= 2) {
					std::int16_t at = -1;
					std::memcpy(&at, a_bytes, sizeof(at));
					alias->source = at;
				} else if (a_field == "ALFE") {
					alias->event = true;
				} else if (a_field == "ALFA") {
					alias->from = true;
					alias->source = number();
				} else if (a_field == "ALRT") {
					alias->from = true;
				} else if (a_field == "ALNA" || a_field == "CTDA") {
					alias->near = true;
				}
			});
			for (auto& [id, a] : aliases) {
				a.fill = a.forced ? Fill::kFixed : a.made ? Fill::kMade : a.event ? Fill::kFound : a.from ? Fill::kFrom : a.near ? Fill::kFound : Fill::kFixed;
			}
			for (const auto& [id, a] : aliases) {
				if (a.fill == Fill::kMade) {
					++quest.made;
					continue;
				}
				const auto* at = &a;
				for (std::size_t step = 0; step <= aliases.size() && at->fill == Fill::kFrom; ++step) {
					const auto it = aliases.find(at->source);
					if (it == aliases.end()) {
						break;
					}
					at = &it->second;
				}
				quest.picks += at->fill == Fill::kFound;
			}
			quests[a_self.local] = quest;
		});
		return whole ? std::optional{ std::move(quests) } : std::nullopt;
	}
}
