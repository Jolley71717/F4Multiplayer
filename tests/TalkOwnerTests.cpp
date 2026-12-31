// Who owns a conversation with an NPC (TalkOwner): one player at a time, whoever starts first. A friend's status names
// the NPC they talk to (PlayerStatus::talkingTo); a game that finds the engine opened a conversation with an NPC a friend
// talks to ends it (NpcSync). The tests play two or three games' statuses through a real server, as the games would,
// feed what comes back into each game's book and ask TalkOwner::Decide what NpcSync asks it.

#include "ServerFixture.h"

#include "game/TalkOwner.h"

using namespace TestServer;
using namespace std::chrono_literals;

namespace
{
	using TalkOwner::Clock;

	constexpr std::uint32_t NPC = 0x0001CA7D;  // Codsworth
	constexpr std::uint32_t OTHER_NPC = 0x00045D71;

	Clock::time_point T(int a_ms)
	{
		return Clock::time_point{} + std::chrono::milliseconds(a_ms) + 1h;
	}
}

TEST("talk owner: nobody talks to the NPC, so the conversation is ours")
{
	TalkOwner::Book book;
	CHECK(TalkOwner::Decide(book, 2, NPC, false, T(0)).ours);
	book.Heard(1, OTHER_NPC, T(0));
	CHECK(TalkOwner::Decide(book, 2, NPC, false, T(10)).ours);  // a friend's other conversation is no matter
}

TEST("talk owner: the one who started first owns it, whichever way round")
{
	for (const std::uint32_t first : { 1u, 2u }) {
		const std::uint32_t second = 3 - first;
		TalkOwner::Book     book;  // the second player's game, which has heard the first's status
		book.Heard(first, NPC, T(0));
		const auto verdict = TalkOwner::Decide(book, second, NPC, false, T(500));
		CHECK(!verdict.ours);
		CHECK(verdict.owner == first);
	}
}

TEST("talk owner: both press E before either status arrives: exactly one keeps it, the lower player id")
{
	// Each game decided it was ours (nothing heard yet), told its status, and then hears the other's.
	TalkOwner::Book host;
	TalkOwner::Book friendBook;
	host.Heard(2, NPC, T(100));
	friendBook.Heard(1, NPC, T(100));
	const auto hosts = TalkOwner::Decide(host, 1, NPC, true, T(110));
	const auto friends = TalkOwner::Decide(friendBook, 2, NPC, true, T(110));
	CHECK(hosts.ours);
	CHECK(!friends.ours);
	CHECK(friends.owner == 1);
	CHECK(hosts.ours != friends.ours);
}

TEST("talk owner: three games on one NPC: the lowest id keeps it, the others both give it up")
{
	TalkOwner::Book books[4];
	for (std::uint32_t me = 1; me <= 3; ++me) {
		for (std::uint32_t other = 1; other <= 3; ++other) {
			if (other != me) {
				books[me].Heard(other, NPC, T(0));
			}
		}
	}
	CHECK(TalkOwner::Decide(books[1], 1, NPC, true, T(10)).ours);
	CHECK(!TalkOwner::Decide(books[2], 2, NPC, true, T(10)).ours);
	CHECK(!TalkOwner::Decide(books[3], 3, NPC, true, T(10)).ours);
	CHECK(TalkOwner::Decide(books[3], 3, NPC, true, T(10)).owner == 1);
}

TEST("talk owner: the claim ends when their status stops naming the NPC, when they leave, and when it goes stale")
{
	TalkOwner::Book book;
	book.Heard(1, NPC, T(0));
	CHECK(!TalkOwner::Decide(book, 2, NPC, false, T(1000)).ours);
	book.Heard(1, 0, T(2000));  // their conversation ended
	CHECK(TalkOwner::Decide(book, 2, NPC, false, T(2010)).ours);

	book.Heard(1, NPC, T(3000));
	book.Gone(1);  // they left, or lost the connection
	CHECK(TalkOwner::Decide(book, 2, NPC, false, T(3010)).ours);

	book.Heard(1, NPC, T(4000));  // their game went quiet: the status is no claim past STALE
	const auto stale = T(4000) + TalkOwner::STALE;
	CHECK(!TalkOwner::Decide(book, 2, NPC, false, stale).ours);
	CHECK(TalkOwner::Decide(book, 2, NPC, false, stale + 1ms).ours);
	book.Heard(1, NPC, stale);  // their next status renews it
	CHECK(!TalkOwner::Decide(book, 2, NPC, false, stale + 1s).ours);

	book.Heard(1, NPC, T(5000));
	book.Clear();  // the session ended
	CHECK(TalkOwner::Decide(book, 2, NPC, false, T(5010)).ours);
}

TEST("talk owner: a conversation of our own is never refused for our own status")
{
	TalkOwner::Book book;
	book.Heard(2, NPC, T(0));  // our own id in the book (a status looped back) is no friend
	CHECK(TalkOwner::Decide(book, 2, NPC, true, T(10)).ours);
	CHECK(TalkOwner::Decide(book, 2, NPC, false, T(10)).ours);
}

TEST("talk owner: statuses through the server: the friend's game hears who talks to whom, and is released when they stop")
{
	Fixture    f;
	const auto alice = JoinAs(f, 1, "Alice");
	const auto bob = JoinAs(f, 2, "Bob");
	TalkOwner::Book bobsBook;

	// Alice's game sends its status as Party does; Bob's game keeps what it is told (NpcSync::OnPeerTalk).
	const auto tell = [&](std::uint32_t a_talkingTo, int a_at) {
		Protocol::PlayerStatus status;
		status.health = 100;
		status.level = 12;
		status.menu = a_talkingTo ? Protocol::MenuKind::kTalking : Protocol::MenuKind::kNone;
		status.talkingTo = a_talkingTo;
		f.fake->Deliver(1, Protocol::Encode(status, MT::kReportStatus));
		while (const auto packet = f.fake->WaitFor(2, Type(MT::kPlayerStatus), 2000ms)) {
			const auto heard = Protocol::DecodePlayerStatus(*packet);
			REQUIRE(heard);
			if (heard->playerId == alice && heard->talkingTo == a_talkingTo) {
				bobsBook.Heard(heard->playerId, heard->talkingTo, T(a_at));
				return;
			}
		}
		REQUIRE(false);  // her status never reached Bob
	};

	tell(NPC, 0);
	const auto refused = TalkOwner::Decide(bobsBook, bob, NPC, false, T(100));
	CHECK(!refused.ours);
	CHECK(refused.owner == alice);
	CHECK(TalkOwner::Decide(bobsBook, bob, OTHER_NPC, false, T(100)).ours);

	tell(0, 200);  // her menu closed
	CHECK(TalkOwner::Decide(bobsBook, bob, NPC, false, T(300)).ours);
}

// A recruited doctor was made at run time: every game's copy has an id of its own, and the session one for all.
TEST("talk owner: an NPC made at run time is claimed by its session id, so a second friend is refused it")
{
	constexpr std::uint32_t DOCTOR = 0xFF800012;      // in the session
	constexpr std::uint32_t BOBS_COPY = 0xFF0001A4;   // the same doctor in each friend's game
	constexpr std::uint32_t CARAS_COPY = 0xFF002B07;
	const auto session = [](std::uint32_t a_copy) {
		return [=](std::uint32_t a_ref) { return a_ref == a_copy ? DOCTOR : Protocol::IsShareableRef(a_ref) ? a_ref : 0u; };
	};
	const auto known = [](std::uint32_t a_id) { return a_id == DOCTOR || a_id == NPC; };

	const auto bobs = TalkOwner::Named(BOBS_COPY, session(BOBS_COPY), known);
	const auto caras = TalkOwner::Named(CARAS_COPY, session(CARAS_COPY), known);
	CHECK(bobs == DOCTOR);
	CHECK(caras == DOCTOR);
	TalkOwner::Book carasBook;  // what Cara's game heard of Bob's status
	carasBook.Heard(2, bobs, T(0));
	const auto verdict = TalkOwner::Decide(carasBook, 3, caras, false, T(500));
	CHECK(!verdict.ours);
	CHECK(verdict.owner == 2);

	CHECK(TalkOwner::Named(NPC, session(BOBS_COPY), known) == NPC);          // a plugin's NPC has one id everywhere
	CHECK(TalkOwner::Named(CARAS_COPY, session(BOBS_COPY), known) == 0);     // made at run time and not shared: no claim
	CHECK(TalkOwner::Named(OTHER_NPC, session(BOBS_COPY), known) == 0);      // nobody runs it for the session
	CHECK(TalkOwner::Named(0, session(BOBS_COPY), known) == 0);
}

TEST("talk owner: a scene of ours that only holds the NPC is no hold on it while a friend talks to it")
{
	TalkOwner::Book book;
	constexpr std::uint32_t self = 1;
	constexpr std::uint32_t bob = 2;
	CHECK(TalkOwner::KeepsHold(book, self, NPC, false, false, T(0)));  // nobody talks to it: our scene keeps it
	book.Heard(bob, NPC, T(0));
	CHECK(!TalkOwner::KeepsHold(book, self, NPC, false, false, T(100)));  // Bob does: our scene lets it go
	CHECK(TalkOwner::KeepsHold(book, self, NPC, true, false, T(100)));    // our own conversation with it is TalkOwner::Decide's to settle
	CHECK(TalkOwner::KeepsHold(book, self, NPC, false, true, T(100)));    // a shared quest's scene keeps it: Bob's talk is the one let go
	CHECK(TalkOwner::KeepsHold(book, self, OTHER_NPC, false, false, T(100)));
	book.Heard(self, OTHER_NPC, T(100));  // our own status looped back is no friend's
	CHECK(TalkOwner::KeepsHold(book, self, OTHER_NPC, false, false, T(200)));
	CHECK(TalkOwner::KeepsHold(book, self, NPC, false, false, T(100) + TalkOwner::STALE + 1ms));  // his status went stale
	book.Heard(bob, 0, T(300));  // his menu closed
	CHECK(TalkOwner::KeepsHold(book, self, NPC, false, false, T(400)));
}

// Vault 81 (2026-11-28): both games were put there, and Austin's greeting scene began in both. The host's game ran Austin
// and claimed him again every 2 s for its own scene (NpcSync's TALK_CLAIM_INTERVAL); the friend's game, whose copy of him
// runs no AI and says nothing, asked for him every 5 s (NpcClaims::TAKEOVER_COOLDOWN) for its conversation with him. The
// server grants a takeover only 5 s after the runner's last claim, so it never did, and the friend's game sat in a
// conversation with a silent Austin. Played through a real server: as before (the host's game deaf to the friend's talk),
// and with TalkOwner::KeepsHold.
TEST("talk owner: through the server: the friend's talk takes over an NPC the host's scene only holds; before, it never did")
{
	using Reason = Protocol::ClaimReason;
	constexpr std::uint32_t AUSTIN = 0x000581B6;
	Fixture                 f;
	const auto              host = JoinAs(f, 1, "Alice");
	const auto              bob = JoinAs(f, 2, "Bob");
	const auto claim = [&](PeerId a_peer, Reason a_reason) {
		f.fake->Deliver(a_peer, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { AUSTIN, a_reason } }));
	};
	// Who runs Austin as Bob's game was last told (0: not told since the last look).
	const auto toldBob = [&] {
		std::uint32_t owner = 0;
		for (const auto& batch : Decoded(Received(f, 2), MT::kActorOwners, [](auto a_data) { return Protocol::DecodeOwners(a_data); })) {
			for (const auto& entry : batch) {
				if (entry.refId == AUSTIN) {
					owner = entry.playerId;
				}
			}
		}
		return owner;
	};
	claim(1, Reason::kUnowned);  // the host's game runs him
	Clear(f, { 1, 2 });

	// Each second of a_seconds from a_from: the host's scene claims Austin every 2 s (unless KeepsHold says not), Bob's
	// talk asks for him every 5 s, and with a_heard the host's game hears Bob's status name Austin every 2 s (Party's
	// STATUS_INTERVAL). Returns the second Bob got him, if he did.
	TalkOwner::Book hostsBook;
	const auto      play = [&](int a_from, int a_seconds, bool a_heard) -> std::optional<int> {
		for (int s = a_from; s < a_from + a_seconds; ++s) {
			if (a_heard && s % 2 == 0) {
				hostsBook.Heard(bob, AUSTIN, T(s * 1000));
			}
			if (s % 2 == 0 && TalkOwner::KeepsHold(hostsBook, host, AUSTIN, false, false, T(s * 1000))) {
				claim(1, Reason::kInteract);
			}
			if (s % 5 == 0) {
				claim(2, Reason::kInteract);
				if (toldBob() == bob) {
					return s;
				}
			}
			f.Advance(1s);
		}
		return std::nullopt;
	};

	// The host's game takes no notice of Bob's talk (as before): a minute, and Austin is still the host's.
	CHECK(!play(0, 60, false));

	// Bob's status names Austin (his conversation is the engine's, with him as its speaker): the host's scene lets go, and
	// Bob's next ask past the cooldown takes him over.
	const auto got = play(60, 30, true);
	REQUIRE(got);
	CHECK(*got <= 70);
}
