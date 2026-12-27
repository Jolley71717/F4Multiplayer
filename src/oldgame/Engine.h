#pragma once

#include "Runtime.h"

// The engine code and data the old-game core touches (OldGame.cpp), all of it. Each was read in both games' code, the old
// one (1.10.163) beside the current one (1.11.240), and does the same with the same layout. The offsets are the old
// game's. An address that was not read so has no place here.
//
// Named by CommonLibF4 with an old-gen number too, and called through it. They are listed so the start can check that the
// installed Address Library has every one before anything runs (the library's own lookup ends the game without one).
namespace OldGame::Engine
{
	inline constexpr REL::ID MAIN{ 756304, 2698043, 2698043 };              // Main's singleton (+5AA4278): the window at +30, the quit flag at +24, as Main::Run (+D36D50, ID 1125396) reads them
	inline constexpr REL::ID PLAYER{ 412034, 2690919, 4798212 };            // PlayerCharacter's singleton (+59D6FD0)
	inline constexpr REL::ID DATA_HANDLER{ 711558, 2688883, 4796135 };      // TESDataHandler's (+58CF080): the plugins at +FC0 and +FD8, as CheckModsLoaded (+117D00, ID 1432894) reads them
	inline constexpr REL::ID CREATE_REFERENCE{ 500304, 2192301, 2192301 };  // TESDataHandler::CreateReferenceAtLocation (+1140B0)
	inline constexpr REL::ID SMART_POINTER{ 967277, 2188681, 2188681 };     // a handle's reference (+AC90)
	inline constexpr REL::ID SHOW_HUD_MESSAGE{ 1163005, 2222440, 2222440 };  // SendHUDMessage::ShowHUDMessage (+AE1E90)
	inline constexpr REL::ID DISPLAY_NAME{ 1212056, 2201126, 2201126 };     // TESObjectREFR::GetDisplayFullName (+40B760)
	inline constexpr REL::ID DO_NOTHING{ 89993, 2229807, 2229807 };         // Actor::InitiateDoNothingPackage (+D7FFA0)
	inline constexpr REL::ID SET_HEADING{ 353571, 2229625, 2229625 };       // Actor::SetHeading (+D720C0)
	inline constexpr REL::ID GRAPH_FLOAT{ 27400, 2214545, 2214545 };        // IAnimationGraphManagerHolder::SetGraphVariableFloat (+81D410)
	inline constexpr REL::ID GRAPH_INT{ 732926, 2214544, 2214544 };         // IAnimationGraphManagerHolder::SetGraphVariableInt (+81D3F0)
	inline constexpr REL::ID STRING_ENTRY{ 507142, 2268729, 2268729 };      // BSStringPool::GetEntry (+1B43DB0), for BSFixedString
	inline constexpr REL::ID STRING_RELEASE{ 1204430, 2268720, 2268720 };   // BSStringPool::Entry::Release (+1B42FD0)

	// Called through Runtime::Relocation below.
	inline constexpr REL::ID FORM_BY_ID{ 796114, 2193092, 2193092 };      // TESForm::GetFormByNumericID (+152C90), which takes the forms' lock itself
	inline constexpr REL::ID SAVE_LOAD_GAME{ 177947, 2697789, 2697789 };  // BGSSaveLoadGame's singleton (+5A73360)
	inline constexpr REL::ID CLEAR_CHANGES{ 1364817, 2227903, 2227903 };  // (BGSSaveLoadGame*, form id) (+CDD160): a form's record of changes dropped from both lists (+350, +358)
	// The kill the console's kill calls (+D78330): (actor, killer or none, damage, with its events, the ragdoll at once). It
	// queues the engine's own kill, and does nothing for one queued or killed already. The console's own goes on to blow up the
	// torso, which is not done here. And Actor::CalculateEssentialProtected (+D71E60): bits 18 and 19 of +43C worked out
	// again. For oldgame/Enemies.cpp only, whose part asks for both.
	inline constexpr REL::ID KILL{ 1523716, 2229715, 2229715 };
	inline constexpr REL::ID CALCULATE_PROTECTED{ 1085880, 2229621, 2229621 };
	inline constexpr REL::ID MESSAGE_LOOP{ 847266, 2228915, 2228915 };    // Main::Run_WindowsMessageLoop (+D38B40), which Main::Run calls between frames

	// Virtual functions, by slot, the same in both games' Actor vtable (ID 1455516, +2D3F3B8 in the old one):
	//   0D AddChange (+152950), 28 SetDelete (+D964B0), 8C Get3D (+405E50), B0 Disable (+D73D80), CA SetPosition (+D77690);
	//   IAnimationGraphManagerHolder (ID 453840) 01 NotifyAnimationGraphImpl (+81DFC0);
	//   IMovementState (ID 519904) 15 DoGetCharacterState (+DC3850).
	// Fields, the same in both: TESForm flags +10 and id +14; TESObjectREFR angle +C0, location +D0, parent cell +B8;
	// TESObjectCELL flags +40 and worldspace +C8; Actor process +300, flags +43C; ActorState move mode and the
	// force-sneak bit (30) +08 (Actor +130), stance and weapon +0C (Actor +134); AIProcess middle high data +08; its desired
	// speed +428 (+E73970, ID 867517) and rotation z +C0.

	// AddChange returns before it records anything for a form with this flag (+CDCE40, ID 1579256, tests bit 14), so a form
	// that has it while a save is written gets no record (ThroughSave.h has the current game's evidence).
	inline constexpr std::uint32_t TEMPORARY = 0x4000;

	inline bool Known()
	{
		static const Runtime::Feature feature{ "The old game's core",
			{ MAIN, PLAYER, DATA_HANDLER, CREATE_REFERENCE, SMART_POINTER, SHOW_HUD_MESSAGE, DISPLAY_NAME, DO_NOTHING, SET_HEADING, GRAPH_FLOAT, GRAPH_INT, STRING_ENTRY, STRING_RELEASE,
				FORM_BY_ID, SAVE_LOAD_GAME, CLEAR_CHANGES, MESSAGE_LOOP } };
		return feature.On();
	}

	inline RE::TESForm* FormById(std::uint32_t a_id)
	{
		static Runtime::Relocation<RE::TESForm* (*)(std::uint32_t)> func{ FORM_BY_ID };
		return func(a_id);
	}

	inline void ClearChanges(std::uint32_t a_id)
	{
		static Runtime::Relocation<void**>                         game{ SAVE_LOAD_GAME };
		static Runtime::Relocation<void (*)(void*, std::uint32_t)> func{ CLEAR_CHANGES };
		if (*game) {
			func(*game, a_id);
		}
	}
}
