// The table of everything the plugin names in the game (src/EngineIds.inl) against the source, and, where the files are,
// against each game version's Address Library file and the tested game itself. None of those files is in the repository.
//
//   F4MP_ADDRESS_FILES     a folder with version-1-11-191-0.bin and the like
//   F4MP_GAME_FOLDER       a 1.11.240 game's folder (Fallout4.exe)
//   F4MP_OLD_GAMES         a folder with <version>\game\Fallout4.exe for older versions, such as 1.11.191
//   F4MP_WRITE_ENGINE_IDS  a file to write a new EngineIds.inl to (needs both of the above)

#include "Test.h"

#include "EngineCheck.h"
#include "GameFiles.h"
#include "SourceTree.h"

#include "game/HookChain.h"

#include <charconv>
#include <cstring>
#include <map>
#include <set>

namespace
{
	using namespace EngineCheck;
	using EngineIds::Bit;
	using GameVersions::Version;

	// Vtables and types CommonLibF4's inline code uses for the plugin (it makes such objects, or casts to them), which no
	// name in src/ shows.
	constexpr std::array<std::string_view, 10> LIBRARY_VTABLES{ "NEW_REFR_DATA", "BSExtraData", "BGSObjectInstanceExtra", "ExtraOutfitItem", "ExtraInstanceData", "NiAVObject", "NiRefObject", "NiObject",
		"NiObjectNET", "NiNode" };
	constexpr std::array<std::string_view, 3> LIBRARY_TYPES{ "TESObjectREFR", "TESForm", "IMenu" };

	// What a version's file may lack, all of it CreationsReply's, which is then off (EngineCheck::Install) and looks up neither.
	// 1.11.240 alone has 11752899 (+B04960), its callback for the Creations server's answer: up to 1.11.221 another function,
	// 4483068, is in its place. Next-gen has no function at all there, between 2224556 and 2224557, and no vtable like the
	// callback's (4824486, +253FF98) between 550000 and 1208104, so there is no number for either to stand in FAMILY_IDS.
	constexpr std::array<std::uint32_t, 1> NOT_BEFORE_240{ 11752899 };
	constexpr std::array<std::uint32_t, 2> NOT_IN_NEXT_GEN{ 4824486, 11752899 };

	std::string FileName(const Version& a_version) { return std::format("version-{}-{}-{}-{}.bin", a_version.major, a_version.minor, a_version.build, a_version.sub); }

	std::string ReadFile(const std::filesystem::path& a_file) { return SourceTree::Read(a_file); }

	template <class T>
	T At(std::string_view a_bytes, std::size_t a_at)
	{
		T value{};
		if (a_at + sizeof(T) <= a_bytes.size()) {
			std::memcpy(&value, a_bytes.data() + a_at, sizeof(T));
		}
		return value;
	}

	// An Address Library file.
	struct Library
	{
		std::map<std::uint32_t, std::uint32_t> ids;
		std::vector<std::uint32_t>             addresses;

		explicit Library(const std::filesystem::path& a_file)
		{
			const auto  bytes = ReadFile(a_file);
			const auto  count = At<std::uint64_t>(bytes, 0);
			for (std::uint64_t i = 0; i < count && 8 + i * 16 + 16 <= bytes.size(); ++i) {
				const auto at = static_cast<std::uint32_t>(At<std::uint64_t>(bytes, 16 + i * 16));
				ids.emplace_hint(ids.end(), static_cast<std::uint32_t>(At<std::uint64_t>(bytes, 8 + i * 16)), at);
				addresses.push_back(at);
			}
			std::ranges::sort(addresses);
			const auto twice = std::ranges::unique(addresses);
			addresses.erase(twice.begin(), twice.end());
		}
		std::optional<std::uint32_t> Find(std::uint32_t a_id) const
		{
			const auto it = ids.find(a_id);
			return it == ids.end() ? std::nullopt : std::optional{ it->second };
		}
		std::uint32_t Length(std::uint32_t a_at) const
		{
			const auto it = std::ranges::upper_bound(addresses, a_at);
			return it == addresses.end() ? 0 : *it - a_at;
		}
		std::optional<std::uint32_t> LengthOf(std::uint32_t a_id) const
		{
			const auto at = Find(a_id);
			return at ? std::optional{ Length(*at) } : std::nullopt;
		}
	};

	// The tested game, read from its file.
	class FileGame final : public Game
	{
	public:
		struct Section
		{
			std::string   name;
			std::uint32_t at = 0;
			std::uint32_t size = 0;
			std::uint32_t raw = 0;
			std::uint32_t rawSize = 0;
		};

		const Library&                         library;
		std::string                            file;
		std::vector<Section>                   sections;
		std::map<std::uint32_t, std::uint32_t> functions;  // the unwind table, start and end
		std::set<std::uint32_t>                chained;    // the starts that are a further piece of the function before
		std::uint64_t                          base = 0;

		FileGame(const std::filesystem::path& a_exe, const Library& a_library) :
			library(a_library), file(ReadFile(a_exe))
		{
			const auto pe = At<std::uint32_t>(file, 0x3C);
			const auto count = At<std::uint16_t>(file, pe + 6);
			const auto optional = At<std::uint16_t>(file, pe + 20);
			base = At<std::uint64_t>(file, pe + 24 + 24);
			for (std::uint32_t i = 0; i < count; ++i) {
				const auto at = pe + 24u + optional + i * 40u;
				sections.push_back({ std::string{ file.substr(at, 8).c_str() }, At<std::uint32_t>(file, at + 12), At<std::uint32_t>(file, at + 8), At<std::uint32_t>(file, at + 20), At<std::uint32_t>(file, at + 16) });
			}
			for (const auto& section : sections) {
				for (std::uint32_t at = 0; section.name == ".pdata" && at + 12 <= section.size; at += 12) {
					if (const auto begin = At<std::uint32_t>(file, section.raw + at); begin != 0) {
						functions.emplace(begin, At<std::uint32_t>(file, section.raw + at + 4));
						if (const auto info = Bytes(At<std::uint32_t>(file, section.raw + at + 8), 1); !info.empty() && (info[0] >> 3 & 4) != 0) {
							chained.insert(begin);
						}
					}
				}
			}
		}

		std::optional<std::uint32_t> Find(std::uint32_t a_id) const override { return library.Find(a_id); }
		std::uint32_t                Length(std::uint32_t a_at) const override { return library.Length(a_at); }
		std::uint32_t                Unwind(std::uint32_t a_at) const override
		{
			const auto first = functions.find(a_at);
			if (first == functions.end()) {
				return 0;
			}
			auto end = first->second;
			for (auto next = functions.find(end); next != functions.end() && chained.contains(end); next = functions.find(end)) {
				end = next->second;
			}
			return end - a_at;
		}
		std::span<const std::uint8_t> Bytes(std::uint32_t a_at, std::uint32_t a_size) const override
		{
			for (const auto& section : sections) {
				if (a_at >= section.at && a_at + a_size <= section.at + (std::min)(section.size, section.rawSize)) {
					return { reinterpret_cast<const std::uint8_t*>(file.data()) + section.raw + (a_at - section.at), a_size };
				}
			}
			return {};
		}
		std::uint64_t Base() const override { return base; }

		std::string SectionOf(std::uint32_t a_at) const
		{
			for (const auto& section : sections) {
				if (a_at >= section.at && a_at < section.at + section.size) {
					return section.name;
				}
			}
			return {};
		}
	};

	// ---- What the source names ----

	bool IsDigit(char a_char) { return a_char >= '0' && a_char <= '9'; }
	bool IsWord(char a_char) { return IsDigit(a_char) || (a_char >= 'a' && a_char <= 'z') || (a_char >= 'A' && a_char <= 'Z') || a_char == '_'; }

	// Whether what comes before a number is `REL::ID NAME{` or `REL::ID(`.
	bool AfterId(std::string_view a_before)
	{
		const auto trim = [&] {
			while (!a_before.empty() && (a_before.back() == ' ' || a_before.back() == '\t' || a_before.back() == '\n')) {
				a_before.remove_suffix(1);
			}
		};
		trim();
		if (a_before.empty() || (a_before.back() != '{' && a_before.back() != '(')) {
			return false;
		}
		a_before.remove_suffix(1);
		trim();
		if (a_before.ends_with("REL::ID")) {
			return true;
		}
		while (!a_before.empty() && IsWord(a_before.back())) {
			a_before.remove_suffix(1);
		}
		trim();
		return a_before.ends_with("REL::ID");
	}

	// The numbers of the functions and the global data lie here, so a number of that size in the code is one of them, however
	// it is written (a table of hooks' sites holds plain numbers).
	constexpr std::uint32_t FIRST_NUMBER = 2180000;
	constexpr std::uint32_t LAST_NUMBER = 4899999;

	// An ID's numbers for the three families, `{ og, ng, ae }` (src/Runtime.h), count by the last, the Anniversary's. Where
	// the last of a row of plain numbers that starts at a_at begins.
	std::size_t LastOfRow(std::string_view a_text, std::size_t a_at)
	{
		for (auto next = a_at;;) {
			a_at = next;
			while (next < a_text.size() && IsDigit(a_text[next])) {
				++next;
			}
			if (next == a_text.size() || a_text[next] != ',') {
				return a_at;
			}
			next = a_text.find_first_not_of(" \t", next + 1);
			if (next == std::string_view::npos || !IsDigit(a_text[next])) {
				return a_at;
			}
		}
	}

	std::set<std::uint32_t> NumbersIn(std::string_view a_code)
	{
		std::set<std::uint32_t> ids;
		for (std::size_t i = 0; i < a_code.size();) {
			if (!IsDigit(a_code[i]) || (i > 0 && (IsWord(a_code[i - 1]) || a_code[i - 1] == '.'))) {
				++i;
				continue;
			}
			const bool named = AfterId(a_code.substr(i > 120 ? i - 120 : 0, i > 120 ? 120 : i));
			if (named) {
				i = LastOfRow(a_code, i);
			}
			auto end = i;
			while (end < a_code.size() && IsDigit(a_code[end])) {
				++end;
			}
			std::uint32_t id = 0;
			if (end - i >= 4 && end - i <= 9 && (end == a_code.size() || (!IsWord(a_code[end]) && a_code[end] != '.'))) {
				std::from_chars(a_code.data() + i, a_code.data() + end, id);
				if ((id >= FIRST_NUMBER && id <= LAST_NUMBER) || named) {
					ids.insert(id);
				}
			}
			i = end;
		}
		return ids;
	}

	// CommonLibF4's names for vtables and types, each with its numbers.
	std::map<std::string, std::vector<std::uint32_t>> Names(const std::filesystem::path& a_header)
	{
		std::map<std::string, std::vector<std::uint32_t>> names;
		std::istringstream                                in{ ReadFile(a_header) };
		for (std::string line; std::getline(in, line);) {
			const auto open = line.find('{');
			const auto id = std::min(line.find("REL::ID"), line.find("REL::VariantID"));
			if (open == std::string::npos || id == std::string::npos || id > open) {
				continue;
			}
			auto end = open;
			while (end > 0 && !IsWord(line[end - 1])) {
				--end;
			}
			auto begin = end;
			while (begin > 0 && IsWord(line[begin - 1])) {
				--begin;
			}
			auto& ids = names[line.substr(begin, end - begin)];
			for (std::size_t i = open; i < line.size();) {
				if (IsDigit(line[i]) && !IsWord(line[i - 1])) {
					std::uint32_t value = 0;
					i = LastOfRow(line, i);
					const auto to = std::from_chars(line.data() + i, line.data() + line.size(), value).ptr;
					ids.push_back(value);
					i = static_cast<std::size_t>(to - line.data());
				} else {
					++i;
				}
			}
		}
		return names;
	}

	struct Used
	{
		Kind          kind = Kind::kFunction;  // told from data by the game's sections
		std::uint32_t features = 0;
	};

	// Every ID src/ names, with the parts that use it.
	std::map<std::uint32_t, Used> InSource(const std::filesystem::path& a_root)
	{
		const auto                    re = a_root / "lib" / "commonlibf4" / "include" / "RE";
		const auto                    vtables = Names(re / "IDs_VTABLE.h");
		const auto                    types = Names(re / "IDs_RTTI.h");
		std::map<std::uint32_t, Used> used;
		const auto                    add = [&](std::uint32_t a_id, Kind a_kind, std::uint32_t a_feature) {
            auto& one = used[a_id];
            one.kind = a_kind;
            one.features |= a_feature;
		};
		for (const auto& [path, code] : SourceTree::PluginCode(a_root)) {
			const auto file = std::string_view{ path }.substr(4);  // after src/
			if (file.starts_with("EngineIds") || file.starts_with("EngineCheck")) {
				continue;
			}
			const auto feature = Bit(EngineIds::FeatureOf(file));
			for (const auto id : NumbersIn(code)) {
				add(id, Kind::kFunction, feature);
			}
			const auto after = [&](std::string_view a_word, const auto& a_take) {
				for (auto at = code.find(a_word); at != std::string::npos; at = code.find(a_word, at + 1)) {
					auto end = at + a_word.size();
					while (end < code.size() && IsWord(code[end])) {
						++end;
					}
					a_take(code.substr(at + a_word.size(), end - at - a_word.size()), end);
				}
			};
			after("VTABLE::", [&](const std::string& a_name, std::size_t a_end) {
				const auto it = vtables.find(a_name);
				if (it == vtables.end()) {
					return;
				}
				std::size_t index = it->second.size();
				if (a_end + 1 < code.size() && code[a_end] == '[' && IsDigit(code[a_end + 1])) {
					std::from_chars(code.data() + a_end + 1, code.data() + code.size(), index);
				}
				for (std::size_t i = 0; i < it->second.size(); ++i) {
					if (index == it->second.size() || i == index) {
						add(it->second[i], Kind::kVtable, feature);
					}
				}
			});
			after("fallout_cast<RE::", [&](const std::string& a_name, std::size_t) {
				if (const auto it = types.find(a_name); it != types.end()) {
					add(it->second.at(0), Kind::kType, feature);
				}
			});
		}
		for (const auto name : LIBRARY_VTABLES) {
			if (const auto it = vtables.find(std::string{ name }); it != vtables.end()) {
				add(it->second.at(0), Kind::kVtable, Bit(Feature::kCore));
			}
		}
		for (const auto name : LIBRARY_TYPES) {
			if (const auto it = types.find(std::string{ name }); it != types.end()) {
				add(it->second.at(0), Kind::kType, Bit(Feature::kCore));
			}
		}
		return used;
	}

	// The section a place in a built DLL's file is in, by the file's own section table ("" in none, or with no table to read).
	std::string SectionAt(std::string_view a_file, std::size_t a_at)
	{
		const std::size_t pe = At<std::uint32_t>(a_file, 0x3C);
		const auto        count = At<std::uint16_t>(a_file, pe + 6);
		const auto        optional = At<std::uint16_t>(a_file, pe + 20);
		for (std::size_t i = 0; i < count; ++i) {
			const auto        at = pe + 24 + optional + i * 40;
			const std::size_t raw = At<std::uint32_t>(a_file, at + 20);
			if (a_at >= raw && a_at < raw + At<std::uint32_t>(a_file, at + 16)) {
				const auto name = a_file.substr(at, 8);
				return std::string{ name.substr(0, name.find('\0')) };
			}
		}
		return {};
	}

	// Which of a_known are in a built DLL, with the section each was first found in: as an instruction's constant (mov of 32 bits) or a
	// stored REL::ID. Not where neither can stand: the unwind table (.pdata) lists the DLL's own places, and two of those were IDs' numbers
	// once (4492363 and 4798112), .reloc lists others and .rsrc holds no code or data of ours. A number in .text or .rdata can still be one
	// by chance.
	std::map<std::uint32_t, std::string> NumbersIn(const std::string& a_file, const std::vector<bool>& a_known)
	{
		std::map<std::uint32_t, std::string> found;
		for (std::size_t i = 3; i + 8 <= a_file.size(); ++i) {
			const auto value = At<std::uint32_t>(a_file, i);
			if (value >= a_known.size() || !a_known[value]) {
				continue;
			}
			const auto one = static_cast<std::uint8_t>(a_file[i - 1]);
			const auto two = static_cast<std::uint8_t>(a_file[i - 2]);
			const auto three = static_cast<std::uint8_t>(a_file[i - 3]);
			// C7, its ModRM byte and one more before the number: a one-byte offset, or a SIB byte with no offset. With both, the
			// number starts a byte later, and what is read here is the offset and a line number (2317872 once, from [rsp+30h]).
			const bool store = three == 0xC7 && ((two >> 6 == 1 && (two & 7) != 4) || (two >> 6 == 0 && (two & 7) == 4));
			// C7 stores a number only with 0 in its ModRM byte's reg field. A call after an instruction that ends in C7 (movaps xmm0, xmm7)
			// has E8 there, and its distance was an ID's number once (2196504). The number follows the ModRM byte only when that byte names
			// a register or an address with no offset: after 05 comes the distance to a global (4784456 once).
			const bool plain = two == 0xC7 && (one & 0x38) == 0 && (one >> 6 == 3 || (one >> 6 == 0 && (one & 7) != 4 && (one & 7) != 5));
			// A stored REL::ID starts at a multiple of 8, and so can the end of a text ("...ce)" is 2712931). Eight letters before it say so.
			const bool text = i >= 8 && std::ranges::all_of(std::string_view{ a_file }.substr(i - 8, 8), [](char a_char) { return a_char >= 0x20 && a_char < 0x7F; });
			if ((one >= 0xB8 && one <= 0xBF) || plain || store || (i % 8 == 0 && At<std::uint32_t>(a_file, i + 4) == 0 && !text)) {
				if (const auto section = SectionAt(a_file, i); section != ".pdata" && section != ".reloc" && section != ".rsrc") {
					found.emplace(value, section);
				}
			}
		}
		return found;
	}

	// The functions and globals CommonLibF4 brings into the built plugin: its numbers that are in the DLL (NumbersIn). Empty when no DLL is
	// beside the tests.
	std::map<std::uint32_t, std::string> InPlugin(const std::filesystem::path& a_root)
	{
		std::map<std::uint32_t, std::string> found;
#ifdef _WIN32
		char* exe = nullptr;
		if (_get_pgmptr(&exe) != 0 || !exe) {
			return found;
		}
		const auto      dll = std::filesystem::path{ exe }.parent_path() / "F4Multiplayer.dll";
		std::error_code error;
		if (!std::filesystem::exists(dll, error)) {
			return found;
		}
		std::vector<bool> known(LAST_NUMBER + 1);
		for (const auto& [name, ids] : Names(a_root / "lib" / "commonlibf4" / "include" / "RE" / "IDs.h")) {
			for (const auto id : ids) {
				if (id >= FIRST_NUMBER && id <= LAST_NUMBER) {
					known[id] = true;
				}
			}
		}
		found = NumbersIn(ReadFile(dll), known);
#else
		(void)a_root;
#endif
		return found;
	}

	const EngineIds::Row* RowOf(std::uint32_t a_id)
	{
		const auto it = std::ranges::find(EngineIds::TABLE, a_id, &EngineIds::Row::id);
		return it == EngineIds::TABLE.end() ? nullptr : &*it;
	}

	// ---- The files ----

	std::map<Version, Library>& Libraries()
	{
		static std::map<Version, Library> all = [] {
			std::map<Version, Library> found;
			const auto                 folder = GameFiles::Env("F4MP_ADDRESS_FILES");
			std::vector<Version>       versions{ GameVersions::EXPERIMENTAL.begin(), GameVersions::EXPERIMENTAL.end() };
			versions.insert(versions.end(), GameVersions::LOOKED_AT.begin(), GameVersions::LOOKED_AT.end());
			versions.push_back(GameVersions::TESTED);
			for (const auto& version : versions) {
				std::error_code error;
				if (const auto file = std::filesystem::path{ folder.value_or("") } / FileName(version); folder && std::filesystem::exists(file, error)) {
					found.emplace(version, Library{ file });
				}
			}
			return found;
		}();
		return all;
	}

	const FileGame* TestedGame()
	{
		static const std::unique_ptr<FileGame> game = []() -> std::unique_ptr<FileGame> {
			const auto      folder = GameFiles::Env("F4MP_GAME_FOLDER");
			const auto      library = Libraries().find(GameVersions::TESTED);
			std::error_code error;
			if (!folder || library == Libraries().end() || !std::filesystem::exists(std::filesystem::path{ *folder } / "Fallout4.exe", error)) {
				return nullptr;
			}
			return std::make_unique<FileGame>(std::filesystem::path{ *folder } / "Fallout4.exe", library->second);
		}();
		return game.get();
	}

	bool Skipped(bool a_there, const char* a_what)
	{
		if (!a_there) {
			std::printf("  skipped: %s\n", a_what);
		}
		return !a_there;
	}

	// ---- Writing the table ----

	void Write(const std::filesystem::path& a_to, const std::filesystem::path& a_root, const FileGame& a_game)
	{
		auto used = InSource(a_root);
		for (const auto& [id, section] : InPlugin(a_root)) {
			used[id].features |= Bit(Feature::kCore);
		}
		std::map<std::uint32_t, std::uint32_t> globals;  // by address
		std::string                            rows;
		std::size_t                            rowCount = 0;
		for (auto& [id, one] : used) {
			const auto at = a_game.Find(id);
			if (!at) {
				continue;
			}
			std::uint64_t print = 0;
			if (one.kind == Kind::kVtable) {
				print = VtablePrint(a_game, *at);
			} else if (one.kind == Kind::kType) {
				print = TypePrint(a_game, *at);
			} else if (a_game.SectionOf(*at) == ".text") {
				print = Print(a_game, *at);
			} else {
				// A vtable named by its number is one too.
				print = VtablePrint(a_game, *at);
				one.kind = print != 0 ? Kind::kVtable : Kind::kData;
				if (print == 0) {
					globals.emplace(*at, id);
				}
			}
			constexpr std::array KINDS{ "kFunction", "kData", "kVtable", "kType" };
			rows += std::format("	Row{{ {}, Kind::{}, {}, 0x{:016X}, 0x{:X} }},\n", id, KINDS[static_cast<std::size_t>(one.kind)], a_game.Length(*at), print, one.features);
			++rowCount;
		}
		// Two functions that refer to each global, of the same length in every version's file, so their code is likely there.
		std::map<std::uint32_t, std::vector<std::pair<std::uint32_t, std::string>>> witnesses;
		for (const auto& [function, at] : a_game.library.ids) {
			if (a_game.Unwind(at) == 0 || !std::ranges::all_of(Libraries(), [&](const auto& a_one) { return a_one.second.LengthOf(function) == a_game.Length(at); })) {
				continue;
			}
			const auto code = Body(a_game, at);
			for (std::size_t i = 0; i < code.size();) {
				const auto one = CodePrint::Decode(code.subspan(i));
				if (!one) {
					break;
				}
				if (one->relative && !one->branch) {
					const auto end = at + static_cast<std::uint32_t>(i + one->length);
					const auto to = globals.find(end + static_cast<std::uint32_t>(CodePrint::ReadInt(code, i + one->dispAt)));
					if (to != globals.end() && i + one->dispAt >= 2) {
						auto& list = witnesses[to->second];
						if (list.size() < 3 && (list.empty() || list.back().first != function)) {
							list.emplace_back(function, std::format("	Witness{{ {}, {}, 0x{:X}, {}, {{ 0x{:02X}, 0x{:02X} }} }},\n", to->second, function, i + one->dispAt, one->length - one->dispAt - 4,
																code[i + one->dispAt - 2], code[i + one->dispAt - 1]));
						}
					}
				}
				i += one->length;
			}
		}
		std::string lines;
		std::size_t count = 0;
		for (const auto& [id, list] : witnesses) {
			for (const auto& [function, line] : list) {
				lines += line;
				++count;
			}
		}
		std::ofstream out{ a_to, std::ios::binary };
		out << "// Written by F4MPTests with F4MP_WRITE_ENGINE_IDS (docs/HOOKS.md, \"Other game versions\"), not by hand. Numbers of\n// 1.11.240's only: lengths, fingerprints and places, none of the game's code.\n\n";
		out << std::format("inline constexpr std::array<Row, {}> TABLE{{ {{\n{}}} }};\n\n", rowCount, rows);
		out << std::format("inline constexpr std::array<Witness, {}> WITNESSES{{ {{\n{}}} }};\n", count, lines);
	}
}

TEST("engine ids: every ID the source names is in the table, under the parts whose files name it")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto used = InSource(*root);
	CHECK(used.size() > 500);
	for (const auto& [id, one] : used) {
		const auto row = RowOf(id);
		// To mend this: docs/HOOKS.md, "Other game versions".
		if (!row) {
			std::printf("  ID %u has no row in src/EngineIds.inl\n", id);
		}
		CHECK(row);
		// The core may use one through CommonLibF4 too.
		CHECK(!row || (row->features | Bit(Feature::kCore)) == (one.features | Bit(Feature::kCore)));
		CHECK(!row || (one.features & ~row->features) == 0);
	}
	CHECK(std::ranges::is_sorted(EngineIds::TABLE, {}, &EngineIds::Row::id));
	for (const auto& family : EngineIds::FAMILY_IDS) {
		CHECK(RowOf(family.anniversary));
	}
	for (const auto& witness : EngineIds::WITNESSES) {
		CHECK(RowOf(witness.id));
	}
}

TEST("engine ids: a number in the plugin is an ID's only where one can stand, not in the DLL's table of its own functions")
{
	constexpr std::uint32_t ID = 4492363, PE = 0x40, OPTIONAL_SIZE = 0xF0, CODE = 0x400, UNWIND = 0x600, DATA = 0x800;
	std::string             file(0xA00, '\0');
	const auto              put = [&](std::size_t a_at, std::uint32_t a_value) { std::memcpy(file.data() + a_at, &a_value, sizeof(a_value)); };
	const auto              section = [&](std::uint32_t a_index, std::string_view a_name, std::uint32_t a_raw) {
		const auto at = PE + 24 + OPTIONAL_SIZE + a_index * 40;
		std::ranges::copy(a_name, file.begin() + at);
		put(at + 16, 0x200);
		put(at + 20, a_raw);
	};
	put(0x3C, PE);
	file[PE + 6] = 3;
	file[PE + 20] = static_cast<char>(OPTIONAL_SIZE);
	section(0, ".text", CODE);
	section(1, ".pdata", UNWIND);
	section(2, ".data", DATA);
	std::vector<bool> known(ID + 1);
	known[ID] = true;
	using Found = std::map<std::uint32_t, std::string>;
	put(UNWIND + 8, ID);  // alone in 8 bytes, as a stored REL::ID is
	CHECK(NumbersIn(file, known).empty());
	put(DATA, ID);
	CHECK((NumbersIn(file, known) == Found{ { ID, ".data" } }));
	put(DATA, 0);
	file[CODE + 1] = static_cast<char>(0xB9);  // mov ecx, ID
	put(CODE + 2, ID);
	CHECK((NumbersIn(file, known) == Found{ { ID, ".text" } }));
	put(CODE + 2, 0);
	put(0x3C, 0xFFFFFF);  // no table to read: the whole file counts
	CHECK((NumbersIn(file, known) == Found{ { ID, "" } }));
}

TEST("engine ids: every ID CommonLibF4 brings into the plugin is in the table")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto found = InPlugin(*root);
	if (Skipped(!found.empty(), "no F4Multiplayer.dll beside the tests")) {
		return;
	}
	CHECK(found.size() > 100);
	for (const auto& [id, section] : found) {
		if (!RowOf(id)) {
			std::printf("  CommonLibF4's ID %u is in the plugin (%s) and has no row in src/EngineIds.inl\n", id, section.c_str());
		}
		CHECK(RowOf(id));
	}
}

TEST("engine ids: a part that can be off has its Install behind the check, and its files exist")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto main = SourceTree::CodeOnly(SourceTree::Read(*root / "src" / "main.cpp"));
	for (const auto& part : EngineIds::PARTS) {
		CHECK(EngineIds::PartOf(part.feature) == &part);
		for (const auto file : part.files) {
			CHECK(file.empty() || std::filesystem::exists(*root / "src" / file));
		}
		const auto gate = main.find(std::format("&{}::Install", part.name));
		CHECK(gate != std::string::npos);
		CHECK(main.find(std::format("\t{}::Install", part.name)) == std::string::npos);  // no second way in
	}
}

TEST("engine ids: a hook on a call asks HookChain for its place")
{
	// function + offset written out is right in 1.11.240 alone (docs/HOOKS.md).
	const auto root = SourceTree::Root();
	REQUIRE(root);
	for (const auto& [path, code] : SourceTree::PluginCode(*root)) {
		if (path.starts_with("src/trace/")) {
			continue;  // it checks each probe's bytes itself, and is off where they differ
		}
		for (auto at = code.find(".address() + "); at != std::string::npos; at = code.find(".address() + ", at + 1)) {
			const auto rest = std::string_view{ code }.substr(at + 13, 40);
			// A vtable's slot, or code whose bytes are compared before anything is done with it.
			const bool fine = rest.starts_with("sizeof(") || rest.starts_with("ZONE_SCALE_LOAD") || rest.starts_with("RESOLVE_COPY_ARRAY") || rest.starts_with("CARAVAN_FILTER_OWNER_LEA") ||
			                  rest.starts_with("REF_HAS_KEYWORD_ADJUST");
			if (!fine) {
				std::printf("  %s: .address() + %s\n", path.c_str(), std::string{ rest }.c_str());
			}
			CHECK(fine);
		}
	}
}

TEST("engine ids: in every supported version's Address Library file, only what is known to be missing is")
{
	if (Skipped(Libraries().size() == GameVersions::EXPERIMENTAL.size() + GameVersions::LOOKED_AT.size() + 1, "F4MP_ADDRESS_FILES does not have every supported version's file")) {
		return;
	}
	const auto& tested = Libraries().at(GameVersions::TESTED);
	for (const auto& [version, library] : Libraries()) {
		const auto                 family = GameVersions::FamilyOf(version);
		std::vector<std::uint32_t> missing;
		std::vector<std::uint32_t> resized;
		std::size_t                core = 0;
		for (const auto& row : EngineIds::TABLE) {
			auto       at = library.Find(row.id);
			const auto other = std::ranges::find(EngineIds::FAMILY_IDS, row.id, &EngineIds::FamilyId::anniversary);
			if (family == GameVersions::Family::kNextGen && other != EngineIds::FAMILY_IDS.end()) {
				CHECK(!at);  // a row only where the Anniversary's own number is not there
				// 0: left to the game's own code to tell, which needs two references.
				at = other->nextGen != 0 ? library.Find(other->nextGen) : std::optional<std::uint32_t>{ 0 };
				CHECK(at);
				CHECK(row.kind != Kind::kData || std::ranges::count(EngineIds::WITNESSES, row.id, &EngineIds::Witness::id) >= (other->nextGen != 0 ? 1 : 2));
			}
			if (!at) {
				missing.push_back(row.id);
				core += (row.features & Bit(Feature::kCore)) != 0 ? 1 : 0;
			} else if ((row.kind == Kind::kFunction || row.kind == Kind::kVtable) && library.Length(*at) != row.length) {
				resized.push_back(row.id);
				// Of a version it may run in, each such vtable was looked at.
				CHECK(row.kind != Kind::kVtable || family != GameVersions::Family::kAnniversary || std::ranges::contains(EngineIds::LONGER_VTABLES, row.id));
			}
			CHECK(version != GameVersions::TESTED || tested.LengthOf(row.id) == row.length);
		}
		std::printf("  %u.%u.%u: %zu of %zu IDs missing (%zu of the core's): %s; of another length: %s\n", version.major, version.minor, version.build, missing.size(), EngineIds::TABLE.size(), core,
			Numbers(missing).c_str(), Numbers(resized).c_str());
		CHECK(core == 0);  // the mod would stay off there
		CHECK(version != GameVersions::TESTED || (missing.empty() && resized.empty()));
		if (version != GameVersions::TESTED) {
			const auto known = family == GameVersions::Family::kNextGen ? std::span<const std::uint32_t>{ NOT_IN_NEXT_GEN } : std::span<const std::uint32_t>{ NOT_BEFORE_240 };
			CHECK(std::ranges::equal(missing, known));  // another one may have its own number there: EngineIds::FAMILY_IDS
			for (const auto id : known) {
				const auto row = RowOf(id);
				CHECK(row && row->features == Bit(Feature::kCreationsReply));
			}
		}
	}
}

TEST("engine ids: the tested game passes its own check, every global by its own code")
{
	const auto game = TestedGame();
	if (Skipped(game != nullptr, "F4MP_GAME_FOLDER and F4MP_ADDRESS_FILES do not have 1.11.240")) {
		return;
	}
	const auto root = SourceTree::Root();
	REQUIRE(root);
	if (const auto to = GameFiles::Env("F4MP_WRITE_ENGINE_IDS")) {
		Write(*to, *root, *game);
		return;
	}
	const auto report = Run(*game, GameVersions::Family::kAnniversary);
	for (const auto& line : Lines(report)) {
		std::printf("  %s\n", line.text.c_str());
	}
	CHECK(report.MayRun() && report.off == 0);
	CHECK(report.unread.empty());
	CHECK(report.same == report.compared && report.missing.empty() && report.resized.empty());
	// The decoder over every function of the game's: it must come out at each one's end.
	std::size_t whole = 0;
	for (const auto& [begin, end] : game->functions) {
		whole += CodePrint::Of(game->Bytes(begin, end - begin), begin) ? 1 : 0;
	}
	std::printf("  %zu of %zu functions decoded to their end\n", whole, game->functions.size());
	CHECK(whole * 1000 >= game->functions.size() * 995);
}

TEST("engine ids: an older game of a version it may run in passes the check, from its program file")
{
	const auto  folder = GameFiles::Env("F4MP_OLD_GAMES");
	std::size_t checked = 0;
	for (const auto& version : GameVersions::EXPERIMENTAL) {
		const auto      library = Libraries().find(version);
		const auto      exe = std::filesystem::path{ folder.value_or("") } / std::format("{}.{}.{}", version.major, version.minor, version.build) / "game" / "Fallout4.exe";
		std::error_code error;
		if (!folder || library == Libraries().end() || !std::filesystem::exists(exe, error)) {
			continue;
		}
		++checked;
		const FileGame game{ exe, library->second };
		const auto     report = Run(game, GameVersions::FamilyOf(version));
		std::printf("  %u.%u.%u\n", version.major, version.minor, version.build);
		for (const auto& line : Lines(report)) {
			std::printf("  %s\n", line.text.c_str());
		}
		for (const auto& ids : { report.changed, report.resized }) {
			for (const auto id : ids) {
				if (const auto row = RowOf(id); row && row->kind == Kind::kFunction) {
					std::printf("  ID %u at +%X, its code there 0x%016llX, features 0x%X\n", id, *game.Find(id), static_cast<unsigned long long>(Print(game, *game.Find(id))), row->features);
				}
			}
		}
		CHECK(report.MayRun());
		// Where a known change moved a hook's place, the call is there: to the same function as at 1.11.240's offset in the games without it.
		for (const auto& moved : EngineIds::MOVED_PLACES) {
			const auto function = *game.Find(moved.id);
			const auto callsPerkRank = [&](std::uint32_t a_offset) {
				const auto code = game.Bytes(function + a_offset, 5);
				return code.size() == 5 && HookChain::CallTarget(code.first<5>(), function + a_offset) == std::uintptr_t{ *game.Find(2230125) };
			};
			CHECK(callsPerkRank(std::ranges::contains(report.resized, moved.id) ? moved.there : moved.offset));
		}
	}
	Skipped(checked != 0, "F4MP_OLD_GAMES has no older game");
}
