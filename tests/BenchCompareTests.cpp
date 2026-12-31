#include "Test.h"

#include "game/BenchCompare.h"
#include "game/BuiltWalk.h"

#include <algorithm>
#include <map>
#include <set>
#include <vector>

// What a mod's scripts build at a settlement, seen by comparing the workbench's list with what was reported.
namespace
{
	using namespace std::chrono_literals;
	using BenchCompare::Clock;
	using BenchCompare::Seen;

	constexpr std::uint32_t BENCH = 0x0001A2B3;
	constexpr std::uint32_t WALL = 0x00020001, FLOOR = 0x00020002, CRATE = 0x00020003;

	// The host's world, and what its game tells the others of it, by hand or through the comparison.
	struct World
	{
		struct Piece
		{
			std::uint32_t base = WALL;
			std::uint32_t handle = 0;
			float         x = 0.0f;
			bool          off = false;
			bool          deleted = false;
			bool          held = false;
			bool          loose = false;
			bool          listed = true;
			bool          buildable = true;
			bool          inBooks = false;  // our books of friends' pieces or drops hold its ID
		};
		std::map<std::uint32_t, Piece> pieces;
		bool                           settled = true;
		bool                           readable = true;
		bool                           lineFull = false;
		std::uint32_t                  nextHandle = 1;
		std::size_t                    looks = 0;
		std::size_t                    seenDeleted = 0;

		BenchCompare::Compare   compare;
		BuiltWalk::Walk         walk;
		std::vector<std::pair<std::uint8_t, std::uint32_t>> told;     // op, id: in order
		std::map<std::uint32_t, std::uint32_t>              friends;  // a friend's game: id, base
		std::vector<std::uint32_t>                          audit;
		std::vector<std::uint32_t>                          stay;  // containers said to stay
		std::size_t                                         brakes = 0;
		Clock::time_point                                   now{ 1000s };

		Piece& Build(std::uint32_t a_id, std::uint32_t a_base = WALL, float a_x = 0.0f)
		{
			return pieces[a_id] = { .base = a_base, .handle = nextHandle++, .x = a_x };
		}

		Protocol::WorkshopItem ItemOf(std::uint32_t a_id, std::uint8_t a_op)
		{
			Protocol::WorkshopItem item;
			item.refId = a_id;
			item.op = a_op;
			item.base = pieces[a_id].base;
			item.workshop = BENCH;
			item.position[0] = pieces[a_id].x;
			return item;
		}

		void Tell(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle)
		{
			told.emplace_back(a_item.op, a_item.refId);
			if (a_item.op == Protocol::WorkshopOp::kPlaced) {
				friends[a_item.refId] = a_item.base;
			} else {
				friends.erase(a_item.refId);
			}
			compare.Reported(a_item, a_handle);
		}

		// The workshop's own event, as for a piece placed by hand.
		void Placed(std::uint32_t a_id)
		{
			if (BuiltWalk::Tells(Protocol::WorkshopOp::kPlaced, a_id, pieces[a_id].buildable)) {
				TellPlaced(a_id);
			}
		}
		// Pieces a script placed: no event tells of them, a look finds them.
		void FindAll()
		{
			for (int i = 0; i < 10000 && friends.size() < pieces.size(); ++i) {
				Frame();
			}
			Run(1s);
		}
		// Told by the walk over what was built before the session.
		void Walked(std::uint32_t a_id)
		{
			compare.Walked(a_id, pieces[a_id].handle);
			TellPlaced(a_id);
		}
		void TellPlaced(std::uint32_t a_id) { Tell(ItemOf(a_id, Protocol::WorkshopOp::kPlaced), pieces[a_id].handle); }

		bool Settled(std::uint32_t) { return settled; }

		std::optional<std::vector<std::uint32_t>> List(std::uint32_t)
		{
			if (!readable) {
				return std::nullopt;
			}
			std::vector<std::uint32_t> ids;
			for (const auto& [id, piece] : pieces) {
				if (piece.listed) {
					ids.push_back(id);
				}
			}
			return ids;
		}

		BenchCompare::Look Look(std::uint32_t a_id)
		{
			++looks;
			const auto it = pieces.find(a_id);
			if (it == pieces.end()) {
				return {};
			}
			const auto&        piece = it->second;
			BenchCompare::Look look{ .handle = piece.handle, .base = piece.base, .loose = piece.loose, .deleted = piece.deleted };
			look.position[0] = piece.x;
			seenDeleted += piece.deleted ? 1 : 0;
			look.seen = piece.held ? Seen::kBusy : piece.deleted || piece.inBooks ? Seen::kDeleted : piece.off || !piece.listed || !piece.buildable ? Seen::kOff : Seen::kStands;
			return look;
		}

		void New(std::uint32_t a_id) { walk.OfferLate({ .ref = a_id, .bench = BENCH, .buildable = true }); }

		bool Scrapped(const Protocol::WorkshopItem& a_item, std::uint32_t a_handle)
		{
			if (lineFull) {
				return false;
			}
			walk.Forget(a_item.refId);
			Tell(a_item, a_handle);
			return true;
		}

		bool Moved(std::uint32_t a_id)
		{
			Placed(a_id);
			return true;
		}
		bool Container(const Protocol::WorkshopItem& a_item) { return a_item.base == CRATE; }
		void Stays(const Protocol::WorkshopItem& a_item, std::uint32_t) { stay.push_back(a_item.refId); }
		void Braked(std::uint32_t, std::size_t, std::size_t) { ++brakes; }
		void Missing(const Protocol::WorkshopItem& a_item) { audit.push_back(a_item.refId); }

		bool Report(const BuiltWalk::Piece& a_piece)
		{
			if (!(a_piece.late && compare.Knows(a_piece.ref)) && pieces.contains(a_piece.ref) && !pieces[a_piece.ref].off && !pieces[a_piece.ref].deleted) {
				Placed(a_piece.ref);
			}
			return true;
		}

		void Frame()
		{
			compare.Frame(*this, std::vector{ BENCH }, now);
			walk.ReportSome(*this);
			now += 16ms;
		}
		void Run(Clock::duration a_time)
		{
			for (const auto end = now + a_time; now < end;) {
				Frame();
			}
		}
		[[nodiscard]] std::size_t Told(std::uint8_t a_op, std::uint32_t a_id) const
		{
			return static_cast<std::size_t>(std::ranges::count(told, std::pair{ a_op, a_id }));
		}
	};
	constexpr auto PLACED = Protocol::WorkshopOp::kPlaced;
	constexpr auto SCRAPPED = Protocol::WorkshopOp::kScrapped;
}

TEST("bench compare: 300 pieces a script places at once all reach the friends, once each, a few a frame")
{
	World world;
	world.Run(1s);
	for (std::uint32_t i = 0; i < 300; ++i) {
		world.Build(0xFF001000 + i);
	}
	std::size_t most = 0;
	for (int i = 0; i < 3000; ++i) {
		world.looks = 0;
		world.Frame();
		most = (std::max)(most, world.looks);
	}
	CHECK(world.friends.size() == 300);
	CHECK(world.told.size() == 300);
	CHECK(most <= BenchCompare::LOOKS_PER_FRAME);
	CHECK(world.compare.Found() == 300);
}

TEST("bench compare: a piece built by hand is told by its own event alone, also one whose event comes between the two looks")
{
	World world;
	world.Build(0xFF001000);
	world.Placed(0xFF001000);
	world.Run(100ms);
	world.Build(0xFF001001);
	world.Run(BenchCompare::ROUND_EVERY + 100ms);  // the first look has been
	CHECK(world.Told(PLACED, 0xFF001001) == 0);
	world.Placed(0xFF001001);
	world.Run(40s);
	CHECK(world.told.size() == 2);
}

TEST("bench compare: a bed, stairs and walls our player placed never go for being off, unlinked, unread or in our books: only deleted")
{
	// A player's report: what the host built showed for the friends some ten seconds, then went, while it stood in the host's game.
	World world;
	for (std::uint32_t id = 0xFF001000; id < 0xFF001007; ++id) {
		world.Build(id);
		world.Placed(id);
	}
	world.Run(20s);  // all seen standing
	world.pieces[0xFF001000].off = true;
	world.pieces[0xFF001001].listed = false;
	world.pieces[0xFF001002].buildable = false;
	world.pieces[0xFF001003].inBooks = true;
	world.pieces[0xFF001004].inBooks = true;
	world.pieces[0xFF001004].handle = 77;  // made again with its area as well
	world.pieces.erase(0xFF001005);
	world.Run(90s);
	CHECK(world.friends.size() == 7);
	CHECK(world.compare.Gone() == 0);
	CHECK(world.audit.empty());  // (the audit would call it gone 10 s later)
	CHECK(world.stay.size() == 6);
	world.pieces[0xFF001000].deleted = world.pieces[0xFF001003].deleted = true;
	world.Run(40s);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 1);
	CHECK(world.Told(SCRAPPED, 0xFF001003) == 1);
	CHECK(world.friends.size() == 5);
}

TEST("bench compare: a piece our player placed whose object a mod swaps is shown as the new one, never taken away")
{
	World world;
	world.Build(0xFF001000);
	world.Build(0xFF001001);
	world.Placed(0xFF001000);
	world.Placed(0xFF001001);
	world.Run(1s);
	world.pieces[0xFF001000].base = FLOOR;
	world.Build(0xFF001001, FLOOR).off = true;  // another handle, and off
	world.Run(60s);
	CHECK(world.compare.Gone() == 0);
	CHECK(world.friends[0xFF001000] == FLOOR);
	CHECK(world.friends[0xFF001001] == WALL);
}

TEST("bench compare: a piece the look found is no copy of a friend's while it is the reference we reported")
{
	World world;
	world.Build(0xFF001000);
	world.Build(0xFF001001);
	world.FindAll();
	world.pieces[0xFF001000].inBooks = true;
	world.pieces[0xFF001001].inBooks = true;
	world.pieces[0xFF001001].handle = 77;  // the ID used again, for a copy
	world.Run(60s);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 0);
	CHECK(world.Told(SCRAPPED, 0xFF001001) == 1);
}

TEST("bench compare: a piece built before the session stays while it is off or unlinked, and the audit judges it once it isn't in memory")
{
	World world;
	for (std::uint32_t id = 0xFF001000; id < 0xFF001003; ++id) {
		world.Build(id);
		world.Walked(id);
	}
	world.Run(20s);
	world.pieces[0xFF001000].off = true;
	world.pieces[0xFF001001].listed = false;
	world.pieces.erase(0xFF001002);
	world.Run(60s);
	CHECK(world.compare.Gone() == 0);
	CHECK(world.audit == std::vector<std::uint32_t>{ 0xFF001002 });
}

TEST("bench compare: the audit never calls a piece gone that our player placed, unless the engine deleted it")
{
	using Keep = BenchCompare::Compare::Keep;
	World world;
	world.Build(0xFF001000);
	world.Placed(0xFF001000);
	const auto handle = world.pieces[0xFF001000].handle;
	CHECK(world.compare.Keeps(0xFF001000, handle) == Keep::kStands);
	CHECK(world.compare.Keeps(0xFF001000, 77) == Keep::kStands);  // made again with its area
	CHECK(world.compare.Keeps(0xFF001000, 0) == Keep::kUnseen);  // not in memory
	CHECK(world.compare.Keeps(0xFF001009, 5) == Keep::kNo);  // not reported since the load: an older save's
	world.Build(0xFF001001);
	world.Walked(0xFF001001);
	CHECK(world.compare.Keeps(0xFF001001, world.pieces[0xFF001001].handle) == Keep::kStands);
	CHECK(world.compare.Keeps(0xFF001001, 77) == Keep::kNo);
	CHECK(world.compare.Keeps(0xFF001001, 0) == Keep::kNo);
	world.pieces[0xFF001000].deleted = true;
	while (world.seenDeleted == 0 && world.looks < 1000) {
		world.Frame();
	}
	CHECK(world.compare.Keeps(0xFF001000, 0) == Keep::kNo);
}

TEST("bench compare: an old part a script deletes, switches off or unlinks goes for the friends too, and one switched on again is back")
{
	World world;
	for (std::uint32_t id = 0xFF001000; id < 0xFF001005; ++id) {
		world.Build(id);
	}
	world.FindAll();
	world.pieces[0xFF001000].off = true;
	world.pieces[0xFF001001].listed = false;
	world.pieces[0xFF001002].deleted = true;
	world.Run(40s);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 1);
	CHECK(world.Told(SCRAPPED, 0xFF001001) == 1);
	CHECK(world.Told(SCRAPPED, 0xFF001002) == 1);
	CHECK(world.friends.size() == 2);
	CHECK(world.compare.Gone() == 3);
	world.pieces[0xFF001000].off = false;
	world.Run(40s);
	CHECK(world.friends.size() == 3);
	CHECK(world.told.size() == 9);
}

TEST("bench compare: a new settlement's few pieces, built by hand and never once read as standing, stay for the friends")
{
	// What the look misses in a piece it misses from the first look on, and under BRAKE_FROM pieces nothing else holds a scrap back.
	World world;
	for (std::uint32_t id = 0xFF001000; id < 0xFF001005; ++id) {
		world.Build(id);
		world.Placed(id);
	}
	world.pieces[0xFF001000].off = world.pieces[0xFF001001].off = true;
	world.pieces[0xFF001002].listed = world.pieces[0xFF001003].listed = world.pieces[0xFF001004].listed = false;
	world.Run(60s);
	CHECK(world.friends.size() == 5);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 0);
	CHECK(world.stay.size() == 5);  // said once each
	// Made again with its area (a new handle), it is no other piece for that.
	world.pieces[0xFF001002].handle = 77;
	world.Run(40s);
	CHECK(world.friends.size() == 5);
	// Seen standing once, it still goes by nothing but a deletion.
	world.pieces[0xFF001000].off = false;
	world.Run(20s);
	world.pieces[0xFF001000].off = true;
	world.pieces[0xFF001001].deleted = true;
	world.Run(60s);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 0);
	CHECK(world.Told(SCRAPPED, 0xFF001001) == 1);
	CHECK(world.friends.size() == 4);
}

TEST("bench compare: a script's piece our player moves is still a script's, and one placed by hand stays by hand")
{
	World world;
	world.Build(0xFF001000);
	world.Build(0xFF001002);
	world.FindAll();
	world.Build(0xFF001001);
	world.Placed(0xFF001001);
	for (const std::uint32_t id : { 0xFF001000, 0xFF001001 }) {
		world.pieces[id].x = 300.0f;
		world.Placed(id);  // moved by hand
		world.pieces[id].off = true;
	}
	world.pieces[0xFF001002].x = 300.0f;  // moved by its script: a look tells of it
	world.pieces[0xFF001002].handle = 77;  // and made again with its area
	world.Run(40s);
	CHECK(world.compare.MovedPieces() == 1);
	world.pieces[0xFF001002].off = true;
	world.Run(60s);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 1);
	CHECK(world.Told(SCRAPPED, 0xFF001001) == 0);
	CHECK(world.Told(SCRAPPED, 0xFF001002) == 1);
}

TEST("bench compare: an armor rack, no turret or robot by its race, is neither told placed nor told gone")
{
	World world;
	world.Build(0xFF001000).buildable = false;
	world.Build(0xFF001001);
	world.Placed(0xFF001000);
	world.Placed(0xFF001001);
	world.Run(60s);
	CHECK(world.told.size() == 1);
	CHECK(world.Told(PLACED, 0xFF001001) == 1);
	// Told all the same, as 0.40 did, it is not scrapped while it stands.
	world.TellPlaced(0xFF001000);
	world.Run(60s);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 0);
	CHECK(world.friends.size() == 2);
}

TEST("built walk: only a placed piece of our own is held to what workshop mode builds")
{
	CHECK(BuiltWalk::Tells(PLACED, 0xFF001000, true));
	CHECK(!BuiltWalk::Tells(PLACED, 0xFF001000, false));
	CHECK(BuiltWalk::Tells(PLACED, 0x0001A2B3, false));  // the settlement's own, moved
	CHECK(BuiltWalk::Tells(SCRAPPED, 0xFF001000, false));
}

TEST("bench compare: pieces never seen standing count toward too many at once")
{
	World world;
	for (std::uint32_t i = 0; i < 20; ++i) {
		world.Build(0xFF001000 + i).off = i < 11;
		world.Placed(0xFF001000 + i);
	}
	world.Run(1s);
	for (std::uint32_t i = 11; i < 14; ++i) {
		world.pieces[0xFF001000 + i].off = true;
	}
	world.Run(60s);
	CHECK(world.friends.size() == 20);
	CHECK(world.brakes == 1);
}

TEST("bench compare: a part off or unlinked for seconds in the middle of a rebuild is left alone")
{
	World world;
	world.Build(0xFF001000);
	world.Build(0xFF001001);
	world.Placed(0xFF001000);
	world.Placed(0xFF001001);
	world.pieces[0xFF001000].off = true;
	world.pieces[0xFF001001].listed = false;
	world.Run(BenchCompare::OFF_FOR - 1s);
	world.pieces[0xFF001000].off = false;
	world.pieces[0xFF001001].listed = true;
	world.Run(60s);
	CHECK(world.told.size() == 2);
}

TEST("bench compare: a container switched off, unlinked or out of memory keeps what is in it, however long; only its deletion takes it away")
{
	World world;
	for (std::uint32_t id = 0xFF001000; id < 0xFF001003; ++id) {
		world.Build(id, CRATE);
		world.Placed(id);
	}
	const auto kept = world.pieces;
	world.pieces[0xFF001000].off = true;
	world.pieces[0xFF001001].listed = false;
	world.pieces.erase(0xFF001002);
	world.Run(60s);
	CHECK(world.told.size() == 3);
	CHECK(world.audit.empty());
	CHECK(world.stay.size() == 3);  // said once each
	world.pieces = kept;
	world.Run(60s);
	CHECK(world.told.size() == 3);
	world.pieces[0xFF001000].deleted = true;
	world.Run(40s);
	CHECK(world.told.size() == 4);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 1);
}

TEST("bench compare: a container moved while its area was away is moved for the friends, not emptied")
{
	World world;
	world.Build(0xFF001000, CRATE, 100.0f);
	world.Placed(0xFF001000);
	world.Run(1s);
	const auto crate = world.pieces[0xFF001000];
	world.compare.Drop();
	world.settled = false;
	world.pieces.clear();
	world.Run(60s);
	world.pieces[0xFF001000] = crate;
	world.pieces[0xFF001000].handle = 77;
	world.pieces[0xFF001000].x = 900.0f;
	world.settled = true;
	world.Run(40s);
	CHECK(world.Told(PLACED, 0xFF001000) == 2);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 0);
	CHECK(world.compare.MovedPieces() == 1);
}

TEST("bench compare: every link of a workbench gone for a round takes nothing from the friends, and is said once")
{
	World world;
	for (std::uint32_t i = 0; i < 100; ++i) {
		world.Build(0xFF001000 + i);
	}
	world.FindAll();
	for (auto& [id, piece] : world.pieces) {
		piece.listed = false;
	}
	world.Run(50s);
	CHECK(world.compare.Rounds() >= 3);
	CHECK(world.brakes == 1);
	for (auto& [id, piece] : world.pieces) {
		piece.listed = true;
	}
	world.Run(50s);
	CHECK(world.told.size() == 100);
	CHECK(world.compare.BrakedBenches() == 0);
	for (std::uint32_t i = 0; i < 40; ++i) {
		world.pieces[0xFF001000 + i].listed = false;  // less than half is no brake's business
	}
	world.Run(50s);
	CHECK(world.friends.size() == 60);
}

TEST("bench compare: a city plan's clear-out of 300 deleted pieces goes through at once, a few looks a frame")
{
	World world;
	for (std::uint32_t i = 0; i < 300; ++i) {
		world.Build(0xFF001000 + i);
		world.Placed(0xFF001000 + i);
	}
	world.Run(1s);
	for (auto& [id, piece] : world.pieces) {
		piece.deleted = true;
	}
	std::size_t most = 0;
	for (int i = 0; i < 1200; ++i) {
		world.looks = 0;
		world.Frame();
		most = (std::max)(most, world.looks);
	}
	CHECK(world.friends.empty());
	CHECK(world.told.size() == 600);
	CHECK(world.brakes == 0);
	CHECK(most <= BenchCompare::LOOKS_PER_FRAME);
}

TEST("bench compare: another object under a used ID takes the old one's place for the friends, the old one gone first")
{
	World world;
	world.Build(0xFF001000, WALL, 100.0f);
	world.Build(0xFF001001, WALL, 100.0f);
	world.FindAll();
	world.Build(0xFF001000, FLOOR, 100.0f);
	world.pieces[0xFF001001].deleted = true;
	while (world.seenDeleted == 0 && world.looks < 1000) {
		world.Frame();
	}
	REQUIRE(world.seenDeleted == 1);
	world.Build(0xFF001001, WALL, 900.0f);  // the same object again, after the old one's deletion was seen
	world.Run(40s);
	CHECK(world.friends[0xFF001000] == FLOOR);
	CHECK(world.told.size() == 6);
	for (const std::uint32_t id : { 0xFF001000, 0xFF001001 }) {
		const auto gone = std::ranges::find(world.told, std::pair{ SCRAPPED, id });
		REQUIRE(gone != world.told.end());
		CHECK(std::count(gone, world.told.end(), std::pair{ PLACED, id }) == 1);
	}
}

TEST("bench compare: pieces made again as their area loads (a new handle each) are the same, a loose one that rolled too")
{
	World world;
	world.Build(0xFF001000, WALL, 100.0f);
	world.Build(0xFF001001, WALL, 100.0f).loose = true;
	world.Placed(0xFF001000);
	world.Placed(0xFF001001);
	world.Run(1s);
	world.pieces[0xFF001000].handle = 77;
	world.pieces[0xFF001001].handle = 78;
	world.pieces[0xFF001001].x = 300.0f;
	world.Run(40s);
	CHECK(world.told.size() == 2);
}

TEST("bench compare: an area that unloads halfway takes nothing from the friends: what left memory is the audit's to judge, once")
{
	World world;
	for (std::uint32_t i = 0; i < 200; ++i) {
		world.Build(0xFF001000 + i);
		world.Walked(0xFF001000 + i);
	}
	world.told.clear();
	world.Frame();  // the round starts
	world.Frame();  // and has looked at some
	const auto kept = world.pieces;
	for (std::uint32_t i = 100; i < 200; ++i) {
		world.pieces.erase(0xFF001000 + i);
	}
	world.Frame();
	world.settled = false;
	world.compare.Drop();
	world.pieces.clear();
	world.Run(40s);
	CHECK(world.audit.size() <= BenchCompare::LOOKS_PER_FRAME);  // nothing asked once it wasn't settled
	world.settled = true;
	world.Run(60s);
	CHECK(world.audit.size() == 200);  // each once, however many rounds
	CHECK(world.told.empty());
	world.pieces = kept;
	world.Run(40s);
	CHECK(world.told.empty());
	CHECK(world.friends.size() == 200);
}

TEST("bench compare: a crate seen deleted once as its area goes, and there again with the area, keeps what is in it")
{
	World world;
	world.Build(0xFF001000, CRATE, 100.0f);
	world.Placed(0xFF001000);
	world.pieces[0xFF001000].deleted = true;
	while (world.seenDeleted == 0 && world.looks < 1000) {
		world.Frame();
	}
	REQUIRE(world.seenDeleted == 1);
	world.compare.Drop();  // the cells around us changed before the second look
	world.settled = false;
	world.Run(20s);
	world.pieces[0xFF001000].deleted = false;
	world.pieces[0xFF001000].handle = 77;  // made again with its area
	world.settled = true;
	world.Run(40s);
	CHECK(world.told.size() == 1);
	CHECK(world.friends.size() == 1);
}

TEST("bench compare: a crate deleted just before its area goes is still judged: by the audit, once it isn't in memory; one never seen deleted isn't")
{
	World world;
	for (const std::uint32_t id : { 0xFF001000, 0xFF001001 }) {
		world.Build(id, CRATE);
		world.Placed(id);
	}
	world.pieces[0xFF001000].deleted = true;
	while (world.seenDeleted == 0 && world.looks < 1000) {
		world.Frame();
	}
	REQUIRE(world.seenDeleted == 1);
	world.compare.Drop();
	world.compare.Drop();  // the cells change more than once on the way
	world.pieces.clear();
	world.Run(60s);
	CHECK(world.audit == std::vector<std::uint32_t>{ 0xFF001000 });
	CHECK(world.stay == std::vector<std::uint32_t>{ 0xFF001001 });
	CHECK(world.told.size() == 2);
	// Still there deleted as the area is back: gone by its looks, as ever.
	World back;
	back.Build(0xFF001000, CRATE);
	back.Placed(0xFF001000);
	back.pieces[0xFF001000].deleted = true;
	while (back.seenDeleted == 0 && back.looks < 1000) {
		back.Frame();
	}
	back.compare.Drop();
	back.Run(40s);
	CHECK(back.Told(SCRAPPED, 0xFF001000) == 1);
}

TEST("bench compare: a part switched on again after its second look, before the round ends, is not taken away")
{
	World world;
	for (const std::uint32_t id : { 0xFF001000, 0xFF001001 }) {
		world.Build(id);
		world.Placed(id);
		world.pieces[id].off = true;
	}
	world.Run(BenchCompare::OFF_FOR - 100ms);
	world.pieces[0xFF001001].off = false;  // on again elsewhere: looked at once more a second later, and the round waits for it
	world.pieces[0xFF001001].x = 500.0f;
	world.Run(500ms);
	world.pieces[0xFF001000].off = false;
	world.Run(60s);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 0);
	CHECK(world.compare.MovedPieces() == 1);
	CHECK(world.friends.size() == 2);
}

TEST("bench compare: many parts taken away at once are looked at a last time a few a frame, and all go")
{
	World world;
	for (std::uint32_t i = 0; i < 500; ++i) {
		world.Build(0xFF001000 + i);
	}
	world.FindAll();
	for (std::uint32_t i = 0; i < 200; ++i) {
		world.pieces[0xFF001000 + i].off = true;
	}
	std::size_t most = 0;
	for (int i = 0; i < 2000; ++i) {
		world.looks = 0;
		world.Frame();
		most = (std::max)(most, world.looks);
	}
	CHECK(world.friends.size() == 300);
	CHECK(world.brakes == 0);
	CHECK(most <= BenchCompare::LOOKS_PER_FRAME);
}

TEST("bench compare: the containers unlinked with the rest count toward too many at once")
{
	World world;
	for (std::uint32_t i = 0; i < 30; ++i) {
		world.Build(0xFF001000 + i, i < 18 ? CRATE : WALL);
		world.Placed(0xFF001000 + i);
	}
	world.Run(1s);
	for (auto& [id, piece] : world.pieces) {
		piece.listed = false;
	}
	world.Run(50s);
	CHECK(world.told.size() == 30);
	CHECK(world.brakes == 1);
	CHECK(world.compare.BrakedBenches() == 1);
	for (auto& [id, piece] : world.pieces) {
		piece.listed = true;
	}
	world.Run(50s);
	CHECK(world.compare.BrakedBenches() == 0);  // counted afresh each round
	CHECK(world.told.size() == 30);
}

TEST("bench compare: a crate whose object alone changes is the same reference and keeps what is in it; a wall is told anew")
{
	World world;
	world.Build(0xFF001000, CRATE);
	world.Build(0xFF001001, WALL);
	world.Placed(0xFF001000);
	world.Placed(0xFF001001);
	world.pieces[0xFF001000].base = FLOOR;  // the handles stay
	world.pieces[0xFF001001].base = FLOOR;
	world.Run(60s);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 0);
	CHECK(world.stay.size() == 1);
	CHECK(world.friends[0xFF001001] == FLOOR);
	world.Build(0xFF001000, FLOOR);  // another reference under its ID
	world.Run(40s);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 0);  // our player's own: what is in it is worth more than the swap
	CHECK(world.friends[0xFF001000] == CRATE);
	world.pieces[0xFF001000].deleted = true;  // deleted, it goes, whatever object stands there
	world.Run(40s);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 1);
	World scripts;
	scripts.Build(0xFF001000, CRATE);
	scripts.FindAll();
	scripts.Build(0xFF001000, FLOOR);
	scripts.Run(40s);
	CHECK(scripts.Told(SCRAPPED, 0xFF001000) == 1);
	CHECK(scripts.friends[0xFF001000] == FLOOR);
}

TEST("bench compare: with as many pieces known as the server keeps, one more isn't reported again every round")
{
	World world;
	for (std::uint32_t i = 0; i < BenchCompare::MAX_KNOWN; ++i) {
		Protocol::WorkshopItem item;
		item.refId = 0xFF100000 + i;
		item.op = PLACED;
		item.base = WALL;
		item.workshop = BENCH + 1;  // another settlement's
		world.compare.Reported(item, 1);
	}
	world.Build(0xFF001000);
	world.Run(60s);
	CHECK(world.told.empty());
	world.compare.Forget(0xFF100000);
	world.Run(40s);
	CHECK(world.told.size() == 1);
}

TEST("bench compare: a list that can't be read takes nothing away, and its next round finds what is new")
{
	World world;
	world.Build(0xFF001000);
	world.Placed(0xFF001000);
	world.Build(0xFF001001);
	world.readable = false;
	world.Run(40s);
	CHECK(world.told.size() == 1);
	CHECK(world.compare.Unread() > 0);
	world.readable = true;
	world.Run(40s);
	CHECK(world.friends.size() == 2);
	CHECK(world.Told(SCRAPPED, 0xFF001000) == 0);
}

TEST("bench compare: a piece the player holds is never told of until it is put down")
{
	World world;
	world.Build(0xFF001000).held = true;
	world.Build(0xFF001001);
	world.Placed(0xFF001001);
	world.pieces[0xFF001001].held = true;
	world.pieces[0xFF001001].off = true;
	world.Run(60s);
	CHECK(world.told.size() == 1);
	world.pieces[0xFF001000].held = false;
	world.pieces[0xFF001001] = { .handle = world.pieces[0xFF001001].handle };
	world.Run(40s);
	CHECK(world.told.size() == 2);
	CHECK(world.friends.size() == 2);
}

TEST("bench compare: a piece carried about, one on its way out of memory and one that can't be told now say nothing")
{
	World world;
	for (std::uint32_t id = 0xFF001000; id < 0xFF001003; ++id) {
		world.Build(id, id == 0xFF001000 ? WALL : CRATE);
		world.Placed(id);
	}
	const auto kept = world.pieces;
	for (auto& [id, piece] : world.pieces) {
		piece.held = true;  // (kBusy, whatever the reason)
	}
	world.pieces[0xFF001000].x = 700.0f;
	world.pieces[0xFF001001].listed = false;
	world.pieces[0xFF001002].base = 0;
	world.Run(60s);
	CHECK(world.told.size() == 3);
	CHECK(world.stay.empty());
	CHECK(world.audit.empty());
	world.pieces = kept;
	world.Run(40s);
	CHECK(world.told.size() == 3);
}

TEST("bench compare: a loading screen or a menu between the two looks at a piece: the first counts for nothing")
{
	World world;
	world.Build(0xFF001000, CRATE);
	world.Placed(0xFF001000);
	world.pieces[0xFF001000].deleted = true;
	while (world.seenDeleted == 0 && world.looks < 1000) {
		world.Frame();
	}
	REQUIRE(world.seenDeleted == 1);
	world.settled = false;
	const auto looks = world.looks;
	world.Run(20s);
	CHECK(world.looks == looks);  // nothing is looked at meanwhile
	world.pieces[0xFF001000].deleted = false;
	world.settled = true;
	world.Run(40s);
	CHECK(world.told.size() == 1);
}

TEST("bench compare: a scrap that finds the line full is told by a later round")
{
	World world;
	world.Build(0xFF001000);
	world.Placed(0xFF001000);
	world.pieces[0xFF001000].deleted = true;
	world.lineFull = true;
	world.Run(40s);
	CHECK(world.friends.size() == 1);
	world.lineFull = false;
	world.Run(40s);
	CHECK(world.friends.empty());
}

TEST("built walk: a piece that comes late under a used ID is offered again, but never twice while it waits in line")
{
	BuiltWalk::Walk        walk;
	const BuiltWalk::Piece piece{ .ref = 0xFF001000, .bench = BENCH, .buildable = true };
	CHECK(walk.Offer(piece));
	CHECK(!walk.OfferLate(piece));  // still in line
	struct
	{
		int  reported = 0;
		bool Report(const BuiltWalk::Piece&) { return ++reported > 0; }
	} game;
	walk.ReportSome(game);
	CHECK(!walk.Offer(piece));
	CHECK(walk.OfferLate(piece));
	CHECK(!walk.OfferLate(piece));
	walk.ReportSome(game);
	CHECK(game.reported == 2);
	walk.Forget(piece.ref);
	CHECK(walk.Offer(piece));
	auto off = piece;
	off.ref = 0xFF001001;
	off.off = true;
	CHECK(!walk.OfferLate(off));
}

TEST("bench compare: a piece that lost its link is still known by the workbench it was built at, by its own handle and base only")
{
	World world;
	world.Build(0xFF001000);
	const auto handle = world.pieces[0xFF001000].handle;
	CHECK(world.compare.BenchTold(0xFF001000, handle, WALL) == 0);  // not reported yet
	world.compare.Reported(world.ItemOf(0xFF001000, Protocol::WorkshopOp::kPlaced), handle);
	world.pieces[0xFF001000].off = true;  // unlinked, and stays so
	world.Run(60s);
	CHECK(world.compare.BenchTold(0xFF001000, handle, WALL) == BENCH);
	CHECK(world.compare.BenchTold(0xFF001000, handle + 1, WALL) == 0);  // another reference under the ID
	CHECK(world.compare.BenchTold(0xFF001000, handle, FLOOR) == 0);     // another object
	CHECK(world.compare.BenchTold(0xFF001000, 0, WALL) == 0);
	CHECK(world.compare.BenchTold(0xFF001001, handle, WALL) == 0);
	world.pieces[0xFF001000].deleted = true;
	world.Run(60s);
	CHECK(world.compare.BenchTold(0xFF001000, handle, WALL) == 0);
}

TEST("bench compare: what was told at a workbench is forgotten with its settlement, and a piece that moves there is not told again")
{
	BenchCompare::Compare compare;
	const auto            told = [&](std::uint32_t a_ref, std::uint32_t a_bench) {
        compare.Reported({ .refId = a_ref, .op = Protocol::WorkshopOp::kPlaced, .base = WALL, .workshop = a_bench }, a_ref);
	};
	told(0xFF000801, BENCH);
	told(0xFF000802, BENCH);
	told(0xFF000803, BENCH + 1);
	compare.ForgetAt(BENCH);
	CHECK(!compare.Knows(0xFF000801));
	CHECK(!compare.Knows(0xFF000802));
	CHECK(compare.Knows(0xFF000803));
	CHECK(compare.KnownPieces() == 1);
}
