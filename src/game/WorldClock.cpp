#include "game/WorldClock.h"
#include "game/ClockMath.h"

#include "Config.h"
#include "game/LogPace.h"
#include "game/Story.h"
#include "game/WeatherFollow.h"
#include "game/WorldSync.h"

namespace WorldClock
{
	namespace
	{
		using Clock = std::chrono::steady_clock;

		constexpr auto  REPORT_INTERVAL = 5s;
		// While our clock is the session's, a change of our weather is reported at once, but no more often than this.
		constexpr auto  WEATHER_REPORT_GAP = 1s;
		// How often a follower looks at its sky (and on each report).
		constexpr auto  WEATHER_CHECK = 1s;
		constexpr auto  WEATHER_LOG = 2s;  // a weather log line at most this often (and how many went by unlogged)
		constexpr float MAX_HOUR_DRIFT = 0.25f;  // game hours (15 game minutes, ~45 real seconds)
		// A bigger jump means the host loaded a save: line the calendars up again.
		constexpr double MAX_FOLLOW_HOURS = 72.0;
		// Moving the clock forward stops just short of midnight and lets the game roll the date over.
		constexpr float BEFORE_MIDNIGHT = 23.99f;

		std::vector<std::vector<std::uint8_t>> outgoing;
		Clock::time_point                      nextReport{};
		std::optional<Protocol::WorldTime>     target;  // the host's, waiting to be applied to our clock
		// The game keeps GameDaysPassed at midnights passed + hour / 24. Ours minus the host's, once
		// lined up; each player's save has its own count.
		std::optional<double>                  dayOffset;
		std::uint32_t                          clockOwner = 0;
		float                                  advanceLeft = 0.0f;  // hours still to move forward
		bool                                   atMidnight = false;  // waiting for the game to roll over
		std::uint32_t                          hourSets = 0;
		std::uint32_t                          midnightSteps = 0;
		// The host's day count as last reported, and when: HostDays.
		constexpr auto                         HOST_DAYS_FRESH = 30s;
		std::optional<double>                  hostDays;
		Clock::time_point                      hostDaysAt{};

		// The host's last report, kept for its weather (target is taken once, for the clock), and when it came. None
		// within HOST_DAYS_FRESH: ours is the session's clock (the host's game, or a dedicated server's keeper).
		std::optional<Protocol::WorldTime> host;
		Clock::time_point                  hostAt{};
		WeatherFollow::Follower            follower;
		Clock::time_point                  nextWeatherCheck{};
		WeatherFollow::Shown               lastSent;  // our sky's, as last reported
		Clock::time_point                  lastSentAt{};
		LogPace::Pace                      sentLog, setLog;
		std::uint32_t                      snaps = 0, changes = 0, locks = 0, releases = 0;
		// Saves (WeatherFollow.h, "Saves"): our weather unforced for the save being written (BeforeSave), and the lock of ours
		// the loaded save's co-save names (LoadRecord), for AfterLoad.
		std::uint32_t                      unforcedForSave = 0;
		std::uint32_t                      loadedLock = 0;
		std::uint32_t                      saveUnforces = 0, loadReleases = 0;
		LogPace::Pace                      unknownLog;  // the host's weather is no weather form in this game

		// Sky::SetWeather(weather, override, accelerate) (1.11.240: +6BFB60). With override, the weather is forced over
		// the region's and the sky changes to it the way it changes weather itself, as soon as a change under way is over
		// (with accelerate, that one hurries); with no current weather, ForceWeather.
		void SetWeather(RE::Sky* a_sky, RE::TESWeather* a_weather, bool a_override, bool a_accelerate)
		{
			using func_t = void(RE::Sky*, RE::TESWeather*, bool, bool);
			static REL::Relocation<func_t> func{ REL::ID{ 2208859 } };
			func(a_sky, a_weather, a_override, a_accelerate);
		}

		RE::Calendar* Calendar()
		{
			const auto calendar = RE::Calendar::GetSingleton();
			return calendar && calendar->gameHour && calendar->gameDaysPassed ? calendar : nullptr;
		}

		std::uint32_t Worldspace(RE::PlayerCharacter* a_player)
		{
			const auto cell = a_player->GetParentCell();
			return cell && !cell->IsInterior() && cell->worldSpace ? cell->worldSpace->GetFormID() : 0;
		}

		bool Ready()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			// The opening keeps its own time and weather (and its clock isn't the session's).
			return player && player->GetParentCell() && Calendar() && WorldSync::InWorld() && !Story::InOpening();
		}

		bool HostFresh()
		{
			return host && Clock::now() - hostAt <= HOST_DAYS_FRESH;
		}

		// What a sky shows: its weather, and the change to it under way.
		WeatherFollow::Shown Shown(const RE::Sky* a_sky)
		{
			WeatherFollow::Shown out;
			if (!a_sky || !a_sky->currentWeather) {
				return out;
			}
			out.weather = a_sky->currentWeather->GetFormID();
			if (a_sky->lastWeather && a_sky->lastWeather != a_sky->currentWeather) {
				out.outgoing = a_sky->lastWeather->GetFormID();
				const float pct = a_sky->currentWeatherPct;
				out.transition = std::isfinite(pct) ? std::clamp(pct, 0.0f, 1.0f) : 0.0f;
			}
			return out;
		}

		std::string WeatherText(const WeatherFollow::Shown& a_shown)
		{
			if (a_shown.outgoing == 0) {
				return std::format("{:08X}", a_shown.weather);
			}
			return std::format("{:08X}<-{:08X}@{:.2f}", a_shown.weather, a_shown.outgoing, a_shown.transition);
		}

		WeatherFollow::Place Place()
		{
			if (!Config::Get().syncTime || !HostFresh()) {
				return WeatherFollow::Place::kApart;
			}
			const auto ours = Worldspace(RE::PlayerCharacter::GetSingleton());
			if (ours == 0 || host->worldspace == 0) {
				return WeatherFollow::Place::kPaused;
			}
			return ours == host->worldspace ? WeatherFollow::Place::kWith : WeatherFollow::Place::kApart;
		}

		// Our clock was moved from a_from to a_to: the weather we hold for the host keeps the time it has run (else a jump
		// of hours runs it out, and the game lets it go and picks its own).
		void KeepWeatherTime(float a_from, float a_to)
		{
			const auto sky = RE::Sky::GetSingleton();
			if (sky && follower.Asked() != 0 && sky->overrideWeather && sky->overrideWeather->GetFormID() == follower.Asked()) {
				sky->lastWeatherUpdate = WeatherFollow::WeatherTimeMoved(sky->lastWeatherUpdate, a_from, a_to);
			}
		}

		void SetHour(RE::Calendar* a_calendar, float a_hour)
		{
			const float from = a_calendar->gameHour->value;
			a_calendar->gameHour->value = a_hour;
			KeepWeatherTime(from, a_hour);
		}

		// The host's weather in our sky (WeatherFollow): looked at every second while in the world, and on each report.
		void FollowWeather()
		{
			const auto sky = RE::Sky::GetSingleton();
			if (!sky) {
				return;
			}
			const auto now = Clock::now();
			nextWeatherCheck = now + WEATHER_CHECK;
			WeatherFollow::Shown hostShown;
			if (host) {
				hostShown = { host->weather, host->outgoing, host->transition };
			}
			const auto had = Shown(sky);
			const auto forced = sky->overrideWeather ? sky->overrideWeather->GetFormID() : 0u;
			const auto action = follower.Decide(Place(), hostShown, { had, forced }, now);
			using WeatherFollow::Step;
			if (action.step == Step::kNone) {
				return;
			}
			if (action.step == Step::kHold) {
				if (!sky->lastWeather) {
					sky->lastWeatherUpdate = sky->currentGameHour;
				}
				return;
			}
			const auto log = [&](std::string_view a_what) {
				if (setLog.Due(now, WEATHER_LOG)) {
					REX::INFO("WorldClock: weather {}: the host's is {}, ours had {}{} ({} weather sets since the last line)", a_what, WeatherText(hostShown),
						WeatherText(had), forced ? std::format(" forced {:08X}", forced) : std::string{ ", none forced" }, setLog.Since());
				}
			};
			if (action.step == Step::kRelease) {
				sky->ReleaseWeatherOverride();
				++releases;
				log(std::format("let our forced {:08X} go (our game's own from here)", action.weather));
				return;
			}
			const auto weather = RE::TESForm::GetFormByID<RE::TESWeather>(action.weather);
			if (!weather) {
				if (unknownLog.Due(now, 60s)) {
					REX::WARN("WorldClock: the host's weather {:08X} is no weather in this game: ours stays {} ({} times since the last line)", action.weather, WeatherText(had), unknownLog.Since());
				}
				return;
			}
			switch (action.step) {
			case Step::kSnap:
				{
					sky->ForceWeather(weather, true);
					const auto then = action.then ? RE::TESForm::GetFormByID<RE::TESWeather>(action.then) : nullptr;
					if (then) {
						SetWeather(sky, then, true, false);
					}
					++snaps;
					log(then ? std::format("set {:08X} at once, forced, then a transition to {:08X}", action.weather, action.then) :
					           std::format("set {:08X} at once, forced", action.weather));
					break;
				}
			case Step::kChange:
			case Step::kLock:
				// With no change under way, the forced weather's time starts now: one that had run out would be let go
				// before the change to it began.
				if (!sky->lastWeather) {
					sky->lastWeatherUpdate = sky->currentGameHour;
				}
				SetWeather(sky, weather, true, action.step == Step::kChange);
				if (action.step == Step::kChange) {
					++changes;
					log(std::format("a transition to {:08X}, forced", action.weather));
				} else {
					++locks;
					log(std::format("forced {:08X}, which it showed", action.weather));
				}
				break;
			default:
				break;
			}
		}

		// Moves the clock forward like waiting does, one midnight at a time, so the date and the
		// day count stay right.
		void Advance()
		{
			const auto calendar = Calendar();
			if (advanceLeft <= 0.0f || !calendar) {
				return;
			}
			const float hour = calendar->gameHour->value;
			if (atMidnight) {
				if (hour >= BEFORE_MIDNIGHT) {
					return;  // the game hasn't rolled over yet (paused in a menu)
				}
				atMidnight = false;
			}
			if (hour + advanceLeft < BEFORE_MIDNIGHT) {
				SetHour(calendar, hour + advanceLeft);
				advanceLeft = 0.0f;
				++hourSets;
			} else {
				SetHour(calendar, BEFORE_MIDNIGHT);
				advanceLeft -= 24.0f - hour;  // the rest of the day, through midnight
				atMidnight = true;
				++midnightSteps;
			}
		}

		void FollowHost(RE::Calendar* a_calendar, const Protocol::WorldTime& a_time)
		{
			const float  hour = a_calendar->gameHour->value;
			const double days = a_calendar->gameDaysPassed->value;
			double       delta = 0.0;  // hours to move
			if (dayOffset && a_time.playerId == clockOwner) {
				delta = (a_time.daysPassed + *dayOffset - days) * 24.0;
			}
			// The day offset keeps the date right across midnights, but it goes stale when a clock is set
			// by hand (a console "set gamehour", a wait): then the hours themselves are what counts. A
			// follower sat three hours behind its host for a whole session before this check (2026-10-09).
			const bool stale = dayOffset && std::fabs(ClockMath::HourGap(a_time.gameHour, hour + delta)) > MAX_HOUR_DRIFT;
			if (!dayOffset || a_time.playerId != clockOwner || std::fabs(delta) > MAX_FOLLOW_HOURS || stale) {
				// Line up with the host's time of day: forward, or back if that stays on the same day.
				delta = ClockMath::LineUp(a_time.gameHour, hour);
				dayOffset = days + delta / 24.0 - a_time.daysPassed;
				clockOwner = a_time.playerId;
			}
			if (delta > MAX_HOUR_DRIFT) {
				advanceLeft = static_cast<float>(delta);
				Advance();
			} else if (delta < -MAX_HOUR_DRIFT && hour + delta >= 0.0) {
				// Ahead of the host: wait for them within the day (never back across midnight).
				SetHour(a_calendar, static_cast<float>(hour + delta));
				++hourSets;
			}
		}

		void ApplyTarget()
		{
			const auto calendar = Calendar();
			if (!target || !Ready()) {
				return;
			}
			if (advanceLeft <= 0.0f) {
				FollowHost(calendar, *target);
			}
			target.reset();
			// Weather only where it belongs: outside, in the host's worldspace (Place).
			FollowWeather();
		}

		// Our own weather, for the report; a change of it is logged while ours is the session's.
		WeatherFollow::Shown OwnWeather(std::uint32_t a_worldspace)
		{
			return a_worldspace ? Shown(RE::Sky::GetSingleton()) : WeatherFollow::Shown{};
		}
	}

	void Frame()
	{
		if (Ready()) {
			Advance();
		}
		ApplyTarget();
		const auto now = Clock::now();
		if (now >= nextWeatherCheck && Ready()) {
			FollowWeather();
		}
		const auto calendar = Calendar();
		if (!Config::Get().syncTime || !Ready()) {
			return;
		}
		const auto player = RE::PlayerCharacter::GetSingleton();
		const auto worldspace = Worldspace(player);
		const auto weather = OwnWeather(worldspace);
		// While ours is the session's clock, a change of our weather goes out at once: the others make the same change
		// from its start, as long as ours takes.
		const bool keeper = !HostFresh();
		const bool weatherMoved = weather.weather != lastSent.weather || weather.outgoing != lastSent.outgoing;
		if (now < nextReport && !(keeper && weatherMoved && now - lastSentAt >= WEATHER_REPORT_GAP)) {
			return;
		}
		nextReport = now + REPORT_INTERVAL;
		if (!Protocol::Finite(calendar->gameHour->value, calendar->gameDaysPassed->value)) {
			return;  // a clock that is no number (a script's or the console's): friends' games would refuse it; the next will do
		}
		Protocol::WorldTime time;
		time.gameHour = std::clamp(calendar->gameHour->value, 0.0f, 23.999f);
		time.daysPassed = (std::max)(calendar->gameDaysPassed->value, 0.0f);
		time.worldspace = worldspace;
		time.weather = weather.weather;
		time.outgoing = weather.outgoing;
		time.transition = weather.transition;
		outgoing.push_back(Protocol::Encode(time, Protocol::MessageType::kReportTime));
		if (keeper && weatherMoved && sentLog.Due(now, WEATHER_LOG)) {
			REX::INFO("WorldClock: our weather sent to the session: {} ({}; {} changes since the last line)", WeatherText(weather),
				weather.weather == 0          ? "none: inside"s :
				weather.outgoing == 0         ? "at once, no transition"s :
				                                std::format("a transition from {:08X}, {:.0f}% of the way", weather.outgoing, weather.transition * 100.0f),
				sentLog.Since());
		}
		lastSent = weather;
		lastSentAt = now;
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	void Apply(const Protocol::WorldTime& a_time)
	{
		if (Protocol::Finite(a_time.daysPassed)) {
			hostDays = a_time.daysPassed;
			hostDaysAt = Clock::now();
		}
		if (Config::Get().syncTime) {
			target = a_time;
			host = a_time;
			hostAt = Clock::now();
		}
	}

	void Rebaseline()
	{
		dayOffset.reset();
		advanceLeft = 0.0f;
		atMidnight = false;
		follower.Fresh();  // the save's sky is the save's: the host's weather comes at once
	}

	void Reset()
	{
		outgoing.clear();
		target.reset();
		hostDays.reset();
		host.reset();
		// The session is over: a weather we forced for the host is let go, and our game's own comes back.
		if (Ready()) {
			FollowWeather();
		}
		follower.Fresh();
		lastSent = {};
		Rebaseline();
	}

	void BeforeSave()
	{
		const auto sky = RE::Sky::GetSingleton();
		if (!sky) {
			return;
		}
		const auto forced = sky->overrideWeather ? sky->overrideWeather->GetFormID() : 0u;
		unforcedForSave = WeatherFollow::UnforceForSave(follower.Asked(), forced);
		if (unforcedForSave == 0) {
			return;
		}
		// The same weather, only not forced, for the save: no engine call (ReleaseWeatherOverride would mark the region's
		// weather to be looked at again), and its time starts now, so a sky update before AfterSave keeps it all the same.
		sky->overrideWeather = nullptr;
		if (!sky->lastWeather) {
			sky->lastWeatherUpdate = sky->currentGameHour;
		}
		++saveUnforces;
	}

	void AfterSave()
	{
		const auto unforced = std::exchange(unforcedForSave, 0u);
		const auto sky = RE::Sky::GetSingleton();
		if (!sky || unforced == 0) {
			return;
		}
		const auto forced = sky->overrideWeather ? sky->overrideWeather->GetFormID() : 0u;
		if (!WeatherFollow::ForceAfterSave(unforced, follower.Asked(), forced)) {
			return;  // the session is over, or something else forced a weather meanwhile: the next look puts it right
		}
		// Forced again as it was: the weather itself never changed.
		if (const auto weather = RE::TESForm::GetFormByID<RE::TESWeather>(unforced)) {
			sky->overrideWeather = weather;
		}
	}

	std::vector<std::uint8_t> SaveRecord()
	{
		const auto sky = RE::Sky::GetSingleton();
		const auto forced = sky && sky->overrideWeather ? sky->overrideWeather->GetFormID() : 0u;
		const auto ours = WeatherFollow::UnforceForSave(follower.Asked(), forced);  // BeforeSave failed or didn't run
		if (ours == 0) {
			return {};
		}
		REX::WARN("WorldClock: this save holds the host's weather {:08X} forced; its load lets it go", ours);
		std::vector<std::uint8_t> bytes(sizeof(ours));
		std::memcpy(bytes.data(), &ours, sizeof(ours));
		return bytes;
	}

	void LoadRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve)
	{
		loadedLock = 0;
		std::uint32_t id = 0;
		if (a_bytes.size() != sizeof(id)) {
			return;
		}
		std::memcpy(&id, a_bytes.data(), sizeof(id));
		loadedLock = a_resolve(id).value_or(0u);
	}

	void RevertRecord()
	{
		loadedLock = 0;
	}

	void AfterLoad()
	{
		const auto recorded = std::exchange(loadedLock, 0u);
		const auto sky = RE::Sky::GetSingleton();
		if (!sky || recorded == 0) {
			return;
		}
		const auto forced = sky->overrideWeather ? sky->overrideWeather->GetFormID() : 0u;
		const bool ready = Ready();
		const auto place = ready ? Place() : WeatherFollow::Place::kApart;
		const auto hostWeather = HostFresh() ? host->weather : 0u;
		switch (WeatherFollow::LoadedLock(recorded, forced, place, hostWeather)) {
		case WeatherFollow::Loaded::kRelease:
			sky->ReleaseWeatherOverride();
			++loadReleases;
			REX::INFO("WorldClock: the loaded save held the host's weather {:08X} forced: let go", recorded);
			break;
		case WeatherFollow::Loaded::kKeep:
			REX::INFO("WorldClock: the loaded save held the host's weather {:08X} forced: kept, the session's is the same", recorded);
			break;
		default:
			break;
		}
	}

	std::optional<double> HostDays()
	{
		if (hostDays && Clock::now() - hostDaysAt <= HOST_DAYS_FRESH) {
			return hostDays;
		}
		return std::nullopt;
	}

	std::optional<double> OwnDays()
	{
		const auto calendar = Calendar();
		if (!calendar || !Protocol::Finite(calendar->gameDaysPassed->value)) {
			return std::nullopt;
		}
		return static_cast<double>(calendar->gameDaysPassed->value);
	}

	std::string Describe()
	{
		const auto c = Calendar();
		if (!c || !c->gameDay) {
			return "clock: none";
		}
		const auto sky = RE::Sky::GetSingleton();
		const auto forced = sky && sky->overrideWeather ? sky->overrideWeather->GetFormID() : 0u;
		const auto hostWeather = HostFresh() ? WeatherText(WeatherFollow::Shown{ host->weather, host->outgoing, host->transition }) : "none"s;
		return std::format("clock: hour={:.3f} days={:.4f} date={}/{} offset={:.4f} owner={} hourSets={} midnightSteps={} weatherSets={} "
						   "weather={} forced={:08X} hostWeather={} following={:08X} snaps={} changes={} locks={} releases={} saveUnforces={} loadReleases={}",
			c->gameHour->value, c->gameDaysPassed->value, c->gameMonth ? c->gameMonth->value + 1 : 0.0f, c->gameDay->value,
			dayOffset.value_or(0.0), clockOwner, hourSets, midnightSteps, snaps + changes + locks, WeatherText(Shown(sky)), forced, hostWeather,
			follower.Asked(), snaps, changes, locks, releases, saveUnforces, loadReleases);
	}
}
