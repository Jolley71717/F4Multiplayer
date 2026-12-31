#include "Test.h"

#include "SourceTree.h"
#include "game/SaveStrays.h"
#include "game/ThroughSave.h"

#include <atomic>
#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <initializer_list>
#include <unordered_map>
#include <vector>

namespace
{
	using ThroughSave::Holder;

	constexpr ThroughSave::Actor STANDS{ .there = true, .disabled = false, .anchored = true, .ours = true, .seated = false, .talking = false, .inFrame = false, .framesStay = true };
	constexpr ThroughSave::Copy  LIES{ .there = true, .disabled = false, .anchored = true, .ours = true };

	// Each holder kind, given one fact changed from STANDS: whether it stays.
	bool StaysWith(Holder a_holder, bool ThroughSave::Actor::*a_fact, bool a_value)
	{
		auto facts = STANDS;
		facts.*a_fact = a_value;
		return ThroughSave::Stays(a_holder, facts);
	}
}

TEST("through save: a stand-in or an NPC copy standing in a cell, ours, stays in the world through the save")
{
	static_assert(ThroughSave::MayStay(STANDS));
	static_assert(ThroughSave::Stays(Holder::kStandIn, STANDS));
	static_assert(ThroughSave::Stays(Holder::kNpcCopy, STANDS));
}

TEST("through save: gone, off, in no cell, not ours, seated or talking: neither a stand-in nor an NPC copy stays")
{
	for (const auto holder : { Holder::kStandIn, Holder::kNpcCopy }) {
		CHECK(!StaysWith(holder, &ThroughSave::Actor::there, false));
		CHECK(!StaysWith(holder, &ThroughSave::Actor::disabled, true));
		CHECK(!StaysWith(holder, &ThroughSave::Actor::anchored, false));
		CHECK(!StaysWith(holder, &ThroughSave::Actor::ours, false));
		CHECK(!StaysWith(holder, &ThroughSave::Actor::seated, true));
		CHECK(!StaysWith(holder, &ThroughSave::Actor::talking, true));
	}
}

TEST("through save: an NPC copy in a frame goes as before, with its copies; a stand-in in one stays only with its frames")
{
	// The NPC copy's frame copy would be let go of as the game's (RemotePlayers::Discard) or by MirrorFrames, and saved.
	CHECK(!StaysWith(Holder::kNpcCopy, &ThroughSave::Actor::inFrame, true));
	// Its frames are not its to judge: framesStay is a stand-in's.
	CHECK(StaysWith(Holder::kNpcCopy, &ThroughSave::Actor::framesStay, false));
	// A stand-in in its friend's frame copy stays when that copy stays with it, and goes when it can't.
	CHECK(StaysWith(Holder::kStandIn, &ThroughSave::Actor::inFrame, true));
	auto framed = STANDS;
	framed.inFrame = true;
	framed.framesStay = false;
	CHECK(!ThroughSave::Stays(Holder::kStandIn, framed));
	CHECK(!StaysWith(Holder::kStandIn, &ThroughSave::Actor::framesStay, false));
}

TEST("through save: a seated or talking NPC copy goes whether or not it is in a frame")
{
	auto raider = STANDS;
	raider.seated = true;
	CHECK(!ThroughSave::Stays(Holder::kNpcCopy, raider));
	raider.inFrame = true;
	CHECK(!ThroughSave::Stays(Holder::kNpcCopy, raider));
	auto speaker = STANDS;
	speaker.talking = true;
	CHECK(!ThroughSave::Stays(Holder::kNpcCopy, speaker));
}

TEST("through save: a copy stays when it is there, switched on, in a cell and ours")
{
	CHECK(ThroughSave::Stays(LIES));
	auto gone = LIES;
	gone.there = false;
	CHECK(!ThroughSave::Stays(gone));
	auto off = LIES;
	off.disabled = true;
	CHECK(!ThroughSave::Stays(off));
	auto adrift = LIES;
	adrift.anchored = false;
	CHECK(!ThroughSave::Stays(adrift));
	auto games = LIES;
	games.ours = false;
	CHECK(!ThroughSave::Stays(games));
}

namespace
{
	constexpr ThroughSave::Frame PARKED{ .there = true, .disabled = false, .anchored = true, .ours = true, .wornByHolder = false, .free = true };
}

TEST("through save: a parked frame copy with nobody in it stays, as an item's copy does")
{
	auto parked = PARKED;
	CHECK(ThroughSave::Stays(parked));
	parked.free = false;  // someone else in it, or being sent out of it
	CHECK(!ThroughSave::Stays(parked));
}

TEST("through save: a frame copy the stand-in kept with it wears stays, though the engine has it off and it has no 3D")
{
	// The rig (PR 707, 2026-11-29): the worn copy read as off, so every save took a friend in power armor out for 4.6 s.
	auto worn = PARKED;
	worn.disabled = true;
	worn.wornByHolder = true;
	CHECK(ThroughSave::Stays(worn));
	// Off and worn by nobody that stays: on its way out, it goes.
	worn.wornByHolder = false;
	CHECK(!ThroughSave::Stays(worn));
}

TEST("through save: a frame copy someone else is in, not ours, gone or in no cell goes, worn or not")
{
	for (const bool wornByHolder : { false, true }) {
		auto frame = PARKED;
		frame.wornByHolder = wornByHolder;
		frame.disabled = wornByHolder;
		CHECK(ThroughSave::Stays(frame));
		auto taken = frame;
		taken.free = false;
		CHECK(!ThroughSave::Stays(taken));
		auto games = frame;
		games.ours = false;
		CHECK(!ThroughSave::Stays(games));
		auto gone = frame;
		gone.there = false;
		CHECK(!ThroughSave::Stays(gone));
		auto adrift = frame;
		adrift.anchored = false;
		CHECK(!ThroughSave::Stays(adrift));
	}
}

TEST("through save: a stand-in in power armor stays with its worn frame; an NPC copy in one never does")
{
	auto standIn = STANDS;
	standIn.inFrame = true;
	auto worn = PARKED;
	worn.disabled = true;
	worn.wornByHolder = true;
	standIn.framesStay = ThroughSave::Stays(worn);
	CHECK(ThroughSave::Stays(Holder::kStandIn, standIn));
	CHECK(!ThroughSave::Stays(Holder::kNpcCopy, standIn));
	// Someone else in the frame the stand-in wears (a send-out under way): the stand-in goes with it.
	worn.free = false;
	standIn.framesStay = ThroughSave::Stays(worn);
	CHECK(!ThroughSave::Stays(Holder::kStandIn, standIn));
}

TEST("through save: only a created reference the session placed, not deleted and in a cell, is given the flag")
{
	static_assert(ThroughSave::MayKeep(true, true, false, true));
	static_assert(!ThroughSave::MayKeep(false, true, false, true));   // one of the game's own forms
	static_assert(!ThroughSave::MayKeep(true, false, false, true));   // created, but not placed by the session (the game's, or a player's)
	static_assert(!ThroughSave::MayKeep(true, true, true, true));     // deleted
	static_assert(!ThroughSave::MayKeep(true, true, false, false));   // no cell to be saved under
	bool placed = true;
	CHECK(ThroughSave::MayKeep(true, placed, false, true));
	placed = false;
	CHECK(!ThroughSave::MayKeep(true, placed, false, true));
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

TEST("through save: a reference given back whose id is no longer the one it was kept under was let go of by the engine while kept")
{
	// The engine's let-go writes 0 into the id of a form with the flag and leaves its map entry (GitHub #810).
	static_assert(ThroughSave::LetGoWhileKept(0xFF0021C7, 0));
	static_assert(ThroughSave::LetGoWhileKept(0xFF0021C7, 0xFF0021C8));
	// Still under its id: only the flag comes off.
	static_assert(!ThroughSave::LetGoWhileKept(0xFF0021C7, 0xFF0021C7));
	// Nothing is ever kept under no id (Book::Keep), so nothing is taken for one let go of.
	static_assert(!ThroughSave::LetGoWhileKept(0, 0));
	static_assert(!ThroughSave::LetGoWhileKept(0, 0xFF000001));
}

TEST("through save: a let-go is done again only while the forms' map still holds the form under the id it was kept under")
{
	// Let go of while kept: the map still holds it under the kept id, so the engine's skipped steps are done again.
	static_assert(ThroughSave::RedoLetGo(0xFF0021C7, 0, true));
	// Let go of between the flag coming off and the id's read: the engine's usual let-go already took it out of the map and
	// gave the id back; done again, the id would be given back twice.
	static_assert(!ThroughSave::RedoLetGo(0xFF0021C7, 0, false));
	// Still under its id: nothing to do, whatever the map says.
	static_assert(!ThroughSave::RedoLetGo(0xFF0021C7, 0xFF0021C7, true));
	static_assert(!ThroughSave::RedoLetGo(0, 0, true));
}

TEST("through save: of what the book gives back, only the one the engine let go of meanwhile is taken out of the map again")
{
	// What TakeFlagsOff sees: the map still has each kept reference under its id (TakeBack), and each one's id now, read
	// through our hold. The copy's cell unloaded during the fast travel's loading screen: its id is 0.
	struct Form
	{
		std::uint32_t id;
	};
	ThroughSave::Book book;
	Form              copy{ 0xFF0021C7 }, standIn{ 0xFF001256 }, late{ 0xFF0021C9 };
	CHECK(book.Keep(copy.id, &copy, 0).has_value());
	CHECK(book.Keep(standIn.id, &standIn, 0).has_value());
	CHECK(book.Keep(late.id, &late, 0).has_value());
	copy.id = 0;  // the engine's SetFormID(0, true) under the flag
	std::unordered_map<std::uint32_t, const void*> map{ { 0xFF0021C7, &copy }, { 0xFF001256, &standIn }, { 0xFF0021C9, &late } };
	const auto lookUp = [&](std::uint32_t a_id) -> const void* {
		const auto it = map.find(a_id);
		return it != map.end() ? it->second : nullptr;
	};
	const auto back = book.TakeBack(lookUp);
	CHECK(back.size() == 3);
	// Let go of by the engine after its flag came off, before its id was read: the usual let-go, out of the map already.
	map.erase(0xFF0021C9);
	late.id = 0;
	std::vector<std::uint32_t> taken;
	for (const auto& entry : back) {
		if (ThroughSave::RedoLetGo(entry.id, static_cast<const Form*>(entry.ref)->id, lookUp(entry.id) == entry.ref)) {
			taken.push_back(entry.id);
		}
	}
	CHECK(taken.size() == 1 && taken[0] == 0xFF0021C7);
}

TEST("through save: a form's vtable is the game's only inside the game's image and aligned; a freed form's (null, the heap) is not")
{
	constexpr std::uintptr_t BEGIN = 0x7FF6'0000'0000, END = BEGIN + 0x0700'0000;
	static_assert(ThroughSave::GameVtable(BEGIN + 0x2C8'1E18, BEGIN, END));
	static_assert(ThroughSave::GameVtable(BEGIN, BEGIN, END));
	static_assert(!ThroughSave::GameVtable(END, BEGIN, END));
	static_assert(!ThroughSave::GameVtable(0, BEGIN, END));                    // a block on the allocator's free list (GitHub #756)
	static_assert(!ThroughSave::GameVtable(0x0000'01F3'4A2C'0040, BEGIN, END));  // a link into the heap
	static_assert(!ThroughSave::GameVtable(BEGIN + 0x2C8'1E1C, BEGIN, END));    // not aligned
	static_assert(!ThroughSave::GameVtable(BEGIN + 8, 0, 0));                   // no image known
}

TEST("through save: an entry of the forms' map is taken out only when it is still the one found, under a created id, and no module's object")
{
	// GitHub #829: a stand-in's entry, freed memory with a scrambled link for its first word. Taken out.
	static_assert(ThroughSave::TakeOutBroken(true, true, false, false));
	// A live form (its vtable the game's) is never taken out.
	static_assert(!ThroughSave::TakeOutBroken(true, true, true, false));
	// A form of the game's files (not a created id) is left to the game.
	static_assert(!ThroughSave::TakeOutBroken(false, true, false, false));
	// The entry changed since the walk (taken out, or another form under the id now): left as it is.
	static_assert(!ThroughSave::TakeOutBroken(true, false, false, false));
	// Its first word inside a loaded module: a form of another plugin's own class, alive.
	static_assert(!ThroughSave::TakeOutBroken(true, true, false, true));
}

TEST("through save: a freed form left in the forms' map is found by a load's look-up by id until it is taken out (GitHub #829)")
{
	// The forms' map as the joiner's game had it as the load began: their friend's first stand-in, kept through an autosave
	// on the save's own thread during a fast travel, let go of by its cell under the flag, then freed with its entry left
	// (0.29.0, before SaveGuard::TakeOutLetGo); the friend's stand-in now, alive; a form of the game's files.
	constexpr std::uintptr_t BEGIN = 0x7FF6'1D20'0000, END = BEGIN + 0x0426'0000;
	struct Form
	{
		std::uintptr_t vtable;
	};
	Form freedStandIn{ 0x4208'3400'C40C'6500 }, standIn{ BEGIN + 0x241'83B0 }, gameRef{ BEGIN + 0x241'83B0 };
	std::unordered_map<std::uint32_t, const Form*> map{ { 0xFF001EE0, &freedStandIn }, { 0xFF001A21, &standIn }, { 0x0001A4D7, &gameRef } };
	// The load's Papyrus VM asks where an item's scripts moved from (HandlePolicy +109A8B0): it looks the item's container up
	// by id and calls AsReference (vtable +0x198) on whatever the map gives, unless that is null.
	const auto loadCallsIntoFreed = [&](std::uint32_t a_container) {
		const auto it = map.find(a_container);
		return it != map.end() && !ThroughSave::GameVtable(it->second->vtable, BEGIN, END);
	};
	CHECK(loadCallsIntoFreed(0xFF001EE0));  // the crash: Fallout4.exe+109A8F4, reading 0xFFFFFFFFFFFFFFFF

	// SaveGuard's walk before the load (PruneBroken): each created id whose form has no game vtable, then TakeOutBroken.
	std::vector<std::pair<std::uint32_t, const Form*>> broken;
	for (const auto& [id, form] : map) {
		if (SaveStrays::IsCreatedId(id) && !ThroughSave::GameVtable(form->vtable, BEGIN, END)) {
			broken.emplace_back(id, form);
		}
	}
	CHECK(broken.size() == 1);
	for (const auto& [id, form] : broken) {
		const auto it = map.find(id);
		const bool same = it != map.end() && it->second == form;
		if (ThroughSave::TakeOutBroken(SaveStrays::IsCreatedId(id), same, false, false)) {
			map.erase(id);
		}
	}
	CHECK(!loadCallsIntoFreed(0xFF001EE0));
	CHECK(!map.contains(0xFF001EE0));
	CHECK(map.contains(0xFF001A21) && map.contains(0x0001A4D7));  // the live ones stay
}

TEST("through save: the history finds the newest reference kept with an id or at an address, and forgets past its size")
{
	ThroughSave::History history;
	int                  first = 0, second = 0, other = 0;
	CHECK(!history.Find(0xFF000010, &first).has_value());
	history.Note(0xFF000010, &first, 1);
	history.Note(0xFF000011, &second, 1);
	history.Note(0xFF000010, &second, 2);  // the id again, at another address, a save later

	const auto byId = history.Find(0xFF000010, nullptr);
	CHECK(byId.has_value() && byId->save == 2 && byId->ref == &second);
	const auto byAddress = history.Find(0, &first);
	CHECK(byAddress.has_value() && byAddress->id == 0xFF000010 && byAddress->save == 1);
	CHECK(!history.Find(0xFF000099, &other).has_value());
	CHECK(!history.Find(0, nullptr).has_value());

	// Past SIZE more, the first ones are forgotten; the newest is still found.
	for (std::uint32_t i = 0; i < ThroughSave::History::SIZE; ++i) {
		history.Note(0xFF100000 + i, &other, 3);
	}
	CHECK(!history.Find(0xFF000010, &first).has_value());
	const auto newest = history.Find(0xFF100000 + ThroughSave::History::SIZE - 1, nullptr);
	CHECK(newest.has_value() && newest->save == 3);
}

namespace
{
	// A reference held through a save: says when its last holder lets go of it.
	struct Probe
	{
		explicit Probe(int* a_freed) :
			freed(a_freed) {}
		Probe(const Probe&) = delete;
		Probe& operator=(const Probe&) = delete;
		~Probe() { ++*freed; }

		int* freed;
	};
}

TEST("through save: holds handed over by a save's thread are let go of once, by the load or the frame that comes first")
{
	int        freed = 0;
	const auto held = [&] {
		std::vector<std::shared_ptr<Probe>> list;
		list.push_back(std::make_shared<Probe>(&freed));
		list.push_back(std::make_shared<Probe>(&freed));
		return list;
	};

	ThroughSave::Handover<std::shared_ptr<Probe>> handed;
	CHECK(handed.Empty());

	// A save's own thread hands two holds over, then a second save in the same loading screen two more: none freed.
	handed.Add(held());
	handed.Add(held());
	CHECK(freed == 0);
	CHECK(!handed.Empty());

	// A load begins before any frame: its work takes them all and lets go of them before the load, on its thread.
	{
		const auto atLoad = handed.TakeAll();
		CHECK(atLoad.size() == 4);
		CHECK(freed == 0);
	}
	CHECK(freed == 4);
	CHECK(handed.Empty());

	// The main thread's next frame drains the same list: nothing is left, nothing let go of twice.
	{
		const auto atFrame = handed.TakeAll();
		CHECK(atFrame.empty());
	}
	CHECK(freed == 4);
}

TEST("through save: holds still handed over when the list goes (a quit, no frame ever) are never let go of by its destructor")
{
	int  freed = 0;
	auto kept = std::make_shared<Probe>(&freed);
	{
		ThroughSave::Handover<std::shared_ptr<Probe>> handed;
		std::vector<std::shared_ptr<Probe>>           list;
		list.push_back(kept);
		list.push_back(std::make_shared<Probe>(&freed));
		handed.Add(std::move(list));
		CHECK(list.empty());
	}
	// Leaked on purpose: the one only the list held is never freed, and the other is still held there as well.
	CHECK(freed == 0);
	CHECK(kept.use_count() == 2);
}

TEST("through save: a pin is taken only from a count above 0, and never touches the engine's bits above the count")
{
	static_assert(!ThroughSave::OneMore(0).has_value());                                // being destroyed: never raised again
	static_assert(ThroughSave::OneMore(1) == 2u);
	static_assert(ThroughSave::OneMore(0x400 | 3) == (0x400u | 4));                      // the handle's bit kept as it is
	static_assert(!ThroughSave::OneMore(0x400).has_value());                             // the bit set, the count 0
	static_assert(!ThroughSave::OneMore(ThroughSave::REF_COUNT_MASK).has_value());       // full: one more would spill
	static_assert(!ThroughSave::OneMore(0x400 | ThroughSave::REF_COUNT_MASK).has_value());

	std::uint32_t word = 0x400 | 1;
	CHECK(ThroughSave::TryPin(word));
	CHECK(word == (0x400u | 2));
	std::uint32_t dying = 0x400;
	CHECK(!ThroughSave::TryPin(dying));
	CHECK(dying == 0x400u);
	std::uint32_t full = ThroughSave::REF_COUNT_MASK;
	CHECK(!ThroughSave::TryPin(full));
	CHECK(full == ThroughSave::REF_COUNT_MASK);
}

TEST("through save: a pin near the top of the count leaves room for its pointer's reference, the engine's bits never touched")
{
	// SaveGuard's PinLocked takes the pin (TryPin), then the strong pointer that keeps it (IncRefCount, unchecked), then
	// lets the pin's own go: for a moment the count is two above where it was. One below the most the 10 bits hold, that
	// second one would carry into the handle's bit.
	static_assert(!ThroughSave::OneMore(ThroughSave::REF_COUNT_MASK - 1).has_value());
	static_assert(!ThroughSave::OneMore(0x400 | (ThroughSave::REF_COUNT_MASK - 1)).has_value());
	static_assert(ThroughSave::OneMore(ThroughSave::REF_COUNT_MASK - 2) == ThroughSave::REF_COUNT_MASK - 1);

	for (std::uint32_t count = 1; count <= ThroughSave::REF_COUNT_MASK; ++count) {
		std::uint32_t word = 0x400 | 0x800 | count;  // the engine's bits above the count, set
		std::atomic_ref<std::uint32_t> counter{ word };
		if (!ThroughSave::TryPin(word)) {
			CHECK(count + ThroughSave::PIN_ROOM > ThroughSave::REF_COUNT_MASK);
			CHECK(word == (0xC00u | count));
			continue;
		}
		counter.fetch_add(1);  // the pointer's own (NiPointer's IncRefCount)
		CHECK((word & ~ThroughSave::REF_COUNT_MASK) == 0xC00u);
		CHECK((word & ThroughSave::REF_COUNT_MASK) == count + 2);
		counter.fetch_sub(1);  // the pin's, let go of
		CHECK(word == (0xC00u | (count + 1)));
	}
}

TEST("through save: pins raced by the last let-go either hold the reference or find it gone, never bring it back")
{
	// One holder lets go (1 -> 0: the destructor's turn) while another thread pins: the pin wins (2, then 1 after the
	// let-go) or finds 0 and takes nothing. Never a pin on a count that reached 0.
	for (int round = 0; round < 500; ++round) {
		std::uint32_t word = 1;
		bool          pinned = false;
		std::thread   pinner([&] { pinned = ThroughSave::TryPin(word); });
		std::thread   holder([&] { std::atomic_ref<std::uint32_t>{ word }.fetch_sub(1); });
		pinner.join();
		holder.join();
		if (pinned) {
			CHECK(word == 1u);  // the pin's reference is all that is left: the reference was never at 0 under it
		} else {
			CHECK(word == 0u);
		}
	}
}

namespace
{
	using TestPins = ThroughSave::Pins<std::shared_ptr<Probe>>;
}

TEST("through save: a save's work holds what it reads until it ends, each reference once, on its own thread only")
{
	int  freed = 0;
	auto a = std::make_shared<Probe>(&freed);
	auto b = std::make_shared<Probe>(&freed);
	CHECK(TestPins::Current() == nullptr);
	std::vector<std::shared_ptr<Probe>> read;
	{
		TestPins work;
		CHECK(work.Active());
		CHECK(TestPins::Current() == &work);
		work.Add(a.get(), std::shared_ptr<Probe>(a));
		work.Add(a.get(), std::shared_ptr<Probe>(a));  // read again: held once
		work.Add(b.get(), std::shared_ptr<Probe>(b));
		CHECK(work.Size() == 2);
		CHECK(work.Holds(a.get()));
		CHECK(!work.Holds(nullptr));
		CHECK(a.use_count() == 2);

		// Another thread (the main thread, beside a save's own) has no list open: its reads hold nothing.
		const TestPins* seen = &work;
		std::thread     other([&] { seen = TestPins::Current(); });
		other.join();
		CHECK(seen == nullptr);

		// A scope opened inside the work's is inert: the work's list keeps everything.
		{
			TestPins inner;
			CHECK(!inner.Active());
			CHECK(TestPins::Current() == &work);
			CHECK(inner.Close().empty());
		}
		CHECK(TestPins::Current() == &work);

		// The end of the work: the list closed first (nothing read from here on is held by it), then its holds go to the owner.
		read = work.Close();
		CHECK(TestPins::Current() == nullptr);
		CHECK(!work.Active());
		CHECK(!work.Holds(a.get()));
		CHECK(work.Close().empty());
	}
	CHECK(read.size() == 2);
	a.reset();
	b.reset();
	CHECK(freed == 0);  // held by what the work handed on
	read.clear();
	CHECK(freed == 2);
}

TEST("through save: a work's list that is never closed lets go of its holds as it goes, and opens no list after it")
{
	int freed = 0;
	{
		TestPins work;
		work.Add(&work, std::make_shared<Probe>(&freed));
	}
	CHECK(freed == 1);
	CHECK(TestPins::Current() == nullptr);
	TestPins next;
	CHECK(next.Active());
}

// A save's work may run on the save's own thread beside a main thread that unloads cells, and every look-up by id on its
// path must hold what it finds (SaveGuard::LookUp) or the reference can be freed between the look and the read. The save
// path runs through most of the plugin (the session's steps reach drops, spawns, frame loans, moved objects, the
// workshop's pending pieces...), so no reference is looked up by id any other way: outside a save's work LookUp is the
// same look-up, so nothing else changes. The one plain look is LookUp's own. The guard is on the source, as the game can't
// run in a test.
TEST("through save: the plugin looks references up by id only through SaveGuard::LookUp")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);  // run the tests from the repository or its build folder
	for (const auto& [file, code] : SourceTree::PluginCode(*root)) {
		int plain = 0;
		for (const std::string_view type : { "RE::TESObjectREFR>", "RE::Actor>" }) {
			const auto name = std::string("GetFormByID<") + std::string(type);
			for (auto at = code.find(name); at != std::string::npos; at = code.find(name, at + 1)) {
				++plain;
			}
		}
		const int expected = file == "src/game/SaveGuard.cpp" ? 1 : 0;
		if (plain != expected) {
			Test::Fail(__FILE__, __LINE__, std::format("{} looks a reference up by id {} time(s) without SaveGuard::LookUp, not {}: a save's work off the main thread would read it unheld", file, plain, expected));
		}
	}
}

// CommonLibF4 declares bhkPickData::GetNiAVObject without the hit it is asked about, so a call reads it from whatever the
// register held: both games of the rig crashed on it (2026-12-24). SafeSpots' ObjectHit passes the hit.
TEST("engine calls: nothing asks a pick for its object the library's way, which leaves the hit out")
{
	const auto root = SourceTree::Root();
	REQUIRE(root);  // run the tests from the repository or its build folder
	for (const auto& [file, code] : SourceTree::PluginCode(*root)) {
		if (code.find(".GetNiAVObject(") != std::string::npos || code.find("->GetNiAVObject(") != std::string::npos) {
			Test::Fail(__FILE__, __LINE__, std::format("{} calls bhkPickData::GetNiAVObject without its hit", file));
		}
	}
}
