#include "SourceTree.h"
#include "Test.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// A part that runs each frame may hold something of the session or of the world. It is let go of when the session is left,
// before a save and at a load, by three lists written by hand. These tests read the lists where they are written, so a new
// part left off one is noticed here and not in a player's save.
namespace
{
	constexpr unsigned LEFT = 1;    // Session.cpp: OnDisconnected, SwitchServer
	constexpr unsigned SAVED = 2;   // Session.cpp: OnBeforeSaveOrLoad; main.cpp: kPreSaveGame
	constexpr unsigned LOADED = 4;  // Session.cpp: OnBeforeSaveOrLoad, OnGameLoaded; main.cpp: kPreLoadGame, kPostLoadGame

	struct OffList
	{
		std::string_view part;
		unsigned         lists;  // the ones it is not on
		std::string_view why;
	};

	constexpr std::string_view DRAWN = "drawn afresh each frame from the friends there are";
	constexpr std::string_view DEVELOPER = "a developer's or a log's: it holds nothing of the session or the world";
	constexpr std::string_view OF_SESSION = "of the session, not of the world: a save or a load changes nothing about it";
	constexpr std::string_view OURS = "what it writes in our game is our game's own, and belongs in its save";

	constexpr std::array OFF_LISTS{
		OffList{ "Achievements", LEFT | SAVED, "our own game's: it counts our quests, session or not" },
		OffList{ "BenchWatch", LEFT | SAVED | LOADED, DEVELOPER },
		OffList{ "BugReport", LEFT | SAVED | LOADED, DEVELOPER },
		OffList{ "CombatReactions", LEFT | SAVED | LOADED, "its Frame empties the list of friends' companions out of a session, and fills it afresh in one" },
		OffList{ "Companions", SAVED, OURS },
		OffList{ "Compass", LEFT | SAVED | LOADED, DRAWN },
		OffList{ "Conversations", SAVED | LOADED, "lines and their sounds, seconds long: a held one is let go after LineHold::HOLD_FOR" },
		OffList{ "DeathDrops", SAVED, "a drop put back into its body belongs in the save" },
		OffList{ "DevCommands", LEFT | SAVED | LOADED, DEVELOPER },
		OffList{ "EngineTrace", LEFT | SAVED | LOADED, DEVELOPER },
		OffList{ "Equipment", LEFT | SAVED, "its waits are an actor's, and end with the stand-in" },
		OffList{ "FadeWatch", LEFT | SAVED | LOADED, DEVELOPER },
		OffList{ "FastLoad", LEFT | SAVED | LOADED, "the frame rate's cap while a loading screen is up" },
		OffList{ "FriendMap", LEFT | SAVED | LOADED, DRAWN },
		OffList{ "FriendReports", SAVED | LOADED, OF_SESSION },
		OffList{ "GameClock", LEFT | SAVED | LOADED, "reads the engine's clock and holds nothing else" },
		OffList{ "GpuWatch", LEFT | SAVED | LOADED, DEVELOPER },
		OffList{ "HavokGuard", LEFT, "mends our own game's physics, session or not" },
		OffList{ "ItemRollHook", SAVED | LOADED, OF_SESSION },
		OffList{ "LooksMenu", LEFT | SAVED, "a stand-in's looks go with the stand-in (RemotePlayers)" },
		OffList{ "MapShare", SAVED, OURS },
		OffList{ "MemoryLounger", LEFT | SAVED, "gives our player's controls back, session or not" },
		OffList{ "MenuIcons", LEFT | SAVED | LOADED, DRAWN },
		OffList{ "Overboss", SAVED | LOADED, "reads his quest and his shield again at each look; a friend's word on the shield runs out by itself" },
		OffList{ "ParkedSuits", SAVED, "what it hides or moves of our own frames is their 3D, in no save, or our game's own place for one" },
		OffList{ "Party", SAVED, OF_SESSION },
		OffList{ "Puppets", LEFT | SAVED | LOADED, "whoever registered a figure (RemotePlayers, NpcSync) takes it off, and they are on every list" },
		OffList{ "QuestRewards", SAVED, OURS },
		OffList{ "QuestTallies", LEFT | SAVED | LOADED, "QuestSync resets it, for another session (OnServerChanged) and at a load (Rebaseline); its counts belong in the save" },
		OffList{ "QuestWatch", LEFT | SAVED, DEVELOPER },
		OffList{ "RadioTogether", SAVED | LOADED, "sounds only, in no save; Radio::BeforeLoad ends them for a load" },
		OffList{ "RaidGoalNotices", SAVED, "notices only: it reads our player's raids and changes nothing in the world" },
		OffList{ "RaidSettlements", LEFT | SAVED, "it reads the raids of our player's own game, session or not, and changes nothing" },
		OffList{ "RealTime", SAVED | LOADED, OF_SESSION },
		OffList{ "Rides", SAVED | LOADED, "reads what our player rides each frame, and says it when it changed; a friend's is the session's" },
		OffList{ "RollHook", SAVED | LOADED, OF_SESSION },
		OffList{ "Sneaking", SAVED | LOADED, "in no save; what an NPC knows is looked up afresh and runs out by itself" },
		OffList{ "Steam", LEFT | SAVED | LOADED, "Steam's own invites and joins, which outlive a session" },
		OffList{ "Story", SAVED | LOADED, "reads our game's story afresh each frame" },
		OffList{ "SyncAnimMark", LEFT | SAVED, "mends a mark on our own player after a load, session or not" },
		OffList{ "SyncAnimProbe", LEFT | SAVED | LOADED, DEVELOPER },
		OffList{ "TerminalSync", SAVED, OURS },
		OffList{ "Traps", SAVED, OURS },
		OffList{ "UiDevHud", LEFT | SAVED | LOADED, DEVELOPER },
		OffList{ "UiPages", LEFT | SAVED | LOADED, "our menu's pages, made from what is true at the moment" },
		OffList{ "UiPingHud", LEFT | SAVED | LOADED, DRAWN },
		OffList{ "UiTalkHud", LEFT | SAVED | LOADED, DRAWN },
		OffList{ "VaultShare", LEFT | SAVED, "a call it made runs on past the session and a save; the vault it gives is our game's own, and belongs in its save" },
		OffList{ "VatsTargets", LEFT | SAVED | LOADED, "its Frame empties the list out of a session, and fills it afresh in one" },
		OffList{ "VirtualPad", LEFT | SAVED | LOADED, DEVELOPER },
		OffList{ "Voice", SAVED | LOADED, OF_SESSION },
	};

	// Whether nothing is wrong; what is, is printed.
	bool Nothing(const std::string& a_wrong)
	{
		if (!a_wrong.empty()) {
			Test::Print("  %s\n", a_wrong.c_str());
		}
		return a_wrong.empty();
	}

	// From a_from up to the next a_to after it: empty if either isn't there.
	std::string Between(const std::string& a_code, std::string_view a_from, std::string_view a_to)
	{
		const auto from = a_code.find(a_from);
		const auto to = from == std::string::npos ? from : a_code.find(a_to, from + a_from.size());
		return to == std::string::npos ? std::string{} : a_code.substr(from, to - from);
	}

	bool InName(char a_c) { return std::isalnum(static_cast<unsigned char>(a_c)) != 0 || a_c == '_'; }

	// Every Part::function( called in a_code.
	std::vector<std::pair<std::string, std::string>> CallsIn(const std::string& a_code)
	{
		std::vector<std::pair<std::string, std::string>> out;
		for (auto at = a_code.find("::"); at != std::string::npos; at = a_code.find("::", at + 2)) {
			auto from = at;
			while (from > 0 && InName(a_code[from - 1])) {
				--from;
			}
			auto to = at + 2;
			while (to < a_code.size() && InName(a_code[to])) {
				++to;
			}
			if (from < at && to > at + 2 && to < a_code.size() && a_code[to] == '(') {
				out.emplace_back(a_code.substr(from, at - from), a_code.substr(at + 2, to - at - 2));
			}
		}
		return out;
	}

	std::set<std::string> PartsIn(const std::string& a_code)
	{
		std::set<std::string> out;
		for (auto& [part, function] : CallsIn(a_code)) {
			out.insert(part);
		}
		return out;
	}

	struct ListSources
	{
		std::string session;
		std::string main;
		std::string disconnected;
		std::string switched;
		std::string beforeBoth;
		std::string gameLoaded;
		std::string preSave;
		std::string preLoad;
		std::string postLoad;

		bool Read()
		{
			const auto root = SourceTree::Root();
			if (!root) {
				return false;
			}
			session = SourceTree::CodeOnly(SourceTree::Read(*root / "src" / "net" / "Session.cpp"));
			main = SourceTree::CodeOnly(SourceTree::Read(*root / "src" / "main.cpp"));
			disconnected = Between(session, "\t\tvoid OnDisconnected()\n", "\n\t\t}\n");
			switched = Between(session, "\t\tvoid SwitchServer(std::string a_address)\n", "\n\t\t}\n");
			beforeBoth = Between(session, "\tvoid OnBeforeSaveOrLoad(", "\n\t}\n");
			gameLoaded = Between(session, "\tvoid OnGameLoaded(", "\n\t}\n");
			preSave = Between(main, "case F4SE::MessagingInterface::kPreSaveGame:", "case F4SE::MessagingInterface::kPostSaveGame:");
			preLoad = Between(main, "case F4SE::MessagingInterface::kPreLoadGame:", "case F4SE::MessagingInterface::kPreSaveGame:");
			postLoad = Between(main, "case F4SE::MessagingInterface::kPostLoadGame:", "default:");
			return !disconnected.empty() && !switched.empty() && !beforeBoth.empty() && !gameLoaded.empty() && !preSave.empty() && !preLoad.empty() && !postLoad.empty();
		}
	};
}

TEST("clean-up lists: a part that runs each frame is on each, or says here why not")
{
	ListSources sources;
	REQUIRE(sources.Read());

	std::set<std::string> parts;
	for (const auto& [part, function] : CallsIn(sources.session + sources.main)) {
		if (part != "Session" && (function.ends_with("Frame") || function == "Tick" || function == "Update")) {
			parts.insert(part);
		}
	}
	CHECK(parts.size() > 50);  // the calls were found at all

	const auto left = PartsIn(sources.disconnected + sources.switched);
	const auto saved = PartsIn(sources.beforeBoth + sources.preSave);
	const auto loaded = PartsIn(sources.beforeBoth + sources.preLoad + sources.gameLoaded + sources.postLoad);

	std::string wrong;
	for (const auto& part : parts) {
		const unsigned off = (left.contains(part) ? 0u : LEFT) | (saved.contains(part) ? 0u : SAVED) | (loaded.contains(part) ? 0u : LOADED);
		const auto     entry = std::ranges::find(OFF_LISTS, part, &OffList::part);
		const unsigned excused = entry == OFF_LISTS.end() ? 0u : entry->lists;
		const auto     say = [&](unsigned a_list, std::string_view a_name) {
			if ((off & a_list) != 0 && (excused & a_list) == 0) {
				wrong += part + " runs each frame and isn't on the list for " + std::string{ a_name } + "; ";
			} else if ((off & a_list) == 0 && (excused & a_list) != 0) {
				wrong += part + " is on the list for " + std::string{ a_name } + " now: take that out of OFF_LISTS; ";
			}
		};
		say(LEFT, "leaving the session");
		say(SAVED, "a save");
		say(LOADED, "a load");
	}
	for (const auto& entry : OFF_LISTS) {
		if (!parts.contains(std::string{ entry.part })) {
			wrong += std::string{ entry.part } + " runs in no frame any more: take it out of OFF_LISTS; ";
		}
		CHECK(!entry.why.empty());
	}
	CHECK(Nothing(wrong));
}

TEST("clean-up lists: each part's step in them is guarded, so one that throws doesn't stop the rest")
{
	ListSources sources;
	REQUIRE(sources.Read());

	// A call that stands on a line of its own, at the function's own depth, is in no guard.
	const auto bare = [](const std::string& a_body, std::string_view a_indent) {
		std::string out;
		for (std::size_t at = 0; at < a_body.size();) {
			const auto end = (std::min)(a_body.find('\n', at), a_body.size());
			const auto line = std::string_view{ a_body }.substr(at, end - at);
			at = end + 1;
			if (!line.starts_with(a_indent) || line.size() <= a_indent.size() || std::isupper(static_cast<unsigned char>(line[a_indent.size()])) == 0) {
				continue;
			}
			auto name = a_indent.size();
			while (name < line.size() && InName(line[name])) {
				++name;
			}
			if (line.substr(name).starts_with("::") && !line.substr(a_indent.size()).starts_with("REX::")) {
				out += std::string{ line.substr(a_indent.size()) } + " ";
			}
		}
		return out;
	};
	CHECK(Nothing(bare(sources.disconnected, "\t\t\t")));
	CHECK(Nothing(bare(sources.switched, "\t\t\t")));
	CHECK(Nothing(bare(sources.gameLoaded, "\t\t")));
	CHECK(bare("\t\tDrops::Reset();\n\t\tGuarded(LEAVE, , [&] { Gifts::Reset(); });\n", "\t\t") == "Drops::Reset(); ");
}
