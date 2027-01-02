// The session's rules (Protocol::SessionRules) as the host's ini sets them (src/game/HostRules.h), VATS in
// real time by them (src/game/RealTimeVats.h), and the tutorial hints held off in a session (src/Background.h).

#include "Test.h"

#include "Background.h"
#include "ConfigRead.h"
#include "RulesSummary.h"
#include "Text.h"
#include "game/DownRules.h"
#include "game/HostRules.h"
#include "game/RealTimeVats.h"

#include <algorithm>
#include <vector>

namespace
{
	// What a settings file with none of the keys hosts with: the session's defaults, but for the quests. A file from before
	// "More quests" was the default goes on as it was until its host is asked (HostRules::AsksForMoreQuests).
	Protocol::SessionRules KeylessRules()
	{
		Protocol::SessionRules rules;
		rules.quests = Protocol::QuestRule::kStory;
		rules.sharedStorage = true;  // a game that hosts; a dedicated server has none (Protocol's own default)
		rules.storageGear = true;    // the same (0.48.0)
		return rules;
	}
}

TEST("session rules: an ini with none of the keys hosts with the defaults, which are the mod's behaviour before rules")
{
	const Config::Settings settings;
	const auto             rules = HostRules::FromSettings(settings);
	CHECK(rules == KeylessRules());
	CHECK(rules.revive);
	CHECK(rules.bleedOutSeconds == 45);
	CHECK(rules.helpTenths == 20);
	CHECK(rules.reviveHealth == 30);
	CHECK(rules.maxRevives == 0);
	CHECK(rules.reviveWindowMinutes == 0);
	CHECK(rules.downCooldownSeconds == 0);
	CHECK(!rules.reviveOutsideCombat);
	CHECK(rules.downedCrawl);  // on by default since 0.49.3, unless the host turns it off
	CHECK(rules.realTimeVats);
	CHECK(!rules.shareGuestBuilds);  // a guest's earlier building stays in their own game
	CHECK(rules.sharedStorage);      // one copy of storage for everyone (0.45.0), unless the host turns it off
	CHECK(rules.containerGifts);     // a weapon put in a chest (one built too) is given to whoever takes it first (0.30.0)
	CHECK(!rules.saveOnDown);        // no autosave on going down, as in 0.9.2
	CHECK(rules.sharedWorkshop);     // a friend's build at the host's settlement is the host's piece (0.17.0), unless the host turns it off
	CHECK(rules.sharedWorkshopEdit); // ...and friends may scrap the host's pieces there, unless the host turns that off
	CHECK(!rules.perPlayerLoot);     // the loot is the session's, as before bPerPlayerLoot
}

TEST("session rules: the host's bSharedWorkshopEdit is on by default and off by its key, and the welcome carries it")
{
	Config::Settings settings;
	CHECK(settings.sharedWorkshopEdit);
	settings.sharedWorkshopEdit = false;
	const auto off = HostRules::FromSettings(settings);
	CHECK(!off.sharedWorkshopEdit);
	CHECK(off.sharedWorkshop);  // its own switch: building and wiring stay shared
	CHECK(HostRules::Describe(off).find("sharedWorkshopEdit=false") != std::string::npos);
	for (const bool on : { true, false }) {
		Protocol::Welcome welcome;
		welcome.rules.sharedWorkshopEdit = on;
		const auto back = Protocol::DecodeWelcome(Protocol::Encode(welcome));
		REQUIRE(back);
		CHECK(back->rules.sharedWorkshopEdit == on);
	}
}

TEST("session rules: the host's sWhoBuilds is everyone by default, each value goes by its key, a wrong one changes nothing, and a joiner's right waits for the server's word")
{
	Config::Settings settings;
	CHECK(HostRules::FromSettings(settings).whoBuilds == Protocol::BuildRule::kEveryone);
	int        warned = 0;
	const auto read = [&](const std::string& a_line) { Config::Read(a_line, settings, [&](bool a_warn, const std::string&) { warned += a_warn; }); };
	for (const auto rule : { Protocol::BuildRule::kChosen, Protocol::BuildRule::kHostOnly, Protocol::BuildRule::kEveryone, Protocol::BuildRule::kChosen }) {
		read(std::format("sWhoBuilds = {}\n", BuildRules::Name(rule)));
		const auto rules = HostRules::FromSettings(settings);
		CHECK(rules.whoBuilds == rule);
		CHECK(HostRules::Describe(rules).find(std::format("whoBuilds={}", BuildRules::Name(rule))) != std::string::npos);
	}
	CHECK(warned == 0);
	read("sWhoBuilds = friends\n");
	CHECK(warned == 1);
	CHECK(HostRules::FromSettings(settings).whoBuilds == Protocol::BuildRule::kChosen);
	read("sWhoBuilds = HOST\n");
	CHECK(HostRules::FromSettings(settings).whoBuilds == Protocol::BuildRule::kHostOnly);

	for (const auto rule : { Protocol::BuildRule::kEveryone, Protocol::BuildRule::kChosen, Protocol::BuildRule::kHostOnly }) {
		CHECK(BuildRules::AtWelcome(rule, 1, 1));  // the host's own game
		CHECK(BuildRules::AtWelcome(rule, 1, 2) == (rule == Protocol::BuildRule::kEveryone));
		CHECK(BuildRules::AtWelcome(rule, 0, 2) == (rule == Protocol::BuildRule::kEveryone));  // a dedicated server
	}
}

TEST("session rules: the host's bSharedWorkshop is on by default and off by its key, and the welcome carries it")
{
	Config::Settings settings;
	CHECK(settings.sharedWorkshop);
	settings.sharedWorkshop = false;
	const auto off = HostRules::FromSettings(settings);
	CHECK(!off.sharedWorkshop);
	CHECK(HostRules::Describe(off).find("sharedWorkshop=false") != std::string::npos);
	for (const bool on : { true, false }) {
		Protocol::Welcome welcome;
		welcome.rules.sharedWorkshop = on;
		const auto back = Protocol::DecodeWelcome(Protocol::Encode(welcome));
		REQUIRE(back);
		CHECK(back->rules.sharedWorkshop == on);
	}
}

TEST("session rules: the host's bSaveOnDown makes an autosave on going down part of the downed rules, and the summary says so")
{
	Text::Use("en", {});
	Config::Settings settings;
	CHECK(!DownRules::Rules::From(HostRules::FromSettings(settings)).saveOnDown);
	settings.saveOnDown = true;
	const auto rules = HostRules::FromSettings(settings);
	CHECK(rules.saveOnDown);
	CHECK(DownRules::Rules::From(rules).saveOnDown);
	CHECK(HostRules::Describe(rules).find("saveOnDown=true") != std::string::npos);
	CHECK(HostRules::Summary(rules) == "Host's rules: an autosave when you go down");
	// With revives off nobody goes down: said alone, as before.
	auto off = rules;
	off.revive = false;
	CHECK(HostRules::Summary(off) == "Host's rules: no revives, a lethal hit kills");
}

TEST("session rules: crawling while down is on by default, and the host's bDownedCrawl turns it off for the downed rules")
{
	Config::Settings settings;
	CHECK(HostRules::FromSettings(settings).downedCrawl);
	CHECK(DownRules::Rules::From(HostRules::FromSettings(settings)).crawl);
	settings.downedCrawl = false;
	const auto rules = HostRules::FromSettings(settings);
	CHECK(!rules.downedCrawl);
	CHECK(!DownRules::Rules::From(rules).crawl);
	CHECK(HostRules::Describe(rules).find("crawl=false") != std::string::npos);
}

TEST("session rules: crawling while down is turned on once in an older settings file, and a host who turned it off keeps it off")
{
	struct Loaded
	{
		Config::Settings settings;
		bool             turnedOn = false;
	};
	const auto load = [](std::string_view a_text) {
		Loaded loaded;
		Config::Read(a_text, loaded.settings, [](bool, const std::string&) {});
		loaded.turnedOn = Config::SettleCrawl(loaded.settings);
		return loaded;
	};
	const auto fresh = load("bDownedCrawl = true\nbDownedCrawlChosen = true\n");
	CHECK(fresh.settings.downedCrawl);
	CHECK(!fresh.turnedOn);
	// The old default written out, with the key an update appends and without it (a read-only file).
	for (const auto text : { "bDownedCrawl = false\nbDownedCrawlChosen = false\n", "bDownedCrawl = false\n" }) {
		const auto older = load(text);
		CHECK(older.settings.downedCrawl);
		CHECK(older.turnedOn);
		CHECK(HostRules::FromSettings(older.settings).downedCrawl);
	}
	// Turned on by hand before the update.
	const auto had = load("bDownedCrawl = true\nbDownedCrawlChosen = false\n");
	CHECK(had.settings.downedCrawl);
	CHECK(!had.turnedOn);
	// Turned off since: it stays off, at every start.
	const auto off = load("bDownedCrawl = false\nbDownedCrawlChosen = true\n");
	CHECK(!off.settings.downedCrawl);
	CHECK(!off.turnedOn);
	CHECK(!HostRules::FromSettings(off.settings).downedCrawl);
}

TEST("session rules: the host's keys each set their rule, within the limits")
{
	Config::Settings settings;
	settings.revive = false;
	settings.bleedOutSeconds = 120;
	settings.reviveSeconds = 3.5f;
	settings.reviveHealth = 50;
	settings.maxRevives = 3;
	settings.reviveWindowMinutes = 20;
	settings.reviveCooldownSeconds = 90;
	settings.reviveOutOfCombat = true;
	settings.realTimeVats = false;
	settings.shareGuestBuilds = true;
	settings.sharedStorage = true;
	settings.containerGifts = true;
	settings.catchUpXp = 25;
	settings.groupDifficulty = 50;
	const auto rules = HostRules::FromSettings(settings);
	CHECK(!rules.revive);
	CHECK(rules.catchUpXp == 25);
	CHECK(rules.groupDifficulty == 50);
	CHECK(HostRules::Describe(rules).find("catchUpXp=25%") != std::string::npos);
	CHECK(HostRules::Describe(rules).find("groupDifficulty=50%") != std::string::npos);
	// The defaults: catch-up on, modestly; group difficulty off.
	CHECK(HostRules::FromSettings(Config::Settings{}).catchUpXp == 10);
	CHECK(HostRules::FromSettings(Config::Settings{}).groupDifficulty == 0);
	CHECK(HostRules::FromSettings(Config::Settings{}).containerGifts);  // on by default since 0.30.0
	CHECK(rules.bleedOutSeconds == 120);
	CHECK(rules.helpTenths == 35);
	CHECK(rules.reviveHealth == 50);
	CHECK(rules.maxRevives == 3);
	CHECK(rules.reviveWindowMinutes == 20);
	CHECK(rules.downCooldownSeconds == 90);
	CHECK(rules.reviveOutsideCombat);
	CHECK(!rules.realTimeVats);
	CHECK(rules.shareGuestBuilds);
	CHECK(rules.sharedStorage);
	CHECK(rules.containerGifts);
	CHECK(HostRules::Describe(rules).find("sharedStorage=true") != std::string::npos);
	CHECK(HostRules::Describe(rules).find("containerGifts=true") != std::string::npos);

	settings.bleedOutSeconds = 1;
	settings.reviveHealth = 400;
	settings.maxRevives = 1000;
	settings.reviveWindowMinutes = 100000;
	settings.reviveCooldownSeconds = 100000;
	const auto wild = HostRules::FromSettings(settings);
	CHECK(wild.bleedOutSeconds == Protocol::SessionRules::MIN_BLEED_OUT);
	CHECK(wild.reviveHealth == 100);
	CHECK(wild.maxRevives == 255);
	CHECK(wild.reviveWindowMinutes == Protocol::SessionRules::MAX_REVIVE_WINDOW);
	CHECK(wild.downCooldownSeconds == Protocol::SessionRules::MAX_DOWN_COOLDOWN);
	CHECK(!HostRules::Describe(wild).empty());
}

TEST("session rules: default rules have no summary")
{
	Text::Use("en", {});
	CHECK(RulesSummary::Of(Protocol::SessionRules{}).empty());
	CHECK(HostRules::Summary(Protocol::SessionRules{}).empty());
	// VATS is not a rule for being down; a window with no limit limits nothing.
	Protocol::SessionRules quiet;
	quiet.realTimeVats = false;
	quiet.reviveWindowMinutes = 10;
	CHECK(RulesSummary::Of(quiet).empty());
}

TEST("session rules: a revive limit per fight is summarised as revives per fight")
{
	Text::Use("en", {});
	Protocol::SessionRules rules;
	rules.maxRevives = 3;
	const std::vector<RulesSummary::Part> fight{ { "rules.revives_fight", { { "n", "3" } } } };
	CHECK(RulesSummary::Of(rules) == fight);
	CHECK(HostRules::Summary(rules) == "Host's rules: revive limit 3 per fight");
	rules.reviveWindowMinutes = 10;
	const std::vector<RulesSummary::Part> window{ { "rules.revives_window", { { "n", "3" }, { "minutes", "10" } } } };
	CHECK(RulesSummary::Of(rules) == window);
}

TEST("session rules: revive off is summarised alone")
{
	Text::Use("en", {});
	Protocol::SessionRules rules;
	rules.revive = false;
	rules.maxRevives = 3;
	rules.bleedOutSeconds = 20;
	rules.reviveOutsideCombat = true;
	const std::vector<RulesSummary::Part> off{ { "rules.revive_off", {} } };
	CHECK(RulesSummary::Of(rules) == off);
	CHECK(HostRules::Summary(rules) == "Host's rules: no revives, a lethal hit kills");
}

TEST("session rules: every rule that differs is in the summary, in order, within the limits, each in the English table")
{
	Text::Use("en", {});
	Protocol::SessionRules rules;
	rules.maxRevives = 1;
	rules.reviveWindowMinutes = 10;
	rules.bleedOutSeconds = 20;
	rules.helpTenths = 25;
	rules.reviveHealth = 10;
	rules.downCooldownSeconds = 5;
	rules.reviveOutsideCombat = true;
	CHECK(HostRules::Summary(rules) == "Host's rules: revive limit 1 per 10 min, 20 s to bleed out, 2.5 s to help a friend up, up with 10% health, "
	                                   "a lethal hit within 5 s of a revive kills, no helping up during a fight");
	for (const auto& part : RulesSummary::Of(rules)) {
		CHECK(std::ranges::any_of(Text::English(), [&](const auto& a_entry) { return a_entry.key == part.key; }));
	}
	// Whole seconds show no tenths; what the wire could carry beyond the limits is told as it applies.
	Protocol::SessionRules wild;
	wild.helpTenths = 50;
	wild.bleedOutSeconds = 1;
	CHECK(HostRules::Summary(wild) == "Host's rules: 5 s to bleed out, 5 s to help a friend up");
}

TEST("session rules: VATS runs at full speed in a session with the rule on, but Jet's slow motion stays")
{
	CHECK(RealTimeVats::TimeMultiplier(true, true, true, 0.04f, 0.0f) == 1.0f);   // aiming (the game's 0.04)
	CHECK(RealTimeVats::TimeMultiplier(true, true, true, 0.001f, 0.0f) == 1.0f);  // a shot playing out
	CHECK(RealTimeVats::TimeMultiplier(true, true, true, 1.0f, 0.0f) < 0.0f);     // already: nothing to do
	CHECK(RealTimeVats::TimeMultiplier(true, true, true, 0.04f, 0.5f) < 0.0f);    // on Jet
	CHECK(RealTimeVats::TimeMultiplier(true, true, false, 0.5f, 0.0f) < 0.0f);    // no VATS: the console's sgtm, a bow
	CHECK(RealTimeVats::TimeMultiplier(true, false, true, 0.04f, 0.0f) < 0.0f);   // the host keeps the slow motion
	CHECK(RealTimeVats::TimeMultiplier(false, true, true, 0.04f, 0.0f) < 0.0f);   // alone
}

TEST("session rules: VATS's own slowdown is not taken for Jet; the one from before VATS came up is")
{
	// The game slows VATS's aiming through the same "magic" slowdown as Jet (0.04 while aiming).
	RealTimeVats::Clock clock;
	CHECK(clock.Frame(true, true, false, 1.0f, 0.0f) < 0.0f);     // walking about
	CHECK(clock.Frame(true, true, true, 0.04f, 0.04f) == 1.0f);   // VATS up: its own slowdown, set back
	CHECK(clock.Frame(true, true, true, 0.04f, 0.04f) == 1.0f);   // and every frame it comes back
	CHECK(clock.Frame(true, true, true, 1.0f, 0.04f) < 0.0f);     // held at full speed: nothing to do
	CHECK(clock.Frame(true, true, false, 1.0f, 0.0f) < 0.0f);     // VATS down

	// On Jet before VATS: VATS is left slowed, as the player took it for.
	CHECK(clock.Frame(true, true, false, 0.5f, 0.5f) < 0.0f);
	CHECK(clock.SlowdownBeforeVats() == 0.5f);
	CHECK(clock.Frame(true, true, true, 0.04f, 0.04f) < 0.0f);
	// Jet worn off, then VATS again: real time.
	CHECK(clock.Frame(true, true, false, 1.0f, 0.0f) < 0.0f);
	CHECK(clock.Frame(true, true, true, 0.04f, 0.04f) == 1.0f);
}

TEST("session rules: the tutorial hints are off in a session, and the player's setting is back after it")
{
	Background::Switch tutorials{ false };
	bool               show = true;
	int                changes = 0;
	const auto         frame = [&](bool a_enabled, bool a_session) {
		if (const auto value = tutorials.Update(a_enabled, a_session, show)) {
			show = *value;
			++changes;
		}
	};
	frame(true, false);
	CHECK(show);
	frame(true, true);
	CHECK(!show);
	frame(true, true);
	CHECK(changes == 1);
	frame(true, false);
	CHECK(show);
	CHECK(changes == 2);

	// A player who had them off keeps them off, in and after a session; bHideTutorials = false leaves them alone.
	show = false;
	changes = 0;
	frame(true, true);
	frame(true, false);
	CHECK(!show);
	CHECK(changes == 0);
	show = true;
	frame(false, true);
	CHECK(show);
	CHECK(changes == 0);
}

TEST("session rules: the host's sQuests is the session's quest rule, safe shares more and story the story's only")
{
	Config::Settings settings;
	settings.safeQuests = true;
	CHECK(HostRules::FromSettings(settings).quests == Protocol::QuestRule::kSafe);
	CHECK(HostRules::Describe(HostRules::FromSettings(settings)).find("quests=safe") != std::string::npos);
	CHECK(Protocol::SessionRules{}.quests == Protocol::QuestRule::kSafe);  // the dedicated server's too
	settings.safeQuests = false;
	const auto rules = HostRules::FromSettings(settings);
	CHECK(rules.quests == Protocol::QuestRule::kStory);
	CHECK(HostRules::Describe(rules).find("quests=story") != std::string::npos);
	CHECK(!(rules == Protocol::SessionRules{}));
}

TEST("session rules: a host whose settings file is from when More quests was off is asked about it once, and nobody else is")
{
	Config::Settings settings;  // an older file, with story or without the key, and the key for having been asked missing
	CHECK(HostRules::AsksForMoreQuests(settings));
	settings.safeQuests = true;  // on already
	CHECK(!HostRules::AsksForMoreQuests(settings));
	settings.safeQuests = false;
	settings.sharedStory = false;  // each their own story: the switch does nothing
	CHECK(!HostRules::AsksForMoreQuests(settings));
	settings.sharedStory = true;
	settings.moreQuestsAsked = true;  // answered, or a new file whose host turned it off
	CHECK(!HostRules::AsksForMoreQuests(settings));
}

TEST("session rules: shared storage is on for a new file and turned on once in an older one, and a host who turned it off keeps it off")
{
	const auto load = [](std::string_view a_text) {
		Config::Settings settings;
		Config::Read(a_text, settings, [](bool, const std::string&) {});
		Config::SettleStorage(settings);
		return settings;
	};
	const auto fresh = load("bSharedStorage = true\nbSharedStorageChosen = true\n");
	CHECK(fresh.sharedStorage);
	CHECK(!fresh.sharedStorageTurnedOn);
	// The old default written out, and the key an update appends: on, and the host told as they host.
	const auto older = load("bSharedStorage = false\nbSharedStorageChosen = false\n");
	CHECK(older.sharedStorage);
	CHECK(older.sharedStorageTurnedOn);
	CHECK(HostRules::FromSettings(older).sharedStorage);
	// Read-only, so nothing could be appended: the same.
	CHECK(load("bSharedStorage = false\n").sharedStorageTurnedOn);
	// Turned on by hand before the update: nothing to tell.
	const auto had = load("bSharedStorage = true\nbSharedStorageChosen = false\n");
	CHECK(had.sharedStorage);
	CHECK(!had.sharedStorageTurnedOn);
	// Turned off since: it stays off, at every start.
	const auto off = load("bSharedStorage = false\nbSharedStorageChosen = true\n");
	CHECK(!off.sharedStorage);
	CHECK(!off.sharedStorageTurnedOn);
	CHECK(!HostRules::FromSettings(off).sharedStorage);
}

TEST("session rules: bPerPlayerLoot is the host's rule: the host's ini sets it, the welcome carries it, and a joiner's own value never does")
{
	Config::Settings host;
	CHECK(!host.perPlayerLoot);  // off unless the host says
	CHECK(HostRules::Describe(HostRules::FromSettings(host)).find("perPlayerLoot=false") != std::string::npos);
	host.perPlayerLoot = true;
	const auto rules = HostRules::FromSettings(host);
	CHECK(rules.perPlayerLoot);
	CHECK(HostRules::Describe(rules).find("perPlayerLoot=true") != std::string::npos);
	// Only it moves: every other rule is still the default.
	auto others = rules;
	others.perPlayerLoot = false;
	CHECK(others == KeylessRules());

	// What every game in the session plays by is the welcome's (WorldSync::OnWelcome takes it from there), built from the
	// host's ini alone: a joiner's own ini has no part in it (tests/LootScopeTests.cpp plays both ways through a server).
	for (const bool hostOn : { false, true }) {
		Config::Settings hostIni;
		hostIni.perPlayerLoot = hostOn;
		const auto welcome = Protocol::DecodeWelcome(Protocol::Encode(Protocol::Welcome{ 2, 7, false, true, HostRules::FromSettings(hostIni), 1 }));
		REQUIRE(welcome);
		CHECK(welcome->rules.perPlayerLoot == hostOn);
	}
}

TEST("session rules: bCreatureKillMoves is the host's rule, on unless the ini says otherwise")
{
	Config::Settings host;
	CHECK(HostRules::FromSettings(host).creatureKillMoves);
	host.creatureKillMoves = false;
	auto rules = HostRules::FromSettings(host);
	CHECK(HostRules::Describe(rules).find("creatureKillMoves=false") != std::string::npos);
	CHECK(!rules.creatureKillMoves);
	rules.creatureKillMoves = true;
	CHECK(rules == KeylessRules());
}

TEST("session rules: per-player loot is told to a joiner after the rules for being down, revive off or not")
{
	Text::Use("en", {});
	Protocol::SessionRules rules;
	rules.perPlayerLoot = true;
	const std::vector<RulesSummary::Part> loot{ { "rules.per_player_loot", {} } };
	CHECK(RulesSummary::Of(rules) == loot);
	CHECK(HostRules::Summary(rules) == "Host's rules: each player finds their own loot");
	rules.maxRevives = 2;
	CHECK(HostRules::Summary(rules) == "Host's rules: revive limit 2 per fight, each player finds their own loot");
	rules.revive = false;
	CHECK(HostRules::Summary(rules) == "Host's rules: no revives, a lethal hit kills, each player finds their own loot");
	const std::vector<RulesSummary::Part> down{ { "rules.revive_off", {} } };
	CHECK(RulesSummary::DownParts(rules) == down);
}

TEST("session rules: weapons and armor in shared storage are on unless the host turned them off, go on as the session runs and never off")
{
	Config::Settings settings;
	CHECK(HostRules::FromSettings(settings).storageGear);  // an older file, without the key
	Config::Read("bSharedStorageGear = false\n", settings, [](bool, const std::string&) {});
	CHECK(!HostRules::FromSettings(settings).storageGear);
	CHECK(HostRules::Describe(HostRules::FromSettings(settings)).contains("storageGear=false"));

	Protocol::SessionRules off, on;
	on.storageGear = true;
	CHECK(off.WithLive(on).storageGear);
	CHECK(on.WithLive(off).storageGear);
	CHECK(!off.WithLive(off).storageGear);
	auto kept = off;
	kept.gearKept = true;  // the server's word: no host's game says it, or takes it away
	CHECK(kept.WithLive(off).gearKept);
	CHECK(!off.WithLive(kept).gearKept);
	for (const auto& rules : { off, on, kept }) {
		const auto told = Protocol::DecodeSessionRules(Protocol::Encode(Protocol::SessionRulesChanged{ rules, false }));
		REQUIRE(told);
		CHECK(told->rules == rules);
	}
}
