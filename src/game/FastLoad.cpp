#include "game/FastLoad.h"

#include "Config.h"
#include "game/FastLoadCap.h"
#include "game/MoveSync.h"
#include "game/SlowLoad.h"

#include <format>
#include <mutex>
#include <string>

namespace FastLoad
{
	namespace
	{
		using Clock = FastLoadCap::Clock;
		using FastLoadCap::Change;

		// The decision (FastLoadCap) and what it may write (FastLoadCap::Keeper), under one lock: the loading screen's
		// events come on the UI's thread, the ticks on the frame watch's.
		std::mutex          lock;
		FastLoadCap::Cap    cap;
		FastLoadCap::Keeper keeper;

		// Does what the decision says to the renderer. Its presentInterval is the sync interval the engine hands
		// Present each frame (0: no vsync): one aligned 32-bit store, which the render thread reads whenever it
		// presents, and which the loading screen's event has always set from a thread other than the render
		// thread's. a_offFor: how long vsync had been off, for the log. Under the lock.
		void Apply(Change a_change, Clock::duration a_offFor)
		{
			if (a_change == Change::kNone) {
				return;
			}
			const auto renderer = RE::BSGraphics::GetRendererData();
			if (!renderer) {
				return;
			}
			if (a_change == Change::kOff) {
				const bool ours = keeper.TurnOff(renderer->presentInterval);
				SlowLoad::VsyncOff(ours);  // for the slow screen's log line
				if (ours) {
					renderer->presentInterval = 0;
				} else if (MoveSync::Loggable(keeper.FoundOff())) {
					REX::INFO("FastLoad: vsync was already off as the loading screen opened (the game's settings or another mod): left as it is, and nothing put back after it ({} so far)",
						keeper.FoundOff());
				}
				return;
			}
			const auto before = renderer->presentInterval;
			const auto othersBefore = keeper.OthersFirst();
			if (const auto value = keeper.PutBack(before)) {
				renderer->presentInterval = *value;
				SlowLoad::VsyncBack(a_change);  // for the slow screen's log line
				// Only when we had it off ourselves: a screen that found vsync off took nothing, and says nothing here.
				if (keeper.OthersFirst() != othersBefore && MoveSync::Loggable(keeper.OthersFirst())) {
					REX::INFO("FastLoad: vsync was set to {} by something else while the loading screen had it off: put back {}, what fast loading took ({} so far)", before, *value,
						keeper.OthersFirst());
				}
			}
			if (a_change != Change::kOnClosed) {
				// The screen is still up: a long load finishes at the game's frame rate, a stuck one stops drawing at 1800 fps.
				REX::INFO("FastLoad: vsync back after {} s of the loading screen, which is still up: {}", std::chrono::duration_cast<std::chrono::seconds>(a_offFor).count(), FastLoadCap::Name(a_change));
			}
		}

		class MenuWatcher :
			public RE::BSTEventSink<RE::MenuOpenCloseEvent>
		{
		public:
			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				if (a_event.menuName != "LoadingMenu"sv) {
					return RE::BSEventNotifyControl::kContinue;
				}
				if (!RE::BSGraphics::GetRendererData()) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto now = Clock::now();
				{
					std::scoped_lock l{ lock };
					// The settings are read per loading screen, not at install: the in-game menu can turn fast loading
					// off and on, and a screen that started with vsync off still gets it back when it closes.
					if (a_event.opening) {
						const auto& config = Config::Get();
						SlowLoad::Opened(config.fastLoading);  // first: the vsync change below is this screen's
						Apply(cap.Opened(config.fastLoading, std::chrono::seconds{ config.fastLoadingSeconds }, now), {});
					} else {
						Apply(cap.Closed(), cap.OffFor(now));
					}
				}
				// A screen up for more than 10 s gets a line in the log (SlowLoad.h), once vsync is back: outside the lock.
				if (!a_event.opening) {
					SlowLoad::Closed();
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		MenuWatcher watcher;
	}

	void Install()
	{
		const auto ui = RE::UI::GetSingleton();
		if (!ui) {
			REX::WARN("FastLoad: UI not available");
			return;
		}
		ui->RegisterSink<RE::MenuOpenCloseEvent>(&watcher);
		REX::INFO("FastLoad: installed");
	}

	void Tick(bool a_stalled, bool a_loading)
	{
		const auto       now = Clock::now();
		std::scoped_lock l{ lock };
		const auto       offFor = cap.OffFor(now);  // before the tick turns it on
		Apply(cap.Tick(now, a_stalled), offFor);
		const auto renderer = RE::BSGraphics::GetRendererData();
		if (!renderer) {
			return;
		}
		if (keeper.Tick(renderer->presentInterval, a_loading || cap.Off(), now) && MoveSync::Loggable(keeper.OffAgain())) {
			REX::WARN("FastLoad: vsync was turned off again after the loading screen closed (another mod that turns it off for loading screens?): left as it is ({} so far)",
				keeper.OffAgain());
		}
		if (keeper.Uncapped()) {
			const auto& rate = renderer->actualRefreshRate;
			REX::WARN("FastLoad: vsync is off outside loading screens (the renderer's present interval is 0; the screen runs at {} Hz): the frame rate is uncapped, and above "
					  "its frame limit Fallout 4 runs fast (walking, animations, voices). The game's iPresentInterval or another mod set it; the mod leaves it as it is",
				rate.denominator ? rate.numerator / rate.denominator : 0);
		}
	}

	std::chrono::steady_clock::duration VsyncOffFor()
	{
		std::scoped_lock l{ lock };
		return cap.OffFor(Clock::now());
	}

	std::uint32_t PresentInterval()
	{
		const auto renderer = RE::BSGraphics::GetRendererData();
		return renderer ? renderer->presentInterval : 0;
	}

	std::uint32_t RefreshRate()
	{
		const auto renderer = RE::BSGraphics::GetRendererData();
		return renderer && renderer->actualRefreshRate.denominator ? renderer->actualRefreshRate.numerator / renderer->actualRefreshRate.denominator : 0;
	}

	std::string Describe()
	{
		std::scoped_lock l{ lock };
		return std::format("vsync={} refresh={}Hz fastLoadOff={} foundOff={} othersFirst={} vsyncOffAgain={}", PresentInterval(), RefreshRate(), cap.Off(), keeper.FoundOff(),
			keeper.OthersFirst(), keeper.OffAgain());
	}
}

namespace FastLoad
{
	std::string Command(std::string_view a_args)
	{
		if (a_args.empty()) {
			return Describe();
		}
		std::uint32_t value = 0;
		const auto    [end, error] = std::from_chars(a_args.data(), a_args.data() + a_args.size(), value);
		if (error != std::errc{} || end != a_args.data() + a_args.size() || value > 4) {
			return "error: usage: vsync [0-4] (sets the renderer's present interval, as another mod would; 0 = no vsync)";
		}
		const auto renderer = RE::BSGraphics::GetRendererData();
		if (!renderer) {
			return "error: no renderer yet";
		}
		std::scoped_lock l{ lock };
		const auto       was = renderer->presentInterval;
		renderer->presentInterval = value;
		REX::INFO("FastLoad: dev: vsync set to {} (was {}), as another mod would", value, was);
		return std::format("vsync set to {} (was {})", value, was);
	}
}
