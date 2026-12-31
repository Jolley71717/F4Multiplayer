// Power armor frames shared as NPCs are (FrameShare.h, as NpcSync runs it): which of ours are offered and kept, when
// their states go, and where a friend's puts ours; and the claims played against a real server, as NpcSync's scan
// makes them (NpcClaims::Book), with the frame's states relayed from its owner only.

#include "ServerFixture.h"

#include "game/FrameShare.h"
#include "game/NpcClaims.h"

#include <limits>
#include <unordered_map>
#include <unordered_set>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Clock = std::chrono::steady_clock;
	using FrameShare::Move;
	using FrameShare::Ours;
	using FrameShare::Share;
	using FrameShare::Spot;
	using Reason = Protocol::ClaimReason;

	constexpr std::uint32_t COMMONWEALTH = 0x0000003C;
	constexpr std::uint32_t MUSEUM_SUIT = 0x0003F2B4;  // a frame reference every game has (placed by a plugin)
	constexpr std::uint32_t MADE_HERE = 0xFF000F96;    // one a game made (a dropped suit)
	constexpr std::uint32_t MUSEUM_CELL = 0x0001A2B3;

	constexpr Spot MUSEUM_ROOF{ 0, COMMONWEALTH, -18000.0f, 78000.0f, 1500.0f };
	constexpr Spot SANCTUARY_STATION{ 0, COMMONWEALTH, -80620.0f, 89560.0f, 3000.0f };

	// Ours standing in the station, loaded.
	constexpr Ours Standing()
	{
		return { .found = true, .frame = true, .loaded = true, .at = SANCTUARY_STATION, .heading = 1.0f };
	}

	// One player's game, as far as frames go: its id, what the server says of each frame, and its claims.
	struct Game
	{
		Fixture&                                         f;
		PeerId                                           peer;
		std::uint32_t                                    id = 0;
		bool                                             hosting = false;
		NpcClaims::Book                                  book;
		std::unordered_map<std::uint32_t, std::uint32_t> owners;
		std::unordered_set<std::uint32_t>                used;

		Game(Fixture& a_f, PeerId a_peer, std::string a_name, bool a_hosting) :
			f(a_f),
			peer(a_peer),
			hosting(a_hosting)
		{
			const auto welcome = f.Join(a_peer, Fixture::MakeHello(std::move(a_name)));
			REQUIRE(welcome);
			id = welcome->playerId;
			Pump(Clock::now());
		}

		[[nodiscard]] std::uint32_t OwnerOf(std::uint32_t a_ref) const
		{
			const auto it = owners.find(a_ref);
			return it == owners.end() ? 0 : it->second;
		}

		// What the server sent: the owners, applied as NpcSync::ApplyOwners does, and the frame states relayed.
		std::vector<Protocol::ActorState> Pump(Clock::time_point a_now)
		{
			std::vector<Protocol::ActorState> relayed;
			Sync(f, peer);
			for (const auto& packet : f.fake->Take(peer)) {
				if (packet.empty()) {
					continue;
				}
				if (Protocol::PeekType(packet) == MT::kActorOwners) {
					const auto batch = Protocol::DecodeOwners(packet);
					REQUIRE(batch);
					for (const auto& entry : *batch) {
						book.Answered(entry.refId, entry.playerId, id, a_now);
						if (entry.playerId == 0) {
							owners.erase(entry.refId);
						} else {
							owners[entry.refId] = entry.playerId;
						}
					}
				} else if (Protocol::PeekType(packet) == MT::kActorStatesRelay) {
					const auto states = Protocol::DecodeActorStates(packet);
					REQUIRE(states);
					relayed.insert(relayed.end(), states->begin(), states->end());
				}
			}
			return relayed;
		}

		// NpcSync::ScanFrames for one frame of ours at a_now. True if it claimed; the answer is then pumped in.
		bool Scan(std::uint32_t a_ref, const Ours& a_ours, Clock::time_point a_now)
		{
			const auto share = FrameShare::ChooseShare(a_ours);
			if (!FrameShare::Keeps(share) || OwnerOf(a_ref) == id || !FrameShare::Offers(share, hosting, used.contains(a_ref))) {
				book.Expire(a_now);
				return false;
			}
			const auto reason = book.Offer(a_ref, OwnerOf(a_ref), id, false, true, a_now);
			if (reason) {
				f.fake->Deliver(peer, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, *reason } }));
				Pump(a_now);
			}
			book.Expire(a_now);
			return reason.has_value();
		}

		// Its player got into or out of the frame (FrameShare::Used): a takeover claim when another game runs it.
		void Uses(std::uint32_t a_ref, Clock::time_point a_now)
		{
			used.insert(a_ref);
			if (const auto owner = OwnerOf(a_ref); owner != 0 && owner != id) {
				f.fake->Deliver(peer, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { a_ref, Reason::kInteract } }));
				book.Claimed(a_ref, Reason::kInteract, a_now);
				Pump(a_now);
			}
		}

		// Its game no longer has the frame (its reference is gone): released.
		void Releases(std::uint32_t a_ref)
		{
			f.fake->Deliver(peer, Protocol::EncodeRelease({ a_ref }));
			owners.erase(a_ref);
		}

		// Its game reports where the frame stands.
		void Reports(std::uint32_t a_ref, const Spot& a_at)
		{
			Protocol::ActorState state;
			state.refId = a_ref;
			state.cell = a_at.cell;
			state.worldspace = a_at.worldspace;
			state.x = a_at.x;
			state.y = a_at.y;
			state.z = a_at.z;
			f.fake->Deliver(peer, Protocol::Encode(std::vector<Protocol::ActorState>{ state }, MT::kActorStates));
		}
	};
}

TEST("frame share: a frame is ours to share standing loaded, worn by our player, or ours in a cell since unloaded")
{
	using FrameShare::ChooseShare;
	CHECK(ChooseShare(Standing()) == Share::kStands);
	auto ours = Standing();
	ours.wornHere = true;
	ours.off = true;  // the engine disables it while it is worn
	CHECK(ChooseShare(ours) == Share::kWorn);
	ours = Standing();
	ours.loaded = false;
	CHECK(ChooseShare(ours) == Share::kAway);
	// Not here, made here, not a frame, or disabled by something other than our player's wear: let go.
	CHECK(ChooseShare({}) == Share::kNo);
	ours = Standing();
	ours.found = false;
	CHECK(ChooseShare(ours) == Share::kNo);
	ours = Standing();
	ours.created = true;
	CHECK(ChooseShare(ours) == Share::kNo);
	ours = Standing();
	ours.frame = false;
	CHECK(ChooseShare(ours) == Share::kNo);
	ours = Standing();
	ours.off = true;
	CHECK(ChooseShare(ours) == Share::kNo);
	CHECK(FrameShare::Keeps(Share::kStands));
	CHECK(FrameShare::Keeps(Share::kWorn));
	CHECK(FrameShare::Keeps(Share::kAway));
	CHECK(!FrameShare::Keeps(Share::kNo));
}

TEST("frame share: a frame our game made is shared as a spawn wherever it is while it is our player's own, and from the host's game while it stands loaded")
{
	// SharesMade(ours, hosting, usedHere)
	const auto SharesMade = [](const FrameShare::Ours& a_ours, bool a_usedHere, bool a_hosting = true) { return FrameShare::SharesMade(a_ours, a_hosting, a_usedHere); };
	auto       made = Standing();
	made.created = true;
	CHECK(SharesMade(made, false));
	CHECK(SharesMade(made, true));
	// A joiner's game shares only its player's own: a stranger's frame its world made (an encounter's) is the host's
	// game's word, which has its own in that spot.
	CHECK(!SharesMade(made, false, false));
	CHECK(SharesMade(made, true, false));
	// In a cell since unloaded: only our player's own (their suit parked at home while they roam).
	made.loaded = false;
	CHECK(!SharesMade(made, false));
	CHECK(SharesMade(made, true));
	CHECK(SharesMade(made, true, false));
	// Somebody is in it (the engine disables a worn frame): the copies go, and the wearer's stand-in shows it.
	made = Standing();
	made.created = true;
	made.wornHere = true;
	made.off = true;
	CHECK(!SharesMade(made, true));
	made.wornHere = false;
	CHECK(!SharesMade(made, true));  // disabled by something else
	made.off = false;
	made.inUse = true;
	CHECK(!SharesMade(made, true));
	// A copy the session placed here (a friend's own frame, or their stand-in's) is never sent back.
	made = Standing();
	made.created = true;
	made.copy = true;
	CHECK(!SharesMade(made, true));
	// Nor a copy an older version's workshop sync left in the save (Ghost): it goes. One with pieces in it is the
	// player's own by now, and is shared as any of theirs.
	made = Standing();
	made.created = true;
	made.marked = true;
	CHECK(!SharesMade(made, true));
	CHECK(!SharesMade(made, false));
	made.holdsItems = true;
	CHECK(SharesMade(made, true));
	CHECK(SharesMade(made, false));
	// A pre-placed one goes by its own id (ChooseShare), and what is gone or no frame is nothing to share.
	CHECK(!SharesMade(Standing(), true));
	made = Standing();
	made.created = true;
	made.found = false;
	CHECK(!SharesMade(made, true));
	made.found = true;
	made.frame = false;
	CHECK(!SharesMade(made, true));
	// 12 was all until 0.36; now 64 have a place, and how many more wait is known.
	for (const std::size_t frames : { 0u, 12u, 13u, 64u, 65u, 70u }) {
		FrameShare::Places places;
		std::size_t        placed = 0;
		for (std::size_t i = 0; i < frames; ++i) {
			placed += places.Take();
		}
		CHECK(placed == (std::min)(frames, std::size_t{ 64 }));
		CHECK(places.Waiting() == frames - placed);
	}
}

TEST("frame share: a copy an older version's workshop sync left in the save is told by its keyword, and goes only while it is empty and nobody's")
{
	using FrameShare::Ghost;
	// The 0.9.1 leftover: a frame made at runtime, carrying the keyword every workshop copy gets, empty, standing loaded.
	auto ghost = Standing();
	ghost.created = true;
	ghost.marked = true;
	CHECK(Ghost(ghost));
	// Without the keyword nothing tells it from a frame the game made (a raider's, stripped): it stays.
	auto plain = ghost;
	plain.marked = false;
	CHECK(!Ghost(plain));
	// A pre-placed frame is never one (the keyword cannot reach it), nor anything that is no frame, nor one gone.
	auto facts = ghost;
	facts.created = false;
	CHECK(!Ghost(facts));
	facts = ghost;
	facts.frame = false;
	CHECK(!Ghost(facts));
	facts = ghost;
	facts.found = false;
	CHECK(!Ghost(facts));
	// Pieces in it: a player fitted it out, or it is their own suit an older version took over. Deleting it would lose them.
	facts = ghost;
	facts.holdsItems = true;
	CHECK(!Ghost(facts));
	// Our player's own: in it (disabled by the engine), or got out of it last. Using a ghost makes it theirs.
	facts = ghost;
	facts.wornHere = true;
	facts.off = true;
	CHECK(!Ghost(facts));
	facts = ghost;
	facts.lastUsed = true;
	CHECK(!Ghost(facts));
	// Or ever used: the engine gives a frame its wearer's ownership as they get in, which the last-used one alone misses
	// (one they got out of before the next, or a frame they docked in a station and left for another).
	facts = ghost;
	facts.owned = true;
	CHECK(!Ghost(facts));
	// Someone else in it, a quest holding it, disabled by anything, a copy the session placed this run: left alone.
	facts = ghost;
	facts.inUse = true;
	CHECK(!Ghost(facts));
	facts = ghost;
	facts.quest = true;
	CHECK(!Ghost(facts));
	facts = ghost;
	facts.off = true;
	CHECK(!Ghost(facts));
	facts = ghost;
	facts.copy = true;
	CHECK(!Ghost(facts));
	// Not loaded: deleting a reference whose 3D is still coming crashes the loader; the walk finds loaded ones.
	facts = ghost;
	facts.loaded = false;
	CHECK(!Ghost(facts));
	// Our own frame stands for a friend's at the same spot within less than any two frames can stand apart, and farther
	// than the owner's physics nudges one; a copy is moved in place up to the nudge limit.
	static_assert(FrameShare::SAME_SPOT > FrameShare::MOVED);
	static_assert(FrameShare::SAME_SPOT < FrameShare::NUDGE_LIMIT);
}

TEST("frame share: the host offers every frame standing in its loaded cells, a joiner only one its player used")
{
	using FrameShare::Offers;
	CHECK(Offers(Share::kStands, true, false));
	CHECK(!Offers(Share::kStands, false, false));
	// Used here: offered by anyone, wherever it is now (worn, or in a cell since unloaded).
	CHECK(Offers(Share::kStands, false, true));
	CHECK(Offers(Share::kWorn, false, true));
	CHECK(Offers(Share::kAway, false, true));
	CHECK(Offers(Share::kWorn, true, true));
	// The host's game offers only what stands in its loaded cells: one away, or worn without having been used
	// (never: wearing is a use), is not found by its walk.
	CHECK(!Offers(Share::kAway, true, false));
	CHECK(!Offers(Share::kWorn, true, false));
	CHECK(!Offers(Share::kNo, true, true));
}

TEST("frame share: getting into or out of a frame is a use of it; otherwise the last used one")
{
	using FrameShare::Used;
	// As the session begins: not in one, the last used one is ours to offer.
	CHECK(Used(0, 0, MUSEUM_SUIT) == MUSEUM_SUIT);
	CHECK(Used(0, 0, 0) == 0);
	// Getting in, and out.
	CHECK(Used(0, MUSEUM_SUIT, MUSEUM_SUIT) == MUSEUM_SUIT);
	CHECK(Used(MUSEUM_SUIT, 0, MUSEUM_SUIT) == MUSEUM_SUIT);
	// Still in it: the one we are in (the last used one too).
	CHECK(Used(MUSEUM_SUIT, MUSEUM_SUIT, MUSEUM_SUIT) == MUSEUM_SUIT);
	// Joined while already in one.
	CHECK(Used(0, MUSEUM_SUIT, 0) == MUSEUM_SUIT);
}

TEST("frame share: a frame's state goes once a second, and at once when it moved or turned")
{
	using FrameShare::Due;
	using FrameShare::Moved;
	CHECK(Due(true, 0ms));
	CHECK(!Due(false, 999ms));
	CHECK(Due(false, FrameShare::STATE_INTERVAL));
	// Never sent, moved past a unit, turned past a hundredth of a turn, or in another place: news.
	CHECK(Moved(false, {}, 0.0f, SANCTUARY_STATION, 1.0f));
	CHECK(!Moved(true, SANCTUARY_STATION, 1.0f, SANCTUARY_STATION, 1.0f));
	auto nudged = SANCTUARY_STATION;
	nudged.x += 0.5f;
	CHECK(!Moved(true, SANCTUARY_STATION, 1.0f, nudged, 1.01f));
	nudged.x += 1.0f;
	CHECK(Moved(true, SANCTUARY_STATION, 1.0f, nudged, 1.0f));
	CHECK(Moved(true, SANCTUARY_STATION, 1.0f, SANCTUARY_STATION, 1.1f));
	CHECK(Moved(true, SANCTUARY_STATION, 6.28f, SANCTUARY_STATION, 0.0f) == false);  // a full turn round: the same way
	CHECK(Moved(true, SANCTUARY_STATION, 1.0f, { MUSEUM_CELL, 0, SANCTUARY_STATION.x, SANCTUARY_STATION.y, SANCTUARY_STATION.z }, 1.0f));
}

TEST("frame share: ours is moved to where its owner's game has it: in place when near, through the console when far, unloaded or elsewhere")
{
	using FrameShare::Decide;
	// The 2026-10-12 report: the host's suit in a Sanctuary station, the joiner's copy of that reference still on
	// the museum roof, in the same world but in a cell the joiner has not loaded.
	Ours ours{ .found = true, .frame = true, .loaded = false, .at = MUSEUM_ROOF };
	CHECK(Decide(ours, SANCTUARY_STATION, 1.0f, true) == Move::kBring);
	// Loaded far off in the same world (the joiner stands between the two): brought too.
	ours.loaded = true;
	CHECK(Decide(ours, SANCTUARY_STATION, 1.0f, true) == Move::kBring);
	// Loaded near (the frame they got out of, enabled some units from where they got in): moved in place.
	auto near = Standing();
	near.at.x += 76.0f;
	CHECK(Decide(near, SANCTUARY_STATION, 1.0f, true) == Move::kNudge);
	near.at.x = SANCTUARY_STATION.x + FrameShare::NUDGE_LIMIT;
	CHECK(Decide(near, SANCTUARY_STATION, 1.0f, true) == Move::kNudge);
	near.at.x += 1.0f;
	CHECK(Decide(near, SANCTUARY_STATION, 1.0f, true) == Move::kBring);
	// There already: nothing, in or out of our sight. Turned: moved in place.
	CHECK(Decide(Standing(), SANCTUARY_STATION, 1.0f, true) == Move::kThere);
	CHECK(Decide(Standing(), SANCTUARY_STATION, 1.0f, false) == Move::kThere);
	CHECK(Decide(Standing(), SANCTUARY_STATION, 1.5f, true) == Move::kNudge);
	// In another place (theirs stands in an interior), in view (we are in that interior): brought.
	const Spot inside{ MUSEUM_CELL, 0, 100.0f, 200.0f, 0.0f };
	CHECK(Decide(Standing(), inside, 1.0f, true) == Move::kBring);
	// Out of our sight: left where it is, whatever it would take.
	CHECK(Decide(ours, SANCTUARY_STATION, 1.0f, false) == Move::kOutOfView);
	CHECK(Decide(near, SANCTUARY_STATION, 1.0f, false) == Move::kOutOfView);
	// Not ours to move: none here, another kind of reference, disabled (our player wears it), a quest's, in use.
	CHECK(Decide({}, SANCTUARY_STATION, 1.0f, true) == Move::kMissing);
	auto facts = Standing();
	facts.created = true;
	CHECK(Decide(facts, SANCTUARY_STATION, 1.0f, true) == Move::kMissing);
	facts = Standing();
	facts.frame = false;
	CHECK(Decide(facts, SANCTUARY_STATION, 1.0f, true) == Move::kNotFrame);
	facts = ours;
	facts.off = true;
	CHECK(Decide(facts, SANCTUARY_STATION, 1.0f, true) == Move::kOff);
	facts = ours;
	facts.quest = true;
	CHECK(Decide(facts, SANCTUARY_STATION, 1.0f, true) == Move::kQuest);
	facts = ours;
	facts.inUse = true;
	CHECK(Decide(facts, SANCTUARY_STATION, 1.0f, true) == Move::kInUse);
}

TEST("frame share: our player's own suit never moves on another game's word, wherever theirs stands")
{
	auto suit = Standing();
	suit.mine = true;
	CHECK(Decide(suit, MUSEUM_ROOF, 1.0f, true) == Move::kOwnSuit);
	CHECK(Decide(suit, MUSEUM_ROOF, 1.0f, false) == Move::kOwnSuit);
	CHECK(Decide(suit, SANCTUARY_STATION, 1.0f, true) == Move::kOwnSuit);
	suit.off = true;
	CHECK(Decide(suit, MUSEUM_ROOF, 1.0f, true) == Move::kOwnSuit);
}

TEST("frame share: ours is not drawn only while a friend's copy stands on it and nobody here ever touched it")
{
	using FrameShare::Double;
	using FrameShare::Hides;
	using FrameShare::KeepsSpot;
	const Double untouched{ .ours = Standing(), .changed = false };
	const auto   off = [](float a_x) {
		auto at = SANCTUARY_STATION;
		at.x += a_x;
		return at;
	};
	CHECK(Hides(untouched, SANCTUARY_STATION));
	CHECK(Hides(untouched, off(FrameShare::SAME_SPOT - 1.0f)));
	CHECK(!Hides(untouched, off(FrameShare::SAME_SPOT + 1.0f)));
	CHECK(!Hides(untouched, std::nullopt));  // no copy stands: ours is drawn
	CHECK(!Hides(untouched, MUSEUM_ROOF));
	CHECK(!KeepsSpot(untouched, SANCTUARY_STATION));  // the copy may be placed, and ours goes out of sight

	// Each reason to leave ours alone, by itself: it stays drawn, and keeps the copy from being placed in it.
	const auto kept = [&](auto a_with) {
		auto one = untouched;
		a_with(one);
		CHECK(!Hides(one, SANCTUARY_STATION));
		CHECK(KeepsSpot(one, SANCTUARY_STATION));
		CHECK(!KeepsSpot(one, MUSEUM_ROOF));
	};
	kept([](Double& a_one) { a_one.ours.mine = true; });
	kept([](Double& a_one) { a_one.ours.owned = true; });
	kept([](Double& a_one) { a_one.ours.quest = true; });
	kept([](Double& a_one) { a_one.ours.lastUsed = true; });
	kept([](Double& a_one) { a_one.ours.wornHere = true; });
	kept([](Double& a_one) { a_one.ours.inUse = true; });
	kept([](Double& a_one) { a_one.usedHere = true; });
	kept([](Double& a_one) { a_one.lent = true; });
	kept([](Double& a_one) { a_one.changed = true; });
	kept([](Double& a_one) { a_one.parented = true; });

	auto gone = untouched;
	gone.ours.off = true;
	CHECK(!Hides(gone, SANCTUARY_STATION));
	CHECK(!KeepsSpot(gone, SANCTUARY_STATION));  // nothing stands there
	CHECK(!KeepsSpot({}, SANCTUARY_STATION));
}

TEST("frame share: the grid cell of a spot outdoors counts from the cell's lower edge, below zero too")
{
	using FrameShare::CellIndex;
	using FrameShare::CELL_SIZE;
	// The 0.10.0 rc soak: a frame given back at (-71366,93990) stood in a cell the player at (-73700,94480) was not in.
	CHECK(CellIndex(-71366.0f) == -18);
	CHECK(CellIndex(-73700.0f) == -18);
	CHECK(CellIndex(93990.0f) == 22);
	CHECK(CellIndex(94480.0f) == 23);
	CHECK(CellIndex(0.0f) == 0);
	CHECK(CellIndex(-0.5f) == -1);
	CHECK(CellIndex(CELL_SIZE - 0.5f) == 0);
	CHECK(CellIndex(CELL_SIZE) == 1);
	CHECK(CellIndex(-CELL_SIZE) == -1);
	CHECK(CellIndex(-CELL_SIZE - 0.5f) == -2);
	CHECK(CellIndex(std::numeric_limits<float>::quiet_NaN()) == 0);
	CHECK(CellIndex(std::numeric_limits<float>::infinity()) == 0);
}

TEST("frame share: a frame is moved in place only within the cell it is kept in, and brought over a cell's edge")
{
	using FrameShare::Decide;
	using FrameShare::KeepsCell;
	// Kept in the cell the station is in (-20, 21).
	auto ours = Standing();
	ours.grid = std::pair{ -20, 21 };
	CHECK(KeepsCell(ours, SANCTUARY_STATION));
	CHECK(Decide(ours, SANCTUARY_STATION, 1.5f, true) == Move::kNudge);
	// A little way off, in the same cell: moved in place.
	auto there = SANCTUARY_STATION;
	there.x += 100.0f;
	CHECK(KeepsCell(ours, there));
	CHECK(Decide(ours, there, 1.0f, true) == Move::kNudge);
	// As near, but past the cell's edge (x -77824 starts cell -19): brought, so it is kept in that cell and loads,
	// unloads and saves with it. Moved in place it would stay kept in the cell it left.
	ours.at.x = -77900.0f;
	there.x = -77700.0f;
	CHECK(RemoteEdits::Within(RemoteEdits::Distance(ours.at, there), FrameShare::NUDGE_LIMIT));
	CHECK(!KeepsCell(ours, there));
	CHECK(Decide(ours, there, 1.0f, true) == Move::kBring);
	there.y = 21.0f * FrameShare::CELL_SIZE - 10.0f;  // and past the y edge too
	CHECK(!KeepsCell(ours, there));
	// Already standing outside the cell it is kept in (left so by an older version): brought into the right one.
	ours.at = SANCTUARY_STATION;
	ours.grid = std::pair{ -19, 21 };
	CHECK(Decide(ours, SANCTUARY_STATION, 1.0f, true) == Move::kThere);  // there already: nothing to move
	CHECK(Decide(ours, SANCTUARY_STATION, 1.5f, true) == Move::kBring);
	// Its cell not known (indoors, or the engine said none): moved in place as before.
	ours.grid.reset();
	CHECK(KeepsCell(ours, there));
	there.x = SANCTUARY_STATION.x + 100.0f;
	there.y = SANCTUARY_STATION.y;
	CHECK(Decide(ours, there, 1.0f, true) == Move::kNudge);
	// Indoors: the same interior.
	const Spot inside{ MUSEUM_CELL, 0, 100.0f, 200.0f, 0.0f };
	Ours in{ .found = true, .frame = true, .loaded = true, .at = inside };
	CHECK(KeepsCell(in, Spot{ MUSEUM_CELL, 0, 150.0f, 200.0f, 0.0f }));
	CHECK(!KeepsCell(in, Spot{ MUSEUM_CELL + 1, 0, 150.0f, 200.0f, 0.0f }));
	CHECK(Decide(in, Spot{ MUSEUM_CELL, 0, 150.0f, 200.0f, 0.0f }, 0.0f, true) == Move::kNudge);
}

TEST("frame share: a frame another game runs that leans here is stood up in place, even at their spot and heading")
{
	using FrameShare::Decide;
	using FrameShare::Upright;
	// A console move (moveto player) turns ours as our player is, their look down too: it leans past what the engine
	// lets anyone get into, and the owner's game sends no tilt.
	auto leaning = Standing();
	leaning.upright = false;
	CHECK(Decide(leaning, SANCTUARY_STATION, 1.0f, true) == Move::kNudge);
	// Upright at their spot and heading: there.
	CHECK(Decide(Standing(), SANCTUARY_STATION, 1.0f, true) == Move::kThere);
	// Out of our sight, or not loaded: left as it is, or brought.
	CHECK(Decide(leaning, SANCTUARY_STATION, 1.0f, false) == Move::kOutOfView);
	leaning.loaded = false;
	CHECK(Decide(leaning, SANCTUARY_STATION, 1.0f, true) == Move::kBring);
	// Upright: within a hundredth of a turn of no tilt either way; a look down of 0.5 radians is not, nor an angle
	// that is not a number.
	CHECK(Upright(0.0f, 0.0f));
	CHECK(Upright(-FrameShare::TURNED, FrameShare::TURNED));
	CHECK(!Upright(0.5f, 0.0f));
	CHECK(!Upright(0.0f, -0.2f));
	CHECK(!Upright(std::numeric_limits<float>::quiet_NaN(), 0.0f));
}

TEST("frame share: the host's game runs a frame nobody used, and only its word on where it stands reaches the others")
{
	Fixture    f;
	Game       host{ f, 1, "Host", true };
	Game       joiner{ f, 2, "Joiner", false };
	const auto t0 = Clock::now();

	// Both have the museum's suit loaded (the host's in a station at Sanctuary, the joiner's on the museum roof): the
	// host's scan offers it, the joiner's does not.
	CHECK(!joiner.Scan(MUSEUM_SUIT, Standing(), t0));
	REQUIRE(host.Scan(MUSEUM_SUIT, Standing(), t0));
	CHECK(host.OwnerOf(MUSEUM_SUIT) == host.id);
	joiner.Pump(t0);
	CHECK(joiner.OwnerOf(MUSEUM_SUIT) == host.id);
	CHECK(!joiner.Scan(MUSEUM_SUIT, Standing(), t0 + 250ms));

	// The host's state for it is relayed to the joiner; the joiner's for the same frame goes nowhere.
	host.Reports(MUSEUM_SUIT, SANCTUARY_STATION);
	joiner.Reports(MUSEUM_SUIT, MUSEUM_ROOF);
	const auto toJoiner = joiner.Pump(t0 + 1s);
	REQUIRE(toJoiner.size() == 1);
	CHECK(toJoiner[0].refId == MUSEUM_SUIT);
	CHECK(toJoiner[0].x == SANCTUARY_STATION.x);
	CHECK(toJoiner[0].y == SANCTUARY_STATION.y);
	CHECK(host.Pump(t0 + 1s).empty());

	// A frame one game made is no reference of the others': never offered.
	CHECK(!joiner.Scan(MADE_HERE, Ours{ .found = true, .created = true, .frame = true, .loaded = true }, t0 + 1s));
	host.Scan(MADE_HERE, Ours{ .found = true, .created = true, .frame = true, .loaded = true }, t0 + 1s);
	CHECK(host.OwnerOf(MADE_HERE) == 0);
}

TEST("frame share: the last player to use a frame runs it")
{
	Fixture    f;
	Game       host{ f, 1, "Host", true };
	Game       joiner{ f, 2, "Joiner", false };
	const auto t0 = Clock::now();
	REQUIRE(host.Scan(MUSEUM_SUIT, Standing(), t0));
	joiner.Pump(t0);
	CHECK(joiner.OwnerOf(MUSEUM_SUIT) == host.id);

	// The joiner gets into their copy of it: a takeover, refused while the host's claim is moments old (the server's
	// cooldown, as for an NPC two players fight), and told who runs it.
	joiner.Uses(MUSEUM_SUIT, t0 + 1s);
	CHECK(joiner.OwnerOf(MUSEUM_SUIT) == host.id);

	// The host walks away from it (its cell unloads, and it never used it): released, and the joiner's game, which
	// used it, offers it on its next scan and has it from then on, wherever it stands.
	host.Releases(MUSEUM_SUIT);
	Sync(f, host.peer);
	joiner.Pump(t0 + 3s);
	CHECK(joiner.OwnerOf(MUSEUM_SUIT) == 0);
	auto worn = Standing();
	worn.wornHere = true;
	worn.off = true;
	REQUIRE(joiner.Scan(MUSEUM_SUIT, worn, t0 + 4s));
	CHECK(joiner.OwnerOf(MUSEUM_SUIT) == joiner.id);
	host.Pump(t0 + 4s);
	CHECK(host.OwnerOf(MUSEUM_SUIT) == joiner.id);
	// Out of it, the joiner's game says where it stands, and the host's game hears.
	joiner.Reports(MUSEUM_SUIT, SANCTUARY_STATION);
	const auto toHost = host.Pump(t0 + 5s);
	REQUIRE(toHost.size() == 1);
	CHECK(toHost[0].refId == MUSEUM_SUIT);
	CHECK(toHost[0].x == SANCTUARY_STATION.x);
	// The host's scan, with the frame standing in its cells again, leaves it to the joiner's game.
	CHECK(!host.Scan(MUSEUM_SUIT, Standing(), t0 + 5s));
	CHECK(host.OwnerOf(MUSEUM_SUIT) == joiner.id);
}

TEST("frame share: a frame our game made and lent to a friend is shared for as long as the loan lasts")
{
	// A joiner's suit parked where its cell has since unloaded, lent: still shared, so every copy keeps the spawn id the
	// borrower's status names.
	auto made = Standing();
	made.created = true;
	made.loaded = false;
	CHECK(!FrameShare::SharesMade(made, false, false));
	CHECK(FrameShare::SharesMade(made, false, false, true));
	CHECK(FrameShare::SharesMade(made, true, false, true));
	// Not when it is gone, no frame, a copy, or somebody here is in it: the loan cannot hold it then.
	made.inUse = true;
	CHECK(!FrameShare::SharesMade(made, false, true, true));
	made.inUse = false;
	made.copy = true;
	CHECK(!FrameShare::SharesMade(made, false, true, true));
	made.copy = false;
	made.found = false;
	CHECK(!FrameShare::SharesMade(made, false, true, true));
}

TEST("frame share: a frame lent to a friend is never cleared as an older version's copy, nor stands for a friend's at its spot")
{
	using FrameShare::Ghost;
	using FrameShare::StandsFor;
	// The rules a 0.9.1 leftover is cleared by, but lent: the friend wears it and its pieces come back to it.
	auto lent = Standing();
	lent.created = true;
	lent.marked = true;
	CHECK(Ghost(lent));
	CHECK(!Ghost(lent, true));
	// Shared for the loan instead, as any lent frame is (every copy keeps its spawn id).
	CHECK(!FrameShare::SharesMade(lent, true, false));
	CHECK(FrameShare::SharesMade(lent, true, false, true));
	CHECK(FrameShare::SharesMade(lent, false, false, true));

	// Our own frame at a friend's frame's spot stands for it (a shared past): one of ours standing there, unlent.
	auto ours = Standing();
	ours.created = true;
	CHECK(StandsFor(ours, false));
	// Lent, it is hidden here while the friend wears it and goes where they get out: it stands for nothing, so the
	// friend's frame at that spot gets its copy in our game for the loan.
	CHECK(!StandsFor(ours, true));
	// A copy the session placed, or a leftover that goes, never stands for one either.
	auto copy = ours;
	copy.copy = true;
	CHECK(!StandsFor(copy, false));
	auto ghost = ours;
	ghost.marked = true;
	CHECK(!StandsFor(ghost, false));
	ghost.holdsItems = true;  // fitted out: the player's own, and no leftover
	CHECK(StandsFor(ghost, false));
	CHECK(!StandsFor(ghost, true));
}

TEST("frame share: our copy of a friend's frame lent to us is never ours to share, to clear, or to stand for theirs, the one a loaded save was made in too")
{
	using FrameShare::Copy;
	using FrameShare::Ghost;
	using FrameShare::StandsFor;
	// What tells a copy from ours: one the session placed, or the one lent to us. Nothing else makes one a copy.
	CHECK(!Copy(Standing()));
	auto placed = Standing();
	placed.copy = true;
	CHECK(Copy(placed));
	auto borrowed = Standing();
	borrowed.borrowed = true;
	CHECK(Copy(borrowed));

	// The 0.10.0-rc1 soak: a save made in a borrowed frame, loaded. The load leaves the session's books without our copy
	// (no spawn of the owner's under it, nothing SaveGuard placed), so to the engine it is a frame our game made, and our
	// player is in it. Only the loan knows it (borrowed), from the load until the clean-up after it removes it.
	auto loaded = Standing();
	loaded.created = true;
	loaded.borrowed = true;
	loaded.holdsItems = true;  // the owner's lent pieces and core, named copies the clean-up takes back
	loaded.owned = true;       // the engine gave it our player's ownership as they got in
	// Worn as the load ends: shared by no rule (the engine disables a worn frame).
	loaded.wornHere = true;
	loaded.off = true;
	loaded.lastUsed = true;
	for (const bool hosting : { false, true }) {
		for (const bool usedHere : { false, true }) {
			for (const bool lent : { false, true }) {
				CHECK(!FrameShare::SharesMade(loaded, hosting, usedHere, lent));
			}
		}
	}
	// Sent out: it stands again, enabled and loaded, the frame our player got out of last, in the seconds until the
	// clean-up gathers the lent items and removes it. Ours by every other fact (used here, standing loaded in the host's
	// cells), and shared then before: each friend's game placed a copy, and the owner pressing E on theirs was lent the
	// owner's own pieces from it. A copy now: shared by no rule, whoever hosts and however our player used it.
	loaded.wornHere = false;
	loaded.off = false;
	for (const bool hosting : { false, true }) {
		for (const bool usedHere : { false, true }) {
			for (const bool lent : { false, true }) {
				CHECK(!FrameShare::SharesMade(loaded, hosting, usedHere, lent));
			}
		}
	}
	// Nor in a cell since unloaded (our player walked off before the clean-up was due).
	loaded.loaded = false;
	CHECK(!FrameShare::SharesMade(loaded, true, true));
	loaded.loaded = true;
	// It stands for no friend's frame at its spot (the owner's, given back where our player got in): that copy goes by the
	// clean-up's own rule (FrameLoans::KeepsClear) and stands there again once our player is out.
	CHECK(!StandsFor(loaded, false));
	// Nor is it cleared as an older version's leftover: the clean-up gathers the lent items from it first.
	auto marked = loaded;
	marked.holdsItems = false;
	marked.owned = false;
	marked.lastUsed = false;
	marked.marked = true;
	CHECK(!Ghost(marked));
	marked.borrowed = false;
	CHECK(Ghost(marked));  // the rule the loan's fact keeps it from

	// The same frame with the loan's fact gone, which only the clean-up's end does (it is buried then: disabled, then
	// deleted), would be ours by every rule: the fact is what keeps it from being shared.
	auto unknown = loaded;
	unknown.borrowed = false;
	CHECK(FrameShare::SharesMade(unknown, false, true));
	CHECK(FrameShare::SharesMade(unknown, true, false));
	auto buried = unknown;
	buried.off = true;
	CHECK(!FrameShare::SharesMade(buried, true, true));
	buried.found = false;
	CHECK(!FrameShare::SharesMade(buried, true, true));

	// During a live loan the copy our player wears or just got out of is a copy as well, whatever the spawn book says.
	auto live = Standing();
	live.created = true;
	live.borrowed = true;
	live.lastUsed = true;
	CHECK(!FrameShare::SharesMade(live, true, true));
	CHECK(!StandsFor(live, false));
}
