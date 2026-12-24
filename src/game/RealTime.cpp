#include "game/RealTime.h"

#include "Background.h"
#include "Config.h"
#include "game/FastLoad.h"
#include "game/GameClock.h"
#include "game/GameStop.h"
#include "game/HostRules.h"
#include "game/KillCamera.h"
#include "game/KillMoveSync.h"
#include "game/OpenMenus.h"
#include "game/MoveSync.h"
#include "game/RealTimeVats.h"
#include "game/VatsTime.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <format>
#include <unordered_map>
#include <utility>

namespace RealTime
{
	namespace
	{
		// bHideTutorials: the game's bShowTutorials (Interface), read each time it would show a help message.
		RE::Setting* ShowTutorials()
		{
			static RE::Setting* const found = [] {
				const auto prefs = RE::INIPrefSettingCollection::GetSingleton();
				const auto inPrefs = prefs ? prefs->GetSetting("bShowTutorials:Interface") : nullptr;
				const auto setting = inPrefs ? inPrefs : RE::GetINISetting("bShowTutorials:Interface");
				if (!setting || setting->GetType() != RE::Setting::SETTING_TYPE::kBinary) {
					REX::WARN("RealTime: the game's bShowTutorials setting was not found; its hints show in a session too");
					return static_cast<RE::Setting*>(nullptr);
				}
				return setting;
			}();
			return found;
		}

		Background::Switch tutorials{ false };

		void HideTutorials(bool a_session)
		{
			const auto setting = ShowTutorials();
			if (!setting) {
				return;
			}
			if (const auto value = tutorials.Update(Config::Get().hideTutorials, a_session, setting->GetBinary())) {
				setting->SetBinary(*value);
				REX::INFO("RealTime: {}", *value ? "out of the session, the game's tutorial hints are back" : "in a session, the game's tutorial hints are hidden (bHideTutorials)");
			}
		}

		// bKillCamera: the two settings of the game's that keep its kill camera away (game/KillCamera.h), each read as it
		// would start one.
		RE::Setting* FindVatsSetting(const char* a_name)
		{
			const auto setting = RE::GetINISetting(a_name);
			if (!setting || setting->GetType() != RE::Setting::SETTING_TYPE::kBinary) {
				REX::WARN("RealTime: the game's {} setting was not found; bKillCamera = false can't keep that kill camera away", a_name);
				return nullptr;
			}
			return setting;
		}

		KillCamera::Switches killCamera;

		void SwitchKillCamera(bool a_session)
		{
			static RE::Setting* const vatsDisable = FindVatsSetting(KillCamera::DISABLE);
			static RE::Setting* const playerDeath = FindVatsSetting(KillCamera::PLAYER_DEATH);
			if (!vatsDisable || !playerDeath) {
				return;
			}
			const bool on = Config::Get().killCamera;
			const auto set = killCamera.Update(on, a_session, { vatsDisable->GetBinary(), playerDeath->GetBinary() });
			if (!set) {
				return;
			}
			vatsDisable->SetBinary(set->disable);
			playerDeath->SetBinary(set->playerDeath);
			REX::INFO("RealTime: {} ({}={} {}={})", !on && a_session ? "in a session, the game's kill camera is off (bKillCamera = false)" : "the game's kill camera is as the game has it again",
				KillCamera::DISABLE, set->disable, KillCamera::PLAYER_DEATH, set->playerDeath);
		}

		RealTimeVats::Clock vatsClock;
		std::uint64_t       vatsResets = 0;
		std::uint64_t       groupSets = 0;
		std::uint64_t       multiplierWrites = 0;
		bool                vatsWasUp = false;
		bool                playbackWasOn = false;
		std::uint32_t       playbacks = 0;         // VATS playbacks and kill cams the game started in a session
		std::uint32_t       playbacksUnasked = 0;  // of those, with no VATS menu of our player's before

		// The one writer of the game's time multiplier in the plugin: real time VATS and the group's slow motion both go
		// through it, and it counts its writes for the log's time line (GitHub #723). `true`: at once, not eased toward.
		void SetMultiplier(RE::BSTimer* a_timer, float a_value)
		{
			a_timer->SetGlobalTimeMultiplier(a_value, true);
			++multiplierWrites;
		}

		// A line in the log every TIME_LINE_EVERY with the game's time multiplier and vsync, so a player's log shows a
		// game that runs fast (its multiplier above 1, or vsync off and the frame rate uncapped) and since when.
		constexpr auto                        TIME_LINE_EVERY = std::chrono::minutes(5);
		std::chrono::steady_clock::time_point nextTimeLine{};
		std::chrono::steady_clock::time_point lastTimeLine{};
		std::uint32_t                         framesAtTimeLine = 0;

		std::uint32_t FramesDrawn()
		{
			const auto state = RE::BSGraphics::State::GetSingleton();
			return state ? state->frameCount : 0u;
		}

		void TimeLine(bool a_session)
		{
			const auto now = std::chrono::steady_clock::now();
			if (now < nextTimeLine) {
				return;
			}
			const auto  frames = FramesDrawn();
			std::string fps = "-";
			if (lastTimeLine != std::chrono::steady_clock::time_point{}) {
				const double seconds = std::chrono::duration<double>(now - lastTimeLine).count();
				if (seconds > 0.0) {
					fps = std::format("{:.0f}", (frames - framesAtTimeLine) / seconds);
				}
			}
			nextTimeLine = now + TIME_LINE_EVERY;
			lastTimeLine = now;
			framesAtTimeLine = frames;
			const auto timer = RE::BSTimer::GetSingleton();
			const auto vats = RE::VATS::GetSingleton();
			REX::INFO("RealTime: time: mult={:.3f} target={:.3f} useTarget={} slowdown={:.3f} vats={} session={} fps={} {} multiplierWrites={}",
				RE::BSTimer::QGlobalTimeMultiplier(), RE::BSTimer::QGlobalTimeMultiplierTarget(), timer ? timer->useGlobalTimeMultiplierTarget : false,
				vats ? vats->magicTimeSlowdown : 0.0f, OpenMenus::Open(OpenMenus::Menu::kVats), a_session, fps, FastLoad::Describe(), multiplierWrites);
		}

		// VATS and time in the session (game/VatsTime.h).
		VatsTime::Reporter                     reporter;
		VatsTime::Friends                      friends;
		std::vector<std::vector<std::uint8_t>> outgoing;
		VatsTime::Own                          own;            // as reported last frame
		bool                                   pretendVats = false;  // vatstime pretend on
		float                                  groupOn = 0.0f;  // the group's slow motion in effect last frame
		bool                                   slowedAlone = false;  // our game slowed on its own (Jet, slow VATS), logged once each time
		// The rate friends' games run at, for Puppets' animation hook on the engine's job threads (FriendsRate).
		std::atomic<float>                     friendsRate{ 1.0f };
		// Whether any friend's player or world runs at another rate than that one (VatsTime::Differ), for the same hook.
		std::atomic<bool>                      friendsDiffer{ false };

		// Friends whose game runs at a pace of its own (their Jet, their console's multiplier), with the rates their
		// stand-in and their NPCs are stepped at here as last logged.
		struct Pace
		{
			float player = 1.0f;
			float world = 1.0f;
		};
		std::unordered_map<std::uint32_t, Pace> ownPace;
		std::uint32_t                           paceChanges = 0;

		bool Apart(float a_said, float a_now)
		{
			return std::abs(a_said - a_now) > 0.05f * a_said;
		}

		// A friend's game that runs at a pace of its own: their stand-in, and the NPCs their game runs, are stepped at it
		// here (Puppets, game/StandInTime.h), so their legs keep to the ground they cover. Logged as it starts, changes by
		// a twentieth and ends, for the rig.
		void SayPaces(float a_group)
		{
			const float common = VatsTime::FriendsRate(a_group);
			for (const auto& row : friends.Rows()) {
				const Pace now{ VatsTime::PlayerRate(row, a_group), VatsTime::WorldRate(row, a_group) };
				const auto said = ownPace.find(row.playerId);
				if (now.player == common && now.world == common) {
					if (said != ownPace.end()) {
						ownPace.erase(said);
						REX::INFO("RealTime: player {}'s game is back at the pace the other games run at (x{:.2f}): their stand-in and their NPCs are stepped as the rest", row.playerId, common);
					}
					continue;
				}
				if (said != ownPace.end() && !Apart(said->second.player, now.player) && !Apart(said->second.world, now.world)) {
					continue;
				}
				ownPace[row.playerId] = now;
				if (MoveSync::Loggable(++paceChanges)) {
					REX::INFO("RealTime: player {}'s game runs at a pace of its own (said x{:.2f}, its player {:.2f} of that): their stand-in is stepped at x{:.2f}, their NPCs at x{:.2f} (the rest at x{:.2f}; change {})",
						row.playerId, row.multiplier, row.playerFactor, now.player, now.world, common, paceChanges);
				}
			}
			if (!ownPace.empty()) {
				std::erase_if(ownPace, [](const auto& a_entry) { return VatsTime::RowOf(friends, a_entry.first) == nullptr; });
			}
		}

		// bRealTimeVats: the slow motion of VATS set back to normal while it is up; bGroupVatsSlowdown: every game at the
		// host's speed while anyone is in VATS. Then our own state goes out when it changed.
		constexpr auto PLAYBACK_AFTER_MENU = std::chrono::seconds(2);  // the menu closes as the playback it asked for starts

		// A kill cam starting in a session, logged: a player saw one on their screen for a friend's VATS kill. The game
		// starts one through VATS's playback alone (VATS::SetMode, +E58350, ID 2237182), from three places: the VATS menu's
		// accept (+B1986C), a hit, a shot or a death (+E59850, ID 2237189; every sink of it wants our own player as the
		// attacker) and our own player's death (+E59940, ID 2237190, bVATSPlayerDeath, a command with action kPlayerVATSDeath). What it
		// left in VATS tells which: the menu's times, the first command's action and target. Main thread, each frame.
		void WatchPlayback(RE::VATS* a_vats)
		{
			const bool on = a_vats->mode.any(RE::VATS::VATS_MODE_ENUM::kPlayback);
			if (on == playbackWasOn) {
				return;
			}
			playbackWasOn = on;
			if (!on || !HostRules::InSession()) {
				return;
			}
			const auto menu = OpenMenus::TimesOf(OpenMenus::Menu::kVats);
			const bool asked = menu.open || OpenMenus::Clock::now() - menu.closedAt < PLAYBACK_AFTER_MENU;
			++playbacks;
			playbacksUnasked += asked ? 0u : 1u;
			if (!MoveSync::Loggable(asked ? playbacks : playbacksUnasked)) {
				return;
			}
			const auto idOf = [](const auto& a_ref) { return a_ref ? a_ref->GetFormID() : 0u; };
			const auto flag = [](const char* a_name) {
				const auto setting = RE::GetINISetting(a_name);
				return setting ? static_cast<int>(setting->GetBinary()) : -1;
			};
			const auto first = a_vats->commands.empty() ? nullptr : a_vats->commands.front().get();
			const bool death = first && first->action == RE::ActionPoints::Action::kPlayerVATSDeath;
			const auto started = asked ? "our player's VATS" : (death ? "our player's death" : "a hit, a shot or a death");
			REX::INFO("RealTime: the game started a kill cam, by {} (our VATS menu {}): attacker {:08X}, target {:08X}, {} command(s), the first with action {} on {:08X}; friends in VATS {}; {}; "
					  "bVATSCriticalDeathPlayback={} bVATSPlayerDeath={}",
				started, menu.open ? "open" : (asked ? "just closed" : "not up"), idOf(a_vats->VATSAttacker), idOf(a_vats->VATSTarget), a_vats->commands.size(), first ? static_cast<int>(first->action) : -1,
				idOf(first ? first->target.get() : nullptr), friends.InVats(), KillMoveSync::DescribePlaying(), flag("bVATSCriticalDeathPlayback:VATS"), flag("bVATSPlayerDeath:VATS"));
		}

		void Vats()
		{
			const auto vats = RE::VATS::GetSingleton();
			const auto timer = RE::BSTimer::GetSingleton();
			if (!vats || !timer) {
				return;
			}
			WatchPlayback(vats);
			const bool  session = HostRules::InSession();
			const bool  realVats = OpenMenus::Open(OpenMenus::Menu::kVats) || vats->mode.any(RE::VATS::VATS_MODE_ENUM::kPlayback);
			const bool  vatsUp = realVats || (pretendVats && session);
			const float multiplier = RE::BSTimer::QGlobalTimeMultiplier();
			const float group = session ? VatsTime::Group(friends.GroupSpeed(), vatsUp, friends.InVats()) : 0.0f;
			friendsRate.store(VatsTime::FriendsRate(group), std::memory_order_relaxed);
			friendsDiffer.store(session && VatsTime::Differ(friends, group), std::memory_order_relaxed);
			if (session) {
				SayPaces(group);
			}
			// The game's own VATS only: a pretended one has no slowdown of the game's to set back.
			const bool  wasGrouped = vatsClock.Grouped();
			const float set = vatsClock.Frame(session, HostRules::Get().realTimeVats, realVats, multiplier, vats->magicTimeSlowdown, group);
			if (realVats && !vatsWasUp && vatsClock.SlowdownBeforeVats() > 0.0f && session && HostRules::Get().realTimeVats && group <= 0.0f) {
				REX::INFO("RealTime: VATS up on a slowdown of {:.2f} (Jet or the like): left slowed", vatsClock.SlowdownBeforeVats());
			}
			vatsWasUp = realVats;
			if (group != groupOn) {
				if (group > 0.0f) {
					REX::INFO("RealTime: group VATS slow motion on at x{:.2f} ({}; {} friend(s) in VATS)", group, vatsUp ? "we are in VATS" : "a friend is in VATS", friends.InVats());
				} else {
					REX::INFO("RealTime: group VATS slow motion off (game at x{:.2f}{})", set > 0.0f ? set : multiplier,
						set > 0.0f ? ", set back" : vatsClock.Grouped() ? ", set back once VATS is closed and Jet has worn off" : "");
				}
				groupOn = group;
			} else if (group <= 0.0f && wasGrouped && !vatsClock.Grouped()) {
				// The group's slow motion ended in VATS or on Jet (the session ended in it): its reset waited till now.
				REX::INFO("RealTime: VATS closed and no slowdown left after the group's slow motion: game {}",
					set > 0.0f ? std::format("set back to x{:.2f}", set) : std::format("already at x{:.2f}", multiplier));
			}
			if (set > 0.0f) {
				SetMultiplier(timer, set);
				if (group > 0.0f) {
					++groupSets;
				} else if (realVats && vatsResets++ == 0) {
					REX::INFO("RealTime: VATS runs in real time (bRealTimeVats)");
				}
			}

			// Our game slowed on its own, outside the group's slow motion: friends' stand-ins and their NPCs go on at full
			// speed in it, on the wall clock (VatsTime.h). Logged once each time, for the rig.
			const float runs = set > 0.0f ? set : multiplier;
			const bool  alone = session && group <= 0.0f && runs < VatsTime::FULL;
			const float factor = VatsTime::PlayerFactor(vats->magicTimeSlowdown, vats->playerMagicTimeSlowdown);
			if (alone != slowedAlone) {
				slowedAlone = alone;
				if (alone) {
					REX::INFO("RealTime: our game runs slowed on its own at x{:.2f} ({}; the game's slowdown {:.3f}, its player's {:.3f}): friends and their NPCs keep full speed here", runs,
						realVats ? "VATS without real time" : vats->magicTimeSlowdown > 0.0f ? "Jet or the like" : "the console's or a mod's time multiplier", vats->magicTimeSlowdown,
						vats->playerMagicTimeSlowdown);
				} else {
					REX::INFO("RealTime: our game is back to x{:.2f}", runs);
				}
			}

			own = { vatsUp, runs, factor };
			if (const auto row = reporter.Frame(std::chrono::steady_clock::now(), session, own)) {
				outgoing.push_back(Protocol::Encode(*row));
				if (reporter.Reports() <= 3 || MoveSync::Loggable(static_cast<std::uint32_t>(reporter.Reports()))) {
					REX::INFO("RealTime: reported vats={} mult={:.2f} player={:.2f} of it ({} so far)", own.vats, row->multiplier, row->playerFactor, reporter.Reports());
				}
			}
		}
	}

	void Frame(bool a_session)
	{
		HideTutorials(a_session);
		SwitchKillCamera(a_session);
		Vats();
		TimeLine(a_session);
	}

	void OnTimeScales(const Protocol::TimeScales& a_table, std::uint32_t a_self)
	{
		const bool hadGroup = friends.GroupSpeed() > 0.0f;
		for (const auto& change : friends.Set(a_table, a_self)) {
			if (change.left) {
				if (change.wasVats) {
					REX::INFO("RealTime: player {} left while in VATS", change.playerId);
				}
			} else if (change.vats != change.wasVats) {
				REX::INFO("RealTime: player {} {} VATS (their game at x{:.2f})", change.playerId, change.vats ? "is in" : "is out of", change.multiplier);
			}
		}
		if (const bool hasGroup = friends.GroupSpeed() > 0.0f; hasGroup != hadGroup) {
			REX::INFO("RealTime: the host's group VATS slow motion is {}{}", hasGroup ? "on at x" : "off", hasGroup ? std::format("{:.2f}", friends.GroupSpeed()) : "");
		}
	}

	void OnSessionEnded()
	{
		friends.Clear();
		pretendVats = false;
		friendsRate.store(1.0f, std::memory_order_relaxed);
		friendsDiffer.store(false, std::memory_order_relaxed);
		ownPace.clear();
	}

	float FriendsRate()
	{
		return friendsRate.load(std::memory_order_relaxed);
	}

	bool FriendsDiffer()
	{
		return friendsDiffer.load(std::memory_order_relaxed);
	}

	float PlayerRate(std::uint32_t a_playerId)
	{
		return VatsTime::PlayerRate(friends, a_playerId, groupOn);
	}

	float WorldRate(std::uint32_t a_playerId)
	{
		return VatsTime::WorldRate(friends, a_playerId, groupOn);
	}

	std::vector<std::vector<std::uint8_t>> TakeOutgoing()
	{
		return std::exchange(outgoing, {});
	}

	std::string Status()
	{
		return std::format("vatsTime: own={}/x{:.2f} friendsInVats={} group={} groupSpeed={:.2f} reports={} groupSets={} ownPlayer={:.2f} friendsAtOwnPace={} multiplierWrites={} vsync={}",
			own.vats ? "vats" : "-", own.multiplier, friends.InVats(), groupOn > 0.0f ? "on" : "off", friends.GroupSpeed(), reporter.Reports(), groupSets, own.Factor(), ownPace.size(),
			multiplierWrites, FastLoad::PresentInterval());
	}

	std::string VatsTimeCommand(std::string_view a_args)
	{
		if (a_args == "pretend on" || a_args == "pretend off") {
			pretendVats = a_args == "pretend on";
		} else if (!a_args.empty()) {
			return "usage: vatstime [pretend on|off]";
		}
		std::string text = Status() + std::format(" pretend={} | friends:", pretendVats);
		for (const auto& row : friends.Rows()) {
			text += std::format(" player {}={}/x{:.2f} (its player {:.2f} of it; stand-in stepped at x{:.2f}, NPCs at x{:.2f})", row.playerId, (row.flags & Protocol::kTimeVats) ? "vats" : "-",
				row.multiplier, row.playerFactor, VatsTime::PlayerRate(row, groupOn), VatsTime::WorldRate(row, groupOn));
		}
		if (friends.Rows().empty()) {
			text += " none";
		}
		return text;
	}

	std::string Describe()
	{
		std::string text;
		const auto  timer = RE::BSTimer::GetSingleton();
		const auto  vats = RE::VATS::GetSingleton();
		const auto  ui = RE::UI::GetSingleton();
		const auto  main = RE::Main::GetSingleton();
		text += std::format("time: mult={:.4f} target={:.4f}", RE::BSTimer::QGlobalTimeMultiplier(), RE::BSTimer::QGlobalTimeMultiplierTarget());
		if (timer) {
			text += std::format(" delta={:.5f} realDelta={:.5f} clamp={:.4f} useTarget={} disabled={}", timer->delta, timer->realTimeDelta, timer->clamp,
				timer->useGlobalTimeMultiplierTarget, timer->disableCounter);
		}
		if (vats) {
			text += std::format(" | vats: mode={} magic={:.3f} playerMagic={:.3f} playback={:.3f} command={:.3f}", vats->mode.underlying(), vats->magicTimeSlowdown,
				vats->playerMagicTimeSlowdown, vats->VATSPlaybackTimer, vats->VATSCommandTimer);
		}
		text += std::format(" vatsMenu={} slowdownBefore={:.3f} resets={} playbacks={} unasked={}", OpenMenus::Open(OpenMenus::Menu::kVats), vatsClock.SlowdownBeforeVats(), vatsResets, playbacks,
			playbacksUnasked);
		if (ui) {
			text += std::format(" | menuMode={} freezeFramePause={} freezeFrameBG={} uiTimer: delta={:.5f} disabled={}", GameStop::MenuMode().value_or(0), ui->freezeFramePause,
				ui->freezeFrameMenuBG, ui->uiTimer.delta, ui->uiTimer.disableCounter);
		}
		if (main) {
			text += std::format(" freezeTime={} gameActive={}", main->freezeTime, main->gameActive);
		}
		if (const auto calendar = RE::Calendar::GetSingleton(); calendar && calendar->gameHour) {
			text += std::format(" hour={:.5f}", calendar->gameHour->value);
		}
		if (const auto setting = ShowTutorials()) {
			text += std::format(" | showTutorials={}", setting->GetBinary());
		}
		text += std::format(" | session={} | {} | {} | fastLoad: {}", HostRules::InSession(), Status(), GameClock::Describe(), FastLoad::Describe());
		return text;
	}
}
