// A game that loads tells its friends first (LoadingNotice.h, Protocol::Loading, 0.33.0): the sender's once-per-move
// rule, the friend's book of who is loading, the stops it makes (no hand-off, NPC copies held still), the wire, and the
// server passing it on as the sender's.

#include "ServerFixture.h"

#include "game/FriendlyHandOff.h"
#include "game/LoadingNotice.h"
#include "game/NpcPlace.h"
#include "game/PauseHandOff.h"

#include <string_view>

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using Clock = std::chrono::steady_clock;
	using LoadingNotice::Queued;
	namespace Kind = Protocol::LoadingKind;

	constexpr std::uint32_t COMMONWEALTH = 0x0000003C;
	const Clock::time_point T0{ std::chrono::seconds{ 1000 } };

	Queued Door()
	{
		return { .valid = true, .door = true };
	}

	Queued Travel()
	{
		return { .valid = true, .marker = true };
	}

	RemoteEdits::Spot Outside(float a_x, float a_y = 0.0f)
	{
		return { 0, COMMONWEALTH, a_x, a_y, 0.0f };
	}
}

// ---- the loading game --------------------------------------------------------------------

TEST("loading notice: a queued move's kind is the door's, the map marker's, or another move's")
{
	CHECK(LoadingNotice::KindOf(Door()) == Kind::kDoor);
	CHECK(LoadingNotice::KindOf(Travel()) == Kind::kFastTravel);
	CHECK(LoadingNotice::KindOf({ .valid = true }) == Kind::kOther);  // a coc, a script's move
	CHECK((LoadingNotice::KindOf({ .valid = true, .door = true, .marker = true }) == Kind::kDoor));
	// A door's Activate that queued the move on its instant path, which leaves walkThroughDoor empty (Diamond City's door on
	// the rig): a door's all the same.
	CHECK((LoadingNotice::KindOf({ .valid = true, .byDoor = true }) == Kind::kDoor));
}

TEST("loading notice: a queued move is told once, in the frame the engine makes it")
{
	LoadingNotice::Sender sender;
	CHECK(!sender.Frame({}));  // nothing queued
	const auto told = sender.Frame(Door());
	REQUIRE(told);
	CHECK(*told == Kind::kDoor);
	CHECK(!sender.Frame(Door()));  // still queued next frame (the job had not run yet): not told again
	CHECK(!sender.Frame({}));      // the engine made it: the queue is empty
	const auto next = sender.Frame(Travel());  // a new move
	REQUIRE(next);
	CHECK(*next == Kind::kFastTravel);
}

TEST("loading notice: a move the engine leaves queued under a message box is told once it goes")
{
	LoadingNotice::Sender sender;
	auto boxed = Door();
	boxed.messageBox = true;
	CHECK(!LoadingNotice::MovesNow(boxed));
	CHECK(!sender.Frame(boxed));
	CHECK(!sender.Frame(boxed));  // our states go on meanwhile: a notice now would be ended by the next one
	const auto told = sender.Frame(Door());  // the box closed: the engine makes it now
	REQUIRE(told);
	CHECK(*told == Kind::kDoor);
}

TEST("loading notice: a fast travel the engine drops from a cell with form flag 0x10 is no load, but a door from it is")
{
	LoadingNotice::Sender sender;
	auto refused = Travel();
	refused.cellRefusesMarker = true;
	CHECK(!LoadingNotice::MovesNow(refused));
	CHECK(!sender.Frame(refused));
	CHECK(!sender.Frame({}));  // the engine emptied the queue unmade
	auto door = Door();
	door.cellRefusesMarker = true;  // the test is the marker's alone
	CHECK(LoadingNotice::MovesNow(door));
	CHECK(sender.Frame(door) == std::optional<std::uint8_t>{ Kind::kDoor });
}

// ---- a friend's game ---------------------------------------------------------------------

TEST("loading notice: a friend is loading from their notice until a state numbered after it comes")
{
	LoadingNotice::Track track;
	CHECK(!track.Now(T0));
	REQUIRE(track.Start(Kind::kDoor, 40, 40u, T0));
	const auto now = track.Now(T0 + 5s);
	REQUIRE(now);
	CHECK(now->kind == Kind::kDoor);
	CHECK(now->lastSequence == 40u);
	CHECK(!track.OnState(39));  // older (states go unreliably, the notice reliably): ends nothing
	CHECK(!track.OnState(40));  // the last one before the load, late
	CHECK(track.Now(T0 + 6s));
	const auto back = track.OnState(41);
	REQUIRE(back);
	CHECK(back->at == T0);
	CHECK(!track.Now(T0 + 6s));
	CHECK(!track.OnState(42));  // nothing more to end
}

TEST("loading notice: a notice that comes after their first state from beyond the load is no load")
{
	LoadingNotice::Track track;
	CHECK(!track.Start(Kind::kFastTravel, 40, 41u, T0));
	CHECK(!track.Now(T0));
	CHECK(track.Start(Kind::kFastTravel, 40, std::nullopt, T0));  // no state of theirs yet: believed
	CHECK(track.Now(T0));
}

TEST("loading notice: a load no state ends runs out after LIMIT, said once")
{
	LoadingNotice::Track track;
	REQUIRE(track.Start(Kind::kSaveLoad, 7, 7u, T0));
	CHECK(track.Now(T0 + LoadingNotice::LIMIT));
	CHECK(!track.RanOut(T0 + LoadingNotice::LIMIT));
	CHECK(!track.Now(T0 + LoadingNotice::LIMIT + 1ms));
	const auto ranOut = track.RanOut(T0 + LoadingNotice::LIMIT + 1ms);
	REQUIRE(ranOut);
	CHECK(ranOut->kind == Kind::kSaveLoad);
	CHECK(!track.RanOut(T0 + LoadingNotice::LIMIT + 2s));
	CHECK(!track.OnState(8));  // it ended there
	// A loading owner's copies are held while the notice lasts (NpcSync counts a loading owner's status as fresh), so
	// the hold ends with the notice: once it has run out, their last status is older than NpcPlace::STATUS_STALE.
	CHECK(LoadingNotice::LIMIT > NpcPlace::STATUS_STALE);
}

TEST("loading notice: a new notice replaces the one before it")
{
	LoadingNotice::Track track;
	REQUIRE(track.Start(Kind::kDoor, 10, 10u, T0));
	REQUIRE(track.Start(Kind::kFastTravel, 12, 10u, T0 + 50s));  // their state 11 and 12 lost: a fast travel right after
	CHECK(!track.OnState(11));
	CHECK(track.Now(T0 + 100s));  // counted from the second notice
	CHECK(track.OnState(13));
}

TEST("loading notice: the stand-in's reason and the logs name the load, and a later version's kind is a load")
{
	CHECK(std::string_view{ LoadingNotice::WhyNoStandIn(Kind::kDoor) } == "they are loading (a load door)");
	CHECK(std::string_view{ LoadingNotice::WhyNoStandIn(Kind::kFastTravel) } == "they are loading (a fast travel)");
	CHECK(std::string_view{ LoadingNotice::WhyNoStandIn(Kind::kSaveLoad) } == "they are loading (a save)");
	CHECK(std::string_view{ LoadingNotice::WhyNoStandIn(Kind::kMax + 1) } == "they are loading");
	CHECK(std::string_view{ LoadingNotice::KindName(Kind::kDoor) } == "a load door");
	CHECK(std::string_view{ LoadingNotice::KindName(0xFF) } == "a load");
}

// ---- what a load stops -------------------------------------------------------------------

TEST("loading notice: a loading friend's game is stopped as a menu's is, and nothing is handed to them")
{
	using namespace Protocol::MenuKind;
	CHECK(!PauseHandOff::Stopped(kNone, false));
	CHECK(PauseHandOff::Stopped(kNone, true));
	CHECK(PauseHandOff::Stopped(kPipboy, false));
	CHECK(!PauseHandOff::Stopped(kTalking, false));
	CHECK(PauseHandOff::Stopped(kTalking, true));

	// Our game stopped: the one friend near the raider is loading, so it stays ours.
	const PauseHandOff::Npc raider{ .id = 0x0001F301, .at = Outside(1000.0f) };
	CHECK((PauseHandOff::Decide(PauseHandOff::AFTER, raider, { { Outside(3000.0f), kNone, true } }) == PauseHandOff::Why::kNoFriend));
	CHECK((PauseHandOff::Decide(PauseHandOff::AFTER, raider, { { Outside(3000.0f), kNone, false } }) == PauseHandOff::Why::kRelease));

	// An NPC beside a friend, far from us: not handed to a friend who is loading.
	const FriendlyHandOff::Npc npc{ .at = Outside(0.0f) };
	const std::vector<FriendlyHandOff::Friend> loading{ { .at = Outside(0.0f, 300.0f), .loading = true, .id = 2 } };
	CHECK(FriendlyHandOff::TakerOf(npc, Outside(20000.0f), loading) == nullptr);
	const std::vector<FriendlyHandOff::Friend> running{ { .at = Outside(0.0f, 300.0f), .id = 2 } };
	CHECK(FriendlyHandOff::TakerOf(npc, Outside(20000.0f), running) != nullptr);
}

TEST("loading notice: a silent copy whose owner is loading is held still, and for the grace after they are back")
{
	using NpcPlace::Silent;
	// 3 s into the door (NpcPlace::LOST_AFTER passed): held, where it used to be let go to its own AI. The last argument is the age of
	// their latest status, which NpcSync counts as none while they are loading.
	CHECK(NpcPlace::WhileSilent(true, std::nullopt, false, 4s) == Silent::kHold);
	CHECK(NpcPlace::WhileSilent(false, std::nullopt, false, 4s) == Silent::kRelease);
	// Back (their first state ended the notice), its NPC states not yet: their status fresh again, held for the grace, then let go.
	CHECK(NpcPlace::WhileSilent(false, 1s, false, 0s) == Silent::kHold);
	CHECK(NpcPlace::WhileSilent(false, NpcPlace::RESUME_GRACE + 1ms, false, 0s) == Silent::kRelease);
	// A fight here, or a load whose notice ran out (their last status stale): let go as before.
	CHECK(NpcPlace::WhileSilent(true, std::nullopt, true, 4s) == Silent::kRelease);
	CHECK(NpcPlace::WhileSilent(true, std::nullopt, false, NpcPlace::STATUS_STALE + 1ms) == Silent::kRelease);
}

// ---- the wire ----------------------------------------------------------------------------

TEST("protocol: Loading round trips both ways, keeps a kind it doesn't know, and is refused cut short")
{
	using Protocol::MessageType;
	for (const auto type : { MessageType::kReportLoading, MessageType::kPlayerLoading }) {
		for (std::uint8_t kind = 0; kind <= Kind::kMax + 1; ++kind) {
			const Protocol::Loading in{ 3, kind, 0xA1B2C3D4 };
			const auto              packet = Protocol::Encode(in, type);
			CHECK(packet[0] == static_cast<std::uint8_t>(type));
			CHECK(packet.size() == 10u);
			const auto out = Protocol::DecodeLoading(packet);
			REQUIRE(out);
			CHECK(*out == in);
		}
		auto packet = Protocol::Encode(Protocol::Loading{ 3, Kind::kDoor, 9 }, type);
		packet.push_back(0x01);  // a field a later version adds: read past
		CHECK((Protocol::DecodeLoading(packet) == Protocol::Loading{ 3, Kind::kDoor, 9 }));
		packet.resize(9);
		CHECK(!Protocol::DecodeLoading(packet));
	}
}

// ---- the server --------------------------------------------------------------------------

TEST("server: a player's loading notice goes to the others as theirs, not back to them")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	const auto carol = JoinAs(f, 3, "Carol");
	Clear(f, { 1, 2, 3 });

	// Bob's game names someone else in it: the server puts Bob's id in.
	f.fake->Deliver(2, Protocol::Encode(Protocol::Loading{ alice, Kind::kDoor, 77 }, MT::kReportLoading));
	CHECK(Count(Received(f, 2), MT::kPlayerLoading) == 0);
	for (const auto peer : { 1u, 3u }) {
		const auto told = Decoded(Received(f, peer), MT::kPlayerLoading, Protocol::DecodeLoading);
		REQUIRE(told.size() == 1);
		CHECK((told[0] == Protocol::Loading{ bob, Kind::kDoor, 77 }));
	}
	(void)carol;

	// Cut short: dropped.
	auto cut = Protocol::Encode(Protocol::Loading{ 0, Kind::kSaveLoad, 5 }, MT::kReportLoading);
	cut.pop_back();
	f.fake->Deliver(2, cut);
	CHECK(Count(Received(f, 1), MT::kPlayerLoading) == 0);
	// The server's own type from a client: dropped, as any server -> client type.
	f.fake->Deliver(2, Protocol::Encode(Protocol::Loading{ bob, Kind::kDoor, 6 }, MT::kPlayerLoading));
	CHECK(Count(Received(f, 1), MT::kPlayerLoading) == 0);
}
