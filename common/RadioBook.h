#pragma once

#include "Protocol.h"
#include "RadioRules.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

// The server's table of the radio stations somebody listens to: who leads each, and what the leader's game plays on it (kReportRadio
// in, kRadio out; RadioRules::Lead decides). It is of the players here now, not of the session: nothing of it is saved. Free of the
// network, so it is tested.
namespace RadioBook
{
	using Clock = RadioRules::Clock;
	using Protocol::RadioState;

	// Somebody has to hear how a station stands now (Book::For): everyone, all but one, or one alone.
	struct Word
	{
		std::uint32_t station = 0;
		std::uint32_t except = 0;
		std::uint32_t only = 0;

		bool operator==(const Word&) const = default;
	};

	class Book
	{
	public:
		// A player's game says how a station is there. False: they listen to too many, and this one is not taken.
		bool Report(std::uint32_t a_player, bool a_host, const RadioState& a_report, Clock::time_point a_now, std::vector<Word>& a_words)
		{
			auto at = stations.find(a_report.source);
			if ((a_report.flags & RadioState::kOn) == 0) {
				if (at != stations.end()) {
					at->second.lead.Stopped(a_player);
					Settle(at, 0, a_words);
				}
				return true;
			}
			if (at == stations.end() || !at->second.lead.Has(a_player)) {
				const auto theirs = std::ranges::count_if(stations, [&](const auto& a_entry) { return a_entry.second.lead.Has(a_player); });
				if (static_cast<std::size_t>(theirs) >= Protocol::MAX_RADIO_STATIONS_PER_PLAYER) {
					return false;
				}
				at = stations.try_emplace(a_report.source).first;
			}
			auto&      station = at->second;
			const bool paused = (a_report.flags & RadioState::kPaused) != 0;
			station.lead.Listens(a_player, a_host, a_now);
			station.lead.Paused(a_player, paused, a_now);
			// Only the leader says what plays, under the number it was given the lead by: what it sent before it heard of a change is
			// of a lead that is over. One nobody led before is led from this very report on.
			const bool leads = station.leader == a_player && a_report.sequence == station.sequence;
			const bool first = station.leader == 0 && station.lead.Leader() == a_player;
			std::uint32_t told = 0;
			if (leads && (a_report.flags & RadioState::kYielded) != 0) {
				station.last = {};  // between two items
				station.lead.Yielded();
				if (station.lead.Leader() == a_player) {
					a_words.push_back({ .station = at->first, .only = a_player });  // nobody wishes for it any more: go on
				}
			} else if (leads || first) {
				// Paused, and said again: its place is the one it paused at, but the others have played on since.
				const bool again = paused && (station.last.flags & RadioState::kPaused) != 0 && SameItem(station.last, a_report);
				if (!again) {
					station.last = a_report;
					station.arrived = a_now;
					told = a_player;
				}
			}
			Settle(at, told, a_words);
			return true;
		}

		// A player left the session.
		void Left(std::uint32_t a_player, std::vector<Word>& a_words)
		{
			for (auto at = stations.begin(); at != stations.end();) {
				at->second.lead.Stopped(a_player);
				at = Settle(at, 0, a_words);
			}
		}

		// Time went by: a leader paused past the end of its item leads no more.
		void Tick(Clock::time_point a_now, std::vector<Word>& a_words)
		{
			for (auto at = stations.begin(); at != stations.end();) {
				const auto& last = at->second.last;
				at->second.lead.Tick(a_now, at->second.arrived + std::chrono::milliseconds(last.durationMs > last.positionMs ? last.durationMs - last.positionMs : 0));
				at = Settle(at, 0, a_words);
			}
		}

		// How a station stands now, as a player is told: who leads (0: nobody) and what plays, as far as it has got since it was told.
		[[nodiscard]] RadioState For(std::uint32_t a_station, std::uint32_t a_player, Clock::time_point a_now) const
		{
			RadioState out{ .source = a_station };
			const auto at = stations.find(a_station);
			if (at == stations.end()) {
				out.sequence = sequence;
				return out;
			}
			const auto& station = at->second;
			if (station.last.sound != 0 || station.last.info != 0) {
				const bool paused = (station.last.flags & RadioState::kPaused) != 0;
				const auto since = paused ? 0 : std::max<std::int64_t>(0, std::chrono::duration_cast<std::chrono::milliseconds>(a_now - station.arrived).count());
				const auto position = station.last.positionMs + since;
				if (position < (station.last.durationMs != 0 ? station.last.durationMs : Protocol::MAX_RADIO_MS)) {
					out = station.last;
					out.positionMs = static_cast<std::uint32_t>(position);
				}
			}
			out.playerId = station.leader;
			out.sequence = station.sequence;
			out.flags = static_cast<std::uint8_t>((station.leader != 0 ? RadioState::kOn : 0) | (station.last.flags & RadioState::kPaused));
			if (station.leader != 0 && station.leader == a_player) {
				out.flags |= RadioState::kYouLead;
				out.flags |= station.asked ? RadioState::kPleaseYield : 0;
			}
			return out;
		}

		// Every station somebody listens to, for one who joins.
		[[nodiscard]] std::vector<std::uint32_t> All() const
		{
			std::vector<std::uint32_t> out;
			for (const auto& [id, station] : stations) {
				out.push_back(id);
			}
			return out;
		}

	private:
		struct Station
		{
			RadioRules::Lead  lead;
			std::uint32_t     leader = 0;    // as everyone was told
			std::uint16_t     sequence = 0;  // of that lead
			bool              asked = false;  // the leader was asked to yield
			RadioState        last;           // the leader's last word of what plays
			Clock::time_point arrived{};
		};

		using Stations = std::map<std::uint32_t, Station>;

		static bool SameItem(const RadioState& a_one, const RadioState& a_other)
		{
			return a_one.item == a_other.item && a_one.sound == a_other.sound && a_one.info == a_other.info && a_one.response == a_other.response;
		}

		// Who has to hear what changed. a_told: the leader whose new word of what plays goes to the others (0: none). The next station.
		Stations::iterator Settle(Stations::iterator a_at, std::uint32_t a_told, std::vector<Word>& a_words)
		{
			auto&      station = a_at->second;
			const auto leader = station.lead.Leader().value_or(0);
			const bool asked = station.lead.Wished();
			if (leader != station.leader) {
				// What played plays on in the others' games to its end, whoever leads now.
				if (a_told == 0 || a_told != leader) {
					station.last.flags &= static_cast<std::uint8_t>(~RadioState::kPaused);
				}
				station.leader = leader;
				station.sequence = Next();
				a_words.push_back({ .station = a_at->first });
			} else {
				if (a_told != 0) {
					a_words.push_back({ .station = a_at->first, .except = a_told });
				}
				if (asked != station.asked) {
					a_words.push_back({ .station = a_at->first, .only = leader });
				}
			}
			station.asked = asked;
			return station.lead.Empty() ? stations.erase(a_at) : std::next(a_at);
		}

		// One count for all stations, so a lead of a station given up and taken again has a number of its own. Never 0.
		std::uint16_t Next()
		{
			sequence = sequence == UINT16_MAX ? 1 : static_cast<std::uint16_t>(sequence + 1);
			return sequence;
		}

		Stations      stations;
		std::uint16_t sequence = 0;
	};

	// The radio on each player's Pip-Boy, for the friends who stand near them (RadioState::kPipBoy): on, and its frequency.
	class PipBoys
	{
	public:
		// What the others are to hear of a report; nothing when they know it.
		std::optional<RadioState> Report(std::uint32_t a_player, const RadioState& a_report)
		{
			const bool on = (a_report.flags & RadioState::kOn) != 0 && a_report.frequency > 0.0f;
			const auto at = tuned.find(a_player);
			if (on ? at != tuned.end() && at->second == a_report.frequency : at == tuned.end()) {
				return std::nullopt;
			}
			if (on) {
				tuned.insert_or_assign(a_player, a_report.frequency);
			} else {
				tuned.erase(at);
			}
			return Of(a_player);
		}

		std::optional<RadioState> Left(std::uint32_t a_player) { return Report(a_player, {}); }

		// Every radio that is on, for one who joins.
		[[nodiscard]] std::vector<RadioState> All() const
		{
			std::vector<RadioState> out;
			for (const auto& [player, frequency] : tuned) {
				out.push_back(Of(player));
			}
			return out;
		}

	private:
		[[nodiscard]] RadioState Of(std::uint32_t a_player) const
		{
			const auto at = tuned.find(a_player);
			return { .playerId = a_player, .kind = RadioState::kPipBoy, .flags = static_cast<std::uint8_t>(at != tuned.end() ? RadioState::kOn : 0), .frequency = at != tuned.end() ? at->second : 0.0f };
		}

		std::map<std::uint32_t, float> tuned;  // by the player, the frequency; none: off
	};

	// The holotape each player plays, for the friends who stand near them (RadioState::kTape): the recording of it that sounds, as told.
	class Tapes
	{
	public:
		// What the others are to hear of a report; nothing when none played and none does.
		std::optional<RadioState> Report(std::uint32_t a_player, const RadioState& a_report, Clock::time_point a_now)
		{
			auto told = a_report;
			told.playerId = a_player;
			if ((a_report.flags & RadioState::kOn) == 0 || (a_report.sound == 0 && a_report.info == 0)) {
				if (tapes.erase(a_player) == 0) {
					return std::nullopt;
				}
				told = { .playerId = a_player, .kind = RadioState::kTape };
				return told;
			}
			tapes.insert_or_assign(a_player, Tape{ told, a_now });
			return told;
		}

		std::optional<RadioState> Left(std::uint32_t a_player) { return Report(a_player, {}, {}); }

		// Every recording that sounds, where it is by now, for one who joins.
		[[nodiscard]] std::vector<RadioState> All(Clock::time_point a_now) const
		{
			std::vector<RadioState> out;
			for (const auto& [player, tape] : tapes) {
				auto       now = tape.told;
				const auto place = now.positionMs + std::chrono::duration_cast<std::chrono::milliseconds>(a_now - tape.at).count();
				const auto end = static_cast<std::int64_t>(now.durationMs != 0 ? now.durationMs : Protocol::MAX_RADIO_MS);
				if (place < end) {  // else the next is told as it begins
					now.positionMs = static_cast<std::uint32_t>(place);
					out.push_back(now);
				}
			}
			return out;
		}

	private:
		struct Tape
		{
			RadioState        told;
			Clock::time_point at{};
		};

		std::map<std::uint32_t, Tape> tapes;  // by the player; none: no tape plays
	};
}
