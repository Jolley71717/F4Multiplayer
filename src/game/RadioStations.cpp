#include "game/RadioStations.h"

#include "RadioRules.h"
#include "game/RadioLayout.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <format>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace RadioStations
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr std::uint32_t PLAYER_ALIAS = static_cast<std::uint32_t>(-2);
		constexpr std::uint32_t SOUND_FLAGS = 0x10;     // as the playsound dev command makes one
		constexpr std::size_t   AT_ONCE = 4;            // sounds made and not played, at a time
		constexpr auto          LONGEST_WAIT = std::chrono::seconds(2);  // for one sound's length; then it counts as short

		struct Repertoire
		{
			std::set<std::uint32_t> scenes;
			std::set<std::uint32_t> sounds;
			std::set<std::uint32_t> infos;
			std::uint32_t           bySubtype = 0;  // lines the station takes from other quests' topics: not counted
		};

		struct Measuring
		{
			std::uint32_t     sound = 0;
			RE::BSSoundHandle handle;
			Clock::time_point since{};
		};

		using Key = std::pair<std::uint32_t, std::uint32_t>;  // quest, alias

		std::map<Key, Repertoire>      stations;
		std::map<std::uint32_t, float> lengths;  // by the sound, seconds; 0: not known
		std::vector<std::uint32_t>     waiting;
		std::vector<Measuring>         measuring;
		bool                           begun = false;

		RadioRules::Repertoire Counts(const RE::TESQuest* a_quest, const Repertoire& a_station)
		{
			const auto songs = std::ranges::count_if(a_station.sounds, [](std::uint32_t a_sound) {
				const auto length = lengths.find(a_sound);
				return length != lengths.end() && length->second >= RadioRules::SHORTEST_SONG;
			});
			return { .objectives = !a_quest || !a_quest->objectives.empty(), .songs = static_cast<std::uint32_t>(songs), .lines = static_cast<std::uint32_t>(a_station.infos.size()) };
		}
	}

	bool IsRadioAction(const RE::BGSSceneAction* a_action)
	{
		return a_action && a_action->GetActionType() == RadioLayout::RADIO_ACTION && a_action->actorID != PLAYER_ALIAS;
	}

	bool IsLine(const RE::BGSSceneActionRadio& a_action)
	{
		return a_action.topic || a_action.flags.all(RE::BGSSceneAction::Flag::kUseDialogueSubtype);
	}

	const std::vector<std::uint32_t>& Scenes()
	{
		// They come from plugins, so looked for once.
		static const auto scenes = [] {
			std::vector<std::uint32_t> found;
			const auto& [map, lock] = RE::TESForm::GetAllForms();
			RE::BSAutoReadLock l{ lock };
			if (map) {
				for (const auto& [id, form] : *map) {
					const auto scene = form ? form->As<RE::BGSScene>() : nullptr;
					if (scene && std::ranges::any_of(scene->actions, IsRadioAction)) {
						found.push_back(id);
					}
				}
			}
			std::ranges::sort(found);
			return found;
		}();
		return scenes;
	}

	void Measure()
	{
		if (begun) {
			return;
		}
		begun = true;
		std::set<std::uint32_t> sounds;
		for (const auto id : Scenes()) {
			const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(id);
			if (!scene || !scene->parentQuest) {
				continue;
			}
			for (const auto action : scene->actions) {
				if (!IsRadioAction(action)) {
					continue;
				}
				const auto radio = static_cast<const RE::BGSSceneActionRadio*>(action);
				auto&      station = stations[{ scene->parentQuest->GetFormID(), action->actorID }];
				station.scenes.insert(id);
				if (const auto topic = radio->topic) {
					for (std::uint32_t i = 0; topic->topicInfos && i < topic->numTopicInfos; ++i) {
						if (const auto info = topic->topicInfos[i]) {
							station.infos.insert(info->GetFormID());
						}
					}
				} else if (IsLine(*radio)) {
					++station.bySubtype;
				} else if (radio->sound) {
					station.sounds.insert(radio->sound->GetFormID());
					sounds.insert(radio->sound->GetFormID());
				}
			}
		}
		waiting.assign(sounds.begin(), sounds.end());
	}

	void Frame()
	{
		if (!begun || (waiting.empty() && measuring.empty())) {
			return;
		}
		const auto now = Clock::now();
		std::erase_if(measuring, [&](Measuring& a_one) {
			const auto ms = a_one.handle.IsValid() ? a_one.handle.GetDuration() : 0;
			if (ms == 0 && now - a_one.since < LONGEST_WAIT) {
				return false;
			}
			lengths[a_one.sound] = static_cast<float>(ms) / 1000.0f;
			a_one.handle.Stop();  // made and never played: let go
			return true;
		});
		const auto audio = RE::BSAudioManager::GetSingleton();
		while (audio && !waiting.empty() && measuring.size() < AT_ONCE) {
			Measuring one{ .sound = waiting.back(), .since = now };
			waiting.pop_back();
			const auto sound = RE::TESForm::GetFormByID<RE::BGSSoundDescriptorForm>(one.sound);
			if (sound && audio->GetSoundHandle(one.handle, sound, 0.0f, SOUND_FLAGS)) {
				measuring.push_back(one);
			} else {
				lengths[one.sound] = 0.0f;
			}
		}
	}

	bool Measured()
	{
		return begun && waiting.empty() && measuring.empty();
	}

	bool IsBroadcast(const RE::TESQuest* a_quest, std::uint32_t a_alias)
	{
		if (!a_quest || !Measured()) {
			return false;
		}
		const auto station = stations.find({ a_quest->GetFormID(), a_alias });
		return station != stations.end() && RadioRules::IsBroadcast(Counts(a_quest, station->second));
	}

	std::string Describe()
	{
		if (!Measured()) {
			return std::format("measuring: {} sounds measured, {} to go", lengths.size(), waiting.size() + measuring.size());
		}
		std::string out = std::format("stations={}", stations.size());
		for (const auto& [key, station] : stations) {
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(key.first);
			const auto counts = Counts(quest, station);
			const auto transmitter = quest ? quest->GetAliasedRef(key.second).get() : nullptr;
			float      shortest = 0.0f;
			float      longest = 0.0f;
			int        unknown = 0;
			for (const auto sound : station.sounds) {
				const auto length = lengths[sound];
				unknown += length == 0.0f;
				shortest = length > 0.0f && (shortest == 0.0f || length < shortest) ? length : shortest;
				longest = std::max(longest, length);
			}
			const char* name = quest ? quest->formEditorID.c_str() : nullptr;
			out += std::format("; quest={:08X} '{}' alias={} station={:08X} broadcast={} objectives={} scenes={} sounds={} songs={} shortest={:.1f} longest={:.1f} unknown={} infos={} subtype={}", key.first,
				name ? name : "", key.second, transmitter ? transmitter->GetFormID() : 0, RadioRules::IsBroadcast(counts), counts.objectives, station.scenes.size(), station.sounds.size(),
				counts.songs, shortest, longest, unknown, counts.lines, station.bySubtype);
		}
		return out;
	}
}
