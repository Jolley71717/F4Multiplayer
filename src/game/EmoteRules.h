#pragma once

#include "Protocol.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

// The emotes that play files of the game's own (Emotes.cpp): which files, how long each lasts, and what plays when. Free of
// the game, so it is tested.
//
// A gesture is one file, played once. A pose held has a way in, a file that goes round and a way out, each asked for a moment
// before the one before it ends, so that nobody stands up in between. The lengths are the files' own (hkaAnimation's duration).
namespace EmoteRules
{
	enum class Emote : std::uint8_t
	{
		kSalute,
		kNod,
		kShake,
		kBoo,
		kWinner,
		kSit,
		kPushUps,
		kPray,
		kHandsUp,
		kCower,
	};
	inline constexpr std::size_t COUNT = 10;
	inline constexpr std::array<Emote, COUNT> ALL{ Emote::kSalute, Emote::kNod, Emote::kShake, Emote::kBoo, Emote::kWinner, Emote::kSit, Emote::kPushUps, Emote::kPray, Emote::kHandsUp, Emote::kCower };

	struct Files
	{
		const char* text = nullptr;  // the name in the list (Text)
		const char* first = nullptr;  // a gesture's one file, or a pose's way in; under Actors\Character\Animations
		float       firstFor = 0.0f;  // seconds
		const char* female = nullptr; // the same for a woman, where the game has one of its own
		float       femaleFor = 0.0f;
		const char* held = nullptr;   // goes round until it ends; none: a gesture
		const char* out = nullptr;
		float       outFor = 0.0f;
	};

	[[nodiscard]] constexpr Files FilesOf(Emote a_emote)
	{
		switch (a_emote) {
		case Emote::kSalute:
			return { "emote.salute", R"(MT\Neutral\Military\PoseA_Salute1.hkx)", 4.13f };
		case Emote::kNod:
			return { "emote.nod", R"(MT\Neutral\PoseA_Agree1.hkx)", 2.87f, R"(MT\Neutral\Female\PoseA_Agree1.hkx)", 2.87f };
		case Emote::kShake:
			return { "emote.shake", R"(MT\Neutral\PoseA_Disagree1.hkx)", 2.30f, R"(MT\Neutral\Female\PoseA_Disagree1.hkx)", 2.30f };
		case Emote::kBoo:
			return { "emote.boo", R"(Quest\Cheering\Stand\Booing1.hkx)", 5.97f, R"(Quest\Cheering\Stand\Female\Booing1.hkx)", 5.97f };
		case Emote::kWinner:
			return { "emote.winner", R"(Quest\Fighter\Winner.hkx)", 11.67f };
		case Emote::kSit:
			return { "emote.sit", R"(Furniture\SittingOnFloor\Neutral\EnterFromStand.hkx)", 4.87f, nullptr, 0.0f, R"(Furniture\SittingOnFloor\Neutral\PoseA_Idle1.hkx)", R"(Furniture\SittingOnFloor\Neutral\ExitToStand.hkx)", 4.87f };
		case Emote::kPushUps:
			return { "emote.push_ups", R"(Furniture\PushUps\EnterFromStand.hkx)", 3.33f, nullptr, 0.0f, R"(Furniture\PushUps\PoseA_Idle1.hkx)", R"(Furniture\PushUps\ExitToStand.hkx)", 3.40f };
		case Emote::kPray:
			return { "emote.pray", R"(Furniture\KneelPraying\EnterFromStand.hkx)", 5.00f, nullptr, 0.0f, R"(Furniture\KneelPraying\PoseA_Idle1.hkx)", R"(Furniture\KneelPraying\ExitToStand.hkx)", 2.00f };
		case Emote::kHandsUp:
			return { "emote.hands_up", R"(MT\Neutral\To_HandsUp.hkx)", 2.80f, nullptr, 0.0f, R"(MT\Neutral\HandsUp\PoseA_Idle1.hkx)", R"(MT\Neutral\HandsUp\To_Normal.hkx)", 2.83f };
		case Emote::kCower:
			return { "emote.cower", R"(MT\Neutral\Enter_Cower1.hkx)", 0.67f, nullptr, 0.0f, R"(MT\Neutral\PoseA_Cower1.hkx)", R"(MT\Neutral\Exit_Cower1.hkx)", 0.67f };
		}
		return {};
	}
	[[nodiscard]] constexpr bool Held(Emote a_emote) { return FilesOf(a_emote).held != nullptr; }

	// How far our own third-person view goes up and back for a pose near the ground, in units: it looks from standing height
	// over the shoulder, and our player saw little or nothing of themselves. Up, not down: the camera is turned toward the
	// skeleton's CamTarget, which stays at standing height (ThirdPersonState's update, +102CD50, ID 2248456), so from lower
	// down it looked up at the sky (rig, 2026-12-25), and from higher up it looks down on them. None for the ones on their feet.
	struct View
	{
		float up = 0.0f;
		float back = 0.0f;
	};
	[[nodiscard]] constexpr View ViewOf(Emote a_emote)
	{
		switch (a_emote) {
		case Emote::kSit:
		case Emote::kPray:
		case Emote::kCower:
			return { 70.0f, 110.0f };
		case Emote::kPushUps:
			return { 90.0f, 220.0f };  // a body lying down reaches toward the camera too: from 140 its near end was cut off
		default:
			return {};
		}
	}

	// ---- what friends are told (Protocol::ShotAction) ------------------------------------------------------------------

	[[nodiscard]] constexpr std::uint8_t ActionOf(Emote a_emote) { return static_cast<std::uint8_t>(Protocol::ShotAction::kEmoteFirst + static_cast<std::uint8_t>(a_emote)); }
	[[nodiscard]] constexpr std::optional<Emote> EmoteOf(std::uint8_t a_action)
	{
		using namespace Protocol::ShotAction;
		return a_action >= kEmoteFirst && a_action <= kEmoteLast ? std::optional{ static_cast<Emote>(a_action - kEmoteFirst) } : std::nullopt;
	}
	static_assert(ActionOf(Emote::kCower) == Protocol::ShotAction::kEmoteLast);

	inline constexpr float TELL_AGAIN = 1.0f;  // seconds; a pose held is said again, as a ShotAction may get lost
	inline constexpr float LAPSE = 3.5f;       // a figure ends one it heard no more of
	inline constexpr float LATE = 0.5f;        // a word sent before the end that comes in after it

	// ---- what plays when -----------------------------------------------------------------------------------------------

	inline constexpr float AHEAD = 0.25f;  // the next file is asked for so long before the last one ends: it is loaded first

	struct File
	{
		const char* path = nullptr;
		bool        loop = false;
	};

	class Act
	{
	public:
		Act() = default;
		Act(Emote a_emote, bool a_female, float a_now) :
			emote(a_emote), since(a_now)
		{
			const auto files = FilesOf(a_emote);
			const bool own = a_female && files.female;
			first = own ? files.female : files.first;
			firstFor = own ? files.femaleFor : files.firstFor;
		}

		// The file to begin now, if any.
		[[nodiscard]] std::optional<File> Step(float a_now)
		{
			const float seconds = a_now - since;
			switch (phase) {
			case Phase::kNew:
				phase = Phase::kFirst;
				since = a_now;
				return File{ first, false };
			case Phase::kFirst:
				if (const auto held = FilesOf(emote).held) {
					if (seconds >= (std::max)(firstFor - AHEAD, 0.0f)) {
						phase = Phase::kHeld;
						since = a_now;
						return File{ held, true };
					}
				} else if (seconds >= firstFor) {
					phase = Phase::kDone;
				}
				return std::nullopt;
			case Phase::kLeaves:
				phase = Phase::kOut;
				since = a_now;
				return File{ FilesOf(emote).out, false };
			case Phase::kOut:
				if (seconds >= FilesOf(emote).outFor) {
					phase = Phase::kDone;
				}
				return std::nullopt;
			default:
				return std::nullopt;
			}
		}

		// Ends a pose by its way out. False: there is none (a gesture, or one that hasn't begun), and it is to be stopped.
		bool Leave(float a_now)
		{
			if (phase == Phase::kLeaves || phase == Phase::kOut) {
				return true;
			}
			if ((phase != Phase::kFirst && phase != Phase::kHeld) || !Held(emote)) {
				return false;
			}
			phase = Phase::kLeaves;
			since = a_now;
			return true;
		}

		[[nodiscard]] Emote What() const { return emote; }
		[[nodiscard]] bool  Done() const { return phase == Phase::kDone; }
		[[nodiscard]] bool  Leaving() const { return phase == Phase::kLeaves || phase == Phase::kOut; }

	private:
		enum class Phase : std::uint8_t
		{
			kNew,
			kFirst,
			kHeld,
			kLeaves,  // the way out is to be asked for
			kOut,
			kDone,
		};

		Emote       emote = Emote::kSalute;
		Phase       phase = Phase::kNew;
		float       since = 0.0f;  // seconds: when its phase began
		const char* first = nullptr;
		float       firstFor = 0.0f;
	};
}
