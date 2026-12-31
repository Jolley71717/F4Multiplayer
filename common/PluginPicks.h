#pragma once

#include "PluginDoors.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Which of a quest's picks must be the same in every game (docs/MOD-QUEST-SHARING.md, "Picks a quest makes as it starts"), read
// from the plugins' files, so the same in every game with them.
//
// The game fills an alias as the quest starts (FillAliases, +66EE80, ID 2207786). A reference found by a tag in a place is taken at random of
// all that have it (+675D60, ID 2207851), and so is a place found by conditions (+670E90, ID 2207806). Two games then hold
// different ones. Not every such pick matters: a guard's position may differ.
namespace PluginPicks
{
	struct Pick
	{
		std::uint16_t alias = 0;
		bool          place = false;  // a location alias

		bool operator==(const Pick&) const = default;
	};

	namespace Detail
	{
		using namespace PluginDoors::Detail;
		using PluginDoors::Key;

		constexpr std::uint16_t IS_ALIAS = 566;  // a condition's GetIsAliasRef: its first parameter is the alias

		struct Alias
		{
			bool               place = false, all = false;  // all: a collection, which holds every match
			bool               fixed = false, made = false, event = false, found = false;
			std::optional<Key> location;   // ALFL
			int                from = -1;  // ALFA
			int                at = -1;    // ALCA: the alias a thing or person the start makes is made at, or put into
			std::set<Key>      tags;       // ALRT
			std::set<int>      by;         // the aliases forced into this one as they fill (their ALFI)
			bool               matters = false;
			bool               shown = false;  // an objective points at it
		};

		struct Quest
		{
			std::uint32_t        local = 0;
			std::map<int, Alias> aliases;
		};

		// A location's references by tag, as every loaded plugin's record of it lists them.
		using Places = std::map<Key, std::map<Key, std::set<Key>>>;

		// Whether an alias with a tag, found in another's place, is one of several there.
		inline bool Rolls(const Quest& a_quest, const Alias& a_alias, const Places& a_places)
		{
			const auto source = a_quest.aliases.find(a_alias.from);
			if (source == a_quest.aliases.end() || !source->second.location) {
				return true;  // in a place the file doesn't name
			}
			std::set<Key> refs;
			if (const auto at = a_places.find(*source->second.location); at != a_places.end()) {
				for (const auto& tag : a_alias.tags) {
					if (const auto tagged = at->second.find(tag); tagged != at->second.end()) {
						refs.insert(tagged->second.begin(), tagged->second.end());
					}
				}
			}
			return refs.size() != 1;
		}

		// The aliases two games may fill differently: each that is picked, and what is filled from one, however far along. Told from
		// the picked ones on, each once: a file may lead from one to another in any shape.
		inline std::set<int> Differing(const Quest& a_quest, const Places& a_places)
		{
			std::set<int>                   differ;
			std::vector<int>                todo;
			std::map<int, std::vector<int>> fills;  // an alias, and those filled from it
			const auto                      add = [&](int a_id) {
				if (differ.insert(a_id).second) {
					todo.push_back(a_id);
				}
			};
			for (const auto& [id, alias] : a_quest.aliases) {
				for (const auto by : alias.by) {
					fills[by].push_back(id);
				}
				if (alias.fixed || alias.made) {
					continue;
				}
				if (alias.event || (alias.tags.empty() ? alias.from < 0 && alias.found : Rolls(a_quest, alias, a_places))) {
					add(id);
				}
				if (alias.from >= 0) {  // without a tag: the place of a reference that is the same everywhere, say
					fills[alias.from].push_back(id);
				}
			}
			while (!todo.empty()) {
				const auto it = fills.find(todo.back());
				todo.pop_back();
				if (it != fills.end()) {
					std::ranges::for_each(it->second, add);
				}
			}
			return differ;
		}

		inline std::vector<Pick> PicksOf(Quest a_quest, const Places& a_places)
		{
			auto differ = Differing(a_quest, a_places);
			std::erase_if(differ, [&](int id) { return a_quest.aliases.at(id).all; });
			std::set<int>    counts;
			std::vector<int> todo;
			const auto       add = [&](int a_id) {
                if (differ.contains(a_id) && counts.insert(a_id).second) {
                    todo.push_back(a_id);
                }
			};
			for (const auto& [id, alias] : a_quest.aliases) {
				if (alias.place || (alias.made ? alias.shown : alias.matters)) {
					// what the start makes is each game's own, but where the players are sent for it is a pick: a captive at a marker
					// of the prison, a part in one of its chests. Not for what no objective shows: an encounter's people
					auto at = id;
					for (std::set<int> seen; seen.insert(at).second;) {
						const auto it = a_quest.aliases.find(at);
						if (it == a_quest.aliases.end() || !it->second.made) {
							break;
						}
						at = it->second.at;
					}
					// one found by conditions can only be had where it is loaded: a friend's quest is not to wait for a marker
					if (const auto it = a_quest.aliases.find(at); at == id || (it != a_quest.aliases.end() && !it->second.tags.empty())) {
						add(at);
					}
				}
			}
			while (!todo.empty()) {
				const auto id = todo.back();
				todo.pop_back();
				const auto& alias = a_quest.aliases.at(id);
				add(alias.from);
				std::ranges::for_each(alias.by, add);
			}
			std::vector<Pick> picks;
			for (const auto id : counts) {
				const auto& alias = a_quest.aliases.at(id);
				if (id >= 0 && id <= 0xFFFF) {
					picks.push_back({ static_cast<std::uint16_t>(id), alias.place });
				}
			}
			return picks;
		}
	}

	// Each of a plugin's own quests that has picks that must be handed over, by its ID within the plugin. a_order: the plugins loaded, whose
	// records of a place may add to it. None: a file couldn't be read to its end.
	inline std::optional<std::map<std::uint32_t, std::vector<Pick>>> Find(const std::string& a_plugin, const std::vector<std::string>& a_order, const PluginDoors::Open& a_open)
	{
		using namespace Detail;
		const auto         plugin = Lower(a_plugin);
		std::vector<Quest> quests;
		{
			const auto file = a_open(plugin);
			if (!file) {
				return std::nullopt;
			}
			Quest*     last = nullptr;  // a quest's scenes and lines follow it in the file
			const bool whole = Records(*file, plugin, { "QUST" }, { "QUST", "SCEN", "INFO" }, [&](const std::string& a_type, const Key& a_self, const std::vector<char>* a_data, const auto& a_key) {
				if (a_type == "QUST") {
					last = nullptr;
					if (a_data && a_self.plugin == plugin) {
						last = &quests.emplace_back();
						last->local = a_self.local;
					}
				}
				if (!a_data || !last) {
					return;
				}
				auto&         aliases = last->aliases;
				std::set<int> named, asked, scripted, shown, stocked;
				Alias*        alias = nullptr;
				int           id = -1;
				Fields(*a_data, [&](std::string_view a_field, const char* a_bytes, std::size_t a_size) {
					if (a_field == "VMAD") {
						Vmad       v{ a_bytes, a_size };
						const auto names = [&](const std::vector<Vmad::Script>& a_scripts) {
							for (const auto& script : a_scripts) {
								for (const auto& property : script.properties) {
									for (const auto& object : property.objects) {
										if (object.alias >= 0 && a_key(object.form) == Key{ plugin, last->local }) {
											named.insert(object.alias);
										}
									}
								}
							}
						};
						names(v.Begin());
						if (v.at < v.size && !v.bad) {
							v.U8();
							if (a_type != "QUST") {
								v.U8();
								names({ v.ReadScript() });
								return;
							}
							const auto rows = v.U16();
							names({ v.ReadScript() });
							for (auto n = rows; n > 0 && !v.bad; --n) {
								v.U16();
								v.U16();
								v.U32();
								v.U8();
								v.Text();
								v.Text();
							}
							for (auto n = v.U16(); n > 0 && !v.bad; --n) {
								const auto o = v.ReadObject();
								v.U16();
								v.format = v.U16();
								const auto scripts = v.Scripts();
								names(scripts);
								if (!scripts.empty()) {
									scripted.insert(o.alias);
								}
							}
						}
						return;
					}
					if (a_field == "CTDA" && a_size >= 16) {
						std::uint16_t function = 0;
						std::memcpy(&function, a_bytes + 8, sizeof(function));
						if (function == IS_ALIAS) {
							asked.insert(static_cast<int>(U32At(a_bytes + 12)));
						}
					}
					if (a_type != "QUST") {
						return;
					}
					const auto value = a_size >= 4 ? U32At(a_bytes) : 0;
					if (a_field == "ALST" || a_field == "ALLS" || a_field == "ALCS") {
						id = static_cast<int>(value);
						alias = &aliases[id];
						alias->place = a_field == "ALLS";
						alias->all = alias->all || a_field == "ALCS";
					} else if (a_field == "ALED") {
						alias = nullptr;
					} else if (!alias) {
						if (a_field == "QSTA" && a_size >= 4) {
							shown.insert(static_cast<int>(value));
						}
					} else if (a_field == "ALFL") {
						alias->fixed = true;
						alias->location = a_key(value);
					} else if (a_field == "ALFR" || a_field == "ALUA" || a_field == "ALEQ") {
						alias->fixed = true;
					} else if (a_field == "ALCO") {
						alias->made = true;
					} else if (a_field == "ALCA") {
						alias->at = static_cast<int>(value & 0xFFFF);  // the high half says "at" or "in"
					} else if (a_field == "ALFE") {
						alias->event = true;
					} else if (a_field == "ALFA") {
						alias->from = static_cast<int>(value);
					} else if (a_field == "ALRT") {
						for (std::size_t k = 0; k + 4 <= a_size; k += 4) {
							alias->tags.insert(a_key(U32At(a_bytes + k)));
						}
					} else if (a_field == "ALNA" || a_field == "CTDA") {
						alias->found = true;
					} else if (a_field == "ALFI") {
						aliases[static_cast<int>(value)].by.insert(id);
					} else if (a_field == "CNTO") {
						stocked.insert(id);
					}
				});
				for (const auto* list : { &named, &asked, &scripted, &shown, &stocked }) {
					for (const auto n : *list) {
						if (const auto it = aliases.find(n); it != aliases.end()) {
							it->second.matters = true;
						}
					}
				}
				for (const auto n : shown) {
					if (const auto it = aliases.find(n); it != aliases.end()) {
						it->second.shown = true;
					}
				}
			});
			if (!whole) {
				return std::nullopt;
			}
		}
		// What the places hold, in every plugin that has a record of one.
		std::set<Key> wanted;
		for (const auto& quest : quests) {
			for (const auto& [id, alias] : quest.aliases) {
				if (alias.location) {
					wanted.insert(*alias.location);
				}
			}
		}
		Places places;
		for (const auto& name : a_order) {
			if (wanted.empty()) {
				break;
			}
			const auto file = a_open(Lower(name));
			if (!file || !Records(*file, Lower(name), { "LCTN" }, { "LCTN" }, [&](const std::string&, const Key& a_self, const std::vector<char>* a_data, const auto& a_key) {
					if (!a_data || !wanted.contains(a_self)) {
						return;
					}
					Fields(*a_data, [&](std::string_view a_field, const char* a_bytes, std::size_t a_size) {
						if (a_field == "LCSR" || a_field == "ACSR") {
							for (std::size_t k = 0; k + 16 <= a_size; k += 16) {  // the tag, the reference, its place, its cell
								places[a_self][a_key(U32At(a_bytes + k))].insert(a_key(U32At(a_bytes + k + 4)));
							}
						}
					});
				})) {
				return std::nullopt;
			}
		}
		std::map<std::uint32_t, std::vector<Pick>> found;
		for (auto& quest : quests) {
			const auto local = quest.local;
			if (auto picks = PicksOf(std::move(quest), places); !picks.empty()) {
				found.emplace(local, std::move(picks));
			}
		}
		return found;
	}
}
