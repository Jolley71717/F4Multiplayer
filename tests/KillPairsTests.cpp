// A creature's kill move on a player (src/game/KillPairs.h): when it is let begin, what its victim's game says to it, which
// hits it takes the place of, when its kill is done, and what the server passes on.

#include "ServerFixture.h"
#include "Test.h"
#include "game/KillPairs.h"
#include "game/PlayerGrabs.h"

#include <cmath>
#include <format>
#include <limits>

using namespace TestServer;
using namespace std::chrono_literals;
using KillPairs::HeldKill;
using KillPairs::PutsDown;

namespace
{
	constexpr std::uint32_t CLAW = 0x0001F001;
	constexpr std::uint32_t KILL = 0x00024F16;
	constexpr std::uint32_t FRIEND = 0xFF000801;  // a stand-in here
	constexpr std::uint32_t OTHER = 0xFF000802;

	const KillPairs::Clock::time_point T0{ 100s };

	Protocol::KillBlow Blow() { return { 80.0f, Protocol::HitKind::kMelee, 0x0000F1A2, "attackStart", 1u << 17 }; }
}

TEST("kill moves: only a blow that would put the player down anyway, just above their health and just below")
{
	CHECK(PutsDown(50.1f, 50.0f));
	CHECK(PutsDown(50.0f, 50.0f));
	CHECK(!PutsDown(49.9f, 50.0f));
	CHECK(!PutsDown(0.0f, 0.0f));  // no blow at all
	CHECK(!PutsDown(std::numeric_limits<float>::quiet_NaN(), 1.0f));
	CHECK(!PutsDown(std::numeric_limits<float>::infinity(), 1.0f));
}

TEST("kill moves: a creature's question is answered for a free player and a creature we run, and not again right after a refusal")
{
	KillPairs::Board board{ .attackers = { CLAW }, .victims = { { FRIEND, 30.0f } } };
	CHECK(board.Ask(CLAW, FRIEND, T0) == 30.0f);
	CHECK(!board.Ask(CLAW, OTHER, T0));       // not free, or nobody we know
	CHECK(!board.Ask(CLAW + 1, FRIEND, T0));  // a friend's creature
	board.victims.push_back({ OTHER, 40.0f });
	board.refusals.push_back({ CLAW, FRIEND, T0 + KillPairs::REFUSED_FOR });
	CHECK(!board.Ask(CLAW, FRIEND, T0));
	CHECK(!board.Ask(CLAW, FRIEND, T0 + KillPairs::REFUSED_FOR - 1ms));
	CHECK(board.Ask(CLAW, FRIEND, T0 + KillPairs::REFUSED_FOR) == 30.0f);
	CHECK(board.Ask(CLAW, OTHER, T0) == 40.0f);  // the refusal is that player's alone
}

TEST("kill moves: our vitals are said as they change, not too often, and again now and then")
{
	using KillPairs::Said;
	using KillPairs::SayVitals;
	const Said last{ { 50.0f, true }, T0 };
	CHECK(SayVitals(std::nullopt, { 50.0f, true }, T0));
	CHECK(!SayVitals(last, { 50.5f, true }, T0 + 1s));
	CHECK(!SayVitals(last, { 20.0f, true }, T0 + 100ms));
	CHECK(SayVitals(last, { 20.0f, true }, T0 + KillPairs::VITALS_LEAST));
	CHECK(SayVitals(last, { 50.0f, false }, T0 + KillPairs::VITALS_LEAST));
	CHECK(SayVitals(last, { 50.0f, true }, T0 + KillPairs::VITALS_AGAIN));
	static_assert(KillPairs::VITALS_FRESH > KillPairs::VITALS_AGAIN * 2);  // one lost to a slow moment isn't the end of it
}

TEST("kill moves: the creature's hits are left out only while its move really plays; refused or over, they count")
{
	CHECK(KillPairs::LeavesOut(true, true));
	CHECK(!KillPairs::LeavesOut(true, false));   // refused, not begun, or over
	CHECK(!KillPairs::LeavesOut(false, true));   // another creature's hits
	CHECK(!KillPairs::LeavesOut(false, false));
}

TEST("kill moves: the kill is done as the pair ends, once")
{
	HeldKill kill;
	CHECK(!kill.Busy(T0));
	CHECK(!kill.Due(true, false, T0));
	kill.Note(T0);
	CHECK(kill.Busy(T0));
	CHECK(!kill.Due(true, false, T0 + 1s));  // the clip goes on
	CHECK(kill.Due(false, false, T0 + 2s));  // its end, or a cut after its word: the same
	CHECK(!kill.Due(false, false, T0 + 2s));
	// Until the down begins nothing else takes our player, and the same clip's second word is no second kill.
	CHECK(kill.Busy(T0 + 2s + 500ms));
	kill.Note(T0 + 2s + 500ms);
	CHECK(!kill.Due(false, false, T0 + 2s + 600ms));
	CHECK(!kill.Due(false, true, T0 + 3s));
	CHECK(!kill.Busy(T0 + 3s));
	// A down that never came doesn't keep our player for ever.
	HeldKill lost;
	lost.Note(T0);
	CHECK(lost.Due(false, false, T0));
	CHECK(!lost.Busy(T0 + KillPairs::DOWN_WITHIN));
}

TEST("kill moves: a pair cut before its word for the kill takes nothing, and neither does one whose player another enemy put down first")
{
	HeldKill cut;
	CHECK(!cut.Due(true, false, T0));
	CHECK(!cut.Due(false, false, T0 + 1s));
	CHECK(!cut.Busy(T0 + 1s));

	HeldKill other;
	other.Note(T0);
	CHECK(!other.Due(true, true, T0 + 1s));  // down by another's blow
	CHECK(!other.Due(false, true, T0 + 2s));
	CHECK(!other.Due(false, false, T0 + 60s));  // helped up: it isn't done then
}

TEST("kill moves: either of the clip's two words kills by itself, and both are one kill, by the first one named")
{
	using KillPairs::Word;
	KillPairs::Words<std::uint32_t> words;  // the killer's id, 0 for nobody
	HeldKill                        kill;
	const auto look = [&](bool a_inPair, bool a_down, KillPairs::Clock::time_point a_now) {
		if (words.TakeFresh()) {
			kill.Note(a_now);
		}
		words.Settle(kill.Busy(a_now));
		return kill.Due(a_inPair, a_down, a_now);
	};

	// The end alone.
	CHECK(words.Say(Word::kMoveEnd, CLAW));
	CHECK(!look(true, false, T0));
	CHECK(look(false, false, T0 + 1s));
	CHECK(words.TakeKiller() == CLAW);

	// The end after that kill, and after the down it brought: no second one, and its killer is nobody's later.
	words.Say(Word::kMoveEnd, CLAW);
	CHECK(!look(false, false, T0 + 1s + 100ms));
	words.Say(Word::kMoveEnd, CLAW);
	CHECK(!look(false, true, T0 + 2s));
	CHECK(!look(false, false, T0 + 60s));
	CHECK(words.TakeKiller() == 0u);

	// Both, in frames of their own.
	words.Say(Word::kKillActor, CLAW);
	CHECK(!look(true, false, T0 + 70s));
	words.Say(Word::kMoveEnd, OTHER);
	CHECK(!look(true, false, T0 + 71s));
	CHECK(look(false, false, T0 + 72s));
	CHECK(words.TakeKiller() == CLAW);
	CHECK(!look(false, false, T0 + 73s));

	// The first named nobody, the second does.
	CHECK(words.Say(Word::kKillActor, 0));
	CHECK(!look(true, false, T0 + 80s));
	words.Say(Word::kMoveEnd, CLAW);
	CHECK(look(false, false, T0 + 81s));
	CHECK(words.TakeKiller() == CLAW);
}

TEST("kill moves: the end of a move our player does themself, or of one cut before its words, kills nobody")
{
	KillPairs::Words<std::uint32_t> words;
	CHECK(!words.Say(KillPairs::Word::kMoveEnd, 0));  // the engine names no killer of the one who kills
	CHECK(!words.TakeFresh());

	KillPairs::PairEnd pair;
	CHECK(!pair.Look(false, T0));  // never in one
	CHECK(!pair.Look(true, T0));
	CHECK(!pair.Look(true, T0 + 5s));
	CHECK(!pair.Look(false, T0 + 5s + KillPairs::AFTER_PAIR - 1ms));  // its last word may still come
	CHECK(pair.Look(false, T0 + 5s + KillPairs::AFTER_PAIR));
	CHECK(!pair.Look(false, T0 + 60s));  // once
}

TEST("kill moves: a save has our player standing and the kill comes after it; a load forgets it")
{
	HeldKill saved;
	saved.Note(T0);
	saved.BeforeSave(T0 + 1s);  // the pair is ended before the save
	CHECK(!saved.Due(false, false, T0 + 1s));
	CHECK(saved.Busy(T0 + 1s));
	saved.AfterSave();
	CHECK(saved.Due(false, false, T0 + 2s));

	HeldKill never;  // the save never says it is written
	never.Note(T0);
	never.BeforeSave(T0);
	CHECK(!never.Due(false, false, T0 + KillPairs::SAVE_WITHIN - 1ms));
	CHECK(never.Due(false, false, T0 + KillPairs::SAVE_WITHIN));

	HeldKill loaded;
	loaded.Note(T0);
	loaded.Forget();
	CHECK(!loaded.Busy(T0));
	CHECK(!loaded.Due(false, false, T0 + 1s));
}

TEST("kill moves: no other pair begins on a player whose kill is waiting")
{
	CHECK(!PlayerGrabs::WhyNot({}));
	CHECK(PlayerGrabs::WhyNot({ .killed = true }));
}

TEST("kill moves: the messages take only whole ones, and a blow only with a beginning")
{
	const Protocol::PlayerGrab good{ 1, CLAW, 2, KILL, 7, 0, Blow() };
	CHECK(Protocol::DecodePlayerGrab(Protocol::Encode(good, MT::kPlayerGrab)) == good);
	const auto reads = [&](auto a_change) {
		auto grab = good;
		a_change(grab);
		return Protocol::DecodePlayerGrab(Protocol::Encode(grab, MT::kReportPlayerGrab)).has_value();
	};
	CHECK(!reads([](auto& a_grab) { a_grab.over = 1; }));
	CHECK(!reads([](auto& a_grab) { a_grab.over = Protocol::PlayerGrab::REFUSED; }));
	CHECK(!reads([](auto& a_grab) { a_grab.blow->damage = 0.0f; }));
	CHECK(!reads([](auto& a_grab) { a_grab.blow->damage = std::numeric_limits<float>::quiet_NaN(); }));
	CHECK(!reads([](auto& a_grab) { a_grab.blow->kind = Protocol::HitKind::kExplosion; }));

	const Protocol::PlayerVitals vitals{ 3, 42.5f, true };
	CHECK(Protocol::DecodePlayerVitals(Protocol::Encode(vitals, MT::kPlayerVitals)) == vitals);
	CHECK(!Protocol::DecodePlayerVitals(Protocol::Encode(Protocol::PlayerVitals{ 3, -1.0f, true }, MT::kPlayerVitals)));
	CHECK(!Protocol::DecodePlayerVitals(Protocol::Encode(Protocol::PlayerVitals{ 3, std::numeric_limits<float>::infinity(), true }, MT::kPlayerVitals)));
}

namespace
{
	// Alice runs the Deathclaw, Bob is beside her, Carol too.
	struct Three
	{
		Fixture       f;
		std::uint32_t alice, bob, carol;

		explicit Three(Server::Options a_options = {}) :
			f(std::move(a_options)), alice(JoinAs(f, 1, "Alice")), bob(JoinAs(f, 2, "Bob")), carol(JoinAs(f, 3, "Carol"))
		{
			for (const PeerId peer : { 1, 2, 3 }) {
				Protocol::PlayerState state;
				state.worldspace = 0x3C;
				state.x = 100.0f * static_cast<float>(peer);
				f.fake->Deliver(peer, Protocol::Encode(state));
			}
			f.fake->Deliver(1, Protocol::Encode(std::vector<Protocol::ActorClaim>{ { CLAW, Protocol::ClaimReason::kUnowned } }));
			Clear(f, { 1, 2, 3 });
		}

		std::vector<Protocol::PlayerGrab> Grabs(PeerId a_peer) { return Decoded(Received(f, a_peer), MT::kPlayerGrab, Protocol::DecodePlayerGrab); }
	};
}

TEST("server kill moves: passed on with their blow, and the victim's refusal goes to the runner alone")
{
	Three t;
	t.f.fake->Deliver(1, Protocol::Encode(Protocol::PlayerGrab{ 999, CLAW, t.bob, KILL, 7, 0, Blow() }, MT::kReportPlayerGrab));
	const auto toBob = t.Grabs(2);
	REQUIRE(toBob.size() == 1);
	CHECK((toBob[0] == Protocol::PlayerGrab{ t.alice, CLAW, t.bob, KILL, 7, 0, Blow() }));
	CHECK(t.Grabs(3).size() == 1);
	Clear(t.f, { 1, 2, 3 });

	// Carol can't refuse it for Bob.
	const Protocol::PlayerGrab no{ t.alice, CLAW, t.bob, KILL, 7, Protocol::PlayerGrab::REFUSED };
	t.f.fake->Deliver(3, Protocol::Encode(no, MT::kReportPlayerGrab));
	CHECK(t.Grabs(1).empty());
	CHECK(t.f.LoggedSoon(std::format("refused player {}'s word on another player's kill move", t.carol)));

	t.f.fake->Deliver(2, Protocol::Encode(no, MT::kReportPlayerGrab));
	const auto toAlice = t.Grabs(1);
	REQUIRE(toAlice.size() == 1);
	CHECK((toAlice[0] == Protocol::PlayerGrab{ t.bob, CLAW, t.bob, KILL, 7, Protocol::PlayerGrab::REFUSED }));
	CHECK(t.Grabs(2).empty());
	CHECK(t.Grabs(3).empty());
}

TEST("server kill moves: a player's vitals go to the others as theirs; with the host's rule off neither they nor a kill move do, a grab does")
{
	const Protocol::PlayerVitals vitals{ 999, 42.0f, true };
	{
		Three t;
		t.f.fake->Deliver(2, Protocol::Encode(vitals, MT::kReportVitals));
		const auto told = Decoded(Received(t.f, 1), MT::kPlayerVitals, Protocol::DecodePlayerVitals);
		REQUIRE(told.size() == 1);
		CHECK((told[0] == Protocol::PlayerVitals{ t.bob, 42.0f, true }));
		CHECK(Count(Received(t.f, 2), MT::kPlayerVitals) == 0);
	}
	Server::Options options;
	options.rules.creatureKillMoves = false;
	Three t{ options };
	t.f.fake->Deliver(2, Protocol::Encode(vitals, MT::kReportVitals));
	t.f.fake->Deliver(1, Protocol::Encode(Protocol::PlayerGrab{ 999, CLAW, t.bob, KILL, 7, 0, Blow() }, MT::kReportPlayerGrab));
	CHECK(Count(Received(t.f, 1), MT::kPlayerVitals) == 0);
	CHECK(t.Grabs(2).empty());
	t.f.fake->Deliver(1, Protocol::Encode(Protocol::PlayerGrab{ 999, CLAW, t.bob, KILL, 8 }, MT::kReportPlayerGrab));
	CHECK(t.Grabs(2).size() == 1);
}
