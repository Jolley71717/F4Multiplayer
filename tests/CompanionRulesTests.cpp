// What our game says and does about companions (src/game/CompanionRules.h): reports from the aliases' contents, the
// server's word, and the dismissal of a refused recruit.

#include "Test.h"

#include "game/CompanionRules.h"
#include "game/NpcPlace.h"

#include <algorithm>
#include <limits>
#include <utility>
#include <vector>

using namespace std::chrono_literals;
using CompanionRules::Book;
using CompanionRules::Held;
using CompanionRules::Slot;
using CompanionRules::Verdict;
using State = Protocol::CompanionState;

namespace
{
	constexpr std::uint32_t DOGMEAT = 0x0001D162;
	constexpr std::uint32_t PIPER = 0x0002F1F8;
	constexpr std::uint32_t CURIE = 0x00102249;
	constexpr std::uint32_t US = 2;
	constexpr std::uint32_t THEM = 1;

	const auto T0 = CompanionRules::Clock::time_point{} + 1h;

	Protocol::CompanionOwner Owner(std::uint32_t a_id, std::uint32_t a_player) { return { a_id, a_player, State::kOwner }; }
}

TEST("companion rules: an NPC the aliases hold is reported recruited once, again if unanswered, and let go when they drop it")
{
	Book book;
	auto reports = book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == DOGMEAT && reports[0].recruited);
	CHECK(book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + 1s).empty());  // not again right away
	reports = book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + CompanionRules::REPORT_RETRY);
	REQUIRE(reports.size() == 1);  // unanswered: again
	CHECK(reports[0].recruited);
	CHECK(book.OnOwner(Owner(DOGMEAT, US), US, T0 + 6s).verdict == Verdict::kOurs);
	CHECK(book.IsOurs(DOGMEAT));
	CHECK(book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + 1min).empty());  // answered: never again while held

	// A second companion joins; then the dog is let go.
	reports = book.Look({ { DOGMEAT, Slot::kDogmeat }, { PIPER, Slot::kCompanion } }, T0 + 2min);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == PIPER && reports[0].recruited);
	CHECK(book.OnOwner(Owner(PIPER, US), US, T0 + 2min + 1s).verdict == Verdict::kOurs);
	reports = book.Look({ { PIPER, Slot::kCompanion } }, T0 + 3min);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == DOGMEAT && !reports[0].recruited);
	CHECK(!book.IsOurs(DOGMEAT));
	CHECK(book.Recruited() == 1);
	CHECK(book.DueDismissal(T0 + 3min) == std::nullopt);
}

TEST("companion rules: a refused recruit is dismissed a moment after the word, again while the aliases still hold it, then given up on")
{
	Book book;
	(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
	const auto word = book.OnOwner(Owner(DOGMEAT, THEM), US, T0 + 100ms);
	CHECK(word.verdict == Verdict::kRefused);
	CHECK(word.playerId == THEM);
	CHECK(!word.held);
	CHECK(book.OwnerOf(DOGMEAT) == THEM);
	// Not at once: the recruit's own scripts finish first.
	CHECK(!book.DueDismissal(T0 + 100ms));
	auto due = book.DueDismissal(T0 + 100ms + CompanionRules::DISMISS_DELAY);
	REQUIRE(due);
	CHECK(due->id == DOGMEAT && due->slot == Slot::kDogmeat && due->attempt == 1);
	book.Dismissing(DOGMEAT, T0 + 2s);
	CHECK(!book.DueDismissal(T0 + 2s + CompanionRules::DISMISS_RETRY - 1ms));
	// The same word again (a broadcast, a repeat) changes nothing: one refusal, one notice.
	CHECK(book.OnOwner(Owner(DOGMEAT, THEM), US, T0 + 3s).verdict == Verdict::kTheirs);
	due = book.DueDismissal(T0 + 2s + CompanionRules::DISMISS_RETRY);
	REQUIRE(due);
	CHECK(due->attempt == 2);
	book.Dismissing(DOGMEAT, T0 + 12s);
	due = book.DueDismissal(T0 + 22s);
	REQUIRE(due);
	CHECK(due->attempt == 3);
	book.Dismissing(DOGMEAT, T0 + 22s);
	CHECK(!book.DueDismissal(T0 + 1h));  // no fourth
	CHECK(book.GivenUp(T0 + 31s).empty());
	const auto gaveUp = book.GivenUp(T0 + 32s);
	REQUIRE(gaveUp.size() == 1);
	CHECK(gaveUp[0] == DOGMEAT);
	CHECK(book.GivenUp(T0 + 1h).empty());  // said once
	CHECK(book.Describe().find("dismissals=3") != std::string::npos);
	CHECK(book.Describe().find("gaveUp=1") != std::string::npos);
	CHECK(book.Describe().find("dismissed=0") != std::string::npos);
	// Given up on, the aliases letting it go later counts as nothing.
	(void)book.Look({}, T0 + 2h);
	CHECK(book.Describe().find("dismissed=0") != std::string::npos);
}

TEST("companion rules: a dismissal that takes ends the retries and counts")
{
	Book book;
	(void)book.Look({ { PIPER, Slot::kCompanion } }, T0);
	REQUIRE(book.OnOwner(Owner(PIPER, THEM), US, T0).verdict == Verdict::kRefused);
	const auto due = book.DueDismissal(T0 + 2s);
	REQUIRE(due);
	CHECK(due->slot == Slot::kCompanion);
	book.Dismissing(PIPER, T0 + 2s);
	// The script let her go: the aliases are empty next look, and that is reported.
	const auto reports = book.Look({}, T0 + 3s);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == PIPER && !reports[0].recruited);
	CHECK(!book.DueDismissal(T0 + 1h));
	CHECK(book.GivenUp(T0 + 1h).empty());
	CHECK(book.Describe().find("dismissed=1") != std::string::npos);
	CHECK(book.Describe().find("refused=1") != std::string::npos);
}

TEST("companion rules: a companion held for a player who left refuses our recruit too, worded as held")
{
	Book book;
	(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
	const auto word = book.OnOwner({ DOGMEAT, THEM, State::kHeld }, US, T0);
	CHECK(word.verdict == Verdict::kRefused);
	CHECK(word.held);
	CHECK(word.playerId == THEM);
	CHECK(book.DueDismissal(T0 + 2s));
}

TEST("companion rules: words about NPCs we don't hold are news, and free forgets the owner")
{
	Book book;
	CHECK(book.OnOwner(Owner(DOGMEAT, THEM), US, T0).verdict == Verdict::kTheirs);
	CHECK(book.OwnerOf(DOGMEAT) == THEM);
	CHECK(book.OnOwner({ DOGMEAT, THEM, State::kHeld }, US, T0).verdict == Verdict::kHeld);
	CHECK(book.OnOwner({ DOGMEAT, 0, State::kFree }, US, T0).verdict == Verdict::kFree);
	CHECK(!book.OwnerOf(DOGMEAT));
	CHECK(!book.DueDismissal(T0 + 1h));
	CHECK(book.Known() == 0);
	// A word that we own one we never reported (a rejoin's welcome lists it before our look): ours, nothing to dismiss.
	CHECK(book.OnOwner(Owner(PIPER, US), US, T0).verdict == Verdict::kOurs);
	CHECK(!book.IsOurs(PIPER));  // not in our aliases yet
	CHECK(book.Look({ { PIPER, Slot::kCompanion } }, T0 + 1s).size() == 1);  // reported when they are
}

TEST("companion rules: full is nothing to do, and a load reports the aliases again")
{
	Book book;
	(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
	CHECK(book.OnOwner({ DOGMEAT, 0, State::kFull }, US, T0).verdict == Verdict::kFull);
	CHECK(!book.DueDismissal(T0 + 1h));
	CHECK(book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + 1h).empty());  // answered, if with a refusal
	book.Reload();
	const auto reports = book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + 1h + 1s);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].recruited);
	// Refused again after the load: dismissed again.
	CHECK(book.OnOwner(Owner(DOGMEAT, THEM), US, T0 + 1h + 2s).verdict == Verdict::kRefused);
	CHECK(book.DueDismissal(T0 + 1h + 4s));
	book.Reset();
	CHECK(book.Recruited() == 0 && book.Known() == 0);
}

TEST("companion rules: one the server says is ours that the aliases don't hold is reported let go: a save loaded without it, or a rejoin's hand-back")
{
	// A save loaded without the companion: the server still has it as ours; the next look says we let it go, once.
	Book book;
	(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
	CHECK(book.OnOwner(Owner(DOGMEAT, US), US, T0).verdict == Verdict::kOurs);
	book.Reload();
	auto reports = book.Look({}, T0 + 1s);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == DOGMEAT && !reports[0].recruited);
	CHECK(book.Look({}, T0 + 2s).empty());  // said once
	CHECK(book.Describe().find("letGo=1") != std::string::npos);
	// The server's word follows: free. And a repeat of its word that it is ours says it again.
	CHECK(book.OnOwner({ DOGMEAT, 0, State::kFree }, US, T0 + 3s).verdict == Verdict::kFree);
	CHECK(book.OnOwner(Owner(DOGMEAT, US), US, T0 + 4s).verdict == Verdict::kOurs);
	reports = book.Look({}, T0 + 5s);
	REQUIRE(reports.size() == 1);
	CHECK(!reports[0].recruited);

	// A rejoin's welcome lists the companion as ours (held through the drop); the save loaded holds it: reported recruited,
	// nothing let go. One it doesn't hold: let go.
	Book rejoined;
	CHECK(rejoined.OnOwner(Owner(DOGMEAT, US), US, T0).verdict == Verdict::kOurs);
	CHECK(rejoined.OnOwner(Owner(PIPER, US), US, T0).verdict == Verdict::kOurs);
	reports = rejoined.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + 1s);
	REQUIRE(reports.size() == 2);
	const auto dog = std::ranges::find_if(reports, [](const auto& a_r) { return a_r.refId == DOGMEAT; });
	const auto piper = std::ranges::find_if(reports, [](const auto& a_r) { return a_r.refId == PIPER; });
	REQUIRE(dog != reports.end() && piper != reports.end());
	CHECK(dog->recruited);
	CHECK(!piper->recruited);
	// Another's, or one held for another, is never ours to let go.
	Book other;
	CHECK(other.OnOwner(Owner(DOGMEAT, THEM), US, T0).verdict == Verdict::kTheirs);
	CHECK(other.OnOwner({ PIPER, THEM, State::kHeld }, US, T0).verdict == Verdict::kHeld);
	CHECK(other.Look({}, T0 + 1s).empty());
}

TEST("companion rules: a refused copy whose owner lets the NPC go before our dismissal is reported again, not dismissed")
{
	Book book;
	(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
	REQUIRE(book.OnOwner(Owner(DOGMEAT, THEM), US, T0).verdict == Verdict::kRefused);
	CHECK(book.OnOwner({ DOGMEAT, 0, State::kFree }, US, T0 + 500ms).verdict == Verdict::kFree);
	CHECK(!book.DueDismissal(T0 + 1h));
	const auto reports = book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + 1s);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == DOGMEAT && reports[0].recruited);
	CHECK(book.OnOwner(Owner(DOGMEAT, US), US, T0 + 2s).verdict == Verdict::kOurs);
	CHECK(book.IsOurs(DOGMEAT));
	CHECK(book.Describe().find("reclaimed=1") != std::string::npos);
	// Free after a dismissal that took (the aliases are empty) is nothing to reclaim.
	Book done;
	(void)done.Look({ { PIPER, Slot::kCompanion } }, T0);
	REQUIRE(done.OnOwner(Owner(PIPER, THEM), US, T0).verdict == Verdict::kRefused);
	done.Dismissing(PIPER, T0 + 2s);
	(void)done.Look({}, T0 + 3s);
	CHECK(done.OnOwner({ PIPER, 0, State::kFree }, US, T0 + 4s).verdict == Verdict::kFree);
	CHECK(done.Look({}, T0 + 5s).empty());
}

TEST("companion rules: a look while the game isn't settled (a save or load, a loading screen, no cell) reports nothing, whatever the aliases read")
{
	// Ours, held; then a load starts: the aliases read empty for a while. No let-go, no change; the first settled look
	// with the save's aliases says it all.
	Book book;
	(void)book.Look({ { DOGMEAT, Slot::kDogmeat }, { PIPER, Slot::kCompanion } }, T0);
	CHECK(book.OnOwner(Owner(DOGMEAT, US), US, T0).verdict == Verdict::kOurs);
	CHECK(book.OnOwner(Owner(PIPER, US), US, T0).verdict == Verdict::kOurs);
	for (int i = 1; i <= 20; ++i) {
		CHECK(book.Look({}, T0 + i * 500ms, false).empty());
	}
	CHECK(book.Recruited() == 2);
	CHECK(book.IsOurs(DOGMEAT) && book.IsOurs(PIPER));
	// Settled, the aliases hold both again: nothing new.
	CHECK(book.Look({ { DOGMEAT, Slot::kDogmeat }, { PIPER, Slot::kCompanion } }, T0 + 11s, true).empty());
	CHECK(book.Describe().find("letGo=0") != std::string::npos);
	// A load whose save holds Dogmeat alone: Piper is let go once settled, not before.
	CHECK(book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + 12s, false).empty());
	book.Reload();
	CHECK(book.Look({}, T0 + 13s, false).empty());
	const auto reports = book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + 14s, true);
	REQUIRE(reports.size() == 2);
	const auto dog = std::ranges::find_if(reports, [](const auto& a_r) { return a_r.refId == DOGMEAT; });
	const auto piper = std::ranges::find_if(reports, [](const auto& a_r) { return a_r.refId == PIPER; });
	REQUIRE(dog != reports.end() && piper != reports.end());
	CHECK(dog->recruited && !piper->recruited);
	// A pending dismissal is not advanced by an unsettled look either (the game skips it; the book just answers nothing).
	Book refused;
	(void)refused.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
	REQUIRE(refused.OnOwner(Owner(DOGMEAT, THEM), US, T0).verdict == Verdict::kRefused);
	CHECK(refused.Look({}, T0 + 5s, false).empty());
	CHECK(refused.Recruited() == 1);
	CHECK(refused.DueDismissal(T0 + 5s));
}

TEST("companion rules: a refused copy let go still knows the owner; only our own spent word is forgotten")
{
	// The rig saw the refused game's known drop to 0 after its let-go while the owner still held the companion.
	Book book;
	(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
	REQUIRE(book.OnOwner(Owner(DOGMEAT, THEM), US, T0).verdict == Verdict::kRefused);
	book.Dismissing(DOGMEAT, T0 + 2s);
	const auto reports = book.Look({}, T0 + 3s);
	REQUIRE(reports.size() == 1);
	CHECK(!reports[0].recruited);
	CHECK(book.Known() == 1);
	CHECK(book.OwnerOf(DOGMEAT) == THEM);
	// Ours let go: the word is spent, known drops, and the server's free follows.
	Book ours;
	(void)ours.Look({ { PIPER, Slot::kCompanion } }, T0);
	REQUIRE(ours.OnOwner(Owner(PIPER, US), US, T0).verdict == Verdict::kOurs);
	CHECK(ours.Look({}, T0 + 1s).size() == 1);
	CHECK(ours.Known() == 0);
}

TEST("companion rules: a copy given up on after three dismissals is reported again once the companion is freed")
{
	Book book;
	(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
	REQUIRE(book.OnOwner(Owner(DOGMEAT, THEM), US, T0).verdict == Verdict::kRefused);
	for (int i = 0; i < CompanionRules::DISMISS_TRIES; ++i) {
		book.Dismissing(DOGMEAT, T0 + 2s + i * CompanionRules::DISMISS_RETRY);
	}
	CHECK(book.GivenUp(T0 + 1h).size() == 1);
	CHECK(book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + 1h).empty());
	CHECK(book.OnOwner({ DOGMEAT, 0, State::kFree }, US, T0 + 1h + 1s).verdict == Verdict::kFree);
	const auto reports = book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0 + 1h + 2s);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == DOGMEAT && reports[0].recruited);
	CHECK(book.OnOwner(Owner(DOGMEAT, US), US, T0 + 1h + 3s).verdict == Verdict::kOurs);
	CHECK(book.IsOurs(DOGMEAT));
	CHECK(!book.DueDismissal(T0 + 2h));
	CHECK(book.Describe().find("reclaimed=1") != std::string::npos);
}

TEST("companion rules: an owner that was ours and is refused later (the server's book changed under a load) is dismissed")
{
	Book book;
	(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
	CHECK(book.OnOwner(Owner(DOGMEAT, US), US, T0).verdict == Verdict::kOurs);
	CHECK(book.OnOwner(Owner(DOGMEAT, THEM), US, T0 + 1s).verdict == Verdict::kRefused);
	CHECK(!book.IsOurs(DOGMEAT));
	CHECK(book.DueDismissal(T0 + 3s));
	// Ours again (the server's book settled on us): the dismissal is off.
	CHECK(book.OnOwner(Owner(DOGMEAT, US), US, T0 + 2s).verdict == Verdict::kOurs);
	CHECK(!book.DueDismissal(T0 + 1h));
}

TEST("companion rules: a companion her own quest keeps ours that is another player's is never dismissed (no alias holds her), and is reported again once they let her go")
{
	// Curie at the lab in two games that each drive her quest: the owner's, back in the session, and a friend's whose
	// own play carried the quest on meanwhile. The server keeps her the friend's; this is the owner's game.
	const std::vector<Held> kept{ { CURIE, Slot::kCompanion, true } };
	Book                    book;
	auto                    reports = book.Look(kept, T0);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == CURIE && reports[0].recruited);
	const auto word = book.OnOwner(Owner(CURIE, THEM), US, T0 + 100ms);
	CHECK(word.verdict == Verdict::kKept);  // not kRefused: no "dismissing our copy", no notice of a recruit nobody made
	CHECK(word.playerId == THEM);
	CHECK(!word.held);
	CHECK(!book.IsOurs(CURIE));
	CHECK(book.OwnerOf(CURIE) == THEM);
	// Nothing to dismiss her from: no try, at any time, and nothing given up on.
	CHECK(!book.DueDismissal(T0 + 100ms + CompanionRules::DISMISS_DELAY));
	CHECK(!book.DueDismissal(T0 + 1h));
	CHECK(book.GivenUp(T0 + 1h).empty());
	CHECK(book.Look(kept, T0 + 1h).empty());  // answered: not said again while she is theirs
	CHECK(book.OnOwner(Owner(CURIE, THEM), US, T0 + 1h).verdict == Verdict::kTheirs);  // the same word again: news
	CHECK(!book.DueDismissal(T0 + 2h));
	// The friend's game lets her go (her quest's hold ended there, or they left and their hold lapsed): ours to keep.
	CHECK(book.OnOwner({ CURIE, 0, State::kFree }, US, T0 + 2h).verdict == Verdict::kFree);
	reports = book.Look(kept, T0 + 2h + 1s);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == CURIE && reports[0].recruited);
	CHECK(book.OnOwner(Owner(CURIE, US), US, T0 + 2h + 2s).verdict == Verdict::kOurs);
	CHECK(book.IsOurs(CURIE));
	CHECK(book.Describe().find("keptRefused=1") != std::string::npos);
	CHECK(book.Describe().find(" refused=0") != std::string::npos);
	CHECK(book.Describe().find("dismissals=0") != std::string::npos);
	CHECK(book.Describe().find("dismissed=0") != std::string::npos);
	CHECK(book.Describe().find("gaveUp=0") != std::string::npos);
	CHECK(book.Describe().find("reclaimed=1") != std::string::npos);

	// Held for a player who left: the same, worded as held.
	Book away;
	(void)away.Look(kept, T0);
	const auto held = away.OnOwner({ CURIE, THEM, State::kHeld }, US, T0);
	CHECK(held.verdict == Verdict::kKept);
	CHECK(held.held);
	CHECK(!away.DueDismissal(T0 + 1h));

	// Her quest's hold ends here while she is theirs (her 600): said let go, nothing counted as dismissed, and she is
	// still known as theirs.
	Book over;
	(void)over.Look(kept, T0);
	REQUIRE(over.OnOwner(Owner(CURIE, THEM), US, T0).verdict == Verdict::kKept);
	reports = over.Look({}, T0 + 1min);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == CURIE && !reports[0].recruited);
	CHECK(over.OwnerOf(CURIE) == THEM);
	CHECK(over.Describe().find("dismissed=0") != std::string::npos);

	// Ours, then another's (the server's book changed under a load), then ours again: never a dismissal.
	Book turns;
	(void)turns.Look(kept, T0);
	CHECK(turns.OnOwner(Owner(CURIE, US), US, T0).verdict == Verdict::kOurs);
	CHECK(turns.OnOwner(Owner(CURIE, THEM), US, T0 + 1s).verdict == Verdict::kKept);
	CHECK(!turns.IsOurs(CURIE));
	CHECK(!turns.DueDismissal(T0 + 1h));
	CHECK(turns.OnOwner(Owner(CURIE, US), US, T0 + 2s).verdict == Verdict::kOurs);
	CHECK(turns.IsOurs(CURIE));
	CHECK(turns.OnOwner(Owner(CURIE, THEM), US, T0 + 3s).verdict == Verdict::kKept);
	CHECK(turns.Describe().find("keptRefused=2") != std::string::npos);
}

TEST("companion rules: a refused companion her quest kept that an alias then takes is reported afresh and dismissed as any refused recruit, and the other way round")
{
	const std::vector<Held> kept{ { CURIE, Slot::kCompanion, true } };
	const std::vector<Held> recruited{ { CURIE, Slot::kCompanion } };

	// Kept by her quest and another's; then our Followers alias takes her (her quest's last stage, or the player's
	// recruit) while she is still theirs. Before, the refusal was spent on the keep and the alias hold was never
	// dismissed.
	Book book;
	(void)book.Look(kept, T0);
	REQUIRE(book.OnOwner(Owner(CURIE, THEM), US, T0).verdict == Verdict::kKept);
	auto reports = book.Look(recruited, T0 + 1min);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == CURIE && reports[0].recruited);  // the alias's hold, said again
	const auto word = book.OnOwner(Owner(CURIE, THEM), US, T0 + 1min + 100ms);
	CHECK(word.verdict == Verdict::kRefused);  // with the notice: this one the player sees
	const auto due = book.DueDismissal(T0 + 1min + 100ms + CompanionRules::DISMISS_DELAY);
	REQUIRE(due);
	CHECK(due->id == CURIE && due->slot == Slot::kCompanion && due->attempt == 1);
	book.Dismissing(CURIE, T0 + 1min + 2s);
	reports = book.Look({}, T0 + 1min + 3s);  // the dismissal took
	REQUIRE(reports.size() == 1);
	CHECK(!reports[0].recruited);
	CHECK(book.Describe().find("dismissed=1") != std::string::npos);
	CHECK(book.Describe().find("keptRefused=1") != std::string::npos);
	CHECK(book.Describe().find(" refused=1") != std::string::npos);

	// The other way: a refused recruit whose dismissal took while her quest still keeps her ours. The alias is free of
	// her (counted), the keep is said again, and its refusal dismisses nothing.
	Book back;
	(void)back.Look(recruited, T0);
	REQUIRE(back.OnOwner(Owner(CURIE, THEM), US, T0).verdict == Verdict::kRefused);
	back.Dismissing(CURIE, T0 + 2s);
	reports = back.Look(kept, T0 + 3s);
	REQUIRE(reports.size() == 1);
	CHECK(reports[0].refId == CURIE && reports[0].recruited);
	CHECK(back.Describe().find("dismissed=1") != std::string::npos);
	CHECK(back.OnOwner(Owner(CURIE, THEM), US, T0 + 4s).verdict == Verdict::kKept);
	CHECK(!back.DueDismissal(T0 + 1h));
	CHECK(back.GivenUp(T0 + 1h).empty());

	// One that is ours keeps its word through the change: nothing is said again.
	Book ours;
	(void)ours.Look(kept, T0);
	REQUIRE(ours.OnOwner(Owner(CURIE, US), US, T0).verdict == Verdict::kOurs);
	CHECK(ours.Look(recruited, T0 + 1min).empty());
	CHECK(ours.IsOurs(CURIE));
	CHECK(ours.Look(kept, T0 + 2min).empty());
	CHECK(ours.IsOurs(CURIE));
}

TEST("companion rules: an alias is found by name with its id, 0 among them; one not in the quest is none, never 0")
{
	using CompanionRules::AliasEntry;
	// The Followers quest as the game has it: Companion is alias 0, DogmeatCompanion 5.
	const std::vector<AliasEntry> followers{ { "Companion", 0 }, { "Unused", 1 }, { nullptr, 2 }, { "DogmeatCompanion", 5 } };
	auto found = CompanionRules::FindFollowerAliases(followers, "Companion", "DogmeatCompanion");
	REQUIRE(found.companion.has_value());
	CHECK(*found.companion == 0);
	REQUIRE(found.dogmeat.has_value());
	CHECK(*found.dogmeat == 5);
	CHECK(found.Any());
	CHECK(CompanionRules::AliasText(found.companion) == "0");

	// The name as the game compares it (case ignored); a name that only starts the same is another alias.
	CHECK(CompanionRules::AliasNamed(followers, "companion") == std::optional<std::uint32_t>{ 0 });
	CHECK(CompanionRules::AliasNamed(followers, "Compan") == std::nullopt);
	CHECK(CompanionRules::AliasNamed(followers, "CompanionX") == std::nullopt);

	// A quest with only the Dogmeat alias: the companion one is none, not 0; with neither, nothing at all.
	found = CompanionRules::FindFollowerAliases({ { "DogmeatCompanion", 0 } }, "Companion", "DogmeatCompanion");
	CHECK(!found.companion.has_value());
	CHECK(found.dogmeat == std::optional<std::uint32_t>{ 0 });
	CHECK(found.Any());
	found = CompanionRules::FindFollowerAliases({ { "Other", 0 }, { "Companion", CompanionRules::NO_ALIAS } }, "Companion", "DogmeatCompanion");
	CHECK(!found.companion.has_value());
	CHECK(!found.dogmeat.has_value());
	CHECK(!found.Any());
	CHECK(CompanionRules::AliasText(found.companion) == "none");
}

TEST("companion rules: the NPCs another player's are listed for VATS, ours and freed ones not")
{
	Book book;
	CHECK(book.OthersOf(US).empty());
	(void)book.OnOwner(Owner(DOGMEAT, THEM), US, T0);
	(void)book.OnOwner(Owner(PIPER, US), US, T0);
	(void)book.OnOwner({ CURIE, THEM, State::kHeld }, US, T0);  // held for a friend who left: still theirs
	CHECK(book.OthersOf(US) == (std::vector<std::uint32_t>{ DOGMEAT, CURIE }));
	// What the other player's game sees: our Piper is theirs to leave out.
	CHECK(book.OthersOf(THEM) == (std::vector<std::uint32_t>{ PIPER }));
	(void)book.OnOwner({ DOGMEAT, 0, State::kFree }, US, T0 + 1s);
	CHECK(book.OthersOf(US) == (std::vector<std::uint32_t>{ CURIE }));
	book.Reset();
	CHECK(book.OthersOf(US).empty());
}

TEST("companion rules: a refused copy waits for its owner's stand-in while they are here, and waiting costs no try")
{
	using CompanionRules::OwnerAt;
	Book book;
	(void)book.Look({ { DOGMEAT, Slot::kDogmeat }, { PIPER, Slot::kCompanion } }, T0);
	CHECK(book.OnOwner(Owner(DOGMEAT, THEM), US, T0).verdict == Verdict::kRefused);
	CHECK(book.OnOwner(Owner(PIPER, THEM), US, T0).verdict == Verdict::kRefused);
	const auto due = T0 + CompanionRules::DISMISS_DELAY;
	// The owner the server named is asked about; with both copies away from them, none goes.
	std::vector<std::pair<std::uint32_t, std::uint32_t>> asked;
	CHECK(!book.DueDismissal(due, [&](std::uint32_t a_id, std::uint32_t a_owner) { asked.emplace_back(a_id, a_owner); return OwnerAt::kAway; }));
	CHECK(asked.size() == 2);
	CHECK(std::ranges::all_of(asked, [](const auto& a_entry) { return a_entry.second == THEM; }));
	// One waiting keeps no other from going first.
	auto next = book.DueDismissal(due, [](std::uint32_t a_id, std::uint32_t) { return a_id == PIPER ? OwnerAt::kBeside : OwnerAt::kAway; });
	REQUIRE(next);
	CHECK(next->id == PIPER);
	// Dogmeat waited a while and has every try left; beside them at last, it goes.
	CHECK(!book.DueDismissal(due + 4min, [](std::uint32_t, std::uint32_t) { return OwnerAt::kAway; }));
	CHECK(book.GivenUp(due + 4min).empty());
	next = book.DueDismissal(due + 4min, [](std::uint32_t a_id, std::uint32_t) { return a_id == DOGMEAT ? OwnerAt::kBeside : OwnerAt::kAway; });
	REQUIRE(next);
	CHECK(next->id == DOGMEAT && next->attempt == 1);
}

TEST("companion rules: a refused copy goes as before once its owner has left, or after the wait")
{
	using CompanionRules::OwnerAt;
	const auto away = [](std::uint32_t, std::uint32_t) { return OwnerAt::kAway; };
	const auto due = T0 + CompanionRules::DISMISS_DELAY;
	{
		// Not in the session as our game knows it: no wait.
		Book book;
		(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
		CHECK(book.OnOwner(Owner(DOGMEAT, THEM), US, T0).verdict == Verdict::kRefused);
		const auto next = book.DueDismissal(due, [](std::uint32_t, std::uint32_t) { return OwnerAt::kGone; });
		REQUIRE(next);
		CHECK(next->attempt == 1);
	}
	{
		// Held for them by the server (they left): no wait, whatever our game still has of their stand-in.
		Book book;
		(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
		const auto word = book.OnOwner(Protocol::CompanionOwner{ DOGMEAT, THEM, State::kHeld }, US, T0);
		CHECK(word.verdict == Verdict::kRefused);
		CHECK(word.held);
		CHECK(book.DueDismissal(due, away));
	}
	{
		// The owner leaves while we wait: their word that it is held lets it go at once.
		Book book;
		(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
		CHECK(book.OnOwner(Owner(DOGMEAT, THEM), US, T0).verdict == Verdict::kRefused);
		CHECK(!book.DueDismissal(due + 1min, away));
		CHECK(book.OnOwner(Protocol::CompanionOwner{ DOGMEAT, THEM, State::kHeld }, US, due + 1min).verdict == Verdict::kHeld);
		CHECK(book.DueDismissal(due + 1min, away));
	}
	{
		// Here but never beside it: it goes after OWNER_WAIT, and its later tries don't wait again.
		Book book;
		(void)book.Look({ { DOGMEAT, Slot::kDogmeat } }, T0);
		CHECK(book.OnOwner(Owner(DOGMEAT, THEM), US, T0).verdict == Verdict::kRefused);
		CHECK(!book.DueDismissal(due + CompanionRules::OWNER_WAIT - 1s, away));
		auto next = book.DueDismissal(due + CompanionRules::OWNER_WAIT, away);
		REQUIRE(next);
		CHECK(next->attempt == 1);
		book.Dismissing(DOGMEAT, due + CompanionRules::OWNER_WAIT);
		next = book.DueDismissal(due + CompanionRules::OWNER_WAIT + CompanionRules::DISMISS_RETRY, away);
		REQUIRE(next);
		CHECK(next->attempt == 2);
	}
	CHECK(CompanionRules::DismissNow(OwnerAt::kBeside, false, {}));
	CHECK(CompanionRules::DismissNow(OwnerAt::kGone, false, {}));
	CHECK(CompanionRules::DismissNow(OwnerAt::kAway, true, {}));
	CHECK(!CompanionRules::DismissNow(OwnerAt::kAway, false, CompanionRules::OWNER_WAIT - 1s));
	CHECK(CompanionRules::DismissNow(OwnerAt::kAway, false, CompanionRules::OWNER_WAIT));
}

TEST("companion rules: an owner is beside our copy only in the same space and within reach")
{
	using CompanionRules::OwnerBesideCopy;
	using CompanionRules::Place;
	constexpr std::uint32_t COMMONWEALTH = 0x0000003C;
	constexpr std::uint32_t VAULT = 0x0001F8A6;
	const Place copy{ 0, COMMONWEALTH, 1000.0f, 2000.0f, 100.0f };
	CHECK(OwnerBesideCopy(Place{ 0, COMMONWEALTH, 1500.0f, 2000.0f, 100.0f }, copy));
	CHECK(OwnerBesideCopy(Place{ 0, COMMONWEALTH, 1000.0f + CompanionRules::OWNER_BESIDE_COPY, 2000.0f, 100.0f }, copy));
	CHECK(!OwnerBesideCopy(Place{ 0, COMMONWEALTH, 1000.0f + CompanionRules::OWNER_BESIDE_COPY + 10.0f, 2000.0f, 100.0f }, copy));  // across the map
	CHECK(!OwnerBesideCopy(Place{ VAULT, 0, 1000.0f, 2000.0f, 100.0f }, copy));  // the same numbers in an interior
	CHECK(!OwnerBesideCopy(std::nullopt, copy));  // never heard from, or gone
	CHECK(!OwnerBesideCopy(Place{ 0, COMMONWEALTH, 1000.0f, 2000.0f, 100.0f }, std::nullopt));  // our copy is in no cell
	CHECK(!OwnerBesideCopy(Place{ 0, COMMONWEALTH, std::numeric_limits<float>::quiet_NaN(), 2000.0f, 100.0f }, copy));
}

TEST("companion rules: the follow check says where a companion stands to its player, and comes once after a new space")
{
	using CompanionRules::Along;
	using CompanionRules::AlongWith;
	using CompanionRules::FollowWatch;
	using CompanionRules::Place;
	constexpr std::uint32_t COMMONWEALTH = 0x0000003C;
	constexpr std::uint32_t VAULT = 0x0001F8A6;
	const Place outside{ 0, COMMONWEALTH, 1000.0f, 2000.0f, 100.0f };
	CHECK(AlongWith(outside, Place{ 0, COMMONWEALTH, 1200.0f, 2000.0f, 100.0f }) == Along::kBeside);
	CHECK(AlongWith(outside, Place{ 0, COMMONWEALTH, 1000.0f + CompanionRules::OWNER_BESIDE_COPY + 10.0f, 2000.0f, 100.0f }) == Along::kSameSpace);
	CHECK(AlongWith(outside, Place{ VAULT, 0, 1000.0f, 2000.0f, 100.0f }) == Along::kElsewhere);  // left outside the door
	CHECK(AlongWith(std::nullopt, outside) == Along::kUnknown);
	CHECK(AlongWith(outside, std::nullopt) == Along::kUnknown);

	FollowWatch watch;
	const FollowWatch::Space street{ 0, COMMONWEALTH };
	const FollowWatch::Space vault{ VAULT, 0 };
	CHECK(!watch.Due(street, T0));  // the first space after a reset is only noted
	CHECK(!watch.Due(street, T0 + 1min));
	CHECK(!watch.Due(vault, T0 + 2min));  // through a door: due a while later
	CHECK(!watch.Due(vault, T0 + 2min + CompanionRules::FOLLOW_CHECK_AFTER - 1s));
	CHECK(watch.Due(vault, T0 + 2min + CompanionRules::FOLLOW_CHECK_AFTER));
	CHECK(!watch.Due(vault, T0 + 3min));  // once
	CHECK(!watch.Due(street, T0 + 4min));
	CHECK(!watch.Due(vault, T0 + 4min + 1s));  // straight back in: the wait starts again
	CHECK(watch.Due(vault, T0 + 4min + 1s + CompanionRules::FOLLOW_CHECK_AFTER));
	watch.Reset();
	CHECK(!watch.Due(street, T0 + 10min));  // a load: noted, not checked
	CHECK(!watch.Due(street, T0 + 20min));
}

namespace
{
	using Clock = CompanionRules::Clock;

	// Our player had a_previous (the server said ours), then recruited a_recruit: the game's recruit let a_previous go
	// first (FollowersScript.SetCompanion's dismissal of the one before), in the look before or the same one.
	void Switch(Book& a_book, std::uint32_t a_previous, Slot a_previousSlot, std::uint32_t a_recruit, Slot a_recruitSlot, bool a_oneLook)
	{
		(void)a_book.Look({ { a_previous, a_previousSlot } }, T0);
		REQUIRE(a_book.OnOwner(Owner(a_previous, US), US, T0 + 100ms).verdict == Verdict::kOurs);
		if (!a_oneLook) {
			const auto reports = a_book.Look({}, T0 + 10s);
			REQUIRE(reports.size() == 1);
			CHECK(reports[0].refId == a_previous && !reports[0].recruited);
		}
		const auto reports = a_book.Look({ { a_recruit, a_recruitSlot } }, T0 + 10s + 500ms);
		CHECK(std::ranges::count_if(reports, [&](const Protocol::CompanionReport& a_report) { return a_report.refId == a_recruit && a_report.recruited; }) == 1);
		CHECK(std::ranges::count_if(reports, [&](const Protocol::CompanionReport& a_report) { return a_report.refId == a_previous && !a_report.recruited; }) == (a_oneLook ? 1 : 0));
		(void)a_book.OnOwner({ a_previous, 0, State::kFree }, US, T0 + 11s);  // the server freed the one let go
	}

	// The refused recruit's dismissal, and its taking (the aliases empty at a_at).
	void DismissRefused(Book& a_book, std::uint32_t a_recruit, Clock::time_point a_at)
	{
		const auto due = a_book.DueDismissal(a_at - 1s);
		REQUIRE(due);
		CHECK(due->id == a_recruit);
		a_book.Dismissing(a_recruit, a_at - 1s);
		const auto reports = a_book.Look({}, a_at);
		REQUIRE(reports.size() == 1);
		CHECK(reports[0].refId == a_recruit && !reports[0].recruited);
	}
}

TEST("companion rules: a refused recruit that took a companion's place gives that companion back once its dismissal takes, the game's own way, once")
{
	for (const bool oneLook : { false, true }) {
		Book book;
		Switch(book, PIPER, Slot::kCompanion, CURIE, Slot::kCompanion, oneLook);
		CHECK(book.Switches() == 1);
		CHECK(book.OnOwner(Owner(CURIE, THEM), US, T0 + 12s).verdict == Verdict::kRefused);
		CHECK(!book.DueRestore(T0 + 12s, false));  // nothing yet: the refused one is still held
		DismissRefused(book, CURIE, T0 + 20s);
		CHECK(!book.DueRestore(T0 + 20s, true));  // a moment after the dismissal took
		const auto due = book.DueRestore(T0 + 20s + CompanionRules::RESTORE_DELAY, true);
		REQUIRE(due);
		CHECK(due->id == PIPER);
		CHECK(due->slot == Slot::kCompanion);
		CHECK(due->refused == CURIE);
		book.Restoring();
		CHECK(!book.DueRestore(T0 + 30s, true));  // once
		CHECK(book.RestoresCalled() == 1);
		// The game recruits her: reported as any recruit, and no switch of its own (the refused one was never ours).
		const auto reports = book.Look({ { PIPER, Slot::kCompanion } }, T0 + 31s);
		REQUIRE(reports.size() == 1);
		CHECK(reports[0].refId == PIPER && reports[0].recruited);
		CHECK(book.Switches() == 1);
		CHECK(book.OnOwner(Owner(PIPER, US), US, T0 + 32s).verdict == Verdict::kOurs);
		CHECK(book.Describe().find("restores=1/1/0") != std::string::npos);
	}
}

TEST("companion rules: Dogmeat given up for a refused recruit comes back to his own slot, and a companion given up for Dogmeat to hers")
{
	{
		Book book;
		Switch(book, DOGMEAT, Slot::kDogmeat, PIPER, Slot::kCompanion, false);
		(void)book.OnOwner(Owner(PIPER, THEM), US, T0 + 12s);
		DismissRefused(book, PIPER, T0 + 20s);
		const auto due = book.DueRestore(T0 + 25s, true);
		REQUIRE(due);
		CHECK(due->id == DOGMEAT && due->slot == Slot::kDogmeat);
	}
	{
		Book book;
		Switch(book, PIPER, Slot::kCompanion, DOGMEAT, Slot::kDogmeat, false);
		(void)book.OnOwner(Owner(DOGMEAT, THEM), US, T0 + 12s);
		DismissRefused(book, DOGMEAT, T0 + 20s);
		const auto due = book.DueRestore(T0 + 25s, true);
		REQUIRE(due);
		CHECK(due->id == PIPER && due->slot == Slot::kCompanion);
	}
}

TEST("companion rules: no companion is given back for a recruit granted, one long after a let-go, or a let-go of one never ours")
{
	{
		Book book;  // granted: the switch stands
		Switch(book, PIPER, Slot::kCompanion, CURIE, Slot::kCompanion, false);
		CHECK(book.OnOwner(Owner(CURIE, US), US, T0 + 12s).verdict == Verdict::kOurs);
		(void)book.Look({}, T0 + 1min);  // dismissed later by our player
		CHECK(!book.DueRestore(T0 + 2min, true));
	}
	{
		Book book;  // our player dismissed her, and recruited another a while later: no switch
		(void)book.Look({ { PIPER, Slot::kCompanion } }, T0);
		(void)book.OnOwner(Owner(PIPER, US), US, T0);
		(void)book.Look({}, T0 + 10s);
		(void)book.Look({ { CURIE, Slot::kCompanion } }, T0 + 10s + CompanionRules::SWITCH_WINDOW + 1s);
		CHECK(book.Switches() == 0);
		(void)book.OnOwner(Owner(CURIE, THEM), US, T0 + 20s);
		DismissRefused(book, CURIE, T0 + 30s);
		CHECK(!book.DueRestore(T0 + 40s, true));
	}
	{
		Book book;  // the one let go was never said ours (refused itself): nothing to give back
		(void)book.Look({ { PIPER, Slot::kCompanion } }, T0);
		(void)book.OnOwner(Owner(PIPER, THEM), US, T0);
		DismissRefused(book, PIPER, T0 + 10s);
		(void)book.Look({ { CURIE, Slot::kCompanion } }, T0 + 11s);
		CHECK(book.Switches() == 0);
	}
}

TEST("companion rules: a companion due back is dropped once the aliases hold another, once she is another player's, or after the wait")
{
	{
		Book book;  // our player recruited someone else meanwhile
		Switch(book, PIPER, Slot::kCompanion, CURIE, Slot::kCompanion, false);
		(void)book.OnOwner(Owner(CURIE, THEM), US, T0 + 12s);
		DismissRefused(book, CURIE, T0 + 20s);
		CHECK(!book.DueRestore(T0 + 25s, false));
		CHECK(!book.DueRestore(T0 + 26s, true));
		CHECK(book.RestoresDropped() == 1);
	}
	{
		Book book;  // a friend recruited her in between
		Switch(book, PIPER, Slot::kCompanion, CURIE, Slot::kCompanion, false);
		(void)book.OnOwner(Owner(CURIE, THEM), US, T0 + 12s);
		(void)book.OnOwner(Owner(PIPER, THEM), US, T0 + 15s);
		DismissRefused(book, CURIE, T0 + 20s);
		CHECK(!book.DueRestore(T0 + 25s, true));
		CHECK(book.RestoresDropped() == 1);
	}
	{
		Book book;  // never a moment the game could take it (paused, in a talk) for the whole wait
		Switch(book, PIPER, Slot::kCompanion, CURIE, Slot::kCompanion, false);
		(void)book.OnOwner(Owner(CURIE, THEM), US, T0 + 12s);
		DismissRefused(book, CURIE, T0 + 20s);
		CHECK(book.DueRestore(T0 + 25s, true));  // due, but the caller couldn't make it
		CHECK(!book.DueRestore(T0 + 20s + CompanionRules::RESTORE_WAIT, true));
		CHECK(book.RestoresDropped() == 1);
	}
	{
		Book book;  // a load or the session's end forgets it
		Switch(book, PIPER, Slot::kCompanion, CURIE, Slot::kCompanion, false);
		(void)book.OnOwner(Owner(CURIE, THEM), US, T0 + 12s);
		DismissRefused(book, CURIE, T0 + 20s);
		book.Reload();
		CHECK(!book.DueRestore(T0 + 25s, true));
	}
}

TEST("companion rules: a companion given back and refused too (taken in between) is dismissed, and nothing is given back after it")
{
	Book book;
	Switch(book, PIPER, Slot::kCompanion, CURIE, Slot::kCompanion, false);
	(void)book.OnOwner(Owner(CURIE, THEM), US, T0 + 12s);
	DismissRefused(book, CURIE, T0 + 20s);
	REQUIRE(book.DueRestore(T0 + 25s, true));
	book.Restoring();
	(void)book.Look({ { PIPER, Slot::kCompanion } }, T0 + 26s);
	CHECK(book.OnOwner(Owner(PIPER, THEM), US, T0 + 27s).verdict == Verdict::kRefused);
	const auto due = book.DueDismissal(T0 + 27s + CompanionRules::DISMISS_DELAY);
	REQUIRE(due);
	CHECK(due->id == PIPER);
	book.Dismissing(PIPER, T0 + 29s);
	(void)book.Look({}, T0 + 30s);
	CHECK(!book.DueRestore(T0 + 40s, true));
	CHECK(book.RestoresCalled() == 1);
}

TEST("companion rules: our companion told to wait is kept while unloaded, said standing where it last stood")
{
	using CompanionRules::KeepsUnloaded;
	constexpr float WAIT = 2.0f;  // iFollower_Com_Wait in Fallout4.esm
	CHECK(KeepsUnloaded(true, 2.0f, WAIT, true, true));
	CHECK(!KeepsUnloaded(true, 1.0f, WAIT, true, true));   // following: the engine brings it along, or it is let go as before
	CHECK(!KeepsUnloaded(true, 0.0f, WAIT, true, true));
	CHECK(!KeepsUnloaded(false, 2.0f, WAIT, true, true));  // not our companion (dismissed, or a settler at a post)
	CHECK(!KeepsUnloaded(true, 2.0f, WAIT, false, true));  // dead, disabled or deleted
	CHECK(!KeepsUnloaded(true, 2.0f, WAIT, true, false));  // never sent a state: nowhere to say it stands
	CHECK(!KeepsUnloaded(true, -1.0f, WAIT, true, true));  // the value couldn't be read

	Protocol::ActorState last;
	last.refId = PIPER;
	last.cell = 0;
	last.worldspace = 0x0000003C;
	last.x = 100.0f;
	last.y = 200.0f;
	last.z = 300.0f;
	last.heading = 1.5f;
	last.speed = 120.0f;
	last.moveMode = 3;
	last.flags = Protocol::kRunning | Protocol::kWeaponDrawn | Protocol::kOwnGait | Protocol::kOwnDirection | Protocol::kInAir;
	last.direction = 7;
	last.gait = 2;
	last.gaitRate = 64;
	last.aimPitch = 10;
	last.aimTurn = 30;
	last.sentMs = 1000;
	last.life = Protocol::ActorLife::kUp;
	const auto standing = CompanionRules::Standing(last, 5000);
	CHECK(standing.refId == PIPER);
	CHECK(standing.worldspace == 0x0000003C && standing.cell == 0);
	CHECK(standing.x == 100.0f && standing.y == 200.0f && standing.z == 300.0f && standing.heading == 1.5f);
	CHECK(standing.speed == 0.0f);
	CHECK(standing.sentMs == 5000);
	CHECK(standing.flags == Protocol::kWeaponDrawn);
	CHECK(standing.direction == 0 && standing.gait == 0 && standing.gaitRate == 0);
	CHECK(standing.aimPitch == Protocol::NO_AIM);
	CHECK(standing.aimTurn == 0);
	CHECK(standing.IsFinite());
	CHECK(CompanionRules::STANDING_EVERY < NpcPlace::LOST_AFTER);  // a copy with no state that long runs its own AI
}
