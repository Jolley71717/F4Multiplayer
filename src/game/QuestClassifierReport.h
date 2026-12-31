#pragma once

#include "QuestClassifier.h"
#include "game/StageRules.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

// What the quest classifier's shadow mode (QuestClassifierGame.h) writes to the log, kept free of the game so it is
// tested: a stage's verdict in words, and how the verdicts on the four masters' stages stand against today's hand rows
// (StageRules.h RULES and HOSTILE), the precision the derived rules will be held to before any is switched on.
namespace QuestClassifierReport
{
	using QuestClassifier::Form;

	// A stage's verdict in words: what it found, each with the chain that shows it, or "no effect found"; an unknown one
	// says why first ("unknown (a call into X, which could not be read); moves (...)").
	inline std::string Words(const QuestClassifier::Verdict& a_verdict)
	{
		std::vector<std::string> parts;
		if (a_verdict.unknown) {
			parts.push_back(std::format("unknown ({})", a_verdict.why));
		}
		if (a_verdict.moves) {
			parts.push_back(std::format("moves ({})", *a_verdict.moves));
		}
		if (a_verdict.wait > 0) {
			parts.push_back(std::format("wait {}.{} s", a_verdict.wait / 10, a_verdict.wait % 10));
		}
		if (a_verdict.hostileChain) {
			std::string rows;
			for (const auto& row : a_verdict.hostile) {
				rows += (rows.empty() ? ": " : ", ") + QuestClassifier::RowText(row) + (row.sure ? "" : " maybe");
			}
			parts.push_back(std::format("hostile ({}){}", *a_verdict.hostileChain, rows.empty() ? std::string{ ": no faction named" } : rows));
		}
		if (a_verdict.breaks) {
			parts.push_back(std::format("damages a workbench's own pieces ({})", *a_verdict.breaks));
		}
		if (a_verdict.leftOut) {
			parts.emplace_back("a stage 0 that is no start-up stage");
		}
		if (parts.empty()) {
			return "no effect found";
		}
		std::string words;
		for (const auto& part : parts) {
			words += (words.empty() ? "" : "; ") + part;
		}
		return words;
	}

	// A master's stage as the hand rows are compared with it: the quest and each faction as file << 24 | local form ID
	// (StageRules::File in the top byte), the hostile rows by faction and StageRules::HostileCall.
	struct Judged
	{
		Form                            quest = 0;
		int                             stage = 0;
		std::optional<std::string>      moves;
		int                             wait = 0;
		std::set<std::tuple<Form, int>> hostile;
		bool                            unknown = false;
		std::set<std::tuple<Form, int>> sure;  // of the hostile rows, those every run of the stage makes
	};

	inline std::string Where(Form a_quest, int a_stage) { return std::format("{:02X} {:06X} stage {}", a_quest >> 24, a_quest & 0xFFFFFF, a_stage); }

	// How verdicts stand against today's hand rows (StageRules.h RULES and HOSTILE).
	struct Against
	{
		std::size_t              stages = 0, unknown = 0;
		std::size_t              movesBoth = 0, movesDerivedOnly = 0, movesHandOnly = 0;
		std::size_t              waitsSame = 0, waitsDiffer = 0;  // of the stages with a RULES row or a derived wait
		std::size_t              hostileBoth = 0, hostileDerivedOnly = 0, hostileHandOnly = 0;
		std::size_t              sureBoth = 0, sureDerivedOnly = 0;  // of the hostile rows, those every run makes
		std::vector<std::string> differences;
	};

	// a_judged against the hand rows, if it is a master's stage (a file above 3 has none)
	inline void Add(Against& a_against, const Judged& a_judged)
	{
		const auto file = static_cast<std::uint8_t>(a_judged.quest >> 24);
		const auto quest = a_judged.quest & 0xFFFFFF;
		if (file > 3) {
			return;
		}
		++a_against.stages;
		a_against.unknown += a_judged.unknown;
		const auto  where = Where(a_judged.quest, a_judged.stage);
		const auto* rule = StageRules::Find(static_cast<StageRules::File>(file), quest, static_cast<std::uint16_t>(a_judged.stage));
		const bool  handMoves = rule && (rule->flags & StageRules::kMoves);
		if (handMoves && a_judged.moves) {
			++a_against.movesBoth;
		} else if (a_judged.moves) {
			++a_against.movesDerivedOnly;
			a_against.differences.push_back(std::format("{}: moves derived only ({})", where, *a_judged.moves));
		} else if (handMoves) {
			++a_against.movesHandOnly;
			a_against.differences.push_back(std::format("{}: moves by hand only", where));
		}
		const int handWait = rule ? rule->wait : 0;
		if (rule || a_judged.wait) {
			if (handWait == a_judged.wait) {
				++a_against.waitsSame;
			} else {
				++a_against.waitsDiffer;
				a_against.differences.push_back(std::format("{}: wait {} by hand, {} derived", where, handWait, a_judged.wait));
			}
		}
		std::set<std::tuple<Form, int>> hand;
		for (const auto& h : StageRules::HOSTILE) {
			if (h.file == file && h.quest == quest && h.stage == a_judged.stage) {
				hand.emplace(static_cast<Form>(h.factionFile) << 24 | h.faction, static_cast<int>(h.call));
			}
		}
		for (const auto& row : a_judged.hostile) {
			if (hand.contains(row)) {
				++a_against.hostileBoth;
				a_against.sureBoth += a_judged.sure.contains(row);
			} else {
				++a_against.hostileDerivedOnly;
				a_against.sureDerivedOnly += a_judged.sure.contains(row);
				a_against.differences.push_back(std::format("{}: hostile {:08X} derived only", where, std::get<0>(row)));
			}
		}
		for (const auto& row : hand) {
			if (!a_judged.hostile.contains(row)) {
				++a_against.hostileHandOnly;
				a_against.differences.push_back(std::format("{}: hostile {:08X} by hand only", where, std::get<0>(row)));
			}
		}
	}

	// How the masters' stages that dialogue sets (SceneClassifier) stand against the hand rows: what the rows already do
	// with them. A stage reached by talking with no row is shared as any stage is (a friend's stage set here as it
	// comes); one with a row is handled by it (kMoves' offer, kEach's owner, kPays and kFree's price, kDebug's quickstart).
	struct TalkAgainst
	{
		std::size_t                        stages = 0, talk = 0, watched = 0;  // reached by dialogue; talk-advance, watched-advance
		std::size_t                        withRow = 0;                         // of them, with a RULES row
		std::map<std::string, std::size_t> byFlag;                              // those rows, by flag
		std::vector<std::string>           rows;                                // "<where>: talk-advance, kEach"
	};

	inline std::string FlagNames(std::uint8_t a_flags)
	{
		std::string names;
		const std::pair<std::uint8_t, std::string_view> flags[] = { { StageRules::kMoves, "kMoves" }, { StageRules::kPays, "kPays" }, { StageRules::kFree, "kFree" },
			{ StageRules::kDebug, "kDebug" }, { StageRules::kEach, "kEach" } };
		for (const auto& [bit, name] : flags) {
			if (a_flags & bit) {
				names += (names.empty() ? "" : "|") + std::string{ name };
			}
		}
		return names.empty() ? "a wait" : names;
	}

	// a master's stage (as Judged's quest: StageRules::File << 24 | local ID) that dialogue sets, by a_talk (true:
	// talk-advance, false: watched-advance)
	inline void AddTalk(TalkAgainst& a_against, Form a_quest, int a_stage, bool a_talk)
	{
		const auto file = static_cast<std::uint8_t>(a_quest >> 24);
		if (file > 3) {
			return;
		}
		++a_against.stages;
		++(a_talk ? a_against.talk : a_against.watched);
		const auto* rule = StageRules::Find(static_cast<StageRules::File>(file), a_quest & 0xFFFFFF, static_cast<std::uint16_t>(a_stage));
		if (!rule) {
			return;
		}
		++a_against.withRow;
		const auto names = FlagNames(rule->flags);
		++a_against.byFlag[names];
		a_against.rows.push_back(std::format("{}: {}, {}", Where(a_quest, a_stage), a_talk ? "talk-advance" : "watched-advance", names));
	}

	inline std::string TalkSummary(const TalkAgainst& a, std::size_t a_shown = 0)
	{
		auto line = std::format("{} stages reached by dialogue (talk-advance {}, watched-advance {}); {} with a hand row", a.stages, a.talk, a.watched, a.withRow);
		std::string flags;
		for (const auto& [name, count] : a.byFlag) {
			flags += std::format("{}{} {}", flags.empty() ? "" : ", ", name, count);
		}
		if (!flags.empty()) {
			line += " (" + flags + ")";
		}
		const auto shown = std::min(a_shown, a.rows.size());
		for (std::size_t k = 0; k < shown; ++k) {
			line += (k == 0 ? ": " : " | ") + a.rows[k];
		}
		if (shown < a.rows.size() && shown > 0) {
			line += std::format(" | and {} more", a.rows.size() - shown);
		}
		return line;
	}

	inline Against Compare(const std::vector<Judged>& a_judged)
	{
		Against against;
		for (const auto& j : a_judged) {
			Add(against, j);
		}
		return against;
	}

	// The counts in one line, and the first a_shown differences after them.
	inline std::string Summary(const Against& a, std::size_t a_shown = 0)
	{
		auto line = std::format("{} stages, {} unknown; kMoves {} both, {} derived only, {} hand only; waits {} same, {} differ; HOSTILE rows {} both, {} derived only, {} hand only (of them made by every run: {} both, {} derived only)",
			a.stages, a.unknown, a.movesBoth, a.movesDerivedOnly, a.movesHandOnly, a.waitsSame, a.waitsDiffer, a.hostileBoth, a.hostileDerivedOnly, a.hostileHandOnly, a.sureBoth, a.sureDerivedOnly);
		const auto shown = std::min(a_shown, a.differences.size());
		for (std::size_t k = 0; k < shown; ++k) {
			line += (k == 0 ? "; differences: " : " | ") + a.differences[k];
		}
		if (shown < a.differences.size() && shown > 0) {
			line += std::format(" | and {} more", a.differences.size() - shown);
		}
		return line;
	}
}
