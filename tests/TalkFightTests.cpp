#include "Test.h"

#include "game/SceneHold.h"
#include "game/StageLog.h"
#include "game/StageRules.h"
#include "game/TalkFight.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace
{
	using namespace std::chrono_literals;
	using Clock = TalkFight::Clock;
	using TalkFight::InCombat;
	using StageRules::File;
	using StageRules::Verdict;

	constexpr std::uint32_t DN121 = 0x00026340;       // Out of the Fire
	constexpr std::uint32_t SLAG_TALK = 0x00133D1E;   // Slag's talk, of DN121
	constexpr std::uint32_t OTHER_QUEST = 0x000229E5;
	constexpr std::uint32_t OTHER_TALK = 0x000A183C;
	constexpr std::uint16_t FIGHT = 450;              // the boss room turned on the player
	constexpr auto          POLL = 500ms;

	const Clock::time_point T0 = Clock::time_point{} + 1h;

	// One player's game, as far as a friend's fight in this player's talk goes: the talk, the stages waiting, and the friends
	// as this game sees them. The queue, the judge and the hold are the mod's own.
	struct Game
	{
		struct Friend
		{
			bool close = false;
			bool up = true;
			bool onTheWay = false;
		};

		Clock::time_point               now = T0;
		std::map<std::uint32_t, Friend> friends;
		std::uint32_t                   scene = 0;
		std::uint32_t                   sceneQuest = 0;
		InCombat                        onCombat = InCombat::kEnds;  // what the talk's people are set to do as they fight
		bool                            ofTheTalk = true;            // the stage turns the talk's own people
		bool                            theyFight = true;            // ... who then fight here (their AI runs in this game)
		std::vector<std::uint16_t>      setHere;
		std::vector<std::uint32_t>      setOf;
		int                             gameEnded = 0;
		int                             weStopped = 0;

		SceneHold::Watch                                        hold;
		StageLog::Queue                                         waiting;
		TalkFight::Watch                                        fight;
		TalkFight::Doers                                        doers;
		std::map<std::uint64_t, std::pair<Clock::time_point, std::uint32_t>> live;
		std::uint32_t                                           through = 0;
		bool                                                    busy = false;
		bool                                                    hostile = false;

		static std::uint64_t Key(std::uint32_t a_quest, std::uint16_t a_stage) { return (static_cast<std::uint64_t>(a_quest) << 16) | a_stage; }

		static bool TurnsOn(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			return !StageRules::HostileRows(File::kFallout4, a_quest, a_stage, {}).empty();
		}

		// None of the stages here sets another quest's (StageRules::SetsAnother).
		template <class Fn>
		void ForTargets(std::uint32_t, std::uint16_t, Fn&&)
		{
		}

		void TalkTo(std::uint32_t a_scene, std::uint32_t a_quest)
		{
			scene = a_scene;
			sceneQuest = a_quest;
		}

		void Comes(std::uint32_t a_quest, std::uint16_t a_stage, std::uint32_t a_by, bool a_live = true)
		{
			waiting.Add(a_quest, a_stage);
			if (a_live) {
				live[Key(a_quest, a_stage)] = { now, a_by };
				doers.Came(Key(a_quest, a_stage), a_by);
			}
		}

		void Leaves(std::uint32_t a_player)
		{
			friends.erase(a_player);
			doers.Left(a_player);
		}

		bool Beside(std::uint32_t a_quest, std::uint16_t a_stage) const
		{
			const auto it = friends.find(doers.Of(Key(a_quest, a_stage)));
			return it != friends.end() && TalkFight::Beside({ .inSession = true, .up = it->second.up, .onTheWay = it->second.onTheWay, .close = it->second.close });
		}

		// StageLog::Queue's game.
		StageLog::Quest Quest(std::uint32_t a_quest) const { return busy && a_quest != through ? StageLog::Quest::kWait : StageLog::Quest::kReady; }
		bool            Settled(std::uint32_t a_quest, std::uint16_t a_stage) const { return Done(a_quest, a_stage); }
		Clock::duration Hold(std::uint32_t, std::uint16_t) const { return {}; }
		bool            SetsAnother(std::uint32_t, std::uint16_t) const { return false; }
		StageLog::Set   Set(std::uint32_t a_quest, std::uint16_t a_stage)
		{
			const auto            found = StageRules::Find(File::kFallout4, a_quest, a_stage);
			StageRules::Rule      rule = found ? *found : StageRules::Rule{ 0, a_quest, a_stage, 0, 0 };
			StageRules::Situation is;
			is.sharedStory = true;
			if (TurnsOn(a_quest, a_stage)) {
				rule.flags |= StageRules::kHostile;
				is.factionNear = !hostile;
			}
			if (const auto it = live.find(Key(a_quest, a_stage)); it != live.end() && now - it->second.first < StageRules::LIVE_FOR) {
				is.live = true;
				is.nearFriend = friends.contains(it->second.second) && friends.at(it->second.second).close;
			}
			is.besideDoer = Beside(a_quest, a_stage);
			if (StageRules::Judge(&rule, is) != Verdict::kSet) {
				return StageLog::Set::kQuestWaits;
			}
			setHere.push_back(a_stage);
			setOf.push_back(a_quest);
			if (TurnsOn(a_quest, a_stage)) {
				hostile = true;
			}
			fight.Set(a_quest, through, a_stage, now);
			return StageLog::Set::kSet;
		}

		bool Done(std::uint32_t a_quest, std::uint16_t a_stage) const
		{
			for (std::size_t i = 0; i < setHere.size(); ++i) {
				if (setHere[i] == a_stage && setOf[i] == a_quest) {
					return true;
				}
			}
			return false;
		}

		void Poll()
		{
			// The game's own answer to a fight: it ends the scene of an actor that is set to end it.
			if (hostile && scene != 0 && ofTheTalk && theyFight && onCombat == InCombat::kEnds) {
				scene = sceneQuest = 0;
				++gameEnded;
			}
			busy = hold.Holds({ .talking = scene != 0, .scene = scene, .sceneQuest = sceneQuest, .sceneQuestWaiting = waiting.Contains(sceneQuest) }, now);
			std::vector<TalkFight::Stage> stages;
			for (const auto stage : waiting.Waiting(sceneQuest)) {
				if (Done(sceneQuest, stage)) {
					continue;
				}
				const auto rule = StageRules::Find(File::kFallout4, sceneQuest, stage);
				const bool turns = TurnsOn(sceneQuest, stage) && !hostile;
				stages.push_back({ .stage = stage,
					.moves = rule && (rule->flags & StageRules::kMoves),
					.hostile = turns,
					.breaksTalk = turns && ofTheTalk && onCombat != InCombat::kGoesOn,
					.besideDoer = Beside(sceneQuest, stage) });
			}
			through = busy ? fight.Update(scene, sceneQuest, TalkFight::StageOf(stages), now) : fight.Update(0, 0, std::nullopt, now);
			if (fight.Stops(scene, hostile && ofTheTalk && onCombat == InCombat::kEnds, now)) {
				++weStopped;
				scene = sceneQuest = 0;
			}
			waiting.Poll(now, *this);
			doers.Keep([&](std::uint64_t a_key) { return waiting.Contains(static_cast<std::uint32_t>(a_key >> 16), static_cast<std::uint16_t>(a_key & 0xFFFF)); });
			now += POLL;
		}

		void Play(Clock::duration a_for)
		{
			for (const auto until = now + a_for; now < until;) {
				Poll();
			}
		}
	};

	constexpr std::uint32_t HOST = 1;
	constexpr std::uint32_t ANN = 2;
	constexpr std::uint32_t BOB = 3;

	Game InSlagsTalk()
	{
		Game game;
		game.friends[HOST] = { .close = true };
		game.TalkTo(SLAG_TALK, DN121);
		return game;
	}
}

TEST("talk fight: what a scene does as its actor fights is read as the engine reads it (+635D00): bit 2 pauses, bit 3 ends")
{
	CHECK(TalkFight::OnCombat(0) == InCombat::kGoesOn);
	CHECK(TalkFight::OnCombat(0b00'00'10) == InCombat::kGoesOn);  // Death End alone
	CHECK(TalkFight::OnCombat(0b10'00'00) == InCombat::kGoesOn);  // Dialogue End alone
	CHECK(TalkFight::OnCombat(0b00'10'10) == InCombat::kEnds);    // Slag's: Death End, Combat End
	CHECK(TalkFight::OnCombat(0b00'01'00) == InCombat::kPauses);
	CHECK(TalkFight::OnCombat(0b00'11'00) == InCombat::kPauses);  // both set: the engine looks at the pause first
}

TEST("talk fight: the friend is in Slag's talk with the menu open, the host turns the room beside them: it turns here too, after the grace, and the game ends the talk")
{
	auto game = InSlagsTalk();
	game.Play(10s);
	game.Comes(DN121, FIGHT, HOST);
	game.Play(TalkFight::GRACE - POLL);
	CHECK(game.setHere.empty());  // the grace
	CHECK(game.scene == SLAG_TALK);
	game.Play(3s);
	CHECK((game.setHere == std::vector<std::uint16_t>{ FIGHT }));  // set once
	CHECK(game.gameEnded == 1);
	CHECK(game.weStopped == 0);  // the game's own way, not ours
	CHECK(game.scene == 0);
	game.Play(1min);
	CHECK((game.setHere == std::vector<std::uint16_t>{ FIGHT }));
}

TEST("talk fight: the stage goes first and the talk ends after it, as in a game played alone")
{
	auto game = InSlagsTalk();
	game.theyFight = false;
	game.Comes(DN121, FIGHT, HOST);
	game.Play(TalkFight::GRACE + 2 * POLL);
	CHECK(game.Done(DN121, FIGHT));
	CHECK(game.scene == SLAG_TALK);  // not ended by us before the stage, nor with it
}

TEST("talk fight: people who are hostile and whose AI does not run here: the talk is stopped after the time the game had for it, and no talk is stopped without a fight")
{
	auto game = InSlagsTalk();
	game.theyFight = false;
	game.Comes(DN121, FIGHT, HOST);
	game.Play(TalkFight::GRACE + TalkFight::STOP_AFTER - POLL);
	CHECK(game.weStopped == 0);
	game.Play(2s);
	CHECK(game.weStopped == 1);
	CHECK(game.scene == 0);

	TalkFight::Watch watch;
	CHECK(watch.Update(SLAG_TALK, DN121, FIGHT, T0) == 0);
	CHECK(watch.Update(SLAG_TALK, DN121, FIGHT, T0 + TalkFight::GRACE) == DN121);
	CHECK(watch.Set(DN121, DN121, FIGHT, T0 + TalkFight::GRACE));
	CHECK(!watch.Stops(SLAG_TALK, false, T0 + 10min));  // nobody of it is hostile here (the script went another way): the talk goes on
	CHECK(watch.Stops(SLAG_TALK, true, T0 + 10min));
	CHECK(!watch.Stops(SLAG_TALK, true, T0 + 10min + 1s));  // asked again only STOP_AFTER later, MAX_STOPS in all
	CHECK(watch.Stops(SLAG_TALK, true, T0 + 11min));
	CHECK(watch.Stops(SLAG_TALK, true, T0 + 12min));
	CHECK(!watch.Stops(SLAG_TALK, true, T0 + 13min));
	CHECK(!watch.JustOver(DN121, T0 + 13min));
	CHECK(!watch.Stops(0, false, T0 + 14min));  // over
	CHECK(watch.JustOver(DN121, T0 + 14min));   // what its end sets is this player's own
	CHECK(!watch.JustOver(OTHER_QUEST, T0 + 14min));
	CHECK(!watch.JustOver(DN121, T0 + 14min + TalkFight::OVER_FOR));
}

TEST("talk fight: another quest's talk is never ended, however near the fight is")
{
	auto game = InSlagsTalk();
	game.TalkTo(OTHER_TALK, OTHER_QUEST);
	game.Comes(DN121, FIGHT, HOST);
	game.Play(5min);
	CHECK(game.setHere.empty());
	CHECK(game.scene == OTHER_TALK);
	CHECK(game.gameEnded + game.weStopped == 0);
	// The talk over, the stage is set beside the friend who did it, five minutes after it came.
	game.TalkTo(0, 0);
	game.Play(2s);
	CHECK(game.Done(DN121, FIGHT));
}

TEST("talk fight: a stage of the talk's quest that turns other people, or a talk whose people go on talking through a fight, ends no talk")
{
	auto others = InSlagsTalk();
	others.ofTheTalk = false;
	others.Comes(DN121, FIGHT, HOST);
	others.Play(5min);
	CHECK(others.setHere.empty());
	CHECK(others.scene == SLAG_TALK);

	auto goesOn = InSlagsTalk();
	goesOn.onCombat = InCombat::kGoesOn;
	goesOn.Comes(DN121, FIGHT, HOST);
	goesOn.Play(5min);
	CHECK(goesOn.setHere.empty());
	CHECK(goesOn.scene == SLAG_TALK);
}

TEST("talk fight: a talk the game only pauses for a fight is let go for it, and never stopped by us")
{
	auto game = InSlagsTalk();
	game.onCombat = InCombat::kPauses;
	game.Comes(DN121, FIGHT, HOST);
	game.Play(5min);
	CHECK(game.Done(DN121, FIGHT));
	CHECK(game.weStopped == 0);
}

TEST("talk fight: the friend who did it is far, down, gone, or not known: the talk goes on and the stage waits as before")
{
	auto far = InSlagsTalk();
	far.friends[HOST].close = false;
	far.Comes(DN121, FIGHT, HOST);
	far.Play(5min);
	CHECK(far.setHere.empty());
	CHECK(far.scene == SLAG_TALK);

	auto down = InSlagsTalk();
	down.friends[HOST].up = false;
	down.Comes(DN121, FIGHT, HOST);
	down.Play(5min);
	CHECK(down.setHere.empty());

	auto way = InSlagsTalk();
	way.friends[HOST].onTheWay = true;
	way.Comes(DN121, FIGHT, HOST);
	way.Play(5min);
	CHECK(way.setHere.empty());

	auto gone = InSlagsTalk();
	gone.Comes(DN121, FIGHT, HOST);
	gone.Leaves(HOST);
	gone.friends[HOST] = { .close = true };  // another player who got their number
	gone.Play(5min);
	CHECK(gone.setHere.empty());

	auto late = InSlagsTalk();  // caught up from the session, as for one who joins late
	late.Comes(DN121, FIGHT, HOST, false);
	late.Play(5min);
	CHECK(late.setHere.empty());
	CHECK(late.scene == SLAG_TALK);
}

TEST("talk fight: beside the friend is asked when the stage is set, not when it came")
{
	// Near when it came, away when the talk ends: it waits for the room's people as before.
	auto left = InSlagsTalk();
	left.TalkTo(OTHER_TALK, OTHER_QUEST);
	left.Comes(DN121, FIGHT, HOST);
	left.Play(2min);
	left.friends[HOST].close = false;
	left.TalkTo(0, 0);
	left.Play(2min);
	CHECK(left.setHere.empty());
	// They come back: set at once.
	left.friends[HOST].close = true;
	left.Play(1s);
	CHECK(left.Done(DN121, FIGHT));

	// Far when it came, beside them in the talk two minutes later: the talk is let go then.
	auto came = InSlagsTalk();
	came.friends[HOST].close = false;
	came.Comes(DN121, FIGHT, HOST);
	came.Play(2min);
	CHECK(came.setHere.empty());
	came.friends[HOST].close = true;
	came.Play(TalkFight::GRACE + 2s);
	CHECK(came.Done(DN121, FIGHT));
	CHECK(came.gameEnded == 1);
}

TEST("talk fight: the judge sets a stage that turns people beside the friend who did it, long after it came; a mover goes by its own rule")
{
	const StageRules::Rule turns{ 0, DN121, FIGHT, StageRules::kHostile, 0 };
	CHECK(StageRules::Judge(&turns, { .besideDoer = true, .factionNear = true }) == Verdict::kSet);
	CHECK(StageRules::Judge(&turns, { .besideDoer = true, .factionNear = true, .held = true }) == Verdict::kSet);  // they fight already
	CHECK(StageRules::Judge(&turns, { .besideDoer = false, .factionNear = true }) == Verdict::kHostileWaits);
	const StageRules::Rule both{ 0, DN121, FIGHT, StageRules::kHostile | StageRules::kMoves, 0 };
	CHECK(StageRules::Judge(&both, { .besideDoer = true, .factionNear = true }) == Verdict::kHostileWaits);
	const StageRules::Rule plain{ 0, DN121, FIGHT, 0, 0 };
	CHECK(StageRules::Judge(&plain, { .besideDoer = true, .held = true }) == Verdict::kLater);  // only for one that turns people
}

TEST("talk fight: stages that came before it go through with it, in order; never past one that moves the player or waits itself")
{
	auto game = InSlagsTalk();
	game.Comes(DN121, 310, HOST);
	game.Comes(DN121, FIGHT, HOST);
	game.Play(TalkFight::GRACE + 3s);
	CHECK((game.setHere == std::vector<std::uint16_t>{ 310, FIGHT }));

	using TalkFight::Stage;
	const std::vector<Stage> mover{ { .stage = 1, .moves = true }, { .stage = FIGHT, .hostile = true, .breaksTalk = true, .besideDoer = true } };
	CHECK(!TalkFight::StageOf(mover));
	const std::vector<Stage> waits{ { .stage = 430, .hostile = true }, { .stage = FIGHT, .hostile = true, .breaksTalk = true, .besideDoer = true } };
	CHECK(!TalkFight::StageOf(waits));
	const std::vector<Stage> plain{ { .stage = 310 }, { .stage = 320 } };
	CHECK(!TalkFight::StageOf(plain));  // no fight: every stage waits for the talk's end
}

TEST("talk fight: the grace starts over when the facts change")
{
	TalkFight::Watch watch;
	CHECK(watch.Update(SLAG_TALK, DN121, FIGHT, T0) == 0);
	CHECK(watch.Update(SLAG_TALK, DN121, std::nullopt, T0 + 1s) == 0);  // the friend stepped away
	CHECK(watch.Update(SLAG_TALK, DN121, FIGHT, T0 + 2s) == 0);
	CHECK(watch.Update(SLAG_TALK, DN121, FIGHT, T0 + 3s) == 0);
	CHECK(watch.Update(OTHER_TALK, DN121, FIGHT, T0 + 5s) == 0);  // the next talk of the quest
	CHECK(watch.Update(OTHER_TALK, DN121, FIGHT, T0 + 5s + TalkFight::GRACE) == DN121);
	CHECK(!watch.Set(DN121, DN121, 310, T0 + 8s));  // a stage before it: the talk is not let go yet
	CHECK(watch.Broken() == 0);
	CHECK(watch.Set(DN121, DN121, FIGHT, T0 + 8s));
	CHECK(watch.Broken() == OTHER_TALK);
	watch.Clear();
	CHECK(watch.Broken() == 0);
	CHECK(!watch.JustOver(DN121, T0 + 8s));
}

TEST("talk fight: two friends in the talk, each in their own game, and the one who did it a third: both games turn the room")
{
	auto ann = InSlagsTalk();
	ann.friends[BOB] = { .close = true };
	auto bob = InSlagsTalk();
	bob.friends[ANN] = { .close = true };
	bob.friends[HOST].close = false;  // Bob stands farther off
	for (const auto game : { &ann, &bob }) {
		game->Comes(DN121, FIGHT, HOST);
		game->Play(10s);
	}
	CHECK(ann.Done(DN121, FIGHT));
	CHECK(ann.scene == 0);
	CHECK(bob.setHere.empty());  // Ann beside Bob did not do it: her place says nothing
	CHECK(bob.scene == SLAG_TALK);
	bob.friends[HOST].close = true;
	bob.Play(5s);
	CHECK(bob.Done(DN121, FIGHT));
	CHECK(bob.scene == 0);
}

TEST("talk fight: the host is the one in the talk, and a friend who is not the host shoots; a fourth who joins late is caught up after it")
{
	Game host;
	host.friends[ANN] = { .close = true };
	host.friends[BOB] = { .close = false };
	host.TalkTo(SLAG_TALK, DN121);
	host.Comes(DN121, FIGHT, ANN);
	host.Play(5s);
	CHECK(host.Done(DN121, FIGHT));
	CHECK(host.scene == 0);

	// Cat joins while the room fights: the session's stages come to her as a catch-up, with nobody named.
	Game cat;
	cat.friends[HOST] = cat.friends[ANN] = { .close = true };
	cat.Comes(DN121, FIGHT, 0, false);
	cat.Play(5min);
	CHECK(cat.setHere.empty());  // waits while the room's people are near her, as before
	cat.hostile = true;          // they fight her for the others' sake, or she has left them behind
	cat.Play(2s);
	CHECK(cat.Done(DN121, FIGHT));
}
