#pragma once

// The reader of a co-op rules file (docs/COOP-RULES.md, version 1): text in, rules and mistakes out. It knows no game, no
// file system and no network, so another co-op mod can take this header and its tests (tests/CoopRulesTests.cpp) as they
// are. The caller gives the game's word, the plugin's name and the words it supports; looking up editor IDs, masters and
// stages comes after it.
//
// The text comes from someone else: every size and count has a limit, a wrong line is that line's mistake only, and
// nothing with a control character in it is kept or said.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace CoopRules
{
	inline constexpr int         VERSION = 1;
	inline constexpr std::size_t MAX_FILE = 256 * 1024;
	inline constexpr std::size_t MAX_LINE = 512;
	inline constexpr std::size_t MAX_RULES = 4000;          // in a file
	inline constexpr std::size_t MAX_SESSION_RULES = 8000;  // all files together
	inline constexpr std::size_t MAX_WORD = 128;
	inline constexpr std::size_t MAX_OPTIONS = 8;
	inline constexpr std::size_t MAX_MISTAKES = 20;  // kept word for word; the rest only counted
	inline constexpr std::uint32_t MAX_WARN = 30;
	inline constexpr std::uint32_t MAX_WITHIN = 100000;

	enum class Word : std::uint8_t
	{
		kShare,
		kDontShare,
		kOwnChoice,
		kEveryoneMoves,
		kNearMoves,
		kOnlyDoer,
		kNoMove,
		kHostile,
		kNotHostile,
		kTakes,
		kGivesBack,
		kRewardEveryone,
		kRewardDoer,
		kQuestItem,
		kChangesCharacter,
		kHostPicks,
		kCarries,
		kAnyOrder,
		kCount
	};

	enum class Group : std::uint8_t
	{
		kNone,  // stands beside everything
		kSharing,
		kMoving,
		kFighting,
		kControls,
		kRewards,
		kItems,
		kCharacter,
		kCarries,  // no group in the format, but two for the same property are one rule
	};

	enum class Option : std::uint8_t
	{
		kWarn,
		kWithin,
		kFar,
		kFaction,
		kWhen,
		kWhat,
		kAlias,
		kWho,
		kProperty,
		kScript,
		kGlobal,
		kElse,
		kCount
	};

	constexpr std::uint32_t Bit(Option a_option) { return 1u << static_cast<unsigned>(a_option); }

	struct WordInfo
	{
		std::string_view name;
		Group            group;
		std::uint32_t    options;  // Bit()s, kElse aside
		bool             onTalk;   // means something for a scene or a line
	};

	inline constexpr std::array<WordInfo, static_cast<std::size_t>(Word::kCount)> WORDS{ {
		{ "share", Group::kSharing, 0, false },
		{ "dont-share", Group::kSharing, 0, false },
		{ "own-choice", Group::kSharing, 0, false },
		{ "everyone-moves", Group::kMoving, Bit(Option::kWarn), true },
		{ "near-moves", Group::kMoving, Bit(Option::kWarn) | Bit(Option::kWithin) | Bit(Option::kFar), true },
		{ "only-doer", Group::kMoving, 0, true },
		{ "no-move", Group::kMoving, 0, true },
		{ "hostile", Group::kFighting, Bit(Option::kFaction) | Bit(Option::kWhen), true },
		{ "not-hostile", Group::kFighting, 0, true },
		{ "takes", Group::kControls, Bit(Option::kWhat), true },
		{ "gives-back", Group::kControls, Bit(Option::kWhat), true },
		{ "reward-everyone", Group::kRewards, 0, true },
		{ "reward-doer", Group::kRewards, 0, true },
		{ "quest-item", Group::kItems, Bit(Option::kAlias), true },
		{ "changes-character", Group::kCharacter, Bit(Option::kWho), true },
		{ "host-picks", Group::kNone, 0, false },
		{ "carries", Group::kCarries, Bit(Option::kProperty) | Bit(Option::kScript) | Bit(Option::kGlobal), true },
		{ "any-order", Group::kNone, 0, false },
	} };

	inline constexpr std::array<std::string_view, static_cast<std::size_t>(Option::kCount)> OPTIONS{ "warn", "within", "far", "faction", "when", "what", "alias", "who", "property", "script",
		"global", "else" };

	constexpr const WordInfo& InfoOf(Word a_word) { return WORDS[static_cast<std::size_t>(a_word)]; }

	// The words a mod acts on; the others are reserved for it.
	class Support
	{
	public:
		constexpr Support() = default;
		constexpr Support(std::initializer_list<Word> a_words)
		{
			for (const auto w : a_words) {
				_bits |= 1u << static_cast<unsigned>(w);
			}
		}
		static constexpr Support All()
		{
			Support s;
			s._bits = (1u << static_cast<unsigned>(Word::kCount)) - 1;
			return s;
		}
		constexpr bool Has(Word a_word) const { return (_bits & (1u << static_cast<unsigned>(a_word))) != 0; }

	private:
		std::uint32_t _bits = 0;
	};

	// A quest, a scene, a faction...: by its ID within a plugin or by its editor ID. No plugin: the file's own.
	struct Record
	{
		std::string                  plugin;
		std::string                  editorId;  // "" when named by its ID
		std::optional<std::uint32_t> local;

		bool Named() const { return local || !editorId.empty(); }
		bool operator==(const Record&) const = default;
	};

	enum class PartKind : std::uint8_t
	{
		kAll,
		kStages,
		kScene,
		kLine,
	};

	struct Part
	{
		PartKind      kind = PartKind::kAll;
		std::uint16_t first = 0;
		std::uint16_t last = 0;
		Record        talk;  // the scene or the line
	};

	enum class What : std::uint8_t
	{
		kNone,
		kScreen,
		kControls,
		kSaving,
	};

	struct Rule
	{
		Record                       quest;
		Part                         part;
		Word                         word = Word::kShare;
		std::optional<std::uint32_t> warn;    // seconds
		std::optional<std::uint32_t> within;  // units
		bool                         farMark = false;
		bool                         everyone = false;  // who=everyone
		What                         what = What::kNone;
		Record                       faction;
		Record                       whenQuest;
		std::uint16_t                whenStage = 0;
		std::string                  alias, property, script;
		Record                       global;
		std::string                  reason;
		int                          line = 0;
	};

	struct Mistake
	{
		int         line = 0;
		std::string text;
	};

	struct File
	{
		bool                 refused = false;
		std::string          why;  // why it was refused
		int                  version = 0;  // above VERSION: newer, read all the same
		std::string          plugin;
		std::vector<Rule>    rules;
		std::vector<Mistake> mistakes;  // the first MAX_MISTAKES
		std::size_t          mistakeCount = 0;
	};

	namespace Detail
	{
		constexpr char Lower(char a_c) { return a_c >= 'A' && a_c <= 'Z' ? static_cast<char>(a_c + 32) : a_c; }
		constexpr bool Digit(char a_c) { return a_c >= '0' && a_c <= '9'; }
		constexpr bool Letter(char a_c) { return Lower(a_c) >= 'a' && Lower(a_c) <= 'z'; }

		constexpr bool Same(std::string_view a_a, std::string_view a_b)
		{
			return a_a.size() == a_b.size() && std::equal(a_a.begin(), a_a.end(), a_b.begin(), [](char x, char y) { return Lower(x) == Lower(y); });
		}

		// Text for the log: no control character (C0, DEL, and C1 as UTF-8 writes it)
		inline std::string Clean(std::string_view a_text, std::size_t a_most = MAX_WORD)
		{
			std::string out;
			for (std::size_t k = 0; k < a_text.size() && out.size() < a_most; ++k) {
				const auto c = static_cast<unsigned char>(a_text[k]);
				if (c == 0xC2 && k + 1 < a_text.size() && static_cast<unsigned char>(a_text[k + 1]) >= 0x80 && static_cast<unsigned char>(a_text[k + 1]) < 0xA0) {
					out += '?';
					++k;
				} else {
					out += c < 0x20 || c == 0x7F ? '?' : a_text[k];
				}
			}
			while (!out.empty() && a_text.size() > a_most && (static_cast<unsigned char>(out.back()) & 0xC0) == 0x80) {
				out.pop_back();  // not half a character at the cut
			}
			if (!out.empty() && a_text.size() > a_most && static_cast<unsigned char>(out.back()) >= 0xC0) {
				out.pop_back();
			}
			return out;
		}

		// letters, digits, _, - and :
		constexpr bool IsName(std::string_view a_text)
		{
			return !a_text.empty() && a_text.size() <= MAX_WORD && std::ranges::all_of(a_text, [](char c) { return Letter(c) || Digit(c) || c == '_' || c == '-' || c == ':'; });
		}

		constexpr std::optional<std::uint32_t> Number(std::string_view a_text, std::uint32_t a_most)
		{
			if (a_text.empty() || a_text.size() > 9) {
				return std::nullopt;
			}
			std::uint32_t n = 0;
			for (const char c : a_text) {
				if (!Digit(c)) {
					return std::nullopt;
				}
				n = n * 10 + static_cast<std::uint32_t>(c - '0');
			}
			return n <= a_most ? std::optional{ n } : std::nullopt;
		}

		// 0x and up to six hex digits
		constexpr std::optional<std::uint32_t> Local(std::string_view a_text)
		{
			if (a_text.size() < 3 || a_text.size() > 8 || a_text[0] != '0' || Lower(a_text[1]) != 'x') {
				return std::nullopt;
			}
			std::uint32_t n = 0;
			for (const char raw : a_text.substr(2)) {
				const char c = Lower(raw);
				if (!Digit(c) && !(c >= 'a' && c <= 'f')) {
					return std::nullopt;
				}
				n = n * 16 + static_cast<std::uint32_t>(Digit(c) ? c - '0' : c - 'a' + 10);
			}
			return n;
		}

		constexpr bool HasExtension(std::string_view a_text)
		{
			const auto end = a_text.size() > 4 ? a_text.substr(a_text.size() - 4) : std::string_view{};
			return Same(end, ".esp") || Same(end, ".esm") || Same(end, ".esl");
		}
	}

	// A plugin's file name: it ends as one, and could be no path.
	constexpr bool IsPluginName(std::string_view a_name)
	{
		return Detail::HasExtension(a_name) && a_name.size() <= MAX_WORD && a_name.find("..") == std::string_view::npos &&
		       std::ranges::none_of(a_name, [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F || std::string_view{ "/\\:|\"*?<>" }.find(c) != std::string_view::npos; });
	}

	// "0x0012AB", "EditorId", "Other.esm:0x0012AB", "Other.esm:EditorId"
	inline std::optional<Record> ParseRecord(std::string_view a_text)
	{
		Record record;
		if (const auto colon = a_text.find(':'); colon != std::string_view::npos && Detail::HasExtension(a_text.substr(0, colon))) {
			if (!IsPluginName(a_text.substr(0, colon))) {
				return std::nullopt;
			}
			record.plugin = a_text.substr(0, colon);
			a_text = a_text.substr(colon + 1);
		}
		if (a_text.size() > 1 && a_text[0] == '0' && Detail::Lower(a_text[1]) == 'x') {
			record.local = Detail::Local(a_text);
			return record.local ? std::optional{ record } : std::nullopt;
		}
		if (!Detail::IsName(a_text)) {
			return std::nullopt;
		}
		record.editorId = a_text;
		return record;
	}

	inline std::optional<Part> ParsePart(std::string_view a_text)
	{
		Part part;
		if (a_text == "*") {
			return part;
		}
		const auto starts = [&](std::string_view a_with) { return a_text.size() > a_with.size() && Detail::Same(a_text.substr(0, a_with.size()), a_with); };
		for (const auto& [prefix, kind] : { std::pair{ std::string_view{ "scene:" }, PartKind::kScene }, { std::string_view{ "line:" }, PartKind::kLine } }) {
			if (starts(prefix)) {
				auto record = ParseRecord(a_text.substr(prefix.size()));
				if (!record || (kind == PartKind::kLine && !record->local)) {
					return std::nullopt;  // a line has no editor ID
				}
				part.kind = kind;
				part.talk = std::move(*record);
				return part;
			}
		}
		const auto dash = a_text.find('-');
		const auto first = Detail::Number(a_text.substr(0, dash), 65535);
		const auto last = dash == std::string_view::npos ? first : Detail::Number(a_text.substr(dash + 1), 65535);
		if (!first || !last || *last < *first) {
			return std::nullopt;
		}
		part.kind = PartKind::kStages;
		part.first = static_cast<std::uint16_t>(*first);
		part.last = static_cast<std::uint16_t>(*last);
		return part;
	}

	constexpr std::optional<Word> WordOf(std::string_view a_name)
	{
		for (std::size_t k = 0; k < WORDS.size(); ++k) {
			if (Detail::Same(WORDS[k].name, a_name)) {
				return static_cast<Word>(k);
			}
		}
		return std::nullopt;
	}

	namespace Detail
	{
		struct Words
		{
			std::vector<std::string> list;
			std::string              reason;
			std::string              wrong;  // why the line can't be read
		};

		// A line's words: parted by spaces and tabs, a part in quotes taken whole (at a word's start or after its '='), a #
		// outside quotes the start of the reason.
		inline Words Split(std::string_view a_line)
		{
			Words       out;
			std::size_t k = 0;
			const auto  space = [&](std::size_t a_at) { return a_line[a_at] == ' ' || a_line[a_at] == '\t'; };
			while (k < a_line.size()) {
				if (space(k)) {
					++k;
					continue;
				}
				if (a_line[k] == '#') {
					auto reason = a_line.substr(k + 1);
					while (!reason.empty() && (reason.front() == ' ' || reason.front() == '\t')) {
						reason.remove_prefix(1);
					}
					while (!reason.empty() && (reason.back() == ' ' || reason.back() == '\t')) {
						reason.remove_suffix(1);
					}
					out.reason = Clean(reason, MAX_LINE);
					break;
				}
				std::string word;
				bool        ended = false;
				while (k < a_line.size() && !space(k) && a_line[k] != '#') {
					if (a_line[k] != '"') {
						if (ended) {
							out.wrong = "something right after a closing quote";
							return out;
						}
						word += a_line[k++];
						continue;
					}
					if (ended || (!word.empty() && (word.back() != '=' || word.find('=') != word.size() - 1))) {
						out.wrong = "a quote in the middle of a word";
						return out;
					}
					const auto close = a_line.find('"', k + 1);
					if (close == std::string_view::npos) {
						out.wrong = "a quote that is never closed";
						return out;
					}
					word += a_line.substr(k + 1, close - k - 1);
					k = close + 1;
					ended = true;
				}
				if (word.size() > MAX_WORD * 2 + 16) {
					out.wrong = "a word that is too long";
					return out;
				}
				out.list.push_back(std::move(word));
			}
			return out;
		}

		// A rule's line, or why it is none. a_skip: it is for another game, and says so: no mistake.
		inline std::optional<Rule> ParseRule(const Words& a_words, std::string_view a_game, const Support& a_support, std::string& a_why, bool& a_skip)
		{
			const auto& w = a_words.list;
			if (w.size() < 3) {
				a_why = "a rule needs a quest, a stage and a word";
				return std::nullopt;
			}
			const auto& name = w[2];
			if (!IsName(name)) {
				a_why = "\"" + Clean(name) + "\" can't be a rule word";
				return std::nullopt;
			}
			if (const auto colon = name.find(':'); colon != std::string::npos && !Same(std::string_view{ name }.substr(0, colon), a_game)) {
				a_skip = true;
				return std::nullopt;
			}
			Rule       rule;
			const auto quest = ParseRecord(w[0]);
			const auto part = ParsePart(w[1]);
			if (!quest) {
				a_why = "\"" + Clean(w[0]) + "\" names no quest";
				return std::nullopt;
			}
			if (!part) {
				a_why = "\"" + Clean(w[1]) + "\" is no stage, range, scene, line or *";
				return std::nullopt;
			}
			rule.quest = *quest;
			rule.part = *part;
			rule.reason = a_words.reason;
			if (w.size() - 3 > MAX_OPTIONS) {
				a_why = "more options than " + std::to_string(MAX_OPTIONS);
				return std::nullopt;
			}
			std::vector<std::pair<std::string_view, std::string_view>> options;
			std::string_view                                           instead;
			for (std::size_t k = 3; k < w.size(); ++k) {
				const std::string_view text = w[k];
				const auto             eq = text.find('=');
				if (eq == std::string_view::npos || eq == 0 || eq + 1 == text.size() || text.size() - eq - 1 > MAX_WORD) {
					a_why = "\"" + Clean(text) + "\" is no key=value";
					return std::nullopt;
				}
				const auto key = text.substr(0, eq);
				if (std::ranges::any_of(options, [&](const auto& o) { return Same(o.first, key); }) || (Same(key, "else") && !instead.empty())) {
					a_why = "\"" + Clean(key) + "\" twice";
					return std::nullopt;
				}
				if (Same(key, "else")) {
					instead = text.substr(eq + 1);
				} else {
					options.emplace_back(key, text.substr(eq + 1));
				}
			}
			auto word = WordOf(name);
			if (!word || !a_support.Has(*word)) {
				const auto other = instead.empty() ? std::nullopt : WordOf(instead);
				if (!other || !a_support.Has(*other)) {
					a_why = (word ? "the word \"" + Clean(name) + "\" is not supported yet" : "\"" + Clean(name) + "\" is no word this version knows") +
					        (instead.empty() ? "" : ", nor is its else=\"" + Clean(instead) + "\"");
					return std::nullopt;
				}
				word = other;
				options.clear();
			}
			rule.word = *word;
			const auto& info = InfoOf(*word);
			if (!info.onTalk && (part->kind == PartKind::kScene || part->kind == PartKind::kLine)) {
				a_why = "\"" + std::string{ info.name } + "\" means nothing for a scene or a line";
				return std::nullopt;
			}
			for (const auto& [key, value] : options) {
				const auto at = std::ranges::find_if(OPTIONS, [&](std::string_view o) { return Same(o, key); });
				const auto option = static_cast<Option>(at - OPTIONS.begin());
				if (at == OPTIONS.end() || (info.options & Bit(option)) == 0) {
					a_why = "\"" + std::string{ info.name } + "\" has no option \"" + Clean(key) + "\"";
					return std::nullopt;
				}
				const auto record = [&](Record& a_into) {
					auto r = ParseRecord(value);
					if (r) {
						a_into = std::move(*r);
					}
					return r.has_value();
				};
				bool ok = true;
				switch (option) {
				case Option::kWarn:
					rule.warn = Number(value, MAX_WARN);
					ok = rule.warn.has_value();
					break;
				case Option::kWithin:
					rule.within = Number(value, MAX_WITHIN);
					ok = rule.within.value_or(0) > 0;
					break;
				case Option::kFar:
					rule.farMark = Same(value, "mark");
					ok = rule.farMark || Same(value, "hold");
					break;
				case Option::kFaction:
					ok = record(rule.faction);
					break;
				case Option::kWhen:
					{
						const auto colon = value.rfind(':');
						const auto whose = colon == std::string_view::npos ? std::nullopt : ParseRecord(value.substr(0, colon));
						const auto stage = colon == std::string_view::npos ? std::nullopt : Number(value.substr(colon + 1), 65535);
						ok = whose && stage;
						if (ok) {
							rule.whenQuest = *whose;
							rule.whenStage = static_cast<std::uint16_t>(*stage);
						}
						break;
					}
				case Option::kWhat:
					rule.what = Same(value, "screen") ? What::kScreen : Same(value, "controls") ? What::kControls : Same(value, "saving") ? What::kSaving : What::kNone;
					ok = rule.what != What::kNone;
					break;
				case Option::kWho:
					rule.everyone = Same(value, "everyone");
					ok = rule.everyone || Same(value, "doer");
					break;
				case Option::kAlias:
				case Option::kProperty:
				case Option::kScript:
					ok = IsName(value);
					(option == Option::kAlias ? rule.alias : option == Option::kProperty ? rule.property : rule.script) = value;
					break;
				case Option::kGlobal:
					ok = record(rule.global);
					break;
				default:
					ok = false;
					break;
				}
				if (!ok) {
					a_why = "\"" + Clean(value) + "\" can't be " + Clean(key) + "=";
					return std::nullopt;
				}
			}
			if (*word == Word::kCarries && rule.property.empty() == !rule.global.Named()) {
				a_why = "carries needs either property= or global=";
				return std::nullopt;
			}
			if (!rule.script.empty() && rule.property.empty()) {
				a_why = "script= goes with property=";
				return std::nullopt;
			}
			return rule;
		}
	}

	// A file's rules. a_game: "fallout4"; a_plugin: the plugin whose file it is.
	inline File Parse(std::string_view a_text, std::string_view a_game, std::string_view a_plugin, const Support& a_support)
	{
		File       file;
		const auto refuse = [&](std::string a_why) {
			file.refused = true;
			file.why = std::move(a_why);
			file.rules.clear();
			return file;
		};
		if (a_text.size() > MAX_FILE) {
			return refuse("it is over " + std::to_string(MAX_FILE / 1024) + " KB");
		}
		if (a_text.starts_with("\xEF\xBB\xBF")) {
			a_text.remove_prefix(3);
		}
		int        number = 0;
		int        header = 0;  // of its three lines, how many were read
		const auto mistake = [&](std::string a_why) {
			if (++file.mistakeCount <= MAX_MISTAKES) {
				file.mistakes.push_back({ number, std::move(a_why) });
			}
		};
		while (!a_text.empty()) {
			++number;
			const auto end = a_text.find_first_of("\r\n");
			const auto line = a_text.substr(0, end);
			if (end == std::string_view::npos) {
				a_text = {};
			} else {
				a_text.remove_prefix(end + (a_text.substr(end).starts_with("\r\n") ? 2 : 1));
			}
			if (line.size() > MAX_LINE) {
				if (header < 3) {
					return refuse("line " + std::to_string(number) + " is over " + std::to_string(MAX_LINE) + " bytes, before the file's first three lines are read");
				}
				mistake("over " + std::to_string(MAX_LINE) + " bytes");
				continue;
			}
			const auto words = Detail::Split(line);
			if (words.list.empty() && words.wrong.empty()) {
				continue;
			}
			if (header < 3) {
				constexpr std::array<std::string_view, 3> KEYS{ "coop-rules", "game", "plugin" };
				if (!words.wrong.empty() || words.list.size() != 2 || !Detail::Same(words.list[0], KEYS[static_cast<std::size_t>(header)])) {
					return refuse("line " + std::to_string(number) + " should be \"" + std::string{ KEYS[static_cast<std::size_t>(header)] } + " ...\"");
				}
				const auto& value = words.list[1];
				if (header == 0) {
					const auto version = Detail::Number(value, 999999);
					if (!version || *version == 0) {
						return refuse("\"" + Detail::Clean(value) + "\" is no version");
					}
					file.version = static_cast<int>(*version);
				} else if (header == 1) {
					if (!Detail::Same(value, a_game)) {
						return refuse("it is for another game (" + Detail::Clean(value) + ")");
					}
				} else {
					if (!IsPluginName(value) || !Detail::Same(value, a_plugin)) {
						return refuse("it says it is for " + Detail::Clean(value) + ", not for the plugin it is named after");
					}
					file.plugin = value;
				}
				++header;
				continue;
			}
			if (!words.wrong.empty()) {
				mistake(words.wrong);
				continue;
			}
			std::string why;
			bool        skip = false;
			auto        rule = Detail::ParseRule(words, a_game, a_support, why, skip);
			if (skip) {
				continue;
			}
			if (!rule) {
				mistake(std::move(why));
				continue;
			}
			if (file.rules.size() == MAX_RULES) {
				return refuse("it has more than " + std::to_string(MAX_RULES) + " rules");
			}
			rule->line = number;
			file.rules.push_back(std::move(*rule));
		}
		if (header < 3) {
			return refuse("it doesn't start with the three lines coop-rules, game and plugin");
		}
		return file;
	}

	// ---- which rule counts -------------------------------------------------------------------------------------------

	// Two rules for the same thing: of those that apply to one stage, scene or line, one of them counts.
	inline bool SameSlot(const Rule& a_a, const Rule& a_b)
	{
		const auto group = InfoOf(a_a.word).group;
		if (group != InfoOf(a_b.word).group) {
			return false;
		}
		const auto same = [](const Record& x, const Record& y) { return Detail::Same(x.plugin, y.plugin) && Detail::Same(x.editorId, y.editorId) && x.local == y.local; };
		switch (group) {
		case Group::kNone:
			return a_a.word == a_b.word;
		case Group::kControls:
			return a_a.what == a_b.what;
		case Group::kItems:
			return Detail::Same(a_a.alias, a_b.alias);
		case Group::kCarries:
			return Detail::Same(a_a.property, a_b.property) && Detail::Same(a_a.script, a_b.script) && same(a_a.global, a_b.global);
		default:
			return true;
		}
	}

	// How closely a part names what it is for: higher beats lower, and of equals the later line does.
	constexpr int Closeness(const Part& a_part)
	{
		switch (a_part.kind) {
		case PartKind::kLine:
			return 2'000'001;
		case PartKind::kScene:
			return 2'000'000;
		case PartKind::kStages:
			return 1'000'000 - (a_part.last - a_part.first);
		default:
			return 0;
		}
	}

	// Of a_rules (in the order they were read), those that count where a_applies(rule) holds: one for each slot.
	template <class Applies>
	std::vector<const Rule*> Counting(const std::vector<Rule>& a_rules, Applies&& a_applies)
	{
		std::vector<const Rule*> out;
		for (const auto& rule : a_rules) {
			if (!a_applies(rule)) {
				continue;
			}
			const auto it = std::ranges::find_if(out, [&](const Rule* r) { return SameSlot(*r, rule); });
			if (it == out.end()) {
				out.push_back(&rule);
			} else if (Closeness(rule.part) >= Closeness((*it)->part)) {
				*it = &rule;
			}
		}
		return out;
	}

	constexpr bool OnStage(const Part& a_part, std::uint16_t a_stage)
	{
		return a_part.kind == PartKind::kAll || (a_part.kind == PartKind::kStages && a_part.first <= a_stage && a_stage <= a_part.last);
	}
}
