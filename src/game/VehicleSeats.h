#pragma once

#include "game/PlacingRules.h"
#include "game/VehicleRide.h"
#include "game/VehicleRules.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

// The passenger seats of a friend's vehicle. Its mod says in files of its own where the seats of each vehicle are
// (Data/F4SE/Plugins/B21_Vehicles/*.json, read from the player's own install). Our player sits in an invisible chair of ours that is
// moved with the vehicle as our game shows it, and we with it (PassengerSeat.cpp). Which seat, when one may get in, and the steps
// from standing beside it to sitting and back are here. No game code, so it can be tested (tests/VehicleSeatsTests.cpp).
namespace VehicleSeats
{
	using Clock = std::chrono::steady_clock;
	using VehicleRide::Vec;
	using VehicleRules::Pose;
	using namespace std::chrono_literals;

	inline constexpr float       UNITS = 69.99125f;  // the files are in metres
	inline constexpr std::size_t MOST_SEATS = 64;
	inline constexpr float       REACH = 220.0f;      // units from a seat, over the ground, one may take it from
	inline constexpr float       REACH_UP = 260.0f;   // ... and above or below it
	inline constexpr float       SLOW = 200.0f;       // units a second it may go while one gets in, some 10 km/h
	inline constexpr float       TAKEN_BY = 45.0f;    // units from a seat somebody of the game's own (a companion) has it

	inline constexpr float       STANDS_OVER = 58.0f;  // hips this high over where a driver is are of one who stands (68): in first person they are told up to 47

	struct Seat
	{
		Vec           at{};           // where who sits in it stands on its ground, in the vehicle's own axes
		float         facing = 0.0f;  // radians, from the way the vehicle faces
		std::uint32_t index = 0;      // in the mod's list

		bool operator==(const Seat&) const = default;
	};

	struct Kind
	{
		std::string       plugin;  // as written there
		std::uint32_t     form = 0;
		std::vector<Seat> seats;    // the passengers' alone
		Vec               driver{};  // where the driver sits, as Seat::at
	};

	// What of JSON these files need: read whole, any depth up to a limit, wrong text gives nothing.
	class Json
	{
	public:
		enum class Type : std::uint8_t
		{
			kNone,
			kBool,
			kNumber,
			kText,
			kList,
			kMap
		};
		Type                                      type = Type::kNone;
		double                                    number = 0.0;  // kBool: 0 or 1
		std::string                               text;
		std::vector<std::pair<std::string, Json>> items;  // a list's have no name

		[[nodiscard]] const Json* Get(std::string_view a_name) const
		{
			const auto it = std::ranges::find(items, a_name, &std::pair<std::string, Json>::first);
			return type == Type::kMap && it != items.end() ? &it->second : nullptr;
		}

		[[nodiscard]] static std::optional<Json> Read(std::string_view a_text)
		{
			if (a_text.starts_with("\xEF\xBB\xBF")) {
				a_text.remove_prefix(3);
			}
			Json out;
			if (!Value(a_text, out, 0)) {
				return std::nullopt;
			}
			Space(a_text);
			return a_text.empty() ? std::optional{ std::move(out) } : std::nullopt;
		}

	private:
		static constexpr int DEEPEST = 32;

		static void Space(std::string_view& a_text)
		{
			while (!a_text.empty()) {
				if (const auto c = a_text.front(); c == ' ' || c == '\t' || c == '\n' || c == '\r') {
					a_text.remove_prefix(1);
				} else if (a_text.starts_with("//")) {
					a_text.remove_prefix((std::min)(a_text.find('\n'), a_text.size()));
				} else {
					return;
				}
			}
		}

		static bool Take(std::string_view& a_text, std::string_view a_what)
		{
			Space(a_text);
			if (!a_text.starts_with(a_what)) {
				return false;
			}
			a_text.remove_prefix(a_what.size());
			return true;
		}

		static bool Text(std::string_view& a_text, std::string& a_out)
		{
			if (!Take(a_text, "\"")) {
				return false;
			}
			while (!a_text.empty()) {
				const auto c = a_text.front();
				a_text.remove_prefix(1);
				if (c == '"') {
					return true;
				}
				if (c == '\\') {  // (no name or key read here has one: kept as it is)
					if (a_text.empty()) {
						return false;
					}
					a_out += a_text.front();
					a_text.remove_prefix(1);
					continue;
				}
				a_out += c;
			}
			return false;
		}

		static bool Value(std::string_view& a_text, Json& a_out, int a_deep)
		{
			if (a_deep > DEEPEST) {
				return false;
			}
			Space(a_text);
			if (a_text.empty()) {
				return false;
			}
			if (a_text.front() == '"') {
				a_out.type = Type::kText;
				return Text(a_text, a_out.text);
			}
			if (const bool map = a_text.front() == '{'; map || a_text.front() == '[') {
				const std::string_view end = map ? "}" : "]";
				a_out.type = map ? Type::kMap : Type::kList;
				a_text.remove_prefix(1);
				while (!Take(a_text, end)) {
					if (!a_out.items.empty() && !Take(a_text, ",")) {
						return false;
					}
					if (!a_out.items.empty() && Take(a_text, end)) {
						return true;  // a comma after the last
					}
					auto& [name, value] = a_out.items.emplace_back();
					if ((map && (!Text(a_text, name) || !Take(a_text, ":"))) || !Value(a_text, value, a_deep + 1)) {
						return false;
					}
				}
				return true;
			}
			for (const auto& [word, type, number] : { std::tuple{ std::string_view{ "true" }, Type::kBool, 1.0 }, std::tuple{ std::string_view{ "false" }, Type::kBool, 0.0 }, std::tuple{ std::string_view{ "null" }, Type::kNone, 0.0 } }) {
				if (Take(a_text, word)) {
					a_out.type = type;
					a_out.number = number;
					return true;
				}
			}
			a_out.type = Type::kNumber;
			const auto [end, error] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), a_out.number);
			if (error != std::errc{}) {
				return false;
			}
			a_text.remove_prefix(static_cast<std::size_t>(end - a_text.data()));
			return true;
		}
	};

	// The passengers' seats of one vehicle's list, and where its driver sits. The driver's is the one marked so, or the first. Left out:
	// places where one stands.
	[[nodiscard]] inline std::vector<Seat> SeatsOf(const Json& a_list, Vec& a_driver)
	{
		std::vector<Seat> out;
		if (a_list.type != Json::Type::kList || a_list.items.size() > MOST_SEATS) {
			return out;
		}
		const auto number = [](const Json* a_value) { return a_value && a_value->type == Json::Type::kNumber ? static_cast<float>(a_value->number) : 0.0f; };
		const auto placeOf = [&](const Json& a_offset) {
			Vec at{};
			for (std::size_t axis = 0; axis < 3; ++axis) {
				at[axis] = number(&a_offset.items[axis].second) * UNITS;
			}
			return at;
		};
		const auto yes = [](const Json* a_value) { return a_value && (a_value->type == Json::Type::kBool || a_value->type == Json::Type::kNumber) && a_value->number != 0.0; };
		const auto marked = [](const Json& a_seat) {
			const auto marker = a_seat.Get("marker");
			return marker && marker->text == "DriverSeat";
		};
		const auto driver = std::ranges::find_if(a_list.items, [&](const auto& a_item) { return marked(a_item.second); });
		const auto driverAt = driver != a_list.items.end() ? static_cast<std::size_t>(driver - a_list.items.begin()) : 0;
		for (std::size_t i = 0; i < a_list.items.size(); ++i) {
			const auto& seat = a_list.items[i].second;
			const auto  offset = seat.Get("offset");
			if (!offset || offset->items.size() != 3) {
				continue;
			}
			if (i == driverAt) {
				a_driver = placeOf(*offset);
				continue;
			}
			if (yes(seat.Get("stand"))) {
				continue;
			}
			Seat one{ .at = placeOf(*offset), .index = static_cast<std::uint32_t>(i) };
			one.facing = (number(seat.Get("facing_deg")) + (yes(seat.Get("faces_back")) ? 180.0f : 0.0f)) * std::numbers::pi_v<float> / 180.0f;
			if (Protocol::VehicleRide{ .driver = 1, .at = one.at }.Valid() && std::isfinite(one.facing)) {
				out.push_back(one);
			}
		}
		return out;
	}

	// The vehicles of one file, with the seats they have for passengers. Its name for one is "plugin|form in hex".
	[[nodiscard]] inline std::vector<Kind> Read(std::string_view a_text)
	{
		std::vector<Kind> out;
		const auto        file = Json::Read(a_text);
		const auto        list = file ? file->Get("vehicles") : nullptr;
		if (!list || list->type != Json::Type::kMap) {
			return out;
		}
		for (const auto& [name, vehicle] : list->items) {
			const auto bar = name.find('|');
			const auto seats = vehicle.Get("seats");
			if (bar == std::string::npos || bar == 0 || !seats) {
				continue;
			}
			Kind       kind{ .plugin = name.substr(0, bar) };
			const auto form = std::string_view{ name }.substr(bar + 1);
			const auto [end, error] = std::from_chars(form.data(), form.data() + form.size(), kind.form, 16);
			kind.seats = SeatsOf(*seats, kind.driver);
			if (error == std::errc{} && end == form.data() + form.size() && !form.empty() && kind.form <= 0xFFFFFF && !kind.seats.empty()) {
				out.push_back(std::move(kind));
			}
		}
		return out;
	}

	// The seat nearest to a_from that one may take from there, none when there is none. a_taken: where those who sit in the vehicle are.
	[[nodiscard]] inline const Seat* Nearest(std::span<const Seat> a_seats, const Pose& a_vehicle, const Vec& a_from, std::span<const Vec> a_taken)
	{
		const Seat* best = nullptr;
		float       bestAway = REACH;
		for (const auto& seat : a_seats) {
			const auto  at = VehicleRide::At(a_vehicle, seat.at);
			const float away = std::hypot(at[0] - a_from[0], at[1] - a_from[1]);
			if (!(away <= bestAway) || !(std::fabs(at[2] - a_from[2]) <= REACH_UP) ||
				std::ranges::any_of(a_taken, [&](const Vec& a_other) { return VehicleRide::Apart(a_other, at) < TAKEN_BY; })) {
				continue;
			}
			best = &seat;
			bestAway = away;
		}
		return best;
	}

	// Where the driver's hips are over their seat, in their own axes (one sits upright on a slope too). a_vehicle: the vehicle from where they are (Protocol::VehiclePose);
	// a_hips: as their game told them, from there too; a_seat: their seat (Kind::driver). A passenger's belong in the same place over theirs:
	// the two seats of a car are alike, and the mod's offset alone says nothing of the pose one sits there in.
	[[nodiscard]] inline Vec HipsOver(const Pose& a_vehicle, const Vec& a_hips, const Vec& a_seat)
	{
		const auto feet = VehicleRules::FeetIn(a_vehicle);
		return { feet[0] - a_seat[0] + a_hips[0], feet[1] - a_seat[1] + a_hips[1], feet[2] - a_seat[2] + a_hips[2] };
	}

	// The other way round: a driver's hips from where they are, by where they are over their seat.
	[[nodiscard]] inline Vec HipsFrom(const Pose& a_vehicle, const Vec& a_over, const Vec& a_seat)
	{
		const auto feet = VehicleRules::FeetIn(a_vehicle);
		return { a_over[0] + a_seat[0] - feet[0], a_over[1] + a_seat[1] - feet[1], a_over[2] + a_seat[2] - feet[2] };
	}

	// Which way who sits there faces, in the world: radians, clockwise from north as the game's headings are.
	[[nodiscard]] inline float HeadingIn(const Pose& a_vehicle, float a_facing)
	{
		const auto ahead = VehicleRide::Turned(a_vehicle, { std::sin(a_facing), std::cos(a_facing), 0.0f });
		return std::atan2(ahead[0], ahead[1]);
	}

	// Where to get out, the first that is free: at the seat's own side of the vehicle, the other side, behind it, before it. In its axes.
	[[nodiscard]] inline std::array<Vec, 4> WaysOut(const VehicleRules::Box& a_box, const Vec& a_seat)
	{
		constexpr float BY = 45.0f;  // clear of its side
		const float     right = a_box.high[0] + BY;
		const float     left = a_box.low[0] - BY;
		const bool      rightFirst = a_seat[0] > 0.0f;
		const float     low = a_box.low[2];
		return { Vec{ rightFirst ? right : left, a_seat[1], low }, Vec{ rightFirst ? left : right, a_seat[1], low }, Vec{ 0.0f, a_box.low[1] - BY, low }, Vec{ 0.0f, a_box.high[1] + BY, low } };
	}

	// Our player's ride in a seat, step by step. Each frame says what to do.
	class Ride
	{
	public:
		static constexpr auto SITS_WITHIN = 5s;  // from being sent to the chair
		static constexpr auto UP_WITHIN = 4s;    // from being sent off it
		static constexpr auto GONE_FOR = 1500ms;  // the vehicle not shown: between two cells it is back at once

		enum class Phase : std::uint8_t
		{
			kNone,
			kSitting,  // the chair is there, they are on the way into it
			kRiding,
			kGettingUp
		};

		struct Facts
		{
			bool there = false;   // the vehicle is shown here
			bool able = true;     // nothing else has our player (a load, going down), and the chair is there
			bool inChair = false;  // they sit in our chair
			bool inAny = false;    // they sit, or are on the way into or out of some furniture
			bool pressed = false;  // the use button, now
			bool may = true;       // it may be used now (no menu is open)
		};

		enum class Do : std::uint8_t
		{
			kNothing,
			kHold,   // the chair goes where the seat is, they are kept on it
			kRise,   // sent off the chair, which still goes with the vehicle
			kLeave,  // off it: put beside the vehicle, the chair goes
			kDrop    // the chair goes at once, they stay where they are
		};

		void Begin(Clock::time_point a_now)
		{
			phase = Phase::kSitting;
			since = thereAt = a_now;
		}

		[[nodiscard]] Do Frame(const Facts& a_facts, Clock::time_point a_now)
		{
			if (a_facts.there) {
				thereAt = a_now;
			}
			const bool there = a_facts.able && (a_facts.there || a_now - thereAt <= GONE_FOR);
			switch (phase) {
			case Phase::kSitting:
				if (!there || a_now - since > SITS_WITHIN) {
					return End(a_facts.inAny ? Do::kLeave : Do::kDrop);
				}
				if (a_facts.inChair) {
					phase = Phase::kRiding;
					since = a_now;
				}
				return Do::kHold;
			case Phase::kRiding:
				if (!there) {
					return End(Do::kLeave);
				}
				if (!a_facts.inChair) {
					return End(Do::kLeave);  // the engine, a script or a hit had them up
				}
				if (a_facts.pressed && a_facts.may) {
					phase = Phase::kGettingUp;
					since = a_now;
					return Do::kRise;
				}
				return Do::kHold;
			case Phase::kGettingUp:
				return !there || !a_facts.inAny || a_now - since > UP_WITHIN ? End(Do::kLeave) : Do::kHold;
			case Phase::kNone:
				break;
			}
			return Do::kNothing;
		}

		[[nodiscard]] Phase Now() const { return phase; }
		[[nodiscard]] bool  Busy() const { return phase != Phase::kNone; }
		void                Forget() { phase = Phase::kNone; }

	private:
		Do End(Do a_do)
		{
			phase = Phase::kNone;
			return a_do;
		}

		Phase             phase = Phase::kNone;
		Clock::time_point since{};
		Clock::time_point thereAt{};
	};
}
