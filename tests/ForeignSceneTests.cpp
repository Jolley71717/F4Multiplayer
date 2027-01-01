#include "Test.h"

#include "game/ForeignScene.h"

#include <chrono>

namespace
{
	using namespace std::chrono_literals;
	using ForeignScene::Verdict;

	constexpr std::uint32_t SEARCH = 0x0019E137;  // a quest's scene of an NPC and the player
	constexpr std::uint32_t OTHER = 0x000835A6;

	const ForeignScene::Clock::time_point T0 = ForeignScene::Clock::time_point{} + 1h;

	// A shared quest's scene, our player in it, played by an NPC another game runs.
	ForeignScene::Facts Theirs(std::uint32_t a_scene = SEARCH)
	{
		return { .scene = a_scene, .shared = true, .foreignNpcs = true };
	}
}

TEST("foreign scene: a scene of an NPC another game runs is stopped once the facts held for the grace")
{
	ForeignScene::Watch watch;
	CHECK(watch.Update(Theirs(), T0) == Verdict::kWait);
	CHECK(watch.Foreign() == SEARCH);  // its NPCs are not claimed meanwhile
	CHECK(watch.Update(Theirs(), T0 + 1s) == Verdict::kWait);
	CHECK(watch.Update(Theirs(), T0 + ForeignScene::GRACE) == Verdict::kStop);
	CHECK(watch.Stops() == 1);
}

TEST("foreign scene: a conversation of ours, an NPC of ours, an unshared quest or no scene keep it")
{
	ForeignScene::Watch watch;
	auto                talking = Theirs();
	talking.talking = true;
	auto ours = Theirs();
	ours.ourNpcs = true;  // one of the scene's NPCs is ours to run: our game plays it
	auto unshared = Theirs();
	unshared.shared = false;
	auto unowned = Theirs();
	unowned.foreignNpcs = false;  // nobody's NPC (or none known): left alone
	const ForeignScene::Facts none{};
	for (const auto& facts : { talking, ours, unshared, unowned, none }) {
		CHECK(watch.Update(facts, T0) == Verdict::kKeep);
		CHECK(watch.Update(facts, T0 + 10s) == Verdict::kKeep);
		CHECK(watch.Foreign() == 0);
	}
	CHECK(watch.Stops() == 0);
}

TEST("foreign scene: a conversation opened during the grace keeps the scene, and the wait starts over after it")
{
	ForeignScene::Watch watch;
	CHECK(watch.Update(Theirs(), T0) == Verdict::kWait);
	auto talking = Theirs();
	talking.talking = true;
	CHECK(watch.Update(talking, T0 + 1s) == Verdict::kKeep);
	// the talk ends: the grace is counted from here
	CHECK(watch.Update(Theirs(), T0 + 2s) == Verdict::kWait);
	CHECK(watch.Update(Theirs(), T0 + 3s) == Verdict::kWait);
	CHECK(watch.Update(Theirs(), T0 + 2s + ForeignScene::GRACE) == Verdict::kStop);
}

TEST("foreign scene: a stop that did not take is asked again after the retry, a few times, then given up")
{
	ForeignScene::Watch watch;
	auto                at = T0;
	CHECK(watch.Update(Theirs(), at) == Verdict::kWait);
	at += ForeignScene::GRACE;
	CHECK(watch.Update(Theirs(), at) == Verdict::kStop);
	CHECK(watch.Update(Theirs(), at + 1s) == Verdict::kWait);
	at += ForeignScene::RETRY;
	CHECK(watch.Update(Theirs(), at) == Verdict::kStop);
	at += ForeignScene::RETRY;
	CHECK(watch.Update(Theirs(), at) == Verdict::kStop);
	CHECK(watch.GaveUp());
	at += ForeignScene::RETRY;
	CHECK(watch.Update(Theirs(), at) == Verdict::kWait);
	CHECK(watch.Stops() == 3);
	// scene over: the next one starts afresh
	CHECK(watch.Update({}, at + 1s) == Verdict::kKeep);
	CHECK(!watch.GaveUp());
	CHECK(watch.Update(Theirs(OTHER), at + 2s) == Verdict::kWait);
	CHECK(watch.Update(Theirs(OTHER), at + 2s + ForeignScene::GRACE) == Verdict::kStop);
}

TEST("foreign scene: another scene taking the place of the watched one starts the wait over")
{
	ForeignScene::Watch watch;
	CHECK(watch.Update(Theirs(SEARCH), T0) == Verdict::kWait);
	CHECK(watch.Update(Theirs(OTHER), T0 + 1s) == Verdict::kWait);
	CHECK(watch.Update(Theirs(OTHER), T0 + 2s) == Verdict::kWait);
	CHECK(watch.Update(Theirs(OTHER), T0 + 1s + ForeignScene::GRACE) == Verdict::kStop);
}

namespace
{
	constexpr std::uint32_t V81 = 0x000B8464;
	constexpr std::uint32_t INTERCOM = 0x000B8583;  // Vault 81's first talk at the intercom

	// A talk with a thing of a shared quest that a friend's stage began here, its menu open.
	ForeignScene::Facts FriendsTalk(std::uint32_t a_scene = INTERCOM)
	{
		return { .scene = a_scene, .menu = true, .shared = true, .anyNpc = false, .playerTalk = true, .friendBegan = true };
	}
}

TEST("foreign scene: a talk with a thing that a friend's stage began is stopped after the grace, its menu open yet or not")
{
	for (const bool menu : { true, false }) {
		for (const auto scene : { INTERCOM, 0x000495D6u, 0x0600A5ABu, 0x0600B003u, 0x0600FF7Cu, 0x06021AF1u }) {  // the Cabot House's intercom, Gage's
			auto facts = FriendsTalk(scene);
			facts.menu = menu;
			ForeignScene::Watch watch;
			CHECK(watch.Update(facts, T0) == Verdict::kWait);
			CHECK(watch.Update(facts, T0 + ForeignScene::GRACE - 1ms) == Verdict::kWait);
			CHECK(watch.Update(facts, T0 + ForeignScene::GRACE) == Verdict::kStop);
		}
	}
}

TEST("foreign scene: a talk with a thing stays when our player began it, has no lines to choose, isn't shared, has an NPC in it, or would stop its quest")
{
	auto ourPress = FriendsTalk();
	ourPress.talking = true;  // they used the intercom itself
	auto ourStage = FriendsTalk();
	ourStage.friendBegan = false;  // Starts: a press on the console, a stage of our own, or no friend's stage at all
	auto noLines = FriendsTalk();
	noLines.playerTalk = false;
	auto unshared = FriendsTalk();
	unshared.shared = false;
	auto npc = FriendsTalk();
	npc.anyNpc = true;  // one with a part in it who is far away, or whom nobody shares
	auto ourNpc = FriendsTalk();
	ourNpc.anyNpc = ourNpc.ourNpcs = true;
	auto endsQuest = FriendsTalk();
	endsQuest.endsQuest = true;
	for (const auto& facts : { ourPress, ourStage, noLines, unshared, npc, ourNpc, endsQuest }) {
		ForeignScene::Watch watch;
		CHECK(watch.Update(facts, T0) == Verdict::kKeep);
		CHECK(watch.Update(facts, T0 + 10s) == Verdict::kKeep);
		CHECK(watch.Stops() == 0);
	}
	auto theirs = Theirs();
	theirs.endsQuest = true;  // with another game's NPCs in it, as before
	CHECK(ForeignScene::IsForeign(theirs));
}

TEST("foreign scene starts: a friend's stage began a scene of its quest that came within the window, and no other")
{
	using ForeignScene::BEGAN_WITHIN;
	const auto byFriend = [](std::uint32_t a_quest, auto a_after) {
		ForeignScene::Starts starts;
		starts.FriendStage(V81, T0);
		return starts.ByFriend(INTERCOM, a_quest, {}, T0 + a_after);
	};
	CHECK(byFriend(V81, 2s));
	CHECK(byFriend(V81, BEGAN_WITHIN - 1ms));
	CHECK(!byFriend(V81, BEGAN_WITHIN));
	CHECK(!byFriend(0x000229E6, 2s));  // another quest's

	ForeignScene::Starts starts;
	CHECK(!starts.ByFriend(INTERCOM, V81, {}, T0));
	starts.FriendStage(V81, T0 + 1s);
	CHECK(!starts.ByFriend(INTERCOM, V81, {}, T0 + 2s));  // it was playing already
	CHECK(!starts.ByFriend(0, 0, {}, T0 + 3s));
	CHECK(starts.ByFriend(INTERCOM, V81, {}, T0 + 4s));   // a new one
	CHECK(starts.ByFriend(INTERCOM, V81, {}, T0 + 10min));  // and for as long as it plays
	starts.Clear();
	CHECK(!starts.ByFriend(INTERCOM, V81, {}, T0 + 10min));
}

TEST("foreign scene starts: our player's press or own stage of the quest makes the scene theirs, seen before it or a moment after, also when both players press at about the same time")
{
	using ForeignScene::BEGAN_WITHIN;
	for (const auto at : { -20s, -1s, 0s, 1s }) {  // around the scene's beginning
		ForeignScene::Starts pressed;
		pressed.FriendStage(V81, T0 - 2s);
		(void)pressed.ByFriend(INTERCOM, V81, {}, T0);
		CHECK(!pressed.ByFriend(INTERCOM, V81, T0 + at, T0 + 1s));

		ForeignScene::Starts stage;
		stage.FriendStage(V81, T0 - 2s);
		if (at < 0s) {
			stage.OwnStage(V81, T0 + at);
		}
		(void)stage.ByFriend(INTERCOM, V81, {}, T0);
		stage.OwnStage(V81, T0 + at);
		CHECK(!stage.ByFriend(INTERCOM, V81, {}, T0 + 1s));
	}
	// Long before, or another quest's: not what began it.
	ForeignScene::Starts starts;
	starts.OwnStage(V81, T0 - BEGAN_WITHIN);
	starts.OwnStage(0x000229E6, T0);
	starts.FriendStage(V81, T0 - 2s);
	CHECK(starts.ByFriend(INTERCOM, V81, T0 - BEGAN_WITHIN, T0));
}

TEST("foreign scene starts: a stage done here that nobody can place yet keeps the scene until it is known to be a friend's")
{
	ForeignScene::Starts starts;
	starts.FriendStage(V81, T0);
	starts.Doubt(V81, true);
	CHECK(!starts.ByFriend(INTERCOM, V81, {}, T0 + 1s));
	starts.Doubt(0x000229E6, true);  // another quest's
	starts.Doubt(V81, false);  // a friend has it too
	CHECK(starts.ByFriend(INTERCOM, V81, {}, T0 + 2s));
	starts.Doubt(V81, true);
	starts.OwnStage(V81, T0 + 5s);  // no friend has it
	starts.Doubt(V81, false);
	CHECK(!starts.ByFriend(INTERCOM, V81, {}, T0 + 6s));
}

TEST("foreign scene: why a talk that came after a friend's stage stays is told once a scene, after the grace")
{
	using Began = ForeignScene::Starts::Began;
	const auto why = [](const ForeignScene::Facts& a_facts, const Began& a_began) {
		ForeignScene::Stays stays;
		CHECK(!stays.Update(a_facts, a_began, T0));
		CHECK(!stays.Update(a_facts, a_began, T0 + ForeignScene::GRACE - 1ms));
		const auto told = stays.Update(a_facts, a_began, T0 + ForeignScene::GRACE);
		CHECK(!stays.Update(a_facts, a_began, T0 + 1min));  // once
		return told.value_or("untold");
	};
	auto ours = FriendsTalk();
	ours.friendBegan = false;
	CHECK(why(ours, { .friendStage = true, .ownStage = true }) == "a stage of the quest was done by this game's own play");
	CHECK(why(ours, { .friendStage = true, .pressed = true }) == "our player used its speaker or something the quest holds");
	CHECK(why(ours, { .friendStage = true, .ownStage = true, .pressed = true }) ==
		  "our player used its speaker or something the quest holds; a stage of the quest was done by this game's own play");
	auto talking = FriendsTalk();
	talking.talking = true;
	CHECK(why(talking, { .friendStage = true }) == "our player used its speaker or something the quest holds");
	auto npc = FriendsTalk();
	npc.anyNpc = true;
	CHECK(why(npc, { .friendStage = true }) == "an NPC has a part in it");
	auto ends = FriendsTalk();
	ends.endsQuest = true;
	CHECK(why(ends, { .friendStage = true }) == "it stops its quest as it ends");
	// Nothing to tell: it is stopped, no friend's stage came, it is in doubt yet, no lines to choose, or not a shared quest's.
	CHECK(why(FriendsTalk(), { .friendStage = true }) == "untold");
	CHECK(why(ours, { .ownStage = true }) == "untold");
	CHECK(why(ours, { .friendStage = true, .doubt = true }) == "untold");
	auto noLines = ours;
	noLines.playerTalk = false;
	CHECK(why(noLines, { .friendStage = true, .ownStage = true }) == "untold");
	auto unshared = ours;
	unshared.shared = false;
	CHECK(why(unshared, { .friendStage = true, .ownStage = true }) == "untold");

	// The next scene, or the same one again after it was left, is told anew.
	ForeignScene::Stays stays;
	const Began         own{ .friendStage = true, .ownStage = true };
	(void)stays.Update(ours, own, T0);
	CHECK(stays.Update(ours, own, T0 + 2s).has_value());
	(void)stays.Update({}, {}, T0 + 3s);
	CHECK(!stays.Update(ours, own, T0 + 4s));
	CHECK(stays.Update(ours, own, T0 + 6s).has_value());
}

TEST("foreign scene guard: a stage of the quest set here after a stop is held back for the window, then reported")
{
	ForeignScene::Guard guard;
	CHECK(!guard.Holds(0x0001E64E, T0));  // nothing stopped
	guard.Stopped(0x0001E64E, T0);
	CHECK(guard.Holds(0x0001E64E, T0));
	CHECK(guard.Holds(0x0001E64E, T0 + 9s));
	CHECK(!guard.Holds(0x0001E64E, T0 + ForeignScene::HOLD_BACK));
	CHECK(!guard.Holds(0x0001E64E, T0 + 30s));
}

TEST("foreign scene guard: only the stopped scene's quest is held, and a second stop renews the window")
{
	ForeignScene::Guard guard;
	guard.Stopped(0x0001E64E, T0);
	CHECK(!guard.Holds(0x000229E6, T0 + 1s));
	guard.Stopped(0x0001E64E, T0 + 8s);
	CHECK(guard.Holds(0x0001E64E, T0 + 15s));
	CHECK(!guard.Holds(0x0001E64E, T0 + 19s));
}

TEST("foreign scene guard: the other game's stage of the quest after the stop ends the hold, one before it does not")
{
	ForeignScene::Guard guard;
	guard.Stopped(0x0001E64E, T0 + 5s);
	CHECK(guard.Holds(0x0001E64E, T0 + 6s, T0 + 2s));  // theirs came before the stop
	CHECK(guard.Holds(0x0001E64E, T0 + 6s, std::nullopt));
	CHECK(!guard.Holds(0x0001E64E, T0 + 7s, T0 + 6s));  // theirs came after: what is set here may be theirs
	guard.Clear();
	CHECK(!guard.Holds(0x0001E64E, T0 + 6s));
}

TEST("foreign scene: a menu the scene opened, its NPCs all another game's and no activation of ours, is stopped")
{
	ForeignScene::Talk talk;
	auto               facts = Theirs();
	facts.menu = true;
	facts.talking = talk.Update(true, false);  // no activation of its speaker by our player
	CHECK(!facts.talking);
	CHECK(ForeignScene::IsForeign(facts));
	ForeignScene::Watch watch;
	CHECK(watch.Update(facts, T0) == Verdict::kWait);
	CHECK(watch.Foreign() == SEARCH);  // its NPCs are not claimed meanwhile
	CHECK(watch.Update(facts, T0 + ForeignScene::GRACE) == Verdict::kStop);
}

TEST("foreign scene: a menu our own E opened is left alone, for as long as it is open")
{
	ForeignScene::Talk talk;
	auto               facts = Theirs();
	facts.menu = true;
	facts.talking = talk.Update(true, true);
	CHECK(facts.talking);
	CHECK(!ForeignScene::IsForeign(facts));
	// the activation is old by now, the same menu is still ours
	CHECK(talk.Update(true, false));
	ForeignScene::Watch watch;
	CHECK(watch.Update(facts, T0 + 30s) == Verdict::kKeep);
	// closed: the next menu is judged afresh
	CHECK(!talk.Update(false, false));
	CHECK(!talk.Update(true, false));
}

TEST("foreign scene: an NPC of ours in the scene keeps it and its menu, whoever opened the menu")
{
	auto facts = Theirs();
	facts.menu = true;
	facts.ourNpcs = true;
	CHECK(!ForeignScene::IsForeign(facts));
	ForeignScene::Watch watch;
	CHECK(watch.Update(facts, T0 + 30s) == Verdict::kKeep);
}

TEST("foreign scene: a menu of an unshared quest's scene, or with no scene, is left alone")
{
	auto unshared = Theirs();
	unshared.menu = true;
	unshared.shared = false;
	CHECK(!ForeignScene::IsForeign(unshared));
	ForeignScene::Facts none;
	none.menu = true;
	CHECK(!ForeignScene::IsForeign(none));
}

TEST("foreign scene: a menu the scene opens again after being stopped is stopped again, not taken for ours")
{
	ForeignScene::Talk  talk;
	ForeignScene::Watch watch;
	auto                facts = Theirs();
	facts.menu = true;
	facts.talking = talk.Update(true, false);
	CHECK(watch.Update(facts, T0) == Verdict::kWait);
	CHECK(watch.Update(facts, T0 + ForeignScene::GRACE) == Verdict::kStop);
	// the stop closed the menu, the scene opened it once more
	facts.talking = talk.Update(false, false);
	facts.talking = talk.Update(true, false);
	CHECK(!facts.talking);
	CHECK(watch.Update(facts, T0 + ForeignScene::GRACE + ForeignScene::RETRY) == Verdict::kStop);
	CHECK(watch.Stops() == 2);
}

TEST("foreign scene: our E seen a look after the menu opened still makes it ours, before the stop")
{
	ForeignScene::Talk  talk;
	ForeignScene::Watch watch;
	auto                facts = Theirs();
	facts.menu = true;
	facts.talking = talk.Update(true, false);  // the menu is up, the activation not drained yet
	CHECK(watch.Update(facts, T0) == Verdict::kWait);
	facts.talking = talk.Update(true, true);  // WorldSync's frame passed it on
	CHECK(facts.talking);
	CHECK(!ForeignScene::IsForeign(facts));
	CHECK(watch.Update(facts, T0 + ForeignScene::GRACE) == Verdict::kKeep);
	CHECK(watch.Stops() == 0);
}

TEST("foreign scene: a talk our player began with a copy of a friend's spawn is ours (a recruited settler's clinic)")
{
	constexpr std::uint32_t CLINIC = 0x0005FD39;  // the doctor's scene, of a quest the session shares
	constexpr std::uint32_t COPY = 0xFF00108D;    // the settler's copy here: a runtime id no other game knows

	CHECK(ForeignScene::Pressed(COPY, true) == COPY);
	CHECK(ForeignScene::Pressed(COPY, false) == 0);  // somebody else's press
	CHECK(ForeignScene::Pressed(0, true) == 0);

	const auto talked = [&](std::uint32_t a_pressed) {
		ForeignScene::Talk talk;
		auto               facts = Theirs(CLINIC);
		facts.menu = true;
		facts.playerTalk = true;
		facts.talking = talk.Update(true, a_pressed == COPY);
		ForeignScene::Watch watch;
		watch.Update(facts, T0);
		return watch.Update(facts, T0 + ForeignScene::GRACE);
	};
	CHECK(talked(ForeignScene::Pressed(COPY, true)) != Verdict::kStop);
	CHECK(talked(0) == Verdict::kStop);  // one the scene opened by itself is still the other game's
}

namespace
{
	constexpr std::uint32_t DOCTORS = 0x0005F76B;  // the doctors' quest, shared
	constexpr std::uint32_t TALK = 0x0005FD39;     // its talk
	constexpr std::uint32_t CLOSING = 0x0005FD41;  // the scene the treatment starts
	constexpr std::uint32_t DOCTOR = 0xFF00108D;   // a friend's copy of the host's settler

	// One player's game at the clinic, looked at as Dialogue does. The settler stays the host's to run throughout.
	struct Clinic
	{
		ForeignScene::Talk         talk;
		ForeignScene::Chain        chain;
		ForeignScene::Watch        watch;
		ForeignScene::Chain::Facts known{ .speakerIn = true };

		Verdict Look(std::uint32_t a_scene, std::uint32_t a_quest, bool a_menu, bool a_pressed, ForeignScene::Clock::time_point a_now)
		{
			ForeignScene::Facts facts{ .scene = a_scene, .menu = a_menu, .shared = true, .foreignNpcs = a_scene != 0, .playerTalk = true };
			facts.talking = talk.Update(a_menu, a_pressed);
			chain.Follow(a_scene, a_quest, facts.talking, a_pressed ? DOCTOR : 0, a_now);
			facts.chained = !facts.talking && a_scene != 0 && chain.Ours(known);
			return watch.Update(facts, a_now);
		}
		// Our player's talk with the doctor, its last look at T0.
		void Talked()
		{
			CHECK(Look(TALK, DOCTORS, true, true, T0 - 20s) == Verdict::kKeep);
			CHECK(Look(TALK, DOCTORS, true, false, T0) == Verdict::kKeep);
		}
		// Whether a scene that began at a_at and plays on is stopped.
		bool Stopped(std::uint32_t a_scene, std::uint32_t a_quest, ForeignScene::Clock::time_point a_at)
		{
			bool stopped = false;
			for (auto at = a_at; at <= a_at + 8s; at += 100ms) {
				stopped = Look(a_scene, a_quest, false, false, at) == Verdict::kStop || stopped;
			}
			return stopped;
		}
	};
}

TEST("foreign scene chain: the scene our talk with a copy of a spawn leads to stays once the menu has closed (the doctor's closing scene)")
{
	Clinic straight;
	straight.Talked();
	CHECK(!straight.Stopped(CLOSING, DOCTORS, T0 + 100ms));

	Clinic later;  // out of any scene for a moment first
	later.Talked();
	CHECK(later.Look(0, 0, false, false, T0 + 100ms) == Verdict::kKeep);
	CHECK(!later.Stopped(CLOSING, DOCTORS, T0 + 3s));

	Clinic early;  // it began before the menu had closed
	early.Talked();
	CHECK(early.Look(CLOSING, DOCTORS, true, false, T0 + 100ms) == Verdict::kKeep);
	CHECK(!early.Stopped(CLOSING, DOCTORS, T0 + 200ms));

	Clinic late;  // the settler comes into it a look later
	late.Talked();
	late.known.speakerIn = false;
	CHECK(late.Look(CLOSING, DOCTORS, false, false, T0 + 100ms) == Verdict::kWait);
	late.known.speakerIn = true;
	CHECK(!late.Stopped(CLOSING, DOCTORS, T0 + 200ms));
}

TEST("foreign scene chain: a scene that goes on from the closing one stays too, however long that one took")
{
	Clinic clinic;
	clinic.Talked();
	CHECK(!clinic.Stopped(CLOSING, DOCTORS, T0 + 100ms));  // 8 s of it
	CHECK(!clinic.Stopped(OTHER, DOCTORS, T0 + 8200ms));
	CHECK(clinic.Look(0, 0, false, false, T0 + 17s) == Verdict::kKeep);
	CHECK(clinic.Stopped(CLOSING, DOCTORS, T0 + 30s));  // long after
}

TEST("foreign scene chain: a scene too long after our talk, without its speaker, or of another quest is the other game's as before")
{
	const auto stopped = [](std::uint32_t a_quest, auto a_after, bool a_speakerIn) {
		Clinic clinic;
		clinic.Talked();
		clinic.Look(0, 0, false, false, T0 + 10ms);
		clinic.known.speakerIn = a_speakerIn;
		return clinic.Stopped(CLOSING, a_quest, T0 + a_after);
	};
	CHECK(!stopped(DOCTORS, ForeignScene::CHAINED_WITHIN - 1ms, true));
	CHECK(stopped(DOCTORS, ForeignScene::CHAINED_WITHIN, true));
	CHECK(stopped(DOCTORS, 1s, false));
	CHECK(stopped(V81, 1s, true));
}

TEST("foreign scene chain: a scene another player's talk began is stopped, also with several friends at one doctor")
{
	Clinic never;  // our player never talked to the doctor
	CHECK(never.Stopped(CLOSING, DOCTORS, T0));

	Clinic menu;  // the scene opened a menu here by itself: no talk of ours, so nothing goes on from it
	CHECK(menu.Look(TALK, DOCTORS, true, false, T0) == Verdict::kWait);
	CHECK(menu.Stopped(CLOSING, DOCTORS, T0 + 100ms));

	Clinic stage;  // ours is just over, and a friend's stage of the quest was set here
	stage.Talked();
	stage.known.friendStage = true;
	CHECK(stage.Stopped(CLOSING, DOCTORS, T0 + 1s));

	Clinic talks;  // ours is just over, and a friend talks to the doctor now
	talks.Talked();
	talks.known.friendTalks = true;
	CHECK(talks.Stopped(CLOSING, DOCTORS, T0 + 1s));

	Clinic ours;  // a friend whose talk begins while our closing scene plays takes nothing from us
	ours.Talked();
	CHECK(ours.Look(CLOSING, DOCTORS, false, false, T0 + 100ms) == Verdict::kKeep);
	ours.known.friendTalks = ours.known.friendStage = true;
	CHECK(!ours.Stopped(CLOSING, DOCTORS, T0 + 200ms));
}

TEST("foreign scene chain: a scene that played before our talk is not ours after it, and a new talk or a load starts afresh")
{
	Clinic before;
	CHECK(before.Look(SEARCH, DOCTORS, false, false, T0 - 30s) == Verdict::kWait);
	CHECK(before.Look(SEARCH, DOCTORS, true, true, T0) == Verdict::kKeep);
	CHECK(before.Stopped(SEARCH, DOCTORS, T0 + 100ms));

	Clinic loaded;
	loaded.Talked();
	loaded.chain.Clear();
	CHECK(loaded.chain.Speaker() == 0);
	CHECK(loaded.Stopped(CLOSING, DOCTORS, T0 + 1s));

	Clinic next;  // a talk in another quest after the doctor's: the doctor's scenes no longer follow
	next.Talked();
	next.Look(0, 0, false, false, T0 + 100ms);
	next.Look(INTERCOM, V81, true, true, T0 + 1s);
	CHECK(next.Stopped(CLOSING, DOCTORS, T0 + 2s));
}
