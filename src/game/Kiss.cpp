#include "game/Kiss.h"

#include "game/ArmPose.h"
#include "game/Eyelids.h"
#include "game/HeadReach.h"
#include "game/SaveGuard.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>
#include <vector>

namespace Kiss
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr float LONGEST_FRAME = 0.1f;  // seconds: after a stall it goes on, it doesn't jump

		// The two by form id: either may be gone by the next frame.
		using Pair = std::array<std::uint32_t, 2>;
		bool Same(const Pair& a_one, const Pair& a_other) { return a_one == a_other || (a_one[0] == a_other[1] && a_one[1] == a_other[0]); }

		// A couple whose heads we hold.
		struct Held
		{
			Pair                              who{};
			bool                              wanted = true;
			float                             hugFor = 0.0f;
			HeadReach::Ease                   ease;
			std::optional<HeadReach::Meeting> meeting;
			std::optional<Clock::time_point>  last;
			float                             shut = 0.0f;  // their eyes
		};

		HeadReach::Settings settings;
		std::vector<Held>   held;
		std::optional<Pair> first;   // the first couple in a hug now
		std::optional<bool> forced;  // the dev command's word for them
		const char*         why = "never on";

		RE::Actor* Find(std::uint32_t a_id)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_id);
			return actor && actor->Get3D(false) && !actor->IsDeleted() && !actor->IsDead(false) ? actor : nullptr;
		}

		// Everything we put on the two comes off.
		void LetGo(const Held& a_held, const char* a_why)
		{
			for (const auto id : a_held.who) {
				ArmPose::ForgetHead(id);
				if (a_held.shut > 0.0f) {
					Eyelids::Open(Find(id), a_held.shut);
				}
			}
			why = a_why;
		}

		// One frame of it. Why it is over, or none.
		const char* Step(Held& a_held)
		{
			if (!a_held.wanted && !a_held.ease.Any()) {
				return "it was let go of";
			}
			const auto one = Find(a_held.who[0]);
			const auto other = Find(a_held.who[1]);
			if (!one || !other) {
				return "one of the two is gone";
			}
			// Between the two heads as their animation has them, afresh each frame: the hug sways. Each was noted as its actor was
			// stepped, so both go by one meeting, a frame old.
			const auto here = ArmPose::HeadOf(a_held.who[0]).animated;
			const auto there = ArmPose::HeadOf(a_held.who[1]).animated;
			if (here && there) {
				if (const auto now = HeadReach::Meet(*here, *there, settings)) {
					a_held.meeting = now;  // else as it was: one head is over the other for a moment
				}
			}
			const auto  now = Clock::now();
			const float seconds = a_held.last ? std::min(std::chrono::duration<float>(now - *a_held.last).count(), LONGEST_FRAME) : 0.0f;
			a_held.last = now;
			// Until the hug has settled, and until both heads were seen, it doesn't begin.
			if (!a_held.wanted || a_held.ease.Any() || (a_held.meeting && a_held.hugFor >= HeadReach::SETTLES)) {
				a_held.ease.Step(a_held.wanted, seconds);
			}
			const float weight = a_held.ease.Weight();
			const auto  goal = [&](HeadReach::Goal HeadReach::Meeting::*a_whose) { return a_held.meeting ? std::optional{ (*a_held.meeting).*a_whose } : std::nullopt; };
			if (const auto failed = ArmPose::HoldHead(one, goal(&HeadReach::Meeting::one), settings, weight)) {
				return failed;
			}
			if (const auto failed = ArmPose::HoldHead(other, goal(&HeadReach::Meeting::other), settings, weight)) {
				return failed;
			}
			const float shut = weight * settings.eyes;
			if (shut > 0.0f) {
				Eyelids::Hold(one, shut);
				Eyelids::Hold(other, shut);
			} else if (a_held.shut > 0.0f) {
				Eyelids::Open(one, 0.0f);
				Eyelids::Open(other, 0.0f);
			}
			a_held.shut = shut;
			return nullptr;
		}

		std::string Place(const HeadReach::Vec& a_at) { return std::format("({:.1f},{:.1f},{:.1f})", a_at.x, a_at.y, a_at.z); }

		// Where a head is and looks: the heading as the game keeps it (0 along +y, a quarter turn along +x), how far up it looks and
		// how far its crown leans to its own right, all in degrees.
		std::string Look(const HeadReach::Bone& a_head)
		{
			constexpr float DEGREES = 57.29578f;
			const auto      ahead = HeadReach::AheadOf(a_head.turn);
			const auto      right = a_head.turn.row[2] * -1.0f;
			return std::format("at={} heading={:.0f} up={:.0f} tilt={:.0f} mouth={}", Place(a_head.place), std::atan2(ahead.x, ahead.y) * DEGREES, std::asin(std::clamp(ahead.z, -1.0f, 1.0f)) * DEGREES,
				std::asin(std::clamp(-right.z, -1.0f, 1.0f)) * DEGREES, Place(HeadReach::MouthOf(a_head, settings.mouth)));
		}

		std::string Apart(const HeadReach::Bone& a_one, const HeadReach::Bone& a_other)
		{
			return std::format("mouths={:.2f} heads={:.2f}", HeadReach::Length(HeadReach::MouthOf(a_one, settings.mouth) - HeadReach::MouthOf(a_other, settings.mouth)), HeadReach::Length(a_one.place - a_other.place));
		}

		std::string NumbersNow()
		{
			std::string out = "numbers:";
			for (const auto& number : HeadReach::Numbers(settings)) {
				out += std::format(" {}={:.2f}", number.name, *number.value);
			}
			return out;
		}
	}

	void Frame(std::span<const Couple> a_couples)
	{
		const auto pairOf = [](const Couple& a_couple) { return Pair{ a_couple.one->GetFormID(), a_couple.other->GetFormID() }; };
		const auto now = a_couples.empty() ? std::nullopt : std::optional{ pairOf(a_couples.front()) };
		if (!now || !first || !Same(*now, *first)) {
			forced.reset();  // the next hug begins without it
		}
		first = now;
		for (auto& one : held) {
			one.wanted = false;
		}
		for (std::size_t i = 0; i < a_couples.size(); ++i) {
			const auto& couple = a_couples[i];
			const auto  who = pairOf(couple);
			const bool  wanted = i == 0 ? forced.value_or(couple.kiss) : couple.kiss;
			if (const auto it = std::ranges::find_if(held, [&](const Held& a_held) { return Same(a_held.who, who); }); it != held.end()) {
				it->wanted = wanted;
				it->hugFor = couple.hugFor;
				continue;
			}
			// One whose head is still on its way back from another waits for it.
			const bool busy = std::ranges::any_of(held, [&](const Held& a_held) { return std::ranges::find_first_of(a_held.who, who) != a_held.who.end(); });
			if (wanted && !busy) {
				held.push_back({ .who = who, .hugFor = couple.hugFor });
			}
		}
		std::erase_if(held, [](Held& a_held) {
			const auto over = Step(a_held);
			if (over) {
				LetGo(a_held, over);
			}
			return over != nullptr;
		});
	}

	float Closer(std::uint32_t a_actor)
	{
		const auto it = std::ranges::find_if(held, [&](const Held& a_held) { return std::ranges::contains(a_held.who, a_actor); });
		return it != held.end() ? settings.closer * it->ease.Weight() : 0.0f;
	}

	void Clear()
	{
		for (const auto& one : held) {
			LetGo(one, "the world or the session changed");
		}
		held.clear();
		first.reset();
		forced.reset();
	}

	std::string Turn(bool a_on)
	{
		if (a_on && !first) {
			return "error: our player is in no hug (or it hasn't begun to play yet)";
		}
		forced = a_on;
		return Describe();
	}

	std::string Set(std::string_view a_name, float a_value)
	{
		std::string names;
		for (const auto& number : HeadReach::Numbers(settings)) {
			if (a_name == number.name) {
				if (!(a_value >= number.least && a_value <= number.most)) {
					return std::format("error: {} goes from {:.0f} to {:.0f}", number.name, number.least, number.most);
				}
				*number.value = a_value;
				return NumbersNow();
			}
			names += std::format(" {}", number.name);
		}
		return std::format("error: no number {}; there are{}", a_name, names);
	}

	std::string Defaults()
	{
		settings = {};
		return NumbersNow();
	}

	std::string Describe()
	{
		const auto it = first ? std::ranges::find_if(held, [](const Held& a_held) { return Same(a_held.who, *first); }) : held.begin();
		const Held* const now = it != held.end() ? &*it : nullptr;
		std::string out = std::format("kiss={} weight={:.2f} couples={}", !now ? "off" : now->wanted ? "on" : "going", now ? now->ease.Weight() : 0.0f, held.size());
		if (!now) {
			out += std::format(" last end='{}'", why);
		}
		const auto pair = now ? std::optional{ now->who } : first;
		const auto one = pair ? Find((*pair)[0]) : nullptr;
		const auto other = pair ? Find((*pair)[1]) : nullptr;
		if (!one || !other) {
			return out + " no hug; " + NumbersNow();
		}
		// As drawn: with the kiss off this is the animation's own. Then, with it on, where the animation alone would have them.
		const auto ours = ArmPose::HeadDrawn(one);
		const auto theirs = ArmPose::HeadDrawn(other);
		if (!ours || !theirs) {
			return out + " a head has no such bones; " + NumbersNow();
		}
		out += std::format("; ours {} eyes={:.2f}; theirs {} eyes={:.2f}; {}", Look(*ours), Eyelids::Drawn(one).value_or(-1.0f), Look(*theirs), Eyelids::Drawn(other).value_or(-1.0f), Apart(*ours, *theirs));
		const auto a = ArmPose::HeadOf((*pair)[0]);
		const auto b = ArmPose::HeadOf((*pair)[1]);
		if (a.animated && b.animated) {
			out += std::format("; animated ours {}; theirs {}; {}", Look(*a.animated), Look(*b.animated), Apart(*a.animated, *b.animated));
		}
		if (now) {
			if (now->meeting) {
				out += std::format("; meet at {}", Place((now->meeting->one.mouth + now->meeting->other.mouth) * 0.5f));
			}
			out += std::format("; ours {} off={:.2f} slip={:.2f} worst={:.2f} frames={}; theirs {} off={:.2f} slip={:.2f} worst={:.2f} frames={}", a.why, a.off, a.slip, a.worst, a.frames, b.why, b.off, b.slip, b.worst, b.frames);
		}
		return out + "; " + NumbersNow();
	}
}
