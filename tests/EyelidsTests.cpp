#include "Test.h"

#include "game/Eyelids.h"

#include <algorithm>
#include <cmath>
#include <limits>

// Eyes held shut by the game's own blink (src/game/Eyelids.h).

using namespace Eyelids;

namespace
{
	// The blink as the game steps it (+6D0D40, ID 2209126), by what each stage does with its timer.
	struct Face
	{
		Blink blink{ Stage::kPreBlink, 3.0f };
		float shut = 0.0f;

		void Step(float a_delta)
		{
			const bool out = blink.left <= a_delta;
			const float left = blink.left - a_delta;
			switch (blink.stage) {
			case Stage::kPreBlink:
				blink = out ? Blink{ Stage::kDown, DOWN_LASTS } : Blink{ Stage::kPreBlink, left };
				shut = 0.0f;
				break;
			case Stage::kDown:
				blink = out ? Blink{ Stage::kUp, UP_LASTS } : Blink{ Stage::kDown, left };
				shut = out ? 1.0f : 1.0f - left / DOWN_LASTS;
				break;
			case Stage::kUp:
				blink = out ? Blink{ Stage::kPreBlink, 3.0f } : Blink{ Stage::kUp, left };
				shut = out ? 0.0f : left / UP_LASTS;
				break;
			default:
				break;
			}
		}
	};
}

TEST("eyelids: written each frame they go as far shut as asked and stay so, at any frame rate")
{
	for (const float frame : { 1.0f / 30.0f, 1.0f / 60.0f, 1.0f / 144.0f }) {
		Face face;
		for (const float part : { 0.0f, 0.1f, 0.5f, 0.9f, 1.0f }) {
			for (int i = 0; i < 200; ++i) {
				face.blink = Held(part);
				face.Step(frame);
				CHECK(face.shut >= part - 0.001f && face.shut <= std::min(1.0f, part + frame / DOWN_LASTS + 0.001f));
			}
		}
		CHECK(face.shut == 1.0f);
	}
}

TEST("eyelids: let go of they open softly from where they are, and forgotten they still open by themselves")
{
	constexpr float FRAME = 1.0f / 60.0f;
	for (const float part : { 0.02f, 0.5f, 1.0f }) {
		Face face;
		face.blink = Held(part);
		face.Step(FRAME);
		face.blink = Opening(part);
		float last = face.shut;
		for (int i = 0; i < 12; ++i) {
			face.Step(FRAME);
			CHECK(face.shut <= last && last - face.shut < 0.25f);
			last = face.shut;
		}
		CHECK((face.shut == 0.0f && face.blink.stage == Stage::kPreBlink));

		Face forgotten;
		forgotten.blink = Held(part);
		for (float t = 0.0f; t < DOWN_LASTS + UP_LASTS + 3.0f * FRAME; t += FRAME) {
			forgotten.Step(FRAME);
		}
		CHECK((forgotten.shut == 0.0f && forgotten.blink.stage == Stage::kPreBlink));
	}
}

TEST("eyelids: what is no number shuts nothing, and the dead are left alone")
{
	for (const float part : { std::numeric_limits<float>::quiet_NaN(), -3.0f, 0.0f }) {
		CHECK(Held(part).left == DOWN_LASTS);
		CHECK(Opening(part).left == 0.0f);
	}
	CHECK(Held(7.0f).left == 0.0f);
	CHECK((Living(Stage::kPreBlink) && Living(Stage::kDown) && Living(Stage::kUp) && Living(Stage::kLookingDown)));
	CHECK((!Living(Stage::kDead) && !Living(Stage::kPreDead) && !Living(static_cast<Stage>(-1)) && !Living(static_cast<Stage>(6))));
}
