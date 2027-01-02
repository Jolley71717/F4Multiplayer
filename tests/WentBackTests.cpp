// The host goes back to an earlier save while a friend's game runs on: the locks opened since are locked again for friends
// (common/SessionBack.h's Merge, the server's Protocol::RefState::mark, src/game/WentBack.h's Locks), the dead stand up by
// CopyRevive as before, and the friend is told once when their running game can't follow (WentBack::Notice).

#include "PlayerGame.h"

#include "game/LinkOutbox.h"
#include "SessionBack.h"
#include "game/CopyRevive.h"
#include "game/DoorShare.h"
#include "game/SessionDeaths.h"
#include "game/StageLog.h"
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

namespace
{
	using WentBack::Failed;
	using std::chrono::minutes;
	using std::chrono::seconds;
	constexpr std::uint32_t NEEDS = 0x000502AC;
	constexpr std::uint32_t OTHER = 0x000502AD;
	const WentBack::Time    DAY{ std::chrono::hours(1000) };
	const WentBack::Clock::time_point T0{ std::chrono::hours(1) };
	const WentBack::Clock::time_point SETTLED = T0 + WentBack::Failures::SETTLE;
	using Failing = std::optional<std::vector<std::uint16_t>>;
	constexpr auto STILL = [](std::uint32_t a_quest) { return Failing{ { static_cast<std::uint16_t>(a_quest == NEEDS ? 500 : a_quest == OTHER ? 900 : 50) } }; };

	std::vector<Protocol::QuestStage> Stages(std::size_t a_count)
	{
		std::vector<Protocol::QuestStage> stages;
		for (std::size_t i = 0; i < a_count; ++i) {
			stages.push_back({ static_cast<std::uint32_t>(0x1000 + i), 10, 0 });
		}
		return stages;
	}
}

TEST("went back: the failures the session went back before are found once its list is whole, the earliest first, and given once")
{
	WentBack::Failures failures;
	failures.OnWelcome(1, false, T0);
	failures.Done(NEEDS, 500, DAY + minutes(5));
	failures.Had(NEEDS, 500);
	failures.Done(OTHER, 900, DAY + minutes(2));
	failures.Had(OTHER, 900);
	failures.Done(0x77, 50, DAY);  // never the session's: failed while playing alone
	CHECK(!failures.Take(T0, STILL));  // nothing went back

	failures.OnWelcome(1, true, T0);
	CHECK(!failures.Take(T0, STILL));  // the list is still to come
	failures.Listed(Stages(Protocol::WORLD_STATE_CHUNK), T0);
	CHECK(!failures.Take(SETTLED, STILL));  // a full packet: more may follow
	failures.Listed(Stages(3), T0);
	CHECK(!failures.Take(T0 + seconds(1), STILL));
	const auto undone = failures.Take(SETTLED, STILL);
	REQUIRE(undone);
	CHECK((*undone == std::vector<Failed>{ { OTHER, 900, DAY + minutes(2) }, { NEEDS, 500, DAY + minutes(5) } }));
	CHECK(!failures.Take(SETTLED + seconds(2), STILL));

	failures.OnWelcome(1, true, T0);  // once more: each was asked about already
	failures.Listed(Stages(1), T0);
	const auto again = failures.Take(SETTLED, STILL);
	REQUIRE(again);
	CHECK(again->empty());
}

TEST("went back: a failure the session still has, one not failed here any more and one the world was loaded with are left alone")
{
	WentBack::Failures failures;
	failures.OnWelcome(1, false, T0);
	failures.Done(NEEDS, 500, DAY);
	failures.Had(NEEDS, 500);
	failures.Had(OTHER, 900);  // done as the world was loaded: no time
	failures.OnWelcome(1, true, T0);
	failures.Had(NEEDS, 500);  // in the list
	failures.Listed(Stages(1), T0);
	const auto kept = failures.Take(SETTLED, STILL);
	REQUIRE(kept);
	CHECK(kept->empty());

	failures.OnWelcome(1, true, T0);
	failures.Listed(Stages(1), T0);
	const auto started = failures.Take(SETTLED, [](std::uint32_t) { return Failing{}; });
	REQUIRE(started);
	CHECK(started->empty());
}

TEST("went back: a list cut off by a lost link counts for nothing, one that never ends is taken after a while, and a load or another session ends it")
{
	WentBack::Failures failures;
	failures.OnWelcome(1, false, T0);
	failures.Done(NEEDS, 500, DAY);
	failures.Had(NEEDS, 500);
	failures.OnWelcome(1, true, T0);
	failures.Listed(Stages(1), T0);
	failures.OnWelcome(1, false, T0 + seconds(5));  // joined again before anyone looked
	CHECK(!failures.Take(T0 + seconds(5), STILL));
	failures.Listed(Stages(Protocol::WORLD_STATE_CHUNK), T0);
	CHECK(!failures.Take(T0 + seconds(30), STILL));
	const auto late = failures.Take(T0 + seconds(5) + WentBack::Failures::LIST_WITHIN, STILL);
	REQUIRE(late);
	CHECK(late->size() == 1);

	WentBack::Failures loaded;
	loaded.OnWelcome(1, false, T0);
	loaded.Done(NEEDS, 500, DAY);
	loaded.Had(NEEDS, 500);
	loaded.OnWelcome(1, true, T0);
	loaded.OnLoad();
	loaded.Listed(Stages(1), T0);
	CHECK(!loaded.Take(T0 + minutes(1), STILL));

	WentBack::Failures other;
	other.OnWelcome(1, false, T0);
	other.Done(NEEDS, 500, DAY);
	other.Had(NEEDS, 500);
	other.OnWelcome(1, true, T0);
	other.OnWelcome(2, false, T0);
	other.Listed(Stages(1), T0);
	CHECK(!other.Take(T0 + minutes(1), STILL));
}

TEST("went back: the save offered is the newest of this world from before the failure")
{
	using WentBack::Save;
	const auto              loadedAt = DAY;
	const Save              loaded{ "Save7", DAY - minutes(60) };
	const std::vector<Save> saves{ { "Save9", DAY + minutes(20) }, loaded, { "Quicksave0", DAY + minutes(9) }, { "Save8", DAY + minutes(4) }, { "Elsewhere", DAY - minutes(1) } };
	CHECK((WentBack::Before(saves, loaded, loadedAt, DAY + minutes(10)) == Save{ "Quicksave0", DAY + minutes(9) }));
	CHECK((WentBack::Before(saves, loaded, loadedAt, DAY + minutes(9) + seconds(5)) == Save{ "Save8", DAY + minutes(4) }));  // too close to it
	CHECK(WentBack::Before(saves, loaded, loadedAt, DAY + minutes(2)) == loaded);  // not the other one from before the load
	CHECK(!WentBack::Before(saves, std::nullopt, loadedAt, DAY + minutes(2)));     // a new game
	CHECK((!WentBack::Before(saves, Save{ "Quicksave0", DAY - minutes(60) }, loadedAt, DAY + minutes(2))));  // written over since
}

TEST("went back: one box for all the failures, once the player has been calm for a moment, and only its own yes loads")
{
	using WentBack::Offer;
	Offer offer;
	CHECK(!offer.Show(T0, true));
	offer.Ask({ { NEEDS, 500, DAY + minutes(5) } });
	offer.Ask({ { OTHER, 900, DAY } });  // gone back again before it was up
	CHECK(offer.All().front().quest == OTHER);
	CHECK(!offer.Show(T0, true));
	CHECK(!offer.Show(T0 + seconds(2), false));  // a fight
	CHECK(!offer.Show(T0 + seconds(4), true));
	CHECK(!offer.Show(T0 + seconds(6), true));
	CHECK(offer.Show(T0 + seconds(7), true));
	CHECK(!offer.Show(T0 + seconds(8), true));  // once
	const auto serial = offer.Serial();
	CHECK(!offer.Answer(serial + 1, Offer::LOAD));
	CHECK(offer.Shown());
	CHECK(offer.Answer(serial, Offer::LOAD));
	CHECK(!offer.Open());
	CHECK(!offer.Answer(serial, Offer::LOAD));

	offer.Ask({ { NEEDS, 500, DAY } });
	static_cast<void>(offer.Show(T0, true));
	REQUIRE(offer.Show(T0 + seconds(3), true));
	CHECK(!offer.Answer(offer.Serial(), Offer::KEEP_PLAYING));
	CHECK(!offer.Open());

	// Gone back once more while the box is up: its own yes still loads, and after a no one box asks about all.
	for (const bool load : { true, false }) {
		Offer twice;
		twice.Ask({ { NEEDS, 500, DAY } });
		static_cast<void>(twice.Show(T0, true));
		REQUIRE(twice.Show(T0 + seconds(3), true));
		twice.Ask({ { OTHER, 900, DAY + minutes(5) } });
		CHECK(twice.All().size() == 1);
		CHECK(twice.Answer(twice.Serial(), load ? Offer::LOAD : Offer::KEEP_PLAYING) == load);
		CHECK(twice.Open() == !load);
		CHECK(!twice.Shown());
		CHECK(twice.All().size() == (load ? 0u : 2u));
		if (!load) {
			CHECK(twice.All().front().quest == NEEDS);
		}
	}
}

TEST("went back: a friend who keeps playing doesn't bring the failure back, nor after leaving and joining again")
{
	// The report of it sent just before the host stopped is not sent again; what was done since is.
	using Out = LinkOutbox::Outbox<int>;
	const Out::Link up{ .sending = true, .inSession = true, .sharedStory = true, .safeQuests = true };
	const Out::Link down{ .inSession = true };
	Out             out;
	out.Add(500, false, false, true);
	CHECK((out.Take(T0, up) == std::vector{ 500 }));
	CHECK(out.Take(T0 + seconds(5), down).empty());
	out.Add(20, false, false, true);
	CHECK(out.DropResent() == 1);
	CHECK((out.Take(T0 + seconds(20), up) == std::vector{ 20 }));
	CHECK(out.Take(T0 + seconds(25), down).empty());
	CHECK((out.Take(T0 + seconds(40), up) == std::vector{ 20 }));  // a link that only dropped: sent again as ever

	// Joined again, their next stage brings the earlier ones along, but no failure.
	StageLog::FirstReports reports;
	const auto             fails = [](std::uint16_t a_stage) { return a_stage == 500; };
	CHECK((reports.Below(NEEDS, { 510 }, { 10, 500, 510 }, fails) == StageLog::Stages{ 10 }));
	reports.Clear();
	CHECK((reports.Below(NEEDS, { 520 }, { 10, 500, 510, 520 }, fails) == StageLog::Stages{ 10, 510 }));
}

TEST("went back: a quest its script failed counts by the last stage it did in the session, and one failed in the session too doesn't")
{
	constexpr auto byScript = [](std::uint32_t) { return Failing{ std::vector<std::uint16_t>{} }; };
	const auto     scene = [](std::initializer_list<std::uint16_t> a_listed) {
		WentBack::Failures failures;
		failures.OnWelcome(1, false, T0);
		failures.Done(NEEDS, 10, DAY);
		failures.Had(NEEDS, 10);
		failures.Done(NEEDS, 500, DAY + minutes(5));
		failures.Had(NEEDS, 500);
		failures.Done(NEEDS, 510, DAY + minutes(6));  // our game's own, never told
		failures.OnWelcome(1, true, T0);
		std::vector<Protocol::QuestStage> list;
		for (const auto stage : a_listed) {
			list.push_back({ NEEDS, stage, 0 });
		}
		failures.Listed(list, T0);
		return failures;
	};
	auto       undone = scene({ 10 });
	const auto found = undone.Take(SETTLED, byScript);
	REQUIRE(found);
	CHECK((*found == std::vector<Failed>{ { NEEDS, 500, DAY + minutes(5) } }));
	CHECK(undone.Ours(NEEDS, 500));
	CHECK(!undone.Ours(NEEDS, 10));
	undone.OnWelcome(1, false, T0);  // left and joined again
	CHECK(undone.Ours(NEEDS, 500));
	undone.OnLoad();  // maybe a save made after it
	CHECK(undone.Ours(NEEDS, 500));
	undone.Done(NEEDS, 500, DAY + minutes(20));  // one from before it, and failed anew
	CHECK(!undone.Ours(NEEDS, 500));

	auto       failedToo = scene({ 10, 500 });
	const auto none = failedToo.Take(SETTLED, byScript);
	REQUIRE(none);
	CHECK(none->empty());

	// Two stages fail it, and one of them was there as the world was loaded.
	auto       both = scene({ 10 });
	const auto older = both.Take(SETTLED, [](std::uint32_t) { return Failing{ { 500, 800 } }; });
	REQUIRE(older);
	CHECK(older->empty());
}

TEST("went back: an empty packet ahead of the list, or a plan's few stages, isn't taken for the list: a mission failed in the session too is left alone")
{
	const auto scene = [] {
		WentBack::Failures failures;
		failures.OnWelcome(1, false, T0);
		failures.Done(OTHER, 900, DAY);  // failed before the host's save
		failures.Had(OTHER, 900);
		failures.Done(NEEDS, 500, DAY + minutes(5));  // ... and after it
		failures.Had(NEEDS, 500);
		failures.OnWelcome(1, true, T0);
		return failures;
	};
	const std::vector<Protocol::QuestStage> list{ { OTHER, 900, 0 } };
	const std::vector<Failed>               wanted{ { NEEDS, 500, DAY + minutes(5) } };

	auto rewound = scene();
	rewound.Listed({}, T0);
	CHECK(!rewound.Take(SETTLED, STILL));
	rewound.Listed(list, SETTLED);
	const auto one = rewound.Take(SETTLED + WentBack::Failures::SETTLE, STILL);
	REQUIRE(one);
	CHECK(*one == wanted);

	auto planned = scene();
	planned.Listed(Stages(2), T0);
	CHECK(!planned.Take(T0 + seconds(1), STILL));
	planned.Listed(list, T0 + seconds(1));
	const auto two = planned.Take(T0 + seconds(1) + WentBack::Failures::SETTLE, STILL);
	REQUIRE(two);
	CHECK(*two == wanted);

	auto empty = scene();  // a session with no stage at all
	empty.Listed({}, T0);
	const auto all = empty.Take(T0 + WentBack::Failures::LIST_WITHIN, STILL);
	REQUIRE(all);
	CHECK(all->size() == 2);
}
