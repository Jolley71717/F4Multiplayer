#include "Test.h"

#include "SourceTree.h"
#include "net/HostStart.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

// Hosting is remembered for the next launch (bHost = true) only once it works, and a launch after a start that never got
// going turns bHost off: a crash while hosting started used to host again at every launch, and refuse every Steam join.

namespace
{
	struct TempFolder
	{
		std::filesystem::path path = Test::TempPath("f4mp-hoststart", "");
		TempFolder() { std::filesystem::create_directories(path); }
		~TempFolder()
		{
			std::error_code error;
			std::filesystem::remove_all(path, error);
		}
		void Put(const std::filesystem::path& a_name, std::string_view a_text) const
		{
			std::ofstream out{ path / a_name, std::ios::binary | std::ios::trunc };
			out << a_text;
		}
	};

	// The head of a crash report as CrashReport::WriteReport writes it.
	std::string Report(std::string_view a_version, std::string_view a_session)
	{
		return std::string{ "F4Multiplayer " } + std::string{ a_version } + " crash report, 2026-12-04 10:00:00\n"
			"The game crashed: EXCEPTION_ACCESS_VIOLATION (0xC0000005) at F4Multiplayer.dll+0x1234, on thread 1 (the main thread).\n"
			"The game was in play or a menu; the session: " + std::string{ a_session } + "; the plugin had been loaded for 60 s.\n";
	}
}

TEST("host start: a menu Host is remembered once our own game is welcomed, never before")
{
	HostStart::Tracker tracker;
	const auto start = tracker.Starting(true);
	CHECK(start.writeMarker);
	CHECK(!start.rememberHost);  // a crash from here leaves bHost as it was
	CHECK(tracker.Pending());
	const auto welcome = tracker.Welcomed();
	CHECK(welcome.removeMarker);
	CHECK(welcome.rememberHost);
	CHECK(!tracker.Pending());
	// A later welcome (our own connection dropped and came back) changes nothing.
	const auto again = tracker.Welcomed();
	CHECK(!again.removeMarker);
	CHECK(!again.rememberHost);
}

TEST("host start: bHost's own start at world load is marked, and writes nothing to the ini")
{
	HostStart::Tracker tracker;
	CHECK(tracker.Starting(false).writeMarker);
	const auto welcome = tracker.Welcomed();
	CHECK(welcome.removeMarker);
	CHECK(!welcome.rememberHost);  // it is in the ini already
}

TEST("host start: a start that fails or is stopped leaves no marker, and Stop hosting drops the wish to remember")
{
	HostStart::Tracker tracker;
	tracker.Starting(true);
	const auto stopped = tracker.Ended(true);  // Stop hosting before our game was in, or a failed menu start
	CHECK(stopped.removeMarker);
	CHECK(!stopped.rememberHost);
	CHECK(!tracker.Remember());
	tracker.Starting(false);
	CHECK(!tracker.Welcomed().rememberHost);
	// Nothing pending: nothing to remove.
	CHECK(!tracker.Ended(true).removeMarker);
}

TEST("host start: another character loaded before the welcome keeps a menu Host's wish for the start that follows")
{
	HostStart::Tracker tracker;
	tracker.Starting(true);
	CHECK(tracker.Ended(false).removeMarker);  // the game's own stop, not the player's
	CHECK(tracker.Remember());
	CHECK(tracker.Starting(false).writeMarker);  // Frame starts it again with that character's session
	CHECK(tracker.Welcomed().rememberHost);
	CHECK(!tracker.Remember());
}

TEST("host start: the marker file is written, seen and removed")
{
	TempFolder folder;
	const auto marker = HostStart::MarkerPath(folder.path, false);
	CHECK(marker.filename() == "F4Multiplayer_hosting.txt");
	CHECK(HostStart::MarkerPath(folder.path, true).filename() != marker.filename());  // the rig's own
	CHECK(!HostStart::MarkerThere(marker));
	CHECK(HostStart::RemoveMarker(marker));  // none there: nothing to do
	CHECK(HostStart::WriteMarker(marker));
	CHECK(HostStart::MarkerThere(marker));
	CHECK(HostStart::RemoveMarker(marker));
	CHECK(!HostStart::MarkerThere(marker));
	CHECK(!HostStart::WriteMarker(folder.path / "no-such-folder" / "F4Multiplayer_hosting.txt"));
}

TEST("host start: versions and crash reports' heads are read")
{
	CHECK((HostStart::ParseVersion("0.21.1.0") == HostStart::Version{ 0, 21, 1, 0 }));
	CHECK((HostStart::ParseVersion("0.29.2") == HostStart::Version{ 0, 29, 2, 0 }));
	CHECK((HostStart::ParseVersion("1") == HostStart::Version{ 1, 0, 0, 0 }));
	for (const std::string_view bad : { "", "0.29.", ".29", "0.x.1", "1.2.3.4.5", "0..1" }) {
		CHECK(!HostStart::ParseVersion(bad));
	}

	const auto hosting = HostStart::ReadHead(Report("0.29.0.0", "hosting, 1 player"));
	REQUIRE(hosting);
	CHECK((hosting->version == HostStart::Version{ 0, 29, 0, 0 }));
	CHECK(hosting->hosting);
	CHECK(!hosting->joined);
	CHECK(hosting->players == 1u);
	const auto joined = HostStart::ReadHead(Report("0.29.0.0", "joined a friend's game, 3 players"));
	REQUIRE(joined);
	CHECK(joined->joined);
	CHECK(joined->players == 3u);
	const auto none = HostStart::ReadHead(Report("0.28.1.0", "no session"));
	REQUIRE(none);
	CHECK(!none->hosting);
	CHECK(!none->joined);
	CHECK(!HostStart::ReadHead("crash-2026-12-04.log from a crash logger\n"));
	CHECK(!HostStart::ReadHead("F4Multiplayer 0.29.0.0 hang report, 2026-12-04 10:00:00\n"));
}

TEST("host start: at launch, bHost goes off after a start that never got going, and only then")
{
	using HostStart::AtLaunch;
	using HostStart::Decide;
	const std::optional<std::string> noCrash;
	// The marker: the last start never got our game in.
	CHECK(Decide(true, true, noCrash) == AtLaunch::kUnfinished);
	CHECK(Decide(true, true, Report("0.30.0.0", "hosting, 4 players")) == AtLaunch::kUnfinished);
	// bHost off (a menu Host that crashed was never written): nothing to turn off.
	CHECK(Decide(false, true, noCrash) == AtLaunch::kAsSet);
	CHECK(Decide(false, false, Report("0.29.0.0", "no session")) == AtLaunch::kAsSet);
	// No marker and no crash: hosting as set.
	CHECK(Decide(true, false, noCrash) == AtLaunch::kAsSet);
	// A version with the marker crashed outside a start.
	CHECK(Decide(true, false, Report("0.29.3.0", "no session")) == AtLaunch::kAsSet);
	CHECK(Decide(true, false, Report("0.30.0.0", "hosting, 1 player")) == AtLaunch::kAsSet);
	// An older version, which wrote bHost before hosting worked: a crash with no session or hosting alone may be the start's.
	CHECK(Decide(true, false, Report("0.29.0.0", "no session")) == AtLaunch::kStartCrashed);
	CHECK(Decide(true, false, Report("0.29.2.0", "hosting, 1 player")) == AtLaunch::kStartCrashed);
	// ... but a session with friends in it had started, and a friend's game is no host's.
	CHECK(Decide(true, false, Report("0.29.0.0", "hosting, 2 players")) == AtLaunch::kAsSet);
	CHECK(Decide(true, false, Report("0.29.0.0", "joined a friend's game, 2 players")) == AtLaunch::kAsSet);
	// A report that can't be read is no reason.
	CHECK(Decide(true, false, std::string{ "garbage" }) == AtLaunch::kAsSet);
}

TEST("host start: the last launch's crash report is the newest one, written as that launch's log ended")
{
	TempFolder folder;
	folder.Put("F4Multiplayer.log", "this launch\n");
	folder.Put("F4Multiplayer.1.log", "the launch that crashed\n");
	const auto now = std::filesystem::file_time_type::clock::now();
	const auto previous = now - std::chrono::hours{ 2 };
	std::filesystem::last_write_time(folder.path / "F4Multiplayer.1.log", previous);
	CHECK(!HostStart::LastLaunchCrash(folder.path, "F4Multiplayer.log"));  // none

	folder.Put("F4Multiplayer-crash-2026-12-04_08-00-00.txt", Report("0.29.0.0", "no session"));
	std::filesystem::last_write_time(folder.path / "F4Multiplayer-crash-2026-12-04_08-00-00.txt", previous + std::chrono::seconds{ 1 });
	const auto found = HostStart::LastLaunchCrash(folder.path, "F4Multiplayer.log");
	REQUIRE(found);
	CHECK(found->starts_with("F4Multiplayer 0.29.0.0 crash report"));

	// A report from a launch long before the last one is not the last launch's.
	std::filesystem::last_write_time(folder.path / "F4Multiplayer-crash-2026-12-04_08-00-00.txt", previous - std::chrono::hours{ 5 });
	CHECK(!HostStart::LastLaunchCrash(folder.path, "F4Multiplayer.log"));

	// No previous log to tie it to.
	std::filesystem::last_write_time(folder.path / "F4Multiplayer-crash-2026-12-04_08-00-00.txt", now);
	std::filesystem::remove(folder.path / "F4Multiplayer.1.log");
	CHECK(!HostStart::LastLaunchCrash(folder.path, "F4Multiplayer.log"));
	CHECK(!HostStart::LastLaunchCrash(folder.path / "missing", "F4Multiplayer.log"));
}

TEST("host start: bHost = true is written in one place, once our own game is welcomed")
{
	// Any "do this at the next launch" setting is remembered once it has worked: the menu's Host used to write bHost as
	// it picked, before the start that could crash.
	const auto root = SourceTree::Root();
	REQUIRE(root);
	int writes = 0;
	for (const auto& entry : std::filesystem::recursive_directory_iterator{ *root / "src" }) {
		const auto ext = entry.path().extension();
		if (!entry.is_regular_file() || (ext != ".cpp" && ext != ".h")) {
			continue;
		}
		const auto text = SourceTree::Read(entry.path());
		for (auto at = text.find("Config::Write(\"bHost\", \"true\")"); at != std::string::npos; at = text.find("Config::Write(\"bHost\", \"true\")", at + 1)) {
			++writes;
			CHECK(entry.path().filename() == "Session.cpp");
		}
	}
	CHECK(writes == 1);
	const auto session = SourceTree::Read(*root / "src" / "net" / "Session.cpp");
	const auto write = session.find("Config::Write(\"bHost\", \"true\")");
	const auto steps = session.rfind("void DoHostSteps", write);
	REQUIRE(steps != std::string::npos);
	CHECK(session.find("rememberHost", steps) < write);  // under Steps::rememberHost, which only Tracker::Welcomed sets
}
