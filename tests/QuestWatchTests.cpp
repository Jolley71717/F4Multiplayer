// The logged look at a few quests' actors (src/game/QuestWatch.h) and the book of what our own mod did to a reference or
// a quest (src/game/OurActs.h): GitHub #865, Ada and her caravan's robots missing from Automatron's campsite in one
// player's game, with nothing in the log to say why. What an alias's actor is judged as, when a change is logged (held
// a moment, a line per change, a cap per alias and a minute), and how our last act on it reads.

#include "Test.h"

#include "game/OurActs.h"
#include "game/QuestWatch.h"

#include <set>

namespace
{
	using namespace std::chrono_literals;
	using QuestWatch::Book;
	using QuestWatch::Facts;
	using QuestWatch::Judge;
	using QuestWatch::ReadingOf;
	using QuestWatch::Say;
	using QuestWatch::State;

	constexpr std::uint32_t CARAVAN = 0x0100FF87;  // DLC01MQ01Caravan with DLCRobot.esm at 01
	constexpr std::uint32_t ADA = 0x0100FF12;
	constexpr std::uint32_t PORTER = 0x0100FF83;

	const QuestWatch::Clock::time_point T0{};

	// Looks at one slot once a second from a_at, a_times; the says.
	std::vector<Say> LookEachSecond(Book& a_book, std::uint64_t a_key, State a_state, std::uint32_t a_ref, int a_times, QuestWatch::Clock::time_point& a_at)
	{
		std::vector<Say> out;
		for (int i = 0; i < a_times; ++i) {
			out.push_back(a_book.Look(a_key, ReadingOf(a_state, a_ref), a_at));
			a_at += 1s;
		}
		return out;
	}
}

TEST("quest watch: an alias's actor is judged empty, deleted, disabled, without 3D in a loaded cell, not loaded or fine")
{
	CHECK(Judge({}) == State::kEmpty);
	CHECK(Judge({ .filled = true, .deleted = true, .disabled = true }) == State::kDeleted);  // deleted first: it is gone for good
	CHECK(Judge({ .filled = true, .disabled = true, .has3D = true, .cellAttached = true }) == State::kDisabled);
	CHECK(Judge({ .filled = true, .cellAttached = true }) == State::kNo3D);
	CHECK(Judge({ .filled = true }) == State::kAway);  // its cell not loaded: no 3D is no news
	CHECK(Judge({ .filled = true, .has3D = true, .cellAttached = true }) == State::kFine);
	CHECK(Judge({ .filled = true, .has3D = true }) == State::kFine);  // 3D from a cell just leaving the grid
	CHECK(QuestWatch::Missing(State::kEmpty) && QuestWatch::Missing(State::kDeleted) && QuestWatch::Missing(State::kDisabled) && QuestWatch::Missing(State::kNo3D));
	CHECK(!QuestWatch::Missing(State::kFine) && !QuestWatch::Missing(State::kAway));
	CHECK(QuestWatch::Name(State::kNo3D) == "no 3D in a loaded cell");
}

TEST("quest watch: a reading is logged once it has held for two looks, and not again until it changes")
{
	Book       book;
	auto       at = T0;
	const auto key = QuestWatch::KeyOf(CARAVAN, 0);
	const auto first = LookEachSecond(book, key, State::kAway, ADA, 5, at);
	CHECK((first == std::vector<Say>{ Say::kNothing, Say::kLog, Say::kNothing, Say::kNothing, Say::kNothing }));
	// Switched on as the player walks up: no 3D for one look (just enabled), then fine. Only the fine is logged.
	CHECK(book.Look(key, ReadingOf(State::kNo3D, ADA), at) == Say::kNothing);
	at += 1s;
	const auto fine = LookEachSecond(book, key, State::kFine, ADA, 3, at);
	CHECK((fine == std::vector<Say>{ Say::kNothing, Say::kLog, Say::kNothing }));
	// Disabled and staying so: logged once, after its second look.
	const auto off = LookEachSecond(book, key, State::kDisabled, ADA, 4, at);
	CHECK((off == std::vector<Say>{ Say::kNothing, Say::kLog, Say::kNothing, Say::kNothing }));
	CHECK(book.Logged() == 3);
}

TEST("quest watch: another reference in the same alias is a change; each alias and the quest's own line are their own slots")
{
	Book book;
	auto at = T0;
	CHECK(LookEachSecond(book, QuestWatch::KeyOf(CARAVAN, 1), State::kFine, PORTER, 2, at).back() == Say::kLog);
	CHECK(LookEachSecond(book, QuestWatch::KeyOf(CARAVAN, 1), State::kFine, 0xFF001234, 2, at).back() == Say::kLog);
	CHECK(LookEachSecond(book, QuestWatch::KeyOf(CARAVAN, 2), State::kFine, PORTER, 2, at).back() == Say::kLog);
	const auto quest = QuestWatch::KeyOf(CARAVAN, QuestWatch::QUEST_SLOT);
	CHECK(book.Look(quest, QuestWatch::QuestReading(true, 10), at) == Say::kNothing);
	CHECK(book.Look(quest, QuestWatch::QuestReading(true, 10), at + 1s) == Say::kLog);
	CHECK(book.Look(quest, QuestWatch::QuestReading(true, 20), at + 2s) == Say::kNothing);
	CHECK(book.Look(quest, QuestWatch::QuestReading(true, 20), at + 3s) == Say::kLog);
	CHECK(book.Slots() == 3);
	// Keys never collide: an alias, an extra and the quest's own of one quest, and the same alias of another quest.
	const std::set<std::uint64_t> keys{ QuestWatch::KeyOf(CARAVAN, 0), QuestWatch::KeyOf(CARAVAN, QuestWatch::EXTRA_SLOT), QuestWatch::KeyOf(CARAVAN, QuestWatch::QUEST_SLOT),
		QuestWatch::KeyOf(0x01000806, 0) };
	CHECK(keys.size() == 4);
}

TEST("quest watch: an alias that keeps changing goes quiet after its lines, and says so in its last")
{
	Book             book;
	auto             at = T0;
	const auto       key = QuestWatch::KeyOf(CARAVAN, 0);
	std::vector<Say> said;
	for (int i = 0; i < QuestWatch::SLOT_LINES + 5; ++i) {
		const auto state = i % 2 == 0 ? State::kFine : State::kNo3D;
		for (const auto say : LookEachSecond(book, key, state, ADA, 2, at)) {
			if (say != Say::kNothing) {
				said.push_back(say);
			}
		}
		at += 10s;  // past the minute's cap: only the alias's own counts here
	}
	REQUIRE(said.size() == static_cast<std::size_t>(QuestWatch::SLOT_LINES));
	CHECK(said.back() == Say::kLogLast);
	CHECK(std::count(said.begin(), said.end(), Say::kLogLast) == 1);
	// A load: it logs afresh.
	book.Forget();
	CHECK(LookEachSecond(book, key, State::kFine, ADA, 2, at).back() == Say::kLog);
}

TEST("quest watch: the minute's lines are capped; a change held back is logged once there is room, if it still holds")
{
	Book book;
	auto at = T0;
	int  logged = 0;
	// Many aliases at once, all changing in the same two looks.
	for (std::uint32_t alias = 0; alias < QuestWatch::MINUTE_LINES + 10; ++alias) {
		book.Look(QuestWatch::KeyOf(CARAVAN, alias), ReadingOf(State::kDisabled, ADA + alias), at);
	}
	for (std::uint32_t alias = 0; alias < QuestWatch::MINUTE_LINES + 10; ++alias) {
		logged += book.Look(QuestWatch::KeyOf(CARAVAN, alias), ReadingOf(State::kDisabled, ADA + alias), at + 1s) != Say::kNothing;
	}
	CHECK(logged == static_cast<int>(QuestWatch::MINUTE_LINES));
	CHECK(book.HeldBack() == 10);
	// Still within the minute: nothing more.
	CHECK(book.Look(QuestWatch::KeyOf(CARAVAN, QuestWatch::MINUTE_LINES), ReadingOf(State::kDisabled, ADA + QuestWatch::MINUTE_LINES), at + 30s) == Say::kNothing);
	// A minute on, the held-back ones that still hold are logged.
	int later = 0;
	for (std::uint32_t alias = QuestWatch::MINUTE_LINES; alias < QuestWatch::MINUTE_LINES + 10; ++alias) {
		later += book.Look(QuestWatch::KeyOf(CARAVAN, alias), ReadingOf(State::kDisabled, ADA + alias), at + 62s) != Say::kNothing;
	}
	CHECK(later == 10);
}

TEST("quest watch: the table names Mechanical Menace and the caravan's quest in DLCRobot.esm, with the caravan's references")
{
	std::set<std::uint32_t> quests;
	for (const auto& watched : QuestWatch::WATCHED) {
		CHECK(!watched.file.empty() && !watched.edid.empty());
		CHECK(watched.quest != 0 && watched.quest <= 0x00FFFFFF);  // a form ID in its file, no load index
		CHECK(quests.insert(watched.quest).second);
		std::set<std::uint32_t> extras;
		for (const auto& extra : watched.extras) {
			if (extra.id != 0) {
				CHECK(extra.id <= 0x00FFFFFF && !extra.label.empty());
				CHECK(extras.insert(extra.id).second);
			} else {
				CHECK(extra.label.empty());
			}
		}
	}
	CHECK(quests.contains(0x000806));  // DLC01MQ01
	CHECK(quests.contains(0x00FF87));  // DLC01MQ01Caravan
	const auto& mq01 = QuestWatch::WATCHED[0];
	CHECK(mq01.edid == "DLC01MQ01");
	CHECK(std::ranges::any_of(mq01.extras, [](const auto& a_extra) { return a_extra.id == 0x00FF12 && a_extra.label == "Ada"; }));
	CHECK(std::ranges::any_of(mq01.extras, [](const auto& a_extra) { return a_extra.id == 0x00FF0B && a_extra.label == "Turing"; }));
}

TEST("our acts: the last act on a form is kept with its count, and reads as what, by whom and how long ago")
{
	OurActs::Book book;
	const auto    t0 = OurActs::Clock::time_point{} + 100s;
	CHECK(!book.Last(ADA));
	book.Note(ADA, OurActs::By::kPlacedScenes, OurActs::Act::kDisabled, 0, t0);
	auto entry = book.Last(ADA);
	REQUIRE(entry.has_value());
	CHECK(OurActs::Describe(*entry, t0 + 4s) == "disabled by PlacedScenes 4 s ago");
	book.Note(ADA, OurActs::By::kNpcSync, OurActs::Act::kMoved, 2, t0 + 5s);
	entry = book.Last(ADA);
	REQUIRE(entry.has_value());
	CHECK(OurActs::Describe(*entry, t0 + 14s) == "moved by NpcSync 9 s ago (for player 2, 2 acts in all)");
	book.Note(CARAVAN, OurActs::By::kQuestSync, OurActs::Act::kStageSet, 10, t0);
	CHECK(OurActs::Describe(*book.Last(CARAVAN), t0 + 2s) == "stage 10 set by QuestSync 2 s ago");
	book.Note(CARAVAN, OurActs::By::kQuestSync, OurActs::Act::kStageMarked, 20, t0 + 3s);
	CHECK(OurActs::Describe(*book.Last(CARAVAN), t0 + 3s) == "stage 20 marked done by QuestSync 0 s ago (2 acts in all)");
	book.Note(0, OurActs::By::kEncounters, OurActs::Act::kRemoved, 0, t0);  // no form: nothing
	CHECK(book.Size() == 2);
}

TEST("our acts: a full book forgets its oldest form for a new one")
{
	OurActs::Book book;
	const auto    t0 = OurActs::Clock::time_point{} + 1h;
	for (std::uint32_t i = 0; i < OurActs::Book::MAX; ++i) {
		book.Note(0x1000 + i, OurActs::By::kHavokGuard, OurActs::Act::kDisabled, 0, t0 + std::chrono::seconds{ i });
	}
	book.Note(0x1000, OurActs::By::kHavokGuard, OurActs::Act::kEnabled, 0, t0 + std::chrono::seconds{ OurActs::Book::MAX });  // the first, acted on again: newest now
	book.Note(ADA, OurActs::By::kEncounters, OurActs::Act::kRemoved, 0, t0 + std::chrono::seconds{ OurActs::Book::MAX + 1 });
	CHECK(book.Size() == OurActs::Book::MAX);
	CHECK(book.Last(ADA).has_value());
	CHECK(book.Last(0x1000).has_value());
	CHECK(!book.Last(0x1001).has_value());  // the oldest went
}
