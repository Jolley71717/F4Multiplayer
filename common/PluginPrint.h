#pragma once

#include "PluginDoors.h"
#include "StoryPlanner.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// What a quest is in a game's files, for its fingerprint (docs/MOD-QUEST-SHARING.md, "The same files"): read from the plugins
// and the script files alone, so nothing that a running game or a save adds can change it.
//
// The live quest can't be asked. Its flags say that it runs, its aliases may be forced for a start, and the scripts bound to
// it are more than its record's: a form handed to a script as a plain Quest gets an object of that type of the game's own
// bound to it (+108A1F0, ID 2249770, looks for one bound already, makes one if there is none and binds it by +20E3A60, ID
// 2314370). One game's script had touched a quest so and another's hadn't, and the same files gave two fingerprints.
namespace PluginPrint
{
	using PluginDoors::Key;

	struct Loaded
	{
		std::string              name;
		std::vector<std::string> masters;
		std::uint32_t            records = 0;  // the plugin's own count of them
	};

	struct Print
	{
		std::uint64_t           own = 0;  // the record in the plugin that made the quest
		std::set<std::uint64_t> others;   // the records of other plugins that change it, but those that change nothing told here
		std::set<std::string>   scripts;  // bound to it by any of them, and its stages' fragments', in small letters
	};

	namespace Detail
	{
		using namespace PluginDoors::Detail;

		struct Row
		{
			std::uint64_t         value = 0;
			std::set<std::string> scripts;
		};

		// The type, the flags, the stages, the objectives, how each alias is filled and the scripts. No text: a translation is
		// the same quest. A record that can't be read field by field counts by its bytes.
		inline Row RowOf(const std::vector<char>& a_data)
		{
			constexpr std::uint16_t KEPT_FLAGS = 0x1 | 0x8 | 0x100;  // starts with the game, repeats, runs once
			static const std::set<std::string_view> fills{ "ALFR", "ALFL", "ALUA", "ALEQ", "ALCO", "ALFE", "ALFA", "ALRT", "ALNA" };
			Row                                  row;
			bool                                 whole = true;
			std::uint32_t                        flags = 0, type = 0;
			std::set<std::uint32_t>              stages, objectives;
			std::map<int, std::set<std::string>> aliases;
			std::set<std::string>*               alias = nullptr;
			const auto                           add = [&](const std::string& a_script) {
				if (!a_script.empty()) {
					row.scripts.insert(Lower(a_script));
				}
			};
			const bool fields = Fields(a_data, [&](std::string_view a_field, const char* a_bytes, std::size_t a_size) {
				const auto word = [&] {
					std::uint16_t v = 0;
					std::memcpy(&v, a_bytes, sizeof(v));
					return v;
				};
				if (a_field == "VMAD") {
					Vmad v{ a_bytes, a_size };
					for (const auto& script : v.Begin()) {
						add(script.name);
					}
					if (v.at < v.size && !v.bad) {
						v.U8();
						const auto rows = v.U16();
						add(v.ReadScript().name);
						for (auto n = rows; n > 0 && !v.bad; --n) {
							v.U16();
							v.U16();
							v.U32();
							v.U8();
							add(v.Text());
							v.Text();
						}
					}
					whole = whole && !v.bad;
				} else if ((a_field == "ALST" || a_field == "ALLS" || a_field == "ALCS") && a_size >= 4) {
					alias = &aliases[static_cast<int>(U32At(a_bytes))];
					alias->insert(std::string{ a_field });
				} else if (a_field == "ALED") {
					alias = nullptr;
				} else if (alias) {
					if (fills.contains(a_field)) {
						alias->insert(std::string{ a_field });
					}
				} else if (a_field == "DNAM" && a_size >= 12) {
					flags = word() & KEPT_FLAGS;
					type = static_cast<std::uint8_t>(a_bytes[8]);
				} else if (a_field == "INDX" && a_size >= 2) {
					stages.insert(word());
				} else if (a_field == "QOBJ" && a_size >= 2) {
					objectives.insert(word());
				}
			});
			StoryPlanner::Hash hash;
			hash.Number(type);
			hash.Number(flags);
			for (const auto* list : { &stages, &objectives }) {
				hash.Number(list->size());
				for (const auto n : *list) {
					hash.Number(n);
				}
			}
			hash.Number(aliases.size());
			for (const auto& [id, how] : aliases) {
				hash.Number(static_cast<std::uint32_t>(id));
				hash.Number(how.size());
				for (const auto& field : how) {
					hash.Text(field);
				}
			}
			hash.Number(row.scripts.size());
			for (const auto& script : row.scripts) {
				hash.Text(script);
			}
			if (!fields || !whole) {
				hash.Bytes(a_data.data(), a_data.size());
			}
			row.value = hash.Value();
			return row;
		}
	}

	// The prints of these quests, each by its plugin's name in small letters and its ID there. One is missing when a plugin that
	// has a record of it can't be read to its end. a_loaded: every plugin of the load order. Their order isn't asked: two that
	// change one quest count both, whichever wins.
	inline std::map<Key, Print> Read(const std::set<Key>& a_quests, const std::vector<Loaded>& a_loaded, const PluginDoors::Open& a_open,
		const std::function<void(const std::string&)>& a_unread = {})
	{
		using namespace Detail;
		struct Found
		{
			std::optional<Row> own;
			std::vector<Row>   others;
		};
		std::set<std::string> from, unread;
		for (const auto& quest : a_quests) {
			from.insert(quest.plugin);
		}
		std::map<Key, Found>                 found;
		std::map<std::string, std::uint32_t> records;
		for (const auto& plugin : a_loaded) {
			const auto            name = Lower(plugin.name);
			std::set<std::string> touches;  // whose quests it may hold: its own, and its masters'
			if (from.contains(name)) {
				touches.insert(name);
				records[name] = plugin.records;
			}
			for (const auto& master : plugin.masters) {
				if (auto of = Lower(master); from.contains(of)) {
					touches.insert(std::move(of));
				}
			}
			if (touches.empty()) {
				continue;
			}
			const auto note = [&](const Key& a_self, Row a_row) {
				if (!a_quests.contains(a_self)) {
					return;
				}
				auto& at = found[a_self];
				if (a_self.plugin == name) {
					at.own = std::move(a_row);
				} else {
					at.others.push_back(std::move(a_row));
				}
			};
			const auto packed = [&](const Key& a_self, const std::vector<char>& a_data) {
				StoryPlanner::Hash hash;
				hash.Bytes(a_data.data(), a_data.size());
				note(a_self, { hash.Value(), {} });
			};
			const auto file = a_open(name);
			const bool whole = file && Records(*file, name, { "QUST" }, { "QUST" }, [&](const std::string&, const Key& a_self, const std::vector<char>* a_data, const auto&) {
				if (a_data && a_quests.contains(a_self)) {
					note(a_self, RowOf(*a_data));
				}
			}, packed);
			if (!whole) {
				unread.insert(touches.begin(), touches.end());
				if (a_unread) {
					a_unread(plugin.name);
				}
			}
		}
		std::map<Key, Print> prints;
		for (const auto& [quest, at] : found) {
			if (!at.own || unread.contains(quest.plugin)) {
				continue;
			}
			StoryPlanner::Hash hash;
			hash.Text(quest.plugin);
			hash.Number(records[quest.plugin]);
			hash.Number(quest.local);
			hash.Number(at.own->value);
			Print print{ hash.Value(), {}, at.own->scripts };
			for (const auto& other : at.others) {
				if (other.value != at.own->value) {
					print.others.insert(other.value);
					print.scripts.insert(other.scripts.begin(), other.scripts.end());
				}
			}
			prints.emplace(quest, std::move(print));
		}
		return prints;
	}

	// The fingerprint. a_script(name): a hash of the script's file.
	template <class ScriptOf>
	std::uint64_t Value(const Print& a_print, ScriptOf&& a_script)
	{
		StoryPlanner::Hash hash;
		hash.Number(a_print.own);
		hash.Number(a_print.others.size());
		for (const auto other : a_print.others) {
			hash.Number(other);
		}
		for (const auto& name : a_print.scripts) {
			hash.Text(name);
			hash.Number(a_script(name));
		}
		return hash.Value();
	}
}
