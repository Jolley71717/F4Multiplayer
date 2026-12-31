#include "game/ModelCopy.h"

namespace ModelCopy
{
	namespace
	{
		// Our own copy of the database's node, as the engine clones a node (Gamebryo's NiObject::Clone): CreateClone on the
		// source, then ProcessClone on the SOURCE, which finds each copy in the clone map and fixes up its links. (Round 3
		// of the grenade in the hand called ProcessClone on the clone, with a zero-filled cloning process, and crashed in
		// BSGeometry::ProcessClone: docs/GRENADE-IN-HAND.md.) The cloning process is set up as the engine's constructor
		// sets one: empty maps, an exact copy, '$' to append to names (unused by an exact copy), a scale of 1. Both calls
		// are virtuals on the engine's own node. Nothing of the source is written: a clone only reads it.
		RE::NiPointer<RE::NiNode> CopyOf(RE::NiNode* a_source)
		{
			RE::NiCloningProcess cloning{};
			cloning.copyType = RE::NiCloningProcess::CopyType::kCopyExact;
			cloning.appendChar = '$';
			cloning.scale = { 1.0f, 1.0f, 1.0f };
			const auto made = a_source->CreateClone(cloning);
			if (!made) {
				return {};
			}
			const RE::NiPointer<RE::NiObject> held{ made };  // ours from here: let go on any way out
			a_source->ProcessClone(cloning);
			const auto node = made->IsNode();
			return node ? RE::NiPointer<RE::NiNode>{ node } : RE::NiPointer<RE::NiNode>{};
		}

		// The collision taken off our copy (never the database's node: called on the copy alone), each object only when
		// the copy alone holds it and it is that node's own (StandInBadge::MayTakeOff).
		void TakeOffCollision(RE::NiNode* a_copy, Made& a_made)
		{
			Walk(a_copy, [&](RE::NiAVObject* a_object) {
				const auto collision = a_object->collisionObject.get();
				if (!StandInBadge::MayTakeOff(collision->refCount, collision->GetSceneGraphObject() == a_object)) {
					++a_made.kept;
					return;
				}
				// Off the node first, then let go: the node never names an object being destroyed.
				auto taken = std::exchange(a_object->collisionObject, RE::NiPointer<RE::NiCollisionObject>{});
				taken.reset();
				++a_made.taken;
			});
		}
	}

	StandInBadge::Scan Walk(RE::NiAVObject* a_object)
	{
		return Walk(a_object, [](RE::NiAVObject*) {});
	}

	RE::NiPointer<RE::NiNode> Load(const char* a_path, int& a_error)
	{
		RE::BSModelDB::DBTraits::ArgsType args{};
		args.lodFadeMult = RE::ENUM_LOD_MULT::kNone;
		args.loadLevel = 0;
		args.prepareAfterLoad = 1;
		args.performProcess = 1;
		args.loadTextures = 1;
		RE::NiPointer<RE::NiNode> loaded;
		const auto error = RE::BSModelDB::Demand(a_path, &loaded, args);
		a_error = static_cast<int>(std::to_underlying(error));
		return error == RE::BSResource::ErrorCode::kNone ? loaded : RE::NiPointer<RE::NiNode>{};
	}

	RE::NiPointer<RE::NiNode> Duplicate(RE::NiNode* a_source)
	{
		return CopyOf(a_source);
	}

	Made Make(RE::NiNode* a_source)
	{
		Made       made;
		const auto copy = CopyOf(a_source);
		if (copy) {
			made.made = true;
			TakeOffCollision(copy.get(), made);
			made.after = Walk(copy.get());
		}
		made.state = StandInBadge::CopyStateFor(made.made, made.kept, made.after);
		if (made.state == StandInBadge::ModelState::kCopy) {
			made.copy = copy;
		}
		return made;  // else let go here (it hangs nowhere), with whatever collision was left on it
	}
}
