#include "Test.h"

#include "ConfigRead.h"
#include "IniFile.h"
#include "SourceTree.h"
#include "Text.h"
#include "game/HostRules.h"
#include "game/UiSettingsRows.h"

#include <algorithm>
#include <format>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace
{
	// The English of a key, or "" if the table lacks it.
	std::string_view EnglishOf(std::string_view a_key)
	{
		const auto english = Text::English();
		const auto entry = std::ranges::find_if(english, [&](const auto& a_entry) { return a_entry.key == a_key; });
		return entry == english.end() ? std::string_view{} : entry->text;
	}

	const UiSettingsRows::Row* RowOf(std::string_view a_key)
	{
		const auto row = std::ranges::find_if(UiSettingsRows::ROWS, [&](const auto& a_row) { return a_row.key == a_key; });
		return row == UiSettingsRows::ROWS.end() ? nullptr : &*row;
	}

	// What the row of a_key shows for a_settings.
	std::string ShownOf(std::string_view a_key, const Config::Settings& a_settings)
	{
		const auto row = RowOf(a_key);
		return row ? UiSettingsRows::Shown(*row, a_settings) : std::string{ "(no row)" };
	}

	// a_settings with a_row at its option a_option.
	Config::Settings With(const UiSettingsRows::Row& a_row, std::size_t a_option, Config::Settings a_settings = {})
	{
		UiSettingsRows::Apply(a_row, a_option, a_settings);
		return a_settings;
	}

	// What the shipped settings file reads as.
	Config::Settings Shipped()
	{
		const auto root = SourceTree::Root();
		Config::Settings settings;
		if (root) {
			Config::Read(SourceTree::Read(*root / "dist" / "F4Multiplayer.ini"), settings, [](bool, const std::string&) {});
		}
		return settings;
	}

	// The phrase a row's English says of when a change takes effect.
	const char* PhraseOf(UiSettingsRows::Applies a_applies)
	{
		switch (a_applies) {
		case UiSettingsRows::Applies::kNextHosted:
			return "from the next session hosted";
		case UiSettingsRows::Applies::kNextSession:
			return "from your next session";
		case UiSettingsRows::Applies::kNextLoad:
			return "takes effect at the next load";
		case UiSettingsRows::Applies::kNextStart:
			return "from the next start of the game";
		case UiSettingsRows::Applies::kNow:
			break;
		}
		return nullptr;
	}
}

TEST("settings rows: the host's rules are on Session options and a player's own on Settings, and each says when a change applies")
{
	for (const auto& row : UiSettingsRows::ROWS) {
		const auto what = EnglishOf(row.what);
		if (what.empty() || EnglishOf(row.name).empty()) {
			Test::Fail(__FILE__, __LINE__, std::format("the setting '{}' has no English name or description", row.key));
			continue;
		}
		// What a row says of itself decides its page: one that is the host's setting is a rule of the session hosted.
		const bool saysHost = what.find("host's setting") != std::string_view::npos;
		if (saysHost != UiSettingsRows::IsHost(row.page)) {
			Test::Fail(__FILE__, __LINE__, std::format("the setting '{}' says it {} the host's setting but is on {}", row.key, saysHost ? "is" : "isn't", UiSettingsRows::IsHost(row.page) ? "Session options" : "Settings"));
		}
		// And when a change takes effect: a row the running game reads at once says nothing of later, and one that waits says so.
		for (const auto applies : { UiSettingsRows::Applies::kNextHosted, UiSettingsRows::Applies::kNextSession, UiSettingsRows::Applies::kNextStart, UiSettingsRows::Applies::kNextLoad }) {
			const bool says = what.find(PhraseOf(applies)) != std::string_view::npos;
			// Weapons and armor in shared storage go on at once, and off only as a session is hosted again: that row says both.
			const bool both = row.key == std::string_view{ "bSharedStorageGear" } && applies == UiSettingsRows::Applies::kNextHosted;
			if (says != (row.applies == applies || both)) {
				Test::Fail(__FILE__, __LINE__, std::format("the setting '{}' {} '{}'", row.key, says ? "says, but doesn't wait for," : "waits for, but doesn't say,", PhraseOf(applies)));
			}
		}
		if (UiSettingsRows::IsHost(row.page) && row.applies == UiSettingsRows::Applies::kNow) {
			CHECK(what.find("at once") != std::string_view::npos);
		}
	}
	// Every page has its name and some settings, and per-player loot is the host's (a player's own would split the loot).
	for (const auto page : UiSettingsRows::OWN_PAGES) {
		CHECK(!UiSettingsRows::IsHost(page));
		CHECK(UiSettingsRows::Count(page) > 0);
		CHECK(!EnglishOf(UiSettingsRows::PageName(page)).empty());
	}
	std::size_t total = 0;
	for (const auto page : UiSettingsRows::HOST_PAGES) {
		CHECK(UiSettingsRows::IsHost(page));
		CHECK(UiSettingsRows::Count(page) > 0);
		CHECK(!EnglishOf(UiSettingsRows::PageName(page)).empty());
		total += UiSettingsRows::Count(page);
	}
	for (const auto page : UiSettingsRows::OWN_PAGES) {
		total += UiSettingsRows::Count(page);
	}
	CHECK(total == UiSettingsRows::ROWS.size());
	// Few enough on a page for the menu to stay usable.
	for (const auto& row : UiSettingsRows::ROWS) {
		CHECK(UiSettingsRows::Count(row.page) <= 10);
	}
	const auto loot = RowOf("bPerPlayerLoot");
	REQUIRE(loot);
	CHECK(UiSettingsRows::IsHost(loot->page));
	// The way to the rules and what the page says of them have their words.
	CHECK(EnglishOf("menu.session_options") == "Session options");
	CHECK(EnglishOf("menu.session_options_what").find("session you host") != std::string_view::npos);
	CHECK(!EnglishOf("menu.session_options_joined").empty());
}

TEST("settings rows: every setting in the settings file is in the menu or on the ini-only list, so a new one can't be forgotten")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);  // run the tests from the repository or its build folder
	// Every key Config::Read knows, and every key of the shipped file.
	std::set<std::string> read;
	const auto            source = SourceTree::Read(*root / "src" / "ConfigRead.h");
	const std::regex      readKey{ R"re(key == "([A-Za-z]+)")re" };
	for (auto it = std::sregex_iterator(source.begin(), source.end(), readKey); it != std::sregex_iterator(); ++it) {
		read.insert((*it)[1].str());
	}
	CHECK(read.size() > 80);
	std::set<std::string> shipped;
	std::istringstream    file{ SourceTree::Read(*root / "dist" / "F4Multiplayer.ini") };
	const std::regex      line{ R"(^\s*([A-Za-z]+)\s*=)" };
	for (std::string text; std::getline(file, text);) {
		if (std::smatch match; std::regex_search(text, match, line)) {
			shipped.insert(match[1].str());
		}
	}
	CHECK(shipped.size() > 70);

	// Where each is: a row, a keybind, a page of its own, the ini only, or no longer read. Exactly one.
	std::map<std::string, int> places;
	for (const auto& row : UiSettingsRows::ROWS) {
		++places[row.key];
	}
	for (const auto& bind : UiSettingsRows::KEYBINDS) {
		++places[bind.key];
	}
	for (const auto& lists : { std::span<const std::string_view>{ UiSettingsRows::ELSEWHERE }, std::span<const std::string_view>{ UiSettingsRows::INI_ONLY }, std::span<const std::string_view>{ UiSettingsRows::RETIRED } }) {
		for (const auto key : lists) {
			++places[std::string{ key }];
		}
	}
	for (const auto& key : read) {
		const auto place = places.find(key);
		if (place == places.end()) {
			Test::Fail(__FILE__, __LINE__, std::format("{} is in neither the menu (UiSettingsRows::ROWS, KEYBINDS, ELSEWHERE) nor UiSettingsRows::INI_ONLY", key));
		} else if (place->second != 1) {
			Test::Fail(__FILE__, __LINE__, std::format("{} is listed {} times in UiSettingsRows", key, place->second));
		}
	}
	// No entry names a key the plugin doesn't read, and the shipped file has none it doesn't read or no longer reads.
	for (const auto& [key, count] : places) {
		if (!read.contains(key)) {
			Test::Fail(__FILE__, __LINE__, std::format("UiSettingsRows lists {}, which Config::Read doesn't know", key));
		}
	}
	for (const auto& key : shipped) {
		CHECK(read.contains(key));
		CHECK(std::ranges::find(UiSettingsRows::RETIRED, std::string_view{ key }) == UiSettingsRows::RETIRED.end());
	}
	// The ones the issue asked for are in it: every session rule the host's ini sends is a row of Session options.
	for (const auto key : { "bRevive", "iBleedOutSeconds", "fReviveSeconds", "iReviveHealth", "iMaxRevives", "iReviveWindowMinutes", "iReviveCooldownSeconds",
			 "bReviveOutOfCombat", "bDownedCrawl", "bGroupRestart", "bRealTimeVats", "bShareGuestBuilds", "bSharedStorage", "bSharedStorageGear", "bSharedWorkshop", "bSharedWorkshopEdit",
			 "bContainerGifts", "bSaveOnDown", "sNpcLevel", "sLegendaryDifficulty", "sQuests", "iCatchUpXp", "iGroupDifficulty", "bPerPlayerLoot", "sWhoBuilds" }) {
		const auto row = RowOf(key);
		CHECK(row && UiSettingsRows::IsHost(row->page));
	}
}

TEST("settings rows: 6 players or more are told what the host's line has to carry, and only the players' row says it")
{
	Config::Settings settings;
	for (const auto& row : UiSettingsRows::ROWS) {
		for (const std::size_t players : { 1, 2, 4, 5, 6, 7, 8, 20 }) {
			settings.maxPlayers = players;
			const std::string_view what = UiSettingsRows::What(row, settings);
			const bool             big = std::string_view{ row.key } == "iMaxPlayers" && players >= 6;
			CHECK(what == (big ? std::string_view{ "menu.max_players_what_big" } : std::string_view{ row.what }));
			// It says all the plain line does, and the number.
			if (big) {
				CHECK(EnglishOf(what.data()).starts_with(EnglishOf(row.what)));
				CHECK(EnglishOf(what.data()).find("10 Mbit/s") != std::string_view::npos);
			}
		}
	}
}

TEST("settings rows: every value a row offers reads back as itself, with no complaint and nothing else moved")
{
	std::set<std::string> keys;
	std::set<std::string> names;
	const Config::Settings defaults{};
	for (const auto& row : UiSettingsRows::ROWS) {
		CHECK(keys.insert(row.key).second);
		CHECK(names.insert(row.name).second);
		REQUIRE(row.options.size() >= 2);
		for (std::size_t i = 0; i < row.options.size(); ++i) {
			const auto& option = row.options[i];
			bool        warned = false;
			auto        settings = defaults;
			UiSettingsRows::Apply(row, i, settings, &warned);
			if (warned) {
				Test::Fail(__FILE__, __LINE__, std::format("{} = {} is not a value the ini takes", row.key, option.value));
			}
			// Set, it is the option shown: no limit of the ini's moved it onto another, or off every option.
			if (UiSettingsRows::Current(row, settings) != i) {
				Test::Fail(__FILE__, __LINE__, std::format("{} = {} reads back as another value", row.key, option.value));
			}
			if (row.now) {
				CHECK(row.now(settings) == option.value);
			}
			// Each option is a value of its own.
			for (std::size_t j = 0; j < row.options.size(); ++j) {
				CHECK((j == i) == (With(row, j, settings) == settings));
			}
			// And moves only its own setting: every other row shows what it showed.
			for (const auto& other : UiSettingsRows::ROWS) {
				if (&other != &row && UiSettingsRows::Current(other, settings) != UiSettingsRows::Current(other, defaults)) {
					Test::Fail(__FILE__, __LINE__, std::format("{} = {} moves {} too", row.key, option.value, other.key));
				}
			}
			// What it shows has its words.
			if (option.label) {
				CHECK(!EnglishOf(option.label).empty());
			}
			CHECK(!UiSettingsRows::Label(row, option).empty());
		}
		// A row of numbers can show a value the ini holds that no option has; the rest are all options.
		if (row.unit) {
			CHECK(EnglishOf(row.unit).find("{n}") != std::string_view::npos);
			CHECK(row.now != nullptr);
		}
		// The defaults, the plugin's and the shipped file's, are among the options.
		CHECK(UiSettingsRows::Current(row, defaults).has_value());
		CHECK(UiSettingsRows::Current(row, Shipped()).has_value());
		// Two values flip with a press; a press past the last goes back to the first.
		const auto current = *UiSettingsRows::Current(row, defaults);
		CHECK(UiSettingsRows::Next(row, defaults) == (current + 1) % row.options.size());
	}
}

TEST("settings rows: the values a row shows, a player's own value from the ini included")
{
	Config::Settings settings;
	const auto       shown = [&](std::string_view a_key) { return ShownOf(a_key, settings); };
	CHECK(shown("bFriendlyFire") == "Off");
	CHECK(shown("sStory") == "On");
	CHECK(shown("iBleedOutSeconds") == "45 s");
	CHECK(shown("fReviveSeconds") == "2 s");
	CHECK(shown("iReviveHealth") == "30%");
	CHECK(shown("iMaxRevives") == "No limit");
	CHECK(shown("iReviveWindowMinutes") == "Per fight");
	CHECK(shown("fXpShare") == "50%");
	CHECK(shown("fGroupVatsSpeed") == "30%");
	CHECK(shown("fVoiceRange") == "60 m");
	CHECK(shown("fFriendsOnMapScale") == "x1");
	CHECK(shown("sNpcLevel") == "Average");
	CHECK(shown("sLegendaryDifficulty") == "Average");
	CHECK(shown("iMaxPlayers") == "4");
	CHECK(shown("sPlayerName") == "Steam name");
	CHECK(shown("sLanguage") == "The game's language");

	// A value the menu doesn't offer, written in the ini by hand: shown as it is, in the row's unit.
	settings.bleedOutSeconds = 50;
	settings.xpShare = 0.33f;
	settings.groupVatsSpeed = 0.05f;
	settings.friendsOnMapScale = 1.6f;
	settings.playerName = "Sam";
	settings.language = "zh";
	settings.maxPlayers = 12;
	CHECK(shown("iBleedOutSeconds") == "50 s");
	CHECK(shown("fXpShare") == "33%");
	CHECK(shown("fGroupVatsSpeed") == "5%");
	CHECK(shown("fFriendsOnMapScale") == "x1.6");
	CHECK(shown("sPlayerName") == "Sam");
	CHECK(shown("sLanguage") == "zh");
	CHECK(shown("iMaxPlayers") == "12");
	// Such a value moves to the first option with a press.
	const auto bleed = RowOf("iBleedOutSeconds");
	REQUIRE(bleed);
	CHECK(!UiSettingsRows::Current(*bleed, settings));
	CHECK(UiSettingsRows::Next(*bleed, settings) == 0);

	// The menu sets what the ini's line would: its limits too, so an option never asks for more than the ini allows.
	const auto help = RowOf("fReviveSeconds");
	REQUIRE(help);
	Config::Settings read;
	Config::Read("fReviveSeconds = 0.1\nfXpShare = 3\nfGroupVatsSpeed = 0\nfFriendsOnMapScale = 9\n", read, [](bool, const std::string&) {});
	CHECK(read.reviveSeconds == 0.5f);
	CHECK(read.xpShare == 1.0f);
	CHECK(read.groupVatsSpeed == 0.05f);
	CHECK(read.friendsOnMapScale == 3.0f);
	CHECK(UiSettingsRows::Shown(*help, read) == "0.5 s");
	CHECK(ShownOf("fXpShare", read) == "100%");
	CHECK(ShownOf("fGroupVatsSpeed", read) == "5%");
	CHECK(ShownOf("fFriendsOnMapScale", read) == "x3");
}

TEST("settings rows: every value of a session rule reaches the session as a rule of its own, none clamped onto another")
{
	// The rules the welcome carries (HostRules::FromSettings); the rest the host's server takes itself as it starts (Session::Host).
	const std::set<std::string_view> notInWelcome = { "iMaxPlayers", "bSaveSession", "sStory", "bFriendlyFire", "bGroupVatsSlowdown", "fGroupVatsSpeed", "bSharedAttacks", "bShareModQuests", "bSharedRadio" };
	for (const auto& row : UiSettingsRows::ROWS) {
		if (!UiSettingsRows::IsHost(row.page)) {
			continue;
		}
		std::vector<Protocol::SessionRules> rules;
		for (std::size_t i = 0; i < row.options.size(); ++i) {
			const auto sent = HostRules::FromSettings(With(row, i));
			CHECK(sent == sent.Clamped());
			if (std::ranges::find(rules, sent) == rules.end()) {
				rules.push_back(sent);
			}
		}
		const std::size_t expected = notInWelcome.contains(row.key) ? 1 : row.options.size();
		if (rules.size() != expected) {
			Test::Fail(__FILE__, __LINE__, std::format("{}'s {} values make {} different session rules, not {}", row.key, row.options.size(), rules.size(), expected));
		}
	}
	// A player's own setting never changes the rules a host sends.
	for (const auto& row : UiSettingsRows::ROWS) {
		if (UiSettingsRows::IsHost(row.page)) {
			continue;
		}
		for (std::size_t i = 0; i < row.options.size(); ++i) {
			CHECK(HostRules::FromSettings(With(row, i)) == HostRules::FromSettings({}));
		}
	}
}

TEST("settings rows: the keybinds are each their own key's")
{
	std::set<std::string> keys;
	for (const auto& bind : UiSettingsRows::KEYBINDS) {
		CHECK(keys.insert(bind.key).second);
		CHECK(!EnglishOf(bind.name).empty());
		// The key named is the setting it changes.
		Config::Settings settings;
		Config::Read(std::format("{} = 7A\n", bind.key), settings, [](bool, const std::string&) {});
		CHECK(settings.*bind.value == 0x7Au);
	}
}

TEST("settings rows: a name typed into the ini stays a value of the name row, reachable after a press")
{
	const auto name = RowOf("sPlayerName");
	REQUIRE(name);
	CHECK(name->applies == UiSettingsRows::Applies::kNow);
	Config::Settings settings;
	settings.playerName = "Sam";
	CHECK(!UiSettingsRows::Current(*name, settings));
	const auto custom = UiSettingsRows::CustomValue(*name, settings);
	CHECK(custom == "Sam");
	CHECK(UiSettingsRows::Shown(*name, settings) == "Sam");
	// A press from the custom name goes to the first built-in option, not past it.
	auto stop = UiSettingsRows::Next(*name, settings, custom);
	CHECK(stop == 0);
	UiSettingsRows::ApplyValue(*name, UiSettingsRows::ValueOf(*name, stop, custom), settings);
	CHECK(UiSettingsRows::Shown(*name, settings) == "Character's name");
	CHECK(UiSettingsRows::CustomValue(*name, settings).empty());
	// The name is kept as one more stop: character, Steam name, then the name again, then round.
	stop = UiSettingsRows::Next(*name, settings, custom);
	CHECK(stop == 1);
	UiSettingsRows::ApplyValue(*name, UiSettingsRows::ValueOf(*name, stop, custom), settings);
	CHECK(UiSettingsRows::Shown(*name, settings) == "Steam name");
	stop = UiSettingsRows::Next(*name, settings, custom);
	CHECK(stop == name->options.size());
	UiSettingsRows::ApplyValue(*name, UiSettingsRows::ValueOf(*name, stop, custom), settings);
	CHECK(settings.playerName == "Sam");
	CHECK(UiSettingsRows::Shown(*name, settings) == "Sam");
	CHECK(UiSettingsRows::Next(*name, settings, custom) == 0);
	// With no name of its own, a row flips between its options only.
	Config::Settings plain;
	CHECK(UiSettingsRows::Next(*name, plain) == 0);  // the default is the Steam name, the last option
}

TEST("settings rows: the two [beta] switches are rows of the player's own, off by default, and say what they are")
{
	// The counts the tables hold: the two beta rows came off the ini-only list (bQuestClassifierShadow) or are new
	// (bEngineMovement), and nothing else moved. The ini-only keys added since: the engine trace's sEngineTrace (#948) and bChainHooks (#1002).
	CHECK(UiSettingsRows::ROWS.size() == 68u);  // and bSharedStorageGear, bTextChat (Voice), bForceSteamRelay (Game), the radio's, bCreatureKillMoves, sWhoBuilds and bGroupRestart, new ones
	CHECK(UiSettingsRows::INI_ONLY.size() == 23u);  // and bSharedStorageChosen with shared storage's default, and sEngineTrace came on it with the engine trace, bChainHooks with hook chaining, bPingHintShown with the ping hint, bMoreQuestsAsked with its question
	CHECK(UiSettingsRows::Count(UiSettingsRows::Page::kSeeing) == 8u);
	CHECK(UiSettingsRows::Count(UiSettingsRows::Page::kGame) == 6u);
	for (const auto key : { std::string_view{ "bEngineMovement" }, std::string_view{ "bQuestClassifierShadow" } }) {
		CHECK(std::ranges::find(UiSettingsRows::INI_ONLY, key) == UiSettingsRows::INI_ONLY.end());
	}

	const auto movement = RowOf("bEngineMovement");
	const auto classifier = RowOf("bQuestClassifierShadow");
	REQUIRE(movement);
	REQUIRE(classifier);
	for (const auto* row : { movement, classifier }) {
		// A player's own: a session needs no two players to match, and the host's rules are as they were.
		CHECK(!UiSettingsRows::IsHost(row->page));
		CHECK(row->options.size() == 2u);
		CHECK(EnglishOf(row->name).starts_with("[beta] "));
		CHECK(EnglishOf(row->what).starts_with("experimental: "));
		CHECK(EnglishOf(row->what).find('\n') == std::string_view::npos);  // one line
		// Off by default, in the plugin and in the shipped file.
		CHECK(ShownOf(row->key, {}) == "Off");
		CHECK(ShownOf(row->key, Shipped()) == "Off");
	}
	// The movement mode switches at once, and is only how this game draws others.
	CHECK(movement->page == UiSettingsRows::Page::kSeeing);
	CHECK(movement->applies == UiSettingsRows::Applies::kNow);
	CHECK(EnglishOf(movement->name) == "[beta] New movement for other players");
	CHECK(EnglishOf(movement->what).find("only how your game shows them") != std::string_view::npos);
	CHECK(EnglishOf(movement->what).find("friends needn't turn it on") != std::string_view::npos);
	// The classifier is its shadow mode: it logs, applies nothing, and starts at a game loaded.
	CHECK(classifier->page == UiSettingsRows::Page::kGame);
	CHECK(classifier->applies == UiSettingsRows::Applies::kNextLoad);
	CHECK(EnglishOf(classifier->name) == "[beta] Quest classifier");
	CHECK(EnglishOf(classifier->what).find("logs its verdicts; changes nothing yet") != std::string_view::npos);
	CHECK(EnglishOf(classifier->what).find("takes effect at the next load") != std::string_view::npos);

	// A press flips each, and sets only its own setting.
	Config::Settings settings;
	const auto       on = UiSettingsRows::Next(*movement, settings);
	UiSettingsRows::Apply(*movement, on, settings);
	CHECK(settings.engineMovement);
	CHECK(!settings.questClassifierShadow);
	CHECK(ShownOf("bEngineMovement", settings) == "On");
	UiSettingsRows::Apply(*classifier, UiSettingsRows::Next(*classifier, settings), settings);
	CHECK(settings.questClassifierShadow);
	auto expected = Config::Settings{};
	expected.engineMovement = true;
	expected.questClassifierShadow = true;
	CHECK(settings == expected);
}

TEST("settings rows: the [beta] switches go to the ini as the menu saves them and read back from it")
{
	// The shipped file as a player's (each beta key there, off), changed as the menu's save changes it (Config::Write:
	// IniFile::SaveValue rewrites the key's line with SetValue), then read as the next start reads it.
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto shipped = SourceTree::Read(*root / "dist" / "F4Multiplayer.ini");
	const auto read = [](const std::string& a_text) {
		Config::Settings settings;
		bool             warned = false;
		Config::Read(a_text, settings, [&](bool a_warn, const std::string&) { warned = warned || a_warn; });
		CHECK(!warned);
		return settings;
	};
	const auto base = read(shipped);
	CHECK(!base.engineMovement);
	CHECK(!base.questClassifierShadow);
	for (const auto key : { "bEngineMovement", "bQuestClassifierShadow" }) {
		const auto row = RowOf(key);
		REQUIRE(row);
		for (std::size_t i = 0; i < row->options.size(); ++i) {
			const auto text = IniFile::SetValue(shipped, row->key, row->options[i].value);
			const auto back = read(text);
			CHECK(UiSettingsRows::Current(*row, back) == i);
			// Only that line changed: every other row reads as the shipped file has it.
			for (const auto& other : UiSettingsRows::ROWS) {
				if (&other != row) {
					CHECK(UiSettingsRows::Current(other, back) == UiSettingsRows::Current(other, base));
				}
			}
			// And the menu's own setting of it is the same settings.
			CHECK(back == With(*row, i, base));
		}
		// A player's file from before the switch had a row (no line for it) gets the line, and it holds.
		const auto without = IniFile::SetValue("bFriendlyFire = false\r\n", row->key, "true");
		CHECK(without == std::format("bFriendlyFire = false\r\n{} = true\r\n", key));
		CHECK(UiSettingsRows::Shown(*row, read(without)) == "On");
	}
}

TEST("settings rows: the developer HUD's key works only while no other hotkey has it, chat and hugs too")
{
	constexpr auto   HUD = &Config::Settings::keyDevHud;
	Config::Settings settings;
	CHECK(!UiSettingsRows::SharedKey(settings, HUD));  // as the mod comes
	for (const auto& bind : UiSettingsRows::KEYBINDS) {
		if (bind.value == HUD) {
			continue;
		}
		auto other = settings;
		other.*(bind.value) = other.*HUD;
		CHECK(UiSettingsRows::SharedKey(other, HUD));
	}
	settings.keyDevHud = 0;  // off, as another key may be
	settings.keyChat = 0;
	CHECK(!UiSettingsRows::SharedKey(settings, HUD));
}
