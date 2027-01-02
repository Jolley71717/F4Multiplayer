#pragma once

#include "Config.h"
#include "ConfigRead.h"
#include "Text.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <string_view>

// The settings of the multiplayer menu (F1 › Settings): which they are, the page each is on, the values each offers and when
// a change takes effect. Settings holds the player's own, on five pages; Session options, a row of Settings, holds the rules
// of a session the player hosts (sent to everyone who joins), on four. Every key Config::Read knows is a row here, set
// elsewhere in the menu (ELSEWHERE) or left to the ini (INI_ONLY), and the tests hold it so. Kept free of the game so it can
// be tested.
namespace UiSettingsRows
{
	// The pages. The first five are the player's own (Settings), the rest the rules of a session hosted (Session options).
	enum class Page : std::uint8_t
	{
		kVoice,     // first, as the one players change most while they play
		kSeeing,    // what the player sees of friends
		kTogether,  // how the player's game treats friends
		kSharing,   // what the player's game shares (each game's own switch)
		kGame,
		kRulesSession,  // the host's: who joins, what is kept, the story
		kRulesCombat,
		kRulesDown,
		kRulesLoot,
	};
	inline constexpr std::array<Page, 5> OWN_PAGES{ Page::kVoice, Page::kSeeing, Page::kTogether, Page::kSharing, Page::kGame };
	inline constexpr std::array<Page, 4> HOST_PAGES{ Page::kRulesSession, Page::kRulesCombat, Page::kRulesDown, Page::kRulesLoot };

	[[nodiscard]] constexpr bool IsHost(Page a_page)
	{
		return a_page >= Page::kRulesSession;
	}

	// The key of a page's name.
	[[nodiscard]] constexpr const char* PageName(Page a_page)
	{
		switch (a_page) {
		case Page::kSeeing:
			return "menu.group_seeing";
		case Page::kVoice:
			return "menu.group_voice";
		case Page::kTogether:
			return "menu.group_together";
		case Page::kSharing:
			return "menu.group_sharing";
		case Page::kGame:
			return "menu.group_game";
		case Page::kRulesSession:
			return "menu.group_session";
		case Page::kRulesCombat:
			return "menu.group_combat";
		case Page::kRulesDown:
			return "menu.group_down";
		case Page::kRulesLoot:
			return "menu.group_loot";
		}
		return "menu.settings";
	}

	// When a change takes effect, which the row's own words say (the tests hold them to it).
	enum class Applies : std::uint8_t
	{
		kNow,          // the running game reads it as it goes
		kNextHosted,   // the host's server takes it as it starts: "from the next session hosted"
		kNextSession,  // read as the player joins or hosts, or as a friend's character loads: "from your next session"
		kNextStart,    // read once as the game starts: "from the next start of the game"
		kNextLoad,     // read as a game is loaded or started: "takes effect at the next load"
	};

	// One value a row offers: what the ini's line says, and what the menu shows for it (a text key's text, a name that is
	// the same in every language, or else the value in the row's unit).
	struct Option
	{
		const char* value;
		const char* label = nullptr;
		const char* literal = nullptr;
	};

	struct Row
	{
		const char*             name;  // the key of its name
		const char*             what;  // the key of what it does, with when that is (Applies) and whose (the host's)
		const char*             key;   // its ini key
		Page                    page;
		Applies                 applies;
		std::span<const Option> options;  // two: pressed, it flips; more: a page to choose from
		const char*             unit = nullptr;  // a text key with {n}: how an option with no label is shown
		int                     percent = 1;     // the ini's value times this is shown (fXpShare's 0.5 as 50%)
		// The value as the ini's line would say it, to show one no option has (a player's own in the ini); none for a row
		// whose every value is an option.
		std::string (*now)(const Config::Settings&) = nullptr;
	};

	inline constexpr std::array<Option, 2> ON_OFF{ { { "true", "menu.on" }, { "false", "menu.off" } } };
	inline constexpr std::array<Option, 2> STORY{ { { "shared", "menu.on" }, { "own", "menu.off" } } };
	inline constexpr std::array<Option, 2> QUESTS{ { { "safe", "menu.on" }, { "story", "menu.off" } } };
	inline constexpr std::array<Option, 4> NPC_LEVEL{ { { "average", "menu.level_average" }, { "highest", "menu.level_highest" }, { "host", "menu.level_host" }, { "own", "menu.level_own" } } };
	inline constexpr std::array<Option, 3> WHO_BUILDS{ { { "everyone", "menu.build_everyone" }, { "chosen", "menu.build_chosen" }, { "host", "menu.build_host" } } };
	inline constexpr std::array<Option, 3> LEGENDARY{ { { "average", "menu.level_average" }, { "host", "menu.level_host" }, { "own", "menu.level_own" } } };
	inline constexpr std::array<Option, 6> MAX_PLAYERS{ { { "2" }, { "3" }, { "4" }, { "5" }, { "6" }, { "8" } } };
	inline constexpr std::array<Option, 9> BLEED_OUT{ { { "15" }, { "30" }, { "45" }, { "60" }, { "90" }, { "120" }, { "180" }, { "300" }, { "600" } } };
	inline constexpr std::array<Option, 6> HELP_SECONDS{ { { "0.5" }, { "1" }, { "2" }, { "3" }, { "5" }, { "10" } } };
	inline constexpr std::array<Option, 6> REVIVE_HEALTH{ { { "10" }, { "20" }, { "30" }, { "50" }, { "75" }, { "100" } } };
	inline constexpr std::array<Option, 6> MAX_REVIVES{ { { "0", "menu.no_limit" }, { "1" }, { "2" }, { "3" }, { "5" }, { "10" } } };
	inline constexpr std::array<Option, 6> REVIVE_WINDOW{ { { "0", "menu.per_fight" }, { "5" }, { "10" }, { "15" }, { "30" }, { "60" } } };
	inline constexpr std::array<Option, 5> REVIVE_COOLDOWN{ { { "0", "menu.off" }, { "10" }, { "30" }, { "60" }, { "120" } } };
	inline constexpr std::array<Option, 5> GROUP_VATS_SPEED{ { { "0.05" }, { "0.1" }, { "0.2" }, { "0.3" }, { "0.5" } } };
	inline constexpr std::array<Option, 8> GROUP_DIFFICULTY{ { { "0", "menu.off" }, { "10" }, { "25" }, { "50" }, { "75" }, { "100" }, { "150" }, { "200" } } };
	inline constexpr std::array<Option, 7> CATCH_UP_XP{ { { "0", "menu.off" }, { "5" }, { "10" }, { "20" }, { "30" }, { "50" }, { "100" } } };
	inline constexpr std::array<Option, 5> XP_SHARE{ { { "0", "menu.off" }, { "0.25" }, { "0.5" }, { "0.75" }, { "1" } } };
	inline constexpr std::array<Option, 6> VOICE_RANGE{ { { "0", "menu.everywhere" }, { "20" }, { "40" }, { "60" }, { "100" }, { "200" } } };
	inline constexpr std::array<Option, 6> VOICE_VOLUME{ { { "25" }, { "50" }, { "75" }, { "100" }, { "125" }, { "150" } } };
	inline constexpr std::array<Option, 5> RADIO_VOLUME{ { { "0", "menu.off" }, { "25" }, { "50" }, { "75" }, { "100" } } };
	inline constexpr std::array<Option, 7> MAP_SCALE{ { { "0.5" }, { "0.75" }, { "1" }, { "1.25" }, { "1.5" }, { "2" }, { "3" } } };
	inline constexpr std::array<Option, 2> PLAYER_NAME{ { { "character", "menu.name_character" }, { "", "menu.name_steam" } } };
	// The languages the mod ships, by the codes the ini's own comment names, each in its own words (and in English where
	// the game's font may lack the letters).
	inline constexpr std::array<Option, 15> LANGUAGES{ {
		{ "", "menu.lang_game" },
		{ "en", nullptr, "English" },
		{ "en-gb", nullptr, "English (UK)" },
		{ "ru", nullptr, "\xD0\xA0\xD1\x83\xD1\x81\xD1\x81\xD0\xBA\xD0\xB8\xD0\xB9" },
		{ "uk", nullptr, "\xD0\xA3\xD0\xBA\xD1\x80\xD0\xB0\xD1\x97\xD0\xBD\xD1\x81\xD1\x8C\xD0\xBA\xD0\xB0" },
		{ "es", nullptr, "Espa\xC3\xB1ol" },
		{ "es-mx", nullptr, "Espa\xC3\xB1ol (M\xC3\xA9xico)" },
		{ "de", nullptr, "Deutsch" },
		{ "fr", nullptr, "Fran\xC3\xA7" "ais" },
		{ "it", nullptr, "Italiano" },
		{ "pl", nullptr, "Polski" },
		{ "ptbr", nullptr, "Portugu\xC3\xAAs (Brasil)" },
		{ "ja", nullptr, "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E (Japanese)" },
		{ "cn", nullptr, "\xE7\xAE\x80\xE4\xBD\x93\xE4\xB8\xAD\xE6\x96\x87 (Simplified Chinese)" },
		{ "zhhant", nullptr, "\xE7\xB9\x81\xE9\xAB\x94\xE4\xB8\xAD\xE6\x96\x87 (Traditional Chinese)" },
	} };

	namespace detail
	{
		template <class T>
		std::string Number(T a_value)
		{
			return std::format("{}", a_value);
		}
	}

	// clang-format off
	inline constexpr std::array<Row, 68> ROWS{ {
		// --- Settings: the player's own ---
		{ "menu.friend_faces", "menu.friend_faces_what", "bFriendFaces", Page::kSeeing, Applies::kNextSession, ON_OFF },
		{ "menu.grenade_in_hand", "menu.grenade_in_hand_what", "bGrenadeInHand", Page::kSeeing, Applies::kNow, ON_OFF },
		{ "menu.shot_trails", "menu.shot_trails_what", "bFriendShotTrails", Page::kSeeing, Applies::kNow, ON_OFF },
		{ "menu.compass_markers", "menu.compass_markers_what", "bCompassMarkers", Page::kSeeing, Applies::kNow, ON_OFF },
		{ "menu.friends_on_map", "menu.friends_on_map_what", "bFriendsOnMap", Page::kSeeing, Applies::kNow, ON_OFF },
		{ "menu.friends_on_map_names", "menu.friends_on_map_names_what", "bFriendsOnMapNames", Page::kSeeing, Applies::kNow, ON_OFF },
		{ "menu.map_scale", "menu.map_scale_what", "fFriendsOnMapScale", Page::kSeeing, Applies::kNow, MAP_SCALE, "menu.unit_times", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.friendsOnMapScale); } },
		// [beta]: Puppets::SetEngineDriven at once (UiPages' ChooseValue). Only how this game draws others: friends need not match.
		{ "menu.beta_new_movement", "menu.beta_new_movement_what", "bEngineMovement", Page::kSeeing, Applies::kNow, ON_OFF },

		{ "menu.text_chat", "menu.text_chat_what", "bTextChat", Page::kVoice, Applies::kNow, ON_OFF },
		{ "menu.voice_chat", "menu.voice_chat_what", "bVoiceChat", Page::kVoice, Applies::kNow, ON_OFF },
		{ "menu.open_mic", "menu.open_mic_what", "bVoiceOpenMic", Page::kVoice, Applies::kNow, ON_OFF },
		{ "menu.voice_range", "menu.voice_range_what", "fVoiceRange", Page::kVoice, Applies::kNow, VOICE_RANGE, "menu.unit_meters", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.voiceRange); } },
		{ "menu.voice_volume", "menu.voice_volume_what", "iVoiceVolume", Page::kVoice, Applies::kNow, VOICE_VOLUME, "menu.unit_percent", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.voiceVolume); } },
		{ "menu.friend_radio", "menu.friend_radio_what", "iFriendRadioVolume", Page::kVoice, Applies::kNow, RADIO_VOLUME, "menu.unit_percent", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.friendRadioVolume); } },
		{ "menu.talk_hud", "menu.talk_hud_what", "bTalkHud", Page::kVoice, Applies::kNow, ON_OFF },
		{ "menu.spoken_lines", "menu.spoken_lines_what", "bSpokenLines", Page::kVoice, Applies::kNow, ON_OFF },

		{ "menu.vats_skips_friends", "menu.vats_skips_friends_what", "bVatsSkipsFriends", Page::kTogether, Applies::kNow, ON_OFF },
		{ "menu.vats_skips_companions", "menu.vats_skips_companions_what", "bVatsSkipsFriendsCompanions", Page::kTogether, Applies::kNow, ON_OFF },
		{ "menu.lend_power_armor", "menu.lend_power_armor_what", "bLendPowerArmor", Page::kTogether, Applies::kNow, ON_OFF },
		{ "menu.put_away", "menu.put_away_what", "bPutAwayOwnSettlements", Page::kTogether, Applies::kNow, ON_OFF },
		{ "menu.put_away_walk", "menu.put_away_walk_what", "bPutAwayWalkThrough", Page::kTogether, Applies::kNextSession, ON_OFF },
		{ "menu.hide_tutorials", "menu.hide_tutorials_what", "bHideTutorials", Page::kTogether, Applies::kNow, ON_OFF },

		{ "menu.sync_quests", "menu.sync_quests_what", "bSyncQuests", Page::kSharing, Applies::kNow, ON_OFF },
		{ "menu.shared_radiants", "menu.shared_radiants_what", "bSharedRadiants", Page::kSharing, Applies::kNow, ON_OFF },
		{ "menu.share_map", "menu.share_map_what", "bShareMap", Page::kSharing, Applies::kNow, ON_OFF },
		{ "menu.sync_time", "menu.sync_time_what", "bSyncTime", Page::kSharing, Applies::kNow, ON_OFF },
		{ "menu.xp_share", "menu.xp_share_what", "fXpShare", Page::kSharing, Applies::kNow, XP_SHARE, "menu.unit_percent", 100,
			[](const Config::Settings& a_s) { return detail::Number(a_s.xpShare); } },

		{ "menu.fast_loading", "menu.fast_loading_what", "bFastLoading", Page::kGame, Applies::kNow, ON_OFF },
		{ "menu.run_in_background", "menu.run_in_background_what", "bRunInBackground", Page::kGame, Applies::kNow, ON_OFF },
		{ "menu.force_relay", "menu.force_relay_what", "bForceSteamRelay", Page::kGame, Applies::kNextSession, ON_OFF },
		{ "menu.player_name", "menu.player_name_what", "sPlayerName", Page::kGame, Applies::kNow, PLAYER_NAME, nullptr, 1,
			[](const Config::Settings& a_s) { return a_s.playerName; } },
		{ "menu.language", "menu.language_what", "sLanguage", Page::kGame, Applies::kNextStart, LANGUAGES, nullptr, 1,
			[](const Config::Settings& a_s) { return a_s.language; } },
		// [beta]: shadow mode only, so it logs and applies nothing. QuestClassifierGame::OnGameLoaded reads it at each game
		// loaded and runs once a start of the game: turned on, it judges at the next load.
		{ "menu.beta_quest_classifier", "menu.beta_quest_classifier_what", "bQuestClassifierShadow", Page::kGame, Applies::kNextLoad, ON_OFF },

		// --- Session options: the rules of a session the player hosts ---
		{ "menu.max_players", "menu.max_players_what", "iMaxPlayers", Page::kRulesSession, Applies::kNow, MAX_PLAYERS, nullptr, 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.maxPlayers); } },
		{ "menu.save_session", "menu.save_session_what", "bSaveSession", Page::kRulesSession, Applies::kNow, ON_OFF },
		{ "menu.shared_story", "menu.shared_story_what", "sStory", Page::kRulesSession, Applies::kNextHosted, STORY },
		{ "menu.safe_quests", "menu.safe_quests_what", "sQuests", Page::kRulesSession, Applies::kNextHosted, QUESTS },
		{ "menu.share_mod_quests", "menu.share_mod_quests_what", "bShareModQuests", Page::kRulesSession, Applies::kNextHosted, ON_OFF },
		{ "menu.save_on_down", "menu.save_on_down_what", "bSaveOnDown", Page::kRulesSession, Applies::kNow, ON_OFF },

		// The host's rules that count at once go to its running session as they change (Session::SendRules). Host controls has
		// friendly fire too.
		{ "menu.friendly_fire", "menu.friendly_fire_what", "bFriendlyFire", Page::kRulesCombat, Applies::kNow, ON_OFF },
		{ "menu.real_time_vats", "menu.real_time_vats_what", "bRealTimeVats", Page::kRulesCombat, Applies::kNow, ON_OFF },
		{ "menu.group_vats", "menu.group_vats_what", "bGroupVatsSlowdown", Page::kRulesCombat, Applies::kNow, ON_OFF },
		{ "menu.group_vats_speed", "menu.group_vats_speed_what", "fGroupVatsSpeed", Page::kRulesCombat, Applies::kNow, GROUP_VATS_SPEED, "menu.unit_percent", 100,
			[](const Config::Settings& a_s) { return detail::Number(a_s.groupVatsSpeed); } },
		{ "menu.npc_level", "menu.npc_level_what", "sNpcLevel", Page::kRulesCombat, Applies::kNow, NPC_LEVEL },
		{ "menu.legendary", "menu.legendary_what", "sLegendaryDifficulty", Page::kRulesCombat, Applies::kNow, LEGENDARY },
		{ "menu.group_difficulty", "menu.group_difficulty_what", "iGroupDifficulty", Page::kRulesCombat, Applies::kNow, GROUP_DIFFICULTY, "menu.unit_percent", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.groupDifficulty); } },
		{ "menu.catch_up_xp", "menu.catch_up_xp_what", "iCatchUpXp", Page::kRulesCombat, Applies::kNow, CATCH_UP_XP, "menu.unit_percent", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.catchUpXp); } },
		{ "menu.creature_kill_moves", "menu.creature_kill_moves_what", "bCreatureKillMoves", Page::kRulesCombat, Applies::kNow, ON_OFF },

		{ "menu.revive", "menu.revive_what", "bRevive", Page::kRulesDown, Applies::kNow, ON_OFF },
		{ "menu.bleed_out", "menu.bleed_out_what", "iBleedOutSeconds", Page::kRulesDown, Applies::kNow, BLEED_OUT, "menu.unit_seconds", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.bleedOutSeconds); } },
		{ "menu.help_seconds", "menu.help_seconds_what", "fReviveSeconds", Page::kRulesDown, Applies::kNow, HELP_SECONDS, "menu.unit_seconds", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.reviveSeconds); } },
		{ "menu.revive_health", "menu.revive_health_what", "iReviveHealth", Page::kRulesDown, Applies::kNow, REVIVE_HEALTH, "menu.unit_percent", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.reviveHealth); } },
		{ "menu.max_revives", "menu.max_revives_what", "iMaxRevives", Page::kRulesDown, Applies::kNow, MAX_REVIVES, nullptr, 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.maxRevives); } },
		{ "menu.revive_window", "menu.revive_window_what", "iReviveWindowMinutes", Page::kRulesDown, Applies::kNow, REVIVE_WINDOW, "menu.unit_minutes", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.reviveWindowMinutes); } },
		{ "menu.revive_cooldown", "menu.revive_cooldown_what", "iReviveCooldownSeconds", Page::kRulesDown, Applies::kNow, REVIVE_COOLDOWN, "menu.unit_seconds", 1,
			[](const Config::Settings& a_s) { return detail::Number(a_s.reviveCooldownSeconds); } },
		{ "menu.revive_out_of_combat", "menu.revive_out_of_combat_what", "bReviveOutOfCombat", Page::kRulesDown, Applies::kNow, ON_OFF },
		{ "menu.downed_crawl", "menu.downed_crawl_what", "bDownedCrawl", Page::kRulesDown, Applies::kNow, ON_OFF },
		{ "menu.group_restart", "menu.group_restart_what", "bGroupRestart", Page::kRulesDown, Applies::kNow, ON_OFF },

		{ "menu.per_player_loot", "menu.per_player_loot_what", "bPerPlayerLoot", Page::kRulesLoot, Applies::kNextHosted, ON_OFF },
		{ "menu.container_gifts", "menu.container_gifts_what", "bContainerGifts", Page::kRulesLoot, Applies::kNextHosted, ON_OFF },
		{ "menu.shared_storage", "menu.shared_storage_what", "bSharedStorage", Page::kRulesLoot, Applies::kNow, ON_OFF },
		// On at once; off from the next session hosted, and the text says so (SessionRules::WithLive).
		{ "menu.storage_gear", "menu.storage_gear_what", "bSharedStorageGear", Page::kRulesLoot, Applies::kNow, ON_OFF },
		{ "menu.shared_workshop", "menu.shared_workshop_what", "bSharedWorkshop", Page::kRulesLoot, Applies::kNextHosted, ON_OFF },
		{ "menu.shared_workshop_edit", "menu.shared_workshop_edit_what", "bSharedWorkshopEdit", Page::kRulesLoot, Applies::kNow, ON_OFF },
		// The host's server takes it as it changes (Session::SendBuilders); Host controls has it too, with the friends to choose.
		{ "menu.who_builds", "menu.who_builds_what", "sWhoBuilds", Page::kRulesLoot, Applies::kNow, WHO_BUILDS },
		{ "menu.share_guest_builds", "menu.share_guest_builds_what", "bShareGuestBuilds", Page::kRulesLoot, Applies::kNow, ON_OFF },
		{ "menu.shared_radio", "menu.shared_radio_what", "bSharedRadio", Page::kRulesLoot, Applies::kNow, ON_OFF },
		// The host's game reads it as it goes (SettlementAttacks), and a joiner's is never asked.
		{ "menu.shared_attacks", "menu.shared_attacks_what", "bSharedAttacks", Page::kRulesLoot, Applies::kNow, ON_OFF },
	} };
	// clang-format on

	// Settings the menu sets on pages of their own rather than as rows: the hotkeys (Keybinds), the password (Settings ›
	// Password), hosting (Host a session / Stop hosting), and joins by address and the allowed addresses while hosting (Host
	// controls), the device friends' voices play on (a row the Voice page adds, from the devices there are), and the developer HUD (a row
	// of About, by Write a bug report, as a tool for testing and not for play).
	struct Keybind
	{
		const char*                        name;  // the key of its name
		std::uint32_t Config::Settings::*value;
		const char*                        key;
		const char*                        what = nullptr;  // the key of what it says while chosen, if anything
	};
	inline constexpr std::array<Keybind, 12> KEYBINDS{ {
		{ "menu.kb_menu", &Config::Settings::keyMenu, "iKeyMenu" },
		{ "menu.kb_list", &Config::Settings::keyPlayerList, "iKeyPlayerList" },
		{ "menu.kb_teleport", &Config::Settings::keyTeleport, "iKeyTeleport" },
		{ "menu.kb_ping", &Config::Settings::keyPing, "iKeyPing", "menu.kb_ping_what" },
		{ "menu.kb_where", &Config::Settings::keyWhere, "iKeyWhere" },
		{ "menu.kb_chat", &Config::Settings::keyChat, "iKeyChat", "menu.kb_chat_what" },
		{ "menu.kb_together", &Config::Settings::keyTogether, "iKeyTogether", "menu.kb_together_what" },
		{ "menu.kb_point", &Config::Settings::keyEmotePoint, "iKeyEmotePoint" },
		{ "menu.kb_cheer", &Config::Settings::keyEmoteCheer, "iKeyEmoteCheer" },
		{ "menu.kb_clap", &Config::Settings::keyEmoteClap, "iKeyEmoteClap" },
		{ "menu.kb_voice", &Config::Settings::keyVoice, "iKeyVoice" },
		{ "menu.developer_hud", &Config::Settings::keyDevHud, "iKeyDevHud" },  // the About row's name
	} };
	// Whether another of our hotkeys has the same key as that one. A key that is off (0) shares nothing.
	[[nodiscard]] constexpr bool SharedKey(const Config::Settings& a_settings, std::uint32_t Config::Settings::* a_key)
	{
		return a_settings.*a_key != 0 && std::ranges::any_of(KEYBINDS, [&](const Keybind& a_bind) { return a_bind.value != a_key && a_settings.*(a_bind.value) == a_settings.*a_key; });
	}
	// Whether a hotkey is read while a menu is open too: the voice key alone, so friends can talk there (Voice.cpp).
	[[nodiscard]] constexpr bool ReadInMenus(const Keybind& a_bind) { return a_bind.value == &Config::Settings::keyVoice; }
	inline constexpr std::array<std::string_view, 6> ELSEWHERE{ "sPassword", "bHost", "bDirectJoin", "sAllowedAddresses", "sVoiceOutput", "bDeveloperHud" };

	// Settings left to the ini, each for its reason:
	inline constexpr std::array<std::string_view, 23> INI_ONLY{
		// how the connection is made, for players who know their network (the menu's Join by address joins without them)
		"sTransport", "iPort", "sServerAddress",
		// a list of plugin file names and form ids in hex: typed, not chosen
		"sIgnoredPlugins", "sQuestModsLeftOut", "iPuppetBaseForm", "iMyAppearance",
		// a safety cap, and switches for testing on the rig (off, or on only to rule a hook out)
		"iFastLoadingSeconds", "bMenuIcons", "bMenuBadges", "bSharedRolls", "bChainHooks",
		// what the mod keeps for itself: the ping key's hint was shown, the host was asked about more quests, shared
		// storage is as the host left it
		"bPingHintShown", "bMoreQuestsAsked", "bSharedStorageChosen",
		// reports and the log, set when a developer asks for them
		"iHangSeconds", "bHangDump", "bCrashReport", "bCallGuard", "sLogLevel",
		// the developer channel (tools/devctl.ps1)
		"bDevChannel", "iDevChannelPort",
		// the engine trace's probes, put in at load for a rig run (docs/ENGINE-TRACE.md)
		"sEngineTrace",
	};
	// Keys Config::Read still knows only to say they are no longer read.
	inline constexpr std::array<std::string_view, 2> RETIRED{ "bVoiceLines", "bExperimentalVoiceLines" };

	// How many rows a page has.
	[[nodiscard]] constexpr std::size_t Count(Page a_page)
	{
		std::size_t count = 0;
		for (const auto& row : ROWS) {
			count += row.page == a_page ? 1 : 0;
		}
		return count;
	}

	// a_settings with a_row set to its option a_option, read the way Config::Read reads the ini's line (its limits
	// included). a_warned: whether the reading complained.
	inline void ApplyValue(const Row& a_row, std::string_view a_value, Config::Settings& a_settings, bool* a_warned = nullptr)
	{
		Config::Read(std::format("{} = {}\n", a_row.key, a_value), a_settings, [&](bool a_warn, const std::string&) {
			if (a_warn && a_warned) {
				*a_warned = true;
			}
		});
	}

	inline void Apply(const Row& a_row, std::size_t a_option, Config::Settings& a_settings, bool* a_warned = nullptr)
	{
		ApplyValue(a_row, a_row.options[a_option].value, a_settings, a_warned);
	}

	// The option a_settings has for a_row: the one that, set, changes nothing. None: the ini holds a value no option has.
	[[nodiscard]] inline std::optional<std::size_t> Current(const Row& a_row, const Config::Settings& a_settings)
	{
		for (std::size_t i = 0; i < a_row.options.size(); ++i) {
			auto with = a_settings;
			Apply(a_row, i, with);
			if (with == a_settings) {
				return i;
			}
		}
		return std::nullopt;
	}

	// The option a press moves to: the next, or (a value no option has) the first. a_custom: a value of the player's own
	// that the row keeps as one more stop after the options (a name typed into the ini), reached as the index
	// options.size(); ValueOf gives its text.
	[[nodiscard]] inline std::size_t Next(const Row& a_row, const Config::Settings& a_settings, std::string_view a_custom = {})
	{
		const auto current = Current(a_row, a_settings);
		const auto count = a_row.options.size() + (a_custom.empty() ? 0 : 1);
		return current ? (*current + 1) % count : 0;
	}

	// The ini's value for a stop Next gave: an option's, or a_custom.
	[[nodiscard]] inline std::string_view ValueOf(const Row& a_row, std::size_t a_stop, std::string_view a_custom)
	{
		return a_stop < a_row.options.size() ? std::string_view{ a_row.options[a_stop].value } : a_custom;
	}

	// The value a_settings holds for a_row that no option has (a custom one), as the ini's line says it; empty if none.
	[[nodiscard]] inline std::string CustomValue(const Row& a_row, const Config::Settings& a_settings)
	{
		return a_row.now && !Current(a_row, a_settings) ? a_row.now(a_settings) : std::string{};
	}

	// An ini value in a_row's unit ("45 s", "50%"), or as it is.
	[[nodiscard]] inline std::string InUnit(const Row& a_row, std::string_view a_value)
	{
		std::string number{ a_value };
		if (a_row.percent != 1) {
			float value = 0.0f;
			const auto [ptr, ec] = std::from_chars(a_value.data(), a_value.data() + a_value.size(), value);
			if (ec == std::errc{} && ptr == a_value.data() + a_value.size()) {
				// To a tenth: 0.05f times 100 is 5.0000000745 as a float holds it.
				number = std::format("{}", std::round(static_cast<double>(value) * a_row.percent * 10.0) / 10.0);
			}
		}
		return a_row.unit ? Text::Format(a_row.unit, { { "n", number } }) : number;
	}

	// What the menu shows for an option of a_row.
	[[nodiscard]] inline std::string Label(const Row& a_row, const Option& a_option)
	{
		if (a_option.label) {
			return Text::Get(a_option.label);
		}
		if (a_option.literal) {
			return a_option.literal;
		}
		return InUnit(a_row, a_option.value);
	}

	// What the menu shows for a_row's value now.
	// From this many players on, the players' row says what the host's line has to carry: at one big settlement 8 players
	// cost the host about 7 Mbit/s of upload, 8 spread over the map about 3 (docs/DESIGN.md, "What the host uploads").
	inline constexpr std::size_t BIG_GROUP = 6;

	// The key of what the row does, as it is set now.
	[[nodiscard]] inline const char* What(const Row& a_row, const Config::Settings& a_settings)
	{
		return std::string_view{ a_row.key } == "iMaxPlayers" && a_settings.maxPlayers >= BIG_GROUP ? "menu.max_players_what_big" : a_row.what;
	}

	[[nodiscard]] inline std::string Shown(const Row& a_row, const Config::Settings& a_settings)
	{
		if (const auto current = Current(a_row, a_settings)) {
			return Label(a_row, a_row.options[*current]);
		}
		return a_row.now ? InUnit(a_row, a_row.now(a_settings)) : std::string{};
	}
}
