#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

// Aiming a scripted press at a named reference, and checking the press would land there before it is made (the dev
// channel's `aimat` and `crosshair`, tools/rig/runplan.sh's `aim` and `press`, tools/fastlane.ps1). A rig plan used to
// aim by look angles and press blind: a friend's talk press opened the office door beside the NPC it meant, and a level
// look from 119 units put the crosshair past a switch. Now a plan names the reference, the player turns to face it, and
// a press is refused, with what the crosshair is on instead, unless the activate pick names that reference.
//
// How the game decides (Fallout4.exe 1.11.240):
// - What a press activates is the activate pick: the pick data (+30F9FF8, ID 4797738) read under its lock by its accessor
//   (+9942B0, ID 2219544), which the activate handler (+DDF390, ID 2234876, then +DE0E40, ID 2234894) reads
//   (src/game/ActivateWatch.h). That is the reference `crosshair` names.
// - Facing a reference is the engine's own heading toward it: the Z angle of the vector from one to the other
//   (NiPoint3_GetZAngleFromVector, +16B60A0, ID 2269788: atan of x over y, a half turn added when y is negative, so 0
//   along +y and a quarter turn along +x), as the GetHeadingAngle condition (+59EB70, ID 2203827) measures it. The dev
//   channel's turnto turns the player that way through the console's setangle, over a few frames.
// - A reference has no editor id at run time: TESForm's SetFormEditorID (vtable slot 0x3B, +262860, ID 2189559) keeps
//   nothing, and references, NPCs, doors, activators, furniture and containers all use it; a reference's
//   GetFormEditorID (slot 0x3A, +5133E0, ID 2201123) answers with its base's, which is empty too. The editor-id map
//   (+30EBED0, ID 4796466, read by +311C20, ID 2193093) holds only forms of the types that keep one (a quest's keeps
//   it, +66C310, ID 2207764). So a target is a form id, or "name:<text>": the nearest loaded reference whose base's name holds the text.
//
// Kept free of the game so it can be tested.
namespace AimCheck
{
	// What a plan or a dev command names as the target.
	struct Target
	{
		std::uint32_t id = 0;  // a reference's form id, or 0 with a name
		std::string   name;    // "name:<text>": the text, lower case

		bool operator==(const Target&) const = default;
	};

	// "00002F25", "0x2F25", "2F25" or "name:Nick Valentine" (case is ignored in a name). nullopt for anything else: an
	// empty name, a zero id, a word that is not hex.
	inline std::optional<Target> ParseTarget(std::string_view a_text)
	{
		constexpr std::string_view NAME = "name:";
		if (a_text.size() > NAME.size() && a_text.substr(0, NAME.size()) == NAME) {
			std::string name{ a_text.substr(NAME.size()) };
			std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (name.find_first_not_of(' ') == std::string::npos) {
				return std::nullopt;
			}
			return Target{ 0, std::move(name) };
		}
		if (a_text.starts_with("0x") || a_text.starts_with("0X")) {
			a_text.remove_prefix(2);
		}
		std::uint32_t id = 0;
		if (a_text.empty() || a_text.size() > 8) {
			return std::nullopt;
		}
		const auto [ptr, ec] = std::from_chars(a_text.data(), a_text.data() + a_text.size(), id, 16);
		if (ec != std::errc{} || ptr != a_text.data() + a_text.size() || id == 0) {
			return std::nullopt;
		}
		return Target{ id, {} };
	}

	// Whether a base's name matches a target's name: it holds the text, case ignored.
	inline bool NameMatches(std::string_view a_name, const Target& a_target)
	{
		if (a_target.name.empty()) {
			return false;
		}
		std::string lower{ a_name };
		std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return lower.find(a_target.name) != std::string::npos;
	}

	// A word for what a reference is, from its base's form type (RE::ENUM_FORM_ID's numbers), for a fault a person reads.
	inline std::string_view KindName(std::uint8_t a_formType)
	{
		switch (a_formType) {
		case 0x1B:
			return "activator";
		case 0x1C:
			return "talking activator";
		case 0x1D:
			return "armor";
		case 0x1E:
			return "book";
		case 0x1F:
			return "container";
		case 0x20:
			return "door";
		case 0x22:
			return "light";
		case 0x23:
			return "misc item";
		case 0x24:
			return "static";
		case 0x25:
			return "static collection";
		case 0x26:
			return "movable static";
		case 0x29:
			return "flora";
		case 0x2A:
			return "furniture";
		case 0x2B:
			return "weapon";
		case 0x2C:
			return "ammo";
		case 0x2D:
			return "npc";
		case 0x2F:
			return "key";
		case 0x30:
			return "aid item";
		case 0x32:
			return "holotape";
		case 0x37:
			return "terminal";
		default:
			return "object";
		}
	}

	// A reference as a fault or an answer names it.
	struct Seen
	{
		std::uint32_t id = 0;
		std::string   kind;  // KindName of its base
		std::string   name;  // its base's name, "" when it has none
	};

	// "000022CB door 'Office Door'", or without the name when it has none.
	inline std::string Describe(const Seen& a_seen)
	{
		return a_seen.name.empty() ? std::format("{:08X} {}", a_seen.id, a_seen.kind) : std::format("{:08X} {} '{}'", a_seen.id, a_seen.kind, a_seen.name);
	}

	// What the activate pick holds.
	enum class Pick
	{
		kNoData,   // no game loaded yet: the pick data isn't made
		kNothing,  // the crosshair is on nothing a press would activate
		kRef,      // on a reference (Seen)
	};

	// The crosshair's verdict against what a press means to hit. With no target, only what the crosshair is on.
	// "ok crosshair=<id> <what>" when the pick names the target; else "error: aimed at <what>, not <target>": the line a
	// plan's refusal prints, so a run's summary says at once which reference the press would have hit.
	inline std::string Verdict(Pick a_pick, const Seen& a_on, const std::optional<Seen>& a_want)
	{
		const auto on = a_pick == Pick::kNoData ? std::string{ "nothing (no game loaded)" } : a_pick == Pick::kNothing ? std::string{ "nothing" } : Describe(a_on);
		if (!a_want) {
			return a_pick == Pick::kRef ? std::format("crosshair={:08X} {}", a_on.id, on) : std::format("crosshair=none {}", on);
		}
		if (a_pick == Pick::kRef && a_on.id == a_want->id) {
			return std::format("ok crosshair={:08X} {}", a_on.id, on);
		}
		return std::format("error: aimed at {}, not {}", on, Describe(*a_want));
	}

	// The aim offsets tried one after another when the crosshair is not on the target yet (`aimat <ref> <ms> try <n>`):
	// the middle of its 3D first, then a little lower, higher, left and right, then lower still. A nearer object in front
	// of the middle (a door frame beside an NPC, a desk in front of a switch) is passed by one of them. dz is units above
	// the 3D's middle, side units to the right of the line from the eye (turnto's aim words).
	struct Offset
	{
		float dz = 0.0f;
		float side = 0.0f;

		bool operator==(const Offset&) const = default;
	};
	inline constexpr std::array<Offset, 6> TRIES{ { { 0.0f, 0.0f }, { -25.0f, 0.0f }, { 25.0f, 0.0f }, { 0.0f, -20.0f }, { 0.0f, 20.0f }, { -50.0f, 0.0f } } };

	// The n-th try's offset, the last one again past the end.
	inline Offset Try(std::size_t a_n)
	{
		return TRIES[(std::min)(a_n, TRIES.size() - 1)];
	}
}
