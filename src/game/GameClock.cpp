#include "game/GameClock.h"

#include "game/FrameClock.h"

#include <format>
#include <mutex>

namespace GameClock
{
	namespace
	{
		// Stepped on the main thread, read from any (a hit event's stamp comes on whatever thread the engine sends it).
		std::mutex    lock;
		Timeline      timeline;
		std::uint64_t steps = 0;
	}

	void Frame()
	{
		// The timer as FrameClock reads it: its mark is the field at +18 (FrameClock.cpp). A read by name is not the same
		// field in every CommonLibF4: the Dear-Modding one puts its lastTime at +20 on 1.11.240.
		const auto timer = FrameClock::Read();
		if (!timer.read) {
			return;
		}
		const auto wall = Clock::now();
		std::scoped_lock l{ lock };
		const auto before = timeline.mark;
		timeline.Step(wall, timer.lastTime, timer.delta, timer.realDelta);
		if (timeline.mark != before) {
			++steps;
		}
	}

	Clock::time_point Now()
	{
		const auto wall = Clock::now();
		std::scoped_lock l{ lock };
		return timeline.Now(wall);
	}

	float RateNow()
	{
		std::scoped_lock l{ lock };
		return timeline.started ? timeline.rate : 1.0f;
	}

	std::string Describe()
	{
		const auto wall = Clock::now();
		std::scoped_lock l{ lock };
		const auto behind = timeline.started ? std::chrono::duration<float>(wall - timeline.Now(wall)).count() : 0.0f;
		return std::format("gameClock: rate={:.2f} behind={:.1f}s steps={}", timeline.started ? timeline.rate : 1.0f, behind, steps);
	}
}
