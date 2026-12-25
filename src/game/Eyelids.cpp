#include "game/Eyelids.h"

#include <cstddef>
#include <string_view>

namespace Eyelids
{
	namespace
	{
		// BSFaceGenAnimationData, as far as the blink goes (tools/engine-audit/types/F4MPTypes.h says what shows each).
		struct FaceAnimation
		{
			std::byte      pad000[0x18];
			float          weights[54];  // 018: the morphs as drawn
			std::byte      pad0F0[0x1B8];
			Stage          stage;     // 2A8
			float          left;      // 2AC
			float          lidBase;   // 2B0
			RE::BSSpinLock lock;      // 2B4
			std::byte      pad2BC[0x1F];
			bool           dead;      // 2DB
			std::byte      pad2DC[0xC];
		};
		constexpr std::size_t LEFT_LID = 18;  // the game's setting uFGBlinkLeftEyeMorphIndex
		static_assert(offsetof(FaceAnimation, weights) == 0x18);
		static_assert(offsetof(FaceAnimation, stage) == 0x2A8);
		static_assert(offsetof(FaceAnimation, left) == 0x2AC);
		static_assert(offsetof(FaceAnimation, lock) == 0x2B4);
		static_assert(offsetof(FaceAnimation, dead) == 0x2DB);
		static_assert(sizeof(FaceAnimation) == 0x2E8);

		constexpr std::ptrdiff_t FACE_OF_NODE = 0x170;  // BSFaceGenNiNode's, the one its step hands on (+6E8F00)

		FaceAnimation* FaceOf(RE::Actor* a_actor)
		{
			// The head's node as its process has it, or by its name in the body, and that may be any node (+C8D520, ID 2230077).
			const auto node = a_actor ? reinterpret_cast<RE::NiObject*>(a_actor->GetFaceNodeSkinned()) : nullptr;
			const auto type = node ? node->GetRTTI() : nullptr;
			if (!type || !type->GetName() || std::string_view{ type->GetName() } != "BSFaceGenNiNode") {
				return nullptr;
			}
			return *reinterpret_cast<FaceAnimation**>(reinterpret_cast<std::uintptr_t>(node) + FACE_OF_NODE);
		}

		bool Write(RE::Actor* a_actor, const Blink& a_blink)
		{
			const auto face = FaceOf(a_actor);
			if (!face) {
				return false;
			}
			face->lock.lock();  // the step holds it, on whichever thread it runs
			const bool living = !face->dead && Living(face->stage);
			if (living) {
				face->stage = a_blink.stage;
				face->left = a_blink.left;
			}
			face->lock.unlock();
			return living;
		}
	}

	bool Hold(RE::Actor* a_actor, float a_part) { return Write(a_actor, Held(a_part)); }
	bool Open(RE::Actor* a_actor, float a_part) { return Write(a_actor, Opening(a_part)); }

	std::optional<float> Drawn(RE::Actor* a_actor)
	{
		const auto face = FaceOf(a_actor);
		return face ? std::optional{ face->weights[LEFT_LID] } : std::nullopt;
	}
}
