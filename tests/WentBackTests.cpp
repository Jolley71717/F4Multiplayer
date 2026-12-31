// The host goes back to an earlier save while a friend's game runs on: the locks opened since are locked again for friends
// (common/SessionBack.h's Merge, the server's Protocol::RefState::mark, src/game/WentBack.h's Locks), the dead stand up by
// CopyRevive as before, and the friend is told once when their running game can't follow (WentBack::Notice).

#include "PlayerGame.h"

#include "SessionBack.h"
#include "game/CopyRevive.h"
#include "game/DoorShare.h"
#include "game/SessionDeaths.h"
#include "game/WentBack.h"

#include <cstring>

using namespace TestGame;
using RS = Protocol::RefState;
using SessionFile::Snapshot;

namespace
{
	constexpr PeerId        HOST_PEER = 1;
	constexpr PeerId        FRIEND_PEER = 2;
	constexpr std::uint32_t HOST_ID = 1;
	constexpr std::uint32_t FRIEND_ID = 2;
	constexpr std::uint32_t SAFE = 0x00012345;   // opened after the save
	constexpr std::uint32_t SAFE2 = 0x00012346;  // opened before it
	constexpr std::uint32_t DOOR = 0x00012347;

	Snapshot Base()
	{
		Snapshot s;
		s.contentHash = HOST_HASH;
		s.sessionId = 0x5E55;
		s.nextId = 3;
		s.identities = { { HOST, HOST_ID }, { FRIEND, FRIEND_ID } };
		return s;
	}

	SessionBack::Merged Back(const Snapshot& a_copy, const Snapshot& a_now)
	{
		std::string why;
		auto        merged = SessionBack::Merge(a_copy, a_now, HOST, [] { return std::uint64_t{ 1 }; }, why);
		REQUIRE(merged);
		return std::move(*merged);
	}

	std::optional<RS> Of(const std::vector<RS>& a_states, std::uint32_t a_id)
	{
		const auto it = std::ranges::find(a_states, a_id, &RS::refId);
		return it != a_states.end() ? std::optional{ *it } : std::nullopt;
	}

	std::vector<RS> Told(const std::vector<std::vector<std::uint8_t>>& a_got)
	{
		std::vector<RS> all;
		for (const auto& world : WorldStates(a_got)) {
			all.insert(all.end(), world.refStates.begin(), world.refStates.end());
		}
		return all;
	}

	std::uint16_t LayoutOf(const std::vector<std::uint8_t>& a_bytes)
	{
		std::uint16_t version = 0;
		std::memcpy(&version, a_bytes.data() + 4, sizeof(version));
		return version;
	}

	const RS UNLOCKED{ SAFE, RS::kUnknown, RS::kNo, 0, RS::kWasLocked };
	const RS WENT_BACK{ SAFE, RS::kUnknown, RS::kYes, 0, RS::kWentBack };
}

TEST("went back: a lock opened since the save is locked again, one opened before it stays open, and one never known locked is left")
{
	auto copy = Base();
	copy.refStates = { { SAFE2, RS::kUnknown, RS::kNo, 0, RS::kWasLocked } };
	auto now = copy;
	now.refStates.push_back(UNLOCKED);
	now.refStates.push_back({ DOOR, RS::kYes, RS::kNo });
	const auto back = Back(copy, now);
	CHECK(back.session.refStates == (std::vector<RS>{ copy.refStates[0], WENT_BACK }));
	CHECK(back.relocked == 1);
	CHECK(SessionBack::Differs(now, back));

	// Back again to that save, or to an even earlier one: the lock stays the session's word, and is no new reason to ask.
	auto again = Back(back.session, back.session);
	CHECK(again.session.refStates == back.session.refStates);
	CHECK(again.relocked == 0);
	CHECK(!SessionBack::Differs(back.session, again));
	again = Back(Base(), back.session);
	CHECK((Of(again.session.refStates, SAFE) == WENT_BACK));
	CHECK((Of(again.session.refStates, SAFE2) == RS{ SAFE2, RS::kUnknown, RS::kYes, 0, RS::kWentBack }));
}

TEST("went back: the times are counted, and the last that undid what a running game keeps is named")
{
	const auto copy = Base();
	const auto beyond = [&](auto a_change) {
		auto now = copy;
		now.wentBack = 4;
		now.wentBackBeyond = 2;
		a_change(now);
		const auto back = Back(copy, now);
		CHECK(back.session.wentBack == 5);
		CHECK(back.session.wentBackBeyond == (back.beyond ? 5u : 2u));
		return back.beyond;
	};
	CHECK(!beyond([](Snapshot& s) { s.refStates = { UNLOCKED }; s.deadActors = { RAIDER }; }));  // locks and the dead go back
	CHECK(beyond([](Snapshot& s) { s.questStages.push_back({ .quest = 0x22, .stage = 20 }); }));
	CHECK(beyond([](Snapshot& s) { s.markers = { { 0x77, std::uint8_t{ 1 } } }; }));
	CHECK(beyond([](Snapshot& s) { s.destructions = { { .refId = 0x88, .destroyed = true } }; }));
	CHECK(beyond([](Snapshot& s) { s.traps = { { .playerId = HOST_ID, .refId = 0x99, .state = Protocol::TrapState::kFired } }; }));
	CHECK(beyond([](Snapshot& s) { s.pickedUp = { 0x101 }; s.pickers = { HOST_ID }; }));
	CHECK(!beyond([](Snapshot& s) { s.pickedUp = { 0x101 }; s.pickers = { FRIEND_ID }; }));  // a friend's stays with them
}

TEST("went back: marks and counts take layout 60, and a session with neither is written and read as before")
{
	auto in = Base();
	in.refStates = { { SAFE2, RS::kNo, RS::kNo }, UNLOCKED };
	const auto plain = [&] { auto s = in; s.refStates[1].mark = RS::kPlain; return s; }();
	const auto old = SessionFile::Encode(plain);
	CHECK(LayoutOf(old) < SessionFile::LOCK_MARKS);
	const auto read = SessionFile::Decode(old);
	REQUIRE(read);
	CHECK(read->refStates == plain.refStates);
	CHECK(read->wentBack == 0 && read->wentBackBeyond == 0);

	const auto bytes = SessionFile::Encode(in);
	CHECK(LayoutOf(bytes) == SessionFile::LOCK_MARKS);
	const auto marked = SessionFile::Decode(bytes);
	REQUIRE(marked);
	CHECK(marked->refStates == in.refStates);

	auto counted = plain;
	counted.wentBack = 3;
	counted.wentBackBeyond = 2;
	const auto file = SessionFile::Encode(counted);
	CHECK(LayoutOf(file) == SessionFile::LOCK_MARKS);
	const auto out = SessionFile::Decode(file);
	REQUIRE(out);
	CHECK(out->wentBack == 3 && out->wentBackBeyond == 2);
	counted.wentBackBeyond = 4;  // more than there were: a damaged file
	CHECK(!SessionFile::Decode(SessionFile::Encode(counted)));
}

TEST("went back: a session and a copy of today's layout go back as they did, with nothing locked, and the question comes once")
{
	auto copy = Base();
	copy.refStates = { { SAFE2, RS::kUnknown, RS::kNo } };
	copy.deadActors = { RAIDER };
	auto now = copy;
	now.refStates.push_back({ SAFE, RS::kUnknown, RS::kNo });
	now.deadActors.push_back(RAIDER2);
	const auto copyRead = SessionFile::Decode(SessionFile::Encode(copy));
	const auto nowRead = SessionFile::Decode(SessionFile::Encode(now));
	REQUIRE(copyRead && nowRead);
	const auto back = Back(*copyRead, *nowRead);
	CHECK(SessionBack::Differs(*nowRead, back));
	CHECK(back.session.refStates == copy.refStates);
	CHECK(back.session.deadActors == copy.deadActors);
	const auto kept = SessionFile::Decode(SessionFile::Encode(back.session));
	REQUIRE(kept);
	CHECK(kept->wentBack == 1);
	CHECK(!SessionBack::Differs(*kept, Back(*kept, *kept)));
}

TEST("went back: a world state's marks are each a listed state's, once and in order")
{
	Protocol::WorldState world;
	world.refStates = { { SAFE, RS::kUnknown, RS::kYes, 0, RS::kWentBack }, { DOOR, RS::kNo, RS::kNo }, { SAFE2, RS::kUnknown, RS::kYes, 0, RS::kWentBack } };
	const auto wire = Protocol::Encode(world);
	const auto out = Protocol::DecodeWorldState(wire);
	REQUIRE(out);
	CHECK(out->refStates == world.refStates);
	// The tail: the count, then an index and a mark each (five bytes); after it, the count of who died in raids (none).
	const auto broken = [&](std::size_t a_fromEnd, std::uint8_t a_value) {
		auto bad = wire;
		bad[bad.size() - sizeof(std::uint32_t) - a_fromEnd] = a_value;
		return !Protocol::DecodeWorldState(bad);
	};
	CHECK(broken(1, 3));   // no such mark
	CHECK(broken(1, 0));   // a plain one is not listed
	CHECK(broken(5, 0));   // the first again
	CHECK(broken(5, 3));   // past the states
	CHECK(broken(14, 4));  // more marks than states
	auto lone = Protocol::Encode(UNLOCKED, MT::kReportRefState);
	CHECK(Protocol::DecodeRefState(lone) == UNLOCKED);
	lone.back() = 3;
	CHECK(!Protocol::DecodeRefState(lone));
}

TEST("went back: a report says a lock was on only when we had it locked just before")
{
	const RS locked{ SAFE, RS::kUnknown, RS::kYes }, open{ SAFE, RS::kUnknown, RS::kNo };
	CHECK(DoorShare::MarkOf(locked, open) == RS::kWasLocked);
	CHECK(DoorShare::MarkOf(open, open) == RS::kPlain);
	CHECK(DoorShare::MarkOf(open, locked) == RS::kPlain);
	CHECK(DoorShare::MarkOf(RS{}, open) == RS::kPlain);  // never read before
	CHECK(DoorShare::MarkOf(RS{ DOOR, RS::kUnknown, RS::kYes }, open) == RS::kPlain);
}

// The whole way on the real server: two locks picked by the friend, one on each side of the save, the host back at it, and the
// friend's game let in again with its world as it stood.
TEST("went back: played through the server, the friend is told of the lock opened since alone, and the host of none")
{
	TempFolder folder;
	const auto file = folder.path / "kept.session";
	REQUIRE(SessionFile::Save(file, Base()));
	Server::Options options;
	options.hostIdentity = HOST;
	options.sessionFile = file.string();
	Snapshot atSave;
	{
		Fixture f{ options };
		REQUIRE(JoinHost(f, HOST_PEER));
		REQUIRE(f.Join(FRIEND_PEER, Hello("Friend", FRIEND)));
		Clear(f, { HOST_PEER, FRIEND_PEER });
		f.fake->Deliver(FRIEND_PEER, Protocol::Encode(RS{ SAFE2, RS::kUnknown, RS::kNo, 0, RS::kWasLocked }, MT::kReportRefState));
		Sync(f, FRIEND_PEER);
		const auto live = Decoded(Received(f, HOST_PEER), MT::kRefStateChanged, [](auto a_data) { return Protocol::DecodeRefState(a_data); });
		REQUIRE(live.size() == 1);
		CHECK((live[0] == RS{ SAFE2, RS::kUnknown, RS::kNo, FRIEND_ID }));  // the mark is the session's own
		CHECK(Of(Told(Received(f, FRIEND_PEER)), SAFE2) == std::nullopt);
	}
	{
		const auto loaded = SessionFile::Load(file);
		REQUIRE(loaded);
		atSave = *loaded;
	}
	{
		Fixture f{ options };
		REQUIRE(JoinHost(f, HOST_PEER));
		REQUIRE(f.Join(FRIEND_PEER, Hello("Friend", FRIEND)));
		f.fake->Deliver(FRIEND_PEER, Protocol::Encode(UNLOCKED, MT::kReportRefState));
		// Locked and opened again later: still a lock that was on at the session's first word of it. And a door first heard of
		// as an open lock says nothing by a later mark.
		f.fake->Deliver(FRIEND_PEER, Protocol::Encode(RS{ SAFE, RS::kUnknown, RS::kYes }, MT::kReportRefState));
		f.fake->Deliver(FRIEND_PEER, Protocol::Encode(RS{ SAFE, RS::kUnknown, RS::kNo }, MT::kReportRefState));
		f.fake->Deliver(FRIEND_PEER, Protocol::Encode(RS{ DOOR, RS::kNo, RS::kNo }, MT::kReportRefState));
		f.fake->Deliver(FRIEND_PEER, Protocol::Encode(RS{ DOOR, RS::kNo, RS::kYes }, MT::kReportRefState));
		f.fake->Deliver(FRIEND_PEER, Protocol::Encode(RS{ DOOR, RS::kNo, RS::kNo, 0, RS::kWasLocked }, MT::kReportRefState));
		Sync(f, FRIEND_PEER);
	}
	const auto now = SessionFile::Load(file);
	REQUIRE(now);
	CHECK(Of(now->refStates, SAFE) == UNLOCKED);
	CHECK((Of(now->refStates, DOOR) == RS{ DOOR, RS::kNo, RS::kNo }));
	const auto back = Back(atSave, *now);
	CHECK(!back.beyond);
	REQUIRE(SessionFile::Save(file, back.session));

	Fixture    f{ options };
	const auto hosts = JoinHost(f, HOST_PEER);
	REQUIRE(hosts);
	CHECK(hosts->wentBack == 1 && hosts->wentBackBeyond == 0);
	Sync(f, HOST_PEER);
	const auto toHost = Told(Received(f, HOST_PEER));
	CHECK(!Of(toHost, SAFE));
	CHECK((Of(toHost, SAFE2) == RS{ SAFE2, RS::kUnknown, RS::kNo }));
	const auto welcome = f.Join(FRIEND_PEER, Hello("Friend", FRIEND));
	REQUIRE(welcome);
	CHECK(welcome->wentBack == 1);
	Sync(f, FRIEND_PEER);
	const auto told = Told(Received(f, FRIEND_PEER));
	CHECK(Of(told, SAFE) == WENT_BACK);
	CHECK((Of(told, SAFE2) == RS{ SAFE2, RS::kUnknown, RS::kNo }));
	CHECK(!Of(told, DOOR));

	// Picked again: open for everyone, the host too, and known as a lock that was on.
	Clear(f, { HOST_PEER, FRIEND_PEER });
	f.fake->Deliver(FRIEND_PEER, Protocol::Encode(RS{ SAFE, RS::kUnknown, RS::kNo }, MT::kReportRefState));
	Sync(f, FRIEND_PEER);
	CHECK(Count(Received(f, HOST_PEER), MT::kRefStateChanged) == 1);
	f.server.Stop();
	const auto after = SessionFile::Load(file);
	REQUIRE(after);
	CHECK(Of(after->refStates, SAFE) == UNLOCKED);
	CHECK(after->wentBack == 1);
}

TEST("went back: a box is locked as soon as it is here, a door only as it next loads, and never where our player started")
{
	using Look = WentBack::Locks::Look;
	WentBack::Locks locks;
	Look            safe{}, door{ .door = true };
	const auto      due = [&] {
        std::vector<std::uint32_t> ids;
        for (const auto& state : locks.Due([&](std::uint32_t a_id) { return a_id == SAFE ? safe : door; })) {
            CHECK(state.locked == RS::kYes);
            ids.push_back(state.refId);
        }
        return ids;
	};
	const auto tell = [&] {
		locks.Clear();
		locks.Told(WENT_BACK);
		locks.Told({ DOOR, RS::kUnknown, RS::kYes, 0, RS::kWentBack });
	};
	// Let back in inside the room: the safe goes at once, the door stays as it is for as long as they are there.
	tell();
	safe.here = door.here = true;
	CHECK(due() == std::vector{ SAFE });
	door.settled = true;
	CHECK(due().empty() && due().empty() && locks.Size() == 1);
	// They leave, and come back: it loads locked. Once.
	door.here = false;
	CHECK(due().empty());
	door.here = true;
	CHECK(due() == std::vector{ DOOR });
	CHECK(due().empty() && locks.Empty());

	// A load into the room, the door not there yet as the world starts: not taken for having been away.
	tell();
	safe = {};
	door = { .door = true };
	CHECK(due().empty());
	door.here = door.settled = true;
	CHECK(due().empty());
	// It stands open as it loads again: left, and shut later in front of them it is not locked either.
	door.here = false;
	CHECK(due().empty());
	door.here = door.open = true;
	CHECK(due().empty());
	door.open = false;
	CHECK(due().empty());
	// The safe comes from afar at any time.
	safe.here = true;
	CHECK(due() == std::vector{ SAFE });

	// Opened again meanwhile, by anyone: no longer ours to lock.
	tell();
	locks.Drop(SAFE);
	locks.Drop(DOOR);
	CHECK(locks.Empty());
}

TEST("went back: a friend is told once when their world stood through what it can't follow, and never after a load of theirs")
{
	constexpr std::uint64_t S = 0x5E55;
	{
		WentBack::Notice notice;
		CHECK(!notice.OnWelcome(false, S, 3, 3));  // joined just now
		CHECK(!notice.OnWelcome(false, S, 3, 3));  // a link that dropped
		CHECK(!notice.OnStoryBody());
		CHECK(notice.OnWelcome(false, S, 4, 4));
		CHECK(!notice.OnStoryBody());              // said already
		CHECK(!notice.OnWelcome(false, S, 4, 4));
		CHECK(notice.OnWelcome(false, S, 6, 5));   // twice while they were away, the first of them beyond it
		CHECK(!notice.OnWelcome(false, S, 7, 5));  // locks and kills alone
		CHECK(notice.OnStoryBody());               // ... but a story's character stays dead here
		CHECK(!notice.OnStoryBody());
		CHECK(!notice.OnWelcome(false, S + 1, 9, 9));  // another session
	}
	{
		WentBack::Notice notice;  // loaded before being let back in
		CHECK(!notice.OnWelcome(false, S, 0, 0));
		notice.OnLoad(false);
		CHECK(!notice.OnWelcome(false, S, 1, 1));
		CHECK(!notice.OnStoryBody());
		CHECK(notice.OnWelcome(false, S, 2, 2));  // that world stands in the session from then on
	}
	{
		WentBack::Notice notice;  // loaded in the session, which went back only later
		CHECK(!notice.OnWelcome(false, S, 0, 0));
		notice.OnLoad(true);
		CHECK(notice.OnWelcome(false, S, 1, 1));
		CHECK(!notice.OnWelcome(false, S, 2, 1));
		notice.OnLoad(true);
		CHECK(!notice.OnStoryBody());
	}
	{
		WentBack::Notice notice;  // the host's own game
		CHECK(!notice.OnWelcome(true, S, 0, 0));
		CHECK(!notice.OnWelcome(true, S, 1, 1));
		CHECK(!notice.OnStoryBody());
	}
}

// No code of its own: the dead of a session that went back stand up in a friend's running game by what was there before.
TEST("went back: a raider killed since the save is not dead for the friend any more, and is raised once the host's game runs him")
{
	TempFolder folder;
	const auto file = folder.path / "kept.session";
	auto       copy = Base();
	copy.deadActors = { RAIDER2 };
	auto now = copy;
	now.deadActors.push_back(RAIDER);
	REQUIRE(SessionFile::Save(file, Back(copy, now).session));
	Server::Options options;
	options.hostIdentity = HOST;
	options.sessionFile = file.string();
	Fixture f{ options };
	REQUIRE(JoinHost(f, HOST_PEER));
	REQUIRE(f.Join(FRIEND_PEER, Hello("Friend", FRIEND)));
	Sync(f, FRIEND_PEER);

	auto                  t = SessionDeaths::Clock::now();
	SessionDeaths::Ledger dead;
	dead.Add(RAIDER, t);
	dead.Reset(t);  // the link went as the host stopped
	for (const auto& world : WorldStates(Received(f, FRIEND_PEER))) {
		for (const auto id : world.deadActors) {
			dead.Add(id, t);
		}
	}
	CHECK(dead.Contains(RAIDER2));
	CHECK(!dead.Contains(RAIDER));
	f.fake->Deliver(HOST_PEER, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { RAIDER, Protocol::ClaimReason::kUnowned } }));
	std::vector<std::vector<std::uint8_t>> got;
	REQUIRE(Await(f, FRIEND_PEER, MT::kActorOwners, got));
	bool hosts = false;
	for (const auto& owners : Decoded(got, MT::kActorOwners, [](auto a_data) { return Protocol::DecodeOwners(a_data); })) {
		hosts = hosts || std::ranges::any_of(owners, [](const Protocol::ActorOwner& a_owner) { return a_owner.refId == RAIDER && a_owner.playerId == HOST_ID; });
	}
	CHECK(hosts);
	CopyRevive::Book book;
	const CopyRevive::Facts facts{ .deadHere = true, .deadForUs = dead.Contains(RAIDER), .runsElsewhere = hosts, .heardAlive = true, .heardNow = true };
	CHECK(book.Judge(RAIDER, facts, t) == CopyRevive::Verdict::kWait);
	CHECK(book.Judge(RAIDER, facts, t + CopyRevive::DEAD_FOR) == CopyRevive::Verdict::kRaise);
}
