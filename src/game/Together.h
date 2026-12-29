#pragma once

#include "Protocol.h"
#include "game/TogetherPose.h"
#include "game/TogetherRules.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// High fives, hugs, kisses and holding hands in the game: the key (iKeyTogether), what our own player and friends' figures do, and the
// ways out (docs/DESIGN.md; the server's side is common/TogetherBook.h, what we asked and are in TogetherRules.h, the places and
// hands TogetherPose.h). Main thread only.
//
// Our player keeps their controls all along: nothing is locked, so nothing can stay locked. What is put on them is an animation,
// an arm's turn that lasts one frame, and the view from behind; whatever ends it takes the first off again and asks the engine
// a few times more, should a file have come in late.
namespace Together
{
	// The key tapped: a yes to the friend who asks, letting go of the one we are in, or a hug asked of the friend looked at.
	void Tap();

	// The key held: the list (UiPages::OpenTogether), about the friend looked at now.
	struct Choices
	{
		std::string                               friendName;  // empty: nobody beside us is looked at
		bool                                      in = false;  // we are in one: only letting go
		bool                                      mayKiss = false;  // but the hug we are in can become a kiss
		std::optional<Protocol::TogetherKind>     askedFor;    // the friend asks us for this
	};
	Choices Look();
	void    Ask(Protocol::TogetherKind a_kind);  // the friend of the last Look
	void    Answer(bool a_yes);
	void    LetGo();

	void Hear(const Protocol::Together& a_message);
	void Frame(std::uint32_t a_localId);
	[[nodiscard]] std::vector<Protocol::Together> TakeOutgoing();

	// A friend's figure: what their game says it shows (a ShotAction of TogetherPose::PoseOf). False: another action.
	bool Show(std::uint32_t a_player, std::uint8_t a_action);
	// Where their figure is drawn while it stands with our player in a hug or a high five, instead of where their game has it.
	struct Place
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;
		float heading = 0.0f;
	};
	[[nodiscard]] std::optional<Place> PlaceOf(std::uint32_t a_player);

	void OnPlayerLeft(std::uint32_t a_player);

	// A friend boards a vertibird: what their figure plays ends now, before it is seated, so no later stop takes it out of its
	// seat's pose. Nothing new is shown on it while they ride.
	void OnFriendRides(std::uint32_t a_player);
	// A save or a load comes: out of it first, so no save holds our player in one.
	void BeforeSaveOrLoad();
	void OnGameLoaded();
	void Reset();  // the session ended

	// ---- for the emotes (Emotes.cpp) ------------------------------------------------------------------------------------

	[[nodiscard]] bool In();  // our player is in one with a friend
	// Our player as they are now; hurt and drawn are the caller's to know.
	[[nodiscard]] TogetherPose::Facts FactsNow(RE::PlayerCharacter* a_player);
	[[nodiscard]] float               HealthNow(RE::PlayerCharacter* a_player);
	// The view goes behind our player. False: it was there already.
	bool ViewFromBehind();
	void ViewBack(RE::PlayerCharacter* a_player);  // and through their eyes again

	[[nodiscard]] std::string Describe();
}
