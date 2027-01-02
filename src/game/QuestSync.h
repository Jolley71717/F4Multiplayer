#pragma once

#include "Protocol.h"
#include "game/QuestNpcHold.h"
#include "game/WentBack.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

// Quest progress: each stage a side quest (or, with a shared story, a story or faction quest, or one of
// the game's dialogue quests, whose scenes open the way on: Diamond City's gate) gets done in one
// player's game during a session is set in the others' games too, in the order it was done, and not in
// the middle of a conversation or scene, nor in the opening. Whoever moves a quest on pushes everyone
// else along: a player who hasn't started it has it started for the session (StageLog::WaitsFor). The
// session starts from the host's story: the host's game reports its progress so far when its server
// welcomes it, so a friend joining mid-quest is caught up to where the host is. A stage that would move
// the player away, take their caps or move their own story on is left out (see StageRules). Misc quests
// (ambient ones) are not shared because their targets differ per game; the Minutemen's radiants are shared by
// their run instead (RadiantSync), and the other radiants not at all. Which quests are shared is QuestFilter's.
// Main thread only.
namespace QuestSync
{
	// A stage from another player: live (they just did it), or from the session after joining or
	// loading. Waits its turn; some aren't set at all (see StageRules).
	void Apply(const Protocol::QuestStage& a_stage, bool a_live);

	// These quests of other plugins are shared from now on, by the host's plan (StoryShare): the host's game reports what is
	// done in them so far.
	void OnStoriesShared(const std::vector<std::uint32_t>& a_quests, bool a_host);

	// A friend's stage of a radiant's run shared here (RadiantSync), to set like theirs of any quest.
	void ApplyRadiant(std::uint32_t a_quest, std::uint16_t a_stage, std::uint32_t a_playerId, bool a_live);

	// The run's owner's stage of a radiant this game follows (StageRules kEach), held here (marked done ahead by RadiantSync,
	// so this game's own script never set it), now come from the owner: set without its script, its EACH acts and its log
	// entries alone, known as a friend's (never reported back). The queue would drop it as done. Main thread only. False
	// when it is no such stage.
	bool SetHeldStage(RE::TESQuest* a_quest, std::uint16_t a_stage, std::uint32_t a_from);

	// The stages from other players still waiting for this quest, ascending.
	[[nodiscard]] std::vector<std::uint16_t> Waiting(std::uint32_t a_quest);

	// The NPCs that aliases of shared quests with stages waiting hold here, by reference, each with what it waits for
	// (QuestNpcHold: our game does not offer to run one meanwhile). Empty with nothing waiting, as nearly always.
	[[nodiscard]] std::unordered_map<std::uint32_t, QuestNpcHold::Cause> WaitedNpcs();

	// A mark of a count the session shares (QuestTally.h), told as our own stages are, though it is none: never set in a game
	// and never the quest's current stage.
	void ReportMark(const RE::TESQuest* a_quest, std::uint16_t a_mark);

	// The last word on a stage of ours that the others wait with (StageMoves.h): behind the stage and the word ahead of it, over
	// the same outbox and with the same marks, so that whatever becomes of the link they arrive in that order or not at all.
	void SendStageWord(std::uint32_t a_quest, std::vector<std::uint8_t> a_word);

	// Who did a friend's stage that came live and still counts so here (0: nobody, or it isn't known).
	[[nodiscard]] std::uint32_t LiveDoer(std::uint32_t a_quest, std::uint16_t a_stage);

	// The player has started this quest: one of its objectives has been shown. (A quest can be
	// running long before that: a new game already runs some side quests in the background.)
	[[nodiscard]] bool PlayerStarted(const RE::TESQuest* a_quest);

	// Whether this session shares the quest's stages now (a side quest; the story's and SAFE's or SILENT's as the host's
	// shared story and sQuests = safe reach them; a radiant's shared run too). For QuestActors: a shared quest's created
	// creatures pair across games.
	[[nodiscard]] bool SharesHere(const RE::TESQuest* a_quest);

	// A friend's stage of this quest was set here this session (a quest completed here without one was finished on our own).
	[[nodiscard]] bool FriendMoved(std::uint32_t a_quest);

	// A friend's turn-in stage whose reward was given here (QuestRewards): closed as the stage would close it, without its
	// script (RewardBook::CloseTurnIn: the stage marked done, the quest completed and stopped where the stage does), and
	// known as a friend's (not reported as ours, nor its completion). Main thread only.
	void CloseTurnIn(RE::TESQuest* a_quest, std::uint16_t a_stage, bool a_completes, bool a_stops);

	// Why a session can share this quest: "side", "story", "finale" or "dialogue" (see QuestFilter), or "no"
	// (misc, internal, or from a mod). For the developer's quest commands.
	[[nodiscard]] const char* Kind(const RE::TESQuest* a_quest);

	// Another player completed a quest: tell the player who did it.
	void ApplyDone(const Protocol::QuestDone& a_done);

	// Looks for stages done here (twice a second) and, during a session, sets the next waiting stages
	// from other players. a_hosting: this game runs the session's server (its story is the session's start).
	void Frame(bool a_inSession, bool a_hosting);

	// The reports to send (a_sending: welcomed), a few hundred a second at most. While joining or
	// rejoining a session (a_inSession) they are kept for when the connection is back, since a stage is
	// reported only once, the story's too (sent if the welcome shares the story); playing alone, or after
	// minutes of trying a host who doesn't answer, they are dropped (see StageLog::Outbox).
	std::vector<std::vector<std::uint8_t>> TakeOutgoing(bool a_sending, bool a_inSession);

	// The server address changed (a friend's invite accepted, hosting started or stopped, leaving):
	// nothing kept for the last session is sent to the next.
	void OnServerChanged();

	// A welcome into another session at the same address (the host started a new one while our link was down): the
	// stages kept for the last session aren't sent to this one (LinkOutbox::Sessions).
	void OnSessionChanged();

	// Each welcome. a_wentBack: the session went back to an earlier save while our world stood; a_undid: and that undid something
	// a running game keeps (WentBack::Notice).
	void OnWelcome(std::uint64_t a_session, bool a_wentBack, bool a_undid);
	// The stages of one packet of the session's list (Protocol::WorldState).
	void OnSessionList(std::span<const Protocol::QuestStage> a_stages);
	// Once after each welcome with a_undid, when the whole list is in: the quests still failed here whose failure it undid.
	[[nodiscard]] std::optional<std::vector<WentBack::Failed>> TakeUndoneFailures();

	// The session ended: the stages still waiting from it are dropped, not set in the player's own
	// game, except those that give the player their controls back after a stage set here took them
	// (set even though the story is the player's own again). What other players moved lately goes too.
	void OnSessionEnded();
	// A player left: a stage of theirs that waits here to turn people on our player is no longer judged by where they are.
	void OnPlayerLeft(std::uint32_t a_playerId);

	// Before a save or a load: a friend's purchase's price waived here (StageRules::PRICES) has its own value back, so no save
	// holds it at 0; the waiver goes on after a save (its next poll sets it to 0 again).
	void BeforeSaveOrLoad();

	// A load begins (kPreLoadGame): a waiver ends, its price put back. A load longer than the save/load hold's limit lets frames
	// run, which would otherwise set the price to 0 in the loaded game.
	void BeforeLoad();

	// Forget the known stages and the waiting ones; the next Frame takes a fresh baseline (after
	// loading a save, which can move quests back; the session's stages then arrive again).
	void Rebaseline();

	// A companion's new body under way in a game that mirrors her quest (Curie's 300), in the co-save: the F4SE record's
	// bytes for a save made now (empty if none is under way), a loaded save's record (its form ids resolved for the load
	// order with a_resolve), and the co-save reverted. The loaded game carries the change on from the step the save was
	// made in (BodySave). These three are called on the save's or load's thread.
	[[nodiscard]] std::vector<std::uint8_t> SaveBodyRecord();
	void                                    LoadBodyRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve);
	void                                    RevertBodyRecord();

	// The companions whose own quest keeps them this game's player's now (StageRules::HeldByQuest: Curie between her 200 and
	// her 600 in the game that drives her quest, dismissed and disallowed at the lab; Cait between her 60 and her 255, in
	// Vault 95's chair): Companions reports them held, so the server's book keeps them ours and no friend recruits her
	// robot body, or Cait from the chair, meanwhile.
	[[nodiscard]] std::vector<std::uint32_t> HeldByQuests();

	// For a companion's quest with a driver (StageRules::DRIVERS), how a kEach stage of it would be set here now
	// ("drive=scripts marked=true driven=false mirrored=true ours=false", or "drive=unsettled"); empty for any other quest.
	// For `stages`.
	[[nodiscard]] std::string DriveText(RE::TESQuest* a_quest);

	// Whether an input layer (a quest's script, mostly) has the player's movement off. For `controls`.
	[[nodiscard]] bool MovementOff();

	// When a stage change of a quest that gives XP (shared and misc quests) was last seen here.
	[[nodiscard]] std::chrono::steady_clock::time_point LastStageChange();
	// ... and whose stage that was (0 before any).
	[[nodiscard]] std::uint32_t LastStageChangeQuest();

	// Our player activated something (a workbench, a bobblehead): a menu that opens now is theirs, not one a friend's
	// stage opened here (CatchUpMenus). Any thread.
	void OnPlayerActivated();

	// How many menus the catch-up guard has closed so far (CatchUpMenus: hides and cancels sent), for BenchWatch's report of
	// a bench menu that went at once. Main thread.
	[[nodiscard]] std::uint32_t MenusClosed();

	// The scene the player is in, if a friend's stage set here started it (0: none, or one of their own). It is
	// the session's: the friend is playing it, their game runs its people, and their later stages end it here.
	// It holds no friends' stages back (SceneHold), its people aren't claimed for it (Dialogue::Holds), and
	// it doesn't keep the player from teleporting to a friend (Party).
	[[nodiscard]] std::uint32_t SessionScene();

	std::string Describe();
}
