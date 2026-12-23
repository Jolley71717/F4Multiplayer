#include "game/Radio.h"

#include "RadioRules.h"
#include "game/RadioLayout.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace Radio
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr std::uint32_t PLAYER_ALIAS = static_cast<std::uint32_t>(-2);  // a holotape's: the player says the lines
		constexpr float         LONGEST_LEFT = 1800.0f;                         // seconds, for radio play
		constexpr float         SEEK_SHORT_OF_END = 1.0f;                                // a seek stays this far from the song's end
		constexpr auto          WATCH_LONGEST = std::chrono::minutes(30);
		constexpr int           WATCH_LINES = 400;  // a watch's lines in the log at most; the counts go on

		// A radio action of a scene that broadcasts from a transmitter, as it is now.
		struct Station
		{
			RE::BGSScene*            scene = nullptr;
			RE::BGSSceneActionRadio* action = nullptr;
			RE::TESObjectREFR*       transmitter = nullptr;
			bool                     heard = false;    // some receiver here listens
			bool                     playing = false;  // the engine's own word on the sound (GetState)
			bool                     paused = false;
			std::optional<float>     position;  // seconds, from the sound itself
			std::optional<float>     length;    // the same
			std::vector<RadioLayout::Copy> copies;  // each receiver's copy of the sound, the engine's own choice first
		};

		// The scenes with a radio action that isn't the player's, by form ID: they come from plugins, so looked for once.
		const std::vector<std::uint32_t>& RadioScenes()
		{
			static const auto scenes = [] {
				std::vector<std::uint32_t> found;
				const auto& [map, lock] = RE::TESForm::GetAllForms();
				RE::BSAutoReadLock l{ lock };
				if (map) {
					for (const auto& [id, form] : *map) {
						const auto scene = form ? form->As<RE::BGSScene>() : nullptr;
						if (scene && std::ranges::any_of(scene->actions, [](const RE::BGSSceneAction* a_action) {
								return a_action && a_action->GetActionType() == RadioLayout::RADIO_ACTION && a_action->actorID != PLAYER_ALIAS;
							})) {
							found.push_back(id);
						}
					}
				}
				std::ranges::sort(found);
				return found;
			}();
			return scenes;
		}

		bool Running(const RE::BGSSceneAction& a_action)
		{
			const auto status = static_cast<std::uint8_t>(a_action.status.underlying());
			return (status & 1) != 0 && (status & 2) == 0;
		}

		// It says a DJ's line, not a sound of its own.
		bool IsLine(const RE::BGSSceneActionRadio& a_action)
		{
			return a_action.topic || a_action.flags.all(RE::BGSSceneAction::Flag::kUseDialogueSubtype);
		}

		RE::BSSoundHandle& HandleOf(RadioLayout::Copy& a_copy, bool a_line)
		{
			return a_line ? a_copy.handles.voice : a_copy.handles.descriptor;
		}

		RadioRules::Action ActionOf(const Station& a_station)
		{
			const auto& action = *a_station.action;
			return {
				.running = Running(action),
				.sound = action.sound != nullptr,
				.topic = action.topic != nullptr,
				.lineBySubtype = action.flags.all(RE::BGSSceneAction::Flag::kUseDialogueSubtype),
				.transmitter = a_station.transmitter != nullptr,
				.seconds = a_station.length.value_or(0.0f),
			};
		}

		// The running radio actions of the active scenes; those nobody here listens to only when asked for.
		std::vector<Station> Stations(bool a_unheardToo)
		{
			std::vector<Station> stations;
			for (const auto id : RadioScenes()) {
				const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(id);
				if (!scene || (scene->niFlags.flags & 1) == 0 || !scene->parentQuest) {
					continue;
				}
				for (const auto action : scene->actions) {
					if (!action || action->GetActionType() != RadioLayout::RADIO_ACTION || action->actorID == PLAYER_ALIAS || !Running(*action)) {
						continue;
					}
					const auto transmitter = scene->parentQuest->GetAliasedRef(action->actorID).get();
					if (!transmitter) {
						continue;
					}
					Station station{ .scene = scene, .action = static_cast<RE::BGSSceneActionRadio*>(action), .transmitter = transmitter.get() };
					station.heard = RadioLayout::IsAnyoneListening(station.transmitter);
					if (!station.heard && !a_unheardToo) {
						continue;
					}
					RadioLayout::GetState(id, station.transmitter, &station.playing, &station.paused);
					// The handles are copied out under the radio's lock and asked with the lock let go.
					station.copies = RadioLayout::CopiesOf(id, station.transmitter);
					if (!station.copies.empty()) {
						auto& handle = HandleOf(station.copies.front(), IsLine(*station.action));
						if (const auto length = handle.IsValid() ? handle.GetDuration() : 0) {
							station.length = static_cast<float>(length) / 1000.0f;
							station.position = static_cast<float>(RadioLayout::PositionMs(handle)) / 1000.0f;
						}
					}
					stations.push_back(std::move(station));
				}
			}
			return stations;
		}

		std::string Seconds(const std::optional<float>& a_seconds)
		{
			return a_seconds ? std::format("{:.2f}", *a_seconds) : "?";
		}

		std::uint32_t IdOf(const RE::TESForm* a_form)
		{
			return a_form ? a_form->GetFormID() : 0;
		}

		// The DJ's line being said: the info, which response of it (from 0), the voice type of the info's own speaker (0 without one)
		// and the voice file, whose folder names the voice type as well.
		std::string LineOf(const Station& a_station)
		{
			const auto item = RadioLayout::LineOn(a_station.transmitter);
			if (!item || !item->info) {
				return " info=?";
			}
			const auto  response = item->GetCurrentResponse();
			const char* voice = response ? response->voice.c_str() : nullptr;
			const auto  speaker = item->info->GetSpeaker();
			return std::format(" info={:08X} response={} voiceType={:08X} voice='{}'", item->info->GetFormID(), static_cast<std::int32_t>(item->currentResponse),
				IdOf(speaker ? speaker->GetObjectVoiceType() : nullptr), voice ? voice : "");
		}

		// Every receiver's own place in the sound: whether the others follow when one is moved.
		std::string CopiesText(const Station& a_station)
		{
			std::string out;
			for (auto copy : a_station.copies) {
				auto& handle = HandleOf(copy, IsLine(*a_station.action));
				out += std::format("{}{:08X}@{}", out.empty() ? "" : ",", copy.receiver, handle.IsValid() ? std::format("{:.2f}", static_cast<float>(RadioLayout::PositionMs(handle)) / 1000.0f) : "?");
			}
			return out.empty() ? "none" : out;
		}

		std::string Describe(const Station& a_station)
		{
			const auto& action = *a_station.action;
			const auto  line = IsLine(action);
			return std::format("station={:08X} heard={} quest={:08X} scene={:08X} phase={} action={} song={} sound={:08X} now={:08X} topic={:08X} position={} length={} remaining={:.2f} playing={} paused={} copies={} line={}{}",
				a_station.transmitter->GetFormID(), a_station.heard, IdOf(a_station.scene->parentQuest), a_station.scene->GetFormID(), a_station.scene->currentActivePhase, action.uniqueID,
				RadioRules::IsSong(ActionOf(a_station)), IdOf(action.sound), action.soundID, IdOf(action.currentTopic ? action.currentTopic : action.topic), Seconds(a_station.position),
				Seconds(a_station.length), action.soundDuration, a_station.playing, a_station.paused, CopiesText(a_station), line, line ? LineOf(a_station) : "");
		}

		// This game's own steady clock in seconds, to hold a position against.
		double ClockSeconds()
		{
			return std::chrono::duration<double>(Clock::now().time_since_epoch()).count();
		}

		std::string List(bool a_unheardToo)
		{
			const auto  stations = Stations(a_unheardToo);
			std::string out = std::format("clock={:.2f} on={} frequency={:.2f} stations={}", ClockSeconds(), RE::RadioManager::QPlayerRadioEnabled(), RE::RadioManager::QCurrentPlayerFreq(), stations.size());
			for (const auto& station : stations) {
				out += "; " + Describe(station);
			}
			return out;
		}

		std::optional<float> Number(std::string_view a_text)
		{
			float value = 0.0f;
			const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value);
			return error == std::errc{} && end == a_text.data() + a_text.size() && std::isfinite(value) ? std::optional{ value } : std::nullopt;
		}

		std::optional<std::uint32_t> Hex(std::string_view a_text)
		{
			std::uint32_t value = 0;
			const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), value, 16);
			return error == std::errc{} && end == a_text.data() + a_text.size() ? std::optional{ value } : std::nullopt;
		}

		// The one heard station that plays a song now (a_station: that one, when more do), or why there is none.
		std::optional<Station> SongStation(std::optional<std::uint32_t> a_station, std::string& a_why)
		{
			std::vector<Station> songs;
			for (const auto& station : Stations(false)) {
				if ((!a_station || station.transmitter->GetFormID() == *a_station) && RadioRules::IsSong(ActionOf(station))) {
					songs.push_back(station);
				}
			}
			if (songs.size() == 1) {
				return songs.front();
			}
			a_why = songs.empty() ? "error: no station heard here plays a song now" : "error: more than one station heard here plays a song now, name one";
			return std::nullopt;
		}

		// As a listener's game will do with the leader's song: another sound in our own running scene, from partway. The
		// action's own sound and everything else of the scene stay as they are.
		std::string Play(RE::BGSSoundDescriptorForm* a_sound, float a_left, std::optional<std::uint32_t> a_station)
		{
			std::string why;
			const auto  station = SongStation(a_station, why);
			if (!station) {
				return why;
			}
			const auto before = Describe(*station);
			const auto playing = RadioLayout::PlaySound(station->scene->GetFormID(), station->transmitter, a_sound, a_left);
			if (playing == static_cast<std::uint32_t>(-1)) {
				return std::format("error: the game did not play it; {}", before);
			}
			station->action->soundID = playing;
			station->action->soundDuration = a_left;
			station->action->soundDone = false;
			return std::format("ok clock={:.2f} plays={:08X} left={:.2f}; before: {}", ClockSeconds(), playing, a_left, before);
		}

		// Moves the copy the engine goes by, as the engine's own mid-song start does, or every receiver's (a_all).
		std::string Seek(float a_by, bool a_all, std::optional<std::uint32_t> a_station)
		{
			std::string why;
			auto        station = SongStation(a_station, why);
			if (!station) {
				return why;
			}
			if (station->copies.empty() || !station->position || !station->length) {
				return "error: the song's sound is not ready";
			}
			const auto target = std::clamp(*station->position + a_by, 0.0f, *station->length - SEEK_SHORT_OF_END);
			const auto before = Describe(*station);
			std::size_t moved = 0;
			for (auto& copy : station->copies) {
				if (copy.handles.descriptor.IsValid() && (a_all || moved == 0)) {
					RadioLayout::SeekMs(copy.handles.descriptor, static_cast<std::uint32_t>(target * 1000.0f));
					++moved;
				}
			}
			station->action->soundDuration = *station->length - target;
			return std::format("ok clock={:.2f} moved={} from={:.2f} to={:.2f}; before: {}", ClockSeconds(), moved, *station->position, target, before);
		}

		// A watch: every frame each running broadcast, heard or not, and a line in the log when what it plays changes, with where
		// the last one had got to. For what goes by faster than the dev channel can ask (a station nobody hears), and through
		// menus and loads.
		struct Seen
		{
			std::uint32_t        phase = 0;
			std::uint32_t        action = 0;
			std::uint32_t        sound = 0;
			bool                 heard = false;
			std::optional<float> position;
			double               at = 0.0;
			int                  changes = 0;
		};

		struct Watching
		{
			Clock::time_point             until{};
			double                        began = 0.0;
			int                           lines = 0;
			std::map<std::uint32_t, Seen> scenes;  // by scene
		};

		std::optional<Watching> watching;

		std::string EndWatch(std::string_view a_why)
		{
			std::string out = std::format("watch {} after {:.1f} s", a_why, ClockSeconds() - watching->began);
			for (const auto& [scene, seen] : watching->scenes) {
				out += std::format("; scene={:08X} changes={}", scene, seen.changes);
			}
			watching.reset();
			REX::INFO("Radio: {}", out);
			return out;
		}
	}

	std::string Command(std::string_view a_args)
	{
		std::vector<std::string_view> args;
		while (!a_args.empty()) {
			const auto end = a_args.find(' ');
			if (end != 0) {
				args.push_back(a_args.substr(0, end));
			}
			a_args.remove_prefix(end == std::string_view::npos ? a_args.size() : end + 1);
		}
		if (const auto player = RE::PlayerCharacter::GetSingleton(); !player || !player->GetParentCell()) {
			return "error: not in game";
		}
		const auto verb = args.empty() ? ""sv : args[0];
		const auto station = args.size() > (verb == "play" ? 3u : 2u) ? Hex(args.back()) : std::nullopt;
		if (verb.empty() || (verb == "all" && args.size() == 1)) {
			return List(verb == "all");
		}
		// The Pip-Boy's radio, on the station it was tuned to last.
		if ((verb == "on" || verb == "off") && args.size() == 1) {
			RE::RadioManager::EnablePlayerRadio(verb == "on", false);
			return std::format("ok on={} frequency={:.2f}", RE::RadioManager::QPlayerRadioEnabled(), RE::RadioManager::QCurrentPlayerFreq());
		}
		if (verb == "play" && (args.size() == 3 || (args.size() == 4 && station))) {
			const auto id = Hex(args[1]);
			const auto sound = id ? RE::TESForm::GetFormByID<RE::BGSSoundDescriptorForm>(*id) : nullptr;
			const auto left = Number(args[2]);
			if (!sound) {
				return "error: no such sound";
			}
			if (!left || *left <= 0.0f || *left > LONGEST_LEFT) {
				return "error: the seconds left are more than 0 and at most 1800";
			}
			return Play(sound, *left, station);
		}
		if ((verb == "seek" || verb == "seekall") && (args.size() == 2 || (args.size() == 3 && station))) {
			if (const auto by = Number(args[1])) {
				return Seek(*by, verb == "seekall", station);
			}
		}
		if (verb == "watch" && args.size() == 2) {
			if (args[1] == "stop") {
				return watching ? EndWatch("stopped") : "error: no watch";
			}
			if (const auto seconds = Number(args[1]); seconds && *seconds > 0.0f && *seconds <= std::chrono::duration<float>(WATCH_LONGEST).count()) {
				watching.emplace();
				watching->began = ClockSeconds();
				watching->until = Clock::now() + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(*seconds));
				return "ok";
			}
		}
		return "error: usage: radio [all] | on | off | play <soundHex> <secondsLeft> [stationHex] | seek|seekall <seconds> [stationHex] | watch <seconds>|stop";
	}

	void DevFrame()
	{
		if (!watching) {
			return;
		}
		if (Clock::now() >= watching->until) {
			EndWatch("done");
			return;
		}
		const auto now = ClockSeconds();
		for (const auto& station : Stations(true)) {
			const auto& action = *station.action;
			const auto [at, fresh] = watching->scenes.try_emplace(station.scene->GetFormID());
			auto&      seen = at->second;
			const bool changed = fresh || std::tie(seen.phase, seen.action, seen.sound, seen.heard) != std::tuple{ station.scene->currentActivePhase, action.uniqueID, action.soundID, station.heard };
			if (changed) {
				seen.changes += fresh ? 0 : 1;
				if (watching->lines < WATCH_LINES) {
					++watching->lines;
					REX::INFO("Radio: watch clock={:.2f} {}; before: now={:08X} position={} seen={:.2f}", now, Describe(station), seen.sound, Seconds(seen.position), seen.at);
				}
			}
			seen.phase = station.scene->currentActivePhase;
			seen.action = action.uniqueID;
			seen.sound = action.soundID;
			seen.heard = station.heard;
			seen.position = station.position;
			seen.at = now;
		}
	}
}
