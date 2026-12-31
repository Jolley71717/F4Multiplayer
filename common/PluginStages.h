#pragma once

#include "PluginDoors.h"
#include "QuestFacts.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// The stages of its quest that a scene sets as it or a phase of it begins or ends or a timer of it runs out, and those a line sets as
// it is said, read from the plugins' files.
//
// The game keeps them in four tables of its own, by the address of the scene, phase, action or line (+6363F0, +642A00, +641660,
// +69F260, IDs 2206834, 2207053, 2207018, 2208460). It takes no lock to look in one, nor to add to one or take from it as any quest's
// scenes load or go (+6364B0, +642AB0, +641700, +69F320), which its loader's thread does while the world is played. Nobody
// else can look in one safely, so what the game put there is read where it read it:
// - a scene's and a phase's SCQS, begin and end, two bytes each (+634750 ID 2206816, +6425C0 ID 2207048);
// - a timer action's SCQS, two bytes, or its INTV in older files (+6413C0 ID 2207015);
// - a line's TIQS, begin and end (+69C320 ID 2208420).
// All of it is set as the record loads and only then.
// The scene a line starts is in such a table too, by the line. That one has a lock, but a line that goes takes its entry out
// after it has let go of it (~TESTopicInfo, +69BE70 and +6A2250, by +6A4520), so its TSCE is read here with the rest: a form
// ID, set as the record loads (+69ED20, ID 2208455) and put through the file's own masters after.
namespace PluginStages
{
	using QuestFacts::Form;

	constexpr std::uint32_t PARTIAL = 0x4000;  // a record's flag: the game takes only some of its fields
	constexpr std::uint16_t TIMER = 2;         // an action's ANAM (QuestFacts::ActionKind)
	constexpr Form          NOT_HERE = 0xFFFFFFFF;  // for a scene the facts lack: whoever follows it is unsure

	namespace Detail
	{
		using PluginDoors::Key;

		inline void Add(std::vector<int>& a_stages, const char* a_data)
		{
			std::int16_t stage = -1;  // the game's "none"
			std::memcpy(&stage, a_data, sizeof(stage));
			if (stage >= 0 && std::ranges::find(a_stages, stage) == a_stages.end()) {
				a_stages.push_back(stage);
			}
		}

		struct Told
		{
			std::vector<int> stages;
			std::uint32_t    starts = 0;  // a line's scene, as the file has it
		};

		// None: the record's fields run past its end.
		inline std::optional<Told> ToldBy(bool a_scene, const std::vector<char>& a_data)
		{
			Told                         told;
			auto&                        stages = told.stages;
			std::optional<std::uint16_t> action;  // the kind of the action whose fields these are
			const bool whole = PluginFile::Fields(a_data, [&](std::string_view a_type, const char* a_bytes, std::size_t a_size) {
				if (!a_scene) {
					if (a_type == "TIQS" && a_size >= 4) {
						Add(stages, a_bytes);
						Add(stages, a_bytes + 2);
					} else if (a_type == "TSCE" && a_size >= sizeof(told.starts)) {
						std::memcpy(&told.starts, a_bytes, sizeof(told.starts));
					}
				} else if (a_type == "ANAM") {
					action.reset();
					if (a_size >= 2) {  // an action's end is an ANAM of nothing
						std::uint16_t kind = 0;
						std::memcpy(&kind, a_bytes, sizeof(kind));
						action = kind;
					}
				} else if (action) {
					if (*action == TIMER && (a_type == "SCQS" || a_type == "INTV") && a_size >= 2) {
						Add(stages, a_bytes);
					}
				} else if (a_type == "SCQS" && a_size >= 4) {
					Add(stages, a_bytes);
					Add(stages, a_bytes + 2);
				}
			});
			return whole ? std::optional{ std::move(told) } : std::nullopt;
		}
	}

	struct Result
	{
		std::size_t told = 0;    // scenes and lines whose record was read
		std::size_t untold = 0;  // the others
	};

	// The stages into a_world's scenes and lines, and into its lines the scenes they start. a_records: by plugin, the scenes and lines
	// whose record the game took from it (the last that has one). a_key: a form as the files have it. One whose record can't be read
	// is taken out of the facts and its quest put among those whose scenes aren't all here (World::scenesAway), so whatever is judged by it is unknown, not without effect.
	inline Result Note(QuestFacts::World& a_world, const std::map<std::string, std::vector<Form>>& a_records, const std::function<std::optional<PluginDoors::Key>(Form)>& a_key,
		const PluginDoors::Open& a_open, const std::function<void(const std::string&)>& a_unread = {})
	{
		Result     result;
		const auto away = [&](Form a_form) {
			++result.untold;
			if (const auto scene = a_world.scenes.find(a_form); scene != a_world.scenes.end()) {
				a_world.scenesAway.insert(scene->second.quest);
				a_world.scenes.erase(scene);
			}
			if (const auto line = a_world.infos.find(a_form); line != a_world.infos.end()) {
				a_world.scenesAway.insert(line->second.quest);
				a_world.infos.erase(line);
			}
		};
		std::map<PluginDoors::Key, Form> scenes;
		for (const auto& [form, scene] : a_world.scenes) {
			if (auto key = a_key(form)) {
				scenes.emplace(std::move(*key), form);
			}
		}
		std::map<Form, bool> seen;
		for (const auto& [plugin, forms] : a_records) {
			std::map<PluginDoors::Key, Form> wanted;
			for (const Form form : forms) {
				seen.emplace(form, false);
				if (auto key = a_key(form)) {
					wanted.emplace(std::move(*key), form);
				}
			}
			const auto file = a_open(plugin);
			const bool whole = file && PluginDoors::Detail::Records(
				*file, PluginDoors::Detail::Lower(plugin), { "QUST" }, { "SCEN", "INFO" },
				[&](const std::string& a_type, const PluginDoors::Key& a_self, const std::vector<char>* a_data, const auto& a_fileKey) {
					const auto it = wanted.find(a_self);
					const auto told = it != wanted.end() && a_data ? Detail::ToldBy(a_type == "SCEN", *a_data) : std::nullopt;
					if (!told) {
						return;
					}
					if (const auto scene = a_world.scenes.find(it->second); a_type == "SCEN" && scene != a_world.scenes.end()) {
						scene->second.stages = told->stages;
						seen[it->second] = true;
					} else if (const auto line = a_world.infos.find(it->second); a_type == "INFO" && line != a_world.infos.end()) {
						line->second.stages = told->stages;
						if (told->starts != 0) {
							const auto started = scenes.find(a_fileKey(told->starts));
							line->second.scene = started != scenes.end() ? started->second : NOT_HERE;
						}
						seen[it->second] = true;
					}
				},
				{}, PluginFile::COMPRESSED | PARTIAL);
			if (!whole && a_unread) {
				a_unread(plugin);
			}
		}
		std::vector<Form> gone;  // here, but of no file named
		for (const auto& [form, scene] : a_world.scenes) {
			if (const auto it = seen.find(form); it == seen.end() || !it->second) {
				gone.push_back(form);
			}
		}
		for (const auto& [form, line] : a_world.infos) {
			if (const auto it = seen.find(form); it == seen.end() || !it->second) {
				gone.push_back(form);
			}
		}
		std::ranges::for_each(gone, away);
		result.told = a_world.scenes.size() + a_world.infos.size();
		return result;
	}
}
