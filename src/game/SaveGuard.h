#pragma once

#include "game/HeldCopy.h"
#include "game/ThroughSave.h"

#include <cstdint>
#include <optional>
#include <string>

// Keeps what only the session made out of the game's saves. A friend's stand-in written into a save
// comes back from it broken (deleted, in no cell, its base form gone), and from then on every save, and
// the engine unloading it, crashes reading the cell it no longer has.
namespace SaveGuard
{
	// Drops the form's record from the game's list of changes, so the next save does not write it. Called
	// before a save, and before a load (DespawnAll runs at both). Before a load that alone would keep the form in
	// memory through it, as the load frees only what has a record: BeforeLoad gives each of ours on its way out its
	// record back. Whether there was a record and it is gone now.
	bool Exclude(RE::TESForm* a_form);

	// Whether the engine's list of changes holds a record for the id (written out to the cell's buffer or not).
	bool HasRecord(std::uint32_t a_id);

	// Whether the engine's save code finds a cell or a worldspace to save the reference under (see SaveStrays::Doomed).
	bool Anchored(RE::TESObjectREFR* a_ref);

	// Exclude, for a reference of ours as it is marked for deletion, or found on its way out with no cell: its record
	// is dropped now, not at the next save, as the engine unloading a cell writes out the records of what was in it,
	// and one with neither a cell nor a worldspace crashes it. Counted (excludedAtDelete).
	bool ExcludeOurs(RE::TESObjectREFR* a_ref);

	// A stand-in, frame copy or light was placed: one of these left in no cell is ours to keep out of saves (see
	// BeforeSave).
	void Track(RE::TESObjectREFR* a_ref);

	// The same for one of ours let go of (Release) that is ours again, by its id and base, while no reference of it
	// resolves (the engine unloaded it with its cell): back on the books, for Forget to drop its record as for any copy
	// lost (a frame our player wore on loan, FrameLoans).
	void Track(std::uint32_t a_id, std::uint32_t a_base);

	// Whether the reference is one of those Track was told of this run (a stand-in, a frame copy, a light, a copy of a
	// friend's runtime NPC or frame): the session's, not the game's own.
	[[nodiscard]] bool Placed(const RE::TESObjectREFR* a_ref);

	// A stand-in was placed: the engine is not let make it persistent (or let go of it so) from now on, so it is never kept
	// in memory past its cell and unloaded later with no cell (see SaveStrays::Unpromoted). Until its form is gone or a load.
	void KeepUnpromoted(RE::Actor* a_actor);

	// A reference of ours (Track) whose handle stopped resolving: the game took it from under us, and its form may
	// still be there. Kept out of saves, and its record dropped once a second (Frame), for as long as it is. One whose form
	// is gone (the engine unloaded it with its cell) has its record dropped at once: the engine keeps that record under the
	// cell, and loading the cell again would bring the reference back (see SaveStrays::Book::KeepForgotten, HeldCopy.h).
	void Forget(std::uint32_t a_id);

	// A created reference WorkshopSync buried (switched off, deleted, its record dropped: a friend's copy the host scrapped, a
	// wire of ours taken off), by its id and its base now. Kept out of every save for as long as its form is there (its record
	// dropped once a second, and before each save), and once its form is gone the record its cell's unload wrote for it is
	// dropped too (DropOrphan), so the cell's next load never makes it again: a deleted copy still in its cell when the cell
	// unloaded came back alive with the next load, and went into the friend's save. A list of its own (BURIED_MAX), apart
	// from the stand-ins' forgotten ones, so a settlement's worth of copies buried at a leave never pushes a stand-in off the
	// books. A load or a new game forgets them (their ids name the loaded game's forms then).
	void KeepBuried(std::uint32_t a_id, std::uint32_t a_base);

	// The id is no buried reference of WorkshopSync's any more (its book forgot it: the form under it is someone else's, or
	// gone with no record): off KeepBuried's list, its record never dropped again. A buried id the engine gave a player's own
	// workshop piece is let go of in any case (WorkshopSync::PlayersOwnPiece).
	void ReleaseBuried(std::uint32_t a_id);

	// A copy of ours (Track) held by a_handle, placed under a_ids (see HeldCopy), once its handle stops resolving: the same
	// copy back under its id with its cell is held again (a_handle set to it); otherwise it is forgotten (Forget) and a_ids
	// cleared. What was done (kNone while the handle still resolves, or nothing is held).
	HeldCopy::Lost Refresh(RE::ObjectRefHandle& a_handle, HeldCopy::Ids& a_ids);

	// The ids a copy just placed is held under (see HeldCopy).
	[[nodiscard]] HeldCopy::Ids IdsOf(const RE::TESObjectREFR* a_ref);

	// A reference of ours (Track) the player took into their inventory (a copy of a friend's dropped item): not ours any
	// more, and its id may soon name an item of the game's (SaveStrays::Book::Release).
	void Release(std::uint32_t a_id);

	// Before a save (Session::OnBeforeSaveOrLoad): a reference of ours that stays in the world through the save, drawn as it
	// is (a friend's stand-in, its frame copy and light, a friend's item lying here, a living copy of a friend's NPC), is kept
	// out of it all the same: its record is dropped (Exclude) and, until the save is written (AfterSave), it carries the
	// engine's temporary flag, with which the engine adds no record for it (ThroughSave.h has the evidence). Only for a
	// created reference the session placed (Track; any other is refused, counted notKeptNotOurs=) that is anchored (in a
	// cell, with a cell or worldspace to be saved under) and not deleted. False when it is not kept so: the caller takes it
	// out of the world, as before.
	bool KeepThroughSave(RE::TESObjectREFR* a_ref);

	// Whether the reference is one kept through the save under way (KeepThroughSave): not to be let go of for it either.
	[[nodiscard]] bool KeptThroughSave(const RE::TESObjectREFR* a_ref);

	// A save's work begins (kPreSaveGame, first): anything a save before it left with the temporary flag, its end never
	// told, has the flag taken off first.
	void SaveBegins();

	// The save is written (kPostSaveGame, on the main thread): the temporary flag comes off everything KeepThroughSave gave
	// it. Asked again, as a safety, at the next frame, the next save and the next load (nothing is left by then).
	void AfterSave();

	// The safety: the temporary flag off anything a save left with it, its end never told (counted flagsTakenOffLate=, and
	// warned). At the top of every frame, before any of our frame work, and first before a load, before anything of ours is
	// let go of or handed to it (AddChange refuses a form with the flag).
	void TakeLeftFlagsOff();

	// Once a frame.
	void Frame();

	// The scope of a save's own work (main.cpp's kPreSaveGame): every reference the work reads through LookUp or
	// HoldForWork on this thread is held (a strong reference) until the work ends. The work may run on the save's own thread
	// when the main thread does not come in 2 s, and the main thread runs on beside it, unloading cells: a reference it lets
	// go of meanwhile is freed only once we let go of it, never between a reader's look and its call. When the work ends, on
	// the main thread the references are let go of at once; on any other they are handed to the main thread (its next frame,
	// or the next load's work before the load, as the holds of TakeFlagsOff are), so no destructor of one runs beside the
	// main thread's work on its cell.
	class SaveWork
	{
	public:
		SaveWork();
		SaveWork(const SaveWork&) = delete;
		SaveWork& operator=(const SaveWork&) = delete;
		~SaveWork();

	private:
		ThroughSave::Pins<RE::NiPointer<RE::TESObjectREFR>> pins;
	};

	// The reference under the id: inside a SaveWork on this thread, held until the work ends, and taken only under the forms'
	// map's lock from a count above 0 (ThroughSave::TryPin), so it is never one being destroyed; null then for one on its way
	// out (off the main thread) or a map entry that is freed memory. Outside a SaveWork, the plain look-up
	// (TESForm::GetFormByID): the main thread's own frames free nothing under themselves. The plugin looks every reference
	// up by id through this (tests/ThroughSaveTests.cpp holds it to that): the save's steps reach most of the plugin, and a
	// look-up missed on their path would be read unheld.
	RE::TESObjectREFR* LookUp(std::uint32_t a_id);

	template <class T>
	T* LookUp(std::uint32_t a_id)
	{
		const auto ref = LookUp(a_id);
		return ref ? ref->As<T>() : nullptr;
	}

	// A strong reference got from a handle, kept until the save's work ends inside a SaveWork on this thread (so the raw
	// pointer returned stays good to read through after the handle's own goes); outside one let go of at once, as before.
	RE::TESObjectREFR* HoldForWork(RE::NiPointer<RE::TESObjectREFR> a_ref);

	// Before a save: the created references that are strays (SaveStrays::Stray) are kept out of it (SaveStrays::Judge):
	// ours with neither a cell nor a worldspace, and deleted ones in no cell that are ours or whose base no longer exists.
	// One of the game's with neither, its base still there, is only logged (its record is the game's, as without the
	// mod). Every save is searched. Returns how many were kept out.
	std::uint32_t BeforeSave();

	// Just before a load, once the stand-ins and their copies are on their way out: each of ours on its way out (a stand-in, a
	// frame copy, a light) is handed to the load, which frees only what has a record of changes (SaveStrays::Handover), and
	// noted as it is, to tell one the load kept all the same from one the loaded game made since under the same id (see
	// SaveStrays::Remains). So is each stray of ours the last load brought back.
	void BeforeLoad();

	// Just before a load, for a created reference of ours that Track was never told of (an inert shot, InertShots): handed
	// to the load as BeforeLoad hands ours over (SaveStrays::Handover): given its record back so the load frees it, or let
	// go of now with the engine's own call when it takes none (deleted, not persistent). Ending it instead would leave it in
	// memory through the load, as the load frees only what has a record. a_what names it in the log.
	void HandOver(RE::TESObjectREFR* a_ref, std::string_view a_what);

	// After a load: the strays the save brought back are logged, and the ones that are ours dropped from it.
	std::uint32_t AfterLoad();

	// A new game: what was placed before it is gone, and its ids name the new game's references (as after a load).
	void NewGame();

	// The strays there are now, one after another, with what a save and a load would do with each (changes nothing).
	std::string ListStrays();

	// The class name the engine's type information gives the object at a_object, or empty.
	std::string TypeName(const void* a_object);

	// The pointer held by the game's global at a_offset from the module, or nothing if it can't be read.
	std::optional<const void*> ReadGlobal(std::uintptr_t a_offset);

	std::string Describe();
}
