#pragma once

#include "game/BaseScriptRules.h"
#include "game/ScriptNames.h"

#include <string_view>

// What a copy of another game's workshop piece runs of its own scripts before it is deleted. A copy that started its
// scripts (BaseScriptRules: any script beside the settlement's bookkeeping one) runs the bookkeeping script's OnInit too,
// and that places references of its own: furniture markers (WorkshopObjectScript.CreateFurnitureMarkers, at once when
// the data sets bPlaceMarkerOnCreation, else when a settler is assigned) and a damage helper (HandleCreation, when the
// data sets DamageHelper). The script keeps them in its variables and nothing else deletes them. The game deletes them
// when the player scraps the piece: the scrap's event reaches the workbench's WorkshopScript.OnWorkshopObjectDestroyed,
// whose WorkshopParentScript.RemoveObjectPUBLIC -> RemoveObjectFromWorkshop calls the piece's HandleDeletion. Our copies
// go without a scrap (the host scrapped or stored the piece, the session ended, a save's copy after a load), so their
// markers stayed in our save, a few more every session: an Automatron resource scanner's eyebot pod, a Pick-Me-Up
// station's three markers, a Vault-Tec phoropter's clipboard marker.
//
// So a copy whose bound scripts hold the bookkeeping script (or one extending it) gets that script's HandleDeletion
// called first, then is deleted. Only HandleDeletion: the rest of the scrap's path is the settlement's books in our game
// (RemoveObjectFromWorkshop's UnassignObject and workshopID, the WorkshopObjectDestroyed custom event that DLC and mod
// quests listen to), where another game's piece was never counted; and the piece's own OnWorkshopObjectDestroyed is not
// sent either: some answer it with changes to our world (a fast-travel marker moved, a linked reference enabled, items
// put into the workbench, a story event), which are the builder's game's to make. HandleDeletion is defined by
// WorkshopObjectScript alone in the game's and its DLC's scripts: it deletes the script's own markers and helper and
// nothing more. Kept free of the game so the rule can be tested.
namespace CopyCleanupRules
{
	// The script whose cleanup runs, and the cleanup.
	inline constexpr std::string_view SCRIPT = BaseScriptRules::BOOKKEEPING;
	inline constexpr std::string_view FUNCTION = "HandleDeletion";

	// Whether a copy of a piece whose base carries the scripts a_names is looked at for the cleanup before it is deleted:
	// one of them is the bookkeeping script or extends it (a_extends(name): whether the VM's linked type of name has the
	// bookkeeping script among its parents, a DLC04 Pick-Me-Up's WorkshopRaiderPickMeUpScript, a turret's
	// workshopObjectActorScript). Its bound script decides then (Bound): a copy made with its scripts not started
	// (BaseScriptRules::OnlyBookkeeping) has none bound, and one made with them started before that rule, found again in
	// an older save, has.
	template <class Names, class Extends>
	[[nodiscard]] constexpr bool Looked(const Names& a_names, Extends&& a_extends)
	{
		for (const auto& name : a_names) {
			if (ScriptNames::Same(name, SCRIPT) || a_extends(name)) {
				return true;
			}
		}
		return false;
	}

	// Whether a bound script object whose type and its parents are named a_chain (its own type's name first) is the one
	// the cleanup is called on: the bookkeeping script, or a script extending it (the call runs its HandleDeletion).
	template <class Chain>
	[[nodiscard]] constexpr bool Bound(const Chain& a_chain)
	{
		for (const auto& name : a_chain) {
			if (ScriptNames::Same(name, SCRIPT)) {
				return true;
			}
		}
		return false;
	}

	// What became of a copy's cleanup.
	enum class Outcome
	{
		kNone,      // its base carries no bookkeeping script: nothing of it to clean up
		kNotBound,  // it carries one, but none is bound to the copy: made with its scripts not started (nothing placed)
		kQueued,    // HandleDeletion queued in the VM before the copy was deleted
		kFailed,    // bound, but the VM would not queue the call
	};

	// A copy going: its cleanup first (queued in the VM), then the deletion, whatever became of the cleanup. a_engine:
	//   bool Looked(Ref&)  whether the copy's base carries the bookkeeping script (CopyCleanupRules::Looked)
	//   int  Call(Ref&)    queue HandleDeletion on its bound bookkeeping script: 1 queued, 0 none bound, -1 not queued
	// a_delete(): the deletion. The deletion does not wait for the call to run: HandleDeletion reads only its own script's
	// variables (the markers' and the helper's references) and deletes those references, none of which is the copy; the
	// queued call holds the script object, and the copy's deletion only takes the object's handle away (CopyCleanup.cpp).
	template <class Engine, class Ref, class Delete>
	Outcome Remove(Engine& a_engine, Ref& a_ref, Delete&& a_delete)
	{
		auto outcome = Outcome::kNone;
		if (a_engine.Looked(a_ref)) {
			const int called = a_engine.Call(a_ref);
			outcome = called > 0 ? Outcome::kQueued : (called == 0 ? Outcome::kNotBound : Outcome::kFailed);
		}
		a_delete();
		return outcome;
	}
}
