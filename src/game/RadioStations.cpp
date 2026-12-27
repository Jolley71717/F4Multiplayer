#include "game/RadioStations.h"

#include "game/RadioGate.h"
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
		constexpr std::uint16_t QUEST_RUNNING = 1;      // TESQuest::data.flags
		constexpr auto          LOOK_EVERY = std::chrono::seconds(1);  // for quests started since
		constexpr auto          LONGEST_WAIT = std::chrono::seconds(2);  // for one sound's length; then it counts as short

		struct Repertoire
		{
			std::set<std::uint32_t> scenes;
			std::set<std::uint32_t> sounds;
			std::set<std::uint32_t> infos;
			std::uint32_t           bySubtype = 0;  // lines the station takes from other quests' topics: not counted
			bool                    others = false;  // it says lines of other quests, by subtype or by a topic of theirs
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

		std::vector<std::uint32_t>           scenes;  // Scenes(), sorted
		std::map<std::uint32_t, std::size_t> looked;  // by the quest: how many scenes it had when we looked through them
		Clock::time_point                    lookedAt{};

		RadioRules::Repertoire Counts(const RE::TESQuest* a_quest, const Repertoire& a_station)
		{
			const auto songs = std::ranges::count_if(a_station.sounds, [](std::uint32_t a_sound) {
				const auto length = lengths.find(a_sound);
				return length != lengths.end() && length->second >= RadioRules::SHORTEST_SONG;
			});
			return { .objectives = !a_quest || !a_quest->objectives.empty(), .songs = static_cast<std::uint32_t>(songs), .lines = static_cast<std::uint32_t>(a_station.infos.size()),
				.others = a_station.others };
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

	namespace
	{
		// Adds a scene to what its quest's stations have to play; songs not measured yet are.
		void Count(const RE::BGSScene& a_scene)
		{
			if (!a_scene.parentQuest) {
				return;
			}
			for (const auto action : a_scene.actions) {
				if (!IsRadioAction(action)) {
					continue;
				}
				const auto& radio = *static_cast<const RE::BGSSceneActionRadio*>(action);
				auto&       station = stations[{ a_scene.parentQuest->GetFormID(), action->actorID }];
				station.scenes.insert(a_scene.GetFormID());
				const bool bySubtype = radio.flags.all(RE::BGSSceneAction::Flag::kUseDialogueSubtype);
				const auto owner = radio.topic ? radio.topic->ownerQuest : nullptr;
				station.bySubtype += bySubtype;
				station.others = station.others || RadioRules::SaysOthers(bySubtype, owner ? owner->GetFormID() : 0, a_scene.parentQuest->GetFormID());
				if (const auto topic = radio.topic) {
					for (std::uint32_t i = 0; topic->topicInfos && i < topic->numTopicInfos; ++i) {
						if (const auto info = topic->topicInfos[i]) {
							station.infos.insert(info->GetFormID());
						}
					}
				} else if (radio.sound && !bySubtype) {
					const auto sound = radio.sound->GetFormID();
					station.sounds.insert(sound);
					if (!lengths.contains(sound) && !std::ranges::contains(waiting, sound) && !std::ranges::contains(measuring, sound, &Measuring::sound)) {
						waiting.push_back(sound);
					}
				}
			}
		}
	}

	const std::vector<std::uint32_t>& Scenes()
	{
		const auto lock = RadioGate::Enter();
		// Asked of the running quests, again and again: a list of all scenes made once lacked the stations whose quest started
		// later (seen in the game: Diamond City Radio, started after the first look).
		const auto now = Clock::now();
		const auto handler = RE::TESDataHandler::GetSingleton();
		if (!handler || (lookedAt != Clock::time_point{} && now - lookedAt < LOOK_EVERY)) {
			return scenes;
		}
		lookedAt = now;
		for (const auto quest : handler->GetFormArray<RE::TESQuest>()) {
			if (!quest || (quest->data.flags & QUEST_RUNNING) == 0 || quest->scenes.empty()) {
				continue;
			}
			auto& count = looked[quest->GetFormID()];
			if (count == quest->scenes.size()) {
				continue;
			}
			count = quest->scenes.size();
			for (const auto scene : quest->scenes) {
				if (!scene || !std::ranges::any_of(scene->actions, IsRadioAction)) {
					continue;
				}
				const auto id = scene->GetFormID();
				const auto at = std::ranges::lower_bound(scenes, id);
				if (at == scenes.end() || *at != id) {
					scenes.insert(at, id);
					if (begun) {
						Count(*scene);
					}
				}
			}
		}
		return scenes;
	}

	void Measure()
	{
		const auto lock = RadioGate::Enter();
		if (begun) {
			return;
		}
		for (const auto id : Scenes()) {
			if (const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(id)) {
				Count(*scene);
			}
		}
		begun = true;
	}

	void Frame()
	{
		const auto lock = RadioGate::Enter();
		if (!begun) {
			return;
		}
		(void)Scenes();  // stations whose quest started since
		if (waiting.empty() && measuring.empty()) {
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
		if (!a_quest) {
			return false;
		}
		const auto lock = RadioGate::Enter();
		// Its own songs only: another station found meanwhile doesn't make this one unknown.
		const auto station = stations.find({ a_quest->GetFormID(), a_alias });
		return station != stations.end() && std::ranges::all_of(station->second.sounds, [](std::uint32_t a_sound) { return lengths.contains(a_sound); }) &&
		       RadioRules::IsBroadcast(Counts(a_quest, station->second));
	}

	std::vector<RE::NiPointer<RE::TESObjectREFR>> Broadcasters(const RadioRules::Sharing& a_sharing)
	{
		std::vector<RE::NiPointer<RE::TESObjectREFR>> out;
		for (const auto& [key, station] : stations) {
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(key.first);
			if (!quest || (quest->data.flags & QUEST_RUNNING) == 0 || !IsBroadcast(quest, key.second) || !RadioRules::GoesAlong(Counts(quest, station), a_sharing)) {
				continue;
			}
			if (auto transmitter = quest->GetAliasedRef(key.second).get(); transmitter && !std::ranges::contains(out, transmitter)) {
				out.push_back(std::move(transmitter));
			}
		}
		return out;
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
			out += std::format("; quest={:08X} '{}' alias={} station={:08X} broadcast={} objectives={} scenes={} sounds={} songs={} shortest={:.1f} longest={:.1f} unknown={} infos={} subtype={} others={}", key.first,
				name ? name : "", key.second, transmitter ? transmitter->GetFormID() : 0, RadioRules::IsBroadcast(counts), counts.objectives, station.scenes.size(), station.sounds.size(),
				counts.songs, shortest, longest, unknown, counts.lines, station.bySubtype, counts.others);
		}
		return out;
	}
}
