#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_set>
#include <utility>
#include <vector>

// What of ours stays in the world through a save, kept out of it all the same (SaveGuard::KeepThroughSave). Every
// stand-in, frame copy, light and copy of a friend's item or NPC used to be taken out just before a save and placed anew
// after it, so a friend vanished at every quicksave and autosave: 1.7 to 1.9 s on the rig (soak of 2026-11-29: the save's
// own 60 ms, then the new stand-in's 3D and head). One that can stay now does. Its record of changes is dropped, as it was
// for one taken out, and until the save is written it carries the engine's temporary flag, with which the engine keeps no
// record of a form at all, so nothing the save does can give it one again. Pure bookkeeping, tested without the game.
//
// The engine (1.11.240, read from the exe with dumpbin and the Address Library):
//  - TESForm::SetTemporary (2193125, +312C00) takes the form out of the forms' map (+312680), drops its record
//    (BGSSaveLoadGame::RemoveChanges, +BECB60) and sets formFlags bit 14. It is not called here: a form out of the
//    forms' map is found by no id and no handle. Only the bit is set, and only while the save is written.
//  - BGSSaveLoadGame::AddChange (2227897, +BEC970: TESForm::AddChange, +311840, jumps there) returns at once, adding
//    nothing, for a form with the bit; so does the test before it (2227896, +BEC8D0) and the bookkeeping at +BEBB60.
//  - The write of one form's changes (2227892, +BEC2B0, which calls the form's CheckSaveGame and SaveGame, vtable +80
//    and +88) skips a form with the bit before it looks at anything else.
//  - Actor::SaveGame (2230069, +C8A380), the only writer of an actor's AI process, is called directly only by
//    PlayerCharacter::SaveGame (2233028); every other actor's goes through its record.
//  - TESForm::RemoveFromDataStructures (2193111, +312680), called by ~TESForm, leaves the forms' map alone for a form
//    with the bit (a temporary one is out of it already). So a reference freed while it has the bit stays in the map, a
//    dangling pointer: the next look through the map (SaveGuard's sweep at the next save) calls into freed memory, and
//    the save crashes (Fallout4.exe+5172F3 reading 5F0, a null vtable: GitHub #756).
//  - The engine's letting go of a created reference (2228656, +C243E0: its cell unloading, ReleaseForm, a delete) calls
//    RemoveFromDataStructures and then SetFormID(0, true) (vtable +208; TESForm::SetFormID, 2193151, +3135D0) at once,
//    whoever still holds the reference. With the bit, the first leaves the map alone and the second only writes 0 into
//    formID: the entry under the old id stays, and the id is never given back. Once the bit is off, nothing takes that
//    entry out: ~TESForm's RemoveFromDataStructures looks for id 0. Freed later, it is a dangling entry all the same
//    (GitHub #810: Puppets::Tick found its copy under its id and called IsDead into freed memory; a load's walk of the
//    forms crashed in ObsoleteSaveCallback).
// Hence each reference kept is also held (a strong reference, SaveGuard) until its bit is off: one deleted meanwhile, or
// let go of by its cell or its holder, is freed only after that. One the engine let go of meanwhile (its formID no longer
// the id it was kept under: LetGoWhileKept) has the engine's two steps done again once the bit is off, under its old id
// (SaveGuard's TakeFlagsOff), so the map loses the entry and the id is given back, as without the bit. The bit comes off
// when the save ends (kPostSaveGame), or at the next frame, save or load if no end was told; game threads may run in
// between (a fast travel's autosave: the old cells unload during its loading screen), so no one is to count on the
// window being short.
namespace ThroughSave
{
	// TESForm::formFlags bit 14 (see above).
	inline constexpr std::uint32_t TEMPORARY = 0x4000;

	// At most this many references are kept through one save; past it, one goes as before (a save never waits on it).
	inline constexpr std::size_t MAX_KEPT = 4096;

	// An actor of ours as a save comes: a friend's stand-in, or a living copy of a friend's NPC (Spawns, mirrored by NpcSync).
	// Both stay or go by the same rules (MayStay); what differs is the frame (Stays).
	enum class Holder
	{
		kStandIn,  // its friend's frame copies (the one it wears, their parked one) stay with it, or it goes with them
		kNpcCopy,  // never kept in a frame: the frame copy it wears is let go of as the game's (RemotePlayers::Discard) or by
		           // MirrorFrames, and would be saved; one in a frame goes as before, with its copies
	};

	struct Actor
	{
		bool there = false;      // its reference resolves and is not deleted
		bool disabled = false;   // switched off (broken, or on its way out): it goes as before
		bool anchored = false;   // in a cell, with a cell or worldspace the engine saves it under (SaveGuard::Anchored)
		bool ours = false;       // a created reference the session placed (IsCreated, SaveGuard::Placed): never one of the game's
		bool seated = false;     // in furniture: the furniture is the game's, saved, and may name who sits in it
		bool talking = false;    // in the player's conversation (Dialogue::Holds): the conversation is the game's
		bool inFrame = false;    // in power armor (the engine's ExtraPowerArmor, or a frame it names)
		bool framesStay = true;  // a stand-in's: every frame copy of its friend may stay too (nobody else in it, nobody sent out of it)
	};

	// What any actor of ours needs to stay: there, switched on, in a cell, ours, not seated, not talking.
	[[nodiscard]] constexpr bool MayStay(const Actor& a_actor)
	{
		return a_actor.there && !a_actor.disabled && a_actor.anchored && a_actor.ours && !a_actor.seated && !a_actor.talking;
	}

	// Whether it stays in the world through the save (true), or is taken out as before a load, with its copies (false).
	[[nodiscard]] constexpr bool Stays(Holder a_holder, const Actor& a_actor)
	{
		if (!MayStay(a_actor)) {
			return false;
		}
		return a_holder == Holder::kStandIn ? a_actor.framesStay : !a_actor.inFrame;
	}

	// A copy of ours that is no actor (a frame copy, a light, a friend's item lying here or on a rack).
	struct Copy
	{
		bool there = false;     // its reference resolves and is not deleted
		bool disabled = false;  // switched off: on its way out, or not drawn anyway
		bool anchored = false;  // in a cell (SaveGuard::Anchored)
		bool ours = false;      // a created reference the session placed (IsCreated, SaveGuard::Placed)
	};

	[[nodiscard]] constexpr bool Stays(const Copy& a_copy)
	{
		return a_copy.there && !a_copy.disabled && a_copy.anchored && a_copy.ours;
	}

	// A friend's frame copy (worn by their stand-in, their parked one, or Spawns' copy of a frame they left standing).
	struct Frame
	{
		bool there = false;         // its reference resolves and is not deleted
		bool disabled = false;      // switched off
		bool anchored = false;      // in a cell (SaveGuard::Anchored): a worn one stays in the cell it was placed in
		bool ours = false;          // a created reference the session placed (IsCreated, SaveGuard::Placed)
		bool wornByHolder = false;  // the engine's worn frame (ExtraPowerArmor's) of the stand-in kept with it: the engine
		                            // disables a frame while it is worn, and the stand-in draws it, so off is as it should be
		bool free = false;          // ours to bury (FriendFrame::Leave::kBury): nobody else in it, nobody being sent out of it
	};

	// Whether a frame copy stays through the save: as a copy (there, in a cell, ours), with nobody else in it, and switched
	// on unless it is worn by the stand-in that stays with it. A frame off for any other reason (on its way out) goes.
	[[nodiscard]] constexpr bool Stays(const Frame& a_frame)
	{
		return a_frame.there && a_frame.anchored && a_frame.ours && a_frame.free && (!a_frame.disabled || a_frame.wornByHolder);
	}

	// Whether a reference may be given the temporary flag at all (SaveGuard::KeepThroughSave, the last word): a created
	// reference the session placed, not deleted, in a cell. Never one of the game's: its record is the game's to save.
	[[nodiscard]] constexpr bool MayKeep(bool a_created, bool a_placed, bool a_deleted, bool a_anchored)
	{
		return a_created && a_placed && !a_deleted && a_anchored;
	}

	// Whether the engine let go of a reference while it was kept (see above): its formID now (a_idNow, read through our hold)
	// is no longer the id it was kept under (a_keptId), though the forms' map still has it there. The engine writes 0; any
	// other change of id is taken the same way, as the map entry under the old id is left behind either way.
	[[nodiscard]] constexpr bool LetGoWhileKept(std::uint32_t a_keptId, std::uint32_t a_idNow)
	{
		return a_keptId != 0 && a_idNow != a_keptId;
	}

	// Whether SaveGuard redoes the engine's let-go for one given back (TakeOutLetGo): let go of while kept, and the forms'
	// map still holds this very form under the kept id (a_mapHoldsIt), looked up after its flag came off and its id was read.
	// The look is needed: a let-go between the flag coming off and the id's read was the engine's usual one (out of the map,
	// its id given back), and shows id 0 the same way. RemoveFromDataStructures (+312680) skips its steps only when the map
	// holds another form under the id; with no entry there it still drops the record and gives the id back, so done again
	// it would give the id back twice (to whoever had it next), and its SetFormID would race the engine's own.
	[[nodiscard]] constexpr bool RedoLetGo(std::uint32_t a_keptId, std::uint32_t a_idNow, bool a_mapHoldsIt)
	{
		return LetGoWhileKept(a_keptId, a_idNow) && a_mapHoldsIt;
	}

	// The flags without the temporary bit, as they go back after the save.
	[[nodiscard]] constexpr std::uint32_t Without(std::uint32_t a_flags)
	{
		return a_flags & ~TEMPORARY;
	}

	// Whether a form's first word, its vtable, points into the game's image [a_begin, a_end), as every live form's does.
	// A freed one's is the allocator's (null, or a link into the heap).
	[[nodiscard]] constexpr bool GameVtable(std::uintptr_t a_vtable, std::uintptr_t a_begin, std::uintptr_t a_end)
	{
		return a_begin < a_end && a_vtable >= a_begin && a_vtable < a_end && a_vtable % alignof(void*) == 0;
	}

	// Whether SaveGuard takes an entry of the forms' map out (TakeOutBroken): under a created id (a_createdId), still the very
	// pointer the walk found there (a_sameEntry, looked up again under the map's write lock), and its first word neither a
	// vtable in the game's image (a_gameVtable) nor any address inside a loaded module (a_moduleVtable: a form of another
	// plugin's own class would have its vtable there). Such an entry is freed memory, whatever left it (GitHub #756, #810),
	// and the engine itself looks forms up by id through the map and calls into what it finds: a load's Papyrus VM, asking
	// the game where an item's scripts moved from, looked up the item's container and called AsReference on freed memory
	// (Fallout4.exe+109A8F4, GitHub #829); a load's walk of the forms did the same (#810). Left in the map, every later
	// look-up of the id reaches it. Taken out with the engine's own removal (the one TESForm::RemoveFromDataStructures
	// calls, under the same two locks), the id is found by no one; it is not given back (nothing frees that id twice).
	[[nodiscard]] constexpr bool TakeOutBroken(bool a_createdId, bool a_sameEntry, bool a_gameVtable, bool a_moduleVtable)
	{
		return a_createdId && a_sameEntry && !a_gameVtable && !a_moduleVtable;
	}

	// The holds a save's own thread hands to the main thread (SaveGuard::TakeFlagsOff off the main thread: a second save in
	// one loading screen whose work its thread took back after 2 s): a reference its cell let go of meanwhile is held by us
	// alone, and its destructor must not run beside the main thread's own work on that cell. Kept by SaveGuard, never inside
	// a piece of posted work, so whoever comes first lets go of them: the main thread's next frame (TakeLeftFlagsOff), or
	// the next load's work before the load, on whichever thread runs it (a reference held into the load's world would meet
	// RevertAllChanges, the id reset and DespawnAll). TakeAll empties the list under its lock, so none is let go of twice.
	// Never let go of by a destructor: the list's storage is never freed, so holds still waiting as the game quits (or with
	// no frame ever running, the window hook failed) stay held; nothing is let go of into the game at exit.
	template <class Ptr>
	class Handover
	{
	public:
		Handover() = default;
		Handover(const Handover&) = delete;
		Handover& operator=(const Handover&) = delete;
		~Handover() = default;  // waiting is left as it is (above)

		void Add(std::vector<Ptr>&& a_holds)
		{
			std::scoped_lock l{ lock };
			for (auto& hold : a_holds) {
				waiting->push_back(std::move(hold));
			}
			a_holds.clear();
		}

		// Everything waiting, for the caller to let go of once the lock is let go of (a destructor may come back here).
		[[nodiscard]] std::vector<Ptr> TakeAll()
		{
			std::scoped_lock l{ lock };
			return std::exchange(*waiting, {});
		}

		[[nodiscard]] bool Empty() const
		{
			std::scoped_lock l{ lock };
			return waiting->empty();
		}

	private:
		mutable std::mutex lock;
		std::vector<Ptr>*  waiting = new std::vector<Ptr>();  // never deleted (above)
	};

	// A reference's count of strong references (BSHandleRefObject::refCount): the low 10 bits; the bits above are the
	// engine's own (the handle's), never touched here.
	inline constexpr std::uint32_t REF_COUNT_MASK = 0x3FF;

	// How many the count rises by, for a moment, as a pin is taken: the pin's own, then the strong pointer's that keeps it
	// (SaveGuard's PinLocked: TryPin, the NiPointer's IncRefCount, then the pin's let go of), so two must fit in the 10 bits.
	inline constexpr std::uint32_t PIN_ROOM = 2;

	// The count word with one more strong reference, or nothing when none may be taken: at 0 the reference is being
	// destroyed (or not handed out yet), and one more would bring it back from the dead; within PIN_ROOM of the most the 10
	// bits hold, the pin and its pointer's reference would spill into the engine's bits.
	[[nodiscard]] constexpr std::optional<std::uint32_t> OneMore(std::uint32_t a_word)
	{
		const auto count = a_word & REF_COUNT_MASK;
		if (count == 0 || count > REF_COUNT_MASK - PIN_ROOM) {
			return std::nullopt;
		}
		return a_word + 1;
	}

	// A strong reference taken only from a count above 0 (SaveGuard's pin): a compare-and-swap, so a count that reaches 0
	// meanwhile (the last holder let go, the destructor on its way) is never raised again. Whoever holds the forms' map's read
	// lock while calling this knows the reference is not destroyed under it: ~TESForm takes the map's write lock first, and
	// only after its count reached 0, which this never raises from.
	[[nodiscard]] inline bool TryPin(std::uint32_t& a_word)
	{
		std::atomic_ref<std::uint32_t> word{ a_word };
		auto                           seen = word.load();
		while (const auto next = OneMore(seen)) {
			if (word.compare_exchange_weak(seen, *next)) {
				return true;
			}
		}
		return false;
	}

	// The strong references a save's own work takes as it reads references (SaveGuard::SaveWork, LookUp, HoldForWork), one
	// list per thread: the thread that runs the work, the main thread or the save's own, holds every reference it read
	// until the work ends, so the main thread, running on beside a save's thread, frees none of them under a reader. Who lets
	// go of them then is the owner's to say (SaveGuard: at once on the main thread, handed to it otherwise). One list open
	// on a thread at a time: a second scope opened inside the first is inert, and the first keeps them all. Each reference
	// is held once however often it is read (Holds, by its address: held, its memory is never another's), so a workbench
	// read for each of its pieces never runs its count up to the most its 10 bits hold.
	template <class Ptr>
	class Pins
	{
	public:
		Pins() :
			active(Open() == nullptr)
		{
			if (active) {
				Open() = this;
			}
		}
		Pins(const Pins&) = delete;
		Pins& operator=(const Pins&) = delete;
		~Pins() { static_cast<void>(Close()); }

		[[nodiscard]] bool Active() const { return active; }

		// Whether the reference at a_key is held here already.
		[[nodiscard]] bool Holds(const void* a_key) const { return a_key && keys.contains(a_key); }

		// A strong reference to the one at a_key, held until Close. One held already is not held twice (a_ptr goes).
		void Add(const void* a_key, Ptr&& a_ptr)
		{
			if (!a_key || Holds(a_key)) {
				return;
			}
			list.push_back(std::move(a_ptr));
			keys.insert(a_key);
		}

		[[nodiscard]] std::size_t Size() const { return list.size(); }

		// The list closed (nothing is added to it from here on, on this thread or any), and what it held, for the owner to
		// let go of: closed first, so a destructor run by that let-go that reads a reference again takes no pin into a list
		// being emptied.
		[[nodiscard]] std::vector<Ptr> Close()
		{
			if (!active) {
				return {};
			}
			active = false;
			Open() = nullptr;
			keys.clear();
			return std::exchange(list, {});
		}

		// The list open on the calling thread, or null.
		[[nodiscard]] static Pins* Current() { return Open(); }

	private:
		static Pins*& Open()
		{
			thread_local Pins* open = nullptr;
			return open;
		}

		std::vector<Ptr>                list;
		std::unordered_set<const void*> keys;
		bool                            active;
	};

	// The references kept through the last saves (the newest SIZE), for the log of a broken form a sweep meets: whether
	// its id, or its address, was one of them, and in which save.
	class History
	{
	public:
		static constexpr std::size_t SIZE = 1024;

		struct Noted
		{
			std::uint32_t id = 0;
			const void*   ref = nullptr;
			std::uint32_t save = 0;  // the save it was kept through, counted from 1
		};

		void Note(std::uint32_t a_id, const void* a_ref, std::uint32_t a_save)
		{
			ring[next % SIZE] = { a_id, a_ref, a_save };
			++next;
		}

		// The newest one noted with the id or at the address, if any.
		[[nodiscard]] std::optional<Noted> Find(std::uint32_t a_id, const void* a_ref) const
		{
			const auto count = std::min<std::size_t>(next, SIZE);
			for (std::size_t i = 1; i <= count; ++i) {
				const auto& noted = ring[(next - i) % SIZE];
				if ((a_id != 0 && noted.id == a_id) || (a_ref && noted.ref == a_ref)) {
					return noted;
				}
			}
			return std::nullopt;
		}

	private:
		std::array<Noted, SIZE> ring{};
		std::size_t             next = 0;
	};

	// The references given the temporary bit for one save, to take it off again once it is written. A reference is
	// compared by its address and its id, never read through.
	class Book
	{
	public:
		struct Entry
		{
			std::uint32_t id = 0;
			const void*   ref = nullptr;
		};

		// The flags to write for a reference about to be kept through the save, or nothing when it is not to be touched:
		// listed already (kept through this save: true from Has), the bit set already (not ours to take off later), no id,
		// or the book full. a_flags are its formFlags now.
		[[nodiscard]] std::optional<std::uint32_t> Keep(std::uint32_t a_id, const void* a_ref, std::uint32_t a_flags)
		{
			if (a_id == 0 || !a_ref || (a_flags & TEMPORARY) != 0 || Has(a_ref) || entries.size() >= MAX_KEPT) {
				return std::nullopt;
			}
			entries.push_back({ a_id, a_ref });
			return a_flags | TEMPORARY;
		}

		[[nodiscard]] bool Has(const void* a_ref) const
		{
			return a_ref && std::ranges::any_of(entries, [&](const Entry& a_entry) { return a_entry.ref == a_ref; });
		}

		[[nodiscard]] bool        Empty() const { return entries.empty(); }
		[[nodiscard]] std::size_t Size() const { return entries.size(); }

		// After the save: every reference listed, the book emptied. a_now(id) is the reference under the id now (or null):
		// only one still the same as it was listed is given back, for its bit to come off; one gone, or another under its
		// id, is not touched.
		template <class F>
		[[nodiscard]] std::vector<Entry> TakeBack(F&& a_now)
		{
			std::vector<Entry> out;
			for (const auto& entry : entries) {
				if (a_now(entry.id) == entry.ref) {
					out.push_back(entry);
				}
			}
			entries.clear();
			return out;
		}

	private:
		std::vector<Entry> entries;
	};
}
