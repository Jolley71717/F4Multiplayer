#pragma once

#include "FormIds.h"
#include "Protocol.h"

#include "game/QuestFilter.h"
#include "game/QuestTally.h"
#include "game/RadiantRules.h"
#include "game/StageRules.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// What the server takes of a quest's progress from a game (docs/DESIGN.md, "Who may move a quest on"). The server has no
// world to check a stage against: a stage a player's game says it did is that player's choice, and with a shared story the
// chooser decides for everyone (each game then judges the stage by its own state: QuestSync, StageRules). What the server
// can know is what no game in play ever reports, from the same game-free tables the games go by, and so takes from no one:
// - a quest of a plugin that is not one of the game's own files (QuestSync shares those only: src/game/Official.h);
// - a developer's quickstart (StageRules kDebug: only a console sets one, and no game reports it), and the opening's
//   stages (StageRules::IsOpening: every player's own);
// - a quest each game fills its own way (QuestFilter::PER_GAME) or a radiant's (RadiantRules), whose stages go by its run
//   (kReportRadiantStage), never as the quest's;
// and what only the game that hosts the session reports:
// - a timer's stage of its quest's own script (StageRules::HOST_TIMERS: only the host's game reports one, ReportsTimer);
// - a settlement attack's run (RadiantRules Entry::attack: only the host's game shares its run, RadiantRules::Begins).
// And a number in the range of the marks that is no known mark of its quest (QuestTally): from no one.
// Each game still drops all of these when they come (QuestSync::Queue, RadiantSync): the server's refusal keeps them out of
// the session's state and its file, and out of every game an older or a modified copy would reach. Kept free of the game
// so it can be tested (tests/StageAuthorityTests.cpp); the server reads it (common/Server.cpp, handleQuestStage).
namespace StageAuthority
{
	// The game's own files, as src/game/Official.h lists them for the game's forms (that one reads a TESFile).
	inline constexpr std::array<std::string_view, 8> OFFICIAL_FILES{ "Fallout4.esm", "DLCRobot.esm", "DLCworkshop01.esm", "DLCCoast.esm", "DLCworkshop02.esm",
		"DLCworkshop03.esm", "DLCNukaWorld.esm", "DLCUltraHighResolution.esm" };

	inline bool IsOfficialFile(std::string_view a_name)
	{
		return std::ranges::any_of(OFFICIAL_FILES, [&](std::string_view a_official) { return Protocol::SamePluginName(a_name, a_official); });
	}

	// A quest's form ID in the session's numbering, named by its plugin. plugin empty: the session's table names none at
	// that place (a session whose players sent no load order: a tool's, a test's), and nothing is judged by its file.
	struct Quest
	{
		std::string   plugin;
		std::uint32_t local = 0;  // its form ID in that plugin (FormIds::LocalPart)
	};

	// a_table: the session's plugin table (FormIds::Table::Of the server's). With none at all the IDs are the games' own,
	// as before protocol 36 (FormIds::Mapper's identity), and 00 is Fallout4.esm in every load order: the game puts it first.
	inline Quest QuestOf(const FormIds::Table& a_table, std::uint32_t a_id)
	{
		const auto place = FormIds::PlaceOf(a_id);
		if (!place) {
			return {};
		}
		Quest quest{ {}, FormIds::LocalPart(a_id) };
		if (const auto name = a_table.At(*place)) {
			quest.plugin = *name;
		} else if (a_table.Empty() && !place->light && place->index == 0) {
			quest.plugin = "Fallout4.esm";
		}
		return quest;
	}

	// The tables' file for a quest's plugin (StageRules::File): one of the four masters they were read from, else none.
	inline std::optional<StageRules::File> FileOf(const Quest& a_quest)
	{
		return a_quest.plugin.empty() ? std::nullopt : StageRules::FileOf(a_quest.plugin);
	}

	// Why the server takes a quest's stage from nobody, or from nobody but the host's game.
	enum class Refusal : std::uint8_t
	{
		kNone,
		kNotOfficial,  // a quest of another plugin than the game's own: no game shares it
		kQuickstart,   // a developer's quickstart (StageRules kDebug): only a console sets it, no game reports it
		kOpening,      // the opening's (Vault 111): every player's own
		kPerGame,      // a quest each game fills its own way (QuestFilter::PER_GAME)
		kRadiant,      // a radiant's: its stages go by its run, never as the quest's
		kHostTimer,    // a timer's stage (StageRules::HOST_TIMERS) from a game other than the host's
		kNoSuchMark,   // a number in the marks' range that is no mark of that quest (QuestTally)
	};

	inline constexpr std::string_view Why(Refusal a_refusal)
	{
		switch (a_refusal) {
		case Refusal::kNotOfficial:
			return "a quest of a plugin that isn't one of the game's own";
		case Refusal::kQuickstart:
			return "a developer's quickstart, which only a console sets";
		case Refusal::kOpening:
			return "the opening's, every player's own";
		case Refusal::kPerGame:
			return "a quest each game fills its own way";
		case Refusal::kRadiant:
			return "a radiant's, whose stages go by its run";
		case Refusal::kHostTimer:
			return "a timer's stage, which only the host's game reports";
		case Refusal::kNoSuchMark:
			return "no mark of that quest";
		default:
			return "taken";
		}
	}

	// A stage a game reports (kReportQuestStage), as the server takes it: kNone, or why not. a_fromHost: the reporter is
	// the game that hosts the session (Server's Player::local). A quest whose plugin the session can't name is judged by
	// nothing here (kNone).
	inline Refusal Judge(const Quest& a_quest, std::uint16_t a_stage, bool a_fromHost)
	{
		if (a_quest.plugin.empty()) {
			return Refusal::kNone;
		}
		if (!IsOfficialFile(a_quest.plugin)) {
			return Refusal::kNotOfficial;
		}
		const auto file = FileOf(a_quest);
		// A mark is no stage: none of the stages' rules is asked about it, and only a known one is taken.
		if (const auto read = QuestTally::Read(file, a_quest.local, a_stage); read.kind != QuestTally::Kind::kStage) {
			return read.kind == QuestTally::Kind::kMark ? Refusal::kNone : Refusal::kNoSuchMark;
		}
		if (!file) {
			return Refusal::kNone;  // the workshop add-ons and the texture pack: no quest of theirs has a row
		}
		const auto index = static_cast<std::uint8_t>(*file);
		if (StageRules::IsDebug(*file, a_quest.local, a_stage)) {
			return Refusal::kQuickstart;
		}
		if (StageRules::IsOpening(*file, a_quest.local, a_stage)) {
			return Refusal::kOpening;
		}
		if (QuestFilter::IsPerGame(index, a_quest.local)) {
			return Refusal::kPerGame;
		}
		if (RadiantRules::IsRadiant(index, a_quest.local)) {
			return Refusal::kRadiant;
		}
		if (!StageRules::ReportsTimer(a_fromHost, StageRules::FindTimer(*file, a_quest.local, a_stage))) {
			return Refusal::kHostTimer;
		}
		return Refusal::kNone;
	}

	// Whether a stage a session file kept is kept on loading it: what Judge refuses from everyone goes (an older server's,
	// which took any stage). Who reported a kept stage is not in the file, so a timer's stays: the host's game reported it,
	// or an older one did, and each game takes only the shutdown of those (StageRules::TakesTimer).
	inline bool KeptOnLoad(const Quest& a_quest, std::uint16_t a_stage)
	{
		return Judge(a_quest, a_stage, true) == Refusal::kNone;
	}

	// A settlement attack's run (RadiantRules Entry::attack): only the game that hosts the session shares one
	// (RadiantRules::Begins), and the others follow it (Joins). None on a dedicated server, which no game hosts.
	inline bool IsAttack(const Quest& a_quest)
	{
		const auto file = FileOf(a_quest);
		if (!file) {
			return false;
		}
		const auto entry = RadiantRules::Find(static_cast<std::uint8_t>(*file), a_quest.local);
		return entry && entry->attack;
	}

	// Whether the server takes a radiant run's start (kReportRadiantStart) from a game: any run but an attack's, which only
	// the host's game shares. a_fromHost: the reporter is the host's game.
	inline bool TakesRadiantStart(const Quest& a_quest, bool a_fromHost)
	{
		return a_fromHost || !IsAttack(a_quest);
	}

	// Whether the server takes a stage of a radiant run (kReportRadiantStage): any run's but an attack's that the host's
	// game didn't begin. a_origin: the run's (whose run it is: RadiantStage::origin); a_hostId: the host's game's player ID
	// (0: none, a dedicated server). Each game that follows the host's attack reports its stages too (RadiantRules::Reports),
	// so the reporter may be anyone; the run must be the host's.
	inline bool TakesRadiantStage(const Quest& a_quest, std::uint32_t a_origin, std::uint32_t a_hostId)
	{
		return !IsAttack(a_quest) || (a_hostId != 0 && a_origin == a_hostId);
	}
}
