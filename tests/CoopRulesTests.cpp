#include "Test.h"

#include "CoopRules.h"

#include <format>
#include <random>
#include <string>
#include <string_view>

// The co-op rules file (docs/COOP-RULES.md). Nothing here is of one game: another co-op mod takes this file with the header.

namespace
{
	using namespace CoopRules;

	constexpr std::string_view HEAD = "coop-rules 1\ngame skyrimse\nplugin Example.esp\n";

	File Read(std::string_view a_lines, const Support& a_support = Support::All()) { return Parse(std::string{ HEAD } + std::string{ a_lines }, "skyrimse", "Example.esp", a_support); }

	std::vector<const Rule*> At(const File& a_file, std::string_view a_quest, std::uint16_t a_stage)
	{
		return Counting(a_file.rules, [&](const Rule& r) { return Detail::Same(r.quest.editorId, a_quest) && OnStage(r.part, a_stage); });
	}

	const Rule* Of(const std::vector<const Rule*>& a_rules, Word a_word, What a_what = What::kNone)
	{
		const auto it = std::ranges::find_if(a_rules, [&](const Rule* r) { return r->word == a_word && r->what == a_what; });
		return it == a_rules.end() ? nullptr : *it;
	}

	bool Wrong(std::string_view a_line)
	{
		const auto f = Read(a_line);
		return !f.refused && f.rules.empty() && f.mistakeCount == 1;
	}
}

TEST("co-op rules: the format's own example is read whole")
{
	const auto f = Parse(R"(# before the first line
coop-rules 1
game fallout4
plugin ExampleMod.esp

EX_Main01     *        share            # a story the co-op mod doesn't recognise
EX_Main01     200      everyone-moves   # the way out of the vault
EX_Main01     300-320  only-doer
EX_Main02     600      hostile          faction=Fallout4.esm:0x01CBED   # a base game faction
EX_Main04     scene:0x00539F   everyone-moves warn=5
EX_Main04     line:0x00535B    no-move
0x0012AB      10       everyone-moves
EX_Main04     40       new-word         else=dont-share
"Other Mod.esm:OM_Main02"   30   not-hostile
)",
		"fallout4", "examplemod.ESP", Support::All());
	REQUIRE(!f.refused);
	CHECK(f.mistakeCount == 0);
	REQUIRE(f.rules.size() == 9);
	CHECK(f.rules[0].part.kind == PartKind::kAll);
	CHECK(f.rules[0].reason == "a story the co-op mod doesn't recognise");
	CHECK(f.rules[0].line == 6);
	CHECK(f.rules[2].part.first == 300 && f.rules[2].part.last == 320);
	CHECK((f.rules[3].faction == Record{ "Fallout4.esm", "", 0x01CBED }));
	CHECK(f.rules[4].part.kind == PartKind::kScene && f.rules[4].part.talk.local == 0x539Fu && f.rules[4].warn == 5u);
	CHECK(f.rules[5].part.kind == PartKind::kLine);
	CHECK(f.rules[6].quest.local == 0x12ABu);
	CHECK(f.rules[7].word == Word::kDontShare);
	CHECK((f.rules[8].quest == Record{ "Other Mod.esm", "OM_Main02", std::nullopt }));
}

TEST("co-op rules: Skyrim's hardest quests can be written")
{
	const auto f = Read(R"(DLC1VQ06 0 near-moves
DLC1VQ06 61 takes what=controls
DLC1VQ06 65 takes what=controls
DLC1VQ06 70 gives-back
DLC1VQ04 110 changes-character
DLC1VQ04 110 takes what=screen
DLC1VQ04 110 takes what=controls
MG07 * host-picks
MG07 * any-order
)");
	REQUIRE(!f.refused);
	CHECK(f.mistakeCount == 0);
	CHECK(Of(At(f, "DLC1VQ06", 0), Word::kNearMoves));
	CHECK(Of(At(f, "DLC1VQ06", 65), Word::kTakes, What::kControls));
	CHECK(Of(At(f, "DLC1VQ06", 70), Word::kGivesBack));
	const auto both = At(f, "DLC1VQ04", 110);
	CHECK(both.size() == 3);
	CHECK(Of(both, Word::kChangesCharacter) && Of(both, Word::kTakes, What::kScreen) && Of(both, Word::kTakes, What::kControls));
	const auto mg = At(f, "mg07", 10);
	CHECK(Of(mg, Word::kHostPicks) && Of(mg, Word::kAnyOrder));
}

TEST("co-op rules: the closest rule of a group counts, of equals the later")
{
	const auto f = Read(R"(Q * dont-share
Q 10-100 own-choice
Q 20 share
Q 30-40 share
Q 30-40 dont-share
Q 20 everyone-moves
Q 20 no-move
Q 20 hostile faction=A
Q 5 carries property=x script=A
Q 5 carries property=x script=B
Q 5 carries property=X script=a
)");
	CHECK(f.mistakeCount == 0);
	CHECK(Of(At(f, "Q", 5), Word::kDontShare));
	CHECK(Of(At(f, "Q", 50), Word::kOwnChoice));
	CHECK(Of(At(f, "Q", 35), Word::kDontShare));
	const auto twenty = At(f, "Q", 20);
	CHECK(twenty.size() == 3);
	CHECK(Of(twenty, Word::kShare) && Of(twenty, Word::kNoMove) && Of(twenty, Word::kHostile));
	CHECK(!Of(twenty, Word::kEveryoneMoves));
	CHECK(At(f, "Q", 5).size() == 3);  // the sharing word, and x of two scripts
	CHECK(Closeness(ParsePart("line:0x1").value()) > Closeness(ParsePart("scene:0x1").value()));
	CHECK(Closeness(ParsePart("scene:0x1").value()) > Closeness(ParsePart("*").value()));
}

TEST("co-op rules: a line that can't be read is that line's mistake only")
{
	for (const auto line : { "Q 10", "Q 10 dance", "Q 10 share now", "Q 10 share warn=5", "Q 10 everyone-moves warn=31", "Q 10 everyone-moves warn=-1", "Q 10 everyone-moves warn=5 WARN=6",
			 "Q 10 near-moves within=0", "Q 10 near-moves within=100001", "Q 10 near-moves far=away", "Q 65536 share", "Q 40-10 share", "Q 10- share", "Q -5 share", "Q ten share",
			 "Q 0x10 share", "0x1234567 10 share", "0x 10 share", "0xZZ 10 share", "Q! 10 share", "..\\x.esm:Q 10 share", "Q 10 carries", "Q 10 carries property=a global=b",
			 "Q 10 carries global=b script=c", "Q 10 hostile when=Q", "Q 10 hostile when=Q:99999", "Q 10 takes what=all", "Q scene:0x1 share", "Q line:Name no-move", "Q line:0x1 any-order",
			 "\"Q 10 share", "Q\"x\" 10 share", "\"Q\"x 10 share", "Q 10 hostile faction=", "Q 10 hostile =x", "Q 10 dance else=jump", "Q 10 share \x01" }) {
		if (!Wrong(line)) {
			Test::Fail(__FILE__, __LINE__, std::format("taken, or more than one mistake: {}", Detail::Clean(line)));
		}
	}
	const auto f = Read("Q 10 dance\nQ 20 share\n");
	CHECK(f.rules.size() == 1 && f.mistakes.size() == 1 && f.mistakes[0].line == 4);
	CHECK(Read("Q 10 share a=1 b=1 c=1 d=1 e=1 f=1 g=1 h=1 i=1\n").mistakeCount == 1);
}

TEST("co-op rules: quotes, comments, line endings and case")
{
	const auto f = Parse("\xEF\xBB\xBF" "COOP-RULES 1\r\nGame SkyrimSE\r\nplugin \"My Mod #2.esp\"\r\n\r\n\t\"My Master.esm:Q\"\t10\tHOSTILE faction=\"A Mod.esm:0x000800\"# why # not\rQ 20 Share", "skyrimse",
		"My Mod #2.esp", Support::All());
	REQUIRE(!f.refused);
	REQUIRE(f.rules.size() == 2);
	CHECK(f.rules[0].quest.plugin == "My Master.esm");
	CHECK((f.rules[0].faction == Record{ "A Mod.esm", "", 0x800 }));
	CHECK(f.rules[0].reason == "why # not");
	CHECK(f.rules[0].line == 5 && f.rules[1].line == 6);
}

TEST("co-op rules: a file with the wrong first lines, for another game or another plugin, or past a limit is refused whole")
{
	const auto refused = [](std::string_view a_text) { return Parse(a_text, "skyrimse", "Example.esp", Support::All()).refused; };
	CHECK(refused(""));
	CHECK(refused("coop-rules 1\ngame skyrimse\n"));
	CHECK(refused("game skyrimse\ncoop-rules 1\nplugin Example.esp\n"));
	CHECK(refused("coop-rules one\ngame skyrimse\nplugin Example.esp\n"));
	CHECK(refused("coop-rules 0\ngame skyrimse\nplugin Example.esp\n"));
	CHECK(refused("coop-rules 1\ngame fallout4\nplugin Example.esp\n"));
	CHECK(refused("coop-rules 1\ngame skyrimse\nplugin Other.esp\n"));
	CHECK(refused("coop-rules 1\ngame skyrimse\nplugin Example.txt\n"));
	CHECK(refused(std::string(MAX_LINE + 1, 'x')));
	CHECK(refused(std::string{ HEAD } + std::string(MAX_FILE, '\n')));
	std::string many;
	for (std::size_t k = 0; k <= MAX_RULES; ++k) {
		many += "Q 1 share\n";
	}
	const auto f = Read(many);
	CHECK(f.refused && f.rules.empty());
	CHECK(!Read(std::string_view{ many }.substr(10)).refused);
	const auto longLine = Read("Q 1 share # " + std::string(MAX_LINE, 'x') + "\nQ 2 share\n");
	CHECK(longLine.rules.size() == 1 && longLine.mistakeCount == 1);
}

TEST("co-op rules: a newer file is read line by line, words this mod can't act on are said and left out, else= takes their place")
{
	const auto newer = Parse("coop-rules 7\ngame skyrimse\nplugin Example.esp\nQ 10 share\nQ 20 sing loud=yes else=dont-share\nQ 30 sing\n", "skyrimse", "Example.esp", Support::All());
	CHECK(newer.version == 7 && !newer.refused && newer.rules.size() == 2 && newer.mistakeCount == 1);
	CHECK(newer.rules[1].word == Word::kDontShare);
	const Support few{ Word::kShare, Word::kEveryoneMoves };
	const auto    f = Read("Q 10 near-moves within=500 else=everyone-moves\nQ 20 quest-item alias=A\nQ 30 skip:this x\nQ 40 fallout4:thing\nQ 50 skyrimse:crime\n", few);
	REQUIRE(f.rules.size() == 1);
	CHECK(f.rules[0].word == Word::kEveryoneMoves && !f.rules[0].within);
	REQUIRE(f.mistakes.size() == 2);  // another game's words pass without a word
	CHECK(f.mistakes[0].text.find("not supported yet") != std::string::npos);
	CHECK(f.mistakes[1].line == 8);
}

TEST("co-op rules: what goes to the log has no control characters and an end")
{
	std::string bad;
	for (int k = 0; k < 100; ++k) {
		bad += "Q 10 \x1B[31m" + std::to_string(k) + "\n";
	}
	const auto f = Read(bad);
	CHECK(f.mistakes.size() == MAX_MISTAKES && f.mistakeCount == 100);
	for (const auto& m : f.mistakes) {
		CHECK(std::ranges::none_of(m.text, [](char c) { return static_cast<unsigned char>(c) < 0x20; }));
	}
	CHECK(Detail::Clean("a\xC2\x85" "b") == "a?b");
	CHECK(Detail::Clean("ab\xC3\xA9", 3) == "ab");
	CHECK(Detail::Clean("ab\xC3\xA9", 4) == "ab\xC3\xA9");
	CHECK(Read("Q 10 share # a\x07 b\n").rules.at(0).reason == "a? b");
}

TEST("co-op rules: no text makes the reader do worse than refuse")
{
	std::mt19937 random{ 20261221 };  // the same texts every run
	std::string seed = std::string{ HEAD } + "\"A B.esm:Q\" 10-20 hostile faction=\"X.esm:0x01\" when=Q:5 # r\nQ scene:0x12 near-moves warn=3 far=mark else=share\n";
	for (int k = 0; k < 20000; ++k) {
		auto text = seed;
		for (int n = 0; n < 4; ++n) {
			const auto at = random() % text.size();
			if (random() % 2) {
				text[at] = static_cast<char>(random() % 256);
			} else {
				text.erase(at, random() % 6);
			}
		}
		const auto f = Parse(text, "skyrimse", "Example.esp", Support::All());
		CHECK(f.rules.size() <= MAX_RULES && (!f.refused || f.rules.empty()));
	}
}
