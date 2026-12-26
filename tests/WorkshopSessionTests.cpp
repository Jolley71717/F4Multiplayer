// Settlement building across a session, end to end without the game: a real Server, real Protocol
// messages from two or three players, and what the server sends fed into the client's real inbox
// (game/WorkshopInbox.h) and its real rules for each report (game/WorkshopApply.h, the code the plugin
// runs). Only the engine under those rules is a stand-in (Game below): the pieces standing in its
// world, which cells and workbenches are loaded.

#include "ServerFixture.h"

#include "game/BuiltWalk.h"
#include "game/SharedWorkshop.h"
#include "game/UnlinkedPiece.h"
#include "game/WorkshopApply.h"
#include "game/WorkshopInbox.h"
#include "game/WorkshopMove.h"
#include "game/WorkshopResend.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <functional>
#include <map>
#include <set>

using namespace TestServer;

namespace
{
	using Packets = std::vector<std::vector<std::uint8_t>>;
	using Key = std::pair<std::uint32_t, std::uint32_t>;
	using Clock = std::chrono::steady_clock;

	constexpr std::uint32_t COMMONWEALTH = 0x0000003C;
	constexpr std::uint32_t WALL = 0x0001F2A1;
	constexpr std::uint32_t BENCH = 0x000250FE;
	constexpr std::uint32_t TURRET = 0x000B6E85;  // a machine-gun turret: an actor
	constexpr std::uint32_t CRATE = 0x0010C3C3;   // a workshop container
	constexpr std::uint32_t FRAME = 0x0010A0F2;   // a power armor frame's furniture

	// Sync, Received and JoinAs are the fixture's (ServerFixture.h).

	Protocol::WorkshopItem Wall(std::uint32_t a_ref, float a_x, float a_y = 1000.0f)
	{
		Protocol::WorkshopItem item;
		item.refId = a_ref;
		item.base = WALL;
		item.workshop = BENCH;
		item.position[0] = a_x;
		item.position[1] = a_y;
		item.rotation[2] = 1.5f;
		return item;
	}

	Protocol::WorkshopItem Scrapped(Protocol::WorkshopItem a_item)
	{
		a_item.op = Protocol::WorkshopOp::kScrapped;
		return a_item;
	}

	std::vector<std::uint8_t> Report(const Protocol::WorkshopItem& a_item)
	{
		return Protocol::Encode(a_item, MT::kReportWorkshopItem);
	}

	// A friend's game, as far as building goes: the engine under WorkshopApply (the World it asks).
	// What to do with each report is WorkshopApply's; this only keeps what stands in the world.
	struct Game
	{
		struct Piece
		{
			std::uint32_t                          base;
			WorkshopMove::Transform                at;
			std::pair<std::int32_t, std::int32_t> cell;  // the cell it was made in: the engine keeps it there
			int                                    held = 0;  // items in its inventory
			bool                                   kept = false;  // a copy some session kept: it has the keyword Keep gives (WorkshopSync::Blocked)
			std::uint32_t                          bench = 0;     // the workbench the report it was kept for named (CraftingWorkshop)
		};

		using Copy = int;  // a piece's ID in `world`: the stand-in's handle

		static constexpr float ADOPT_RADIUS = 4.0f;  // a copy the save left counts if it stands this close
		static constexpr float REACH = 12000.0f;     // how far from its workbench a piece may stand
		static constexpr float BENCH_X = 0.0f, BENCH_Y = 1000.0f;

		std::map<int, Piece>                               world;   // what stands in the world, by an ID of the stand-in's own
		std::map<Key, int>                                 copies;  // the copies this run knows, as handles
		WorkshopApply::Twins<Key>                          twins;   // reports another friend's copy stands for
		std::set<WorkshopCells::Where>                     loaded;
		std::set<std::uint32_t>                            benches{ BENCH };  // workbenches in memory here (WorkshopSync::WhereOf)
		std::map<std::uint32_t, WorkshopApply::Kind>       kinds{ { TURRET, WorkshopApply::Kind::kActor }, { CRATE, WorkshopApply::Kind::kContainer } };
		int                                                inventory = 0;  // the player's items
		std::set<std::uint32_t>                            stocked;  // container bases that come with things in them
		WorkshopInbox::Inbox<Key, Protocol::WorkshopItem> inbox;
		WorkshopApply::Counts                              counts;
		int                                                nextId = 1;
		Clock::time_point                                  now{};
		std::function<Clock::duration()>                   placeCost = [] { return std::chrono::microseconds(10); };
		std::size_t                                        mostInAFrame = 0;
		int                                                frames = 0;
		int                                                applied = 0;  // reports handed to WorkshopApply, waiting ones tried again included

		static WorkshopCells::Where Cell(const Protocol::WorkshopItem& a_item) { return WorkshopCells::Exterior(COMMONWEALTH, a_item.position[0], a_item.position[1]); }

		// ---- the World WorkshopApply asks ----

		std::vector<PieceRefusals::Why> refusals;  // why no copy was made, in order (the log's lines)
		void                 Refused(const Protocol::WorkshopItem&, PieceRefusals::Why a_why) { refusals.push_back(a_why); }
		bool                 Loaded(const Protocol::WorkshopItem& a_item) const { return benches.contains(a_item.workshop) && loaded.contains(Cell(a_item)); }
		WorkshopCells::Where WhereOf(const Protocol::WorkshopItem& a_item) const { return benches.contains(a_item.workshop) ? Cell(a_item) : WorkshopCells::Where{}; }
		WorkshopCells::Where WhereScrapped(const Protocol::WorkshopItem& a_item) const { return WhereOf(a_item); }
		bool                 InReach(const Protocol::WorkshopItem& a_item) const { return std::hypot(a_item.position[0] - BENCH_X, a_item.position[1] - BENCH_Y) <= REACH; }
		std::set<int>        blocked;  // carrying the keyword WorkshopSync gives its copies (saved with them)
		void                 Keep(Copy a_copy, const Protocol::WorkshopItem& a_item)
		{
			world[a_copy].kept = true;
			world[a_copy].bench = a_item.workshop;
			blocked.insert(a_copy);
		}
		bool                 MadeByUs(Copy a_copy) const { return blocked.contains(a_copy); }
		bool                 CarriesKeyword(Copy a_copy) const { return blocked.contains(a_copy) || (world.contains(a_copy) && world.at(a_copy).kept); }
		WorkshopApply::Placeable CanPlace(const Protocol::WorkshopItem& a_item) const
		{
			if (!WorkshopApply::Shared(true, a_item.base == FRAME)) {
				return WorkshopApply::Placeable::kFrame;  // WorkshopSync::CanPlace
			}
			return stocked.contains(a_item.base) ? WorkshopApply::Placeable::kStocked : WorkshopApply::Placeable::kYes;
		}

		// Pieces of the world itself (the settlement's own beds and crops), by their reference ID in every game.
		std::map<std::uint32_t, int> own;
		std::set<std::uint32_t>      unmovable;  // ones no friend may move here (not that workbench's, say)
		// WorkshopSync's scrap waits while the piece's cell isn't attached (scrapDeferred); off, the stand-in scraps at once.
		bool scrapNeedsCell = false;

		// What our reference is to the workbench and to the engine; one not named here is linked, as a bed or a crop is.
		std::map<std::uint32_t, UnlinkedPiece::Facts> facts;
		std::set<std::uint32_t>                       scripted;
		std::set<std::uint32_t>                       held;  // in our player's hands in workshop mode
		UnlinkedPiece::HeldScraps                     heldScraps;
		std::uint32_t                                 host = 0;  // whose reports are the host's game's

		UnlinkedPiece::Judgement Judged(std::uint32_t a_ref) const
		{
			const auto it = facts.find(a_ref);
			return it != facts.end() ? UnlinkedPiece::Judge(it->second) : UnlinkedPiece::Judgement{ UnlinkedPiece::Take::kLinked };
		}

		// A loose piece the settlement came with, as a patio chair is.
		void OwnLoose(std::uint32_t a_ref, float a_x)
		{
			Own(a_ref, a_x);
			facts[a_ref] = { .link = UnlinkedPiece::Link::kNone, .sameBase = true, .piece = true, .sameSpace = true, .canScrap = true, .area = RemoteEdits::Verdict::kApply };
		}

		bool ScrapWorldRef(const Protocol::WorkshopItem& a_item)
		{
			if (held.contains(a_item.refId)) {
				heldScraps.Note(a_item.refId);
				return false;
			}
			if (const auto it = facts.find(a_item.refId); it != facts.end()) {
				switch (SharedWorkshop::OnWorldScrapped(host != 0 && a_item.playerId == host, it->second.link, it->second.canScrap, false, scripted.contains(a_item.refId))) {
				case SharedWorkshop::WorldScrapped::kSwitchOff:
				case SharedWorkshop::WorldScrapped::kTakeOut:
					break;
				default:
					return true;  // left standing
				}
			}
			if (const auto it = own.find(a_item.refId); it != own.end()) {
				const auto& at = world.at(it->second).at.position;
				if (scrapNeedsCell && !loaded.contains(WorkshopCells::Exterior(COMMONWEALTH, at[0], at[1]))) {
					return false;
				}
				world.erase(it->second);
				own.erase(it);
			}
			return true;
		}

		bool OwnLoaded(const Protocol::WorkshopItem& a_item) const
		{
			const auto it = own.find(a_item.refId);
			return it != own.end() && loaded.contains(WorkshopCells::Exterior(COMMONWEALTH, world.at(it->second).at.position[0], world.at(it->second).at.position[1]));
		}

		std::optional<Copy> OwnPiece(const Protocol::WorkshopItem& a_item) const
		{
			const auto it = own.find(a_item.refId);
			const bool buildable = it != own.end() && WorkshopApply::Shared(true, world.at(it->second).base == FRAME);  // WorkshopSync::Buildable
			const auto take = Judged(a_item.refId).take;
			const bool may = take == UnlinkedPiece::Take::kLinked || take == UnlinkedPiece::Take::kTakeIn;
			return buildable && may && !unmovable.contains(a_item.refId) ? std::optional<Copy>{ it->second } : std::nullopt;
		}

		bool OwnWaits(const Protocol::WorkshopItem& a_item) const { return Judged(a_item.refId).take == UnlinkedPiece::Take::kWait; }

		bool LinkOwn(Copy, const Protocol::WorkshopItem& a_item)
		{
			const auto it = facts.find(a_item.refId);
			if (it == facts.end() || it->second.link != UnlinkedPiece::Link::kNone) {
				return false;
			}
			it->second.link = UnlinkedPiece::Link::kThisBench;
			return true;
		}

		// A piece the settlement came with, at the spot.
		void Own(std::uint32_t a_ref, float a_x, float a_y = 1000.0f, std::uint32_t a_base = WALL)
		{
			world[nextId] = { a_base, { { a_x, a_y, 0.0f }, { 0.0f, 0.0f, 1.5f }, 1.0f }, { WorkshopCells::Grid(a_x), WorkshopCells::Grid(a_y) } };
			own[a_ref] = nextId++;
		}

		// Copies whose handle went with their cell, which the look every frame makes doesn't look for under their ID yet (WorkshopSync's
		// Live: a second after its last miss): StandingOf finds nothing of them, Refind does.
		std::set<int> unseen;

		std::optional<WorkshopApply::Standing> StandingOf(Copy a_copy) const
		{
			return unseen.contains(a_copy) ? std::nullopt : Refind(a_copy);
		}

		std::optional<WorkshopApply::Standing> Refind(Copy a_copy) const
		{
			const auto it = world.find(a_copy);
			if (it == world.end()) {
				return std::nullopt;
			}
			return WorkshopApply::Standing{ it->second.base, it->second.at, it->second.cell };
		}

		void MoveTo(Copy a_copy, const Protocol::WorkshopItem& a_item) { world[a_copy].at = WorkshopMove::Of(a_item); }

		// WorkshopSync::MoveAcross: moved, and handed over to the cell its new spot is in (the engine's MoveRefToNewSpace).
		void MoveAcross(Copy a_copy, const Protocol::WorkshopItem& a_item)
		{
			MoveTo(a_copy, a_item);
			world[a_copy].cell = { WorkshopCells::Grid(a_item.position[0]), WorkshopCells::Grid(a_item.position[1]) };
		}

		// WorkshopSync::Delete: what the player kept in it comes to them first, if WorkshopApply says so.
		void Discard(Copy a_copy)
		{
			const auto it = world.find(a_copy);
			if (it == world.end()) {
				return;
			}
			if (WorkshopApply::Rescues(KindOf(it->second.base), it->second.held > 0, CarriesKeyword(a_copy))) {
				inventory += it->second.held;
			}
			world.erase(it);
		}

		// WorkshopSync's DiscardInto: what the player kept in it goes into the copy kept of the same piece, while that stands
		// (HeirOf); else to them, as Discard. A heir that is no copy kept (one going too) is counted: WorkshopSync's delete of
		// a_copy may wait in the graveyard past that one's, and what a_copy held then goes to the pockets after all.
		std::uint32_t handedOn = 0;
		std::uint32_t heirsGoing = 0;
		void          DiscardInto(Copy a_copy, Copy a_heir)
		{
			heirsGoing += std::ranges::none_of(copies, [&](const auto& a_kept) { return a_kept.second == a_heir; }) ? 1 : 0;
			const auto it = world.find(a_copy);
			const auto heir = world.find(a_heir);
			if (it == world.end() || heir == world.end() || a_heir == a_copy) {
				Discard(a_copy);
				return;
			}
			if (WorkshopApply::Rescues(KindOf(it->second.base), it->second.held > 0, CarriesKeyword(a_copy))) {
				heir->second.held += it->second.held;
				handedOn += it->second.held;
			}
			world.erase(it);
		}

		WorkshopApply::Kind KindOf(std::uint32_t a_base) const
		{
			const auto it = kinds.find(a_base);
			return it != kinds.end() ? it->second : WorkshopApply::Kind::kOther;
		}

		// Pieces this game's player built (linked to our workbench): never a copy to take over (WorkshopSync::IsWorkshopObject).
		std::set<int> built;

		// The same object at the spot, in a loaded cell: the game looks only through the attached cells (WorkshopSync::AtSpot).
		bool SameAtSpot(const Piece& a_piece, const Protocol::WorkshopItem& a_item) const
		{
			return a_piece.base == a_item.base && std::hypot(a_piece.at.position[0] - a_item.position[0], a_piece.at.position[1] - a_item.position[1]) <= ADOPT_RADIUS &&
			       loaded.contains({ COMMONWEALTH, a_piece.cell.first, a_piece.cell.second });
		}

		// A piece of the same object at the spot that no copy of this run is, nor one we built (and, a_kept, one some session kept).
		std::optional<Copy> Untracked(const Protocol::WorkshopItem& a_item, bool a_kept) const
		{
			for (const auto& [id, piece] : world) {
				const bool tracked = std::ranges::any_of(copies, [&](const auto& a_copy) { return a_copy.second == id; });
				if (!tracked && !built.contains(id) && (!a_kept || piece.kept) && SameAtSpot(piece, a_item)) {
					return id;
				}
			}
			return std::nullopt;
		}

		std::optional<Copy> FindExisting(const Protocol::WorkshopItem& a_item) const { return Untracked(a_item, false); }
		std::optional<Copy> LeftoverAt(const Protocol::WorkshopItem& a_item) const { return Untracked(a_item, true); }

		bool OursAt(const Protocol::WorkshopItem& a_item) const
		{
			return std::ranges::any_of(built, [&](int a_id) { return world.contains(a_id) && SameAtSpot(world.at(a_id), a_item); });
		}

		// As WorkshopSync's: any copy of the object near the spot, whoever's and however it's turned (TwinOf asks the rest).
		bool CopyAt(const Protocol::WorkshopItem& a_item) const
		{
			return std::ranges::any_of(copies, [&](const auto& a_copy) { return world.contains(a_copy.second) && SameAtSpot(world.at(a_copy.second), a_item); });
		}

		// A piece our player built, at the spot.
		int Build(float a_x, float a_y = 1000.0f)
		{
			world[nextId] = { WALL, { { a_x, a_y, 0.0f }, { 0.0f, 0.0f, 1.5f }, 1.0f }, { WorkshopCells::Grid(a_x), WorkshopCells::Grid(a_y) } };
			built.insert(nextId);
			return nextId++;
		}

		std::optional<Copy> Create(const Protocol::WorkshopItem& a_item)
		{
			const auto to = WorkshopMove::Of(a_item);
			world[nextId] = { a_item.base, to, { WorkshopCells::Grid(to.position[0]), WorkshopCells::Grid(to.position[1]) } };
			// A turret or a robot gets its gear from its record as it loads, and a container whose base comes stocked its things.
			world[nextId].held = KindOf(a_item.base) == WorkshopApply::Kind::kActor ? 3 : stocked.contains(a_item.base) ? 5 : 0;
			return nextId++;
		}

		void Empty(Copy a_copy) { world[a_copy].held = 0; }

		// ---- what WorkshopSync and Session do around it ----

		// Session.cpp: each kWorkshopItem and each item of a kWorkshopItems goes to WorkshopSync::Apply.
		void Receive(const Packets& a_packets)
		{
			for (const auto& packet : a_packets) {
				if (packet.empty()) {
					continue;
				}
				if (Protocol::PeekType(packet) == MT::kWorkshopItem) {
					const auto item = Protocol::DecodeWorkshopItem(packet);
					REQUIRE(item);
					inbox.Arrive({ item->playerId, item->refId }, *item);
				} else if (Protocol::PeekType(packet) == MT::kWorkshopItems) {
					const auto items = Protocol::DecodeWorkshopItems(packet);
					REQUIRE(items);
					for (const auto& item : *items) {
						inbox.Arrive({ item.playerId, item.refId }, item);
					}
				}
			}
		}

		// WorkshopSync::Frame: what came in is placed, a few a frame. The time each takes is placeCost's.
		void Frame()
		{
			++frames;
			for (const auto ref : heldScraps.PutDown([this](std::uint32_t a_ref) { return held.contains(a_ref); })) {
				inbox.Retry(inbox.Pending().For(ref));
			}
			const auto done = inbox.Drain(WorkshopInbox::APPLY_PER_FRAME, WorkshopInbox::APPLY_TIME_PER_FRAME, [this] { return now; },
				[this](const Key& a_key, const Protocol::WorkshopItem& a_item) {
					now += placeCost();
					++applied;
					WorkshopApply::Apply(*this, copies, twins, inbox, counts, a_key, a_item);
				});
			mostInAFrame = (std::max)(mostInAFrame, done);
		}

		void RunUntilIdle(int a_maxFrames = 1000)
		{
			for (int i = 0; i < a_maxFrames && inbox.Queued() > 0; ++i) {
				Frame();
			}
		}

		// A cell attaches (WorkshopSync::Frame): what waits in it, or next to it, gets in line again, and
		// what waits nowhere whose workbench has come.
		void Attach(const WorkshopCells::Where& a_cell)
		{
			loaded.insert(a_cell);
			inbox.Retry(inbox.Pending().Near(a_cell));
			inbox.Retry(WorkshopApply::FoundSomewhere(*this, inbox));
		}

		// Leaving the session (WorkshopSync::Reset).
		void Leave() { WorkshopApply::RemoveAll(*this, copies, twins, inbox); }

		// A save is loaded (WorkshopSync::OnGameLoaded): the world is the save's again, and the handles of
		// this run's copies mean nothing; what waits in line or for its cell is kept.
		void Load(const std::map<int, Piece>& a_save)
		{
			world = a_save;
			copies.clear();
			twins.clear();
		}

		std::size_t At(float a_x, float a_y = 1000.0f) const
		{
			return static_cast<std::size_t>(std::ranges::count_if(world, [&](const auto& a_piece) {
				return std::hypot(a_piece.second.at.position[0] - a_x, a_piece.second.at.position[1] - a_y) <= ADOPT_RADIUS;
			}));
		}

		bool AnySpotDoubled() const
		{
			return std::ranges::any_of(world, [&](const auto& a_piece) { return At(a_piece.second.at.position[0], a_piece.second.at.position[1]) > 1; });
		}
	};

	Game GameAt(float a_x, float a_y = 1000.0f)
	{
		Game game;
		game.loaded.insert(WorkshopCells::Exterior(COMMONWEALTH, a_x, a_y));
		return game;
	}

	// What a player's save holds that they built before the session, and their game's walk over it (WorkshopSync::Frame
	// and its BuiltEngine): each piece goes to the server as if just placed, if the game shares it by the rules it was
	// welcomed with.
	struct BuiltBefore
	{
		Fixture&                       f;
		PeerId                         peer;
		std::map<std::uint32_t, float> pieces;  // reference ID -> where it stands
		BuiltWalk::Walk                walk;

		bool Report(const BuiltWalk::Piece& a_piece)
		{
			f.fake->Deliver(peer, Protocol::Encode(Wall(a_piece.ref, pieces.at(a_piece.ref)), MT::kReportWorkshopItem));
			return true;
		}

		// Its cells attach.
		void Frame(bool a_host, const Protocol::SessionRules& a_rules)
		{
			if (!BuiltWalk::Shares(a_host, a_rules)) {
				return;
			}
			for (const auto& [ref, x] : pieces) {
				walk.Offer({ .ref = ref, .bench = BENCH, .buildable = true });
			}
			walk.ReportSome(*this);
		}
	};
}

TEST("workshop session: a friend who loads a save gets the others' building back once, nothing doubled and nothing of their own")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));

	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(1, Report(Wall(0xFF000002, 200.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	REQUIRE(bob.world.size() == 2);
	const auto save = bob.world;  // Bob saves, standing in the settlement

	// Alice keeps building; Bob sees it live.
	f.fake->Deliver(1, Report(Wall(0xFF000003, 300.0f)));
	f.fake->Deliver(2, Report(Wall(0xFF00B0B1, 400.0f)));  // Bob builds something of his own
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(300.0f) == 1);

	// Bob loads his save and asks for the session's changes, as Session::OnGameLoaded does.
	bob.Load(save);
	f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ 0, 0 }));
	const auto answer = Received(f, 2);
	bob.Receive(answer);
	bob.RunUntilIdle();

	// Alice's three pieces, each once: the two the save held taken over, the third made again.
	CHECK(bob.At(100.0f) == 1);
	CHECK(bob.At(200.0f) == 1);
	CHECK(bob.At(300.0f) == 1);
	CHECK(bob.copies.size() == 3);
	// Each copy, taken over or made again, is kept as the copy of a piece of that workbench (a crafting station's reads it).
	for (const auto& [key, copy] : bob.copies) {
		CHECK(bob.world.at(copy).bench == BENCH);
	}
	CHECK(!bob.AnySpotDoubled());
	CHECK(bob.counts.moved == 0);  // sent again unchanged: nothing is moved (each move marks the copy changed in his save)
	// His own piece is his game's own, not sent back to him as a copy.
	for (const auto& packet : answer) {
		if (Protocol::PeekType(packet) == MT::kWorkshopItems) {
			const auto items = Protocol::DecodeWorkshopItems(packet);  // named: the loop's range must outlive the loop
			for (const auto& item : *items) {
				CHECK(item.playerId == alice);
			}
		}
	}
	CHECK(bob.At(400.0f) == 0);
}

TEST("workshop session: a crate reported twice (found on the workbench's list, then by the workshop's own event) is one crate for a friend, and what they put in it stays")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));
	auto crate = Wall(0xFF000001, 100.0f);
	crate.base = CRATE;
	f.fake->Deliver(1, Report(crate));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	REQUIRE(bob.copies.size() == 1);
	const auto copy = bob.copies.begin()->second;
	bob.world.at(copy).held = 3;

	f.fake->Deliver(1, Report(crate));
	const auto again = Received(f, 2);
	for (const auto& packet : again) {
		CHECK((packet.empty() || packet[0] != Type(MT::kContainerChanged)));  // nothing is emptied
	}
	bob.Receive(again);
	bob.RunUntilIdle();
	REQUIRE(bob.copies.size() == 1);
	CHECK(bob.copies.begin()->second == copy);
	CHECK(bob.world.size() == 1);
	CHECK(bob.world.at(copy).held == 3);
	CHECK(bob.inventory == 0);
}

TEST("workshop session: our own piece where a friend's identical one stands (saves that share a past) stays ours, and no copy is put over it")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));
	// Both saves come from one: the wall built before they parted stands in both, linked to each one's workbench (and a
	// settler's job may hang on it). A piece with no link and no copy keyword is the player's too (a mod's, a console's): never taken over.
	const auto mine = bob.Build(100.0f);
	bob.world[bob.nextId++] = { WALL, { { 200.0f, 1000.0f, 0.0f }, { 0.0f, 0.0f, 1.5f }, 1.0f }, { 0, 0 } };

	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));  // Alice's game tells of what she built before the session
	f.fake->Deliver(1, Report(Wall(0xFF000002, 200.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.counts.oursThere == 1);
	CHECK(std::ranges::count(bob.refusals, PieceRefusals::Why::kOurs) == 1);
	CHECK(bob.counts.adopted == 0);  // the unlinked piece at 200 carries no copy keyword: it is the player's, never taken over
	CHECK(bob.At(100.0f) == 1);  // not doubled
	CHECK(bob.copies.size() == 1);
	CHECK(std::ranges::none_of(bob.copies, [&](const auto& a_copy) { return a_copy.second == mine; }));

	// Alice scraps hers: it was never ours to remove. Bob leaves: his own piece stays in his world.
	f.fake->Deliver(1, Report(Scrapped(Wall(0xFF000001, 100.0f))));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.world.contains(mine));
	bob.Leave();
	CHECK(bob.world.contains(mine));
	CHECK(bob.At(200.0f) == 1);  // the copy beside the unlinked piece went with the session; the piece itself stays
}

TEST("workshop session: a friend's piece sent while you are towns away from its settlement waits for its cell, then takes over the save's copy there, and none goes over yours")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	Game bob;  // in the settlement's worldspace, its workbench in memory (a persistent reference), but its cells not loaded
	bob.Load({ { 900, { WALL, WorkshopMove::Of(Wall(0, 100.0f)), { 0, 0 }, 0, true } } });  // the copy his save holds
	const auto mine = bob.Build(200.0f);                                                     // and a wall of his own, from a past they share
	bob.Receive(Received(f, 2));

	// He loaded that save away from the settlement: the session's building comes again.
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(1, Report(Wall(0xFF000002, 200.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.counts.placed == 0);
	CHECK(bob.inbox.Pending().Size() == 2);

	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 100.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.counts.placed == 0);
	CHECK(bob.counts.adopted == 1);
	CHECK(bob.counts.oursThere == 1);
	CHECK(bob.world.contains(900));
	CHECK(bob.world.at(900).bench == BENCH);  // taken over as the copy of Alice's piece: a station reads that workbench
	CHECK(bob.world.contains(mine));
	CHECK(bob.world.at(mine).bench == 0);  // his own is no copy
	CHECK(bob.At(100.0f) == 1);
	CHECK(bob.At(200.0f) == 1);
	CHECK(bob.inbox.Pending().Empty());
}

TEST("workshop session: a save holding a friend's piece twice at one spot, or a copy over a piece of ours, keeps only one there once the session's building comes")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));
	// An older version made copies from afar, over what stood at the spot unseen: the save's own copy, and a piece of ours.
	const auto kept = [](float a_x) { return Game::Piece{ WALL, WorkshopMove::Of(Wall(0, a_x)), { 0, 0 }, 0, true }; };
	bob.Load({ { 900, kept(100.0f) }, { 901, kept(100.0f) }, { 902, kept(300.0f) } });
	const auto mine = bob.Build(300.0f);
	bob.world[904] = { WALL, WorkshopMove::Of(Wall(0, 100.0f)), { 0, 0 } };  // the same object at the spot, but no copy any session kept: not ours to take away

	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(1, Report(Wall(0xFF000002, 300.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.counts.adopted == 1);
	CHECK(bob.counts.oursThere == 1);
	CHECK(bob.counts.leftovers == 2);
	CHECK(bob.counts.placed == 0);
	CHECK(bob.world.contains(900));
	CHECK(!bob.world.contains(901));
	CHECK(!bob.world.contains(902));
	CHECK(bob.world.contains(mine));
	CHECK(bob.world.contains(904));
	CHECK(bob.At(300.0f) == 1);
	CHECK(bob.copies.size() == 1);

	// Sent again (another load): nothing more goes.
	const auto save = bob.world;
	bob.Load(save);
	f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ 0, 0 }));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.counts.leftovers == 2);
	CHECK(bob.world.contains(900));
	CHECK(bob.world.contains(904));
	CHECK(bob.world.contains(mine));
}

// (The host's and, with bShareGuestBuilds, a guest's report of what each built before the session.)
TEST("workshop session: two friends whose saves share a past both report the same wall, and a third player gets one copy of it")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Received(f, 1);
	Received(f, 2);
	auto carol = GameAt(100.0f);
	carol.Receive(Received(f, 3));
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));  // the wall built before their saves parted, in each one's own world
	f.fake->Deliver(2, Report(Wall(0xFF000007, 100.0f)));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.counts.placed == 1);
	CHECK(carol.counts.twinned == 1);
	CHECK(std::ranges::count(carol.refusals, PieceRefusals::Why::kTwin) == 1);
	CHECK(carol.At(100.0f) == 1);  // not doubled
}

TEST("workshop session: the same wall from two friends while the third is towns away waits for its cell, then takes over the save's copy once and makes none beside it")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Received(f, 1);
	Received(f, 2);
	Game carol;  // in the settlement's worldspace, but its cells not loaded
	carol.Load({ { 900, { WALL, WorkshopMove::Of(Wall(0, 100.0f)), { 0, 0 }, 0, true } } });  // the copy her save holds
	carol.Receive(Received(f, 3));
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(2, Report(Wall(0xFF000007, 100.0f)));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.counts.twinned == 0);
	CHECK(carol.inbox.Pending().Size() == 2);

	carol.Attach(WorkshopCells::Exterior(COMMONWEALTH, 100.0f, 1000.0f));
	carol.RunUntilIdle();
	CHECK(carol.counts.adopted == 1);
	CHECK(carol.counts.twinned == 1);
	CHECK(carol.counts.placed == 0);
	CHECK(carol.counts.leftovers == 0);
	CHECK(carol.world.contains(900));
	CHECK(carol.At(100.0f) == 1);
	CHECK(carol.twins.size() == 1);
}

TEST("workshop session: two of one object a friend builds at one spot, crossed or turned about a shared end, both reach the others")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));
	auto crossed = Wall(0xFF000002, 100.0f);
	crossed.rotation[2] = 1.5f + 1.5708f;  // a quarter turn from the first
	auto reversed = Wall(0xFF000003, 100.0f);
	reversed.rotation[2] = 1.5f + 3.1416f;
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(1, Report(crossed));
	f.fake->Deliver(1, Report(reversed));
	f.fake->Deliver(1, Report(Wall(0xFF000004, 100.0f)));  // even one laid just over the first: hers too
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.counts.twinned == 0);
	CHECK(bob.counts.placed == 4);
	CHECK(bob.At(100.0f) == 4);
}

TEST("workshop session: two friends' pieces of one object at one spot, turned apart, are two pieces and both reach a third player")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Received(f, 1);
	Received(f, 2);
	auto carol = GameAt(100.0f);
	carol.Receive(Received(f, 3));
	auto turned = Wall(0xFF000007, 100.0f);
	turned.rotation[2] = 0.0f;
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(2, Report(turned));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.counts.twinned == 0);
	CHECK(carol.At(100.0f) == 2);
}

TEST("workshop session: of a wall two friends' saves share, the one whose copy a third player holds scraps or moves it, and the other's still stands there")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Received(f, 1);
	Received(f, 2);
	auto carol = GameAt(100.0f);
	carol.Receive(Received(f, 3));
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(1, Report(Wall(0xFF000002, 300.0f)));
	f.fake->Deliver(2, Report(Wall(0xFF000007, 100.0f)));
	f.fake->Deliver(2, Report(Wall(0xFF000008, 300.0f)));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.counts.twinned == 2);
	CHECK(carol.twins.size() == 2);

	// Alice scraps the one and moves the other: Bob's walls still stand in his game, so in Carol's.
	f.fake->Deliver(1, Report(Scrapped(Wall(0xFF000001, 100.0f))));
	f.fake->Deliver(1, Report(Wall(0xFF000002, 500.0f)));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.counts.untwinned == 2);
	CHECK(carol.twins.empty());
	CHECK(carol.At(100.0f) == 1);
	CHECK(carol.At(300.0f) == 1);
	CHECK(carol.At(500.0f) == 1);
	CHECK(carol.copies.contains(Key{ bob, 0xFF000007 }));

	// And Bob's scrap of his takes it away.
	f.fake->Deliver(2, Report(Scrapped(Wall(0xFF000007, 100.0f))));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.At(100.0f) == 0);
}

TEST("workshop session: the friend whose report of a shared wall made no copy scraps theirs, and the wall goes when the other scraps it too")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Received(f, 1);
	Received(f, 2);
	auto carol = GameAt(100.0f);
	carol.Receive(Received(f, 3));
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(2, Report(Wall(0xFF000007, 100.0f)));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	f.fake->Deliver(2, Report(Scrapped(Wall(0xFF000007, 100.0f))));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.twins.empty());
	CHECK(carol.At(100.0f) == 1);  // Alice's still stands in her game

	f.fake->Deliver(1, Report(Scrapped(Wall(0xFF000001, 100.0f))));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.counts.untwinned == 0);
	CHECK(carol.At(100.0f) == 0);
}

TEST("workshop session: a shared wall's copy-holder scraps it while the third player's settlement is unloaded, and the other friend's is placed when it loads")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Received(f, 1);
	Received(f, 2);
	auto carol = GameAt(100.0f);
	carol.Receive(Received(f, 3));
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(2, Report(Wall(0xFF000007, 100.0f)));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();

	const auto cell = Game::Cell(Wall(0, 100.0f));
	carol.loaded.erase(cell);
	f.fake->Deliver(1, Report(Scrapped(Wall(0xFF000001, 100.0f))));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.At(100.0f) == 0);
	carol.Attach(cell);
	carol.RunUntilIdle();
	CHECK(carol.At(100.0f) == 1);
	CHECK(carol.copies.contains(Key{ bob, 0xFF000007 }));
}

TEST("workshop session: with the host's bShareGuestBuilds off, a guest's earlier settlement stays out of the host's game, the host's reaches the guest, and live building goes both ways")
{
	Fixture    f;  // the rule as an ini without the key hosts: off
	const auto hostWelcome = f.Join(1, Fixture::MakeHello("Alice"));  // the host's own game is welcomed too
	const auto guestWelcome = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(hostWelcome);
	REQUIRE(guestWelcome);
	CHECK(!guestWelcome->rules.shareGuestBuilds);
	auto alice = GameAt(100.0f);
	auto bob = GameAt(100.0f);
	alice.Receive(Received(f, 1));
	bob.Receive(Received(f, 2));

	BuiltBefore aliceSave{ f, 1, { { 0xFF000001, 100.0f } } };
	BuiltBefore bobSave{ f, 2, { { 0xFF00B0B1, 300.0f } } };  // his solo game's wall, where Alice may have built her own
	aliceSave.Frame(true, hostWelcome->rules);
	bobSave.Frame(false, guestWelcome->rules);
	alice.Receive(Received(f, 1));
	alice.RunUntilIdle();
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(aliceSave.walk.Reported() == 1);
	CHECK(bobSave.walk.Reported() == 0);
	CHECK(alice.At(300.0f) == 0);
	CHECK(bob.At(100.0f) == 1);

	// Building done in the session is shared whatever the rule.
	f.fake->Deliver(2, Report(Wall(0xFF00B0B2, 400.0f)));
	f.fake->Deliver(1, Report(Wall(0xFF000002, 500.0f)));
	alice.Receive(Received(f, 1));
	alice.RunUntilIdle();
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(alice.At(400.0f) == 1);
	CHECK(bob.At(500.0f) == 1);
}

TEST("workshop session: with the host's bShareGuestBuilds on, a guest's earlier settlement reaches the host's game, and the host's still reaches the guest")
{
	Server::Options options;
	options.rules.shareGuestBuilds = true;
	Fixture    f{ options };
	const auto hostWelcome = f.Join(1, Fixture::MakeHello("Alice"));
	const auto guestWelcome = f.Join(2, Fixture::MakeHello("Bob"));
	REQUIRE(hostWelcome);
	REQUIRE(guestWelcome);
	CHECK(guestWelcome->rules.shareGuestBuilds);
	auto alice = GameAt(100.0f);
	auto bob = GameAt(100.0f);
	alice.Receive(Received(f, 1));
	bob.Receive(Received(f, 2));

	BuiltBefore aliceSave{ f, 1, { { 0xFF000001, 100.0f } } };
	BuiltBefore bobSave{ f, 2, { { 0xFF00B0B1, 300.0f } } };
	aliceSave.Frame(true, hostWelcome->rules);
	bobSave.Frame(false, guestWelcome->rules);
	alice.Receive(Received(f, 1));
	alice.RunUntilIdle();
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bobSave.walk.Reported() == 1);
	CHECK(alice.At(300.0f) == 1);
	CHECK(bob.At(100.0f) == 1);
}

TEST("workshop session: the host lets friends' earlier building in and keeps it out again as the session runs: it comes at once, once, and what came stays")
{
	constexpr std::uint64_t HOST_ID = 0x0000'A11C'E000'0001;
	Server::Options         options;
	options.hostIdentity = HOST_ID;
	Fixture f{ options };
	f.fake->SetLocal(1);
	JoinAs(f, 1, "Alice", HOST_ID);
	JoinAs(f, 2, "Bob");
	auto alice = GameAt(100.0f);
	alice.Receive(Received(f, 1));
	BuiltBefore bobSave{ f, 2, { { 0xFF00B0B1, 300.0f } } };
	Received(f, 2);
	// The host's menu, then what a_peer's game plays by from there.
	const auto let = [&](bool a_on, PeerId a_peer) {
		Protocol::HostCommand command{ .action = Protocol::HostAction::kSetRules };
		command.rules.rules.shareGuestBuilds = a_on;
		f.fake->Deliver(1, Protocol::Encode(command));
		Sync(f, 1);
		const auto told = Decoded(Received(f, a_peer), MT::kSessionRules, [](auto a_data) { return Protocol::DecodeSessionRules(a_data); });
		return told.empty() ? Protocol::SessionRules{} : told.back().rules;
	};
	const auto aliceSees = [&] {
		alice.Receive(Received(f, 1));
		alice.RunUntilIdle();
	};

	bobSave.Frame(false, {});
	aliceSees();
	CHECK(alice.At(300.0f) == 0);

	const auto on = let(true, 2);
	CHECK(on.shareGuestBuilds);
	bobSave.Frame(false, on);
	aliceSees();
	CHECK(alice.At(300.0f) == 1);

	// Off again: his piece stays, and he can still move or scrap it as any built in the session.
	const auto off = let(false, 2);
	CHECK(!off.shareGuestBuilds);
	bobSave.pieces[0xFF00B0B2] = 400.0f;  // another settlement of his, reached now
	bobSave.Frame(false, off);
	aliceSees();
	CHECK(alice.At(300.0f) == 1);
	CHECK(alice.At(400.0f) == 0);

	// One who joins now gets the piece that came in, and their own earlier building stays out.
	const auto carolWelcome = f.Join(3, Fixture::MakeHello("Carol"));
	REQUIRE(carolWelcome);
	auto carol = GameAt(100.0f);
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.At(300.0f) == 1);
	CHECK(carol.At(400.0f) == 0);
	BuiltBefore carolSave{ f, 3, { { 0xFF00CA01, 500.0f } } };
	carolSave.Frame(false, carolWelcome->rules);
	aliceSees();
	CHECK(alice.At(500.0f) == 0);

	const auto again = let(true, 2);
	bobSave.Frame(false, again);
	carolSave.Frame(false, again);
	aliceSees();
	CHECK(bobSave.walk.Reported() == 2);  // the first one isn't reported twice
	CHECK(alice.At(300.0f) == 1);
	CHECK(alice.At(400.0f) == 1);
	CHECK(alice.At(500.0f) == 1);

	let(false, 2);
	f.fake->Deliver(2, Report(Scrapped(Wall(0xFF00B0B1, 300.0f))));
	aliceSees();
	CHECK(alice.At(300.0f) == 0);
}

TEST("workshop session: after a reload, a friend's piece moved or scrapped later still moves or goes")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(1, Report(Wall(0xFF000002, 200.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	const auto save = bob.world;
	bob.Load(save);
	f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ 0, 0 }));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();

	// The copies the save held are known again: a move moves them, a scrap takes them away, and no
	// ghost is left at the old spot.
	f.fake->Deliver(1, Report(Wall(0xFF000001, 150.0f)));
	f.fake->Deliver(1, Report(Scrapped(Wall(0xFF000002, 200.0f))));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(100.0f) == 0);
	CHECK(bob.At(150.0f) == 1);
	CHECK(bob.At(200.0f) == 0);
	CHECK(bob.world.size() == 1);
}

TEST("workshop session: a big settlement arrives a few pieces a frame, and a piece scrapped meanwhile never stays")
{
	constexpr std::uint32_t PIECES = 300;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	for (std::uint32_t i = 0; i < PIECES; ++i) {
		f.fake->Deliver(1, Report(Wall(0xFF100000 + i, 100.0f + static_cast<float>(i) * 10.0f)));
	}
	Received(f, 1);

	JoinAs(f, 2, "Bob");
	auto bob = GameAt(100.0f);  // the whole settlement is in one cell
	bob.Receive(Received(f, 2));
	REQUIRE(bob.inbox.Queued() == PIECES);
	// Alice scraps one of them while Bob's game is still placing the rest.
	bob.Frame();
	f.fake->Deliver(1, Report(Scrapped(Wall(0xFF100000 + 250, 2600.0f))));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();

	CHECK(bob.mostInAFrame <= WorkshopInbox::APPLY_PER_FRAME);
	CHECK(bob.frames >= static_cast<int>(PIECES / WorkshopInbox::APPLY_PER_FRAME));
	CHECK(bob.world.size() == PIECES - 1);
	CHECK(bob.At(2600.0f) == 0);
	CHECK(bob.At(2590.0f) == 1);
}

TEST("workshop session: a settlement of slow pieces never holds a frame long past its budget, and every frame still places some")
{
	constexpr std::uint32_t PIECES = 120;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	for (std::uint32_t i = 0; i < PIECES; ++i) {
		f.fake->Deliver(1, Report(Wall(0xFF200000 + i, 100.0f + static_cast<float>(i) * 10.0f)));
	}
	Received(f, 1);
	JoinAs(f, 2, "Bob");
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));
	REQUIRE(bob.inbox.Queued() == PIECES);

	// Pieces that take from a tenth of a millisecond to longer than a whole frame's budget each (a big
	// FindExisting, a havok object, a robot).
	const std::vector<Clock::duration> costs{ std::chrono::microseconds(100), std::chrono::microseconds(1500), std::chrono::microseconds(700),
		WorkshopInbox::APPLY_TIME_PER_FRAME * 3 };
	std::size_t     next = 0;
	Clock::duration last{};
	bob.placeCost = [&] { return last = costs[next++ % costs.size()]; };
	while (bob.inbox.Queued() > 0) {
		const auto placedBefore = bob.world.size();
		const auto start = bob.now;
		bob.Frame();
		const auto took = bob.now - start;
		CHECK(bob.world.size() > placedBefore);  // the line always moves
		// No piece is started once the frame's time is up: only the last one may run over.
		CHECK(took - last < WorkshopInbox::APPLY_TIME_PER_FRAME);
		REQUIRE(bob.frames < static_cast<int>(PIECES) + 1);
	}
	CHECK(bob.world.size() == PIECES);
	CHECK(!bob.AnySpotDoubled());
}

TEST("workshop session: a newer report for a piece waiting for its cell wins, whichever comes up first")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	Game bob;  // far from the settlement: nothing of it is loaded
	bob.Receive(Received(f, 2));
	const auto settlement = WorkshopCells::Exterior(COMMONWEALTH, 100.0f, 1000.0f);

	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	f.fake->Deliver(1, Report(Wall(0xFF000002, 200.0f)));
	f.fake->Deliver(1, Report(Wall(0xFF000003, 300.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.world.empty());
	CHECK(bob.inbox.Pending().Size() == 3);

	// Alice moves the first and scraps the second; the reports arrive in the same frame the cell attaches,
	// before the waiting ones are tried again. The waiting ones are older and must not undo them.
	f.fake->Deliver(1, Report(Wall(0xFF000001, 150.0f)));
	f.fake->Deliver(1, Report(Scrapped(Wall(0xFF000002, 200.0f))));
	bob.Receive(Received(f, 2));
	bob.Attach(settlement);
	bob.RunUntilIdle();

	CHECK(bob.At(100.0f) == 0);
	CHECK(bob.At(150.0f) == 1);
	CHECK(bob.At(200.0f) == 0);
	CHECK(bob.At(300.0f) == 1);
	CHECK(bob.inbox.Pending().Empty());
}

TEST("workshop session: a friend's building that came while its workbench wasn't loaded shows up once a cell brings the workbench")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	Game bob;  // far away: neither the settlement nor its workbench is loaded
	bob.benches.clear();
	bob.Receive(Received(f, 2));

	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.world.empty());
	CHECK(bob.inbox.Pending().Nowhere().size() == 1);

	// Bob travels: a cell on the way attaches, and the next with the settlement and its workbench.
	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 30000.0f, 30000.0f));
	bob.RunUntilIdle();
	CHECK(bob.world.empty());
	bob.benches.insert(BENCH);
	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 100.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.At(100.0f) == 1);
	CHECK(bob.inbox.Pending().Empty());
}

TEST("workshop session: building at a friend's mod settlement your game doesn't have waits quietly, instead of going through the line again at every cell you pass")
{
	constexpr std::uint32_t MOD_BENCH = 0x0A00BE7C;  // a workbench from a mod Bob doesn't have
	constexpr std::uint32_t PIECES = 200;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	Game bob;  // on the road: nothing of either settlement is loaded, nor the real one's workbench
	bob.benches.clear();
	bob.Receive(Received(f, 2));
	for (std::uint32_t i = 0; i < PIECES; ++i) {
		auto item = Wall(0xFF500000 + i, 100.0f + static_cast<float>(i) * 10.0f);
		item.workshop = MOD_BENCH;
		f.fake->Deliver(1, Report(item));
	}
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	REQUIRE(bob.inbox.Pending().Nowhere().size() == PIECES + 1);

	// Bob travels through twenty cells: none brings anything up.
	const auto before = bob.applied;
	for (int i = 0; i < 20; ++i) {
		bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 30000.0f + static_cast<float>(i) * 4096.0f, 30000.0f));
		CHECK(bob.inbox.Queued() == 0);
		bob.RunUntilIdle();
	}
	CHECK(bob.applied == before);

	// He reaches the settlement he does have: its piece is placed, the mod's go on waiting.
	bob.benches.insert(BENCH);
	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 100.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.applied == before + 1);
	CHECK(bob.world.size() == 1);
	CHECK(bob.At(100.0f) == 1);
	CHECK(bob.inbox.Pending().Nowhere().size() == PIECES);
}

TEST("workshop session: a friend's save from an earlier run of the session keeps its copies after the host restarts")
{
	const auto path = Test::TempPath("f4mp-workshop", ".session").string();
	std::filesystem::remove(path);
	Server::Options options;
	options.sessionFile = path;
	auto bob = GameAt(100.0f);
	{
		Fixture f{ options };
		JoinAs(f, 1, "Alice", 0xA11CE);
		JoinAs(f, 2, "Bob", 0xB0B);
		Received(f, 1);
		f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
		f.fake->Deliver(1, Report(Wall(0xFF000002, 200.0f)));
		bob.Receive(Received(f, 2));
		bob.RunUntilIdle();
	}  // the host stops (and saves the session); Bob quits, saving
	const auto save = bob.world;

	{
		Fixture f{ options };
		JoinAs(f, 1, "Alice", 0xA11CE);
		Received(f, 1);
		// Bob starts his game again from that save and joins the restarted session.
		Game again = GameAt(100.0f);
		again.Load(save);
		JoinAs(f, 2, "Bob", 0xB0B);
		again.Receive(Received(f, 2));
		again.RunUntilIdle();
		CHECK(again.At(100.0f) == 1);
		CHECK(again.At(200.0f) == 1);
		CHECK(again.copies.size() == 2);

		// And after loading that save once more, mid-session.
		again.Load(save);
		f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ 0, 0 }));
		again.Receive(Received(f, 2));
		again.RunUntilIdle();
		CHECK(again.world.size() == 2);
		CHECK(again.copies.size() == 2);
	}
	std::filesystem::remove(path);
}

TEST("workshop session: a friend's moved piece moves for you, and one moved into the next cell is made again there with nothing left behind")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.loaded.insert(WorkshopCells::Exterior(COMMONWEALTH, 4200.0f, 1000.0f));
	bob.Receive(Received(f, 2));

	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	REQUIRE(bob.world.size() == 1);
	const auto first = bob.world.begin()->first;

	// Dragged across the room, then turned where it stands: the same copy follows.
	f.fake->Deliver(1, Report(Wall(0xFF000001, 400.0f)));
	auto turned = Wall(0xFF000001, 400.0f);
	turned.rotation[2] = 3.0f;
	f.fake->Deliver(1, Report(turned));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	REQUIRE(bob.world.size() == 1);
	CHECK(bob.world.begin()->first == first);
	CHECK(bob.At(100.0f) == 0);
	CHECK(bob.At(400.0f) == 1);
	CHECK(bob.world.begin()->second.at.rotation[2] == 3.0f);
	CHECK(bob.counts.moved == 2);

	// Over the cell's edge: made again there, the old one gone.
	f.fake->Deliver(1, Report(Wall(0xFF000001, 4200.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	REQUIRE(bob.world.size() == 1);
	CHECK(bob.world.begin()->first != first);
	CHECK(bob.At(400.0f) == 0);
	CHECK(bob.At(4200.0f) == 1);
	CHECK(bob.counts.recreated == 1);

	// And the scrap still finds the one made again.
	f.fake->Deliver(1, Report(Scrapped(Wall(0xFF000001, 4200.0f))));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.world.empty());
}

TEST("workshop session: a friend who loads their own save and builds something else gets it shown, not their old piece slid over")
{
	constexpr std::uint32_t CHAIR = 0x0001F3C4;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));

	// Alice quicksaves, builds a wall, loads the quicksave and builds a chair: her game gives the chair
	// the wall's reference ID again.
	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	auto chair = Wall(0xFF000001, 300.0f);
	chair.base = CHAIR;
	f.fake->Deliver(1, Report(chair));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	REQUIRE(bob.world.size() == 1);
	CHECK(bob.world.begin()->second.base == CHAIR);
	CHECK(bob.At(100.0f) == 0);
	CHECK(bob.At(300.0f) == 1);

	// Someone joining later is sent the chair alone.
	JoinAs(f, 3, "Carol");
	auto carol = GameAt(100.0f);
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	REQUIRE(carol.world.size() == 1);
	CHECK(carol.world.begin()->second.base == CHAIR);
}

// ---- reports that overtake each other while a settlement isn't loaded ------------------------

namespace
{
	// Alice builds a settlement of a_pieces walls before Bob joins; Bob joins with nothing of it loaded,
	// his game takes in one frame of the welcome, and Alice scraps a_scrap (still in his line).
	void ScrapWhileAway(Fixture& a_f, Game& a_bob, std::uint32_t a_pieces, std::uint32_t a_scrap)
	{
		JoinAs(a_f, 1, "Alice");
		for (std::uint32_t i = 0; i < a_pieces; ++i) {
			a_f.fake->Deliver(1, Report(Wall(0xFF300000 + i, 100.0f + static_cast<float>(i) * 10.0f)));
		}
		Received(a_f, 1);
		JoinAs(a_f, 2, "Bob");
		a_bob.Receive(Received(a_f, 2));
		REQUIRE(a_bob.inbox.Queued() == a_pieces);
		a_bob.Frame();
		REQUIRE(a_bob.inbox.Queued() >= a_pieces - a_scrap);  // the scrapped one is still in line
		a_f.fake->Deliver(1, Report(Scrapped(Wall(0xFF300000 + a_scrap, 100.0f + static_cast<float>(a_scrap) * 10.0f))));
		a_bob.Receive(Received(a_f, 2));
		a_bob.RunUntilIdle();
		CHECK(a_bob.world.empty());
	}
}

TEST("workshop session: a piece a friend scraps while your game still takes in their settlement from afar isn't standing when you get there")
{
	constexpr std::uint32_t PIECES = 100, SCRAP = 80;
	Fixture                 f;
	Game                    bob;  // far from the settlement: nothing of it is loaded
	ScrapWhileAway(f, bob, PIECES, SCRAP);
	CHECK(bob.inbox.Pending().Size() == PIECES - 1);

	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 100.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.At(100.0f + SCRAP * 10.0f) == 0);
	CHECK(bob.At(100.0f + (SCRAP - 1) * 10.0f) == 1);
	CHECK(bob.world.size() == PIECES - 1);
	CHECK(bob.inbox.Pending().Empty());
}

TEST("workshop session: the same, with the settlement's workbench not loaded either")
{
	constexpr std::uint32_t PIECES = 100, SCRAP = 80;
	Fixture                 f;
	Game                    bob;
	bob.benches.clear();
	ScrapWhileAway(f, bob, PIECES, SCRAP);
	CHECK(bob.inbox.Pending().Nowhere().size() == PIECES - 1);

	bob.benches.insert(BENCH);
	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 100.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.At(100.0f + SCRAP * 10.0f) == 0);
	CHECK(bob.world.size() == PIECES - 1);
	CHECK(bob.inbox.Pending().Empty());
}

TEST("workshop session: a friend's piece moved out of a cell you haven't loaded, both reports in line at once, stays where they moved it when you get there")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);  // the settlement's first cell is loaded, the next one east isn't
	bob.Receive(Received(f, 2));

	f.fake->Deliver(1, Report(Wall(0xFF000001, 4300.0f)));  // in the next cell
	f.fake->Deliver(1, Report(Wall(0xFF000001, 300.0f)));   // dragged back over the edge
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(300.0f) == 1);

	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 4300.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.At(4300.0f) == 0);
	CHECK(bob.At(300.0f) == 1);
	CHECK(bob.world.size() == 1);
	CHECK(bob.counts.recreated == 0);
	CHECK(bob.copies.contains({ alice, 0xFF000001 }));
}

TEST("workshop session: building still in line when you load a save neither doubles a piece nor puts a moved one back")
{
	constexpr std::uint32_t FIRST = 40, MORE = 60;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));
	const auto at = [](std::uint32_t a_i) { return 100.0f + static_cast<float>(a_i) * 10.0f; };
	for (std::uint32_t i = 0; i < FIRST; ++i) {
		f.fake->Deliver(1, Report(Wall(0xFF400000 + i, at(i))));
	}
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	const auto save = bob.world;  // Bob saves with Alice's first forty standing

	// Alice builds sixty more and moves one of them; one frame of it is placed when Bob loads his save.
	for (std::uint32_t i = FIRST; i < FIRST + MORE; ++i) {
		f.fake->Deliver(1, Report(Wall(0xFF400000 + i, at(i))));
	}
	constexpr std::uint32_t MOVED = FIRST + MORE - 5;
	f.fake->Deliver(1, Report(Wall(0xFF400000 + MOVED, at(MOVED), 2000.0f)));
	bob.Receive(Received(f, 2));
	bob.Frame();
	REQUIRE(bob.inbox.Queued() > 0);
	bob.Load(save);
	f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ 0, 0 }));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();

	for (std::uint32_t i = 0; i < FIRST + MORE; ++i) {
		CHECK(bob.At(at(i), i == MOVED ? 2000.0f : 1000.0f) == 1);
	}
	CHECK(bob.At(at(MOVED)) == 0);
	CHECK(bob.world.size() == FIRST + MORE);
	CHECK(bob.copies.size() == FIRST + MORE);
	CHECK(bob.counts.adopted == FIRST);  // the save's copies taken over, not made again beside themselves
	CHECK(!bob.AnySpotDoubled());
}

// ---- a player sending what they shouldn't ---------------------------------------------------

TEST("workshop session: a joiner who claims to scrap the host's piece, or to build far out in the open world, changes nothing in a friend's game")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Mallory");
	JoinAs(f, 3, "Carol");
	Received(f, 1);
	Received(f, 2);
	auto carol = GameAt(100.0f);
	carol.loaded.insert(WorkshopCells::Exterior(COMMONWEALTH, 60000.0f, 1000.0f));
	carol.Receive(Received(f, 3));

	f.fake->Deliver(1, Report(Wall(0xFF000001, 100.0f)));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	REQUIRE(carol.At(100.0f) == 1);

	// Mallory names Alice's reference ID: it is hers alone to scrap.
	f.fake->Deliver(2, Report(Scrapped(Wall(0xFF000001, 100.0f))));
	// And claims Alice's settlement for a wall of her own sixty thousand units away, then for one
	// moved there from inside it.
	f.fake->Deliver(2, Report(Wall(0xFF00BAD1, 60000.0f)));
	f.fake->Deliver(2, Report(Wall(0xFF00BAD2, 200.0f)));
	f.fake->Deliver(2, Report(Wall(0xFF00BAD2, 60000.0f)));
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();

	CHECK(carol.At(100.0f) == 1);
	CHECK(carol.copies.contains({ alice, 0xFF000001 }));
	CHECK(carol.At(60000.0f) == 0);
	CHECK(carol.At(200.0f) == 1);  // left where it stood
	CHECK(carol.counts.refused == 2);
	CHECK(std::ranges::count(carol.refusals, PieceRefusals::Why::kReach) == 2);
}

// ---- what a copy held, when it goes ----------------------------------------------------------

TEST("workshop session: what you keep in a friend's container comes to you when it goes, but their turrets never hand you their gun and ammo")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.loaded.insert(WorkshopCells::Exterior(COMMONWEALTH, 4300.0f, 1000.0f));
	bob.Receive(Received(f, 2));

	const auto turret = [](std::uint32_t a_ref, float a_x) {
		auto item = Wall(a_ref, a_x);
		item.base = TURRET;
		return item;
	};
	auto crate = Wall(0xFF000010, 500.0f);
	crate.base = CRATE;
	f.fake->Deliver(1, Report(turret(0xFF000001, 100.0f)));
	f.fake->Deliver(1, Report(turret(0xFF000002, 200.0f)));
	f.fake->Deliver(1, Report(turret(0xFF000003, 300.0f)));
	f.fake->Deliver(1, Report(crate));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	REQUIRE(bob.world.size() == 4);
	bob.world[bob.copies.at({ alice, crate.refId })].held += 5;  // Bob keeps his stash in it

	// Alice scraps one turret and drags another into the next cell (made again there).
	f.fake->Deliver(1, Report(Scrapped(turret(0xFF000001, 100.0f))));
	f.fake->Deliver(1, Report(turret(0xFF000002, 4300.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.counts.recreated == 1);
	CHECK(bob.inventory == 0);

	// She drags the crate into the next cell too: its copy there is a new one, and Bob's stash goes into it, where he left
	// it, never into his pockets. At its new spot an older copy of it stands a cell apart (an earlier session's, on the
	// cell's edge, with 3 more of his things in it): made again too, and handed the one copy made, not the old copy that
	// goes as well (whose delete may come first, the older one's waiting in the graveyard).
	crate.position[0] = 4400.0f;
	bob.world[90] = { CRATE, WorkshopMove::Of(crate), { 0, 0 }, 3, true };
	bob.world[90].at.position[0] += 2.0f;  // within the spot (ADOPT_RADIUS), not just where the report is: a cell apart, it is made again
	f.fake->Deliver(1, Report(crate));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.inventory == 0);
	CHECK(bob.world.at(bob.copies.at({ alice, crate.refId })).held == 8);
	CHECK(bob.handedOn == 8);
	CHECK(bob.heirsGoing == 0);
	CHECK(bob.counts.recreated == 3);
	CHECK(!bob.world.contains(90));

	// He keeps a little more in it, then leaves the session: every copy goes, and only the crate's
	// contents come with him.
	bob.world[bob.copies.at({ alice, crate.refId })].held += 2;
	bob.Leave();
	CHECK(bob.world.empty());
	CHECK(bob.inventory == 10);
}

TEST("workshop session: what you keep in a friend's container stays in it when its report comes again as you come back to its cell")
{
	// specs/tla/CopyStash.tla, finding 2: the session sends the piece again (the host loaded a save, or our game asked for the
	// world again) while our player is away; it waits for the cell. Back there, the cheap look hasn't found the copy yet.
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));

	auto crate = Wall(0xFF000010, 500.0f);
	crate.base = CRATE;
	f.fake->Deliver(1, Report(crate));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	REQUIRE(bob.copies.contains({ alice, crate.refId }));
	const auto copy = bob.copies.at({ alice, crate.refId });
	bob.world[copy].held += 9;  // Bob keeps his stash in it

	// He goes away (to bed in another cell); the crate's report comes again and waits for its cell.
	const auto here = WorkshopCells::Exterior(COMMONWEALTH, 500.0f, 1000.0f);
	bob.loaded.erase(here);
	f.fake->Deliver(1, Report(crate));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	REQUIRE(bob.inbox.Pending().Size() == 1);

	// Back: the cell attaches, and the copy's handle went with it.
	bob.unseen.insert(copy);
	bob.Attach(here);
	bob.RunUntilIdle();

	CHECK(bob.copies.at({ alice, crate.refId }) == copy);  // the same copy, not made again
	CHECK(bob.world.size() == 1);
	CHECK(bob.world.at(copy).held == 9);  // his stash stays in it
	CHECK(bob.inventory == 0);            // nothing came to his pockets
	CHECK(bob.counts.refound == 1);
	CHECK(bob.counts.recreated == 0);
}

TEST("workshop session: a friend's container that comes stocked is copied empty, as the workshop builds it, and the copy your save kept, your stash in it, is taken over as it is")
{
	constexpr std::uint32_t VENDOR = 0x0010C3D0;  // a container whose base holds things of its own
	Fixture                 f;
	const auto              alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.stocked.insert(VENDOR);
	bob.kinds[VENDOR] = WorkshopApply::Kind::kContainer;
	bob.Receive(Received(f, 2));

	// The copy of Alice's locker that Bob's save kept (emptied as it was made) stands there with what he put in it: he
	// loaded away from her settlement and walks back.
	auto vendor = Wall(0xFF000001, 300.0f);
	vendor.base = VENDOR;
	bob.Load({ { 99, { VENDOR, WorkshopMove::Of(vendor), { 0, 0 }, 4, true } } });  // with the keyword Keep gives
	f.fake->Deliver(1, Report(vendor));
	auto fresh = Wall(0xFF000002, 600.0f);  // and one she builds now
	fresh.base = VENDOR;
	f.fake->Deliver(1, Report(fresh));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();

	REQUIRE(bob.copies.contains({ alice, vendor.refId }));
	REQUIRE(bob.copies.contains({ alice, fresh.refId }));
	CHECK(bob.world.size() == 2);
	CHECK(bob.copies.at({ alice, vendor.refId }) == 99);  // the save's copy, taken over
	CHECK(bob.world.at(99).held == 4);                    // his stash stays in it
	CHECK(bob.world.at(bob.copies.at({ alice, fresh.refId })).held == 0);  // none of what the base comes with: no loot
	CHECK(bob.inventory == 0);  // nothing came into his pockets
	CHECK(bob.counts.emptied == 1);
	CHECK(bob.counts.refused == 0);

	// What he keeps in either comes to him when the session ends; nothing of the base's does.
	bob.world[bob.copies.at({ alice, fresh.refId })].held += 2;
	bob.Leave();
	CHECK(bob.world.empty());
	CHECK(bob.inventory == 6);
}

TEST("workshop session: a piece of the world a friend moves moves in your world, with no copy of it left beside the original")
{
	constexpr std::uint32_t BED = 0x0001ABCD;  // a bed the settlement came with: the same reference in every game
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Own(BED, 100.0f);
	bob.Receive(Received(f, 2));

	f.fake->Deliver(1, Report(Wall(BED, 150.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(100.0f) == 0);
	CHECK(bob.At(150.0f) == 1);
	CHECK(bob.world.size() == 1);
	CHECK(bob.copies.empty());
	CHECK(bob.counts.movedOwn == 1);
	CHECK(bob.counts.placed == 0);

	// Moved again, then scrapped: ours follows, then goes.
	f.fake->Deliver(1, Report(Wall(BED, 250.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(250.0f) == 1);
	CHECK(bob.world.size() == 1);
	f.fake->Deliver(1, Report(Scrapped(Wall(BED, 250.0f))));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.world.empty());

	// Someone joining later is sent the scrap alone: nothing of the bed stands for them.
	JoinAs(f, 3, "Carol");
	auto carol = GameAt(100.0f);
	carol.Own(BED, 100.0f);
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.world.empty());
}

TEST("workshop session: a loose piece a settlement came with, moved by the host or by a friend, moves in every game, is linked there, and goes with a later scrap; a late joiner has it so too")
{
	constexpr std::uint32_t CHAIR = 0x0010A99A;  // a patio chair no plugin links to the workbench
	Fixture                 f;
	const auto              alice = JoinAs(f, 1, "Alice");  // the host
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto host = GameAt(100.0f);
	auto bob = GameAt(100.0f);
	host.OwnLoose(CHAIR, 100.0f);
	bob.OwnLoose(CHAIR, 100.0f);
	host.host = bob.host = alice;
	bob.Receive(Received(f, 2));

	// The friend moves it: the host's moves, and is that workbench's from then on, so the scrap they ask for finds it.
	f.fake->Deliver(2, Report(Wall(CHAIR, 150.0f)));
	host.Receive(Received(f, 1));
	host.RunUntilIdle();
	CHECK(host.At(100.0f) == 0);
	CHECK(host.At(150.0f) == 1);
	CHECK(host.Judged(CHAIR).take == UnlinkedPiece::Take::kLinked);
	CHECK(host.counts.ownLinked == 1);
	CHECK(host.counts.ownRefused == 0);
	bob.world[bob.own.at(CHAIR)].at.position[0] = 150.0f;
	bob.facts[CHAIR].link = UnlinkedPiece::Link::kThisBench;  // their engine's drop

	// The host moves it on: the friend's follows, linked already.
	f.fake->Deliver(1, Report(Wall(CHAIR, 200.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(200.0f) == 1);
	CHECK(bob.counts.ownLinked == 0);

	// Carol joins with it where the plugin puts it: moved and linked by what the server kept.
	JoinAs(f, 3, "Carol");
	auto carol = GameAt(100.0f);
	carol.OwnLoose(CHAIR, 100.0f);
	carol.host = alice;
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.At(200.0f) == 1);
	CHECK(carol.counts.ownLinked == 1);

	f.fake->Deliver(1, Report(Scrapped(Wall(CHAIR, 200.0f))));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(bob.world.empty());
	CHECK(carol.world.empty());
}

TEST("workshop session: a loose piece that stands where the report puts it already is linked all the same")
{
	constexpr std::uint32_t BOWL = 0x0010A9A7;  // a dog bowl: loose junk, whose moves the physics share makes first
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.OwnLoose(BOWL, 150.0f);
	bob.Receive(Received(f, 2));
	f.fake->Deliver(1, Report(Wall(BOWL, 150.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.counts.movedOwn == 0);
	CHECK(bob.counts.ownLinked == 1);
}

TEST("workshop session: a loose piece of a quest or of another workbench stays where it is; one whose build area isn't loaded waits for it")
{
	constexpr std::uint32_t QUESTS = 0x0010A901, OTHERS = 0x0010A902, FAR_OFF = 0x0010A903;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.OwnLoose(QUESTS, 100.0f);
	bob.OwnLoose(OTHERS, 200.0f);
	bob.OwnLoose(FAR_OFF, 300.0f);
	bob.facts[QUESTS].quest = true;
	bob.facts[OTHERS].link = UnlinkedPiece::Link::kOtherBench;
	bob.facts[FAR_OFF].area = RemoteEdits::Verdict::kWait;
	bob.Receive(Received(f, 2));
	f.fake->Deliver(1, Report(Wall(QUESTS, 150.0f)));
	f.fake->Deliver(1, Report(Wall(OTHERS, 250.0f)));
	f.fake->Deliver(1, Report(Wall(FAR_OFF, 350.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(100.0f) == 1);
	CHECK(bob.At(200.0f) == 1);
	CHECK(bob.At(300.0f) == 1);
	CHECK(bob.counts.ownRefused == 2);
	CHECK(bob.counts.ownLinked == 0);
	CHECK(bob.inbox.Pending().Size() == 1);

	bob.facts[FAR_OFF].area = RemoteEdits::Verdict::kApply;
	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 350.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.At(350.0f) == 1);
	CHECK(bob.counts.ownLinked == 1);
}

TEST("workshop session: a scripted loose piece the host scrapped goes for a friend and a late joiner; a friend's scrap of one leaves the host's standing")
{
	constexpr std::uint32_t DOG_HOUSE = 0x0010A9A6, SECOND = 0x0010A9A5;
	Fixture                 f;
	const auto              alice = JoinAs(f, 1, "Alice");  // the host
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	const auto game = [&] {
		auto made = GameAt(100.0f);
		made.OwnLoose(DOG_HOUSE, 100.0f);
		made.OwnLoose(SECOND, 200.0f);
		made.scripted = { DOG_HOUSE, SECOND };
		made.host = alice;
		return made;
	};
	auto host = game();
	auto bob = game();
	bob.Receive(Received(f, 2));
	f.fake->Deliver(1, Report(Scrapped(Wall(DOG_HOUSE, 100.0f))));
	f.fake->Deliver(2, Report(Scrapped(Wall(SECOND, 200.0f))));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	host.Receive(Received(f, 1));
	host.RunUntilIdle();
	CHECK(bob.At(100.0f) == 0);
	CHECK(host.At(200.0f) == 1);

	JoinAs(f, 3, "Carol");
	auto carol = game();
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.At(100.0f) == 0);
}

TEST("workshop session: the host's scrap of a piece a friend holds in workshop mode is made when they put it down, with no cell attaching")
{
	constexpr std::uint32_t CHAIR = 0x0010A99A;
	Fixture                 f;
	const auto              alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.OwnLoose(CHAIR, 100.0f);
	bob.host = alice;
	bob.held.insert(CHAIR);
	bob.Receive(Received(f, 2));
	f.fake->Deliver(1, Report(Scrapped(Wall(CHAIR, 100.0f))));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	bob.Frame();
	CHECK(bob.At(100.0f) == 1);
	bob.held.clear();
	bob.Frame();
	bob.RunUntilIdle();
	CHECK(bob.At(100.0f) == 0);
	CHECK(bob.inbox.Pending().Size() == 0);
}

// The exterior cells either side of the edge at x = 4096 (grid x, y), for the carries below.
constexpr std::pair<std::int32_t, std::int32_t> CELL_0{ 0, 0 };
constexpr std::pair<std::int32_t, std::int32_t> CELL_1{ 1, 0 };

TEST("workshop session: a piece of the world a friend carries into the next cell goes there in your world too, and stays there after a load and for a later joiner")
{
	constexpr std::uint32_t STATION = 0x001AB6B9;  // a crafting station the settlement came with, a few steps from a cell's edge
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(4000.0f);  // cell 0
	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 4200.0f, 1000.0f));  // and the next one, cell 1
	bob.Own(STATION, 4000.0f);
	bob.Receive(Received(f, 2));

	// Alice carries it over the edge (x = 4096) and puts it down: Bob's goes with it, into cell 1, with no copy beside it.
	f.fake->Deliver(1, Report(Wall(STATION, 4300.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(4000.0f) == 0);
	CHECK(bob.At(4300.0f) == 1);
	CHECK(bob.world.size() == 1);
	CHECK(bob.copies.empty());
	CHECK(bob.counts.movedOwn == 1);
	CHECK(bob.counts.movedOwnAcross == 1);
	CHECK(bob.counts.ownRefused == 0);
	CHECK(bob.counts.placed == 0);
	const auto station = bob.own.at(STATION);
	CHECK(bob.world.at(station).cell == CELL_1);

	// Moved again within its new cell: in place there. And back over the edge: into cell 0 again.
	f.fake->Deliver(1, Report(Wall(STATION, 4500.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(4500.0f) == 1);
	CHECK(bob.counts.movedOwn == 2);
	CHECK(bob.counts.movedOwnAcross == 1);
	f.fake->Deliver(1, Report(Wall(STATION, 3900.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(3900.0f) == 1);
	CHECK(bob.world.size() == 1);
	CHECK(bob.counts.movedOwnAcross == 2);
	CHECK(bob.world.at(station).cell == CELL_0);

	// Over the edge once more, then Bob loads the save he made: his station stands where it was saved, in the cell it was
	// saved in, and the report the server sends again after the load moves nothing.
	f.fake->Deliver(1, Report(Wall(STATION, 4300.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	const auto save = bob.world;
	bob.Load(save);
	bob.inbox.Arrive({ 1, STATION }, Wall(STATION, 4300.0f));
	bob.RunUntilIdle();
	CHECK(bob.At(4300.0f) == 1);
	CHECK(bob.world.size() == 1);
	CHECK(bob.world.at(station).cell == CELL_1);
	CHECK(bob.counts.movedOwnAcross == 3);  // its three crossings: the load's report moved nothing

	// Carol joins later with the station where her save has it: the server's book moves hers over the edge too.
	JoinAs(f, 3, "Carol");
	auto carol = GameAt(4000.0f);
	carol.Attach(WorkshopCells::Exterior(COMMONWEALTH, 4300.0f, 1000.0f));
	carol.Own(STATION, 4000.0f);
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	CHECK(carol.At(4000.0f) == 0);
	CHECK(carol.At(4300.0f) == 1);
	CHECK(carol.world.size() == 1);
	CHECK(carol.counts.movedOwnAcross == 1);
	CHECK(carol.world.at(carol.own.at(STATION)).cell == CELL_1);
}

TEST("workshop session: a piece of the world carried into a cell yours can't see yet waits for that cell, then goes into it")
{
	constexpr std::uint32_t STATION = 0x001AB6B9;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(4000.0f);  // only cell 0 attached
	bob.Own(STATION, 4000.0f);
	bob.Receive(Received(f, 2));

	f.fake->Deliver(1, Report(Wall(STATION, 4300.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(4000.0f) == 1);  // nothing done while the spot can't be seen
	CHECK(bob.counts.movedOwn == 0);
	CHECK(bob.counts.ownRefused == 0);

	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 4300.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.At(4000.0f) == 0);
	CHECK(bob.At(4300.0f) == 1);
	CHECK(bob.counts.movedOwnAcross == 1);
	CHECK(bob.world.at(bob.own.at(STATION)).cell == CELL_1);
}

TEST("workshop session: a piece of the world one friend carries into a cell yours can't see yet, then another friend moves again, stays where the last put it when that cell comes")
{
	constexpr std::uint32_t STATION = 0x001AB6B9;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Received(f, 1);
	Received(f, 3);
	auto bob = GameAt(4000.0f);  // only cell 0 attached
	bob.Own(STATION, 4000.0f);
	bob.Receive(Received(f, 2));

	f.fake->Deliver(1, Report(Wall(STATION, 4300.0f)));  // Alice: into cell 1, which Bob can't see yet
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(4000.0f) == 1);
	CHECK(bob.inbox.Pending().Size() == 1);

	f.fake->Deliver(3, Report(Wall(STATION, 3900.0f)));  // then Carol: back into cell 0, which he can
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(3900.0f) == 1);
	CHECK(bob.inbox.Pending().Size() == 0);  // Alice's move is older: it waits no more
	CHECK(bob.counts.olderForgotten == 1);

	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 4300.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.At(3900.0f) == 1);  // not back to Alice's spot
	CHECK(bob.At(4300.0f) == 0);
	CHECK(bob.world.at(bob.own.at(STATION)).cell == CELL_0);
	CHECK(bob.counts.movedOwn == 1);

	// A later joiner is told Carol's spot alone (the server keeps the last move of it).
	JoinAs(f, 4, "Dave");
	auto dave = GameAt(3900.0f);
	dave.Own(STATION, 4000.0f);
	dave.Receive(Received(f, 4));
	dave.RunUntilIdle();
	CHECK(dave.At(3900.0f) == 1);
	CHECK(dave.inbox.Pending().Size() == 0);
}

TEST("workshop session: a friend's move of a piece of the world that waits for its cell goes when your own player moves or scraps that piece")
{
	constexpr std::uint32_t STATION = 0x001AB6B9;
	constexpr std::uint32_t BED = 0x0001ABCD;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Received(f, 1);
	Received(f, 3);
	auto bob = GameAt(4000.0f);  // only cell 0 attached
	bob.Own(STATION, 4000.0f);
	bob.Own(BED, 3000.0f);
	bob.Receive(Received(f, 2));

	f.fake->Deliver(1, Report(Wall(STATION, 4300.0f)));
	f.fake->Deliver(1, Report(Wall(BED, 4400.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.inbox.Pending().Size() == 2);

	// Bob's own player moves the station (his report is newer than Alice's): hers waits no more; the bed's still does.
	CHECK(WorkshopApply::ForgetOlderOf(bob.inbox, STATION, std::optional<Key>{}, Protocol::WorkshopOp::kPlaced) == 1);
	CHECK(bob.inbox.Pending().Size() == 1);
	// A piece one built is no piece of the world: nothing of it is dropped this way.
	CHECK(WorkshopApply::ForgetOlderOf(bob.inbox, 0xFF000001, std::optional<Key>{}, Protocol::WorkshopOp::kScrapped) == 0);

	// Still in line when Bob's player moves it: in line it came before, so it goes too.
	f.fake->Deliver(3, Report(Wall(BED, 4500.0f)));  // Carol's, while Alice's still waits
	bob.Receive(Received(f, 2));
	CHECK(bob.inbox.Queued() == 1);
	CHECK(WorkshopApply::ForgetOlderOf(bob.inbox, BED, std::optional<Key>{}, Protocol::WorkshopOp::kPlaced) == 2);  // the one waiting and the one in line
	CHECK(bob.inbox.Queued() == 0);
	CHECK(bob.inbox.Pending().Size() == 0);

	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 4300.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.At(4000.0f) == 1);  // where Bob's own game has it
	CHECK(bob.At(4300.0f) == 0);
	CHECK(bob.At(3000.0f) == 1);
}

// Alice scraps the station; Carol, whose game hasn't heard yet, moves it. The server has the scrap first, then the move.
// In Bob's game, where the station's cell isn't attached, the scrap waits for it: Carol's move, though later, must not
// drop it, or the station would stand again in Bob's game and save (and a scrap there later would give materials twice).
TEST("workshop session: a scrap of a piece of the world waiting for its cell stays when a move of it that crossed the scrap comes after")
{
	constexpr std::uint32_t STATION = 0x001AB6B9;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	JoinAs(f, 3, "Carol");
	Received(f, 1);
	Received(f, 3);
	auto bob = GameAt(4000.0f);  // only cell 0 attached
	bob.Own(STATION, 4300.0f);   // in cell 1
	bob.scrapNeedsCell = true;
	bob.Receive(Received(f, 2));

	f.fake->Deliver(1, Report(Scrapped(Wall(STATION, 4300.0f))));  // Alice's scrap
	f.fake->Deliver(3, Report(Wall(STATION, 4400.0f)));             // Carol's move, sent before she heard of it
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.counts.olderForgotten == 0);  // the scrap still waits
	CHECK(bob.inbox.Pending().Size() == 2);

	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 4300.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(!bob.own.contains(STATION));  // scrapped here too
	CHECK(bob.At(4300.0f) == 0);
	CHECK(bob.At(4400.0f) == 0);

	// A later joiner's station goes too.
	JoinAs(f, 4, "Dave");
	auto dave = GameAt(4000.0f);
	dave.Attach(WorkshopCells::Exterior(COMMONWEALTH, 4300.0f, 1000.0f));
	dave.Own(STATION, 4300.0f);
	dave.Receive(Received(f, 4));
	dave.RunUntilIdle();
	CHECK(!dave.own.contains(STATION));
	CHECK(dave.At(4400.0f) == 0);
}

TEST("workshop session: your own player's move of a piece of the world leaves a friend's scrap of it in line, and your own scrap drops a friend's")
{
	constexpr std::uint32_t STATION = 0x001AB6B9;
	constexpr std::uint32_t BED = 0x0001ABCD;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(4000.0f);  // only cell 0 attached
	bob.Own(STATION, 3900.0f);
	bob.Own(BED, 4300.0f);  // in cell 1
	bob.scrapNeedsCell = true;
	bob.Receive(Received(f, 2));

	// Alice scraps the station; still in line when Bob's player moves it.
	f.fake->Deliver(1, Report(Scrapped(Wall(STATION, 3900.0f))));
	bob.Receive(Received(f, 2));
	CHECK(bob.inbox.Queued() == 1);
	CHECK(WorkshopApply::ForgetOlderOf(bob.inbox, STATION, std::optional<Key>{}, Protocol::WorkshopOp::kPlaced) == 0);
	CHECK(bob.inbox.Queued() == 1);
	bob.RunUntilIdle();
	CHECK(!bob.own.contains(STATION));  // gone, as for everyone

	// Alice scraps the bed, which waits for its cell; Bob's player moves it: the scrap still waits.
	f.fake->Deliver(1, Report(Scrapped(Wall(BED, 4300.0f))));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.inbox.Pending().Size() == 1);
	CHECK(WorkshopApply::ForgetOlderOf(bob.inbox, BED, std::optional<Key>{}, Protocol::WorkshopOp::kPlaced) == 0);
	CHECK(bob.inbox.Pending().Size() == 1);
	// Bob's player scraps it himself: hers, older, goes.
	CHECK(WorkshopApply::ForgetOlderOf(bob.inbox, BED, std::optional<Key>{}, Protocol::WorkshopOp::kScrapped) == 1);
	CHECK(bob.inbox.Pending().Size() == 0);
}

TEST("workshop session: a piece of the world moved where yours isn't loaded yet waits, and one you may not move stays put")
{
	constexpr std::uint32_t BED = 0x0001ABCD;
	constexpr std::uint32_t CROP = 0x0001ABCE;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Own(BED, 4200.0f);  // in the next cell, not loaded yet
	bob.Own(CROP, 300.0f);
	bob.unmovable.insert(CROP);  // not that workbench's here, say
	bob.Receive(Received(f, 2));

	f.fake->Deliver(1, Report(Wall(BED, 4210.0f)));
	f.fake->Deliver(1, Report(Wall(CROP, 350.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.At(300.0f) == 1);  // the crop stays where it stood
	CHECK(bob.At(350.0f) == 0);
	CHECK(bob.counts.ownRefused == 1);
	CHECK(bob.At(4200.0f) == 1);  // the bed waits for its cell
	CHECK(bob.copies.empty());

	bob.Attach(WorkshopCells::Exterior(COMMONWEALTH, 4200.0f, 1000.0f));
	bob.RunUntilIdle();
	CHECK(bob.At(4200.0f) == 0);
	CHECK(bob.At(4210.0f) == 1);
	CHECK(bob.world.size() == 2);
	CHECK(bob.copies.empty());
}

TEST("workshop session: a power armor frame a friend's older game reports from workshop mode gets no copy, the copy an older version left goes, and nothing of ours is moved or taken")
{
	constexpr std::uint32_t PARKED = 0x0001F00D;  // a frame the world came with: the same reference in every game
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	// Bob's save holds the workshop copy 0.9.1 made of a frame Alice set down at 300 (with the keyword it gave its copies),
	// and his own suit, stripped, at 600, where Alice had set one down too.
	auto left = Wall(0xFF000020, 300.0f);
	left.base = FRAME;
	auto suit = Wall(0xFF000022, 600.0f);
	suit.base = FRAME;
	bob.Load({ { 99, { FRAME, WorkshopMove::Of(left), { 0, 0 } } }, { 98, { FRAME, WorkshopMove::Of(suit), { 0, 0 } } } });
	bob.blocked.insert(99);
	bob.Own(PARKED, 700.0f, 1000.0f, FRAME);
	bob.Receive(Received(f, 2));

	// Alice's 0.9.1 game reports both frames (her own, or her copies of Bob's), the world's frame moved, and a wall.
	f.fake->Deliver(1, Report(left));
	f.fake->Deliver(1, Report(suit));
	auto parked = Wall(PARKED, 750.0f);
	parked.base = FRAME;
	f.fake->Deliver(1, Report(parked));
	f.fake->Deliver(1, Report(Wall(0xFF000021, 900.0f)));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();

	CHECK(bob.At(300.0f) == 0);  // the old copy went
	CHECK(!bob.world.contains(99));
	CHECK(bob.counts.framesCleared == 1);
	CHECK(bob.At(600.0f) == 1);  // his suit stays his: neither taken over nor deleted
	CHECK(bob.world.contains(98));
	CHECK(bob.At(700.0f) == 1);  // his frame stays where he parked it
	CHECK(bob.At(750.0f) == 0);
	CHECK(bob.counts.ownRefused == 1);
	CHECK(bob.At(900.0f) == 1);
	CHECK(bob.counts.placed == 1);
	CHECK(bob.counts.adopted == 0);
	CHECK(bob.copies.size() == 1);
	CHECK(bob.world.size() == 3);

	// The server keeps what it was told; a load, or someone joining later, makes no frame of it either.
	const auto save = bob.world;
	bob.Load(save);
	f.fake->Deliver(2, Protocol::Encode(Protocol::WorldRequest{ 0, 0 }));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();
	CHECK(bob.world.size() == 3);
	CHECK(bob.world.contains(98));
	CHECK(bob.counts.framesCleared == 1);
	CHECK(!bob.AnySpotDoubled());
	bob.Leave();
	CHECK(bob.world.contains(98));  // nor does the session's end take it
	JoinAs(f, 3, "Carol");
	auto carol = GameAt(100.0f);
	carol.Receive(Received(f, 3));
	carol.RunUntilIdle();
	REQUIRE(carol.world.size() == 1);
	CHECK(carol.world.begin()->second.base == WALL);
}

TEST("workshop apply: a power armor frame is never a workshop piece, though workshop mode moves it")
{
	CHECK(WorkshopApply::Shared(true, false));
	CHECK(!WorkshopApply::Shared(true, true));
	CHECK(!WorkshopApply::Shared(false, false));
}

TEST("workshop session: a wire's shape goes to the others with it, and to whoever joins later")
{
	constexpr std::uint32_t WIRE = 0x0001D971;
	Fixture                 f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	Received(f, 2);

	auto wire = Wall(0xFF000FCA, 150.0f);
	wire.base = WIRE;
	wire.wire = Protocol::WireShape{ { -62.7f, 24.0f, 37.8f }, 0.05f, 1.5f };
	f.fake->Deliver(1, Report(wire));
	auto moved = wire;  // one of its ends moved: the game strung it again, its middle and shape changed
	moved.position[0] = 170.0f;
	moved.wire->halfExtents[0] = 96.8f;
	f.fake->Deliver(1, Report(moved));

	const auto heard = [](const Packets& a_packets) {
		std::vector<Protocol::WorkshopItem> items;
		for (const auto& packet : a_packets) {
			if (Protocol::PeekType(packet) == MT::kWorkshopItem) {
				items.push_back(*Protocol::DecodeWorkshopItem(packet));
			} else if (Protocol::PeekType(packet) == MT::kWorkshopItems) {
				const auto batch = Protocol::DecodeWorkshopItems(packet);
				items.insert(items.end(), batch->begin(), batch->end());
			}
		}
		return items;
	};
	const auto bob = heard(Received(f, 2));
	REQUIRE(bob.size() == 2);
	CHECK(bob[0].wire == wire.wire);
	CHECK(bob[1].wire == moved.wire);

	JoinAs(f, 3, "Carol");
	const auto carol = heard(Received(f, 3));
	REQUIRE(carol.size() == 1);
	CHECK(carol[0].wire == moved.wire);
	CHECK(carol[0].position[0] == 170.0f);
}

TEST("workshop apply: only a container's contents are handed over when its copy goes, never an actor's")
{
	using WorkshopApply::Kind;
	CHECK(WorkshopApply::Rescues(Kind::kContainer, true, true));
	CHECK(!WorkshopApply::Rescues(Kind::kContainer, false, true));
	CHECK(!WorkshopApply::Rescues(Kind::kContainer, true, false));  // the player's own container: never emptied into their pockets
	CHECK(!WorkshopApply::Rescues(Kind::kActor, true, true));  // a turret's ammo, a robot's parts
	CHECK(!WorkshopApply::Rescues(Kind::kOther, true, true));
}

// ---- WorkshopMove's rules, alone ------------------------------------------------------------

TEST("workshop move: a report that changes nothing (within half a unit, a hundredth of a radian) moves nothing")
{
	WorkshopMove::Transform at{ { 100.0f, 200.0f, 50.0f }, { 0.0f, 0.0f, 0.001f }, 1.0f };
	auto                    to = at;
	to.position[0] += 0.3f;
	to.rotation[2] = 2.0f * std::numbers::pi_v<float> - 0.002f;  // the same heading, written a full turn on
	CHECK(WorkshopMove::HowToMove(at, to, std::pair{ 0, 0 }) == WorkshopMove::How::kStay);
	to.scale = 1.5f;  // only bigger
	CHECK(WorkshopMove::HowToMove(at, to, std::pair{ 0, 0 }) == WorkshopMove::How::kInPlace);
	to = at;
	to.rotation[0] = 0.5f;  // tilted
	CHECK(WorkshopMove::HowToMove(at, to, std::pair{ 0, 0 }) == WorkshopMove::How::kInPlace);
}

TEST("workshop move: a copy changes cells only by being made again, below zero too; an interior is all one cell")
{
	const WorkshopMove::Transform at{ { -10.0f, 100.0f, 0.0f }, {}, 1.0f };
	auto                          to = at;
	to.position[0] = -4000.0f;  // still cell -1
	CHECK(WorkshopMove::HowToMove(at, to, std::pair{ -1, 0 }) == WorkshopMove::How::kInPlace);
	to.position[0] = 10.0f;  // cell 0
	CHECK(WorkshopMove::HowToMove(at, to, std::pair{ -1, 0 }) == WorkshopMove::How::kRecreate);
	to.position[0] = -10.0f;
	to.position[1] = -10.0f;  // cell -1, -1
	CHECK(WorkshopMove::HowToMove(at, to, std::pair{ -1, 0 }) == WorkshopMove::How::kRecreate);
	to.position[0] = 90000.0f;
	CHECK(WorkshopMove::HowToMove(at, to, std::nullopt) == WorkshopMove::How::kInPlace);
}

TEST("workshop apply: a copy whose handle names nothing is found again under its ID only as the same object, made at runtime, not deleted")
{
	constexpr std::uint32_t COPY = 0xFF001098;
	CHECK(WorkshopApply::SameCopy(COPY, WALL, WALL, false));
	CHECK(!WorkshopApply::SameCopy(COPY, CRATE, WALL, false));  // the ID is another object's now
	CHECK(!WorkshopApply::SameCopy(COPY, WALL, WALL, true));    // deleted: going, not our copy any more
	CHECK(!WorkshopApply::SameCopy(COPY, 0, WALL, false));      // no reference (or base) under it
	CHECK(!WorkshopApply::SameCopy(0x0001F2A1, WALL, WALL, false));  // not made at runtime: none of ours
	CHECK(!WorkshopApply::SameCopy(COPY, 0, 0, false));         // kept without a base: never taken for anything
}

TEST("workshop session: a container of the player's own that stands where a friend's does is never taken for a copy, nor emptied into their pockets when the session ends")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.loaded.insert(WorkshopCells::Exterior(COMMONWEALTH, 4300.0f, 1000.0f));
	bob.Receive(Received(f, 2));

	// Bob's own crate, with his things in it, stands at the very spot where Alice builds hers, linked to no workbench of his
	// (so it passes for neither his piece nor a copy), without the keyword the copies carry.
	auto crate = Wall(0xFF000010, 500.0f);
	crate.base = CRATE;
	bob.world[77] = { CRATE, WorkshopMove::Of(crate), { 0, 0 }, 9 };
	f.fake->Deliver(1, Report(crate));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();

	REQUIRE(bob.copies.contains({ alice, crate.refId }));
	CHECK(bob.copies.at({ alice, crate.refId }) != 77);  // a copy of its own, beside his crate
	CHECK(bob.counts.adopted == 0);
	CHECK(bob.world.at(77).held == 9);

	bob.Leave();
	CHECK(bob.world.contains(77));  // his crate stays, with what he put in it
	CHECK(bob.world.at(77).held == 9);
	CHECK(bob.inventory == 0);  // nothing of his containers came to his pockets
}

TEST("workshop session: a copy of ours that holds items is taken over at its spot, stocked base or not, its contents kept in it, while a container with no copy keyword is left alone")
{
	constexpr std::uint32_t VENDOR = 0x0010C3D0;
	Fixture                 f;
	const auto              alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.stocked.insert(VENDOR);
	bob.kinds[VENDOR] = WorkshopApply::Kind::kContainer;
	bob.Receive(Received(f, 2));

	// A stocked copy of ours (keyword) holding his things at one spot, a full keyword-less container of Bob's at another, a plain crate copy of
	// ours that holds his things at a third.
	auto ours = Wall(0xFF000001, 300.0f);
	ours.base = VENDOR;
	auto his = Wall(0xFF000002, 600.0f);
	his.base = VENDOR;
	auto kept = Wall(0xFF000003, 900.0f);
	kept.base = CRATE;
	bob.Load({ { 91, { VENDOR, WorkshopMove::Of(ours), { 0, 0 }, 4, true } },
		{ 92, { VENDOR, WorkshopMove::Of(his), { 0, 0 }, 8 } },
		{ 93, { CRATE, WorkshopMove::Of(kept), { 0, 0 }, 3, true } } });
	f.fake->Deliver(1, Report(ours));
	f.fake->Deliver(1, Report(his));
	f.fake->Deliver(1, Report(kept));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();

	CHECK(bob.copies.at({ alice, ours.refId }) == 91);  // the stocked copy that holds his things is taken over, contents kept in it
	CHECK(bob.world.at(91).held == 4);
	CHECK(bob.world.contains(92));  // his own container stays, full
	CHECK(bob.world.at(92).held == 8);
	CHECK(bob.copies.at({ alice, kept.refId }) == 93);  // the crate copy that holds his things is taken over, contents kept in it
	CHECK(bob.world.at(93).held == 3);
	CHECK(bob.inventory == 0);  // nothing came into his pockets
}

TEST("workshop session: two copies of one crate at one spot after a load: the one kept takes what you kept in the other, nothing to your pockets")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Received(f, 1);
	auto bob = GameAt(100.0f);
	bob.Receive(Received(f, 2));

	// The rig: a host's restart left an earlier crate in the session, the next was built at the same spot; Bob's save holds
	// a copy of each there, the empty one first by its id, and his stash in the other.
	auto crate = Wall(0xFF000004, 1200.0f);
	crate.base = CRATE;
	bob.Load({ { 94, { CRATE, WorkshopMove::Of(crate), { 0, 0 }, 0, true } }, { 95, { CRATE, WorkshopMove::Of(crate), { 0, 0 }, 6, true } } });
	f.fake->Deliver(1, Report(crate));
	bob.Receive(Received(f, 2));
	bob.RunUntilIdle();

	REQUIRE(bob.copies.contains({ alice, crate.refId }));
	const auto kept = bob.copies.at({ alice, crate.refId });
	CHECK(bob.world.size() == 1);           // one crate at the spot
	CHECK(bob.world.at(kept).held == 6);    // his stash, in the one kept
	CHECK(bob.inventory == 0);              // none of it in his pockets
	CHECK(bob.counts.leftovers == 1);
}

namespace
{
	// A friend's game over a link failure, as far as its moves and scraps of the settlement's own pieces go: what the session
	// said last of each, its own reports kept, and when the session's building is all here again (WorkshopSync's Apply, Reset,
	// OnWelcome, OnCaughtUp and ResendEdits).
	struct Rejoiner
	{
		WorkshopResend::Heard        heard;
		WorkshopResend::Reports      reports;
		WorkshopResend::CatchUp      catchUp;
		SharedWorkshop::Requests     requests;
		std::uint32_t                us = 0;
		std::vector<std::uint32_t>   askedAgain;  // the pieces of the requests asked again at the last rejoin
		std::map<std::uint32_t, float> stands;  // where each piece of the world is in its world (none: scrapped)

		static WorkshopResend::Report Of(const Protocol::WorkshopItem& a_item) { return { a_item, UsedIds::Of(a_item.refId, 0) }; }

		void Take(const Packets& a_packets)
		{
			for (const auto& packet : a_packets) {
				if (packet.empty()) {
					continue;
				}
				std::vector<Protocol::WorkshopItem> items;
				if (Protocol::PeekType(packet) == MT::kWorkshopItem) {
					items.push_back(*Protocol::DecodeWorkshopItem(packet));
				} else if (Protocol::PeekType(packet) == MT::kWorkshopItems) {
					CHECK(!catchUp.Done(Clock::time_point{}));  // never after the list that says it is all here
					items = *Protocol::DecodeWorkshopItems(packet);
				} else if (Protocol::PeekType(packet) == MT::kDropList && Protocol::DecodeDropList(packet)->last) {
					catchUp.Told();
				}
				for (const auto& item : items) {
					const auto known = heard.Of(item.playerId, item.refId);
					heard.Note(item);
					if (reports.Arrived(item, known, us) == WorkshopResend::Newer::kOurs) {
						continue;
					}
					if (item.op == Protocol::WorkshopOp::kScrapped) {
						stands.erase(item.refId);
					} else {
						stands[item.refId] = item.position[0];
					}
				}
			}
		}

		// A scrap of a piece asked of the host's game: into a link that fails.
		void AskScrap(std::uint32_t a_ref)
		{
			const auto seq = requests.Open(Protocol::WorkshopRequestOp::kScrap, a_ref, BENCH, Clock::time_point{});
			REQUIRE(seq);
			Protocol::WorkshopRequest request;
			request.seq = *seq;
			request.op = Protocol::WorkshopRequestOp::kScrap;
			request.workshop = BENCH;
			request.target = a_ref;
			requests.Asked(*seq, request, heard.Of(0, a_ref));
			requests.LinkLost([](const auto&) { return false; });
		}

		// Back in the session as a_peer, its building taken, and what is ours to say sent.
		void Rejoin(Fixture& a_f, PeerId a_peer, std::uint64_t a_identity)
		{
			heard.Again();
			catchUp.Welcomed(Clock::time_point{});
			us = JoinAs(a_f, a_peer, "Bob", a_identity);
			Take(Received(a_f, a_peer));
			CHECK(!catchUp.Done(Clock::time_point{}));  // not before our record is answered
			a_f.fake->Deliver(a_peer, Protocol::Encode(Protocol::DropRecord{}));
			Take(Received(a_f, a_peer));
			REQUIRE(catchUp.Done(Clock::time_point{}));
			std::size_t dropped = 0;
			const auto  again = requests.ResendChecked(
				Clock::time_point{},
				[&](const SharedWorkshop::Pending& a_pending) {
					return heard.Unchanged(us, a_pending.known ? a_pending.known->playerId : 0, a_pending.asked->target, a_pending.known);
				},
				dropped);
			askedAgain.clear();
			for (const auto& [seq, request] : again) {
				askedAgain.push_back(request.target);
			}
			for (const auto& report : reports.Take()) {
				a_f.fake->Deliver(a_peer, Report(report.item));
			}
			Sync(a_f, a_peer);
		}
	};

	// Where the session has a piece for one who joins now: none if it is scrapped, or was never moved.
	std::optional<Protocol::WorkshopItem> KeptFor(Fixture& a_f, PeerId a_peer, std::uint32_t a_ref)
	{
		JoinAs(a_f, a_peer, "Carol");
		std::optional<Protocol::WorkshopItem> kept;
		for (const auto& packet : Received(a_f, a_peer)) {
			if (Protocol::PeekType(packet) == MT::kWorkshopItems) {
				const auto items = Protocol::DecodeWorkshopItems(packet);
				for (const auto& item : *items) {
					if (item.refId == a_ref) {
						CHECK(!kept);  // once
						kept = item;
					}
				}
			}
		}
		return kept;
	}

	constexpr std::uint32_t BED = 0x0001A2B3;  // a piece the settlement came with
}

TEST("workshop session: a move and a scrap a friend makes while their link is down reach everyone once they are back")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->Deliver(1, Report(Wall(BED, 100.0f)));
	f.fake->Deliver(1, Report(Wall(BED + 1, 200.0f)));
	Sync(f, 1);
	Rejoiner bob;
	bob.Take(Received(f, 2));
	REQUIRE(bob.stands.at(BED) == 100.0f);

	f.fake->Drop(2);
	bob.reports.Keep(Rejoiner::Of(Wall(BED, 500.0f)));
	bob.stands[BED] = 500.0f;
	bob.reports.Keep(Rejoiner::Of(Scrapped(Wall(BED + 1, 200.0f))));
	bob.stands.erase(BED + 1);
	bob.Rejoin(f, 3, 0xB0B);
	CHECK(bob.stands.at(BED) == 500.0f);    // the welcome's older move did not undo it
	CHECK(!bob.stands.contains(BED + 1));

	Rejoiner alice;
	alice.Take(Received(f, 1));
	CHECK(alice.stands[BED] == 500.0f);
	const auto bed = KeptFor(f, 4, BED);
	REQUIRE(bed);
	CHECK(bed->position[0] == 500.0f);
	const auto other = KeptFor(f, 5, BED + 1);
	REQUIRE(other);
	CHECK(other->op == Protocol::WorkshopOp::kScrapped);
}

TEST("workshop session: what the host moved or scrapped while a friend's link was down stands, and the friend's piece follows it")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob", 0xB0B);
	f.fake->Deliver(1, Report(Wall(BED, 100.0f)));
	Sync(f, 1);
	Rejoiner bob;
	bob.Take(Received(f, 2));
	f.fake->Drop(2);
	bob.reports.Keep(Rejoiner::Of(Wall(BED, 500.0f)));
	bob.reports.Keep(Rejoiner::Of(Wall(BED + 1, 600.0f)));
	bob.stands = { { BED, 500.0f }, { BED + 1, 600.0f } };
	f.fake->Deliver(1, Report(Wall(BED, 800.0f)));
	f.fake->Deliver(1, Report(Scrapped(Wall(BED + 1, 200.0f))));
	Sync(f, 1);
	bob.Rejoin(f, 3, 0xB0B);
	CHECK(bob.stands.at(BED) == 800.0f);
	CHECK(!bob.stands.contains(BED + 1));
	const auto bed = KeptFor(f, 4, BED);
	REQUIRE(bed);
	CHECK(bed->position[0] == 800.0f);
}

TEST("workshop session: a move that did reach the server before the link failed changes nothing sent again")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob", 0xB0B);
	const auto t0 = Clock::time_point{} + std::chrono::hours(1);
	Rejoiner   bob;
	bob.reports.Sent(Rejoiner::Of(Wall(BED, 500.0f)), t0);
	bob.stands[BED] = 500.0f;
	f.fake->Deliver(2, Report(Wall(BED, 500.0f)));
	f.fake->Deliver(2, Report(Scrapped(Wall(BED + 1, 200.0f))));
	bob.reports.Sent(Rejoiner::Of(Scrapped(Wall(BED + 1, 200.0f))), t0);
	Sync(f, 2);
	f.fake->Drop(2);
	bob.reports.LinkLost(t0 + std::chrono::seconds(20));
	Received(f, 1);
	bob.Rejoin(f, 3, 0xB0B);
	CHECK(bob.stands.at(BED) == 500.0f);
	Rejoiner alice;
	alice.stands[BED + 1] = 1.0f;
	alice.Take(Received(f, 1));
	CHECK(alice.stands.contains(BED + 1));  // the scrap is not told twice
	const auto bed = KeptFor(f, 4, BED);
	REQUIRE(bed);
	CHECK(bed->position[0] == 500.0f);
}

TEST("workshop session: a friend who moved a piece twice as the link failed keeps the last place, whether the first move arrived or was lost too")
{
	for (const bool hostsBefore : { true, false }) {  // moved by the host once before, or never by anyone
		for (const bool firstArrived : { true, false }) {
			Fixture f;
			JoinAs(f, 1, "Alice");
			JoinAs(f, 2, "Bob", 0xB0B);
			if (hostsBefore) {
				f.fake->Deliver(1, Report(Wall(BED, 100.0f)));
				Sync(f, 1);
			}
			const auto t0 = Clock::time_point{} + std::chrono::hours(1);
			Rejoiner   bob;
			bob.Take(Received(f, 2));
			bob.reports.Sent(Rejoiner::Of(Wall(BED, 300.0f)), t0);
			if (firstArrived) {
				f.fake->Deliver(2, Report(Wall(BED, 300.0f)));
				Sync(f, 2);
			}
			bob.reports.Sent(Rejoiner::Of(Wall(BED, 500.0f)), t0 + std::chrono::seconds(5));  // into the link as it fails
			bob.stands[BED] = 500.0f;
			f.fake->Drop(2);
			bob.reports.LinkLost(t0 + std::chrono::seconds(20));
			bob.Rejoin(f, 3, 0xB0B);
			CHECK(bob.stands.at(BED) == 500.0f);
			Rejoiner alice;
			alice.Take(Received(f, 1));
			CHECK(alice.stands[BED] == 500.0f);
			const auto bed = KeptFor(f, 4, BED);
			REQUIRE(bed);
			CHECK(bed->position[0] == 500.0f);
		}
	}
}

TEST("workshop session: a scrap a friend asked of a piece they had moved themselves is asked again, but not once the host moved it since")
{
	for (const bool firstArrived : { true, false }) {
		for (const bool hostMovedSince : { false, true }) {
			Fixture f;
			JoinAs(f, 1, "Alice");
			JoinAs(f, 2, "Bob", 0xB0B);
			f.fake->Deliver(1, Report(Wall(BED, 100.0f)));
			Sync(f, 1);
			Rejoiner bob;
			bob.Take(Received(f, 2));
			const auto t0 = Clock::time_point{} + std::chrono::hours(1);
			bob.reports.Sent(Rejoiner::Of(Wall(BED, 300.0f)), t0);
			if (firstArrived) {
				f.fake->Deliver(2, Report(Wall(BED, 300.0f)));
				Sync(f, 2);
			}
			bob.stands[BED] = 300.0f;
			f.fake->Drop(2);
			bob.reports.LinkLost(t0 + std::chrono::seconds(20));
			bob.AskScrap(BED);
			if (hostMovedSince) {
				f.fake->Deliver(1, Report(Wall(BED, 800.0f)));
				Sync(f, 1);
			}
			bob.Rejoin(f, 3, 0xB0B);
			CHECK(bob.askedAgain.size() == (hostMovedSince ? 0u : 1u));
			CHECK(bob.stands.at(BED) == (hostMovedSince ? 800.0f : 300.0f));
			const auto bed = KeptFor(f, 4, BED);
			REQUIRE(bed);
			CHECK(bed->position[0] == (hostMovedSince ? 800.0f : 300.0f));  // the host scraps it where it stands
		}
	}
}
