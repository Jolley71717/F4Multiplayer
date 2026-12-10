// The 3D the mod lately had the engine drop or rebuild (game/Drop3DJournal.h): a register at a crash that points at one of its
// nodes is named in the report, newest first; none is said too.

#include "Test.h"

#include "game/Drop3DJournal.h"

#include <array>
#include <initializer_list>

using namespace Drop3DJournal;

namespace
{
	template <std::size_t E, std::size_t N>
	void Add(Journal<E, N>& a_journal, std::uint32_t a_formId, What a_what, std::uint64_t a_atMs, std::initializer_list<std::uintptr_t> a_nodes)
	{
		auto& entry = a_journal.Begin();
		entry.formId = a_formId;
		entry.player = 1;
		entry.what = a_what;
		entry.atMs = a_atMs;
		for (const auto node : a_nodes) {
			if (entry.count < N) {
				entry.nodes[entry.count++] = node;
			} else {
				entry.capped = true;
			}
		}
		a_journal.Commit();
	}
}

TEST("Drop3D journal: a register at a dropped node is found, newest first, exact before inside")
{
	Journal<4, 8> journal;
	Add(journal, 0xFF00130C, What::kStandIn, 1000, { 0x1A700000000, 0x1A7E9E28A00, 0x1A7E9E29000 });
	Add(journal, 0xFF0010AD, What::kRebuild, 2000, { 0x1A800000000, 0x1A7E9E28A00 });
	auto match = journal.Find(0x1A7E9E28A00);
	CHECK(match.has_value());
	CHECK(journal.At(match->entry).formId == 0xFF0010AD);  // the newest that had it
	CHECK(match->node == 1);
	CHECK(match->exact);
	match = journal.Find(0x1A7E9E29010);
	CHECK(match.has_value());
	CHECK(!match->exact);
	CHECK(journal.At(match->entry).formId == 0xFF00130C);
	CHECK(match->node == 2);
	CHECK(!journal.Find(0x1A7E9E29000 + INSIDE).has_value());
	CHECK(!journal.Find(0).has_value());
	CHECK(!journal.Find(0x20).has_value());
}

TEST("Drop3D journal: the oldest is written over once it is full, and a 3D with more nodes than kept is capped")
{
	Journal<2, 4> journal;
	Add(journal, 1, What::kStandIn, 1, { 0x10000000 });
	Add(journal, 2, What::kStandIn, 2, { 0x20000000 });
	Add(journal, 3, What::kFrame, 3, { 0x30000000 });
	CHECK(journal.Size() == 2);
	CHECK(journal.Noted() == 3);
	CHECK(journal.At(0).formId == 3);
	CHECK(journal.At(1).formId == 2);
	CHECK(!journal.Find(0x10000000).has_value());
	CHECK(journal.Find(0x30000000).has_value());
	Journal<1, 2> small;
	Add(small, 9, What::kStandIn, 1, { 0x10000000, 0x20000000, 0x30000000 });
	CHECK(small.At(0).capped);
	CHECK(small.At(0).count == 2);
	CHECK(!small.Find(0x30000000).has_value());
}

TEST("Drop3D journal: the crash report names the match, or says there is none")
{
	Journal<4, 8> journal;
	CrashReport::Text<1024> text;
	const std::array<Value, 2> values{ { { "rbx", 0x1A7E9E28A00 }, { "rax", 0 } } };
	AppendMatches(text, journal, std::span<const Value>{ values }, 5000);
	CHECK(text.View() == "No 3D was dropped or rebuilt by the mod this session.\n");
	Add(journal, 0xFF00130C, What::kStandIn, 1500, { 0x1A700000000, 0x1A7E9E28A00 });
	text.Clear();
	AppendMatches(text, journal, std::span<const Value>{ values }, 5000);
	CHECK(text.View() == "3D the mod dropped or rebuilt lately, that a register points at:\n  rbx is node 1 of 2 of stand-in 0xFF00130C (player 1), 3500 ms before, on the main thread\n");
	text.Clear();
	const std::array<Value, 1> other{ { { "rbx", 0x1A900000000 } } };
	AppendMatches(text, journal, std::span<const Value>{ other }, 5000);
	CHECK(text.View() == "No register points at 3D the mod dropped or rebuilt lately (1 kept, the newest 3500 ms before).\n");
}
