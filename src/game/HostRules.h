#pragma once

#include "BuildRules.h"
#include "Config.h"
#include "Protocol.h"
#include "RulesSummary.h"
#include "SessionLevel.h"
#include "Text.h"
#include "TimeScaleBook.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <vector>

// The session's rules (Protocol::SessionRules): downed and revive, what runs in real time, whose earlier building is
// shared, and whether each player loots on their own. The host's ini sets them,
// its server sends them with every welcome (the host's own game is welcomed too) and as the host changes them, and every
// game plays by the last it was told until the session ends. Out of a session nothing here applies. The conversion is free of the game, so
// it is tested; the session's copy lives in HostRules.cpp (main thread).
namespace HostRules
{
	// Whether hosting asks first to share more quests: once, of a host whose settings file is from when that was off by
	// default. Nothing to ask where the quests are shared already, or where every player has their own story.
	[[nodiscard]] inline bool AsksForMoreQuests(const Config::Settings& a_settings)
	{
		return a_settings.sharedStory && !a_settings.safeQuests && !a_settings.moreQuestsAsked;
	}

	// What a host's ini asks for, within the limits the wire allows.
	inline Protocol::SessionRules FromSettings(const Config::Settings& a_settings)
	{
		Protocol::SessionRules rules;
		constexpr auto         u16 = [](std::uint32_t a_value) { return static_cast<std::uint16_t>((std::min)(a_value, 65535u)); };
		constexpr auto         u8 = [](std::uint32_t a_value) { return static_cast<std::uint8_t>((std::min)(a_value, 255u)); };
		rules.revive = a_settings.revive;
		rules.bleedOutSeconds = u16(a_settings.bleedOutSeconds);
		const float seconds = std::isfinite(a_settings.reviveSeconds) ? a_settings.reviveSeconds : 2.0f;
		rules.helpTenths = static_cast<std::uint16_t>(std::lround(std::clamp(seconds, 0.0f, 1000.0f) * 10.0f));
		rules.reviveHealth = u8(a_settings.reviveHealth);
		rules.maxRevives = u8(a_settings.maxRevives);
		rules.reviveWindowMinutes = u16(a_settings.reviveWindowMinutes);
		rules.downCooldownSeconds = u16(a_settings.reviveCooldownSeconds);
		rules.reviveOutsideCombat = a_settings.reviveOutOfCombat;
		rules.downedCrawl = a_settings.downedCrawl;
		rules.realTimeVats = a_settings.realTimeVats;
		rules.shareGuestBuilds = a_settings.shareGuestBuilds;
		rules.sharedStorage = a_settings.sharedStorage;
		rules.storageGear = a_settings.sharedStorageGear;
		rules.sharedWorkshop = a_settings.sharedWorkshop;
		rules.sharedWorkshopEdit = a_settings.sharedWorkshopEdit;
		rules.containerGifts = a_settings.containerGifts;
		rules.saveOnDown = a_settings.saveOnDown;
		rules.npcLevel = static_cast<Protocol::NpcLevelRule>(a_settings.npcLevel);
		rules.legendary = static_cast<Protocol::LegendaryRule>(a_settings.legendary);
		rules.quests = a_settings.safeQuests ? Protocol::QuestRule::kSafe : Protocol::QuestRule::kStory;
		rules.catchUpXp = a_settings.catchUpXp;
		rules.groupDifficulty = a_settings.groupDifficulty;
		rules.perPlayerLoot = a_settings.perPlayerLoot;  // the host's: a friend's own bPerPlayerLoot never reaches the session
		rules.creatureKillMoves = a_settings.creatureKillMoves;
		rules.whoBuilds = static_cast<Protocol::BuildRule>(a_settings.whoBuilds);
		rules.groupRestart = a_settings.groupRestart;
		return rules.Clamped();
	}

	// What of a host's settings goes to its running session (Protocol::LiveRules).
	inline Protocol::LiveRules LiveFrom(const Config::Settings& a_settings)
	{
		Protocol::LiveRules live;
		live.rules = FromSettings(a_settings);
		live.friendlyFire = a_settings.friendlyFire;
		live.sharedRadio = a_settings.sharedRadio;
		live.groupVatsSpeed = TimeScaleBook::GroupSpeed(a_settings.groupVatsSlowdown, a_settings.groupVatsSpeed);
		live.maxPlayers = static_cast<std::uint8_t>(std::clamp<std::size_t>(a_settings.maxPlayers, 1, 255));
		live.saveSession = a_settings.saveSession;
		return live;
	}

	// One line for the log and the dev channel.
	inline std::string Describe(const Protocol::SessionRules& a_rules)
	{
		return std::format("revive={} bleedOut={}s help={:.1f}s health={}% maxRevives={} window={} cooldown={}s outOfCombat={} crawl={} realTimeVats={} shareGuestBuilds={} sharedStorage={} storageGear={} sharedWorkshop={} sharedWorkshopEdit={} containerGifts={} saveOnDown={} npcLevel={} legendary={} quests={} catchUpXp={}% groupDifficulty={}% perPlayerLoot={} creatureKillMoves={} whoBuilds={} groupRestart={}",
			a_rules.revive, a_rules.bleedOutSeconds, a_rules.helpTenths / 10.0, a_rules.reviveHealth, a_rules.maxRevives,
			a_rules.reviveWindowMinutes ? std::format("{}min", a_rules.reviveWindowMinutes) : std::string{ "fight" }, a_rules.downCooldownSeconds,
			a_rules.reviveOutsideCombat, a_rules.downedCrawl, a_rules.realTimeVats, a_rules.shareGuestBuilds, a_rules.sharedStorage, a_rules.storageGear, a_rules.sharedWorkshop, a_rules.sharedWorkshopEdit, a_rules.containerGifts, a_rules.saveOnDown, SessionLevel::Name(a_rules.npcLevel), SessionLevel::Name(a_rules.legendary),
			a_rules.quests == Protocol::QuestRule::kSafe ? "safe" : "story", a_rules.catchUpXp, a_rules.groupDifficulty, a_rules.perPlayerLoot, a_rules.creatureKillMoves, BuildRules::Name(a_rules.whoBuilds), a_rules.groupRestart);
	}

	// What a player reads of the rules for being down and of per-player loot, in their language: "Host's rules: 3 revives
	// per fight, 30 s to bleed out". Empty with the defaults (RulesSummary).
	inline std::string Summary(const Protocol::SessionRules& a_rules)
	{
		std::string list;
		for (const auto& part : RulesSummary::Of(a_rules)) {
			std::vector<Text::Arg> args;
			for (const auto& [name, value] : part.args) {
				args.emplace_back(name, value);
			}
			list += (list.empty() ? "" : ", ") + Text::Expand(Text::Get(part.key), args);
		}
		return list.empty() ? list : Text::Format("rules.host", { { "rules", list } });
	}

	// What a friend is told once the host changed the rules as the session runs. a_before: the summary of those they knew.
	// Empty: nothing they read of the rules changed.
	inline std::string ChangeNotice(const std::string& a_before, const Protocol::SessionRules& a_now)
	{
		const auto now = Summary(a_now);
		if (now == a_before) {
			return {};
		}
		return now.empty() ? std::string{ Text::Get("rules.host_usual") } : now;  // back to the defaults: said, or the last line would stand
	}

	// The game's side (HostRules.cpp), main thread.

	// Welcomed into a_session (the server's session ID) with these rules.
	void Set(const Protocol::SessionRules& a_rules, std::uint64_t a_session);

	// The session ended (disconnected, left, stopped hosting).
	void Clear();

	// In a session (welcomed): its rules apply.
	[[nodiscard]] bool InSession();

	// The session's rules; out of a session, the defaults.
	[[nodiscard]] const Protocol::SessionRules& Get();
}
