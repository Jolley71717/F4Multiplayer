#pragma once

#include "Protocol.h"
#include "RadioRules.h"
#include "game/FriendRadio.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

// The audio holotape a friend plays, heard from their stand-in: what our own tape says to the others, and which recording of a
// friend's tape sounds here, and from where in it. Free of the game, so it is tested.
//
// Only the recording is played, never the tape's scene: some of those scenes move quests on, and they do so in the owner's game.
//
// The game under it is an Engine; it holds one sound for each player:
//   bool Start(player, handle, what, volume)   the recording at that stand-in, from its beginning; false: there is none here
//   bool IsPlaying(player)                     it sounds now (one just started takes a moment)
//   void Seek(player, ms)
//   void SetVolume(player, volume)
//   void Stop(player)                          faded out and let go
namespace FriendTape
{
	using Protocol::RadioState;
	using FriendRadio::StandIn;
	using RadioRules::Clock;
	using namespace std::chrono_literals;

	constexpr std::size_t MOST = 3;            // as many tapes sound at once
	constexpr float       REACH = 3000.0f;     // none is begun further off than this
	constexpr auto        AGAIN = 10s;         // a tape that plays on is told again, should a word have been lost
	constexpr auto        BACK = 1000u;        // ms: the same recording this much further back has begun anew (a paused line does, resumed)
	constexpr auto        AWAY = 1000u;        // ms: from here on a recording is moved to its place, nearer its start it is left
	constexpr auto        TAIL = 1s;           // a sound is ended this long after its recording should be over
	constexpr auto        UNKNOWN = 60s;       // ... or this long after it began, if nobody told its length
	constexpr float       BESIDE_OURS = 0.5f;  // of its volume, while our player's own tape plays

	inline bool SameRecording(const RadioState& a_one, const RadioState& a_other)
	{
		return a_one.source == a_other.source && a_one.sound == a_other.sound && a_one.info == a_other.info && a_one.response == a_other.response && a_one.voiceType == a_other.voiceType;
	}

	inline bool HasRecording(const RadioState& a_state) { return a_state.sound != 0 || a_state.info != 0; }

	// What we tell of the tape our player plays.
	class Own
	{
	public:
		// a_tape: the tape that plays (its scene) and the recording of it that sounds, or none between two. Nothing: no tape plays, or it
		// is paused. Each recording is told as it begins, once more when its length is known, and every AGAIN.
		std::optional<RadioState> Say(const std::optional<RadioState>& a_tape, Clock::time_point a_now)
		{
			if (!a_tape) {
				if (!told) {
					return std::nullopt;
				}
				told.reset();
				return RadioState{ .kind = RadioState::kTape, .item = item };
			}
			if (!HasRecording(*a_tape)) {
				return std::nullopt;  // between two lines: the one before has ended by itself for the others too
			}
			const bool begun = !told || !SameRecording(*told, *a_tape) || a_tape->positionMs + BACK < told->positionMs;
			const bool measured = !begun && told->durationMs == 0 && a_tape->durationMs != 0;
			if (told) {
				told->positionMs = a_tape->positionMs;  // to see it begin anew
			}
			if (!begun && !measured && a_now - saidAt < AGAIN) {
				return std::nullopt;
			}
			if (begun) {
				++item;
			}
			saidAt = a_now;
			told = *a_tape;
			told->kind = RadioState::kTape;
			told->flags = RadioState::kOn;
			told->item = item;
			return told;
		}

	private:
		std::optional<RadioState> told;  // its position is the last one seen
		std::uint8_t              item = 0;
		Clock::time_point         saidAt{};
	};

	class Tapes
	{
	public:
		void OnWord(const RadioState& a_word, Clock::time_point a_now)
		{
			if ((a_word.flags & RadioState::kOn) == 0 || !HasRecording(a_word)) {
				if (const auto at = tapes.find(a_word.playerId); at != tapes.end()) {
					at->second.over = true;  // Frame ends its sound: a word may come in a load
				}
				return;
			}
			auto& tape = tapes[a_word.playerId];
			if (tape.over || tape.word.item != a_word.item || !SameRecording(tape.word, a_word)) {
				tape.next = true;
				tape.over = false;
			}
			tape.word = a_word;
			tape.heardAt = a_now;
		}

		// a_volume: how loud friends' radios and tapes are for our player, 0 to 1 (0: none sounds). a_ownPlays: our player's own tape does.
		template <class Engine>
		void Frame(Engine& a_engine, const std::vector<StandIn>& a_standIns, float a_volume, bool a_ownPlays, Clock::time_point a_now)
		{
			const float volume = a_ownPlays ? a_volume * BESIDE_OURS : a_volume;
			std::erase_if(tapes, [&](auto& a_entry) {
				auto& [player, tape] = a_entry;
				if (tape.handle != 0 && (tape.over || tape.next || !(volume > 0.0f) || a_now >= EndOf(tape))) {
					Stop(a_engine, player, tape);
				}
				if (std::exchange(tape.next, false) || !(volume > 0.0f)) {  // (turned up again, it goes on where it is by then)
					tape.tried = false;
				}
				return tape.over;
			});
			for (auto& [player, tape] : tapes) {
				if (tape.handle == 0) {
					Begin(a_engine, player, tape, a_standIns, volume, a_now);
				} else if (tape.volume != volume) {
					tape.volume = volume;
					a_engine.SetVolume(player, volume);
				}
				if (tape.handle != 0 && !tape.placed && a_engine.IsPlaying(player)) {
					tape.placed = true;
					if (const auto place = PlaceOf(tape, a_now); place >= AWAY) {
						a_engine.Seek(player, place);
					}
				}
			}
		}

		// Every sound of ours ends (a load comes). What friends play stays known, and goes on after it where it is by then.
		template <class Engine>
		void Clear(Engine& a_engine)
		{
			for (auto& [player, tape] : tapes) {
				if (tape.handle != 0) {
					Stop(a_engine, player, tape);
					tape.tried = false;
				}
			}
		}

		// A stand-in is about to be deleted: its sound would stay where it was. The next one goes on with it.
		template <class Engine>
		void BeforeDelete(Engine& a_engine, std::uint32_t a_handle)
		{
			for (auto& [player, tape] : tapes) {
				if (a_handle != 0 && tape.handle == a_handle) {
					Stop(a_engine, player, tape);
					tape.tried = false;
				}
			}
		}

		void Forget() { tapes.clear(); }  // after Clear

		[[nodiscard]] std::optional<RadioState> WordOf(std::uint32_t a_player) const
		{
			const auto at = tapes.find(a_player);
			return at != tapes.end() ? std::optional{ at->second.word } : std::nullopt;
		}

		[[nodiscard]] std::size_t Known() const { return tapes.size(); }
		[[nodiscard]] std::size_t Playing() const
		{
			return static_cast<std::size_t>(std::ranges::count_if(tapes, [](const auto& a_entry) { return a_entry.second.handle != 0; }));
		}

	private:
		struct Tape
		{
			RadioState        word;
			Clock::time_point heardAt{};
			Clock::time_point startedAt{};
			std::uint32_t     handle = 0;     // the stand-in it sounds at; 0: it doesn't
			float             volume = 0.0f;
			bool              next = false;   // another recording than the one that sounds
			bool              tried = false;  // begun here, or not there to be played: not again
			bool              placed = false;
			bool              over = false;
		};

		// Where the recording is in its owner's game by now.
		static std::uint32_t PlaceOf(const Tape& a_tape, Clock::time_point a_now)
		{
			return a_tape.word.positionMs + static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::clamp<Clock::duration>(a_now - a_tape.heardAt, 0s, 1h)).count());
		}

		static Clock::time_point EndOf(const Tape& a_tape)
		{
			if (a_tape.word.durationMs == 0) {
				return a_tape.startedAt + UNKNOWN;
			}
			return a_tape.heardAt + std::chrono::milliseconds(a_tape.word.durationMs - std::min(a_tape.word.positionMs, a_tape.word.durationMs)) + TAIL;
		}

		template <class Engine>
		static void Stop(Engine& a_engine, std::uint32_t a_player, Tape& a_tape)
		{
			a_engine.Stop(a_player);
			a_tape.handle = 0;
		}

		template <class Engine>
		void Begin(Engine& a_engine, std::uint32_t a_player, Tape& a_tape, const std::vector<StandIn>& a_standIns, float a_volume, Clock::time_point a_now)
		{
			const auto at = std::ranges::find(a_standIns, a_player, &StandIn::player);
			if (!(a_volume > 0.0f) || a_tape.tried || at == a_standIns.end() || at->handle == 0 || at->distance > REACH || Playing() >= MOST) {
				return;
			}
			if (a_tape.word.durationMs != 0 && PlaceOf(a_tape, a_now) >= a_tape.word.durationMs) {
				return;  // over by now
			}
			a_tape.tried = true;
			if (a_engine.Start(a_player, at->handle, a_tape.word, a_volume)) {
				a_tape.handle = at->handle;
				a_tape.volume = a_volume;
				a_tape.placed = false;
				a_tape.startedAt = a_now;
			}
		}

		std::map<std::uint32_t, Tape> tapes;  // by the player
	};
}
