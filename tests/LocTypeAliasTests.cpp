// A quest that takes an NPC by its type in a place rather than by name (src/game/LocTypeAliases.h): Swan is the Boss of Swan's
// Pond. His death in a friend's game waits here till the quest has started, as for one named by the quest.

#include "Test.h"

#include "game/LocTypeAliases.h"
#include "game/PlannedQuests.h"
#include "game/RemoteEdits.h"

#include <algorithm>
#include <set>
#include <vector>

namespace
{
	constexpr std::uint32_t SWANS_POND = 0x00046BB5;  // DN131
	constexpr std::uint32_t SWAN = 0x00056B7B;
	constexpr std::uint32_t SWAN_FLAGS = 0x280;  // Allow Disabled, Allow Reserved
	constexpr std::uint32_t RAIDER_A = 0x0001F001;
	constexpr std::uint32_t RAIDER_B = 0x0001F002;

	// One player's game: whether its quest has run, and who stands.
	struct Game
	{
		LocTypeAliases::Index   index;
		std::set<std::uint32_t> gone;     // dead here
		std::set<std::uint32_t> waiting;  // dead in a friend's game, off here
		bool                    ran = false;

		void Named(std::vector<std::uint32_t> a_refs, std::uint32_t a_flags = SWAN_FLAGS) { index.Add(SWANS_POND, a_flags, std::move(a_refs)); }

		bool Needs(std::uint32_t a_ref) const
		{
			for (const auto& row : index.Of(a_ref)) {
				if (RemoteEdits::KillWaitsForStart({ .flags = row.flags, .running = ran }) &&
					index.OnlyOne(row, a_ref, [&](std::uint32_t a_other) { return !gone.contains(a_other); })) {
					return true;
				}
			}
			return false;
		}

		// A friend's word that a_ref, off here, died.
		void Hear(std::uint32_t a_ref) { Needs(a_ref) ? waiting.insert(a_ref) : gone.insert(a_ref); }

		// Our player comes to the place: the quest starts if the engine can fill its alias, and the kills that waited land.
		void Arrive()
		{
			for (const auto& row : index.Of(SWAN)) {
				ran = ran || !gone.contains(SWAN) || !index.OnlyOne(row, SWAN, [&](std::uint32_t a_other) { return !gone.contains(a_other); });
			}
			std::erase_if(waiting, [&](std::uint32_t a_ref) { return !Needs(a_ref) && gone.insert(a_ref).second; });
		}
	};
}

TEST("loc type aliases: Swan, killed in one game, still starts his quest in two, three and four, one joining late")
{
	for (std::size_t players = 2; players <= 4; ++players) {
		std::vector<Game> friends(players - 1);  // the last joins after his death, and is told it then
		for (auto& game : friends) {
			game.Named({ SWAN });
			game.Hear(SWAN);
			CHECK(game.waiting.contains(SWAN));
			CHECK(!game.gone.contains(SWAN));
		}
		for (auto& game : friends) {
			game.Arrive();
			CHECK(game.ran);
			CHECK(game.gone.contains(SWAN));  // and then he dies here too
			CHECK(game.waiting.empty());
		}
	}
}

TEST("loc type aliases: with others of the type there, only the last one's death waits")
{
	Game game;
	game.Named({ SWAN, RAIDER_A, RAIDER_B });
	game.Hear(RAIDER_A);
	CHECK(game.gone.contains(RAIDER_A));
	game.Hear(SWAN);
	CHECK(game.gone.contains(SWAN));
	game.Hear(RAIDER_B);
	CHECK(game.waiting.contains(RAIDER_B));
	game.Arrive();
	CHECK(game.ran);
	CHECK(game.gone.contains(RAIDER_B));
}

TEST("loc type aliases: a quest that has run, or does without him, holds nothing back; nor does a place with none of the type")
{
	Game ran;
	ran.Named({ SWAN });
	ran.ran = true;
	CHECK(!ran.Needs(SWAN));
	Game optional;
	optional.Named({ SWAN }, SWAN_FLAGS | RemoteEdits::ALIAS_OPTIONAL);
	optional.Named({ SWAN }, SWAN_FLAGS | RemoteEdits::ALIAS_ALLOW_DEAD);
	CHECK(!optional.Needs(SWAN));
	Game none;
	none.Named({});
	CHECK(none.index.Aliases() == 0);
	CHECK(!none.Needs(SWAN));
	CHECK(!none.Needs(RAIDER_A));
}

// WorldSync's index of them holds the quests that count (PlannedQuests::Counts), made anew as the plan changes. A quest mod's
// people are the bosses of its places as the game's are of theirs.
TEST("loc type aliases: a mod's boss waits for the mod's quest while the host's plan has it, in every game, and no quest left out holds one")
{
	constexpr std::uint32_t MOD_QUEST = 0x05000800, MOD_BOSS = 0x05000900, MOD_GUARD = 0x05000901;
	struct Naming
	{
		PlannedQuests::ReadFor built;
		LocTypeAliases::Index  index;

		const LocTypeAliases::Index& For(std::uint32_t a_revision, bool a_planned)
		{
			if (built.Stale(a_revision)) {
				*this = {};
				built.Read(a_revision);
				if (PlannedQuests::Counts(true, false)) {
					index.Add(SWANS_POND, SWAN_FLAGS, { SWAN });
				}
				if (PlannedQuests::Counts(false, a_planned)) {
					index.Add(MOD_QUEST, SWAN_FLAGS, { MOD_BOSS, MOD_GUARD });
				}
			}
			return index;
		}
	};
	const auto waits = [](const LocTypeAliases::Index& a_index, std::uint32_t a_ref, const std::set<std::uint32_t>& a_dead) {
		return std::ranges::any_of(a_index.Of(a_ref), [&](const LocTypeAliases::Row& a_row) {
			return RemoteEdits::KillWaitsForStart({ .flags = a_row.flags }) && a_index.OnlyOne(a_row, a_ref, [&](std::uint32_t a_other) { return !a_dead.contains(a_other); });
		});
	};
	for (int players = 2; players <= 4; ++players) {
		Naming naming;  // the one who joined last, told of the others' kills
		CHECK(!waits(naming.For(0, false), MOD_BOSS, { MOD_GUARD }));  // no plan yet
		CHECK(waits(naming.For(0, false), SWAN, {}));
		CHECK(waits(naming.For(1, true), MOD_BOSS, { MOD_GUARD }));    // the plan came
		CHECK(!waits(naming.For(1, true), MOD_BOSS, {}));              // the guard is left to take
		CHECK(waits(naming.For(1, true), SWAN, {}));
		CHECK(naming.For(1, true).Aliases() == 2);
		CHECK(!waits(naming.For(2, false), MOD_BOSS, { MOD_GUARD }));  // it was dropped
		CHECK(waits(naming.For(2, false), SWAN, {}));
		CHECK(naming.For(2, false).Aliases() == 1);  // none is counted twice
	}
}
