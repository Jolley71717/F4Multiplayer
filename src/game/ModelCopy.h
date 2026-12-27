#pragma once

#include "game/StandInBadge.h"

// A model file's node from the engine's model database, and a private copy of it with no collision, for what we hang in the
// loaded 3D ourselves: the badge over a friend's head (MenuBadges) and the piece a friend is placing (PlacingPreview).
//
// The database's node is the one the engine clones whenever it shows the model: nothing of it is ever changed. What may be
// hung, and which collision may come off a copy, is StandInBadge's to say (ModelStateFor, MayTakeOff, CopyStateFor).
// Main thread only.
namespace ModelCopy
{
	// Every node of a model, StandInBadge::MAX_NODES at most, a_each called on those with a collision object (it may
	// take it off: the node is counted first). Past the cap the scan says so, rather than that it has collision.
	template <class Each>
	StandInBadge::Scan Walk(RE::NiAVObject* a_object, Each&& a_each)
	{
		StandInBadge::Scan           scan;
		std::vector<RE::NiAVObject*> open{ a_object };
		while (!open.empty()) {
			if (scan.nodes >= StandInBadge::MAX_NODES) {
				scan.capped = true;
				break;
			}
			const auto object = open.back();
			open.pop_back();
			if (!object) {
				continue;
			}
			++scan.nodes;
			if (object->collisionObject) {
				++scan.collisions;
				a_each(object);
			}
			if (const auto node = object->IsNode()) {
				for (const auto& child : node->children) {
					open.push_back(child.get());
				}
			}
		}
		return scan;
	}

	[[nodiscard]] StandInBadge::Scan Walk(RE::NiAVObject* a_object);

	// The database's node for a model path, loaded from the archives if it is not in memory yet (on this thread). None: it
	// did not load, and a_error is the database's error code.
	[[nodiscard]] RE::NiPointer<RE::NiNode> Load(const char* a_path, int& a_error);

	struct Made
	{
		RE::NiPointer<RE::NiNode> copy;       // only when it may hang (state kCopy)
		StandInBadge::ModelState  state = StandInBadge::ModelState::kCopyFailed;
		bool                      made = false;  // the engine made one, whether or not it may hang
		std::size_t               taken = 0;     // collision objects taken off it
		std::size_t               kept = 0;      // left on it: not the copy's alone
		StandInBadge::Scan        after;         // the copy, walked after
	};

	// A copy of the database's node with its collision left on it (SolidModel's test alone). None: the engine made none.
	[[nodiscard]] RE::NiPointer<RE::NiNode> Whole(RE::NiNode* a_source);

	// A copy of the database's node, its collision taken off.
	[[nodiscard]] Made Make(RE::NiNode* a_source);
}
