#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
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
// No game frame runs between the save's message (kPreSaveGame) and its end (kPostSaveGame): the bit is off again before
// the engine, or anything of ours, could delete or look up the reference with it.
namespace ThroughSave
{
	// TESForm::formFlags bit 14 (see above).
	inline constexpr std::uint32_t TEMPORARY = 0x4000;

	// At most this many references are kept through one save; past it, one goes as before (a save never waits on it).
	inline constexpr std::size_t MAX_KEPT = 4096;

	// A friend's stand-in as a save comes.
	struct StandIn
	{
		bool there = false;      // its reference resolves and is not deleted
		bool disabled = false;   // switched off (broken, or on its way out): it goes as before
		bool anchored = false;   // in a cell, with a cell or worldspace the engine saves it under (SaveGuard::Anchored)
		bool seated = false;     // in furniture: the furniture is the game's, saved, and may name who sits in it
		bool talking = false;    // in the player's conversation (Dialogue::Holds): the conversation is the game's
		bool framesStay = true;  // every frame copy of its friend may stay too (nobody of ours in it, nobody sent out of it)
	};

	// Whether it stays in the world through the save (true), or is taken out as before a load (false).
	[[nodiscard]] constexpr bool Stays(const StandIn& a_standIn)
	{
		return a_standIn.there && !a_standIn.disabled && a_standIn.anchored && !a_standIn.seated && !a_standIn.talking && a_standIn.framesStay;
	}

	// A copy of ours (a frame copy, a light, a friend's item lying here or on a rack, a living copy of a friend's NPC).
	struct Copy
	{
		bool there = false;     // its reference resolves and is not deleted
		bool disabled = false;  // switched off: on its way out, or not drawn anyway
		bool anchored = false;  // in a cell (SaveGuard::Anchored)
	};

	[[nodiscard]] constexpr bool Stays(const Copy& a_copy)
	{
		return a_copy.there && !a_copy.disabled && a_copy.anchored;
	}

	// The flags without the temporary bit, as they go back after the save.
	[[nodiscard]] constexpr std::uint32_t Without(std::uint32_t a_flags)
	{
		return a_flags & ~TEMPORARY;
	}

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
