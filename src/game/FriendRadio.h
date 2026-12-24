#pragma once

#include "Protocol.h"
#include "RadioRules.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

// The radio on a friend's Pip-Boy, heard from their stand-in: which stand-ins are radios of our world now and on which frequency.
// Free of the game, so it is tested.
//
// The game makes any reference a radio (a receiver) and does the rest: the sound comes from where it stands, fades with distance and
// joins what the station plays partway in. But it takes a receiver away by itself only from a reference made to be a radio, so
// every one of ours is taken away here.
//
// The game under it is an Engine:
//   void Add(handle, frequency, volume)   the stand-in is a radio on that frequency, or is moved to it
//   void Remove(handle)                   ... and no longer
namespace FriendRadio
{
	using RadioRules::Clock;
	using namespace std::chrono_literals;

	constexpr std::size_t MOST = 3;           // as many friends' radios play at once, the nearest
	constexpr float       REACH = 2500.0f;    // none is made further off than this (its sound ends well before)
	constexpr float       KEEPS = 300.0f;     // one that plays counts as this much nearer, so two don't take turns
	constexpr auto        DIALS = 500ms;      // a frequency is told once the dial has rested on it for this long

	struct StandIn
	{
		std::uint32_t player = 0;
		std::uint32_t handle = 0;  // of a stand-in that is drawn
		float         distance = 0.0f;
	};

	class Radios
	{
	public:
		void OnWord(std::uint32_t a_player, bool a_on, float a_frequency)
		{
			if (a_on && a_frequency > 0.0f) {
				tuned.insert_or_assign(a_player, a_frequency);
			} else {
				tuned.erase(a_player);
			}
		}

		// a_heard: the frequencies our own Pip-Boy and the radios near us play. A friend's on one of those would only double it.
		// a_volume: how loud friends' radios are for our player, 0 to 1 (0: none is made).
		template <class Engine>
		void Frame(Engine& a_engine, const std::vector<StandIn>& a_standIns, const std::vector<float>& a_heard, float a_volume)
		{
			if (a_volume != volume) {
				Clear(a_engine);  // each is made again with it
				volume = a_volume;
			}
			std::vector<StandIn> wanted;
			for (auto one : a_standIns) {
				const auto at = tuned.find(one.player);
				if (!(volume > 0.0f) || one.handle == 0 || at == tuned.end() || std::ranges::contains(a_heard, at->second)) {
					continue;
				}
				if (const auto has = receivers.find(one.player); has != receivers.end() && has->second.handle == one.handle) {
					one.distance -= KEEPS;
				}
				if (one.distance <= REACH) {
					wanted.push_back(one);
				}
			}
			std::ranges::sort(wanted, {}, [](const StandIn& a_one) { return std::pair{ a_one.distance, a_one.player }; });
			wanted.resize(std::min(wanted.size(), MOST));
			// Away first: a new stand-in may have the handle of one that is gone.
			std::erase_if(receivers, [&](const auto& a_entry) {
				const bool stays = std::ranges::any_of(wanted, [&](const StandIn& a_one) { return a_one.player == a_entry.first && a_one.handle == a_entry.second.handle; });
				if (!stays) {
					a_engine.Remove(a_entry.second.handle);
				}
				return !stays;
			});
			for (const auto& one : wanted) {
				const Receiver now{ one.handle, tuned.at(one.player) };
				if (const auto [at, made] = receivers.try_emplace(one.player, now); made || at->second.frequency != now.frequency) {
					at->second = now;
					a_engine.Add(now.handle, now.frequency, volume);
				}
			}
		}

		// Every radio of ours goes (a load comes, the session is over). What friends are tuned to stays known until Forget.
		template <class Engine>
		void Clear(Engine& a_engine)
		{
			for (const auto& [player, receiver] : receivers) {
				a_engine.Remove(receiver.handle);
			}
			receivers.clear();
		}

		// A stand-in is about to be deleted: its radio goes while it is still there. The game finds a radio by its reference, and
		// one whose reference is gone would sound on from nowhere until a load.
		template <class Engine>
		void BeforeDelete(Engine& a_engine, std::uint32_t a_handle)
		{
			std::erase_if(receivers, [&](const auto& a_entry) {
				if (a_handle == 0 || a_entry.second.handle != a_handle) {
					return false;
				}
				a_engine.Remove(a_handle);
				return true;
			});
		}

		void Forget() { tuned.clear(); }

		// Whether a receiver of the game's is one of ours: nobody's who listens here.
		[[nodiscard]] bool IsOurs(std::uint32_t a_handle) const
		{
			return std::ranges::any_of(receivers, [&](const auto& a_entry) { return a_entry.second.handle == a_handle; });
		}

		[[nodiscard]] std::size_t Tuned() const { return tuned.size(); }
		[[nodiscard]] std::size_t Playing() const { return receivers.size(); }

	private:
		struct Receiver
		{
			std::uint32_t handle = 0;
			float         frequency = 0.0f;
		};

		std::map<std::uint32_t, float>    tuned;      // by the player: on, and there
		std::map<std::uint32_t, Receiver> receivers;  // by the player: their stand-in is a radio now
		float                             volume = 0.0f;
	};

	// What we tell of our own Pip-Boy's radio: off at once, a frequency once the dial rests.
	class Own
	{
	public:
		std::optional<Protocol::RadioState> Say(bool a_on, float a_frequency, Clock::time_point a_now)
		{
			const float now = a_on && a_frequency > 0.0f && a_frequency <= Protocol::MAX_RADIO_FREQUENCY ? a_frequency : 0.0f;
			if (now != dial) {
				dial = now;
				since = a_now;
			}
			if (now == told || (now != 0.0f && a_now - since < DIALS)) {
				return std::nullopt;
			}
			told = now;
			return Protocol::RadioState{ .kind = Protocol::RadioState::kPipBoy, .flags = static_cast<std::uint8_t>(now != 0.0f ? Protocol::RadioState::kOn : 0), .frequency = now };
		}

	private:
		float             told = 0.0f;  // 0: off, as the others take it until we say
		float             dial = 0.0f;
		Clock::time_point since{};
	};
}
