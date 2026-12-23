// A quest that takes an NPC by its type in a place rather than by name (src/game/LocTypeAliases.h): Swan is the Boss of Swan's
// Pond. His death in a friend's game waits here till the quest has started, as for one named by the quest.

#include "Test.h"

#include "game/LocTypeAliases.h"
#include "game/RemoteEdits.h"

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
