#include "Test.h"
#include "game/UnlinkedPiece.h"

#include <algorithm>
#include <set>

// A piece a settlement came with that is loose in one game and linked to the workbench in another (src/game/UnlinkedPiece.h).

using UnlinkedPiece::Judge;
using UnlinkedPiece::Link;
using UnlinkedPiece::Take;
using RemoteEdits::Verdict;

namespace
{
	// Sanctuary's patio chair, loose, as the plugin places it.
	constexpr UnlinkedPiece::Facts CHAIR{ .link = Link::kNone, .sameBase = true, .piece = true, .sameSpace = true, .canScrap = true, .area = Verdict::kApply };

	template <class Change>
	UnlinkedPiece::Judgement With(Change&& a_change)
	{
		auto facts = CHAIR;
		a_change(facts);
		return Judge(facts);
	}

	bool Refused(const UnlinkedPiece::Judgement& a_judged)
	{
		return a_judged.take == Take::kRefuse && a_judged.why != nullptr;
	}
}

TEST("unlinked piece: a loose piece a settlement came with is taken in; one linked to the workbench is its own already")
{
	CHECK(Judge(CHAIR).take == Take::kTakeIn);
	CHECK(With([](auto& f) { f.link = Link::kThisBench; }).take == Take::kLinked);
	// A linked one is asked nothing more, as ever: a bed a quest holds, a crop no recipe scraps.
	CHECK(With([](auto& f) {
		f.link = Link::kThisBench;
		f.quest = f.switched = true;
		f.sameSpace = f.canScrap = false;
		f.area = Verdict::kRefuse;
	}).take == Take::kLinked);
}

TEST("unlinked piece: refused with its reason when it is another workbench's, a quest's, an enable parent's, out of reach or not to be scrapped")
{
	CHECK(Refused(With([](auto& f) { f.link = Link::kOtherBench; })));
	CHECK(Refused(With([](auto& f) { f.quest = true; })));
	CHECK(Refused(With([](auto& f) { f.switched = true; })));
	CHECK(Refused(With([](auto& f) { f.sameSpace = false; })));
	CHECK(Refused(With([](auto& f) { f.canScrap = false; })));
	CHECK(Refused(With([](auto& f) { f.area = Verdict::kRefuse; })));
	CHECK(Refused(With([](auto& f) { f.sameBase = false; })));
	CHECK(Refused(With([](auto& f) { f.piece = false; })));
	// Another object, or an actor, is refused though it is linked.
	CHECK(Refused(With([](auto& f) { f.link = Link::kThisBench; f.sameBase = false; })));
	CHECK(Refused(With([](auto& f) { f.link = Link::kThisBench; f.piece = false; })));
}

TEST("unlinked piece: waits while the build area isn't loaded, but only if nothing else refuses it")
{
	CHECK(With([](auto& f) { f.area = Verdict::kWait; }).take == Take::kWait);
	CHECK(Refused(With([](auto& f) { f.area = Verdict::kWait; f.quest = true; })));
}

TEST("unlinked piece: a scrap that waits for a held piece is tried again when it is put down, once")
{
	UnlinkedPiece::HeldScraps scraps;
	std::set<std::uint32_t>   held{ 0x0010A99A, 0x0010A9A6 };
	const auto                isHeld = [&](std::uint32_t a_ref) { return held.contains(a_ref); };
	scraps.Note(0x0010A99A);
	scraps.Note(0x0010A9A6);
	CHECK(scraps.PutDown(isHeld).empty());
	held.erase(0x0010A99A);
	CHECK(scraps.PutDown(isHeld) == std::vector<std::uint32_t>{ 0x0010A99A });
	CHECK(scraps.PutDown(isHeld).empty());
	held.clear();
	CHECK(scraps.PutDown(isHeld) == std::vector<std::uint32_t>{ 0x0010A9A6 });
	scraps.Note(0x0010A9A6);
	scraps.Clear();
	CHECK(scraps.PutDown(isHeld).empty());
}
