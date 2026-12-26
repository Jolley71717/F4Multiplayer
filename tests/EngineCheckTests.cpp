// The check of a game version the mod is not tested in (EngineCheck.h), on made-up games. Each test names what would go
// wrong in a real one. The table itself is checked in EngineIdsTests.cpp.

#include "Test.h"

#include "EngineCheck.h"
#include "game/HookChain.h"
#include "game/TextureFlush.h"

#include <map>

namespace
{
	using namespace EngineCheck;
	using EngineIds::Bit;
	using EngineIds::FamilyId;
	using EngineIds::Row;
	using EngineIds::Witness;
	using GameVersions::Family;
	using GameVersions::Support;

	constexpr std::uint64_t BASE = 0x140000000;

	// A game of a few functions and globals, as bytes.
	class FakeGame final : public Game
	{
	public:
		std::map<std::uint32_t, std::uint32_t> ids;
		std::vector<std::uint8_t>              image = std::vector<std::uint8_t>(0x4000, std::uint8_t{ 0xCC });

		std::optional<std::uint32_t> Find(std::uint32_t a_id) const override
		{
			const auto it = ids.find(a_id);
			return it == ids.end() ? std::nullopt : std::optional{ it->second };
		}
		std::uint32_t Length(std::uint32_t a_at) const override
		{
			std::uint32_t next = 0;
			for (const auto& [id, at] : ids) {
				next = at > a_at && (next == 0 || at < next) ? at : next;
			}
			return next == 0 ? 0 : next - a_at;
		}
		std::uint32_t                 Unwind(std::uint32_t) const override { return 0; }
		std::span<const std::uint8_t> Bytes(std::uint32_t a_at, std::uint32_t a_size) const override
		{
			return a_at + a_size <= image.size() ? std::span{ image }.subspan(a_at, a_size) : std::span<const std::uint8_t>{};
		}
		std::uint64_t Base() const override { return BASE; }

		void Put(std::uint32_t a_at, std::initializer_list<int> a_bytes)
		{
			for (const auto byte : a_bytes) {
				image[a_at++] = static_cast<std::uint8_t>(byte);
			}
		}
		void Put32(std::uint32_t a_at, std::uint32_t a_value)
		{
			for (int i = 0; i < 4; ++i) {
				image[a_at + static_cast<std::uint32_t>(i)] = static_cast<std::uint8_t>(a_value >> (8 * i));
			}
		}
		// mov rax, [a_to]; mov eax, [rcx+a_field]; ret
		void Reads(std::uint32_t a_at, std::uint32_t a_to, int a_field)
		{
			Put(a_at, { 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x8B, 0x41, a_field, 0xC3 });
			Put32(a_at + 3, a_to - (a_at + 7));
		}
	};

	constexpr std::uint32_t FIRST = 10;    // functions that read the global
	constexpr std::uint32_t SECOND = 11;
	constexpr std::uint32_t THIRD = 12;    // a function of an optional part's
	constexpr std::uint32_t GLOBAL = 100;
	constexpr std::uint32_t OTHERS_NUMBER = 50;
	constexpr std::uint32_t NEIGHBOUR = 999;
	constexpr auto          CORE = Bit(Feature::kCore);
	constexpr auto          PART = Bit(Feature::kCellEffects);

	// As the tested game has it.
	FakeGame Tested()
	{
		FakeGame game;
		game.ids = { { FIRST, 0x1000 }, { SECOND, 0x1020 }, { THIRD, 0x1040 }, { 13, 0x1060 }, { GLOBAL, 0x3000 }, { 101, 0x3008 } };
		game.Reads(0x1000, 0x3000, 0x10);
		game.Reads(0x1020, 0x3000, 0x20);
		game.Reads(0x1040, 0x3008, 0x30);
		return game;
	}

	struct Table
	{
		std::vector<Row>      rows;
		std::vector<Witness>  witnesses{ { GLOBAL, FIRST, 3, 0, { 0x8B, 0x05 } }, { GLOBAL, SECOND, 3, 0, { 0x8B, 0x05 } } };
		std::vector<FamilyId> families;
		std::vector<EngineIds::KnownCode> known;

		Table()
		{
			const auto game = Tested();
			rows = { { FIRST, Kind::kFunction, 0x20, Print(game, 0x1000), CORE }, { SECOND, Kind::kFunction, 0x20, Print(game, 0x1020), CORE },
				{ THIRD, Kind::kFunction, 0x20, Print(game, 0x1040), PART }, { GLOBAL, Kind::kData, 8, 0, CORE } };
		}
		Report Run(const FakeGame& a_game, Family a_family = Family::kAnniversary) const { return EngineCheck::Run(a_game, a_family, { rows, witnesses, families, known }); }
	};

	std::optional<std::size_t> LengthOf(std::initializer_list<int> a_bytes)
	{
		std::vector<std::uint8_t> bytes;
		for (const auto byte : a_bytes) {
			bytes.push_back(static_cast<std::uint8_t>(byte));
		}
		const auto one = CodePrint::Decode(bytes);
		return one ? std::optional{ one->length } : std::nullopt;
	}
}

TEST("game versions: only the tested one is tested, the looked-at ones are experimental, and every other is refused")
{
	using GameVersions::SupportOf;
	CHECK(SupportOf({ 1, 11, 240, 0 }) == Support::kTested);
	for (const auto build : std::array<std::uint16_t, 3>{ 169, 191, 221 }) {
		CHECK(SupportOf({ 1, 11, build, 0 }) == Support::kExperimental);
		CHECK(GameVersions::FamilyOf({ 1, 11, build, 0 }) == Family::kAnniversary);
	}
	for (const auto build : std::array<std::uint16_t, 2>{ 980, 984 }) {
		CHECK(SupportOf({ 1, 10, build, 0 }) == Support::kLookedAt);  // never kExperimental while its structures are not mapped
	}
	for (const GameVersions::Version other : { GameVersions::Version{ 1, 10, 163, 0 }, { 1, 11, 137, 0 }, { 1, 11, 159, 0 }, { 1, 11, 241, 0 }, { 1, 11, 240, 1 }, { 1, 12, 0, 0 }, { 0, 0, 0, 0 } }) {
		CHECK(SupportOf(other) == Support::kRefused);
	}
	CHECK(GameVersions::FamilyOf({ 1, 10, 163, 0 }) == Family::kOldGen);
	CHECK(GameVersions::FamilyOf({ 1, 10, 984, 0 }) == Family::kNextGen);
}

TEST("code print: instructions are as long as they are")
{
	CHECK(LengthOf({ 0xC3 }) == 1);                                                              // ret
	CHECK(LengthOf({ 0x48, 0x89, 0x5C, 0x24, 0x08 }) == 5);                                      // mov [rsp+8], rbx
	CHECK(LengthOf({ 0x48, 0x8B, 0x05, 1, 2, 3, 4 }) == 7);                                      // mov rax, [rip+x]
	CHECK(LengthOf({ 0x48, 0xB8, 1, 2, 3, 4, 5, 6, 7, 8 }) == 10);                               // mov rax, imm64
	CHECK(LengthOf({ 0x66, 0xC7, 0x41, 0x08, 0x01, 0x00 }) == 6);                                // mov word [rcx+8], 1
	CHECK(LengthOf({ 0x81, 0x8C, 0x24, 0x80, 0, 0, 0, 1, 0, 0, 0 }) == 11);                      // or dword [rsp+80h], 1
	CHECK(LengthOf({ 0xF6, 0x05, 1, 2, 3, 4, 0x01 }) == 7);                                      // test byte [rip+x], 1
	CHECK(LengthOf({ 0xF7, 0xD8 }) == 2);                                                        // neg eax, no constant
	CHECK(LengthOf({ 0x0F, 0x84, 1, 2, 3, 4 }) == 6);                                            // je near
	CHECK(LengthOf({ 0x0F, 0x1F, 0x84, 0x00, 0, 0, 0, 0 }) == 8);                                // nop
	CHECK(LengthOf({ 0xF3, 0x0F, 0x10, 0x04, 0x85, 1, 2, 3, 4 }) == 9);                          // movss xmm0, [rax*4+x]
	CHECK(LengthOf({ 0x0F, 0xC6, 0xC0, 0x55 }) == 4);                                            // shufps
	CHECK(LengthOf({ 0xC5, 0xF8, 0x77 }) == 3);                                                  // vzeroupper
	CHECK(LengthOf({ 0xC4, 0xE3, 0x7D, 0x19, 0xC1, 0x01 }) == 6);                                // vextractf128
	CHECK(!LengthOf({ 0x48, 0x8B, 0x05, 1, 2 }));                                                // cut off
	CHECK(!LengthOf({ 0x06 }));                                                                  // not 64-bit code
	CHECK(!LengthOf({}));
}

TEST("code print: the same code elsewhere prints the same, a moved field or another constant does not")
{
	FakeGame game;
	game.Reads(0x1000, 0x3000, 0x10);
	game.Reads(0x2000, 0x2800, 0x10);  // the same function, itself and its global elsewhere
	game.Reads(0x2100, 0x2800, 0x18);  // a field 8 bytes on: the plugin would read the wrong one
	const auto print = [&](std::uint32_t a_at) { return CodePrint::Of(game.Bytes(a_at, 11)); };
	REQUIRE(print(0x1000));
	CHECK(print(0x1000) == print(0x2000));
	CHECK(print(0x1000) != print(0x2100));
	CHECK(!CodePrint::Of(game.Bytes(0x1000, 5)));  // cut inside an instruction
	// A jump out of the function is an address, however far.

	const std::vector<std::uint8_t> out{ 0xE9, 0, 1, 0, 0, 0xC3 };
	const std::vector<std::uint8_t> farther{ 0xE9, 0, 2, 0, 0, 0xC3 };
	CHECK(CodePrint::Of(out) == CodePrint::Of(farther));
}

TEST("code print: a switch's table behind the code is no code, wherever its addresses lead")
{
	// mov ecx, [rdx+rax*4+table]; ret; the table (06 is no instruction in 64-bit code)
	const auto with = [](std::uint32_t a_image, std::uint8_t a_case) {
		std::vector<std::uint8_t> code{ 0x8B, 0x8C, 0x82, 0, 0, 0, 0, 0xC3, 0x06, a_case, 0, 0 };
		const auto                table = a_image + 8;
		for (std::size_t i = 0; i < 4; ++i) {
			code[3 + i] = static_cast<std::uint8_t>(table >> (8 * i));
		}
		return CodePrint::Of(code, a_image);
	};
	REQUIRE(with(0x200000, 1));
	CHECK(with(0x200000, 1) == with(0x345000, 2));
}

TEST("engine check: the game it was written against passes with every part on")
{
	const auto report = Table{}.Run(Tested());
	CHECK(report.MayRun() && report.off == 0);
	CHECK(report.ids == 4 && report.compared == 3 && report.same == 3);
	CHECK(report.globals == 1 && report.proven == 1);
	CHECK(report.missing.empty() && report.changed.empty() && report.added.empty());
}

TEST("engine check: a missing ID is found missing, not answered with the next number's address")
{
	// CommonLib's lookup gives the next number's address for one the file lacks, and a hook there would crash the game.
	auto game = Tested();
	game.ids.erase(THIRD);
	game.ids[NEIGHBOUR] = 0x1040;  // the function before it still ends there
	auto report = Table{}.Run(game);
	CHECK(report.MayRun());  // the part's alone
	CHECK(!report.On(Feature::kCellEffects) && report.On(Feature::kLoadStart));
	CHECK((report.missing == std::vector<std::uint32_t>{ THIRD }));

	game = Tested();
	game.ids.erase(FIRST);
	report = Table{}.Run(game);
	CHECK(!report.MayRun() && !report.On(Feature::kLoadStart));  // the core's: the mod stays off
}

TEST("engine check: other code turns off a part, and in the core the mod, unless it was read or is a plugin's hook")
{
	auto game = Tested();
	game.Reads(0x1040, 0x3008, 0x38);
	Table table;
	// Enough unchanged functions around it that one is not a sign of moved structures.
	for (std::uint32_t i = 0; i < 40; ++i) {
		table.rows.push_back({ FIRST, Kind::kFunction, 0x20, table.rows[0].print, CORE });
	}
	auto report = table.Run(game);
	CHECK(report.MayRun() && !report.On(Feature::kCellEffects));
	CHECK((report.changed == std::vector<std::uint32_t>{ THIRD }));

	game = Tested();
	game.Reads(0x1020, 0x3000, 0x28);
	report = table.Run(game);
	CHECK(!report.MayRun() && !report.TooDifferent());  // the core's, which nobody has read: a field may have moved
	CHECK((report.changed == std::vector<std::uint32_t>{ SECOND }));

	table.known = { { SECOND, Print(game, 0x1020) } };
	report = table.Run(game);
	CHECK(report.MayRun() && report.off == 0 && report.known == 1);
	table.known = { { SECOND, Print(game, 0x1020) + 1 } };  // read, but it was another change
	CHECK(!table.Run(game).MayRun());
	table.known.clear();

	game = Tested();
	game.image[0x1020] = 0xE9;  // another plugin's hook
	CHECK(table.Run(game).MayRun());

	game = Tested();
	game.Reads(0x1020, 0x3000, 0x28);

	report = Table{}.Run(game);  // one of three: fields moved, and a save could be written wrong
	CHECK(report.TooDifferent() && !report.MayRun());
}

TEST("engine check: a global the game's own code finds elsewhere is not taken on its number")
{
	auto game = Tested();
	game.ids[GLOBAL] = 0x3010;
	const auto report = Table{}.Run(game);
	CHECK(!report.MayRun());
	CHECK((report.missing == std::vector<std::uint32_t>{ GLOBAL }));

	// With no reference left to ask, the number is all there is, and the log lists it.
	Table alone;
	alone.witnesses.clear();
	const auto unproven = alone.Run(Tested());
	CHECK(unproven.MayRun() && unproven.proven == 0);
	CHECK((unproven.unproven == std::vector<std::uint32_t>{ GLOBAL }));
}

TEST("engine check: another family's number needs the game's own code to agree")
{
	Table table;
	table.families = { { GLOBAL, OTHERS_NUMBER, 0 } };
	auto game = Tested();
	game.ids.erase(GLOBAL);
	game.ids[OTHERS_NUMBER] = 0x3000;
	auto report = table.Run(game, Family::kNextGen);
	CHECK(report.MayRun() && report.byFamily == 1);
	CHECK((report.added == std::vector<std::pair<std::uint32_t, std::uint32_t>>{ { GLOBAL, 0x3000 } }));

	// The number is wrong or unknown, and both references agree on the place: theirs is taken.
	game.ids[OTHERS_NUMBER] = 0x3010;
	report = table.Run(game, Family::kNextGen);
	CHECK((report.added == std::vector<std::pair<std::uint32_t, std::uint32_t>>{ { GLOBAL, 0x3000 } }));
	table.families = { { GLOBAL, 0, 0 } };
	CHECK(table.Run(game, Family::kNextGen).MayRun());

	// One reference alone against the number, or the number alone, proves nothing.
	table.families = { { GLOBAL, OTHERS_NUMBER, 0 } };
	table.witnesses.pop_back();
	CHECK(!table.Run(game, Family::kNextGen).MayRun());
	table.witnesses.clear();
	game.ids[OTHERS_NUMBER] = 0x3000;
	CHECK(!table.Run(game, Family::kNextGen).MayRun());

	// The Anniversary's own files are looked up by the Anniversary's number.
	CHECK(Table{}.Run(Tested(), Family::kAnniversary).byFamily == 0);
}

TEST("engine check: a function under another family's number is proven by its code")
{
	Table table;
	table.families = { { THIRD, OTHERS_NUMBER, 0 } };
	auto game = Tested();
	game.ids.erase(THIRD);
	game.ids[NEIGHBOUR] = 0x1040;  // the function before it still ends there
	game.ids[OTHERS_NUMBER] = 0x1040;
	auto report = table.Run(game, Family::kNextGen);
	CHECK(report.On(Feature::kCellEffects) && report.added.size() == 1);
	game.ids[OTHERS_NUMBER] = 0x1020;
	report = table.Run(game, Family::kNextGen);
	CHECK(report.MayRun() && !report.On(Feature::kCellEffects) && report.added.empty());
}

TEST("engine check: a vtable is known by its class, not its number")
{
	FakeGame game;
	game.ids = { { 1, 0x2008 }, { 2, 0x2018 }, { 3, 0x2100 } };
	const auto describe = [&](std::uint32_t a_vtable, std::uint32_t a_record, std::uint32_t a_type, const char* a_name) {
		game.Put32(a_vtable - 8, a_record + static_cast<std::uint32_t>(BASE));
		game.Put32(a_vtable - 4, static_cast<std::uint32_t>(BASE >> 32));
		game.Put32(a_record, 1);
		game.Put32(a_record + 4, 0);
		game.Put32(a_record + 12, a_type);
		for (std::uint32_t i = 0;; ++i) {
			game.image[a_type + 16 + i] = static_cast<std::uint8_t>(a_name[i]);
			if (a_name[i] == 0) {
				break;
			}
		}
	};
	describe(0x2008, 0x2200, 0x2300, ".?AVActor@@");
	describe(0x2018, 0x2240, 0x2380, ".?AVTESNPC@@");
	const auto actor = VtablePrint(game, 0x2008);
	CHECK(actor != 0 && actor != VtablePrint(game, 0x2018));
	CHECK(VtablePrint(game, 0x2100) == 0);  // nothing described there
	CHECK(TypePrint(game, 0x2300) == actor);

	Table table;
	table.rows = { { 1, Kind::kVtable, 0x10, actor, CORE } };
	CHECK(table.Run(game).MayRun());
	game.ids[1] = 0x2018;
	CHECK(!table.Run(game).MayRun());  // another class's vtable under that number: hooked, it would change the wrong one

	// The right class with an entry fewer: every hook behind the missing one would go on another function.
	game.ids[1] = 0x2008;
	game.ids[2] = 0x2010;
	CHECK(!table.Run(game).MayRun());
}

TEST("engine check: an anonymous namespace's name, another in every build, is left out")
{
	FakeGame   game;
	const auto print = [&](std::string_view a_name) {
		for (std::uint32_t i = 0; i <= a_name.size(); ++i) {
			game.image[0x2300 + 16 + i] = i < a_name.size() ? static_cast<std::uint8_t>(a_name[i]) : std::uint8_t{ 0 };
		}
		return TypePrint(game, 0x2300);
	};
	const auto add = print(".?AVAddItemFunctor@?A0xf5d03229@GameScript@@");
	CHECK(add != 0 && add == print(".?AVAddItemFunctor@?A0xcf422680@GameScript@@"));
	CHECK(add != print(".?AVRemoveItemFunctor@?A0xf5d03229@GameScript@@"));
	CHECK(add != print(".?AVAddItemFunctor@?A0xf5d03229@OtherScript@@"));
	CHECK(print(".?AV<lambda_0123456789>@@") != print(".?AV<lambda_0123456780>@@"));  // two lambdas could be mixed up
}

TEST("texture flush: a request's link is read from the one place AddToBatch names it")
{
	const std::vector<std::uint8_t> code{ 0x90, 0x48, 0x8D, 0x83, 0xB0, 0, 0, 0, 0xC3 };
	CHECK(TextureFlush::LinkOffset(code) == 0xB0u);
	auto twice = code;
	twice.insert(twice.end(), code.begin(), code.end());
	CHECK(!TextureFlush::LinkOffset(twice));
	CHECK(!TextureFlush::LinkOffset(std::span{ code }.first(7)));
	CHECK(!TextureFlush::LinkOffset({}));
}

TEST("engine check: the log says what is off and why, and what was compared")
{
	auto game = Tested();
	game.ids.erase(THIRD);
	game.ids[NEIGHBOUR] = 0x1040;  // the function before it still ends there
	const auto lines = Lines(Table{}.Run(game));
	const auto has = [](const std::vector<Line>& a_lines, std::string_view a_text) { return std::ranges::any_of(a_lines, [&](const Line& a_line) { return a_line.text.find(a_text) != std::string::npos; }); };
	CHECK(has(lines, "4 IDs, 1 missing or wrong"));
	CHECK(has(lines, "CellEffects is off (ID 12 is not known in this game)"));
	CHECK(has(lines, "missing or wrong: 12"));
	CHECK(has(Lines(Table{}.Run(Tested())), "every part of the mod is on"));
	game.ids.erase(FIRST);
	CHECK(has(Lines(Table{}.Run(game)), "can't run in this game: ID 10 is not known in this game"));
}

TEST("hook chain: a call that moved is found by where it leads, only when it is the only one")
{
	using HookChain::OnlyBranch;
	constexpr std::uintptr_t  AT = 0x140001000;
	constexpr std::uintptr_t  TARGET = 0x140003000;
	std::vector<std::uint8_t> code(64, std::uint8_t{ 0x90 });
	const auto                branch = [&](std::size_t a_at, std::uint8_t a_opcode, std::uintptr_t a_to) {
        const auto rel = static_cast<std::uint32_t>(a_to - (AT + a_at + 5));
        code[a_at] = a_opcode;
        for (std::size_t i = 0; i < 4; ++i) {
            code[a_at + 1 + i] = static_cast<std::uint8_t>(rel >> (8 * i));
        }
	};
	CHECK(!OnlyBranch(code, AT, 0xE8, TARGET));
	branch(10, 0xE8, TARGET + 0x100);  // another function's call
	branch(20, 0xE9, TARGET);          // a jump there is not the call
	CHECK(!OnlyBranch(code, AT, 0xE8, TARGET));
	CHECK(OnlyBranch(code, AT, 0xE9, TARGET) == 20);
	branch(59, 0xE8, TARGET);  // up to the last byte
	CHECK(OnlyBranch(code, AT, 0xE8, TARGET) == 59);
	branch(30, 0xE8, TARGET);  // two: which one the hook is for can't be told
	CHECK(!OnlyBranch(code, AT, 0xE8, TARGET));
	CHECK(!OnlyBranch(std::span{ code }.first(4), AT, 0xE8, TARGET));
}

TEST("hook sites: the known place counts beyond a function's first piece only when it leads to the very function")
{
	using HookChain::AtKnownPlace;
	using HookChain::Found;
	using HookChain::Holder;
	CHECK(AtKnownPlace(Found{ Holder::kGame }, true) && AtKnownPlace(Found{ Holder::kGame }, false));
	// Another plugin's hook says nothing of what was there: only where the code is known to be the function's.
	CHECK(AtKnownPlace(Found{ Holder::kPlugin }, true) && !AtKnownPlace(Found{ Holder::kPlugin }, false));
	CHECK(AtKnownPlace(Found{ Holder::kPluginKept }, true) && !AtKnownPlace(Found{ Holder::kPluginKept }, false));
	CHECK(!AtKnownPlace(Found{ Holder::kOtherGame }, true) && !AtKnownPlace(Found{ Holder::kNoCall }, true));
}
