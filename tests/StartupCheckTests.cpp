#include "Test.h"

#include "SourceTree.h"
#include "StartupCheck.h"

#include <algorithm>

namespace
{
	using StartupCheck::Facts;
	using StartupCheck::Problem;
	using StartupCheck::Version;

	// The setup the mod is built for: the game, its Address Library file whole, Steam's library in it.
	Facts Good()
	{
		Facts facts;
		facts.game = StartupCheck::GAME;
		facts.f4se = { 0, 7, 9, 0 };
		facts.libraryFound = true;
		facts.libraryWhole = true;
		facts.steamLibrary = true;
		return facts;
	}

	bool Has(const std::vector<StartupCheck::Line>& a_lines, std::string_view a_text, bool a_warn)
	{
		return std::ranges::any_of(a_lines, [&](const StartupCheck::Line& a_line) { return a_line.warn == a_warn && a_line.text.find(a_text) != std::string::npos; });
	}

	std::size_t Warnings(const std::vector<StartupCheck::Line>& a_lines)
	{
		return static_cast<std::size_t>(std::ranges::count_if(a_lines, [](const StartupCheck::Line& a_line) { return a_line.warn; }));
	}
}

TEST("startup check: F4SE's packed versions read as the game's and F4SE's numbers")
{
	// MAKE_EXE_VERSION(1, 11, 240): the build in bits 4 to 15.
	CHECK(StartupCheck::Unpack(0x010B0F00) == (Version{ 1, 11, 240, 0 }));
	CHECK(StartupCheck::Unpack(0x010A0A30) == (Version{ 1, 10, 163, 0 }));
	CHECK(StartupCheck::Unpack(0x00070090) == (Version{ 0, 7, 9, 0 }));
	CHECK(StartupCheck::Name({ 1, 11, 240, 0 }) == "1.11.240");
	CHECK(StartupCheck::Name({ 1, 10, 163, 2 }) == "1.10.163.2");
	CHECK(StartupCheck::LibraryFile(StartupCheck::GAME) == "version-1-11-240-0.bin");
}

TEST("startup check: an Address Library file's name gives its game version, any other name none")
{
	CHECK(StartupCheck::LibraryVersion("version-1-11-240-0.bin") == (Version{ 1, 11, 240, 0 }));
	CHECK(StartupCheck::LibraryVersion("VERSION-1-10-163-0.BIN") == (Version{ 1, 10, 163, 0 }));
	CHECK(!StartupCheck::LibraryVersion("version-1-11-240.bin"));
	CHECK(!StartupCheck::LibraryVersion("version-1-11-240-0-1.bin"));
	CHECK(!StartupCheck::LibraryVersion("version-1-11-x-0.bin"));
	CHECK(!StartupCheck::LibraryVersion("version-1-11-240-0.bin.bak"));
	CHECK(!StartupCheck::LibraryVersion("versionlib-1-11-240-0.bin"));
	CHECK(!StartupCheck::LibraryVersion("F4Multiplayer.dll"));
	CHECK(!StartupCheck::LibraryVersion("version-99999-0-0-0.bin"));
}

TEST("startup check: an Address Library file is whole when it holds the pairs its count says")
{
	CHECK(StartupCheck::LibraryWhole(8 + 16 * 3, 3));
	CHECK(StartupCheck::LibraryWhole(8 + 16 * 3 + 5, 3));  // more after the pairs: CommonLib reads only the count's
	CHECK(!StartupCheck::LibraryWhole(8 + 16 * 2, 3));     // a cut-off download
	CHECK(!StartupCheck::LibraryWhole(8, 0));              // no pairs at all
	CHECK(!StartupCheck::LibraryWhole(0, 0));
	CHECK(!StartupCheck::LibraryWhole(4, 1));
}

TEST("startup check: the right game with its Address Library file runs, and the log's first lines say so without a warning")
{
	const auto facts = Good();
	CHECK(StartupCheck::Check(facts) == Problem::kNone);
	CHECK(StartupCheck::Message(facts, Problem::kNone).empty());
	const auto lines = StartupCheck::Lines(facts);
	CHECK(Has(lines, "Startup: Fallout 4 1.11.240 (the version this mod is built for)", false));
	CHECK(Has(lines, "Startup: F4SE 0.7.9", false));
	CHECK(Has(lines, "Startup: Address Library: version-1-11-240-0.bin found", false));
	CHECK(Has(lines, "Startup: Steam: the game's steam_api64.dll is loaded", false));
	CHECK(Warnings(lines) == 0);
}

TEST("startup check: an old-gen, an unlisted older or a newer game turns the mod off whatever Address Library files there are")
{
	auto facts = Good();
	facts.game = { 1, 10, 163, 0 };
	CHECK(StartupCheck::Check(facts) == Problem::kOldGen);
	CHECK(Has(StartupCheck::Lines(facts), "Startup: Fallout 4 1.10.163 (old-gen); this mod is built for 1.11.240 only", true));
	const auto oldGen = StartupCheck::Message(facts, Problem::kOldGen, true);
	CHECK(oldGen.find("needs Fallout 4 1.11.240") != std::string::npos);
	CHECK(oldGen.find("this game is 1.10.163, the old-gen version") != std::string::npos);
	CHECK(oldGen.find("F4Multiplayer.log") != std::string::npos);  // where the same is written

	facts.game = { 1, 10, 985, 0 };  // next-gen, but not one of those looked at
	CHECK(StartupCheck::Check(facts) == Problem::kOlderGame);
	facts.game = { 1, 11, 190, 0 };
	CHECK(StartupCheck::Check(facts) == Problem::kOlderGame);
	CHECK(StartupCheck::Explain(facts, Problem::kOlderGame, true).find("this game is 1.11.190") != std::string::npos);
	facts.game = { 1, 11, 250, 0 };
	CHECK(StartupCheck::Check(facts) == Problem::kNewerGame);
	CHECK(StartupCheck::Explain(facts, Problem::kNewerGame, true).find("newer than this F4Multiplayer knows") != std::string::npos);
	facts.game = { 1, 11, 240, 1 };
	CHECK(StartupCheck::Check(facts) == Problem::kNewerGame);
	// The log says it is off, and why, in English.
	CHECK(Has(StartupCheck::Lines(facts), "Startup: F4Multiplayer is off for this launch: F4Multiplayer needs Fallout 4 1.11.240", true));
}

TEST("startup check: an experimental game version runs with a warning that says so, and needs its own files")
{
	for (const auto& version : GameVersions::EXPERIMENTAL) {
		auto facts = Good();
		facts.game = version;
		CHECK(StartupCheck::Check(facts) == Problem::kNone);
		CHECK(Has(StartupCheck::Lines(facts), "Startup: Fallout 4 " + StartupCheck::Name(version) + ": EXPERIMENTAL", true));
		CHECK(!Has(StartupCheck::Lines(facts), "off for this launch", true));
	}
	auto facts = Good();
	facts.game = { 1, 11, 191, 0 };
	// The Address Library's file is that version's, never 1.11.240's.
	facts.libraryFound = false;
	facts.libraryWhole.reset();
	const auto missing = StartupCheck::Explain(facts, StartupCheck::Check(facts), true);
	CHECK(missing.find("version-1-11-191-0.bin") != std::string::npos);
	CHECK(missing.find("240") == std::string::npos);
	// An F4SE from before the save folder's name would crash the load.
	facts = Good();
	facts.game = { 1, 11, 191, 0 };
	facts.f4se = { 0, 7, 0, 0 };
	CHECK(StartupCheck::Check(facts) == Problem::kOldF4SE);
	CHECK(StartupCheck::Explain(facts, Problem::kOldF4SE, true).find("than 0.7.0 in this version of Fallout 4: at least 0.7.1") != std::string::npos);
	// Its code is not what the mod needs (EngineCheck.h).
	CHECK(StartupCheck::Explain(facts, Problem::kEngineDiffers, true).find("this version of Fallout 4 (1.11.191)") != std::string::npos);
}

TEST("startup check: a next-gen game is only looked at, with a line and a box that say the mod can't run there yet")
{
	for (const auto& version : GameVersions::LOOKED_AT) {
		auto facts = Good();
		facts.game = version;
		CHECK(StartupCheck::Check(facts) == Problem::kNone);  // no reason yet: the box comes after the look
		CHECK(Has(StartupCheck::Lines(facts), "can't run in this version yet", true));
		CHECK(StartupCheck::Explain(facts, Problem::kOnlyLookedAt, true).find("can't run in Fallout 4 " + StartupCheck::Name(version) + " yet") != std::string::npos);
	}
	const auto root = SourceTree::Root();
	REQUIRE(root);
	// The check answers no there whatever it finds: nothing of the mod's is installed.
	const auto check = SourceTree::CodeOnly(SourceTree::Read(*root / "src" / "EngineCheck.cpp"));
	CHECK(check.find("if (support != GameVersions::Support::kExperimental || !report.MayRun())") != std::string::npos);
}

TEST("startup check: the right game without its Address Library file names the file it needs, and the versions it found instead")
{
	auto facts = Good();
	facts.libraryFound = false;
	facts.libraryWhole.reset();
	CHECK(StartupCheck::Check(facts) == Problem::kNoLibrary);
	const auto missing = StartupCheck::Explain(facts, Problem::kNoLibrary, true);
	CHECK(missing.find("version-1-11-240-0.bin is not in Data\\F4SE\\Plugins") != std::string::npos);
	CHECK(missing.find("Fallout 4 1.11.240") != std::string::npos);
	CHECK(Has(StartupCheck::Lines(facts), "Startup: Address Library: no version-1-11-240-0.bin in Data/F4SE/Plugins", true));

	facts.otherLibraries = { { 1, 10, 163, 0 }, { 1, 11, 191, 0 } };
	CHECK(StartupCheck::Check(facts) == Problem::kLibraryOtherVersion);
	const auto other = StartupCheck::Explain(facts, Problem::kLibraryOtherVersion, true);
	CHECK(other.find("has it only for 1.11.191, 1.10.163") != std::string::npos);  // newest first
	CHECK(other.find("version-1-11-240-0.bin") != std::string::npos);
	CHECK(Has(StartupCheck::Lines(facts), "(files for other game versions there: 1.11.191, 1.10.163)", true));
}

TEST("startup check: a cut-off Address Library file turns the mod off; one not read is not a problem")
{
	auto facts = Good();
	facts.libraryWhole = false;
	CHECK(StartupCheck::Check(facts) == Problem::kLibraryDamaged);
	CHECK(Has(StartupCheck::Lines(facts), "version-1-11-240-0.bin is there but cut off or empty", true));
	facts.libraryWhole.reset();
	CHECK(StartupCheck::Check(facts) == Problem::kNone);  // CommonLib reads it next and says what it finds
}

TEST("startup check: a plugin folder that could not be looked in is a warning, never a reason to turn the mod off")
{
	auto facts = Good();
	facts.libraryLooked = false;
	facts.libraryFound = false;
	facts.libraryWhole.reset();
	CHECK(StartupCheck::Check(facts) == Problem::kNone);
	CHECK(Has(StartupCheck::Lines(facts), "Startup: Address Library: could not look for version-1-11-240-0.bin", true));
	CHECK(!Has(StartupCheck::Lines(facts), "F4Multiplayer is off", true));
	facts.game = { 1, 10, 163, 0 };  // the game still comes first
	CHECK(StartupCheck::Check(facts) == Problem::kOldGen);
}

TEST("startup check: a game without Steam's library is a warning in the log, never a reason to turn the mod off")
{
	auto facts = Good();
	facts.steamLibrary = false;
	CHECK(StartupCheck::Check(facts) == Problem::kNone);
	CHECK(Has(StartupCheck::Lines(facts), "no steam_api64.dll", true));
}

TEST("startup check: whether Steam runs isn't asked at the load, where the answer is no even while it does; the session warns once the game has started it")
{
	for (const auto& line : StartupCheck::Lines(Good())) {
		CHECK(line.text.find("Steam client") == std::string::npos);
	}
	const auto root = SourceTree::Root();
	REQUIRE(root);
	CHECK(SourceTree::Read(*root / "src" / "Startup.cpp").find("\"SteamAPI_IsSteamRunning\"") == std::string::npos);
	// The one warning left: Session::Initialize, run once the game's data is ready
	const auto session = SourceTree::Read(*root / "src" / "net" / "Session.cpp");
	const auto at = session.find("void Initialize()");
	REQUIRE(at != std::string::npos);
	const auto end = session.find("\n\t}", at);
	CHECK(session.substr(at, end - at).find("REX::WARN(\"Session: Steam is not available to the mod") != std::string::npos);
}

TEST("startup check: every problem has a text the English table holds, with the placeholders the check fills")
{
	for (const auto problem : { Problem::kOldGen, Problem::kOlderGame, Problem::kNewerGame, Problem::kNoLibrary, Problem::kLibraryOtherVersion, Problem::kLibraryDamaged }) {
		const auto key = StartupCheck::Key(problem);
		REQUIRE(!key.empty());
		CHECK(Text::GetEnglish(key) != key);
		for (const auto& name : Text::Placeholders(Text::GetEnglish(key))) {
			CHECK(name == "need" || name == "have" || name == "file");
		}
		auto facts = Good();
		facts.game = { 1, 10, 163, 0 };
		facts.otherLibraries = { { 1, 10, 163, 0 } };
		CHECK(StartupCheck::Message(facts, problem, true).find('{') == std::string::npos);  // nothing left unfilled
	}
	CHECK(StartupCheck::Key(Problem::kNone).empty());
	CHECK(Text::GetEnglish("startup.title") != "startup.title");
	CHECK(Text::GetEnglish("startup.see_log") != "startup.see_log");
}

TEST("startup check: the plugin checks the game before F4SE::Init and the setup before it installs anything")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);
	const auto main = SourceTree::CodeOnly(SourceTree::Read(*root / "src" / "main.cpp"));
	const auto load = main.find("F4SE_PLUGIN_LOAD(");
	REQUIRE(load != std::string::npos);
	const auto gameCheck = main.find("Startup::GameAllowed(", load);
	const auto rotate = main.find("Log::RotateBeforeInit(", load);
	const auto init = main.find("F4SE::Init(", load);
	const auto setupCheck = main.find("Startup::Allowed(", load);
	REQUIRE(gameCheck != std::string::npos && rotate != std::string::npos && init != std::string::npos && setupCheck != std::string::npos);
	// The game first: on a game the mod is not built for, F4SE's interface may lack what Init reads.
	CHECK(gameCheck < rotate && gameCheck < init);
	// The setup before any handler, task, listener or hook: F4SE may unload a plugin whose load says no.
	for (const std::string_view after : { "CrashWatch::Install(", "RegisterListener(", "AddTaskPermanent(", "::Install(" }) {
		const auto at = main.find(after, load);
		REQUIRE(at != std::string::npos);
		CHECK(setupCheck < at);
	}
	// And an old-gen F4SE, which loads only a plugin with a query, finds one that says why it won't load.
	const auto startup = SourceTree::CodeOnly(SourceTree::Read(*root / "src" / "Startup.cpp"));
	CHECK(startup.find("F4SEPlugin_Query(") != std::string::npos);
}
