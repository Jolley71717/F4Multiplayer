#include "game/Kiss.h"

#include "game/ArmPose.h"
#include "game/HeadReach.h"
#include "game/SaveGuard.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <format>
#include <optional>

namespace Kiss
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr float LONGEST_FRAME = 0.1f;  // seconds: after a stall it goes on, it doesn't jump

		// Our player and the friend's figure by form id: either may be gone by the next frame.
		using Pair = std::array<std::uint32_t, 2>;

		HeadReach::Settings                settings;
		HeadReach::Ease                    ease;
		bool                               wanted = false;
		std::optional<Pair>                hug;   // the hug our player is in
		std::optional<Pair>                held;  // whose heads we hold
		std::optional<HeadReach::Meeting>  meeting;
		std::optional<Clock::time_point>   last;
		const char*                        why = "never on";

		RE::Actor* Find(std::uint32_t a_id)
		{
			const auto actor = SaveGuard::LookUp<RE::Actor>(a_id);
			return actor && actor->Get3D(false) && !actor->IsDeleted() && !actor->IsDead(false) ? actor : nullptr;
		}

		void LetGo(const char* a_why)
		{
			if (held) {
				for (const auto id : *held) {
					ArmPose::ForgetHead(id);
				}
				why = a_why;
			}
			held.reset();
			meeting.reset();
			last.reset();
			ease.Clear();
			wanted = false;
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

	void Frame(RE::Actor* a_player, RE::Actor* a_figure, float a_hugFor)
	{
		hug = a_player && a_figure ? std::optional{ Pair{ a_player->GetFormID(), a_figure->GetFormID() } } : std::nullopt;
		if (!wanted && !ease.Any()) {
			if (held) {
				LetGo("it was let go of");
			}
			return;
		}
		if (!hug) {
			wanted = false;  // the hug ended: the heads go back softly, and the next hug begins without it
		} else if (held && *held != *hug) {
			LetGo("another hug, or another figure");
			return;
		} else if (wanted) {
			held = hug;
		}
		const auto one = held ? Find((*held)[0]) : nullptr;
		const auto other = held ? Find((*held)[1]) : nullptr;
		if (!one || !other) {
			LetGo("one of the two is gone");
			return;
		}
		// Between the two heads as their animation has them, afresh each frame: the hug sways. Each was noted as its actor was
		// stepped, so both go by one meeting, a frame old.
		const auto ours = ArmPose::HeadOf(one->GetFormID()).animated;
		const auto theirs = ArmPose::HeadOf(other->GetFormID()).animated;
		if (ours && theirs) {
			if (const auto now = HeadReach::Meet(*ours, *theirs, settings)) {
				meeting = now;  // else as it was: one head is over the other for a moment
			}
		}
		const auto  now = Clock::now();
		const float seconds = last ? std::min(std::chrono::duration<float>(now - *last).count(), LONGEST_FRAME) : 0.0f;
		last = now;
		// Until the hug has settled, and until both heads were seen, it doesn't begin.
		if (!wanted || ease.Any() || (meeting && a_hugFor >= HeadReach::SETTLES)) {
			ease.Step(wanted, seconds);
		}
		const auto goal = [&](HeadReach::Goal HeadReach::Meeting::*a_whose) { return meeting ? std::optional{ (*meeting).*a_whose } : std::nullopt; };
		const auto failed = ArmPose::HoldHead(one, goal(&HeadReach::Meeting::one), settings, ease.Weight());
		const auto theirsFailed = ArmPose::HoldHead(other, goal(&HeadReach::Meeting::other), settings, ease.Weight());
		if (failed || theirsFailed) {
			LetGo(failed ? failed : theirsFailed);
		}
	}

	float Closer() { return held ? settings.closer * ease.Weight() : 0.0f; }

	void Clear()
	{
		LetGo("the world or the session changed");
		hug.reset();
	}

	std::string Turn(bool a_on)
	{
		if (a_on && !hug) {
			return "error: our player is in no hug (or it hasn't begun to play yet)";
		}
		wanted = a_on;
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
		std::string out = std::format("kiss={} weight={:.2f}", wanted ? "on" : ease.Any() ? "going" : "off", ease.Weight());
		if (!held) {
			out += std::format(" last end='{}'", why);
		}
		const auto pair = hug ? hug : held;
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
		out += std::format("; ours {}; theirs {}; {}", Look(*ours), Look(*theirs), Apart(*ours, *theirs));
		const auto a = ArmPose::HeadOf((*pair)[0]);
		const auto b = ArmPose::HeadOf((*pair)[1]);
		if (a.animated && b.animated) {
			out += std::format("; animated ours {}; theirs {}; {}", Look(*a.animated), Look(*b.animated), Apart(*a.animated, *b.animated));
		}
		if (held) {
			if (meeting) {
				out += std::format("; meet at {}", Place((meeting->one.mouth + meeting->other.mouth) * 0.5f));
			}
			out += std::format("; ours {} off={:.2f} slip={:.2f} worst={:.2f} frames={}; theirs {} off={:.2f} slip={:.2f} worst={:.2f} frames={}", a.why, a.off, a.slip, a.worst, a.frames, b.why, b.off, b.slip, b.worst, b.frames);
		}
		return out + "; " + NumbersNow();
	}
}
