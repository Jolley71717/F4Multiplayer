#pragma once

namespace RE
{
	class TESObjectREFR;
}

#include <string>
#include <string_view>

// The friend bot (FriendBotPlan.h says what it does and decides): dev channel only (bDevChannel), off until the dev
// command `friendbot on` turns it on, never a player's feature. Main thread only.
namespace FriendBot
{
	// friendbot ... (FriendBotPlan::USAGE).
	std::string Command(std::string_view a_args);

	// Play-along's follow (PlayAlongPlan.h, the dev command `follow`, PlayAlong.cpp): the bot on after player a_player, with
	// the follow distance and speed kept on the package, stuck moves, the mod's own travel where the leader can't be walked
	// to only with a_allowTravel (else it pauses there, walking only), off when the leader leaves the session, and fights
	// only with assist on. A Travel package by default, the engine's
	// Follow procedure with a_followProcedure (FriendBotPlan::Mode: unsafe). Main thread.
	std::string Follow(std::uint32_t a_player, bool a_followProcedure, bool a_allowTravel);
	// Play-along's follow off (a no-op unless it is on): the player let go of at once.
	void StopFollow(std::string_view a_why);
	// The dev command `follow off`: StopFollow, answered with what still drives the player (the friend bot of old, turned
	// on with `friendbot on`, is not play-along's follow and keeps driving). Main thread.
	std::string FollowOff();
	[[nodiscard]] bool Following();
	// `assist on|off`: with play-along's follow, fight what the leader fights (PlayAlongPlan::PickAssistTarget), the weapon
	// drawn and the trigger in bursts.
	void SetAssist(bool a_on);
	[[nodiscard]] bool Assisting();
	[[nodiscard]] std::string FollowStatus();

	// At the plugin's load, on the main thread (dev channel only): the save check (BGSSaveLoadManager::IsSavingAllowed) and
	// the Pip-Boy key (PipboyHandler::HandleEvent) ask the engine whether the player is AI-driven, and refuse when it is; at
	// both calls the bot lets go of the player first (FriendBotPlan.h says where and why).
	void Install();

	// Each frame, after the dev commands' frame. A key the game binds in play, pressed by the person playing while the bot
	// drives (FriendBotPlan::TakesOver), hands the player back to them: the bot waits until `friendbot follow`.
	void Frame();

	// Before every save and load (main.cpp's steps): the player is let go (AI-driven off, the made package dropped, the
	// pad in the middle), so no save holds an AI-driven player or a package made at run time. The bot stays on and picks
	// up again once the game is back. (The save check's hook has let go already: the engine refuses a save, without this
	// event, while the player is AI-driven.)
	void BeforeSaveOrLoad();

	// Before a reference is disabled (RemotePlayers' stand-ins: their friend left the cell, a respawn): a package of ours that
	// names it is dropped first and the player let go. The disable frees the reference's AI process at once, and the engine's
	// player update read the freed process through our Follow package's target (Actor::UpdateInDialogue ->
	// AIProcess::GetSoundHandle, a crash of the friend's game seconds after the host went through a load door).
	void BeforeRefGoes(const RE::TESObjectREFR* a_ref);
}
