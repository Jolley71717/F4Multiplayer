#include "game/Radio.h"

#include "RadioRules.h"
#include "game/Conversations.h"
#include "game/RadioHold.h"
#include "game/RadioLayout.h"
#include "game/RadioStations.h"
#include "game/RadioTogether.h"
#include "game/SaveGuard.h"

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

		RE::BSSoundHandle& HandleOf(RadioLayout::Copy& a_copy, bool a_line)
		{
			return a_line ? a_copy.handles.voice : a_copy.handles.descriptor;
		}

		RadioRules::Action ActionOf(const Station& a_station)
		{
			const auto& action = *a_station.action;
			return {
				.running = RadioLayout::IsRunning(action),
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
			for (const auto id : RadioStations::Scenes()) {
				const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(id);
				if (!scene || (scene->niFlags.flags & 1) == 0 || !scene->parentQuest) {
					continue;
				}
				for (const auto action : scene->actions) {
					if (!RadioStations::IsRadioAction(action) || !RadioLayout::IsRunning(*action)) {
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
						auto& handle = HandleOf(station.copies.front(), RadioStations::IsLine(*station.action));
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

		// The DJ's line being said: the info, the number of the response heard (as its voice file has it), the voice type of the
		// info's own speaker (0 without one) and the voice file, whose folder names the voice type as well.
		std::string LineOf(const Station& a_station)
		{
			const auto item = RadioLayout::LineOn(a_station.transmitter);
			if (!item || !item->info) {
				return " info=?";
			}
			const auto  heard = RadioLayout::HeardResponse(*item);
			const auto  response = heard ? item->responses[*heard] : nullptr;
			const char* voice = response ? response->voice.c_str() : nullptr;
			const auto  speaker = item->info->GetSpeaker();
			return std::format(" info={:08X} response={} voiceType={:08X} voice='{}'", item->info->GetFormID(), heard ? Conversations::ResponseNumberOf(item->info, *heard) : 0,
				IdOf(speaker ? speaker->GetObjectVoiceType() : nullptr), voice ? voice : "");
		}

		// Every receiver's own place in the sound: whether the others follow when one is moved.
		std::string CopiesText(const Station& a_station)
		{
			std::string out;
			for (auto copy : a_station.copies) {
				auto& handle = HandleOf(copy, RadioStations::IsLine(*a_station.action));
				out += std::format("{}{:08X}@{}", out.empty() ? "" : ",", copy.receiver, handle.IsValid() ? std::format("{:.2f}", static_cast<float>(RadioLayout::PositionMs(handle)) / 1000.0f) : "?");
			}
			return out.empty() ? "none" : out;
		}

		// What we play on a held station ourselves goes under the transmitter's form ID: never a scene's, so no scene's end stops it.
		std::string OursOn(RE::TESObjectREFR* a_transmitter)
		{
			std::string out;
			for (auto copy : RadioLayout::CopiesOf(a_transmitter->GetFormID(), a_transmitter)) {
				for (const bool line : { false, true }) {
					if (auto& handle = HandleOf(copy, line); handle.IsValid()) {
						out += std::format("{}{}:{:08X}@{:.2f}/{:.2f}", out.empty() ? "" : ",", line ? "line" : "song", copy.receiver, static_cast<float>(RadioLayout::PositionMs(handle)) / 1000.0f,
							static_cast<float>(handle.GetDuration()) / 1000.0f);
					}
				}
			}
			return out.empty() ? "none" : out;
		}

		std::string Describe(const Station& a_station)
		{
			const auto& action = *a_station.action;
			const auto  line = RadioStations::IsLine(action);
			return std::format("station={:08X} heard={} quest={:08X} scene={:08X} phase={} action={} song={} sound={:08X} now={:08X} topic={:08X} position={} length={} remaining={:.2f} playing={} paused={} copies={} held={} ours={} line={}{}",
				a_station.transmitter->GetFormID(), a_station.heard, IdOf(a_station.scene->parentQuest), a_station.scene->GetFormID(), a_station.scene->currentActivePhase, action.uniqueID,
				RadioRules::IsSong(ActionOf(a_station)), IdOf(action.sound), action.soundID, IdOf(action.currentTopic ? action.currentTopic : action.topic), Seconds(a_station.position),
				Seconds(a_station.length), action.soundDuration, a_station.playing, a_station.paused, CopiesText(a_station), RadioHold::IsHeld(a_station.action), OursOn(a_station.transmitter), line, line ? LineOf(a_station) : "");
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

		// The station heard here (a_station: that one, when there are more), or why there is none.
		RE::TESObjectREFR* HeardStation(std::optional<std::uint32_t> a_station, std::string& a_why)
		{
			RE::TESObjectREFR* found = nullptr;
			for (const auto& station : Stations(false)) {
				if (a_station && station.transmitter->GetFormID() != *a_station) {
					continue;
				}
				if (found && found != station.transmitter) {
					a_why = "error: more than one station is heard here, name one";
					return nullptr;
				}
				found = station.transmitter;
			}
			a_why = found ? "" : "error: no such station is heard here";
			return found;
		}

		RE::TESObjectREFR* HeldStation(std::optional<std::uint32_t> a_station, std::string& a_why)
		{
			const auto station = HeardStation(a_station, a_why);
			if (station && !RadioHold::IsHeld(station->GetFormID())) {
				a_why = "error: that station is not held (radio hold)";
				return nullptr;
			}
			return station;
		}

		std::string Hold(std::optional<std::uint32_t> a_station)
		{
			if (!RadioStations::Measured()) {
				return "error: run `radio stations` first, until it lists them: only a broadcast may be held";
			}
			std::string why;
			const auto  transmitter = HeardStation(a_station, why);
			if (!transmitter) {
				return why;
			}
			for (const auto& station : Stations(false)) {
				if (station.transmitter == transmitter && RadioStations::IsBroadcast(station.scene->parentQuest, station.action->actorID)) {
					const auto before = Describe(station);
					why = RadioHold::Hold(transmitter);
					return why.empty() ? std::format("ok clock={:.2f} held {:08X}; before: {}", ClockSeconds(), transmitter->GetFormID(), before) : "error: " + why;
				}
			}
			return "error: what plays there now is no broadcast's";
		}

		// A line's voice file is played from its start and moved once it is seen playing (DevFrame).
		struct LineSeek
		{
			std::uint32_t     station = 0;
			std::uint32_t     to = 0;
			Clock::time_point until{};
		};

		std::optional<LineSeek> lineSeek;

		std::string Release(std::uint32_t a_station)
		{
			if (!RadioHold::IsHeld(a_station)) {
				return "error: that station is not held";
			}
			lineSeek.reset();
			RadioLayout::StopSounds(a_station);
			RadioHold::Release(a_station);
			return std::format("ok clock={:.2f}", ClockSeconds());
		}

		// As a follower's game will play the leader's song on the station it holds.
		std::string Play(RE::BGSSoundDescriptorForm* a_sound, float a_left, std::optional<std::uint32_t> a_station)
		{
			std::string why;
			const auto  station = HeldStation(a_station, why);
			if (!station) {
				return why;
			}
			lineSeek.reset();
			const auto key = station->GetFormID();
			RadioLayout::StopSounds(key);  // a line of ours: a song replaces only a song
			const auto playing = RadioLayout::PlaySound(key, station, a_sound, a_left);
			return playing == static_cast<std::uint32_t>(-1) ? "error: the game did not play it" : std::format("ok clock={:.2f} plays={:08X} left={:.2f}", ClockSeconds(), playing, a_left);
		}

		// And the leader's DJ line.
		std::string PlayLine(std::uint32_t a_info, std::uint8_t a_response, std::uint32_t a_voiceType, float a_from, std::optional<std::uint32_t> a_station)
		{
			std::string why;
			const auto  station = HeldStation(a_station, why);
			if (!station) {
				return why;
			}
			const auto path = Conversations::VoiceFile(a_info, a_response, a_voiceType);
			if (path.empty()) {
				return "error: no voice file for that line";
			}
			const auto key = station->GetFormID();
			RadioLayout::StopSounds(key);
			lineSeek.reset();
			if (RadioLayout::PlayVoiceFile(key, station, path.c_str())) {
				if (a_from > 0.0f) {
					lineSeek = LineSeek{ key, static_cast<std::uint32_t>(a_from * 1000.0f), Clock::now() + std::chrono::seconds(3) };
				}
				return std::format("ok clock={:.2f} from={:.2f} file='{}'", ClockSeconds(), a_from, path);
			}
			return std::format("error: the game did not play '{}'", path);
		}

		void SeekLine()
		{
			if (!lineSeek) {
				return;
			}
			const auto station = SaveGuard::LookUp<RE::TESObjectREFR>(lineSeek->station);
			auto       copies = station ? RadioLayout::CopiesOf(lineSeek->station, station) : std::vector<RadioLayout::Copy>{};
			if (!copies.empty() && copies.front().handles.voice.IsPlaying()) {
				RadioLayout::SeekMs(copies.front().handles.voice, lineSeek->to);
				REX::INFO("Radio: the line plays and is moved to {:.2f}", static_cast<float>(lineSeek->to) / 1000.0f);
				lineSeek.reset();
			} else if (Clock::now() >= lineSeek->until) {
				REX::WARN("Radio: the line was not seen playing in 3 s, so not moved");
				lineSeek.reset();
			}
		}

		// Moves the copy the engine goes by, as the engine's own mid-song start does, or every receiver's (a_all).
		std::string Seek(float a_by, bool a_all, std::optional<std::uint32_t> a_station)
		{
			std::string why;
			// On a held station: what we play there, a song or a line.
			if (const auto held = HeldStation(a_station, why)) {
				std::string out;
				for (auto& copy : RadioLayout::CopiesOf(held->GetFormID(), held)) {
					for (const bool line : { false, true }) {
						auto&      handle = HandleOf(copy, line);
						const auto length = handle.IsValid() ? static_cast<float>(handle.GetDuration()) / 1000.0f : 0.0f;
						if (length <= SEEK_SHORT_OF_END || (!a_all && !out.empty())) {
							continue;
						}
						const auto from = static_cast<float>(RadioLayout::PositionMs(handle)) / 1000.0f;
						const auto to = std::clamp(from + a_by, 0.0f, length - SEEK_SHORT_OF_END);
						RadioLayout::SeekMs(handle, static_cast<std::uint32_t>(to * 1000.0f));
						out += std::format("{}ours {:08X} from={:.2f} to={:.2f}", out.empty() ? "" : "; ", copy.receiver, from, to);
					}
				}
				return out.empty() ? "error: nothing of ours plays on the held station" : std::format("ok clock={:.2f} {}", ClockSeconds(), out);
			}
			auto station = SongStation(a_station, why);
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
		const auto named = args.size() == 2 ? Hex(args[1]) : std::nullopt;
		if (verb == "shared" && args.size() == 1) {
			return std::format("clock={:.2f} {}", ClockSeconds(), RadioTogether::Describe());
		}
		if (verb == "tape" && (args.size() == 1 || args.size() == 2)) {
			if (args.size() == 2 && args[1] == "pause") {
				RadioTogether::PauseTape();
				return RadioTogether::Tape(0);
			}
			if (args.size() == 2 && args[1] == "list") {
				return RadioTogether::TapeList();
			}
			return args.size() == 2 && !named ? "error: radio tape [<holotape's hex>|list|pause]" : RadioTogether::Tape(named.value_or(0));
		}
		if (verb == "friends" && args.size() == 2) {
			const auto output = Hex(args[1]);
			return output ? RadioTogether::SetFriendSound(*output) : "error: radio friends <sound output's hex>";
		}
		if (verb == "stations" && args.size() == 1) {
			RadioStations::Measure();
			return RadioStations::Describe();
		}
		if (verb == "hold" && (args.size() == 1 || named)) {
			return Hold(named);
		}
		if (verb == "release" && named) {
			return Release(*named);
		}
		if (verb == "line" && (args.size() == 5 || args.size() == 6)) {
			const auto info = Hex(args[1]);
			const auto response = Number(args[2]);
			const auto voice = Hex(args[3]);
			const auto from = Number(args[4]);
			const auto where = args.size() == 6 ? Hex(args[5]) : std::nullopt;
			if (info && voice && response && *response >= 1.0f && *response <= 255.0f && from && *from >= 0.0f && *from <= LONGEST_LEFT && (args.size() == 5 || where)) {
				return PlayLine(*info, static_cast<std::uint8_t>(*response), *voice, *from, where);
			}
		}
		if (verb == "play" && (args.size() == 3 || (args.size() == 4 && station))) {
			const auto id = Hex(args[1]);
			const auto sound = id ? RE::TESForm::GetFormByID<RE::BGSSoundDescriptorForm>(*id) : nullptr;
			const auto left = Number(args[2]);
			if (!sound) {
				return "error: no such sound";
			}
			if (!left || *left < 0.0f || *left > LONGEST_LEFT) {
				return "error: the seconds left are 0 (from the start) to 1800";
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
		return "error: usage: radio [all] | on | off | stations | hold [stationHex] | release <stationHex> | play <soundHex> <secondsLeft> [stationHex] | line <infoHex> <response> <voiceTypeHex> <fromSeconds> [stationHex] | seek|seekall <seconds> [stationHex] | watch <seconds>|stop";
	}

	void BeforeLoad()
	{
		lineSeek.reset();
		RadioTogether::BeforeLoad();  // first: it says that we stand still
		RadioHold::BeforeLoad();
	}

	void DevFrame()
	{
		RadioStations::Frame();
		RadioHold::Frame();
		SeekLine();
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
