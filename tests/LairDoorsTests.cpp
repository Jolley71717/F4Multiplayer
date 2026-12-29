// The Mechanist's lair doors (src/game/LairDoors.h), driven through the session server. A door control opens its doors for
// the player whose robot scanned it, in that player's game alone. The control's being open is shared, one way only, and the
// others' own controls are asked to open by their own script.

#include "ServerFixture.h"

#include "game/DoorShare.h"
#include "game/LairDoors.h"

#include <map>
#include <optional>
#include <set>
#include <vector>

using namespace TestServer;

namespace
{
	using RS = Protocol::RefState;
	using Packets = std::vector<std::vector<std::uint8_t>>;
	using Clock = LairDoors::Clock;
	using State = LairDoors::State;
	using Step = LairDoors::Step;
	using Why = LairDoors::Why;
	using namespace std::chrono_literals;

	constexpr std::uint32_t ENTRANCE = 0x01007991;  // sets the lair's stages 100 and 101
	constexpr std::uint32_t OVERLOOK = 0x01004D3E;
	constexpr std::uint32_t BOSS_ROOM = 0x01004D60;

	// One game's lair, its controls judged as WorldSync judges them: what it says (LookAtLairControls) and what it takes
	// from the server (OfferRefState, TryApplyLairControl).
	struct LairGame
	{
		std::map<std::uint32_t, State> controls{ { ENTRANCE, State::kShut }, { OVERLOOK, State::kShut }, { BOSS_ROOM, State::kShut } };
		std::map<std::uint32_t, RS>    pending;
		DoorShare::Book                known;
		LairDoors::Book                book;
		LairDoors::Quests              quests{ .lairRuns = true, .storyStarted = true };
		bool                           inLair = true;
		bool                           fighting = false;
		Clock::time_point              now{ 1h };
		int                            asked = 0, said = 0;

		// Our own robot scans the control, and the script goes green.
		void RobotOpens(std::uint32_t a_ref) { controls[a_ref] = State::kOpen; }

		// The player steps into the boss room: our lair shuts every control.
		void Seal()
		{
			quests.lairSealed = true;
			for (auto& [ref, state] : controls) {
				state = State::kShut;
			}
		}

		// The lockdown ends: our lair opens every control.
		void Release()
		{
			quests.lairReleased = quests.storyReleased = true;
			for (auto& [ref, state] : controls) {
				state = State::kOpen;
			}
		}

		// A look at every control, half a second after the last.
		Packets Look()
		{
			now += DoorShare::POLL_INTERVAL;
			Packets out;
			for (const auto& [ref, state] : controls) {
				if (inLair && LairDoors::EndedElsewhere(quests) && state == State::kShut) {
					pending.try_emplace(ref, RS{ ref, RS::kYes });
				}
				if (!inLair || !book.News(ref, state, pending.contains(ref))) {
					continue;
				}
				RS word{ ref };
				word.open = RS::kYes;
				known.Sent(word);
				book.Told(ref);
				++said;
				out.push_back(Protocol::Encode(word, MT::kReportRefState));
			}
			return out;
		}

		bool TryApply(const RS& a_state)
		{
			if (a_state.open != RS::kYes) {
				return true;
			}
			auto&      state = controls.at(a_state.refId);
			const auto ruling = LairDoors::Decide(inLair ? state : State::kUnread, true, a_state.refId == ENTRANCE, quests, book.AskedAt(a_state.refId), now);
			if (ruling.step == Step::kDone) {
				book.Told(a_state.refId);
				return true;
			}
			if (ruling.step == Step::kOpen) {
				book.Asked(a_state.refId, now);
				++asked;
				state = fighting ? State::kTrying : State::kMoving;
			}
			return false;
		}

		void Take(const Packets& a_packets)
		{
			auto states = Decoded(a_packets, MT::kRefStateChanged, Protocol::DecodeRefState);
			for (const auto& world : WorldStates(a_packets)) {
				states.insert(states.end(), world.refStates.begin(), world.refStates.end());
			}
			for (const auto& state : states) {
				if (known.Take(state) && !TryApply(state)) {
					pending[state.refId] = state;
				}
			}
		}

		// Some seconds on: the scripts finish what they were doing, and what waits is tried again.
		void Settle()
		{
			for (int i = 0; i < 4; ++i) {
				now += 5s;
				for (auto& [ref, state] : controls) {
					if (state == State::kMoving || (state == State::kTrying && !fighting)) {
						state = State::kOpen;
					}
				}
				std::erase_if(pending, [&](const auto& a_entry) { return TryApply(a_entry.second); });
			}
		}
	};

	void Send(Fixture& a_f, PeerId a_peer, const Packets& a_packets)
	{
		for (const auto& packet : a_packets) {
			a_f.fake->Deliver(a_peer, packet);
		}
	}
}

TEST("lair doors: a control's script state, and only of the control that runs the doors")
{
	CHECK(LairDoors::StateOf("GreenOn", true) == State::kOpen);
	CHECK(LairDoors::StateOf("greenon", true) == State::kOpen);
	CHECK(LairDoors::StateOf("RedOn", true) == State::kShut);
	CHECK(LairDoors::StateOf("RedOff", true) == State::kShut);
	CHECK(LairDoors::StateOf("RedBlinking", true) == State::kTrying);
	CHECK(LairDoors::StateOf("Busy", true) == State::kMoving);
	CHECK(LairDoors::StateOf("", true) == State::kMoving);
	CHECK(LairDoors::StateOf("GreenOn", false) == State::kUnread);  // its cell isn't loaded yet
	CHECK(LairDoors::StateOf("Busy", false) == State::kUnread);     // the second control, for good
}

TEST("lair doors: when a friend's open control opens ours")
{
	const Clock::time_point now{ 1h };
	const LairDoors::Quests playing{ .lairRuns = true, .storyStarted = true };
	const auto              decide = [&](State a_state, const LairDoors::Quests& a_quests, bool a_setsStages = false, std::optional<Clock::time_point> a_asked = {}) {
		return LairDoors::Decide(a_state, true, a_setsStages, a_quests, a_asked, now);
	};
	CHECK(decide(State::kShut, playing).step == Step::kOpen);
	CHECK(decide(State::kTrying, playing).step == Step::kOpen);  // held back by the overlook's scene, or a fight
	CHECK(decide(State::kOpen, playing).step == Step::kDone);
	CHECK((decide(State::kMoving, playing) == LairDoors::Ruling{ Step::kWait, Why::kMoving }));
	CHECK((decide(State::kUnread, playing) == LairDoors::Ruling{ Step::kWait, Why::kNotReady }));
	CHECK(LairDoors::Decide(State::kOpen, false, false, playing, {}, now).step == Step::kWait);

	// Asked once, and again only after a while.
	CHECK((decide(State::kShut, playing, false, now - 1s) == LairDoors::Ruling{ Step::kWait, Why::kAsked }));
	CHECK(decide(State::kShut, playing, false, now - LairDoors::ASK_AGAIN).step == Step::kOpen);

	// Our own boss fight keeps its doors shut until our lair, or a friend's, is over.
	auto fight = playing;
	fight.lairSealed = true;
	CHECK((decide(State::kShut, fight) == LairDoors::Ruling{ Step::kWait, Why::kSealed }));
	auto over = fight;
	over.lairReleased = true;
	CHECK(decide(State::kShut, over).step == Step::kOpen);
	over = fight;
	over.storyReleased = true;
	CHECK(decide(State::kShut, over).step == Step::kOpen);

	// The entrance's control moves the story on, so not before our game has begun it.
	CHECK((decide(State::kShut, { .lairRuns = true }, true) == LairDoors::Ruling{ Step::kWait, Why::kStory }));
	CHECK((decide(State::kShut, { .storyStarted = true }, true) == LairDoors::Ruling{ Step::kWait, Why::kStory }));
	CHECK(decide(State::kShut, playing, true).step == Step::kOpen);
	CHECK(decide(State::kShut, { .lairEntered = true }, true).step == Step::kOpen);
	CHECK(decide(State::kShut, {}, false).step == Step::kOpen);
}

TEST("lair doors: a door one player's robot opens is open for four players, whoever hosts, and is asked for once")
{
	for (const auto opener : { PeerId{ 1 }, PeerId{ 3 } }) {  // the host's robot, then a friend's
		Fixture                    f;
		std::map<PeerId, LairGame> games;
		for (const auto peer : { PeerId{ 1 }, PeerId{ 2 }, PeerId{ 3 }, PeerId{ 4 } }) {
			JoinAs(f, peer, std::format("Player{}", peer));
			games.try_emplace(peer);
		}
		Clear(f, { 1, 2, 3, 4 });
		games[opener].RobotOpens(OVERLOOK);
		Send(f, opener, games[opener].Look());
		for (auto& [peer, game] : games) {
			game.Take(Received(f, peer));
			game.Settle();
			CHECK(game.controls[OVERLOOK] == State::kOpen);
			CHECK(game.controls[ENTRANCE] == State::kShut);
			CHECK(game.asked == (peer == opener ? 0 : 1));
			CHECK(game.Look().empty());  // nobody says it back, nor again
			CHECK(game.said == (peer == opener ? 1 : 0));
		}
	}
}

TEST("lair doors: a player who comes to the lair later, or joins later, finds the door open")
{
	Server::Options options;
	options.worldStateRefill = std::chrono::milliseconds(1);
	Fixture f{ options };
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	LairGame host, away, late;
	away.inLair = false;
	host.RobotOpens(ENTRANCE);
	Send(f, 1, host.Look());
	away.Take(Received(f, 2));
	away.Settle();
	CHECK(away.controls[ENTRANCE] == State::kShut);
	CHECK(away.asked == 0);
	away.inLair = true;
	away.Settle();
	CHECK(away.controls[ENTRANCE] == State::kOpen);

	REQUIRE(f.Join(3, Fixture::MakeHello("Carol")));
	late.Take(Received(f, 3));
	late.Settle();
	CHECK(late.controls[ENTRANCE] == State::kOpen);
}

TEST("lair doors: a door open in a save from before is said once, and again in the next session")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	LairGame host, friendGame;
	host.controls[OVERLOOK] = State::kOpen;
	Send(f, 1, host.Look());
	friendGame.Take(Received(f, 2));
	friendGame.Settle();
	CHECK(friendGame.controls[OVERLOOK] == State::kOpen);
	CHECK(host.Look().empty());
	host.book.OnWelcome();
	CHECK(host.Look().size() == 1);
}

TEST("lair doors: the boss fight's shutting is said to nobody, and a friend's word waits until it is over")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	LairGame host, friendGame;
	host.RobotOpens(BOSS_ROOM);
	Send(f, 1, host.Look());
	friendGame.Take(Received(f, 2));
	friendGame.Settle();

	// The host is sealed in. The friend's door stays open, to come in by.
	host.Seal();
	CHECK(host.Look().empty());
	CHECK(friendGame.controls[BOSS_ROOM] == State::kOpen);

	// The friend's robot opens another. It is not opened in the host's fight.
	friendGame.RobotOpens(OVERLOOK);
	Send(f, 2, friendGame.Look());
	host.Take(Received(f, 1));
	host.Settle();
	CHECK(host.controls[OVERLOOK] == State::kShut);
	CHECK(host.asked == 0);

	// The friend was sealed in as well, and their own lair never gets to its end. The host's end opens theirs.
	friendGame.Seal();
	CHECK(friendGame.Look().empty());
	host.Release();
	host.Settle();
	Send(f, 1, host.Look());
	friendGame.Take(Received(f, 2));
	friendGame.Settle();
	CHECK(friendGame.controls[BOSS_ROOM] == State::kShut);
	friendGame.quests.storyReleased = true;  // DLC01MQ05 1000 comes with the story
	CHECK(friendGame.Look().empty());
	friendGame.Settle();
	CHECK(friendGame.controls[OVERLOOK] == State::kOpen);  // the one their own robot had opened, which nobody says again
	CHECK(friendGame.controls[BOSS_ROOM] == State::kOpen);
	CHECK(friendGame.controls[ENTRANCE] == State::kOpen);
}

TEST("lair doors: asked in a fight, the control opens once the fight is over")
{
	Fixture f;
	JoinAs(f, 1, "Alice");
	JoinAs(f, 2, "Bob");
	Clear(f, { 1, 2 });
	LairGame host, friendGame;
	friendGame.fighting = true;
	host.RobotOpens(OVERLOOK);
	Send(f, 1, host.Look());
	friendGame.Take(Received(f, 2));
	friendGame.Settle();
	CHECK(friendGame.controls[OVERLOOK] == State::kTrying);
	friendGame.fighting = false;
	friendGame.Settle();
	CHECK(friendGame.controls[OVERLOOK] == State::kOpen);
	CHECK(friendGame.Look().empty());
}

TEST("lair doors: the security doors behind the entrance are shared as plain doors, open in an old save too")
{
	CHECK(DoorShare::IsQuiet("DLC01:DLC01Lair_SecurityDoorScript"));
	CHECK(DoorShare::SharesOpen({ .door = true, .scripts = 1, .quietScripts = 1 }));
	CHECK(DoorShare::SaysOpen("dlc01:dlc01lair_securitydoorscript"));
	CHECK(!DoorShare::SaysOpen("ChainedDoor"));
	CHECK(!DoorShare::SaysOpen(""));
}
