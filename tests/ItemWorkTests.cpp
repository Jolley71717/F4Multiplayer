#include "Test.h"

#include "game/ItemWork.h"

#include <atomic>
#include <thread>
#include <vector>

// An actor is worked on (items given, equipped, taken away) only once the engine has it ready and its 3D has stood
// unchanged for a moment: the queue the engine runs after such a change uses the actor's 3D as it is then.
namespace
{
	using namespace std::chrono_literals;
	using ItemWork::Clock;
	using ItemWork::Verdict;

	const auto t0 = Clock::time_point{} + 1h;

	ItemWork::Facts Loaded(std::uintptr_t a_root = 0x1000)
	{
		return { .exists = true, .root = a_root, .hasProcess = true, .cellAttached = true };
	}
}

TEST("item work: an actor with no 3D is not ready, and says why")
{
	ItemWork::Track track;
	auto facts = Loaded(0);
	CHECK(ItemWork::Check(track, facts, t0) == Verdict::kNo3D);
	CHECK(ItemWork::Check(track, facts, t0 + 10s) == Verdict::kNo3D);
}

TEST("item work: a 3D that has just come in settles for SETTLE before the actor is ready")
{
	ItemWork::Track track;
	const auto facts = Loaded();
	CHECK(ItemWork::Check(track, facts, t0) == Verdict::kSettling);
	CHECK(ItemWork::Check(track, facts, t0 + ItemWork::SETTLE - 1ms) == Verdict::kSettling);
	CHECK(ItemWork::Check(track, facts, t0 + ItemWork::SETTLE) == Verdict::kReady);
	CHECK(ItemWork::Check(track, facts, t0 + 1h) == Verdict::kReady);
}

TEST("item work: a 3D that is replaced is timed afresh, and so is one that went and came back")
{
	ItemWork::Track track;
	CHECK(ItemWork::Check(track, Loaded(0x1000), t0) == Verdict::kSettling);
	CHECK(ItemWork::Check(track, Loaded(0x1000), t0 + 1s) == Verdict::kReady);
	// Rebuilt (a power armor switch, a fresh load): a new root.
	CHECK(ItemWork::Check(track, Loaded(0x2000), t0 + 2s) == Verdict::kSettling);
	CHECK(ItemWork::Check(track, Loaded(0x2000), t0 + 2s + ItemWork::SETTLE) == Verdict::kReady);
	// Gone, then back at the same address: still a new 3D.
	CHECK(ItemWork::Check(track, Loaded(0), t0 + 3s) == Verdict::kNo3D);
	CHECK(ItemWork::Check(track, Loaded(0x2000), t0 + 4s) == Verdict::kSettling);
	CHECK(ItemWork::Check(track, Loaded(0x2000), t0 + 4s + ItemWork::SETTLE) == Verdict::kReady);
}

TEST("item work: no AI process, or a cell not attached, is not ready however long the 3D has stood")
{
	ItemWork::Track track;
	auto facts = Loaded();
	CHECK(ItemWork::Check(track, facts, t0) == Verdict::kSettling);
	facts.hasProcess = false;
	CHECK(ItemWork::Check(track, facts, t0 + 1h) == Verdict::kNoProcess);
	facts.hasProcess = true;
	facts.cellAttached = false;
	CHECK(ItemWork::Check(track, facts, t0 + 1h) == Verdict::kCellNotAttached);
	facts.cellAttached = true;
	CHECK(ItemWork::Check(track, facts, t0 + 1h) == Verdict::kReady);
}

TEST("item work: a reference that is gone is gone, and forgotten")
{
	ItemWork::Track track;
	CHECK(ItemWork::Check(track, Loaded(), t0) == Verdict::kSettling);
	ItemWork::Facts gone;
	gone.exists = false;
	CHECK(ItemWork::Check(track, gone, t0 + 1s) == Verdict::kGone);
	CHECK(track.root == 0);
}

TEST("item work: a stretch of waiting is said once, and again after the next one")
{
	ItemWork::Track track;
	CHECK(ItemWork::Check(track, Loaded(0), t0) == Verdict::kNo3D);
	CHECK(ItemWork::FirstSay(track));
	CHECK(!ItemWork::FirstSay(track));
	CHECK(ItemWork::Check(track, Loaded(), t0 + 1s) == Verdict::kSettling);
	CHECK(!ItemWork::FirstSay(track));
	CHECK(ItemWork::Check(track, Loaded(), t0 + 2s) == Verdict::kReady);
	CHECK(ItemWork::Check(track, Loaded(0), t0 + 3s) == Verdict::kNo3D);
	CHECK(ItemWork::FirstSay(track));
}

TEST("item work: after work on an actor the next waits QUIET, so the engine's queue has run on what was changed")
{
	ItemWork::Track track;
	const auto facts = Loaded();
	CHECK(ItemWork::Check(track, facts, t0) == Verdict::kSettling);
	CHECK(ItemWork::Check(track, facts, t0 + 1s) == Verdict::kReady);
	ItemWork::Worked(track, t0 + 1s);
	CHECK(ItemWork::Check(track, facts, t0 + 1s) == Verdict::kBusy);
	CHECK(ItemWork::Check(track, facts, t0 + 1s + ItemWork::QUIET - 1ms) == Verdict::kBusy);
	CHECK(ItemWork::Check(track, facts, t0 + 1s + ItemWork::QUIET) == Verdict::kReady);
}

TEST("item work: a stand-in's first dressing waits out the engine's own outfit being put on it")
{
	// Its 3D comes in at t0; the engine equips its base outfit and queues those stacks' updates; our dressing would take those
	// stacks out (Apply empties it): not until the 3D has stood for SETTLE.
	ItemWork::Track track;
	const auto facts = Loaded(0x5000);
	for (auto t = t0; t < t0 + ItemWork::SETTLE; t += 16ms) {
		CHECK(ItemWork::Check(track, facts, t) != Verdict::kReady);
	}
	CHECK(ItemWork::Check(track, facts, t0 + ItemWork::SETTLE) == Verdict::kReady);
}

TEST("item work book: judges each actor by its own track, counts deferrals and says each stretch of waiting once")
{
	ItemWork::Book book;
	const auto     facts = Loaded();
	auto           first = book.Judge(1, facts, t0, false);
	CHECK(first.verdict == Verdict::kSettling);
	CHECK(!first.ready);
	CHECK(first.say);
	CHECK(first.deferred == 1);
	auto again = book.Judge(1, facts, t0 + 16ms, false);
	CHECK(!again.ready);
	CHECK(!again.say);  // the same stretch of waiting: logged once
	CHECK(again.deferred == 2);
	// Another actor has its own track.
	CHECK(book.Judge(2, facts, t0 + 16ms, false).say);
	CHECK(book.Size() == 2);
	// Settled: ready, and the next stretch of waiting is said again.
	auto ready = book.Judge(1, facts, t0 + ItemWork::SETTLE, false);
	CHECK(ready.ready);
	CHECK(!ready.say);
	CHECK(ready.deferred == 3);
	CHECK(book.Deferred() == 3);
	CHECK(book.Judge(1, Loaded(0x2000), t0 + 1s, false).say);
}

TEST("item work book: work just done holds back a change that waits out QUIET, not one that does not")
{
	ItemWork::Book book;
	const auto     facts = Loaded();
	CHECK(!book.Judge(7, facts, t0, false).ready);
	CHECK(book.Judge(7, facts, t0 + 1s, false).ready);
	book.Worked(7, t0 + 1s);
	const auto waits = book.Judge(7, facts, t0 + 1s, false);
	CHECK(waits.verdict == Verdict::kBusy);
	CHECK(!waits.ready);
	const auto goes = book.Judge(7, facts, t0 + 1s, true);
	CHECK(goes.verdict == Verdict::kBusy);
	CHECK(goes.ready);
	CHECK(book.Judge(7, facts, t0 + 1s + ItemWork::QUIET, false).ready);
	book.Clear();
	CHECK(book.Size() == 0);
	CHECK(book.Deferred() == 0);
}

// The engine updates actors on several job threads at once, beside the main thread, and each update of a puppet asks
// whether its graph is ready (Equipment::ReadyForGraph). A load brings many new actors in at once: a plain map filled from
// those threads had its links broken into a loop and its next growth spun forever, and the main thread, waiting on that job,
// hung (a friend's game going through a door just behind the host). The book takes them all.
TEST("item work book: many threads asking at once about new and shared actors lose no track and no deferral")
{
	ItemWork::Book            book;
	constexpr std::uint32_t   THREADS = 8;
	constexpr std::uint32_t   EACH = 4000;  // new actors per thread, enough to make the map grow many times
	constexpr std::uint32_t   SHARED = 64;  // actors every thread asks about too
	std::atomic<bool>         go{ false };
	std::vector<std::thread>  threads;
	for (std::uint32_t t = 0; t < THREADS; ++t) {
		threads.emplace_back([&, t] {
			while (!go.load()) {
				std::this_thread::yield();
			}
			for (std::uint32_t i = 0; i < EACH; ++i) {
				(void)book.Judge(0x1000000 + t * EACH + i, Loaded(), t0, true);
				(void)book.Judge(i % SHARED, Loaded(), t0, true);
				if (i % 16 == 0) {
					book.Worked(i % SHARED, t0);
				}
			}
		});
	}
	go.store(true);
	for (auto& thread : threads) {
		thread.join();
	}
	CHECK(book.Size() == THREADS * EACH + SHARED);
	CHECK(book.Deferred() == 2 * THREADS * EACH);  // every one of them still settling
}

TEST("item work: after a load every actor settles again, even with its 3D at the same address")
{
	ItemWork::Book book;
	const auto     facts = Loaded();
	book.Judge(1, facts, t0, false);
	CHECK(book.Judge(1, facts, t0 + 1s, false).ready);
	book.Forget();
	CHECK(!book.Judge(1, facts, t0 + 2s, false).ready);
	CHECK(book.Judge(1, facts, t0 + 2s + ItemWork::SETTLE, false).ready);
	CHECK(book.Deferred() == 2);  // the first settle and the one after the load: the count stays for the status line
}
