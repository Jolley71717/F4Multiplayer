#include "game/WorldClock.h"
#include "game/ClockMath.h"

#include "Config.h"
#include "game/LogPace.h"
#include "game/Papyrus.h"
#include "game/SleepHold.h"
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
		std::uint32_t                          midnightPushes = 0;  // of those, put past midnight by us: our game's time stood still
		SleepHold::Hold                        sleepHold;     // our player sleeps or waits: our clock is left alone
		bool                                   held = false;  // as of this frame
		std::uint32_t                          sleepHolds = 0;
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
		// Frame runs (and Apply comes) only in a session; Reset ends it. A lock of ours the session's end found no sky to let
		// go in: let go at the next save out of a session (BeforeSave).
		bool                               inSession = false;
		std::uint32_t                      strayLock = 0;

		// Lets our forced weather a_weather go, should the sky still have it forced: our game's own weather comes back.
		void ReleaseOurs(RE::Sky* a_sky, std::uint32_t a_weather, std::string_view a_why)
		{
			const auto forced = a_sky->overrideWeather ? a_sky->overrideWeather->GetFormID() : 0u;
			if (WeatherFollow::UnforceForSave(a_weather, forced) == 0) {
				return;
			}
			a_sky->ReleaseWeatherOverride();
			++releases;
			REX::INFO("WorldClock: weather let our forced {:08X} go ({}): our game's own from here", a_weather, a_why);
		}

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

		// Weather regions as the game picks them (WeatherFollow.h, "Weather regions").
		template <class T>
		using ListNode = WeatherFollow::ListNode<T>;
		static_assert(sizeof(ListNode<RE::TESRegion*>) == 0x10 && offsetof(ListNode<RE::TESRegion*>, next) == 0x8);

		// The player's region state (RTTI PlayerRegionState, made with the player: +DA67D0, ID 2233961). Its weather region
		// is set by the pick (+DA6DD0, ID 2233969) when the player enters a cell, read by the sky (Sky::UpdateWeather,
		// +6BC5E0, ID 2208848; +6C1F10, ID 2208876) and cleared by Sky::ForceWeather (+6BFCE0, ID 2208861) and by
		// Sky::SetWeather when not forced (+6BFB60, ID 2208859). Mirrored in tools/engine-audit/types/F4MPTypes.h.
		struct PlayerRegionState
		{
			std::byte      pad00[0x48];
			RE::TESRegion* weatherRegion;  // 48
			std::byte      pad50[0x28];
		};
		static_assert(offsetof(PlayerRegionState, weatherRegion) == 0x48);
		static_assert(sizeof(PlayerRegionState) == 0x78);  // freed with this size: +DA7530, ID 2233976

		// The game's stored weather region for the player, 0 when it holds none (none over the cell, or cleared by a weather
		// set since the player entered it, such as our following's forced one or anyone's SetWeather that isn't forced).
		//
		// Read without the state's lock (+0x68), while the pick writes it on another thread. The cell-change sink (+DA6930,
		// ID 2233963) takes that lock for writing and runs the pick on the thread that moves the player into the cell,
		// because PlayerCharacter::SetParentCell (+D5C4D0, ID 2232940) sends BGSActorCellEvent (+D8A9C0, ID 2233656) right
		// there. On a walk over a cell's edge the rig's engine trace counted the pick off the main thread. The read is still
		// safe, for these reasons.
		// - The field is one aligned pointer, written whole (x64), and a region is a form, never freed while a game is
		//   loaded. So the read gets some region or none, never a torn or dead pointer.
		// - The game itself reads and writes the field without the lock. The sky reads it (+6BC5E0, ID 2208848, and
		//   +6C1F10, ID 2208876), and Sky::ForceWeather (+6BFCE0, ID 2208861) and Sky::SetWeather when not forced
		//   (+6BFB60, ID 2208859) clear it.
		// - A read in the middle of a pick can catch none or a region the pick replaces later, as the pick (+DA6DD0,
		//   ID 2233969) clears the field first and then stores each better region it meets in turn. All of that happens
		//   before SetParentCell stores the new cell (its base, +C5F0A0, ID 2229702, comes after the event), so such a read
		//   still sees the old cell. A none read then changes nothing RegionMemory keeps. A region read then is kept for
		//   the old cell only until the next read sees the new one, which is one weather check, and Range's EDGE_HOLD does
		//   not act on one check.
		// - Once the new cell is seen, the pick is whole. x64 keeps one thread's stores in their order and another's loads
		//   in theirs, and the callers read the cell, then fence, then read this (the fence keeps the compiler from
		//   swapping the two reads).
		std::uint32_t StoredRegion()
		{
			// The game's pointer to the player's region state (+30EB310): 0 until the player is made.
			static REL::Relocation<PlayerRegionState**> state{ REL::ID{ 4796421 } };
			const auto regions = *state;
			const auto region = regions ? std::atomic_ref<RE::TESRegion*>{ regions->weatherRegion }.load(std::memory_order_acquire) : nullptr;
			return region ? region->GetFormID() : 0;
		}

		// The game's own test of whether a region's area (one of its point lists) holds a point (x, y): +3F6E70,
		// ID 2196424. It only reads the list.
		bool AreaHolds(const RE::TESRegionPointList* a_area, const RE::NiPoint2& a_at)
		{
			using func_t = bool(const RE::TESRegionPointList*, const RE::NiPoint2*);
			static REL::Relocation<func_t> func{ REL::ID{ 2196424 } };
			return func(a_area, &a_at);
		}

		struct GameRegion : WeatherFollow::RegionEntry
		{
			RE::TESRegion* region = nullptr;
		};

		// The weather region the game's pick (+DA6DD0, ID 2233969) finds for a position in an exterior cell
		// (WeatherFollow::PickRegion over the cell's region list). 0: none.
		std::uint32_t PickedRegion(RE::TESObjectCELL* a_cell, const RE::NiPoint3& a_position)
		{
			const auto list = a_cell->GetRegionList(false);  // the game makes an empty one where there is none: none either way
			if (!list) {
				return 0;
			}
			constexpr std::uint32_t DELETED = 0x20;  // TESForm::formFlags, as the pick tests it
			std::vector<GameRegion> entries;
			const auto& regions = static_cast<const RE::BSSimpleList<RE::TESRegion*>&>(*list);
			WeatherFollow::AnyListed(reinterpret_cast<const ListNode<RE::TESRegion*>*>(&regions), [&](RE::TESRegion* a_region) {
				const auto areas = reinterpret_cast<const ListNode<RE::TESRegionPointList*>*>(a_region->pointLists);
				GameRegion entry;
				entry.id = a_region->GetFormID();
				entry.deleted = (a_region->GetFormFlags() & DELETED) != 0;
				entry.worldspace = a_region->worldSpace ? a_region->worldSpace->GetFormID() : 0;
				entry.hasArea = areas && (areas->item || areas->next);
				entry.region = a_region;
				entries.push_back(entry);
				return false;
			});
			const RE::NiPoint2 at{ a_position.x, a_position.y };
			const auto holds = [&](const GameRegion& a_entry) {
				const auto areas = reinterpret_cast<const ListNode<RE::TESRegionPointList*>*>(a_entry.region->pointLists);
				return WeatherFollow::AnyListed(areas, [&](RE::TESRegionPointList* a_area) { return AreaHolds(a_area, at); });
			};
			const auto weather = [](const GameRegion& a_entry) -> std::optional<WeatherFollow::RegionCandidate> {
				// The region's first data of the weather kind (+3ED6D0, ID 2196228: by TESRegionData::GetID). This walk
				// passes over a null item rather than stopping at it, as the game's does.
				for (auto data = reinterpret_cast<const ListNode<RE::TESRegionData*>*>(a_entry.region->dataList); data; data = data->next) {
					if (data->item && data->item->GetID() == RE::REGION_DATA_ID::kWeatherID) {
						return WeatherFollow::RegionCandidate{ a_entry.id, data->item->priority, data->item->override };
					}
				}
				return std::nullopt;
			};
			return WeatherFollow::PickRegion(entries, a_cell->worldSpace ? a_cell->worldSpace->GetFormID() : 0, holds, weather);
		}

		// Our weather region (0: inside, or none): the game's stored pick, kept for the cell it was read in should our
		// following's forced weather clear it (WeatherFollow::RegionMemory); where none was read in this cell, the pick made
		// where we stand.
		WeatherFollow::RegionMemory regionMemory;

		std::uint32_t OwnRegion()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell || cell->IsInterior()) {
				regionMemory.Forget(true);  // inside: the game picks again on the way out
				return 0;
			}
			std::atomic_thread_fence(std::memory_order_acquire);  // the cell, then the pick (StoredRegion)
			return regionMemory.Region(cell->GetFormID(), StoredRegion(), [&] { return PickedRegion(cell, player->data.location); });
		}

		// For `net status` (a rig plan compares them): the game's stored pick as it is now, and the pick made where we stand.
		// Outside only; 0 inside.
		std::pair<std::uint32_t, std::uint32_t> RegionPicks()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const auto cell = player ? player->GetParentCell() : nullptr;
			if (!cell || cell->IsInterior()) {
				return { 0, 0 };
			}
			std::atomic_thread_fence(std::memory_order_acquire);  // the cell, then the pick (StoredRegion)
			return { StoredRegion(), PickedRegion(cell, player->data.location) };
		}

		float DistanceToHost()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			if (!player || !host) {
				return std::numeric_limits<float>::infinity();
			}
			return std::hypot(player->data.location.x - host->x, player->data.location.y - host->y);
		}

		WeatherFollow::Range range;  // whether we are in the host's weather region
		WeatherFollow::Place lastPlace = WeatherFollow::Place::kApart;

		WeatherFollow::Place Place()
		{
			if (!Config::Get().syncTime || !HostFresh()) {
				range.Forget();
				return WeatherFollow::Place::kApart;
			}
			const auto ours = Worldspace(RE::PlayerCharacter::GetSingleton());
			if (ours == 0) {
				regionMemory.Forget(true);  // inside: the pick kept was outside's (OwnRegion isn't asked here); picked again on the way out
			}
			if (ours == 0 || host->worldspace == 0) {
				return WeatherFollow::Place::kPaused;
			}
			if (ours != host->worldspace) {
				range.Forget();
				return WeatherFollow::Place::kApart;
			}
			return range.Update(OwnRegion(), host->region, DistanceToHost(), Clock::now()) ? WeatherFollow::Place::kWith :
			                                                                               WeatherFollow::Place::kOutOfRange;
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
			const auto place = Place();
			if ((place == WeatherFollow::Place::kWith || place == WeatherFollow::Place::kOutOfRange) && place != lastPlace) {
				// Rare (EDGE_HOLD apart at the least): always logged.
				REX::INFO("WorldClock: weather {} the host's weather region (ours {:08X}, the host's {:08X}, {:.0f} units apart)",
					place == WeatherFollow::Place::kWith ? "in" : "out of", OwnRegion(), host ? host->region : 0u, DistanceToHost());
			}
			lastPlace = place;
			const auto action = follower.Decide(place, hostShown, { had, forced }, now);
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
				log(std::format("let our forced {:08X} go ({}: our game's own from here)", action.weather,
					place == WeatherFollow::Place::kOutOfRange ? "out of the host's weather region" : "apart from the host"));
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
					// The game hasn't rolled over yet: paused in a menu, or its own time stands still (a mod's frozen time) and
					// it never would. Then the hour is put just past midnight, and the game's next tick rolls it over.
					if (hour <= ClockMath::MIDNIGHT && calendar->timeScale && ClockMath::NeverRollsOver(calendar->timeScale->value)) {
						SetHour(calendar, ClockMath::PAST_MIDNIGHT);
						++midnightPushes;
					}
					return;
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
			if (!dayOffset || a_time.playerId != clockOwner || delta > MAX_FOLLOW_HOURS || stale) {
				// Line up with the host's time of day: forward, or back if that stays on the same day.
				delta = ClockMath::LineUp(a_time.gameHour, hour);
				dayOffset = days + delta / 24.0 - a_time.daysPassed;
				clockOwner = a_time.playerId;
			} else if (const double left = ClockMath::WholeDaysOff(delta); left != delta) {
				// Days ahead (sleeps in a row, or the host loaded an older save): our calendar stays those days on.
				delta = left;
				dayOffset = days + delta / 24.0 - a_time.daysPassed;
			}
			if (delta > MAX_HOUR_DRIFT) {
				advanceLeft = static_cast<float>(delta);
				Advance();
			} else if (delta < -MAX_HOUR_DRIFT && ClockMath::BackToday(hour, delta)) {
				// Ahead of the host: wait for them within the day (never back across midnight).
				SetHour(a_calendar, static_cast<float>(hour + delta));
				++hourSets;
			}
		}

		// Whether Survival's script (HC_Manager) is still at work on a sleep: it says so from the sleep's start until it has
		// counted the hours and set its own times by them. No when there is no such script.
		bool SurvivalCountsSleep()
		{
			constexpr std::uint32_t HC_MANAGER = 0x00080E;
			const auto quest = RE::TESForm::GetFormByID<RE::TESQuest>(HC_MANAGER);
			const auto game = RE::GameVM::GetSingleton();
			const auto vm = game ? game->GetVM() : nullptr;
			if (!quest || !vm) {
				return false;
			}
			const auto& handles = vm->GetObjectHandlePolicy();
			const auto  handle = handles.GetHandleForObject(RE::BSScript::GetVMTypeID<RE::TESQuest>(), quest);
			if (handle == handles.EmptyHandle()) {
				return false;
			}
			bool busy = false;
			const RE::BSTThreadScrapFunction<RE::BSContainer::ForEachResult(RE::BSScript::Object*)> visit{ [&](RE::BSScript::Object* a_object) {
				const auto  type = a_object ? a_object->type.get() : nullptr;
				const char* name = type ? type->GetName() : nullptr;
				if (!name || _stricmp(name, "Hardcore:HC_ManagerScript") != 0) {
					return Papyrus::BOUND_NEXT;
				}
				const auto processing = Papyrus::Variable(*a_object, "ProcessingSleep");
				busy = processing && processing->is<bool>() && RE::BSScript::get<bool>(*processing);
				return Papyrus::BOUND_DONE;
			} };
			vm->ForEachBoundObject(handle, visit);
			return busy;
		}

		// Our clock is left alone while our player sleeps or waits, and until the scripts have read it after (SleepHold.h).
		void HoldForSleep()
		{
			const auto player = RE::PlayerCharacter::GetSingleton();
			const bool asleep = player && player->sleepSeconds != 0;  // set for a sleep and a wait alike, 0 at the end of either
			const bool was = std::exchange(held, sleepHold.Update(asleep, Clock::now(), SurvivalCountsSleep));
			if (held == was) {
				return;
			}
			const auto calendar = Calendar();
			const float hour = calendar ? calendar->gameHour->value : 0.0f;
			if (held) {
				++sleepHolds;
				// What was left to move is worked out again from the next report.
				advanceLeft = 0.0f;
				atMidnight = false;
				REX::INFO("WorldClock: our player sleeps or waits (hour {:.2f}): our clock is left alone until it is counted", hour);
			} else {
				REX::INFO("WorldClock: the sleep or wait is over (hour {:.2f}{}): our clock follows the session's again", hour,
					asleep ? ", still going after its longest time" : "");
			}
		}

		void ApplyTarget()
		{
			const auto calendar = Calendar();
			if (!target || held || !Ready()) {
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
		inSession = true;
		HoldForSleep();
		if (!held && Ready()) {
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
		if (worldspace != 0 && Protocol::Finite(player->data.location.x, player->data.location.y)) {
			time.region = OwnRegion();
			time.x = player->data.location.x;
			time.y = player->data.location.y;
		}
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
		sleepHold.Clear();
		held = false;
		follower.Fresh();  // the save's sky is the save's: the host's weather comes at once
		range.Forget();    // and where the save stands, in the host's weather region or not, is taken at once
		regionMemory.Forget(true);  // the save's region pick is read again (the game picks at the load: +DA6AD0)
	}

	void Reset()
	{
		outgoing.clear();
		target.reset();
		hostDays.reset();
		host.reset();
		inSession = false;
		range.Forget();
		// The session is over: a weather we forced for the host is let go, and our game's own comes back. Whatever the game
		// is doing (a load screen, the main menu): Frame doesn't run out of a session, so nothing later would. With no sky
		// to let it go in, the next save out of a session does (BeforeSave).
		const auto ours = follower.Forget();
		if (ours != 0) {
			if (const auto sky = RE::Sky::GetSingleton()) {
				ReleaseOurs(sky, ours, "the session is over");
			} else {
				strayLock = ours;
			}
		}
		lastSent = {};
		Rebaseline();
		// After Rebaseline: in the next session, a first read in the cell we stand in now may come after a forced weather
		// cleared the game's pick (our snap in this session): a none read then is unknown, and the pick where we stand is made.
		regionMemory.Forget(false);
	}

	void BeforeSave()
	{
		const auto sky = RE::Sky::GetSingleton();
		if (!sky) {
			return;
		}
		const auto forced = sky->overrideWeather ? sky->overrideWeather->GetFormID() : 0u;
		if (!inSession) {
			// Out of a session nothing forces it again after the save: a lock of ours still on is let go for good.
			unforcedForSave = 0;
			const auto stray = std::exchange(strayLock, 0u);
			const auto ours = WeatherFollow::UnforceForSave(stray != 0 ? stray : follower.Forget(), forced);
			if (ours != 0) {
				ReleaseOurs(sky, ours, "a save out of a session");
			}
			return;
		}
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
		strayLock = 0;  // the load's sky is the save's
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
		const auto [gameRegion, pickedRegion] = RegionPicks();
		return std::format("clock: hour={:.3f} days={:.4f} date={}/{} offset={:.4f} owner={} hourSets={} midnightSteps={} midnightPushes={} sleepHolds={}{} weatherSets={} "
						   "weather={} forced={:08X} hostWeather={} region={:08X} hostRegion={:08X} following={:08X} snaps={} changes={} locks={} releases={} saveUnforces={} loadReleases={} "
						   "gameRegion={:08X} pickedRegion={:08X}",
			c->gameHour->value, c->gameDaysPassed->value, c->gameMonth ? c->gameMonth->value + 1 : 0.0f, c->gameDay->value,
			dayOffset.value_or(0.0), clockOwner, hourSets, midnightSteps, midnightPushes, sleepHolds, held ? " (held)" : "", snaps + changes + locks, WeatherText(Shown(sky)), forced, hostWeather, OwnRegion(), HostFresh() ? host->region : 0u,
			follower.Asked(), snaps, changes, locks, releases, saveUnforces, loadReleases, gameRegion, pickedRegion);
	}
}
