#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// The game's radio as it lies in memory (1.11.240), which CommonLibF4 doesn't have, and the calls into it. Read in the game's
// code: a transmitter is made by +BDCAE0 (ID 2227696), a sound by +BE2190 (2227743). A station is a transmitter (a placed
// reference) and plays one sound per scene; every radio that hears it, the Pip-Boy's among them, is a receiver with its own
// copy of that sound. All on the main thread.
namespace RadioLayout
{
	constexpr auto RADIO_ACTION = RE::SCENE_ACTION_TYPE::kRadio;

	// Its status says running and not complete.
	inline bool IsRunning(const RE::BGSSceneAction& a_action)
	{
		const auto status = static_cast<std::uint8_t>(a_action.status.underlying());
		return (status & 1) != 0 && (status & 2) == 0;
	}

	// A receiver's copy of what a station plays.
	struct Handles
	{
		RE::BSSoundHandle voice;       // 00 a DJ's line
		RE::BSSoundHandle descriptor;  // 08 a song
	};
	static_assert(sizeof(Handles) == 0x10);

	struct Sound
	{
		RE::BSTHashMap<std::uint32_t, Handles> receivers;     // 00 by the receiver's handle; empty: nothing plays, whatever the rest says
		std::uint32_t                          master;        // 30 a receiver's handle; it can have left the map
		std::uint32_t                          descriptorID;  // 34
		float                                  remaining;     // 38
		bool                                   starting;      // 3C asked for and not yet seen playing: no position yet
	};
	static_assert(sizeof(Sound) == 0x40);
	static_assert(offsetof(Sound, master) == 0x30);
	static_assert(offsetof(Sound, starting) == 0x3C);

	struct Transmitter
	{
		RE::BSTHashMap<std::uint32_t, Sound*> sounds;      // 00 by the scene's form ID
		std::uint32_t                         ref;         // 30
		std::uint32_t                         source;      // 34 the transmitter it repeats
		float                                 frequency;   // 38
		std::int16_t                          holders;     // 3C
		bool                                  discovered;  // 3E
	};
	static_assert(sizeof(Transmitter) == 0x40);
	static_assert(offsetof(Transmitter, frequency) == 0x38);

	using Transmitters = RE::BSTHashMap<std::uint32_t, Transmitter*>;  // by the reference's handle
	static_assert(sizeof(Transmitters) == 0x30);

	inline Transmitters* AllTransmitters()
	{
		static REL::Relocation<Transmitters*> map{ REL::ID(2664038) };  // +2F31458
		return map.get();
	}

	// The game takes it for writing every frame: held shortly, and never around a call that writes (PlaySound).
	inline RE::BSReadWriteLock& Lock()
	{
		static REL::Relocation<RE::BSReadWriteLock*> lock{ REL::ID(2697748) };  // +32A1408
		return *lock;
	}

	// The copies of what a scene plays on a transmitter, the one the engine goes by first: the master's, else the first there
	// is (+BE2CE0, 2227755). None while nothing plays or the sound has not begun.
	struct Copy
	{
		std::uint32_t receiver = 0;
		Handles       handles;
	};

	inline std::vector<Copy> CopiesOf(std::uint32_t a_scene, RE::TESObjectREFR* a_transmitter)
	{
		std::vector<Copy> copies;
		const auto        handle = a_transmitter->GetHandle().get_handle();
		RE::BSAutoReadLock l{ Lock() };
		const auto&       transmitters = *AllTransmitters();
		const auto        transmitter = transmitters.find(handle);
		if (transmitter == transmitters.end() || !transmitter->second) {
			return copies;
		}
		const auto& sounds = transmitter->second->sounds;
		const auto  sound = sounds.find(a_scene);
		if (sound == sounds.end() || !sound->second || sound->second->starting) {
			return copies;
		}
		for (const auto& [receiver, handles] : sound->second->receivers) {
			const bool master = receiver == sound->second->master;
			copies.insert(master ? copies.begin() : copies.end(), Copy{ receiver, handles });
		}
		return copies;
	}

	// The line spoken on a reference, a transmitter's DJ line among them: its dialogue item (extra data 0x71; CommonLibF4 has no
	// class for it). There only while this game hears the line. Its sound handle is a copy of the first listener's and dies with
	// that one: a line's place is asked of the receivers' own (CopiesOf).
	struct SayToTopicInfo : RE::BSExtraData
	{
		std::byte         unk18[0x8];  // 18
		RE::DialogueItem* item;        // 20
		std::byte         unk28[0x8];  // 28
		RE::BSSoundHandle sound;       // 30
	};
	static_assert(static_cast<std::uint32_t>(RE::EXTRA_DATA_TYPE::kSayToTopicInfo) == 0x71);
	static_assert(offsetof(SayToTopicInfo, item) == 0x20);
	static_assert(offsetof(SayToTopicInfo, sound) == 0x30);

	inline SayToTopicInfo* SpokenOn(RE::TESObjectREFR* a_ref)
	{
		return a_ref->extraList ? static_cast<SayToTopicInfo*>(a_ref->extraList->GetByType(RE::EXTRA_DATA_TYPE::kSayToTopicInfo)) : nullptr;
	}

	inline RE::DialogueItem* LineOn(RE::TESObjectREFR* a_ref)
	{
		const auto spoken = SpokenOn(a_ref);
		return spoken ? spoken->item : nullptr;
	}

	// Which response of that item is heard, from 0. As it starts one the engine moves the item on to the next at once (+4F48A0
	// (2200742) at its end), so currentResponse is one ahead, and past the end during the last.
	inline std::optional<std::uint32_t> HeardResponse(const RE::DialogueItem& a_item)
	{
		const auto next = a_item.currentResponse;
		return next >= 1 && next <= a_item.responses.size() ? std::optional{ next - 1 } : std::nullopt;
	}

	// Starts a sound for every receiver that listens, partway in when a_left (seconds) is less than its length; what the scene
	// played there fades out. The form ID of what plays, or -1.
	inline std::uint32_t PlaySound(std::uint32_t a_scene, RE::TESObjectREFR* a_transmitter, RE::BGSSoundDescriptorForm* a_sound, float a_left)
	{
		using Fn = std::uint32_t(std::uint32_t, RE::TESObjectREFR*, RE::BGSSoundDescriptorForm*, float);
		static REL::Relocation<Fn> fn{ REL::ID(2227676) };  // +BDB190
		return fn(a_scene, a_transmitter, a_sound, a_left);
	}

	// Plays a voice file for every receiver that listens, from its start; what voice the key played there fades out. The key is a
	// scene's form ID in the engine's own calls and may be any number: two keys on one transmitter sound together. The file must be
	// there: the engine hands out a sound for a missing one too.
	inline bool PlayVoiceFile(std::uint32_t a_key, RE::TESObjectREFR* a_transmitter, const char* a_path)
	{
		using Fn = void(std::uint32_t, RE::TESObjectREFR*, RE::BSSoundHandle*, const RE::BSResource::ID*, const char*);
		static REL::Relocation<Fn> fn{ REL::ID(2227677) };  // +BDB5E0
		RE::BSSoundHandle        handle;
		const RE::BSResource::ID file{ a_path };
		fn(a_key, a_transmitter, &handle, &file, nullptr);  // the last is not used by the engine
		return handle.IsValid();
	}

	// Cuts what the key plays, without a fade.
	inline void StopSounds(std::uint32_t a_key)
	{
		static REL::Relocation<void(std::uint32_t)> fn{ REL::ID(2227678) };  // +BDB9D0
		fn(a_key);
	}

	// Stops the line a transmitter says; its end results run once, as at any interruption. The radio action notices at its next
	// update.
	inline void StopLine(RE::TESObjectREFR* a_transmitter)
	{
		static REL::Relocation<void(RE::TESObjectREFR*, bool)> fn{ REL::ID(2200888) };  // +4FF530
		fn(a_transmitter, false);
	}

	inline bool IsAnyoneListening(RE::TESObjectREFR* a_transmitter)
	{
		static REL::Relocation<bool(RE::TESObjectREFR*)> fn{ REL::ID(2227679) };  // +BDBA50
		return fn(a_transmitter);
	}

	inline void GetState(std::uint32_t a_scene, RE::TESObjectREFR* a_transmitter, bool* a_playing, bool* a_paused)
	{
		static REL::Relocation<void(std::uint32_t, RE::TESObjectREFR*, bool*, bool*)> fn{ REL::ID(2227681) };  // +BDBE30
		fn(a_scene, a_transmitter, a_playing, a_paused);
	}

	// Where a sound is, in milliseconds; 0 for a handle that plays nothing.
	inline std::uint32_t PositionMs(RE::BSSoundHandle& a_handle)
	{
		static REL::Relocation<std::uint32_t(RE::BSSoundHandle*)> fn{ REL::ID(2267069) };  // +162E500
		return fn(&a_handle);
	}

	inline void SeekMs(RE::BSSoundHandle& a_handle, std::uint32_t a_to)
	{
		static REL::Relocation<void(RE::BSSoundHandle*, std::uint32_t)> fn{ REL::ID(2267068) };  // +162E4C0
		fn(&a_handle, a_to);
	}

	// How loud a sound is, 0 to 1, on top of what its output model makes of it: a radio's own volume goes this way.
	inline void SetVolume(RE::BSSoundHandle& a_handle, float a_volume)
	{
		static REL::Relocation<bool(RE::BSSoundHandle*, float)> fn{ REL::ID(2267057) };  // +162E160
		fn(&a_handle, a_volume);
	}

	// The player's holotape: an audio tape is a scene (BGSNote::GetNoteScene) whose radio actions play on the player. A line is spoken
	// on them (SpokenOn), a sound of its own is PlayerCharacter::soundHand. A paused tape's line begins anew as it goes on.
	inline bool TapePlays(const RE::BGSScene& a_scene)
	{
		constexpr std::uint32_t ACTIVE = 1u << 0, PAUSED = 1u << 2, DONE = 1u << 20;  // as IsHolotapePlaying reads them (+D770B0, 2233206)
		return (a_scene.niFlags.flags & (ACTIVE | PAUSED | DONE)) == ACTIVE;
	}

	inline void PlayTape(RE::PlayerCharacter* a_player, RE::BGSNote* a_tape)
	{
		static REL::Relocation<void(RE::PlayerCharacter*, RE::BGSNote*)> fn{ REL::ID(2233207) };  // +D77110
		fn(a_player, a_tape);
	}

	// Pauses it, or lets a paused one go on.
	inline void PauseTape(RE::PlayerCharacter* a_player)
	{
		static REL::Relocation<bool(RE::PlayerCharacter*, RE::BGSNote*)> fn{ REL::ID(2233208) };  // +D77230
		fn(a_player, nullptr);
	}

	// A radio: the player's, one placed in the world, or any reference made one with AddReceiver.
	struct Receiver
	{
		RE::BSTHashMap<std::uint32_t, void*> signals;    // 00 by the transmitter's handle
		std::uint64_t                        sound;      // 30 its static's
		std::uint32_t                        ref;        // 38
		std::uint32_t                        pad3C;      // 3C
		RE::BGSSoundOutput*                  output;     // 40
		float                                station;    // 48 the frequency it has locked on, 0 for none
		float                                dial;       // 4C
		float                                volume;     // 50
		std::uint32_t                        unk54[2];   // 54
		bool                                 on;         // 5C
		bool                                 noStatic;   // 5D
	};
	static_assert(offsetof(Receiver, ref) == 0x38);
	static_assert(offsetof(Receiver, output) == 0x40);
	static_assert(offsetof(Receiver, station) == 0x48);
	static_assert(offsetof(Receiver, on) == 0x5C);

	// Each radio there is, under Lock. Their map lies behind the transmitters' (+2F31488) and has no ID of its own.
	template <class F>
	void ForEachReceiver(F&& a_each)
	{
		using Receivers = RE::BSTHashMap<std::uint32_t, Receiver*>;
		RE::BSAutoReadLock l{ Lock() };
		for (const auto& [handle, receiver] : *reinterpret_cast<const Receivers*>(AllTransmitters() + 1)) {
			if (receiver) {
				a_each(handle, *receiver);
			}
		}
	}

	// Whether some radio that a_counts(its handle) hears this transmitter: on, locked on its frequency, its signal audible there.
	template <class F>
	[[nodiscard]] bool IsHeardBy(RE::TESObjectREFR* a_transmitter, F&& a_counts)
	{
		static REL::Relocation<bool(const Receiver*, const Transmitter*)> hears{ REL::ID(2227744) };  // +BE2320
		const auto                                                       handle = a_transmitter->GetHandle().get_handle();
		RE::BSAutoReadLock                                               l{ Lock() };
		const auto                                                       at = AllTransmitters()->find(handle);
		bool                                                             heard = false;
		if (at != AllTransmitters()->end() && at->second) {
			ForEachReceiver([&](std::uint32_t a_receiver, const Receiver& a_radio) { heard = heard || (a_counts(a_receiver) && hears(&a_radio, at->second)); });
		}
		return heard;
	}

	// These two take the lock for writing: never inside a read. AddReceiver also changes a radio there is. It writes no extra
	// data, so nothing of it is saved, and the game doesn't take such a radio away by itself.
	inline void AddReceiver(RE::TESObjectREFR* a_ref, const RE::TESObjectACTIDefs::RadioReceiverData& a_settings)
	{
		static REL::Relocation<void(RE::TESObjectREFR*, const RE::TESObjectACTIDefs::RadioReceiverData*)> fn{ REL::ID(2227664) };  // +BDA3D0
		fn(a_ref, &a_settings);
	}

	inline void RemoveReceiver(RE::TESObjectREFR* a_ref)
	{
		static REL::Relocation<void(RE::TESObjectREFR*)> fn{ REL::ID(2227665) };  // +BDA580
		fn(a_ref);
	}

	// The reference a radio's handle stands for, none once it is gone.
	inline RE::NiPointer<RE::TESObjectREFR> ByHandle(const std::uint32_t& a_handle)
	{
		static_assert(sizeof(RE::ObjectRefHandle) == sizeof(a_handle));
		return reinterpret_cast<const RE::ObjectRefHandle&>(a_handle).get();
	}

	// The player's Pip-Boy.
	inline bool IsPlayersOn()
	{
		static REL::Relocation<bool()> fn{ REL::ID(2227674) };  // +BDB080
		return fn();
	}

	inline float PlayersFrequency()
	{
		static REL::Relocation<float()> fn{ REL::ID(2227670) };  // +BDAB70
		return fn();
	}
}
