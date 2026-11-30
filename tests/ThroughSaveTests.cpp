#include "Test.h"

#include "game/ThroughSave.h"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace
{
	constexpr ThroughSave::StandIn STAYS{ .there = true, .disabled = false, .anchored = true, .seated = false, .talking = false, .framesStay = true };
}

TEST("through save: a stand-in standing in a cell, with its frames free, stays in the world through the save")
{
	CHECK(ThroughSave::Stays(STAYS));
}

TEST("through save: a stand-in that is gone, off, in no cell, seated, talking or with a frame someone else is in goes as before")
{
	auto gone = STAYS;
	gone.there = false;
	CHECK(!ThroughSave::Stays(gone));
	auto off = STAYS;
	off.disabled = true;
	CHECK(!ThroughSave::Stays(off));
	auto adrift = STAYS;
	adrift.anchored = false;
	CHECK(!ThroughSave::Stays(adrift));
	auto seated = STAYS;
	seated.seated = true;
	CHECK(!ThroughSave::Stays(seated));
	auto talking = STAYS;
	talking.talking = true;
	CHECK(!ThroughSave::Stays(talking));
	auto frames = STAYS;
	frames.framesStay = false;
	CHECK(!ThroughSave::Stays(frames));
}

TEST("through save: a copy stays when it is there, switched on and in a cell")
{
	CHECK(ThroughSave::Stays(ThroughSave::Copy{ .there = true, .disabled = false, .anchored = true }));
	CHECK(!ThroughSave::Stays(ThroughSave::Copy{ .there = false, .disabled = false, .anchored = true }));
	CHECK(!ThroughSave::Stays(ThroughSave::Copy{ .there = true, .disabled = true, .anchored = true }));
	CHECK(!ThroughSave::Stays(ThroughSave::Copy{ .there = true, .disabled = false, .anchored = false }));
}

TEST("through save: the temporary flag is bit 14, and only it comes off after the save")
{
	static_assert(ThroughSave::TEMPORARY == 0x4000u);
	static_assert(ThroughSave::Without(0x4000u | 0x20u | 0x400u) == (0x20u | 0x400u));
	static_assert(ThroughSave::Without(0x8u) == 0x8u);
	std::uint32_t flags = 0x4000u | 0x1u;
	flags = ThroughSave::Without(flags);
	CHECK(flags == 0x1u);
}

TEST("through save: a reference kept gets the flag once, and is listed until the save is written")
{
	ThroughSave::Book book;
	int               ref = 0;
	const auto        flags = book.Keep(0xFF001234, &ref, 0x408u);
	CHECK(flags.has_value());
	CHECK(*flags == (0x408u | ThroughSave::TEMPORARY));
	CHECK(book.Has(&ref));
	CHECK(book.Size() == 1);
	// Asked again (its frame copy is also the one it wears): not written twice, still listed once.
	CHECK(!book.Keep(0xFF001234, &ref, *flags).has_value());
	CHECK(book.Size() == 1);
}

TEST("through save: a form with the flag already, no id or no reference is never kept")
{
	ThroughSave::Book book;
	int               ref = 0;
	CHECK(!book.Keep(0xFF000001, &ref, ThroughSave::TEMPORARY).has_value());  // the engine's own temporary form: not ours to take it off
	CHECK(!book.Keep(0, &ref, 0).has_value());
	CHECK(!book.Keep(0xFF000002, nullptr, 0).has_value());
	CHECK(book.Empty());
	CHECK(!book.Has(&ref));
	CHECK(!book.Has(nullptr));
}

TEST("through save: past MAX_KEPT nothing more is kept (it goes as before)")
{
	ThroughSave::Book book;
	std::vector<int>  refs(ThroughSave::MAX_KEPT + 1);
	for (std::size_t i = 0; i < ThroughSave::MAX_KEPT; ++i) {
		CHECK(book.Keep(0xFF000000u + static_cast<std::uint32_t>(i) + 1, &refs[i], 0).has_value());
	}
	CHECK(!book.Keep(0xFFF00000u, &refs[ThroughSave::MAX_KEPT], 0).has_value());
	CHECK(book.Size() == ThroughSave::MAX_KEPT);
}

TEST("through save: after the save only what is still the same reference under its id is given back, and the book is empty")
{
	ThroughSave::Book book;
	int               standIn = 0, frame = 0, light = 0, other = 0;
	CHECK(book.Keep(0xFF000010, &standIn, 0).has_value());
	CHECK(book.Keep(0xFF000011, &frame, 0).has_value());
	CHECK(book.Keep(0xFF000012, &light, 0).has_value());
	// The light's form is gone; another reference has the frame's id.
	std::unordered_map<std::uint32_t, const void*> now{ { 0xFF000010, &standIn }, { 0xFF000011, &other } };
	const auto back = book.TakeBack([&](std::uint32_t a_id) -> const void* {
		const auto it = now.find(a_id);
		return it != now.end() ? it->second : nullptr;
	});
	CHECK(back.size() == 1);
	CHECK(back.size() == 1 && back[0].id == 0xFF000010 && back[0].ref == &standIn);
	CHECK(book.Empty());
	CHECK(!book.Has(&standIn));
	// A second take gives nothing back: the safeties after the save find nothing left.
	CHECK(book.TakeBack([](std::uint32_t) -> const void* { return nullptr; }).empty());
}
