#include "game/RadioTogether.h"

#include "Config.h"
#include "VoicePath.h"
#include "game/Conversations.h"
#include "game/FriendRadio.h"
#include "game/RadioHold.h"
#include "game/RadioLayout.h"
#include "game/RadioShare.h"
#include "game/RadioStations.h"
#include "game/RemotePlayers.h"
#include "game/SaveGuard.h"
#include "game/Story.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace RadioTogether
{
	namespace
	{
		using Clock = RadioShare::Clock;
		using Protocol::RadioState;

		constexpr auto LOOK_EVERY = std::chrono::milliseconds(100);

		std::uint32_t   friendOutput = 0x002158ED;  // SOMMonoWorldRadio_Eyebot_01500: a small radio's, heard as far as an eyebot's
		constexpr float IN_HEARING = 1500.0f;  // a radio of the world this near plays its frequency for us already

		RadioShare::Share                      share;
		FriendRadio::Radios                    friends;  // the radios on friends' Pip-Boys, played by their stand-ins
		FriendRadio::Own                       ownDial;
		int                                    lost = 0;  // stand-ins gone before their radio was taken away: 0, or the rule is wrong
		std::vector<std::vector<std::uint8_t>> outgoing;
		Clock::time_point                      lookedAt{};
		bool                                   ready = false;   // the radio actions are wrapped
		bool                                   failed = false;  // ... and can't be: this game's radio stays its own
		int                                    plays = 0, lacking = 0;

		std::string Lower(std::string_view a_text)
		{
			std::string out{ a_text };
			std::ranges::transform(out, out.begin(), [](unsigned char a_c) { return static_cast<char>(std::tolower(a_c)); });
			return out;
		}

		// A voice type by its editor ID, which is its folder's name.
		std::uint32_t VoiceTypeNamed(std::string_view a_name)
		{
			static std::unordered_map<std::string, std::uint32_t> names;
			if (const auto handler = RE::TESDataHandler::GetSingleton(); names.empty() && handler) {
				for (const auto voice : handler->GetFormArray<RE::BGSVoiceType>()) {
					if (const char* name = voice ? voice->formEditorID.c_str() : nullptr; name && *name) {
						names.try_emplace(Lower(name), voice->GetFormID());
					}
				}
			}
			const auto at = names.find(Lower(a_name));
			return at != names.end() ? at->second : 0;
		}

		std::uint32_t DurationOf(RE::BSSoundHandle& a_handle)
		{
			return static_cast<std::uint32_t>((std::min<std::uint64_t>)(a_handle.GetDuration(), Protocol::MAX_RADIO_MS));
		}

		void Place(RadioState& a_state, RE::BSSoundHandle& a_handle)
		{
			a_state.durationMs = DurationOf(a_handle);
			a_state.positionMs = a_state.durationMs != 0 ? (std::min)(RadioLayout::PositionMs(a_handle), a_state.durationMs) : 0;
		}

		// What a broadcast's running action plays on a transmitter; nothing where it can't be named for the others.
		RadioState OwnOf(const RE::BGSScene& a_scene, const RE::BGSSceneActionRadio& a_action, RE::TESObjectREFR* a_transmitter)
		{
			RadioState own;
			auto       copies = RadioLayout::CopiesOf(a_scene.GetFormID(), a_transmitter);
			auto*      copy = copies.empty() ? nullptr : &copies.front();
			const auto isForm = [](std::uint32_t a_id) { return a_id != 0 && a_id != static_cast<std::uint32_t>(-1); };
			// A line may be a song by the game's data: a response with a sound of its own.
			const auto sound = !RadioStations::IsLine(a_action) ? a_action.sound : copy && copy->handles.descriptor.IsValid() ? a_action.topicSound : nullptr;
			if (sound) {
				own.sound = isForm(a_action.soundID) ? a_action.soundID : sound->GetFormID();
				if (copy && copy->handles.descriptor.IsValid()) {
					Place(own, copy->handles.descriptor);
				}
				return own;
			}
			const auto item = RadioLayout::LineOn(a_transmitter);
			const auto heard = item && item->info ? RadioLayout::HeardResponse(*item) : std::nullopt;
			const auto response = heard ? item->responses[*heard] : nullptr;
			if (!response) {
				return {};
			}
			const char* path = response->voice.c_str();
			own.voiceType = VoiceTypeNamed(VoicePath::VoiceTypeOf(path ? path : ""));
			if (const auto speaker = own.voiceType == 0 ? item->info->GetSpeaker() : nullptr) {
				const auto voice = speaker->GetObjectVoiceType();
				own.voiceType = voice ? voice->GetFormID() : 0;
			}
			own.info = item->info->GetFormID();
			own.response = Conversations::ResponseNumberOf(item->info, *heard);
			if (own.voiceType == 0 || own.response == 0) {
				return {};  // no friend could find its recording
			}
			if (copy && copy->handles.voice.IsValid()) {
				Place(own, copy->handles.voice);
			}
			return own;
		}

		// What we play there ourselves, under the transmitter's own form ID: never a scene's, so no scene's end stops it.
		std::optional<RadioShare::Sound> OursOn(RE::TESObjectREFR* a_transmitter)
		{
			for (auto& copy : RadioLayout::CopiesOf(a_transmitter->GetFormID(), a_transmitter)) {
				for (auto* handle : { &copy.handles.descriptor, &copy.handles.voice }) {
					if (handle->IsValid() && (handle->IsPlaying() || handle->IsPaused())) {
						return RadioShare::Sound{ RadioLayout::PositionMs(*handle), DurationOf(*handle) };
					}
				}
			}
			return std::nullopt;
		}

		struct Engine
		{
			static RE::TESObjectREFR* Find(std::uint32_t a_station) { return SaveGuard::LookUp<RE::TESObjectREFR>(a_station); }

			std::vector<RadioShare::Look> Looks()
			{
				std::map<std::uint32_t, RadioShare::Look> looks;
				for (const auto& transmitter : RadioStations::Broadcasters({ .quests = Config::Get().syncQuests, .radiants = Config::Get().sharedRadiants, .story = Story::Shared() })) {
					if (const auto id = transmitter->GetFormID(); RadioLayout::IsAnyoneListening(transmitter.get())) {
						// A friend's Pip-Boy that their stand-in plays makes us follow, and never one who listens.
						looks.try_emplace(id, RadioShare::Look{ .station = id, .listens = RadioLayout::IsHeardBy(transmitter.get(), [](std::uint32_t a_radio) { return !friends.IsOurs(a_radio); }), .heard = true, .ours = OursOn(transmitter.get()) });
					}
				}
				if (looks.empty()) {
					return {};
				}
				for (const auto id : RadioStations::Scenes()) {
					const auto scene = RE::TESForm::GetFormByID<RE::BGSScene>(id);
					if (!scene || (scene->niFlags.flags & 1) == 0 || !scene->parentQuest) {
						continue;
					}
					for (const auto action : scene->actions) {
						if (!RadioStations::IsRadioAction(action) || !RadioLayout::IsRunning(*action) || RadioHold::IsHeld(action)) {
							continue;
						}
						const auto transmitter = scene->parentQuest->GetAliasedRef(action->actorID).get();
						const auto look = transmitter ? looks.find(transmitter->GetFormID()) : looks.end();
						if (look == looks.end()) {
							continue;
						}
						if (!RadioStations::IsBroadcast(scene->parentQuest, action->actorID)) {
							look->second.signal = true;
						} else if (!RadioShare::Plays(look->second.own)) {
							look->second.own = OwnOf(*scene, *static_cast<const RE::BGSSceneActionRadio*>(action), transmitter.get());
						}
					}
				}
				std::vector<RadioShare::Look> out;
				out.reserve(looks.size());
				for (auto& [id, look] : looks) {
					out.push_back(look);
				}
				return out;
			}

			void Hold(std::uint32_t a_station)
			{
				const auto transmitter = Find(a_station);
				if (const auto why = transmitter ? RadioHold::Hold(transmitter) : std::string{ "it is gone" }; !why.empty()) {
					REX::WARN("RadioTogether: station {:08X} can't be held: {}", a_station, why);
				}
			}

			void Release(std::uint32_t a_station) { RadioHold::Release(a_station); }

			bool Play(std::uint32_t a_station, const RadioState& a_what)
			{
				const auto transmitter = Find(a_station);
				bool       played = false;
				if (transmitter && a_what.sound != 0) {
					const auto sound = RE::TESForm::GetFormByID<RE::BGSSoundDescriptorForm>(a_what.sound);
					// Seconds left, as the engine starts one partway in; 0: from the start.
					const auto left = a_what.positionMs != 0 && a_what.durationMs > a_what.positionMs ? static_cast<float>(a_what.durationMs - a_what.positionMs) / 1000.0f : 0.0f;
					played = sound && RadioLayout::PlaySound(a_station, transmitter, sound, left) != static_cast<std::uint32_t>(-1);
				} else if (transmitter) {
					const auto path = Conversations::VoiceFile(a_what.info, a_what.response, a_what.voiceType);
					played = !path.empty() && RadioLayout::PlayVoiceFile(a_station, transmitter, path.c_str());
				}
				(played ? plays : lacking) += 1;
				REX::INFO("RadioTogether: station {:08X}: player {}'s {} {:08X}{} from {:.1f} s{}", a_station, a_what.playerId, a_what.sound != 0 ? "song" : "line",
					a_what.sound != 0 ? a_what.sound : a_what.info, a_what.sound != 0 ? std::string{} : std::format("_{}", a_what.response), static_cast<float>(a_what.positionMs) / 1000.0f,
					played ? "" : ": this game can't play it, silent until the next");
				return played;
			}

			void Seek(std::uint32_t a_station, std::uint32_t a_ms)
			{
				const auto transmitter = Find(a_station);
				if (!transmitter) {
					return;
				}
				for (auto& copy : RadioLayout::CopiesOf(a_station, transmitter)) {
					for (auto* handle : { &copy.handles.descriptor, &copy.handles.voice }) {
						if (handle->IsValid()) {
							RadioLayout::SeekMs(*handle, a_ms);
						}
					}
				}
				REX::INFO("RadioTogether: station {:08X}: moved to {:.1f} s", a_station, static_cast<float>(a_ms) / 1000.0f);
			}

			void Stop(std::uint32_t a_station) { RadioLayout::StopSounds(a_station); }
		};

		struct FriendEngine
		{
			static void Add(std::uint32_t a_handle, float a_frequency, float a_volume)
			{
				if (const auto standIn = RadioLayout::ByHandle(a_handle)) {
					RadioLayout::AddReceiver(standIn.get(), { .outputOverride = RE::TESForm::GetFormByID<RE::BGSSoundOutput>(friendOutput), .frequency = a_frequency, .volume = a_volume, .active = true, .noStatic = true });
					REX::INFO("RadioTogether: stand-in {:08X} plays their Pip-Boy's radio, {:.1f}", standIn->GetFormID(), a_frequency);
				}
			}

			static void Remove(std::uint32_t a_handle)
			{
				if (const auto standIn = RadioLayout::ByHandle(a_handle)) {
					RadioLayout::RemoveReceiver(standIn.get());
					REX::INFO("RadioTogether: stand-in {:08X} plays no radio any more", standIn->GetFormID());
				} else {
					++lost;
					REX::WARN("RadioTogether: a stand-in was gone before its radio was taken away");
				}
			}
		};

		// Our own Pip-Boy's radio to the others, and theirs on their stand-ins.
		void PipBoys(Clock::time_point a_now)
		{
			const bool  on = RadioLayout::IsPlayersOn();
			const float frequency = RadioLayout::PlayersFrequency();
			if (const auto said = ownDial.Say(on, frequency, a_now)) {
				outgoing.push_back(Protocol::Encode(*said, Protocol::MessageType::kReportRadio));
			}
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || (friends.Tuned() == 0 && friends.Playing() == 0)) {
				return;
			}
			const auto                        here = player->GetPosition();
			std::vector<FriendRadio::StandIn> standIns;
			for (const auto& one : RemotePlayers::List()) {
				if (one.actor && one.actor->Get3D()) {
					standIns.push_back({ one.id, one.actor->GetHandle().get_handle(), here.GetDistance(one.actor->GetPosition()) });
				}
			}
			std::vector<float>                                   heard;
			std::vector<std::pair<std::uint32_t, float>> radios;
			if (on) {
				heard.push_back(frequency);
			}
			const auto ownHandle = player->GetHandle().get_handle();
			RadioLayout::ForEachReceiver([&](std::uint32_t a_handle, const RadioLayout::Receiver& a_radio) {
				if (a_radio.on && a_handle != ownHandle && !friends.IsOurs(a_handle)) {
					radios.emplace_back(a_handle, a_radio.dial);
				}
			});
			for (const auto& [handle, dial] : radios) {
				if (const auto radio = RadioLayout::ByHandle(handle); radio && radio->Get3D() && here.GetDistance(radio->GetPosition()) <= IN_HEARING) {
					heard.push_back(dial);
				}
			}
			FriendEngine engine;
			friends.Frame(engine, standIns, heard, static_cast<float>(Config::Get().friendRadioVolume) / 100.0f);
		}

		bool Starts(std::uint32_t a_station, std::uint32_t a_scene, std::uint32_t a_phase)
		{
			return share.Starts(a_station, a_scene, a_phase, Clock::now());
		}

		void Queue()
		{
			for (const auto& report : share.Take()) {
				outgoing.push_back(Protocol::Encode(report, Protocol::MessageType::kReportRadio));
			}
		}
	}

	void Frame(bool a_paused)
	{
		if (failed) {
			return;
		}
		if (!ready) {
			if (const auto why = RadioHold::Wrap(&Starts); !why.empty()) {
				failed = true;
				REX::WARN("RadioTogether: every game plays its own radio: {}", why);
				return;
			}
			ready = true;
		}
		RadioStations::Measure();
		RadioStations::Frame();
		const auto now = Clock::now();
		if (now - lookedAt < LOOK_EVERY) {
			return;
		}
		lookedAt = now;
		RadioHold::Frame();
		PipBoys(now);
		Engine engine;
		share.Frame(engine, a_paused, now);
		Queue();
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void OnWord(const Protocol::RadioState& a_word)
	{
		if (failed) {
			return;
		}
		if (a_word.kind == RadioState::kStation) {
			share.OnWord(a_word, Clock::now());
		} else if (a_word.kind == RadioState::kPipBoy) {
			friends.OnWord(a_word.playerId, (a_word.flags & RadioState::kOn) != 0, a_word.frequency);
		}
	}

	void BeforeLoad()
	{
		if (ready) {
			FriendEngine engine;
			friends.Clear(engine);  // the stand-ins are on their way out and still there
			share.BeforeLoad(Clock::now());
			Queue();
		}
	}

	void Reset()
	{
		FriendEngine radios;
		friends.Clear(radios);
		friends.Forget();
		ownDial = {};
		Engine engine;
		share.End(engine);
		outgoing.clear();
		if (std::exchange(ready, false)) {
			RadioHold::Unask();
		}
	}

	void BeforeStandInDeleted(std::uint32_t a_handle)
	{
		FriendEngine engine;
		friends.BeforeDelete(engine, a_handle);
	}

	std::string SetFriendSound(std::uint32_t a_output)
	{
		const auto output = RE::TESForm::GetFormByID<RE::BGSSoundOutput>(a_output);
		if (!output) {
			return "error: that is no sound output";
		}
		friendOutput = a_output;
		FriendEngine engine;
		friends.Clear(engine);  // made again with it at the next look
		return std::format("friends' radios: output={:08X} volume={}%", friendOutput, Config::Get().friendRadioVolume);
	}

	std::string Describe()
	{
		return std::format("shared={} plays={} lacking={} otherThread={} pipboys={} playing={} lost={} {}", failed ? "failed" : ready ? "on" : "off", plays, lacking, RadioHold::OnOtherThreads(), friends.Tuned(), friends.Playing(), lost, share.Describe(Clock::now()));
	}
}
