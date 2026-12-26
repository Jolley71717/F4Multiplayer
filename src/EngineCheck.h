#pragma once

#include "CodePrint.h"
#include "EngineIds.h"
#include "GameVersions.h"

#include <algorithm>
#include <format>
#include <map>
#include <optional>
#include <string>
#include <vector>

// Whether a game version other than the tested one is one the plugin can run in, asked of the game itself before any hook
// goes in. The plugin's IDs are looked up in the player's Address Library (CommonLib's own lookup answers a number the file
// lacks with the next number's address, so a missing one must never reach it), and what they lead to is compared with
// 1.11.240's: a function by its code, a global by the game's own references to it, a vtable or type by its name.
//
// What does not match turns off the part that needs it. If the core needs it, or if too much of the code differs, the
// mod stays off as a whole: a wrong address or a moved field could spoil a save.
//
// The decisions only, so they are unit tested. EngineCheck.cpp reads the running game, the tests a file.
namespace EngineCheck
{
	using EngineIds::Feature;
	using EngineIds::Kind;

	// The game as it is read. Addresses are offsets into the game's image.
	class Game
	{
	public:
		virtual ~Game() = default;

		[[nodiscard]] virtual std::optional<std::uint32_t>  Find(std::uint32_t a_id) const = 0;                          // the Address Library's, that number exactly
		[[nodiscard]] virtual std::uint32_t                 Length(std::uint32_t a_at) const = 0;                        // to the library's next address, 0 when it has none
		[[nodiscard]] virtual std::uint32_t                 Unwind(std::uint32_t a_at) const = 0;                        // the length of the function that starts there by the game's unwind table, pieces chained to it and right after it too, or 0
		[[nodiscard]] virtual std::span<const std::uint8_t> Bytes(std::uint32_t a_at, std::uint32_t a_size) const = 0;  // empty unless all of it can be read
		[[nodiscard]] virtual std::uint64_t                 Base() const = 0;                                            // where the image is, as its pointers have it
	};

	inline constexpr std::uint32_t LONGEST_FUNCTION = 0x20000;

	// A function's code, without the padding after it.
	inline std::span<const std::uint8_t> Body(const Game& a_game, std::uint32_t a_at)
	{
		const auto unwind = a_game.Unwind(a_at);
		const auto length = unwind != 0 ? unwind : a_game.Length(a_at);
		if (length == 0 || length > LONGEST_FUNCTION) {
			return {};
		}
		auto code = a_game.Bytes(a_at, length);
		while (unwind == 0 && !code.empty() && code.back() == 0xCC) {
			code = code.first(code.size() - 1);
		}
		return code;
	}

	inline std::uint64_t Print(const Game& a_game, std::uint32_t a_at)
	{
		const auto code = Body(a_game, a_at);
		return code.empty() ? 0 : CodePrint::Of(code, a_at).value_or(0);
	}

	// Whether a function starts with a jump out of it, as one that another plugin hooked does.
	inline bool Hooked(const Game& a_game, std::uint32_t a_at)
	{
		const auto start = a_game.Bytes(a_at, 2);
		return !start.empty() && (start[0] == 0xE9 || (start[0] == 0xFF && start[1] == 0x25));
	}

	// The name in a type descriptor (after its vtable and its spare pointer), as a number, or 0. The name of an anonymous
	// namespace is another in each build of the game (".?AVAddItemFunctor@?A0xcf422680@GameScript@@"), so its eight digits
	// are left out.
	inline std::uint64_t TypePrint(const Game& a_game, std::uint32_t a_at, std::uint32_t a_offset = 0)
	{
		auto hash = CodePrint::HASH_START;
		for (std::uint32_t i = 0; i < 4; ++i) {
			hash = CodePrint::Hash(hash, static_cast<std::uint8_t>(a_offset >> (8 * i)));
		}
		constexpr std::string_view ANONYMOUS = "?A0x";
		std::size_t                matched = 0;
		for (std::uint32_t i = 0; i < 1024; ++i) {
			const auto byte = a_game.Bytes(a_at + 16 + i, 1);
			if (byte.empty() || (i == 0 && byte[0] != '.')) {  // ".?AVActor@@"
				return 0;
			}
			if (byte[0] == 0) {
				return hash;
			}
			hash = CodePrint::Hash(hash, byte[0]);
			matched = byte[0] == static_cast<std::uint8_t>(ANONYMOUS[matched]) ? matched + 1 : byte[0] == '?' ? 1 : 0;
			if (matched == ANONYMOUS.size()) {
				matched = 0;
				i += 8;
			}
		}
		return 0;
	}

	// A vtable's class and which of its vtables it is, as a number, or 0: the pointer before it leads to a record with
	// both (signature, offset in the object, a third number, the type descriptor's image offset).
	inline std::uint64_t VtablePrint(const Game& a_game, std::uint32_t a_at)
	{
		const auto pointer = a_at >= 8 ? a_game.Bytes(a_at - 8, 8) : std::span<const std::uint8_t>{};
		if (pointer.empty()) {
			return 0;
		}
		const auto low = static_cast<std::uint32_t>(CodePrint::ReadInt(pointer, 0));
		const auto high = static_cast<std::uint32_t>(CodePrint::ReadInt(pointer, 4));
		const auto record = (static_cast<std::uint64_t>(high) << 32 | low) - a_game.Base();
		const auto fields = record < 0x80000000 ? a_game.Bytes(static_cast<std::uint32_t>(record), 16) : std::span<const std::uint8_t>{};
		if (fields.empty() || CodePrint::ReadInt(fields, 0) != 1) {
			return 0;
		}
		return TypePrint(a_game, static_cast<std::uint32_t>(CodePrint::ReadInt(fields, 12)), static_cast<std::uint32_t>(CodePrint::ReadInt(fields, 4)));
	}

	// Where a witness's code leads in this game, or nothing when the code there is not what it was.
	inline std::optional<std::uint32_t> Ask(const Game& a_game, const EngineIds::Witness& a_witness)
	{
		const auto function = a_game.Find(a_witness.function);
		if (!function) {
			return std::nullopt;
		}
		const auto at = *function + a_witness.at;
		const auto bytes = a_game.Bytes(at - 2, 6);
		if (bytes.empty() || bytes[0] != a_witness.before[0] || bytes[1] != a_witness.before[1]) {
			return std::nullopt;
		}
		return static_cast<std::uint32_t>(static_cast<std::int64_t>(at) + 4 + a_witness.after + CodePrint::ReadInt(bytes, 2));
	}

	// How the game's references to a global answer for an address.
	struct Vote
	{
		std::uint32_t                agree = 0;
		std::uint32_t                against = 0;
		std::optional<std::uint32_t> other;  // what two or more of those against all lead to
	};

	inline Vote Count(const Game& a_game, std::span<const EngineIds::Witness> a_witnesses, std::uint32_t a_id, std::optional<std::uint32_t> a_at)
	{
		Vote vote;
		bool split = false;
		for (const auto& witness : a_witnesses) {
			if (witness.id != a_id) {
				continue;
			}
			const auto to = Ask(a_game, witness);
			if (!to) {
				continue;
			}
			if (to == a_at) {
				++vote.agree;
				continue;
			}
			split = split || (vote.other && *vote.other != *to);
			vote.other = to;
			++vote.against;
		}
		if (split || vote.against < 2) {
			vote.other.reset();
		}
		return vote;
	}

	// Of the functions compared, this many in a hundred may have other code at the same length. More than a few is what a
	// structure whose fields moved looks like, and the plugin reads and writes the game's structures by 1.11.240's offsets.
	inline constexpr std::size_t MOST_CHANGED_PERCENT = 5;

	struct Report
	{
		std::size_t ids = 0;
		std::size_t byFamily = 0;  // found under the family's own number, or by the witnesses alone
		std::size_t compared = 0;  // functions
		std::size_t same = 0;
		std::size_t known = 0;     // other code, but one of KNOWN_CODE
		std::size_t globals = 0;
		std::size_t proven = 0;  // globals the game's own code agreed on
		std::size_t types = 0;   // vtables and types, each checked by name

		std::vector<std::uint32_t> missing;   // no address, or a wrong one
		std::vector<std::uint32_t> changed;   // the same length, other code
		std::vector<std::uint32_t> resized;   // another length
		std::vector<std::uint32_t> unread;    // functions with no fingerprint to compare
		std::vector<std::uint32_t> unproven;  // globals taken on their number alone
		std::uint32_t              off = 0;   // Bit of each part turned off
		std::map<Feature, std::string> why;
		std::vector<std::pair<std::uint32_t, std::uint32_t>> added;  // ID and address, for the lookup to answer with

		[[nodiscard]] bool TooDifferent() const { return changed.size() * 100 > compared * MOST_CHANGED_PERCENT; }
		[[nodiscard]] bool MayRun() const { return (off & EngineIds::Bit(Feature::kCore)) == 0; }
		[[nodiscard]] bool On(Feature a_feature) const { return MayRun() && (off & EngineIds::Bit(a_feature)) == 0; }
	};

	struct Lists
	{
		std::span<const EngineIds::Row>      table = EngineIds::TABLE;
		std::span<const EngineIds::Witness>  witnesses = EngineIds::WITNESSES;
		std::span<const EngineIds::FamilyId> families = EngineIds::FAMILY_IDS;
		std::span<const EngineIds::KnownCode> known = EngineIds::KNOWN_CODE;
	};

	inline Report Run(const Game& a_game, GameVersions::Family a_family, const Lists& a_lists = {})
	{
		Report     report;
		const auto turnOff = [&](const EngineIds::Row& a_row, std::string_view a_what) {
			for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(Feature::kCount); ++i) {
				if ((a_row.features & (1u << i)) != 0) {
					report.off |= 1u << i;
					report.why.try_emplace(static_cast<Feature>(i), std::format("ID {} {}", a_row.id, a_what));
				}
			}
		};
		const auto missing = [&](const EngineIds::Row& a_row, std::string_view a_what) {
			report.missing.push_back(a_row.id);
			turnOff(a_row, a_what);
		};
		for (const auto& row : a_lists.table) {
			++report.ids;
			auto        at = a_game.Find(row.id);
			const auto* family = [&]() -> const EngineIds::FamilyId* {
				const auto it = std::ranges::find(a_lists.families, row.id, &EngineIds::FamilyId::anniversary);
				return a_family == GameVersions::Family::kAnniversary || it == a_lists.families.end() ? nullptr : &*it;
			}();
			if (family) {
				const auto number = a_family == GameVersions::Family::kNextGen ? family->nextGen : family->oldGen;
				at = number != 0 ? a_game.Find(number) : std::nullopt;
			}
			switch (row.kind) {
			case Kind::kFunction:
			case Kind::kData:
				{
					const bool function = row.kind == Kind::kFunction;
					const auto print = function && at && row.print != 0 ? Print(a_game, *at) : 0;
					// A number of another family's is only a claim. The function's own code or the game's references prove it.
					if (!function || (family && (print == 0 || print != row.print))) {
						const auto vote = Count(a_game, a_lists.witnesses, row.id, at);
						if (family && vote.agree == 0 && vote.other) {
							at = vote.other;
						} else if (vote.against != 0) {
							missing(row, "leads somewhere else in this game");
							break;
						} else if (at && vote.agree == 0) {
							if (family) {
								at.reset();
							} else {
								report.unproven.push_back(row.id);
							}
						}
						report.proven += !function && at && (vote.agree != 0 || vote.other) ? 1 : 0;
					}
					if (!at) {
						missing(row, "is not known in this game");
						break;
					}
					if (family) {
						++report.byFamily;
						report.added.emplace_back(row.id, *at);
					}
					if (!function) {
						++report.globals;
						break;
					}
					if (row.print == 0) {
						report.unread.push_back(row.id);
						break;
					}
					++report.compared;
					const auto now = Print(a_game, *at);
					if (now == row.print) {
						++report.same;
						break;
					}
					(a_game.Length(*at) == row.length ? report.changed : report.resized).push_back(row.id);
					if (std::ranges::any_of(a_lists.known, [&](const EngineIds::KnownCode& a_one) { return a_one.id == row.id && a_one.print == now; })) {
						++report.known;
						break;
					}
					// In the core another plugin's hook is no reason to stay off, but code nobody has read is: it may be a moved field.
					const bool core = (row.features & EngineIds::Bit(Feature::kCore)) != 0;
					if (core ? !Hooked(a_game, *at) : std::ranges::find(EngineIds::CALLERS, row.id) == EngineIds::CALLERS.end()) {
						turnOff(row, core ? "has other code in this game, which nobody has looked at" : "has other code in this game, or another plugin changed it");
					}
					break;
				}
			case Kind::kVtable:
			case Kind::kType:
				if (!at) {
					missing(row, "is not known in this game");
					break;
				}
				if ((row.kind == Kind::kVtable ? VtablePrint(a_game, *at) : TypePrint(a_game, *at)) != row.print) {
					missing(row, "is another class in this game");
					break;
				}
				if (row.kind == Kind::kVtable && a_game.Length(*at) != row.length) {
					report.resized.push_back(row.id);
					if (std::ranges::find(EngineIds::LONGER_VTABLES, row.id) == EngineIds::LONGER_VTABLES.end()) {
						missing(row, "has other entries in this game");
						break;
					}
				}
				if (family) {
					++report.byFamily;
					report.added.emplace_back(row.id, *at);
				}
				++report.types;
				break;
			}
		}
		if (report.TooDifferent()) {
			report.off |= EngineIds::Bit(Feature::kCore);
			report.why.try_emplace(Feature::kCore, std::format("{} of {} functions have other code at the same length, so the game's structures may differ", report.changed.size(), report.compared));
		}
		return report;
	}

	inline std::string Numbers(std::span<const std::uint32_t> a_ids)
	{
		constexpr std::size_t MOST = 60;
		std::string           text;
		for (std::size_t i = 0; i < a_ids.size() && i < MOST; ++i) {
			text += std::format("{}{}", i == 0 ? "" : " ", a_ids[i]);
		}
		return a_ids.size() > MOST ? text + std::format(" and {} more", a_ids.size() - MOST) : text;
	}

	struct Line
	{
		bool        warn = false;
		std::string text;
	};

	// The check's part of the log, which is what a run in a version nobody tested has to tell us.
	inline std::vector<Line> Lines(const Report& a_report)
	{
		std::vector<Line> lines;
		lines.push_back({ false, std::format("Engine check: {} IDs, {} missing or wrong, {} found by this game family's own numbers", a_report.ids, a_report.missing.size(), a_report.byFamily) });
		lines.push_back({ false, std::format("Engine check: {} of {} functions have 1.11.240's code, {} changed at the same length, {} functions or vtables of another length, {} of the changed ones known", a_report.same,
									 a_report.compared, a_report.changed.size(), a_report.resized.size(), a_report.known) });
		lines.push_back({ false, std::format("Engine check: {} of {} globals confirmed by the game's own code, {} vtables and types by name", a_report.proven, a_report.globals, a_report.types) });
		const auto list = [&](std::string_view a_what, const std::vector<std::uint32_t>& a_ids) {
			if (!a_ids.empty()) {
				lines.push_back({ true, std::format("Engine check: {}: {}", a_what, Numbers(a_ids)) });
			}
		};
		list("missing or wrong", a_report.missing);
		list("changed at the same length", a_report.changed);
		list("another length", a_report.resized);
		list("functions not compared", a_report.unread);
		list("globals taken on their number alone", a_report.unproven);
		if (!a_report.MayRun()) {
			const auto it = a_report.why.find(Feature::kCore);
			lines.push_back({ true, std::format("Engine check: F4Multiplayer can't run in this game: {}", it == a_report.why.end() ? "" : it->second) });
			return lines;
		}
		for (const auto& [feature, why] : a_report.why) {
			if (const auto part = EngineIds::PartOf(feature)) {
				lines.push_back({ true, std::format("Engine check: {} is off ({}): {}", part->name, why, part->without) });
			}
		}
		if (a_report.why.empty()) {
			lines.push_back({ false, "Engine check: every part of the mod is on" });
		}
		return lines;
	}

	// ---- The running game (EngineCheck.cpp, in the plugin only) ----

	// On the tested version does nothing and answers true. On an experimental one runs the check, logs it, and gives the ID
	// lookup the addresses this family has under other numbers. On one of GameVersions::LOOKED_AT only runs the
	// check and logs it. False: the mod must stay off. Before any other REL::ID.
	[[nodiscard]] bool Allowed(const GameVersions::Version& a_game);

	[[nodiscard]] bool Experimental();        // the running game is one of GameVersions::EXPERIMENTAL
	[[nodiscard]] bool On(Feature a_feature);  // always on the tested version

	// A function's code, on an experimental version (HookChain::Site searches it), and whether a place in it comes before the
	// library's next address.
	[[nodiscard]] std::span<const std::uint8_t> CodeAt(std::uintptr_t a_function);
	[[nodiscard]] bool                          Holds(std::uintptr_t a_function, std::size_t a_offset, std::size_t a_size);

	// A part's Install, unless the check turned the part off.
	template <class Fn>
	void Install(Feature a_feature, Fn a_install)
	{
		if (On(a_feature)) {
			(void)a_install();
		}
	}
}
