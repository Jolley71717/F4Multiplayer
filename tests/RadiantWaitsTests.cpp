#include "Test.h"

#include "SourceTree.h"
#include "game/EncounterRunBook.h"
#include "game/PlacePickRules.h"
#include "game/RadiantRules.h"
#include "game/RadiantWaits.h"

#include <map>
#include <memory>

// Friends' jobs a game refuses to start when they come (RadiantWaits), in sessions of games that do as RadiantSync does with
// the Book and the List: a start heard goes to the list or in line, one start at a time, a refused one asked again later.
namespace
{
	using namespace std::chrono_literals;
	using Protocol::RadiantFill;
	using Protocol::RadiantStart;
	using RadiantRules::Run;
	using RadiantWaits::Cause;
	using Time = RadiantWaits::Clock::time_point;

	constexpr std::uint32_t BASE_JOB = 0x00098136;  // MinRecruit01, the game's own
	constexpr std::uint32_t MOD_JOB = 0x08031A98;   // a quest mod's, planned
	constexpr std::uint32_t PLACE = 0x0004D135;
	constexpr std::uint16_t OVER = Encounters::RUN_OVER;

	struct Game
	{
		std::uint32_t                                     id = 0;
		RadiantRules::Book                                book{ 100 };
		RadiantWaits::List                                waits;
		std::vector<RadiantStart>                         line;
		std::map<std::uint32_t, std::vector<std::uint16_t>> running;  // the quests running here, their stages in the order set
		int                                               refuses = 0;       // the engine refuses this many starts more
		bool                                              reserved = false;  // another quest holds the place
		bool                                              hasPlace = true;   // the place is in this game
		int                                               tries = 0;
		int                                               told = 0;     // that it waits
		int                                               refused = 0;  // that it never will
		int                                               differs = 0;  // that it runs here with other targets
		std::optional<bool>                               ours;         // our own run of the job, with other targets: whether our player was given it
		std::optional<bool>                               victimLives;  // of a death's job
		RadiantWaits::LivingVictims                       victims;

		void Hear(const RadiantStart& a_start, Time a_now)
		{
			if (!waits.Heard(a_start, a_now)) {
				std::erase_if(line, [&](const RadiantStart& a_older) { return RadiantRules::Replaced(a_older, a_start); });
				line.push_back(a_start);
			}
		}

		void HearStage(std::uint32_t a_quest, const Run& a_run, std::uint16_t a_stage)
		{
			if (a_stage == OVER) {
				waits.Drop(a_quest, a_run);
				std::erase_if(line, [&](const RadiantStart& a_start) { return a_start.quest == a_quest && Run{ a_start.playerId, a_start.serial } == a_run; });
				return;
			}
			if (!waits.Stage(a_quest, a_run, a_stage) && book.Accept(a_quest, a_run, a_stage)) {
				running[a_quest].push_back(a_stage);
			}
		}

		void Fail(const RadiantStart& a_start, Cause a_cause, Time a_now)
		{
			const Run  run{ a_start.playerId, a_start.serial };
			const auto answer = waits.Failed(a_start, a_cause, a_now);
			a_cause == Cause::kNever ? book.Refuse(a_start.quest, run) : book.Postpone(a_start.quest, run);
			told += answer.tell == RadiantWaits::Tell::kWaits;
			refused += answer.tell == RadiantWaits::Tell::kRefused;
		}

		void Frame(Time a_now)
		{
			for (const auto quest : waits.QuestsBehind()) {
				if (!running.contains(quest) && !ours && !book.Knows(quest)) {
					waits.Freed(quest, a_now);
				}
			}
			if (line.empty()) {
				if (const auto again = waits.Due(a_now)) {
					line.push_back(*again);
				}
			}
			if (line.empty()) {
				return;
			}
			const auto start = line.front();
			line.erase(line.begin());
			const Run run{ start.playerId, start.serial };
			if (victimLives && victims.Waits(start.quest, run, *victimLives, a_now)) {
				line.push_back(start);
				return;
			}
			const bool runs = running.contains(start.quest) || ours;
			switch (book.OnStart(start.quest, run, runs, start.fills, a_now, start.fresh)) {
			case RadiantRules::Answer::kStart:
				break;
			case RadiantRules::Answer::kCompare:  // our own, with other places
				if (ours && !*ours) {  // never given to our player: it gives way once theirs can start
					if (reserved || refuses > 0) {
						++tries;
						refuses -= refuses > 0;
						Fail(start, Cause::kLater, a_now);
						return;
					}
					ours.reset();
					break;
				}
				differs += waits.Behind(start);
				return;
			default:
				waits.Drop(start.quest, run);
				return;
			}
			++tries;
			book.Starting(start.quest, run, start.fills);
			if (!hasPlace) {
				Fail(start, Cause::kNever, a_now);
			} else if (reserved || refuses > 0 || victimLives.value_or(false)) {
				refuses -= refuses > 0;
				Fail(start, Cause::kLater, a_now);
			} else {
				waits.Drop(start.quest, run);
				book.Join(start.quest, run, start.fills);
				auto& stages = running[start.quest];
				for (const auto stage : start.stages) {
					if (book.Accept(start.quest, run, stage)) {
						stages.push_back(stage);
					}
				}
			}
		}
	};

	struct Party
	{
		Time                               now{ 1h };
		std::vector<std::unique_ptr<Game>> games;

		Game& Add(std::uint32_t a_id)
		{
			games.push_back(std::make_unique<Game>());
			games.back()->id = a_id;
			return *games.back();
		}

		// The owner's start as it is now, to everyone else or to one.
		static RadiantStart StartOf(Game& a_owner, std::uint32_t a_quest)
		{
			RadiantStart start;
			start.playerId = a_owner.id;
			start.quest = a_quest;
			start.serial = a_owner.book.RunsOf(a_quest).front().serial;
			start.fills = { RadiantFill{ 1, 1, PLACE } };
			start.stages = a_owner.running[a_quest];
			std::ranges::sort(start.stages);  // as the game sends them
			return start;
		}

		void Give(Game& a_owner, std::uint32_t a_quest)
		{
			a_owner.running[a_quest] = {};
			const std::vector<RadiantFill> fills{ { 1, 1, PLACE } };
			a_owner.book.Begin(a_quest, a_owner.id, {}, fills, true);
			for (auto& game : games) {
				if (game.get() != &a_owner) {
					game->Hear(StartOf(a_owner, a_quest), now);
				}
			}
		}

		void Do(Game& a_doer, std::uint32_t a_quest, std::uint16_t a_stage)
		{
			const auto run = a_doer.book.RunsOf(a_quest).front();
			a_doer.running[a_quest].push_back(a_stage);
			static_cast<void>(a_doer.book.Report(a_quest, a_stage));
			Tell(a_doer, a_quest, run, a_stage);
		}

		void Tell(Game& a_from, std::uint32_t a_quest, const Run& a_run, std::uint16_t a_stage)
		{
			for (auto& game : games) {
				if (game.get() != &a_from) {
					game->HearStage(a_quest, a_run, a_stage);
				}
			}
		}

		void End(Game& a_owner, std::uint32_t a_quest)
		{
			const auto run = a_owner.book.RunsOf(a_quest).front();
			a_owner.running.erase(a_quest);
			a_owner.book.Ended(a_quest, now);
			Tell(a_owner, a_quest, run, OVER);
		}

		void Pass(std::chrono::seconds a_time)
		{
			for (const auto end = now + a_time; now < end; now += 1s) {
				for (auto& game : games) {
					game->Frame(now);
				}
			}
		}
	};
}

TEST("radiant waits: three players, one whose game refuses a friend's job twice has it at the third try, where the session is by then, and is told once")
{
	for (const auto job : { BASE_JOB, MOD_JOB }) {
		Party party;
		auto& owner = party.Add(1);
		auto& friendly = party.Add(2);
		auto& refusing = party.Add(3);
		refusing.refuses = 2;
		party.Give(owner, job);
		party.Pass(5s);
		CHECK(friendly.running.contains(job));
		CHECK(!refusing.running.contains(job));
		CHECK(refusing.told == 0);  // the first try alone says nothing
		party.Do(owner, job, 5);
		party.Do(friendly, job, 100);
		party.Do(owner, job, 40);  // lower than 100, and after it by the quest's own order
		party.Pass(30s);
		CHECK(refusing.tries == 2);
		CHECK(refusing.told == 1);
		party.Do(owner, job, 110);
		party.Pass(60s);
		CHECK(refusing.tries == 3);
		CHECK((refusing.running[job] == std::vector<std::uint16_t>{ 5, 100, 40, 110 }));
		CHECK(refusing.told == 1);
		CHECK(refusing.waits.Size() == 0);
		party.Do(friendly, job, 120);  // and it goes on with them
		CHECK(refusing.running[job].back() == 120);
		party.Pass(3600s);
		CHECK(refusing.tries == 3);
	}
}

TEST("radiant waits: one who joins late while another quest holds the job's place has it once the place is free, or at the next join")
{
	for (const auto job : { BASE_JOB, MOD_JOB }) {
		Party party;
		auto& owner = party.Add(1);
		party.Add(2);
		party.Give(owner, job);
		party.Do(owner, job, 5);
		party.Pass(5s);
		auto& late = party.Add(3);
		late.reserved = true;
		late.Hear(Party::StartOf(owner, job), party.now);
		party.Pass(50s);
		CHECK(late.tries == 2);
		late.reserved = false;
		party.Do(owner, job, 10);
		party.Pass(60s);
		CHECK((late.running[job] == std::vector<std::uint16_t>{ 5, 10 }));

		// One whose place frees only after the last try: nothing more until somebody joins, and then at once.
		auto& later = party.Add(4);
		later.reserved = true;
		later.Hear(Party::StartOf(owner, job), party.now);
		party.Pass(3600s * 3);
		CHECK(later.tries == 1 + static_cast<int>(RadiantWaits::GAPS.size()));
		CHECK(later.told == 1);
		later.reserved = false;
		party.Pass(3600s);
		CHECK(!later.running.contains(job));
		party.Add(5);
		later.waits.Joined(party.now);
		party.Pass(1s);
		later.Hear(Party::StartOf(owner, job), party.now);
		party.Pass(10s);
		CHECK((later.running[job] == std::vector<std::uint16_t>{ 5, 10 }));
		CHECK(later.told == 1);
	}
}

TEST("radiant waits: a run that ends before the next try is never started, in line or waiting, nor one its owner replaced by a new one")
{
	for (const auto job : { BASE_JOB, MOD_JOB }) {
		Party party;
		auto& owner = party.Add(1);
		auto& friendly = party.Add(2);
		auto& refusing = party.Add(3);
		refusing.refuses = 1;
		party.Give(owner, job);
		party.Pass(5s);
		party.Do(friendly, job, 1000);
		party.End(owner, job);
		party.Pass(3600s);
		refusing.waits.Joined(party.now);
		party.Pass(3600s);
		CHECK(refusing.tries == 1);
		CHECK(!refusing.running.contains(job));
		CHECK(refusing.told == 0);

		friendly.running.erase(job);
		friendly.book.Ended(job, party.now);
		refusing.refuses = 1;
		party.Give(owner, job);
		party.Pass(5s);
		CHECK(refusing.waits.Size() == 1);
		owner.running.erase(job);
		owner.book.Ended(job, party.now);  // its end not heard
		party.Give(owner, job);
		party.Pass(5s);
		CHECK(refusing.waits.Size() == 0);
		CHECK(refusing.book.RunsOf(job).front() == owner.book.RunsOf(job).front());
	}
}

TEST("radiant waits: a place this game never has is told once and never tried again, not after a rejoin either")
{
	for (const auto job : { BASE_JOB, MOD_JOB }) {
		Party party;
		auto& owner = party.Add(1);
		party.Add(2);
		auto& without = party.Add(3);
		without.hasPlace = false;
		party.Give(owner, job);
		party.Pass(3600s);
		without.waits.Joined(party.now);
		without.Hear(Party::StartOf(owner, job), party.now);
		party.Pass(3600s);
		without.book.EndSession();
		without.waits.EndSession();
		without.Hear(Party::StartOf(owner, job), party.now);
		party.Pass(3600s);
		CHECK(without.tries == 1);
		CHECK(without.told == 0);
		CHECK(without.refused == 1);
	}
}

TEST("radiant waits: while tries go on the player hears once that it waits; that it never will comes once after, and is the last word")
{
	using RadiantWaits::Tell;
	RadiantWaits::List     waits;
	Protocol::RadiantStart start;
	start.quest = MOD_JOB;
	start.playerId = 1;
	start.serial = 1;
	Time now{ 1h };
	CHECK(waits.Failed(start, Cause::kLater, now).tell == Tell::kNothing);  // the first try alone says nothing
	CHECK(waits.Failed(start, Cause::kLater, now).tell == Tell::kWaits);
	for (std::size_t i = 0; i < RadiantWaits::GAPS.size() + 2; ++i) {
		CHECK(waits.Failed(start, Cause::kLater, now).tell == Tell::kNothing);  // the last timed try too: a join tries again
	}
	CHECK(waits.Failed(start, Cause::kNever, now).tell == Tell::kRefused);
	CHECK(waits.Failed(start, Cause::kNever, now).tell == Tell::kNothing);
	CHECK(waits.Failed(start, Cause::kLater, now).tell == Tell::kNothing);
	CHECK(waits.Failed(start, Cause::kLater, now).tell == Tell::kNothing);
	auto next = start;
	next.serial = 2;  // the same friend's next run of the quest
	CHECK(waits.Failed(next, Cause::kNever, now).tell == Tell::kRefused);
	waits.EndSession();
	CHECK(waits.Failed(next, Cause::kNever, now).tell == Tell::kNothing);  // a rejoin: known already
	waits.Clear();
	CHECK(waits.Failed(next, Cause::kNever, now).tell == Tell::kRefused);
}

TEST("radiant waits: each line says what is so: tried again, never here, or our own run goes on")
{
	using RadiantWaits::Tell;
	using RadiantWaits::TextOf;
	CHECK(TextOf(Tell::kWaits, false) == "story.job_waits");
	CHECK(TextOf(Tell::kRefused, false) == "story.picks_refused");
	CHECK(TextOf(Tell::kRefused, true) == "story.picks_differ");
}

TEST("radiant waits: a refused job is tried again after a rejoin, from its first try, without telling the player twice")
{
	Party party;
	auto& owner = party.Add(1);
	auto& refusing = party.Add(2);
	refusing.reserved = true;
	party.Give(owner, MOD_JOB);
	party.Pass(60s);
	CHECK(refusing.told == 1);
	refusing.book.EndSession();
	refusing.waits.EndSession();
	refusing.Hear(Party::StartOf(owner, MOD_JOB), party.now);
	party.Pass(25s);
	CHECK(refusing.tries == 4);
	CHECK(refusing.told == 1);
	refusing.reserved = false;
	party.Pass(61s);
	CHECK(refusing.running.contains(MOD_JOB));
}

TEST("radiant waits: a player who took the job themselves meanwhile keeps theirs, and has the friend's once theirs is over")
{
	Party party;
	auto& owner = party.Add(1);
	auto& refusing = party.Add(2);
	refusing.refuses = 1;
	party.Give(owner, BASE_JOB);
	party.Pass(5s);
	refusing.running[BASE_JOB] = { 10 };
	party.Pass(3600s);
	CHECK(refusing.tries == 1);
	CHECK(refusing.waits.Size() == 1);
	CHECK((refusing.running[BASE_JOB] == std::vector<std::uint16_t>{ 10 }));
	refusing.running.erase(BASE_JOB);
	party.Pass(5s);
	CHECK(refusing.tries == 2);
	CHECK(refusing.waits.Size() == 0);
	CHECK(refusing.running.contains(BASE_JOB));
}

TEST("radiant waits: while the run's owner is away it isn't started, their next send of it brings it back, and a load told late doesn't stop it")
{
	Party party;
	auto& owner = party.Add(1);
	auto& refusing = party.Add(2);
	refusing.refuses = 1;
	party.Give(owner, MOD_JOB);
	party.Pass(5s);
	refusing.waits.OwnerAway(1);
	party.Pass(3600s);
	CHECK(refusing.tries == 1);
	refusing.waits.Joined(party.now);
	party.Pass(60s);
	CHECK(refusing.tries == 1);
	refusing.Hear(Party::StartOf(owner, MOD_JOB), party.now);
	refusing.waits.OwnerAway(1, party.now + 1s, RadiantRules::RELOAD_GRACE);  // the word of their load, after what it sent
	party.Pass(10s);
	CHECK(refusing.running.contains(MOD_JOB));
}

TEST("radiant waits: an owner who leaves and is back while a try is under way leaves the timed tries going when that one fails")
{
	RadiantWaits::List list;
	Time               now{ 1h };
	RadiantStart       start;
	start.playerId = 1;
	start.quest = MOD_JOB;
	start.serial = 7;
	list.Failed(start, Cause::kLater, now);
	now += RadiantWaits::GAPS[0];
	REQUIRE(list.Due(now));
	list.OwnerAway(1);
	CHECK(!list.Heard(start, now));  // the try has it: what this send brings goes there
	const auto again = list.Failed(start, Cause::kLater, now);
	REQUIRE(again.next);
	CHECK(list.Due(now + *again.next));
	// one who left and isn't back is still waited for
	list.OwnerAway(1);
	list.Failed(start, Cause::kLater, now);
	CHECK(!list.Due(now + 3600s));
}

TEST("radiant waits: a run whose people the owner's game shares only now is asked again at once, but not past its tries")
{
	RadiantWaits::List list;
	Time               now{ 1h };
	RadiantStart       start;
	start.playerId = 1;
	start.quest = MOD_JOB;
	start.serial = 7;
	start.fills = { { 6, 0, 0 } };
	CHECK(list.Failed(start, Cause::kLater, now).next == RadiantWaits::GAPS[0]);
	CHECK(!list.Due(now + 1s));
	start.fills = { { 6, 0, 0x80000001 } };
	CHECK(list.Heard(start, now + 1s));
	const auto due = list.Due(now + 1s);
	CHECK(due && due->fills == start.fills);
	CHECK(!list.Due(now + 1h));  // handed out: one start at a time
	for (std::size_t i = 1; i < RadiantWaits::GAPS.size(); ++i) {
		CHECK(list.Failed(start, Cause::kLater, now).next == RadiantWaits::GAPS[i]);
	}
	CHECK(!list.Failed(start, Cause::kLater, now).next);
	start.fills = { { 6, 0, 0x80000002 } };
	CHECK(list.Heard(start, now + 2s));
	CHECK(!list.Due(now + 24h));
}

TEST("radiant waits: at most so many runs wait, the oldest gone first")
{
	RadiantWaits::List list;
	for (std::uint32_t i = 0; i <= RadiantWaits::MAX_WAITING; ++i) {
		RadiantStart start;
		start.playerId = 1;
		start.quest = MOD_JOB + i;
		start.serial = i + 1;
		static_cast<void>(list.Failed(start, Cause::kLater, Time{ 1h }));
	}
	CHECK(list.Size() == RadiantWaits::MAX_WAITING);
	CHECK(!list.Waits(MOD_JOB, { 1, 1 }));
	CHECK(list.Waits(MOD_JOB + 1, { 1, 2 }));
}

TEST("radiant waits: a location this game hasn't can never be, a reference it hasn't may only not be loaded")
{
	using namespace RadiantRules;
	const std::vector<Alias> aliases{ { .id = 1, .kind = Kind::kLoc, .fill = Fill::kSource, .name = "Dungeon" }, { .id = 8, .kind = Kind::kRef, .fill = Fill::kSource, .name = "marker" } };
	const auto               without = [](std::uint32_t a_missing) { return [=](Kind, std::uint32_t a_form) { return a_form == a_missing ? std::optional<std::uint32_t>{} : std::optional{ a_form }; }; };
	const std::vector<RadiantFill> fills{ { 1, 1, PLACE }, { 8, 0, 0x00124330 } };
	CHECK(MakePlan(aliases, fills, without(0)).Ok());
	const auto noPlace = MakePlan(aliases, fills, without(PLACE));
	CHECK(!noPlace.Ok() && noPlace.never);
	const auto noMarker = MakePlan(aliases, fills, without(0x00124330));
	CHECK(!noMarker.Ok() && !noMarker.never);
	const std::vector<RadiantFill> other{ { 44, 1, PLACE } };
	CHECK(MakePlan(aliases, other, without(0)).never);
}

TEST("radiant waits: the log names the places and people that couldn't be filled, and the player reads the job's name without the game's tags")
{
	using RadiantWaits::Fault;
	using RadiantWaits::Needed;
	CHECK(RadiantWaits::Blame({ { "Dungeon", PLACE, Fault::kReserved, true }, { "questgiver", 0, Fault::kNone, false } }) == "'Dungeon' (0004D135, which another quest holds here)");
	CHECK(RadiantWaits::Blame({ { "marker", 0x00124330, Fault::kMissing, false }, { "chest", 0x10, Fault::kDeleted, false } }) ==
		"'marker' (00124330, which this game hasn't, or not loaded), 'chest' (00000010, which is deleted here)");
	CHECK(RadiantWaits::Blame({ { "Dungeon", PLACE, Fault::kNone, true }, { "map", 0x20, Fault::kNone, false }, { "questgiver", 0, Fault::kNone, false } }) ==
		"one of 'Dungeon' (0004D135, if its conditions don't hold here), 'questgiver' (the game's own pick)");
	CHECK(RadiantWaits::Blame({}) == "none that can be told");
	CHECK(RadiantWaits::PlainName("Eyebot Recovery: <Alias=Dungeon>") == "Eyebot Recovery");
	CHECK(RadiantWaits::PlainName("<Alias=Workshop>") == "");
	CHECK(RadiantWaits::PlainName("Kidnapping at <Alias=Where> tonight") == "Kidnapping at ... tonight");
	CHECK(RadiantWaits::PlainName("Clearing the Way for <Alias=ActualLocation>") == "Clearing the Way for ...");
	CHECK(RadiantWaits::PlainName("<Alias=Troop> Troubles") == "Troubles");
	CHECK(RadiantWaits::PlainName("Cut off at <Alias=Wh") == "Cut off at ...");
	CHECK(RadiantWaits::PlainName("Kidnapping") == "Kidnapping");
	CHECK(RadiantWaits::PlainName("") == "");
}

TEST("radiant waits: a friend's job is told with its own places in its name")
{
	const auto named = [](std::string_view a_alias) -> std::string { return a_alias == "ActualLocation" ? "Tenpines Bluff" : a_alias == "Odd" ? "<b>" : ""; };
	CHECK(RadiantWaits::PlainName("Clearing the Way for <Alias=ActualLocation>", named) == "Clearing the Way for Tenpines Bluff");
	CHECK(RadiantWaits::PlainName("Taking Point: <alias=ActualLocation>", named) == "Taking Point: Tenpines Bluff");
	CHECK(RadiantWaits::PlainName("<Alias=ActualLocation>", named) == "Tenpines Bluff");
	CHECK(RadiantWaits::PlainName("<Alias=Who> for <Alias=ActualLocation>", named) == "for Tenpines Bluff");
	CHECK(RadiantWaits::PlainName("Taking Point: <Alias=Elsewhere>", named) == "Taking Point");
	CHECK(RadiantWaits::PlainName("Help <Alias.Pronoun=ActualLocation>", named) == "Help ...");
	CHECK(RadiantWaits::PlainName("At <Alias=Odd>", named) == "At <b>");  // what fills it isn't read for tags again
}

TEST("radiant waits: a run whose end nobody told of has only so many tries, and none after a join its owner doesn't answer")
{
	Party party;
	auto& owner = party.Add(1);
	auto& refusing = party.Add(2);
	refusing.reserved = true;
	party.Give(owner, BASE_JOB);
	party.Pass(5s);
	owner.running.erase(BASE_JOB);
	owner.book.Ended(BASE_JOB, party.now);  // silent, as an older game's end
	party.Pass(3600s * 24);
	CHECK(refusing.tries == 1 + static_cast<int>(RadiantWaits::GAPS.size()));
	refusing.waits.Joined(party.now);
	refusing.reserved = false;
	party.Pass(RadiantWaits::SILENT + 5s);
	CHECK(refusing.waits.Size() == 0);
	CHECK(refusing.tries == 1 + static_cast<int>(RadiantWaits::GAPS.size()));
	CHECK(!refusing.running.contains(BASE_JOB));
}

TEST("place pick: a marker that isn't loaded here is taken from the friend's place when that place has it, and is refused when it hasn't")
{
	using namespace RadiantRules;
	constexpr std::uint32_t MARKER = 0x00124330;
	const std::vector<Alias> aliases{ { .id = 1, .kind = Kind::kLoc, .fill = Fill::kSource, .name = "Dungeon" }, { .id = 8, .kind = Kind::kRef, .fill = Fill::kSource, .name = "marker" } };
	const std::vector<RadiantFill> fills{ { 1, 1, PLACE }, { 8, 0, MARKER } };
	const auto unloaded = [](Kind a_kind, std::uint32_t a_form) { return a_kind == Kind::kRef ? std::optional<std::uint32_t>{} : std::optional{ a_form }; };
	const auto loaded = [](Kind, std::uint32_t a_form) { return std::optional{ a_form }; };
	const auto has = [](std::uint32_t a_alias, std::uint32_t a_form) { return a_alias == 8 && a_form == MARKER; };
	const auto plan = MakePlan(aliases, fills, unloaded, has);
	CHECK(plan.Ok());
	CHECK(plan.forces.size() == 1);
	CHECK(plan.fromPlace.size() == 1 && plan.fromPlace.front().alias == 8 && plan.fromPlace.front().form == MARKER && plan.fromPlace.front().only);
	CHECK(plan.unforced.empty());  // never loosened: the job needs its marker
	const auto here = [](std::uint32_t a_marker) { return [=](Kind a_kind, std::uint32_t) { return a_kind == Kind::kLoc ? PLACE : a_marker; }; };
	CHECK(SameTargets(Compare(aliases, fills, loaded, here(MARKER))));
	CHECK(!SameTargets(Compare(aliases, fills, loaded, here(MARKER + 1))));  // another marker is another job still
	const auto known = MakePlan(aliases, fills, loaded, has);
	CHECK(known.fromPlace.empty() && known.forces.size() == 2);
	CHECK(!MakePlan(aliases, fills, unloaded).Ok());
	const std::vector<RadiantFill> elsewhere{ { 1, 1, PLACE }, { 8, 0, MARKER + 1 } };
	CHECK(!MakePlan(aliases, elsewhere, unloaded, has).Ok());
	const std::vector<RadiantFill> person{ { 1, 1, PLACE }, { 8, 0, Protocol::RADIANT_UNSHARED_REF } };
	CHECK(!MakePlan(aliases, person, unloaded, [](std::uint32_t, std::uint32_t) { return true; }).Ok());
}

TEST("place pick: a base game job's boss or map marker that isn't loaded here is the friend's too, and one the game picks itself when theirs is taken")
{
	using namespace RadiantRules;
	constexpr std::uint32_t BOSS = 0x00124331;
	const auto unloaded = [](Kind a_kind, std::uint32_t a_form) { return a_kind == Kind::kRef ? std::optional<std::uint32_t>{} : std::optional{ a_form }; };
	const std::vector<RadiantFill> fills{ { 1, 1, PLACE }, { 8, 0, BOSS } };
	for (const auto fill : { Fill::kDerived, Fill::kByOthers }) {
		const std::vector<Alias> aliases{ { .id = 1, .kind = Kind::kLoc, .fill = Fill::kSource, .name = "Dungeon" }, { .id = 8, .kind = Kind::kRef, .fill = fill, .name = "Boss" } };
		const auto plan = MakePlan(aliases, fills, unloaded, [](std::uint32_t a_alias, std::uint32_t a_form) { return a_alias == 8 && a_form == BOSS; });
		CHECK(plan.Ok());
		CHECK(plan.fromPlace.size() == 1 && plan.fromPlace.front().form == BOSS && !plan.fromPlace.front().only);
		CHECK(plan.unforced == std::vector<std::uint32_t>{ 8 });  // still only noted when it differs, and loosened when it can't fill
		const auto here = [](Kind a_kind, std::uint32_t) { return a_kind == Kind::kLoc ? PLACE : BOSS + 1; };
		CHECK(SameTargets(Compare(aliases, fills, [](Kind, std::uint32_t a_form) { return std::optional{ a_form }; }, here, plan.unforced)));
		const auto elsewhere = MakePlan(aliases, fills, unloaded, [](std::uint32_t, std::uint32_t) { return false; });
		CHECK(elsewhere.Ok() && elsewhere.fromPlace.empty() && elsewhere.unforced.size() == 1);
	}
}

TEST("place pick: three turrets of one place are each the friend's own, whatever is loaded here and whatever the game picks for the others")
{
	using namespace PlacePickRules;
	namespace R = RadiantRules;
	const int                         kind = 0;
	const std::vector<std::uint32_t>  place{ 10, 11, 12, 13 };
	std::vector<std::uint32_t>        theirs{ 10, 11, 12 };
	// The fill as the game does it (+675D60): the aliases in order, each taking one of the place's list that no alias before it
	// holds (+6783D0), unless it may reuse one. The one filled first and the last are this game's own picks.
	const auto fill = [&](unsigned a_loaded, std::size_t a_roll, bool a_leaves) {
		std::vector<std::uint32_t> held;
		for (int alias = 0; alias < 5; ++alias) {
			const bool ours = alias == 0 || alias == 4;
			const auto want = ours ? 0u : theirs[static_cast<std::size_t>(alias - 1)];
			if (!ours && ((a_loaded >> (alias - 1)) & 1)) {
				held.push_back(want);  // forced: not asked who holds it
				continue;
			}
			std::vector<PlaceRef> found;
			for (const auto ref : place) {
				found.push_back({ &kind, ref, 1, 1 });
			}
			found.resize(!ours ? CutTo(found, want, true) : a_leaves ? LeaveOut(found, theirs) : static_cast<std::uint32_t>(found.size()));
			const auto flags = ours ? 0u : R::TakenFlags(0, false);
			if (!(flags & R::ALIAS_ALLOW_REUSE)) {
				std::erase_if(found, [&](const PlaceRef& f) { return std::ranges::contains(held, f.ref); });
			}
			held.push_back(found.empty() ? 0 : found[a_roll % found.size()].ref);
		}
		return held;
	};
	bool twice = false;
	do {
		for (unsigned loaded = 0; loaded < 8; ++loaded) {
			for (std::size_t roll = 0; roll < 4; ++roll) {
				const auto held = fill(loaded, roll, true);
				CHECK(std::ranges::equal(std::span{ held }.subspan(1, 3), theirs));
				CHECK(held[0] == 13);  // and this game's own pick is none of theirs
				CHECK(held[4] == 0);   // nothing is left for one more, as in the friend's game
				twice = twice || std::ranges::contains(theirs, fill(loaded, roll, false)[0]);
			}
		}
	} while (std::ranges::next_permutation(theirs).found);
	CHECK(twice);  // without it one of the friend's would be in two aliases
	auto all = std::vector<PlaceRef>{ { &kind, 10, 1, 1 }, { &kind, 11, 1, 1 } };
	CHECK(LeaveOut(all, theirs) == 2);  // nothing else there: as the game would
	CHECK(LeaveOut({}, theirs) == 0);
	// What the friend's game took is taken as a forced one is: dead or disabled here, or not. A reservation still counts.
	CHECK(R::TakenFlags(R::ALIAS_BY_OTHERS | R::ALIAS_RESERVES, false) == (R::ALIAS_RESERVES | R::ALIAS_ALLOW_REUSE | R::ALIAS_ALLOW_DEAD | R::ALIAS_ALLOW_DISABLED | R::ALIAS_ALLOW_DESTROYED));
	CHECK((R::TakenFlags(R::ALIAS_OPTIONAL, true) & R::ALIAS_ALLOW_RESERVED) != 0);
}

TEST("place pick: of a place's markers the game found only the friend's is left, and none when its own checks left that one out")
{
	using namespace PlacePickRules;
	const int kindA = 0;
	const int kindB = 0;
	const std::vector<PlaceRef>    filed{ { &kindA, 10, 1, 1 }, { &kindB, 11, 1, 1 }, { &kindA, 12, 2, 7 } };
	const std::vector<NewPlaceRef> made{ { &kindA, 0x14 } };
	CHECK(Listed(filed, made, &kindA, 12));
	CHECK(Listed(filed, made, &kindA, 0x14));
	CHECK(!Listed(filed, made, &kindA, 11));  // of another kind
	CHECK(!Listed(filed, made, &kindA, 13));
	CHECK(!Listed(filed, made, nullptr, 12));
	CHECK(!Listed({}, {}, &kindA, 12));
	auto found = std::vector<PlaceRef>{ filed[0], filed[2] };
	CHECK(CutTo(found, 12, true) == 1);
	CHECK(found.front().ref == 12 && found.front().space == 2 && found.front().cell == 7);
	CHECK(CutTo(found, 99, true) == 0);
	CHECK(CutTo({}, 12, true) == 0);
	auto others = std::vector<PlaceRef>{ filed[0], filed[2] };
	CHECK(CutTo(others, 99, false) == 2);  // one that only follows: the game picks its own then
	CHECK(others[0].ref == 10 && others[1].ref == 12);
	CHECK(CutTo(others, 12, false) == 1);
	CHECK(others.front().ref == 12);
}

TEST("radiant waits: a friend's job that can't start yet where a run of ours was never given waits, ours running on, and has its place once it can")
{
	for (const auto job : { BASE_JOB, MOD_JOB }) {
		Party party;
		auto& owner = party.Add(1);
		auto& other = party.Add(2);
		other.ours = false;
		other.refuses = 3;
		party.Give(owner, job);
		party.Pass(30s);
		CHECK(other.ours.has_value());  // still ours
		CHECK(other.waits.Size() == 1);
		other.waits.Joined(party.now);
		other.Hear(Party::StartOf(owner, job), party.now);
		party.Pass(1800s);
		CHECK(other.tries == 4);
		CHECK(other.told == 1);  // once for the run, whatever the tries and joins
		CHECK(!other.ours.has_value());
		CHECK(other.running.contains(job));
	}
}

TEST("radiant waits: a run of ours our player was given before the next try stays, and the friend's comes once it is over")
{
	Party party;
	auto& owner = party.Add(1);
	auto& other = party.Add(2);
	other.ours = false;
	other.refuses = 1;
	party.Give(owner, BASE_JOB);
	party.Pass(5s);
	other.ours = true;
	party.Pass(3600s);
	other.waits.Joined(party.now);
	other.Hear(Party::StartOf(owner, BASE_JOB), party.now);
	party.Pass(3600s);
	CHECK(other.tries == 1);
	CHECK(other.ours == true);
	CHECK(other.waits.Size() == 1);
	CHECK(!other.running.contains(BASE_JOB));
	CHECK(other.differs == 1);  // told once for the run, a send of it after a join says nothing more
	other.ours.reset();
	party.Pass(5s);
	CHECK(other.running.contains(BASE_JOB));
	CHECK(other.differs == 1);
}

TEST("radiant waits: a run of ours that ended before the next try is followed by the friend's at that try")
{
	Party party;
	auto& owner = party.Add(1);
	auto& other = party.Add(2);
	other.ours = false;
	other.refuses = 1;
	party.Give(owner, BASE_JOB);
	party.Pass(5s);
	other.ours.reset();
	party.Pass(3600s);
	other.waits.Joined(party.now);
	other.Hear(Party::StartOf(owner, BASE_JOB), party.now);
	party.Pass(3600s);
	CHECK(other.tries == 2);
	CHECK(other.waits.Size() == 0);
	CHECK(other.running.contains(BASE_JOB));
}

TEST("radiant waits: a death's job whose victim lives here waits, and starts once they are dead, a moment after")
{
	Party party;
	auto& owner = party.Add(1);
	auto& other = party.Add(2);
	other.victimLives = true;
	party.Give(owner, BASE_JOB);
	party.Pass(RadiantRules::VICTIM_WAIT - 1s);
	CHECK(other.tries == 0);  // the session's word of the death may still come
	party.Pass(60s);
	CHECK(other.tries >= 2);
	CHECK(other.told == 1);
	CHECK(!other.running.contains(BASE_JOB));
	other.victimLives = false;
	const auto before = other.tries;
	party.Pass(1800s);
	CHECK(other.tries == before + 1);
	CHECK(other.told == 1);
	CHECK(other.running.contains(BASE_JOB));

	// The turn itself: a victim dead only now leaves this game's own run of the death the time to start.
	RadiantWaits::LivingVictims victims;
	const Run                   run{ 1, 1 };
	Time                        now{ 1h };
	CHECK(!victims.Waits(BASE_JOB, run, false, now));  // dead when it came: started at once
	CHECK(!victims.Lived(BASE_JOB, run));
	CHECK(victims.Waits(BASE_JOB, run, true, now));
	CHECK(!victims.Waits(BASE_JOB, run, true, now + 10min));  // later tries don't wait again
	CHECK(victims.Waits(BASE_JOB, run, false, now + 20min));
	CHECK(!victims.Waits(BASE_JOB, run, false, now + 20min + RadiantRules::OWN_DEATH_WAIT));
	CHECK(victims.Lived(BASE_JOB, run));
	victims.Forget(BASE_JOB, run);
	CHECK(!victims.Lived(BASE_JOB, run));
}

TEST("radiant waits: a death's job that waits in line for its victim is not started once its owner has a newer run, or ended it")
{
	for (const bool heard : { false, true }) {
		Party party;
		auto& owner = party.Add(1);
		auto& other = party.Add(2);
		other.victimLives = true;
		party.Give(owner, BASE_JOB);
		party.Pass(5s);
		REQUIRE(other.line.size() == 1);
		const auto old = other.line.front().serial;
		if (heard) {
			party.End(owner, BASE_JOB);
			CHECK(other.line.empty());
			other.victimLives = false;
			party.Pass(3600s);
			CHECK(other.tries == 0);
			continue;
		}
		owner.running.erase(BASE_JOB);
		owner.book.Ended(BASE_JOB, party.now);
		party.Give(owner, BASE_JOB);
		REQUIRE(other.line.size() == 1);
		CHECK(other.line.front().serial != old);
		other.victimLives = false;
		party.Pass(3600s);
		CHECK(other.tries == 1);
		CHECK(other.book.RunsOf(BASE_JOB).front() == owner.book.RunsOf(BASE_JOB).front());
	}
}

TEST("radiant waits: a death our own player dealt starts no friend's job that names another killer")
{
	using namespace RadiantRules;
	const std::vector<Alias> aliases{
		{ 0, Kind::kRef, Fill::kSource, false, "Victim" },
		{ 1, Kind::kRef, Fill::kSource, true, "Killer" },
	};
	Plan plan;
	plan.forces = { { 0, Kind::kRef, 0x0002F1F3 }, { 1, Kind::kRef, Protocol::PLAYER_REF_ID } };
	CHECK(PlayerKilled(aliases, plan));
	plan.forces[1].form = 0x0002F1F2;
	CHECK(!PlayerKilled(aliases, plan));
	plan.forces.pop_back();  // no killer named
	CHECK(!PlayerKilled(aliases, plan));
	CHECK(KillerFits(true, true));
	CHECK(KillerFits(true, false));
	CHECK(KillerFits(false, false));
	CHECK(!KillerFits(false, true));
}

TEST("radiant waits: that a job runs here with other targets is told of the game's own jobs too, not of an attack or a quest without a name")
{
	CHECK(RadiantWaits::TellsDiffers("Raider Troubles", false));
	CHECK(!RadiantWaits::TellsDiffers("Raider Troubles", true));
	CHECK(!RadiantWaits::TellsDiffers("", false));
	// Nor is it asked which quests have a plan (a quest mod's): RadiantSync's TellDiffers.
	const auto code = SourceTree::CodeOnly(SourceTree::Read("src/game/RadiantSync.cpp"));
	const auto at = code.find("void TellDiffers(");
	REQUIRE(at != std::string::npos);
	CHECK(code.substr(at, code.find("Hud::Notify(", at) - at).find("PlannedOf") == std::string::npos);
}

TEST("radiant waits: RadiantSync asks again for a job our run stands in the way of and for a living victim's, and drops a friend's older run")
{
	const auto code = SourceTree::CodeOnly(SourceTree::Read("src/game/RadiantSync.cpp"));
	CHECK(code.find("Failed(a_start, *cannot->cause, why);") != std::string::npos);
	CHECK(code.find("waits.Behind(a_start)") != std::string::npos);
	CHECK(code.find("waits.Freed(id, now);") != std::string::npos);
	CHECK(code.find("failed(RadiantWaits::Cause::kLater, lives);") != std::string::npos);
	CHECK(code.find("RadiantRules::Replaced(a_older, a_start)") != std::string::npos);
	CHECK(code.find("RadiantRules::Replaced(starting->start, a_start)") != std::string::npos);
}

// A settlement attack that can't start is declined, never asked again: that rule is RadiantSync's Failed, which every refused start
// goes through, one pushed out of a full line too.
TEST("radiant waits: a start is refused in one place only, so none passes by what is said of attacks there")
{
	const auto code = SourceTree::CodeOnly(SourceTree::Read("src/game/RadiantSync.cpp"));
	const auto first = code.find("waits.Failed(");
	REQUIRE(first != std::string::npos);
	CHECK(code.find("waits.Failed(", first + 1) == std::string::npos);
}
