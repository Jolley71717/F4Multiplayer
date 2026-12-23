// The menu's side of a listed game: the words of a found game's row (game/FindGame.h), the name a host types for the list, how
// far the main story is told to be (game/StoryProgress.h), and the settings that go with it.

#include "Test.h"

#include "ConfigRead.h"
#include "Name.h"
#include "SessionListing.h"
#include "Text.h"
#include "game/AchievementStages.h"
#include "game/FindGame.h"
#include "game/StoryProgress.h"

#include <algorithm>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace
{
	using Stage = std::pair<std::uint32_t, std::uint16_t>;

	SessionListing::Story StoryWith(const std::set<Stage>& a_done)
	{
		return StoryProgress::Of([&](std::uint32_t a_quest, std::uint16_t a_stage) { return a_done.contains({ a_quest, a_stage }); });
	}

	SessionListing::Found Game()
	{
		SessionListing::Found game;
		game.id = 1;
		game.listing.name = "Night shift";
		game.listing.players = 2;
		game.listing.version = *VersionCheck::Parse("0.36.0");
		return game;
	}
}

TEST("find a game: the main story's steps come in order, the furthest one counts, and either ending finishes it")
{
	using Story = SessionListing::Story;
	CHECK(StoryWith({}) == Story::kStart);
	std::set<Stage> done;
	for (const auto& [quest, stage, step] : StoryProgress::MILESTONES) {
		CHECK(StoryWith({ { quest, stage } }) == step);  // alone, whatever came before it
		done.insert({ quest, stage });
		CHECK(StoryWith(done) == step);
	}
	CHECK(StoryWith({ { 0x0229EE, 1000 } }) == Story::kFinished);
	CHECK(StoryWith({ { 0x0BAD00, 200 } }) == Story::kFinished);
	CHECK(StoryWith({ { 0x0229EE, 999 } }) == Story::kStart);  // another stage of the quest is none
	// Each is a stage the game's own scripts award an achievement at (the table made from them).
	for (const auto& milestone : StoryProgress::MILESTONES) {
		CHECK(std::ranges::any_of(AchievementStages::REACHES, [&](const auto& a_reach) {
			return a_reach.awardFile == 0 && a_reach.awardQuest == milestone.quest && a_reach.awardStage == milestone.stage;
		}));
	}
}

TEST("find a game: a row names the game with its players, and what stands beside it says why it can't be joined first")
{
	Text::Use("en", {});
	auto game = Game();
	CHECK(FindGame::Label(game.listing) == "Night shift (2/4)");
	CHECK(FindGame::Details(game) == "Main story: just begun\nVersion 0.36.0");
	game.listing.story = SessionListing::Story::kLate;
	game.listing.mods = true;
	game.listing.password = true;
	game.standing = SessionListing::Standing::kFull;
	CHECK(FindGame::Details(game) == "This game is full.\nMain story: near the end\nVersion 0.36.0\nOther mods are in use\nA password is needed");
	// Every step and every standing has words of its own; only a game that can be joined has no reason against it.
	std::set<std::string> stories;
	for (std::uint32_t step = 0; step <= SessionListing::LAST_STORY; ++step) {
		stories.insert(Text::Get(FindGame::StoryKey(static_cast<SessionListing::Story>(step))));
	}
	CHECK(stories.size() == SessionListing::LAST_STORY + 1);
	CHECK(FindGame::WhyNotKey(SessionListing::Standing::kJoins).empty());
	std::set<std::string_view> reasons;
	for (const auto standing : { SessionListing::Standing::kFull, SessionListing::Standing::kHostOlder, SessionListing::Standing::kHostNewer }) {
		CHECK(!FindGame::WhyNotKey(standing).empty());
		reasons.insert(FindGame::WhyNotKey(standing));
	}
	CHECK(reasons.size() == 3u);
}

TEST("find a game: a name for the list takes any script's letters and nothing that a listing would drop")
{
	std::string typed;
	CHECK(!FindGame::AddTyped(typed, ' '));  // not first
	for (const std::uint32_t c : { 0x4Eu, 0x20u, 0xE9u, 0x416u, 0x591Cu }) {  // N, a space, e acute, Zhe, "night"
		CHECK(FindGame::AddTyped(typed, c));
	}
	CHECK(typed == "N \xC3\xA9\xD0\x96\xE5\xA4\x9C");
	for (const std::uint32_t c : { 0x0u, 0x9u, 0xDu, 0x3Cu, 0x3Eu, 0x7Fu, 0x85u, 0x200Bu, 0x202Eu, 0xD83Du, 0xDE00u, 0xFEFFu, 0x1F600u }) {
		CHECK(!FindGame::AddTyped(typed, c));
	}
	CHECK(SessionListing::ListedName(typed) == typed);
	// A whole character goes at a time.
	CHECK(FindGame::Backspace(typed));
	CHECK(typed == "N \xC3\xA9\xD0\x96");
	CHECK(FindGame::Backspace(typed));
	CHECK(FindGame::Backspace(typed));
	CHECK(typed == "N ");
	CHECK(FindGame::Backspace(typed));
	CHECK(FindGame::Backspace(typed));
	CHECK(!FindGame::Backspace(typed));
	CHECK(typed.empty());
	// As many characters as a listing holds, whatever their size, and the listing takes them all.
	for (int i = 0; i < 100; ++i) {
		(void)FindGame::AddTyped(typed, 0x591C);
	}
	CHECK(Name::Characters(typed) == SessionListing::MAX_NAME);
	CHECK(SessionListing::ListedName(typed) == typed);
	// A paste: its first line, cleaned the same way.
	CHECK(FindGame::FromClipboard("  Night <b>shift\r\nmore") == "Night bshift");
	CHECK(FindGame::FromClipboard("\r\nmore").empty());
	CHECK(Name::Characters(FindGame::FromClipboard(std::string(500, 'x'))) == SessionListing::MAX_NAME);
}

TEST("find a game: nothing is listed and strangers can't build unless the settings file says so")
{
	const auto read = [](std::string_view a_text) {
		Config::Settings settings;
		Config::Read(a_text, settings, [](bool, const std::string&) {});
		return settings;
	};
	const auto missing = read("");
	CHECK(!missing.listGame);
	CHECK(!missing.strangersBuild);
	CHECK(missing.listName.empty());
	const auto set = read("bListGame = true\nsListName = Night shift\nbStrangersBuild = true\n");
	CHECK(set.listGame);
	CHECK(set.strangersBuild);
	CHECK(set.listName == "Night shift");
}

TEST("find a game: what the host reads before the game is listed says who can be seen and what a stranger can do")
{
	// The words that must not get lost in a rewrite: nobody in without the host, Steam accounts seen before the host is asked
	// (friends' too), and what may be taken or done.
	const auto seen = Text::GetEnglish("menu.list_confirm");
	for (const std::string_view words : { "Nobody gets in until you let them in", "Steam account of everyone", "before you are asked", "friends who joined" }) {
		CHECK(seen.find(words) != std::string_view::npos);
	}
	const auto can = Text::GetEnglish("menu.list_can");
	for (const std::string_view words : { "containers", "what others put in chests", "settlers", "terminals", "can't build", "Save your game first" }) {
		CHECK(can.find(words) != std::string_view::npos);
	}
	// And the player who asks: their account is seen even if they are turned away.
	const auto ask = Text::GetEnglish("menu.find_ask");
	CHECK(ask.find("your Steam account, even if the host turns you away") != std::string_view::npos);
	CHECK(ask.find("save your game first") != std::string_view::npos);
}
