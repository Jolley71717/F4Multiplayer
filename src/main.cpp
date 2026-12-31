#include "Config.h"
#include "DevChannel.h"
#include "DevCommands.h"
#include "game/GameClock.h"
#include "game/Trades.h"
#include "game/UiMainMenuEntry.h"
#include "game/UiPanel.h"
#include "game/UiDevHud.h"
#include "game/UiPingHud.h"
#include "game/UiTalkHud.h"
#include "game/AutoSave.h"
#include "game/BodySave.h"
#include "game/BoneStrengths.h"
#include "game/Equipment.h"
#include "game/Dialogue.h"
#include "game/Downed.h"
#include "game/Drops.h"
#include "game/EnableParents.h"
#include "game/LoadStart.h"
#include "game/LooksMenu.h"
#include "RewardBook.h"
#include "game/QuestClassifierGame.h"
#include "game/QuestRewards.h"
#include "game/Rolls.h"
#include "game/RadiantSync.h"
#include "game/CreationsReply.h"
#include "game/ExitMusic.h"
#include "game/ShutdownStage.h"
#include "game/ExitTexture.h"
#include "game/Face.h"
#include "game/FastLoad.h"
#include "game/FrameLoan.h"
#include "game/FrameLoans.h"
#include "game/FrameWatch.h"
#include "game/GhostLedger.h"
#include "game/GpuWatch.h"
#include "game/CreatureKills.h"
#include "game/GrabSync.h"
#include "game/Hotkeys.h"
#include "game/Hud.h"
#include "game/InputGate.h"
#include "game/VirtualPad.h"
#include "game/FriendBot.h"
#include "game/WeaponFire.h"
#include "game/WorldSync.h"
#include "game/FrameStats.h"
#include "game/PatrolSleep.h"
#include "game/PlacePick.h"
#include "game/PartGuard.h"
#include "game/Perf.h"
#include "game/UiPages.h"
#include "game/MenuWatch.h"
#include "game/OpenMenus.h"
#include "game/Radio.h"
#include "game/RealTime.h"
#include "game/Puppets.h"
#include "game/RemotePlayers.h"
#include "game/ItemRollHook.h"
#include "game/RollHook.h"
#include "BugReport.h"
#include "CallGuardSetup.h"
#include "CrashWatch.h"
#include "EngineCheck.h"
#include "HangWatch.h"
#include "Background.h"
#include "Log.h"
#include "MainThread.h"
#include "Platform.h"
#include "FrameDriver.h"
#include "oldgame/OldGame.h"
#include "NestedPump.h"
#include "Startup.h"
#include "Runtime.h"
#include "game/SaveGuard.h"
#include "game/SaveHistory.h"
#include "game/SettlementAttacks.h"
#include "game/SettlementGoals.h"
#include "game/Sneaking.h"
#include "game/SyncAnimMark.h"
#include "game/SyncAnimProbe.h"
#include "game/MemoryLounger.h"
#include "game/ActivateWatch.h"
#include "game/BenchWatch.h"
#include "game/CellEffects.h"
#include "game/SaveLoadHold.h"
#include "game/Storage.h"
#include "game/StashWorld.h"
#include "game/ParkedSuits.h"
#include "game/SuitBook.h"
#include "game/StorageRecord.h"
#include "game/StoreLinks.h"
#include "game/StoryHandOver.h"
#include "game/StoryNatives.h"
#include "game/StoryRuns.h"
#include "game/CombatReactions.h"
#include "game/ConsoleQueue.h"
#include "game/EffectTasks.h"
#include "game/EngineTrace.h"
#include "trace/Mark.h"
#include "game/EventTap.h"
#include "game/ExitAnimation.h"
#include "game/ExitInventory.h"
#include "game/VatsTargets.h"
#include "game/FormTypeGuard.h"
#include "game/HavokGuard.h"
#include "game/InertShots.h"
#include "game/FriendBlasts.h"
#include "game/KillBlasts.h"
#include "game/KillMoveSync.h"
#include "game/TextureWait.h"
#include "game/ResourceMirror.h"
#include "game/SavedCopies.h"
#include "game/WorkshopSync.h"
#include "game/WorldClock.h"
#include "game/QuestSync.h"
#include "game/QuestWatch.h"
#include "SessionBack.h"
#include "net/Session.h"
#include "Text.h"

// user32 (windows.h clashes with CommonLibF4's names).
extern "C" {
__declspec(dllimport) std::intptr_t __stdcall GetWindowLongPtrW(void* a_window, int a_index);
__declspec(dllimport) std::intptr_t __stdcall SetWindowLongPtrW(void* a_window, int a_index, std::intptr_t a_value);
__declspec(dllimport) std::intptr_t __stdcall CallWindowProcW(std::intptr_t a_proc, void* a_window, unsigned int a_msg, std::uintptr_t a_wparam, std::intptr_t a_lparam);
__declspec(dllimport) int __stdcall PostMessageW(void* a_window, unsigned int a_msg, std::uintptr_t a_wparam, std::intptr_t a_lparam);
__declspec(dllimport) unsigned int __stdcall RegisterWindowMessageW(const wchar_t* a_name);
__declspec(dllimport) short __stdcall GetAsyncKeyState(int a_key);
}

// kernel32, for the stack check (see NestedPump).
extern "C" {
__declspec(dllimport) unsigned short __stdcall RtlCaptureStackBackTrace(unsigned long a_skip, unsigned long a_count, void** a_frames, unsigned long* a_hash);
__declspec(dllimport) void* __stdcall RtlLookupFunctionEntry(std::uint64_t a_address, std::uint64_t* a_imageBase, void* a_history);
}

namespace
{
	// Set by kGameDataReady's handler, on the game's loading thread, after the work there (EnableParents' lists among it);
	// read on the main thread and the load's.
	std::atomic<bool> gameDataReady{ false };

	// Set at the game's shutdown stage (ShutdownStage.h), on the main thread, as Main::Shutdown begins: from there
	// on the engine tears the world down, and no game work of ours runs (see Quitting).
	std::atomic<bool> shutdownStage{ false };

	// Whether the game is quitting: the shutdown stage has come, or the engine has set Main's quit flag (the menu,
	// the console, a script, or the window being destroyed), on which it leaves its main loop for Main::Shutdown.
	// Main itself is deleted late in that shutdown and its pointer cleared, after the stage: it is not read then.
	bool Quitting()
	{
		if (shutdownStage.load(std::memory_order_relaxed)) {
			return true;
		}
		const auto main = RE::Main::GetSingleton();
		return !main || std::atomic_ref{ main->quitGame }.load(std::memory_order_relaxed);
	}

	// The thread the plugin was loaded on: the game's main thread (WinMain).
	std::thread::id mainThread;
	std::atomic<bool>          mainThreadChecked{ false };  // MainThread::Capture
	std::atomic<std::uint32_t> offThreadCalls{ 0 };

	// Which threads run the frame's game work (see FrameStats::TakeThreads): plain counters behind a lock.
	struct FrameThreads
	{
		std::uint32_t             mainCalls = 0, otherCalls = 0;
		std::uint32_t             mainRepeats = 0, otherRepeats = 0;   // no new drawn frame since the call before
		std::uint32_t             mainDrawing = 0, otherDrawing = 0;   // the renderer was inside a frame
		std::uint32_t             lastDrawn = 0;
		std::set<std::thread::id> others;
		std::uint32_t             deferred = 0;  // frame messages put off inside the engine's pump (see NestedPump)
		NestedPump::Check         pumpCheck = NestedPump::Check::kUnknown;
	};
	std::mutex   frameThreadsLock;
	FrameThreads frameThreads;

	void CountFrameThread()
	{
		const auto state = RE::BSGraphics::State::GetSingleton();
		const auto drawn = state ? state->frameCount : 0;
		const bool drawing = state && state->insideFrame;
		const bool onMain = std::this_thread::get_id() == mainThread;
		std::scoped_lock l{ frameThreadsLock };
		auto& t = frameThreads;
		const bool repeat = drawn == t.lastDrawn;
		t.lastDrawn = drawn;
		if (onMain) {
			++t.mainCalls;
			t.mainRepeats += repeat;
			t.mainDrawing += drawing;
		} else {
			++t.otherCalls;
			t.otherRepeats += repeat;
			t.otherDrawing += drawing;
			t.others.insert(std::this_thread::get_id());
		}
	}

	// A save or a game load is under way: from F4SE's message before it to the one after (SaveLoadHold).
	// The engine may pump window messages inside either, a load runs on a thread of its own while the main
	// thread goes on running frames, and a load starts before its loading screen's event comes: game work
	// then would spawn the stand-ins just taken out for the save (into it), or change the world under the
	// load. It waits for the engine to finish; a message that never came stops it only for
	// SAVE_OR_LOAD_LIMIT.
	constexpr auto SAVE_OR_LOAD_LIMIT = std::chrono::seconds(60);
	// How long a load's thread waits for the main thread to do the game work it hands over.
	constexpr auto MAIN_THREAD_WAIT = std::chrono::seconds(2);
	constexpr auto WAKE_EVERY = std::chrono::milliseconds(100);  // a wake can be skipped (inside a frame)

	bool OnMainThread()
	{
		return std::this_thread::get_id() == mainThread;
	}

	void WakeMainThread();   // with the window, below
	bool WindowFailed();     // likewise: the window could not be hooked, and nothing serves work handed over
	void StartFrameWatch();  // likewise: the watch on the frame chain (FrameWatch.h)

	// The hang watch gives a save or load the same longer limit as a loading screen.
	void BeginSaveOrLoad(HangWatch::Phase a_what)
	{
		SaveLoadHold::Global().Begin(std::chrono::steady_clock::now(), [&] { HangWatch::SetSaveOrLoad(a_what); });
	}

	void EndSaveOrLoad(std::uint64_t a_hold, std::string_view a_what)
	{
		// Only the hold that ends tells the hang watch play is back: not the end of an older one (a game
		// loaded again before the last load's own work had run), with the newer load still under way. Both
		// phases are set under the hold's lock, so a newer load's, begun in between, is never written over.
		if (const auto held = SaveLoadHold::Global().End(a_hold, [] { HangWatch::SetSaveOrLoad(HangWatch::Phase::kPlay); })) {
			if (*held) {
				REX::INFO("Frame: {} frame(s) held during the {}", *held, a_what);
			}
		}
	}

	// Game work a save's or load's message needs done before the engine goes on, done on the main thread
	// between frames. A save's message comes on the main thread: it runs at once, after the work an earlier
	// message handed over (a load's, should the save come before the frame after it). A load's comes on the
	// load's own thread while the main thread may be in a frame: that thread hands the work over and waits
	// here, so the frame in progress finishes first, no game object is touched from two threads, and the
	// stand-ins are out before the load starts. Should the main thread not come in MAIN_THREAD_WAIT (busy in
	// the engine's own load work), the load's thread does it itself, once no frame is working, as it always
	// did, rather than hold the load up any longer.
	void RunBeforeSaveOrLoad(SaveLoadHold::Hold::Work a_work, std::string_view a_what)
	{
		auto& hold = SaveLoadHold::Global();
		if (OnMainThread()) {
			hold.RunNow(a_work);  // what an earlier message handed over goes first
			return;
		}
		if (WindowFailed()) {
			// No frame runs to take it (multiplayer is off this run): this thread does it at once, as it would after
			// MAIN_THREAD_WAIT, rather than hold every load up for it.
			hold.RunNow(a_work);
			return;
		}
		const auto start = std::chrono::steady_clock::now();
		const auto waited = [&] { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count(); };
		hold.Post(std::move(a_work));
		do {
			WakeMainThread();
			if (hold.WaitForFrames(WAKE_EVERY)) {
				REX::INFO("Frame: the main thread took the stand-ins out for the {} ({} ms)", a_what, waited());
				return;
			}
		} while (std::chrono::steady_clock::now() - start < MAIN_THREAD_WAIT);
		auto       left = hold.TakeBack();
		const bool idle = hold.WaitForFrames(MAIN_THREAD_WAIT);
		if (left.empty()) {
			REX::WARN("Frame: the main thread took the stand-ins out for the {} late ({} ms{})", a_what, waited(), idle ? "" : ", and is still at it");
			return;
		}
		REX::WARN("Frame: the main thread didn't come in {} ms; the {}'s thread takes the stand-ins out{}", waited(), a_what, idle ? "" : " beside a frame still working");
		for (auto& fn : left) {
			fn();
		}
	}

	// Game work after a load (or a new game), done on the main thread before its next frame's game work;
	// the hold ends after it, so no frame works between the load and the session starting over. A load's
	// thread hands it over and goes on.
	void RunAfterLoad(SaveLoadHold::Hold::Work a_work)
	{
		auto& hold = SaveLoadHold::Global();
		if (OnMainThread() || WindowFailed()) {
			hold.RunNow(a_work);  // with no window hooked, nothing else would: the hold would never end
			return;
		}
		hold.Post(std::move(a_work));
		WakeMainThread();
	}

	// Co-save records: which of the session's changes each save contains. The callbacks run inside the
	// save or load, on its thread, and touch only the plugin's own records; the hold keeps frames out then.
	constexpr std::uint32_t SERIALIZATION_ID = 'F4MP';

	constexpr std::uint32_t DROP_RECORD = 'DROP';
	constexpr std::uint32_t DROP_VERSION = 1;
	constexpr std::uint32_t DROP_MAX_LENGTH = 1u << 20;
	// Whose world the drop record speaks for (CharacterBinding::World): its key alone, so a build that knows no key reads
	// the save's 'DROP' record as it always did.
	constexpr std::uint32_t WORLD_RECORD = 'CHAR';
	constexpr std::uint32_t WORLD_VERSION = 1;
	constexpr std::uint32_t WORLD_LENGTH = 8;

	constexpr std::uint32_t RADIANT_RECORD = 'RADI';
	constexpr std::uint32_t RADIANT_VERSION = 1;
	constexpr std::uint32_t RADIANT_MAX_LENGTH = 1u << 18;  // RadiantRules::Encode writes at most about 80 KB

	constexpr std::uint32_t KEPT_RECORD = 'KEPT';
	constexpr std::uint32_t KEPT_VERSION = 1;
	constexpr std::uint32_t KEPT_MAX_LENGTH = 1u << 10;  // FriendFrame::Encode writes at most 768 bytes
	constexpr std::uint32_t LOAN_RECORD = 'LOAN';
	constexpr std::uint32_t LOAN_VERSION = FrameLoan::RECORD_VERSION;  // 2: the forfeited lent items after the loan; 1 (read too): the loan alone
	// FrameLoan::Encode: 17 bytes, at most 16 tags of 262, a byte and at most 64 forfeited of 262.
	constexpr std::uint32_t LOAN_MAX_LENGTH = 1u << 15;
	static_assert(17 + 16 * 262 + 1 + FrameLoan::MAX_FORFEITS * 262 <= LOAN_MAX_LENGTH);
	// The power armor frames our player used or fitted out (SuitBook.h).
	constexpr std::uint32_t SUITS_RECORD = 'SUIT';
	constexpr std::uint32_t SUITS_VERSION = SuitBook::RECORD_VERSION;
	// When each was used last. Written after the suits, and so read after them.
	constexpr std::uint32_t SUIT_TIMES_RECORD = 'SUTM';
	constexpr std::uint32_t SUIT_TIMES_VERSION = SuitBook::TIMES_VERSION;
	constexpr std::uint32_t LOOKS_RECORD = 'LOOK';
	constexpr std::uint32_t LOOKS_VERSION = 1;
	constexpr std::uint32_t LOOKS_MAX_LENGTH = 2 + 4 * 512;  // LooksSave::Encode: a count and at most BodyMorphs::MAX_SAVED IDs
	constexpr std::uint32_t GHOST_RECORD = 'GHST';
	constexpr std::uint32_t GHOST_VERSION = 1;
	constexpr std::uint32_t GHOST_MAX_LENGTH = 4 + 4 * static_cast<std::uint32_t>(GhostLedger::MAX);  // GhostLedger::Encode: a version, a count, the ids
	// A companion's new body under way as the save is made, in a game that mirrors her quest (QuestSync, BodySave): the
	// game that loads the save carries it on.
	constexpr std::uint32_t BODY_RECORD = 'BODY';
	constexpr std::uint32_t BODY_VERSION = 1;
	constexpr std::uint32_t BODY_MAX_LENGTH = static_cast<std::uint32_t>(BodySave::MAX_LENGTH);
	// The host's weather a save holds forced (WorldClock::SaveRecord: none, unless unforcing it before the save failed), let
	// go after its load unless the session wants it.
	constexpr std::uint32_t WEATHER_RECORD = 'WTHR';
	constexpr std::uint32_t WEATHER_VERSION = 1;
	constexpr std::uint32_t WEATHER_LENGTH = 4;
	// What a save holds of friends' pieces on our workbenches (WorkshopSync::ResourceSaveRecord: nothing, unless the hush
	// before the save failed), taken off as it loads.
	constexpr std::uint32_t RESOURCE_RECORD = 'RSRC';
	constexpr std::uint32_t RESOURCE_VERSION = 1;
	constexpr std::uint32_t RESOURCE_MAX_LENGTH = 2 + static_cast<std::uint32_t>(ResourceMirror::MAX_RECORD_BENCHES) * (5 + 4 * static_cast<std::uint32_t>(ResourceMirror::KINDS));
	// The copies of friends' pieces a save may hold (WorkshopSync::CopiesSaveRecord, SavedCopies.h): removed as their cells
	// load after a load of this save, out of a session.
	constexpr std::uint32_t COPIES_RECORD = 'WSCP';
	constexpr std::uint32_t COPIES_VERSION = 1;
	constexpr std::uint32_t COPIES_MAX_LENGTH = 6 + 8 * static_cast<std::uint32_t>(SavedCopies::MAX);  // SavedCopies::Encode: a version, a count, id and base each
	constexpr std::uint32_t STORAGE_RECORD = 'STOR';
	constexpr std::uint32_t STORAGE_MAX_LENGTH = static_cast<std::uint32_t>(StorageRecord::MAX_LENGTH);
	// The friends' rewards judged here, by the server run's id (RewardBook::Receiver::SaveRecord): a reward sent again after a
	// leave the server wasn't sure of is had by a game that saved it.
	// What we put NPCs in from a friend's report (Rolls::SaveVendorRecord): taken off after a load of this save.
	constexpr std::uint32_t VENDOR_RECORD = 'VNDR';
	constexpr std::uint32_t VENDOR_VERSION = 1;
	constexpr std::uint32_t VENDOR_MAX_LENGTH = 2 + 256 * (4 + 1 + 4 * 32);
	// What our world knows for the shared pile whatever the session (StashWorld::Record): changes that wait for their container,
	// containers only the session changed, and the characters it was played as.
	constexpr std::uint32_t STASH_RECORD = 'STSH';
	constexpr std::uint32_t STASH_MAX_LENGTH = static_cast<std::uint32_t>(StashWorld::MAX_LENGTH);
	constexpr std::uint32_t STORY_RECORD = 'STRY';
	constexpr std::uint32_t STORY_VERSION = StoryRuns::RECORD_VERSION;
	constexpr std::uint32_t STORY_MAX_LENGTH = static_cast<std::uint32_t>(StoryRuns::RECORD_SIZE * StoryRuns::MAX_RECORDS);
	// The quests a plan held here as a script asked for them, and the stages (HandOver::Wanted).
	constexpr std::uint32_t STARTS_RECORD = 'STRW';
	constexpr std::uint32_t STARTS_VERSION = 1;
	constexpr std::uint32_t STARTS_MAX_LENGTH = static_cast<std::uint32_t>(HandOver::Wanted::MAX * (5 + 2 * HandOver::Wanted::MAX_STAGES));
	// The key of the copy of the session kept with this save (Session::SaveBackRecord): asked about when an earlier save is hosted.
	constexpr std::uint32_t BACK_RECORD = 'BACK';
	constexpr std::uint32_t BACK_VERSION = 1;
	constexpr std::uint32_t REWARD_RECORD = 'QRWD';
	constexpr std::uint32_t REWARD_VERSION = 1;
	constexpr std::uint32_t REWARD_MAX_LENGTH = static_cast<std::uint32_t>(RewardBook::Receiver::MAX_RECORD);

	constexpr std::uint32_t POINT_RECORD = 'CONT';  // WorldSync::SaveResyncPoint
	constexpr std::uint32_t SHARED_MAX_LENGTH = 64u << 20;

	// A record of the items shared between players: written into the co-save, and kept for a save made without the mod (SaveHistory).
	void WriteShared(const F4SE::SerializationInterface* a_intfc, std::uint32_t a_type, std::uint32_t a_version, std::span<const std::uint8_t> a_bytes)
	{
		if (a_bytes.empty()) {
			return;
		}
		SaveHistory::Holds(a_type, a_version, a_bytes);
		if (!a_intfc->OpenRecord(a_type, a_version) || !a_intfc->WriteRecordData(a_bytes.data(), static_cast<std::uint32_t>(a_bytes.size()))) {
			REX::ERROR("Save: failed to write one of the records of the shared items");
		}
	}

	// ... and read back, from the co-save or from what was kept. False: not one of them.
	bool ReadShared(std::uint32_t a_type, std::uint32_t a_version, std::span<const std::uint8_t> a_bytes, const SaveHistory::ToOurs& a_toOurs)
	{
		if (a_type == POINT_RECORD) {
			WorldSync::LoadResyncPoint(a_version, a_bytes, a_toOurs);
		} else if (a_type == DROP_RECORD && a_version == DROP_VERSION && a_bytes.size() <= DROP_MAX_LENGTH) {
			Drops::LoadRecord(a_bytes);
		} else if (a_type == WORLD_RECORD && a_version == WORLD_VERSION && a_bytes.size() == WORLD_LENGTH) {
			Drops::LoadWorld(a_bytes);
		} else if (a_type == STORAGE_RECORD && a_version >= StorageRecord::VERSION_2 && a_version <= StorageRecord::VERSION_4 && a_bytes.size() <= STORAGE_MAX_LENGTH) {
			Storage::LoadRecord(a_version, a_bytes, a_toOurs);
		} else if (a_type == STASH_RECORD && a_version >= StashWorld::VERSION_1 && a_version <= StashWorld::VERSION && a_bytes.size() <= STASH_MAX_LENGTH) {
			Storage::LoadWorldRecord(a_version, a_bytes, a_toOurs);
		} else if (a_type == REWARD_RECORD && a_version == REWARD_VERSION && a_bytes.size() <= REWARD_MAX_LENGTH) {
			QuestRewards::LoadRecord(a_bytes);
		} else {
			return false;
		}
		return true;
	}

	void OnGameSaved(const F4SE::SerializationInterface* a_intfc)
	{
		SaveHistory::Begin();
		// The frame copies this save keeps with the companions in them (RemotePlayers::BeforeSave): waited on again after loading it.
		if (const auto kept = RemotePlayers::SaveRecord(); !kept.empty() && a_intfc->OpenRecord(KEPT_RECORD, KEPT_VERSION)) {
			a_intfc->WriteRecordData(kept.data(), static_cast<std::uint32_t>(kept.size()));
		}
		const auto point = WorldSync::SaveResyncPoint();
		WriteShared(a_intfc, POINT_RECORD, point.version, point.bytes);
		// What our world holds of the items given between players (Drops): read back with the save.
		WriteShared(a_intfc, DROP_RECORD, DROP_VERSION, Drops::SaveRecord());
		WriteShared(a_intfc, WORLD_RECORD, WORLD_VERSION, Drops::SaveWorld());
		// The radiant runs our world shared in its session and those finished here (RadiantSync): read back with the save.
		if (const auto radiants = RadiantSync::SaveRecord(); !radiants.empty() && a_intfc->OpenRecord(RADIANT_RECORD, RADIANT_VERSION)) {
			a_intfc->WriteRecordData(radiants.data(), static_cast<std::uint32_t>(radiants.size()));
		}
		// Our moves at a friend's shared storage still unanswered, and those numbered our world lacks (Storage): settled after a load.
		const auto storage = Storage::SaveRecord();
		WriteShared(a_intfc, STORAGE_RECORD, storage.version, storage.bytes);
		WriteShared(a_intfc, STASH_RECORD, StashWorld::VERSION, Storage::SaveWorldRecord());
		// The frame our player wears on loan from a friend (FrameLoans): sent out of it, and it goes, after this save's load.
		if (const auto loan = FrameLoans::SaveRecord(); !loan.empty() && a_intfc->OpenRecord(LOAN_RECORD, LOAN_VERSION)) {
			a_intfc->WriteRecordData(loan.data(), static_cast<std::uint32_t>(loan.size()));
		}
		// The power armor frames that are our player's own (ParkedSuits).
		if (const auto suits = ParkedSuits::SaveRecord(); !suits.empty() && a_intfc->OpenRecord(SUITS_RECORD, SUITS_VERSION)) {
			a_intfc->WriteRecordData(suits.data(), static_cast<std::uint32_t>(suits.size()));
		}
		if (const auto times = ParkedSuits::SaveTimes(); !times.empty() && a_intfc->OpenRecord(SUIT_TIMES_RECORD, SUIT_TIMES_VERSION)) {
			a_intfc->WriteRecordData(times.data(), static_cast<std::uint32_t>(times.size()));
		}
		// The form IDs LooksMenu may still keep a friend's looks under in this same save (LooksMenu): cleared after its load.
		if (const auto looks = LooksMenu::SaveRecord(); !looks.empty() && a_intfc->OpenRecord(LOOKS_RECORD, LOOKS_VERSION)) {
			a_intfc->WriteRecordData(looks.data(), static_cast<std::uint32_t>(looks.size()));
		}
		// What this save holds of friends' pieces on our workbenches (WorkshopSync::BeforeSaveResources): nothing, unless the
		// hush before it failed or didn't run; taken off after a load of this save.
		if (const auto held = WorkshopSync::ResourceSaveRecord(); !held.empty() && a_intfc->OpenRecord(RESOURCE_RECORD, RESOURCE_VERSION)) {
			a_intfc->WriteRecordData(held.data(), static_cast<std::uint32_t>(held.size()));
		}
		// The copies of friends' pieces this save may hold (WorkshopSync::BeforeSave named them): removed after its load, out of a session.
		if (const auto copies = WorkshopSync::CopiesSaveRecord(); !copies.empty() && a_intfc->OpenRecord(COPIES_RECORD, COPIES_VERSION)) {
			a_intfc->WriteRecordData(copies.data(), static_cast<std::uint32_t>(copies.size()));
		}
		// The ghosts we set against friends' explosions and have yet to see off (WeaponFire, GhostLedger): taken off as
		// each copy loads after a load of this save.
		if (const auto ghosts = WeaponFire::SaveGhostRecord(); !ghosts.empty() && a_intfc->OpenRecord(GHOST_RECORD, GHOST_VERSION)) {
			a_intfc->WriteRecordData(ghosts.data(), static_cast<std::uint32_t>(ghosts.size()));
		}
		// What we put NPCs in from a friend's report (a settler's store), taken off again after a load of this save (Rolls).
		if (const auto vendors = Rolls::SaveVendorRecord(); !vendors.empty() && a_intfc->OpenRecord(VENDOR_RECORD, VENDOR_VERSION)) {
			a_intfc->WriteRecordData(vendors.data(), static_cast<std::uint32_t>(vendors.size()));
		}
		// The friends' rewards our game judged (QuestRewards): a game restarted with this save knows them when they are sent again.
		WriteShared(a_intfc, REWARD_RECORD, REWARD_VERSION, QuestRewards::SaveRecord());
		// The scripts of friends' stages this save keeps running with their calls on our player left out (StoryNatives): so they stay.
		if (const auto story = StoryNatives::SaveRecord(); !story.empty() && a_intfc->OpenRecord(STORY_RECORD, STORY_VERSION)) {
			a_intfc->WriteRecordData(story.data(), static_cast<std::uint32_t>(story.size()));
		}
		if (const auto starts = StoryHandOver::SaveRecord(); !starts.empty() && a_intfc->OpenRecord(STARTS_RECORD, STARTS_VERSION)) {
			a_intfc->WriteRecordData(starts.data(), static_cast<std::uint32_t>(starts.size()));
		}
		// A companion's new body under way in this game (QuestSync's NewBody: a few seconds, in a game that mirrors her quest):
		// the game that loads this save carries it on from the step it is in.
		if (const auto body = QuestSync::SaveBodyRecord(); !body.empty() && a_intfc->OpenRecord(BODY_RECORD, BODY_VERSION)) {
			a_intfc->WriteRecordData(body.data(), static_cast<std::uint32_t>(body.size()));
		}
		if (const auto back = Session::SaveBackRecord(); !back.empty() && a_intfc->OpenRecord(BACK_RECORD, BACK_VERSION)) {
			a_intfc->WriteRecordData(back.data(), static_cast<std::uint32_t>(back.size()));
		}
		// The host's weather, should this save hold it forced after all (WorldClock::BeforeSave unforces it): let go after its load.
		if (const auto weather = WorldClock::SaveRecord(); !weather.empty() && a_intfc->OpenRecord(WEATHER_RECORD, WEATHER_VERSION)) {
			a_intfc->WriteRecordData(weather.data(), static_cast<std::uint32_t>(weather.size()));
		}
		SaveHistory::Saved();
	}

	void OnGameLoaded(const F4SE::SerializationInterface* a_intfc)
	{
		const SaveHistory::ToOurs toOurs = [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); };
		std::uint32_t type = 0;
		std::uint32_t version = 0;
		std::uint32_t length = 0;
		while (a_intfc->GetNextRecordInfo(type, version, length)) {
			if (type == POINT_RECORD || type == DROP_RECORD || type == WORLD_RECORD || type == STORAGE_RECORD || type == STASH_RECORD || type == REWARD_RECORD) {
				std::vector<std::uint8_t> bytes(length <= SHARED_MAX_LENGTH ? length : 0);
				bytes.resize(bytes.empty() ? 0 : a_intfc->ReadRecordData(bytes.data(), length));
				if (bytes.size() != length) {
					bytes.clear();  // read as an unreadable one
				}
				if (ReadShared(type, version, bytes, toOurs)) {
					SaveHistory::Holds(type, version, bytes);
				}
			} else if (type == KEPT_RECORD && version == KEPT_VERSION && length <= KEPT_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					RemotePlayers::LoadRecord(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == RADIANT_RECORD && version == RADIANT_VERSION && length <= RADIANT_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					RadiantSync::LoadRecord(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == LOAN_RECORD && version >= 1 && version <= LOAN_VERSION && length <= LOAN_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					FrameLoans::LoadRecord(bytes, version, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == LOOKS_RECORD && version == LOOKS_VERSION && length <= LOOKS_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					LooksMenu::LoadRecord(bytes);
				}
			} else if (type == RESOURCE_RECORD && version == RESOURCE_VERSION && length <= RESOURCE_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					WorkshopSync::LoadResourceRecord(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == COPIES_RECORD && version == COPIES_VERSION && length <= COPIES_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					WorkshopSync::LoadCopiesRecord(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == SUITS_RECORD && version == SUITS_VERSION && length <= SuitBook::MAX_RECORD) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					ParkedSuits::LoadRecord(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == SUIT_TIMES_RECORD && version == SUIT_TIMES_VERSION && length <= SuitBook::MAX_TIMES_RECORD) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					ParkedSuits::LoadTimes(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == GHOST_RECORD && version == GHOST_VERSION && length <= GHOST_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					WeaponFire::LoadGhostRecord(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == VENDOR_RECORD && version == VENDOR_VERSION && length <= VENDOR_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					Rolls::LoadVendorRecord(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == STORY_RECORD && version == STORY_VERSION && length <= STORY_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					StoryNatives::LoadRecord(version, bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == STARTS_RECORD && version == STARTS_VERSION && length <= STARTS_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					StoryHandOver::LoadRecord(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == BODY_RECORD && version == BODY_VERSION && length <= BODY_MAX_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					QuestSync::LoadBodyRecord(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			} else if (type == BACK_RECORD && version == BACK_VERSION && length == SessionBack::World::LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					Session::LoadBackRecord(bytes);
				}
			} else if (type == WEATHER_RECORD && version == WEATHER_VERSION && length == WEATHER_LENGTH) {
				std::vector<std::uint8_t> bytes(length);
				if (a_intfc->ReadRecordData(bytes.data(), length) == length) {
					WorldClock::LoadRecord(bytes, [&](std::uint32_t a_id) { return a_intfc->ResolveFormID(a_id); });
				}
			}
		}
		SaveHistory::Read(toOurs);
	}

	void OnRevert(const F4SE::SerializationInterface*)
	{
		SaveHistory::Begin();
		WorldSync::RevertResyncPoint();
		Drops::RevertRecord();
		RadiantSync::RevertRecord();
		RemotePlayers::RevertRecord();
		LooksMenu::RevertRecord();
		Storage::RevertRecord();
		FrameLoans::RevertRecord();
		WeaponFire::RevertGhostRecord();
		ParkedSuits::RevertRecord();
		WorkshopSync::RevertResourceRecord();
		WorkshopSync::RevertCopiesRecord();
		QuestRewards::RevertRecord();
		Rolls::RevertVendorRecord();
		QuestSync::RevertBodyRecord();
		WorldClock::RevertRecord();
		StoryNatives::RevertRecord();
		StoryHandOver::RevertRecord();
		Session::RevertBackRecord();
	}

	// bRunInBackground: while a session runs or is under way, or with the developer channel on, the game runs on while its
	// window is not focused (its own bAlwaysActive), or a player who alt-tabbed stood still for friends, with the NPCs
	// their game runs, and a host or join started from the main menu waited for the window. Otherwise the setting is back
	// as the player's ini has it (see Background). Looked at once a frame; InputGate keeps input out while unfocused.
	Background::Switch background;

	RE::Setting* AlwaysActive()
	{
		static RE::Setting* const found = [] {
			const auto prefs = RE::INIPrefSettingCollection::GetSingleton();
			const auto inPrefs = prefs ? prefs->GetSetting("bAlwaysActive:General") : nullptr;
			const auto setting = inPrefs ? inPrefs : RE::GetINISetting("bAlwaysActive:General");
			if (!setting || setting->GetType() != RE::Setting::SETTING_TYPE::kBinary) {
				REX::WARN("Config: the game's bAlwaysActive setting was not found; the game pauses while it is not focused");
				return static_cast<RE::Setting*>(nullptr);
			}
			REX::INFO("Config: the game's bAlwaysActive is in its {} settings, {} now", inPrefs ? "Prefs ini" : "ini", setting->GetBinary());
			return setting;
		}();
		return found;
	}

	// Hosting, or joined to someone's.
	bool InSession()
	{
		const auto status = Session::GetStatus();
		return status.hosting || status.link == Session::Status::Link::kJoined;
	}

	void RunInBackground()
	{
		const auto setting = AlwaysActive();
		if (!setting) {
			return;
		}
		const auto status = Session::GetStatus();
		const auto reason = Background::RunOn({
			.session = status.hosting || status.link == Session::Status::Link::kJoined,
			// From the moment a host or join starts, not once it is up: the load before it would stop behind another window.
			.underWay = status.link != Session::Status::Link::kNone || status.hostWaiting,
			.devChannel = Config::Get().devChannel,
		});
		const bool enabled = Config::Get().runInBackground;
		const bool force = enabled && reason != Background::Reason::kNone;
		if (const auto value = background.Update(enabled, force, setting->GetBinary())) {
			setting->SetBinary(*value);
			// Said by why it changed, not by the value: the player's own setting put back can be on too.
			if (force) {
				REX::INFO("Config: {}, the game runs on while it is not focused (bRunInBackground)", Background::Describe(reason));
			} else {
				REX::INFO("Config: {}, the game's bAlwaysActive is back as the player had it ({})", enabled ? Background::Describe(reason) : "bRunInBackground off",
					*value ? "on" : "off");
			}
		}
	}

	// Running on unfocused, the game must not read the mouse, keys or pad meant for another window (see InputGate).
	// Main thread only: the game polls its devices there.
	InputGate::Gate inputGate;
	constexpr std::uint32_t INPUT_GATE_LOGGED = 3;  // the first few closes and opens go to the log
	std::uint32_t           inputGateLogged = 0;

	bool MouseButtonDown()
	{
		// VK_LBUTTON, VK_RBUTTON, VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2
		for (const int vk : { 0x01, 0x02, 0x04, 0x05, 0x06 }) {
			if ((GetAsyncKeyState(vk) & 0x8000) != 0) {
				return true;
			}
		}
		return false;
	}

	void GateInput()
	{
		const auto input = RE::BSInputDeviceManager::GetSingleton();
		const auto setting = AlwaysActive();
		if (!input || !setting) {
			return;
		}
		const bool enabled = setting->GetBinary();
		// Off, the window matters only while the gate is closed (see InputGate::Gate::Frame), or to the dev channel's pad.
		const bool pad = VirtualPad::Plugged();
		const bool front = (enabled || pad || inputGate.Now() != InputGate::Gate::State::kOpen) ? Hotkeys::GameInFront() : true;
		const auto step = inputGate.Frame(enabled, front, front && enabled && MouseButtonDown());
		if (step.polling) {
			input->pollingEnabled = *step.polling;
		}
		if (step.clear) {
			for (const auto device : input->devices) {
				if (device) {
					device->ClearInputState();
				}
			}
		}
		VirtualPad::GateFrame(*input, front);  // the dev channel's pad goes on being read in the background, alone
		if ((step.closed || step.opened) && inputGateLogged < INPUT_GATE_LOGGED * 2) {
			++inputGateLogged;
			REX::INFO("Input: {}", step.closed ? "the game's window is not in front: no input reaches the game until it is (it runs on)" :
			                                     std::format("the game's window is in front: input goes to the game again ({})", inputGate.Describe()));
		}
	}

	// The text an F4SE message carries: a save's name, or the file path of the save a load reads; empty with none.
	std::string_view MessageText(const F4SE::MessagingInterface::Message* a_msg)
	{
		constexpr std::uint32_t LONGEST = 4096;  // more is no name
		if (!a_msg->data || a_msg->dataLen == 0 || a_msg->dataLen > LONGEST) {
			return {};
		}
		return { static_cast<const char*>(a_msg->data), a_msg->dataLen };
	}

	void OnF4SEMessage(F4SE::MessagingInterface::Message* a_msg)
	{
		switch (a_msg->type) {
		case F4SE::MessagingInterface::kGameDataReady:
			FastLoad::Install();  // checks bFastLoading itself, per loading screen
			OpenMenus::Install();  // which menus are open, for everything that asks: the UI itself is never asked
			if (Config::Get().devChannel) {
				MenuWatch::Install();  // for the stress loop's menu checks (the menus dev command)
			}
			UiPanel::Register();  // the multiplayer menu of our own, before the main menu can open it
			UiDevHud::Register();
			UiTalkHud::Register();
			UiPingHud::Register();
			Hud::Install();  // the loading screen watcher, for the frame and the hang watch too
			EngineCheck::Install(EngineIds::Feature::kExitMusic, &ExitMusic::Install);  // quitting crashed in the cells' music check after the region state was gone
			EngineCheck::Install(EngineIds::Feature::kExitTexture, &ExitTexture::Install);  // and in the game's exit handlers, on a texture handle the texture database outlived
			// Quitting ended the server thread without its last save (up to 15 s of kills and loot lost each time).
			ShutdownStage::Install([] {
				ExitMusic::AtShutdown();
				shutdownStage = true;  // first: a frame message the engine dispatches from here on runs nothing
				QuestClassifierGame::Stop();  // its worker reads scripts no more: waited for, before the game's loaders go
				ExitTexture::AtShutdown();  // before the session's: the Pip-Boy light's texture let go while the texture database is surely there
				try {
					Session::Shutdown();
				} catch (const std::exception& e) {
					REX::ERROR("Session: shutting down: {}", e.what());
				}
				ExitAnimation::AtShutdown();  // last: ending the session can still move an animation
			});
			CrashWatch::OnDataReady();  // every plugin is in now: which crash logger is loaded, and whether one took the filter
			CallGuardSetup::LookForHooks("game data ready");  // and which of them hooks a function the call guard guards
			RollHook::OnDataReady();  // before any session: the plugins' names key every roll
			EnableParents::OnDataReady();  // before any save: which references are off as their plugins have them
			SettlementGoals::OnDataReady();  // before any save: the targets as the plugins have them
			Downed::OnDataReady();  // a Stimpak's test for a companion is not to take our player for one
			QuestClassifierGame::OnDataReady();  // shadow mode (bQuestClassifierShadow): only counts the quests with scripts bound yet
			Session::Initialize();
			gameDataReady = true;
			REX::INFO("Game data ready");
			HangWatch::Start();
			BugReport::OnDataReady();  // a crash or hang of the launch before gets its bug report once Steam is up (Frame)
			StartFrameWatch();
			break;
		case F4SE::MessagingInterface::kPreLoadGame:
			// Which save is loaded (a death loads the newest one): the line a report of "an old save" is read by.
			AutoSave::OnPreLoad(MessageText(a_msg));
			SaveHistory::OnBeforeLoad(MessageText(a_msg));
			BeginSaveOrLoad(HangWatch::Phase::kLoad);  // the HUD holds from here too: it is torn down before the loading screen's event comes
			// Guarded like the save's below: an exception must not leave the message handler and crash the game in the middle
			// of the load; each step is caught on its own, so one that fails does not stop the others.
			try {
				RunBeforeSaveOrLoad(
					[name = std::string{ MessageText(a_msg) }] {
						const auto step = [](std::string_view a_what, auto&& a_work) {
							try {
								a_work();
							} catch (const std::exception& e) {
								REX::ERROR("Frame: before the load, {}: {}", a_what, e.what());
							} catch (...) {
								REX::ERROR("Frame: before the load, {}: an unknown exception", a_what);
							}
						};
						step("the kept ones", [] { SaveGuard::TakeLeftFlagsOff(); });  // first: a flag a save left must be off before DespawnAll hands anything to the load
						step("the friend bot", [] { FriendBot::BeforeSaveOrLoad(); });  // the player let go of: no load runs with it AI-driven
						step("the shields", [] { WeaponFire::BeforeLoad(); });  // first: the shields Session ends below would send setghost 0 into the load
						step("the waived prices", [] { QuestSync::BeforeLoad(); });  // a waived price is put back before the load can run frames that would set it to 0
						step("the binding", [&name] { Session::OnBeforeLoad(name); });
						step("the session", [] { Session::OnBeforeSaveOrLoad(true); });
						step("the lent frames", [] { FrameLoans::BeforeLoad(); });  // the extra data of the pieces we lent is let go while the old world is still there
						step("Havok", [] { HavokGuard::BeforeSaveOrLoad(); });  // a reset under way is ended (enabled) before the load
						step("the item work", [] { Equipment::BeforeLoad(); });  // each actor settles again after the load before item work
						step("the faces", [] { Face::ForgetCopies(); });  // the load sets runtime form IDs back: a mark could name another NPC
						step("the inert shots", [] { InertShots::BeforeLoad(); });  // after DespawnAll: every inert shot in flight is handed to the load, which frees it
						step("the strays", [] { SaveGuard::BeforeLoad(); });  // after DespawnAll (OnBeforeSaveOrLoad): what of ours is on its way out as the load comes
						step("the frame copies", [] { RemotePlayers::BeforeLoad(); });  // after DespawnAll too: who was being sent out of a friend's frame copy is forgotten
						step("the lit copies", [] { WorkshopSync::BeforeLoad(); });  // before the load's threads make its lights (LightPoweredHook)
						step("the radio", [] { Radio::BeforeLoad(); });  // what is held of a station is the old world's
					},
					"load");
			} catch (const std::exception& e) {
				// The work an earlier message handed over, run first (SaveLoadHold::Hold::RunNow), threw.
				REX::ERROR("Frame: before the load: {}", e.what());
			} catch (...) {
				REX::ERROR("Frame: before the load: an unknown exception");
			}
			break;
		case F4SE::MessagingInterface::kPreSaveGame:
			AutoSave::OnPreSave(MessageText(a_msg));  // which save, and whether it is one the mod asked for
			BeginSaveOrLoad(HangWatch::Phase::kSave);
			// Remote players' actors must never be written into a save. A save made before the first frame
			// after a load runs that load's own work first (RunAfterLoad), or the stand-ins it took out
			// would be the ones from before the load.
			// An exception must not go on into the engine's save, which would crash the game and lose the save; each
			// step is caught on its own (and each of the session's, Session::OnBeforeSaveOrLoad), so one that fails does not
			// leave the others' objects in the save.
			try {
				RunBeforeSaveOrLoad(
					[name = std::string{ MessageText(a_msg) }] {
						// Every reference the work reads by id or handle (SaveGuard::LookUp, HoldForWork) is held until it ends: run on the
						// save's own thread (the main thread did not come in 2 s), the main thread unloading cells beside it frees none of them
						// under a reader. Let go of at the end on the main thread, or handed to it.
						const SaveGuard::SaveWork work;
						const auto step = [](std::string_view a_what, auto&& a_work) {
							try {
								a_work();
							} catch (const std::exception& e) {
								REX::ERROR("Frame: before the save, {}: {}", a_what, e.what());
							} catch (...) {
								REX::ERROR("Frame: before the save, {}: an unknown exception", a_what);
							}
						};
						step("the settlements' numbers", [] { WorkshopSync::BeforeSaveResources(); });  // first, on its own: no friend's piece's worth is saved on our workbenches
						step("the kept ones", [] { SaveGuard::SaveBegins(); });  // before the session's: a flag an earlier save left (its end never told) comes off
						step("the friend bot", [] { FriendBot::BeforeSaveOrLoad(); });  // no save holds an AI-driven player or a package made at run time
						step("the unworn loans", [] { FrameLoans::EndUnwornBeforeSave(); });  // before the rest: an unworn loan's copy and kit go with it, before Spawns discards copies
						step("the settlement attacks", [] { SettlementAttacks::BeforeSave(); });  // no save holds a run of the host's attack that rolls damage in ours
						step("the stores' chests", [] { StoreLinks::BeforeSave(); });  // before Spawns discards copies: no save holds a friend's store's links
						step("the session", [&name] { Session::OnBeforeSaveOrLoad(false, name); });
						step("the loans", [] { FrameLoans::BeforeSave(); });  // after Spawns kept the frame our player wears on loan: what this save's LOAN record holds
						step("the ghosts", [] { WeaponFire::HideGhostsFromSave(); });  // after the shields end there: a ghost against a friend's explosion is never saved
						step("Havok", [] { HavokGuard::BeforeSaveOrLoad(); });  // a reference reset a moment ago is saved on, as it was
						step("the inert shots", [] { InertShots::BeforeSave(); });  // no inert shot, whose base exists at runtime only, is written into the save
						step("the strays", [] { SaveGuard::BeforeSave(); });
						step("the frame copies", [] { RemotePlayers::BeforeSave(); });  // after DespawnAll: the copies kept with their wearers are what a load of this save waits on
						step("the workshops", [] { WorkshopSync::BeforeSave(); });  // no power grid saved names a friend's piece
						step("the weather", [] { WorldClock::BeforeSave(); });  // the host's weather is saved shown but not forced
					},
					"save");
			} catch (const std::exception& e) {
				// The work an earlier message handed over, run first (SaveLoadHold::Hold::RunNow), threw.
				REX::ERROR("Frame: before the save: {}", e.what());
			} catch (...) {
				REX::ERROR("Frame: before the save: an unknown exception");
			}
			break;
		case F4SE::MessagingInterface::kPostSaveGame:
			AutoSave::OnPostSave(MessageText(a_msg));
			// What stayed in the world through the save (friends' stand-ins and their copies) loses the engine's temporary flag
			// before anything else runs: it is written. (A save's messages come on the main thread; posted otherwise, and the next
			// frame's SaveGuard::Frame would take it off in any case.)
			try {
				if (OnMainThread()) {
					SaveGuard::AfterSave();
				} else {
					MainThread::Post([] { SaveGuard::AfterSave(); });
				}
			} catch (...) {
				REX::ERROR("Frame: after the save, the kept ones: an exception");
			}
			// Our own settlers put away at the host's settlements, saved standing, are put away again: at once, as the kept ones.
			try {
				WorkshopSync::AfterSaveSettlers();
			} catch (...) {
				REX::ERROR("Frame: after the save, the settlers put away: an exception");
			}
			// The copies of friends' powered pieces, shown unpowered for the save, run again (whatever the game's state: the
			// pre-save step hushed them, and no later message may come).
			MainThread::Post([] { WorkshopSync::AfterSave(); });
			// The host's weather, unforced for the save, forced again before the sky's next update can change it.
			try {
				if (OnMainThread()) {
					WorldClock::AfterSave();
				} else {
					MainThread::Post([] { WorldClock::AfterSave(); });
				}
			} catch (...) {
				REX::ERROR("Frame: after the save, the weather: an exception");
			}
			if (gameDataReady) {
				// A downed player's flags, cleared for the save, go back on before the engine's next update can stand them up.
				// (WeaponFire::AfterSave waits for the next frame: no console command is sent from the save's own message.)
				if (OnMainThread()) {
					Downed::OnAfterSave();
					CreatureKills::AfterSave();  // a kill the save kept waiting is done
				} else {
					MainThread::Post([] {
						Downed::OnAfterSave();
						CreatureKills::AfterSave();
					});
				}
			}
			EndSaveOrLoad(SaveLoadHold::Global().Newest(), "save");
			break;
		case F4SE::MessagingInterface::kPostLoadGame:
		case F4SE::MessagingInterface::kNewGame:
			ConsoleQueue::OnLoadEnded();  // first: what a console load's walk still holds for the world before is dropped (ConsoleHold.h)
			RunAfterLoad([loaded = a_msg->type == F4SE::MessagingInterface::kPostLoadGame, hold = SaveLoadHold::Global().Newest()] {
				// An exception must not keep the hold from ending.
				try {
					if (gameDataReady) {
						if (loaded) {
							SaveGuard::AfterLoad();
							SaveHistory::AfterLoad([](const RecordHistory::Record& a_record, const SaveHistory::ToOurs& a_toOurs) { ReadShared(a_record.type, a_record.version, a_record.bytes, a_toOurs); });
						} else {
							SaveGuard::NewGame();
						}
						Session::OnGameLoaded(!loaded);
						WorldClock::AfterLoad();  // after the session's: a lock of ours the save held goes, unless the session wants it
						Hud::OnGameLoaded();
						Startup::TellExperimental();  // once a launch, on a game version the mod is not tested in
						QuestClassifierGame::OnGameLoaded();
						HavokGuard::OnGameLoaded();
						SyncAnimMark::OnGameStart();  // a save made with the player stuck in no synced animation loads stuck
						MemoryLounger::OnGameStart();  // ... or one left without controls by a memory's lounger (LoungerRescue.h)
					}
				} catch (const std::exception& e) {
					REX::ERROR("Frame: after the load: {}", e.what());
				}
				// On its own, after the rest: should a step above have thrown before the workshops' own, the load's block on
				// friends' pieces' worth on our workbenches still ends with the load.
				try {
					WorkshopSync::AfterLoadWork(!loaded);
				} catch (...) {
					REX::ERROR("Frame: after the load, the settlements' numbers: an exception");
				}
				EndSaveOrLoad(hold, "load");
			});
			break;
		default:
			break;
		}
	}

	// Whether this call starts a new drawn frame. The F4SE permanent task runs twice per drawn frame, on
	// the game's job threads (measured: dev command "frames"), at uneven moments: stand-ins sampled at
	// either call showed a different moment of their path each frame (a visible jitter), and frame times
	// came out halved. Game work runs once per drawn frame, or after FRAME_FALLBACK without one (a
	// loading screen may not count frames, and the connection must still be served).
	constexpr auto                     FRAME_FALLBACK = std::chrono::milliseconds(50);
	std::atomic<std::uint32_t>         lastDrawnFrame{ ~0u };
	std::chrono::steady_clock::time_point lastWork{};

	bool NewFrame(std::chrono::steady_clock::time_point a_now)
	{
		const auto state = RE::BSGraphics::State::GetSingleton();
		const auto drawn = state ? state->frameCount : 0u;
		const bool counted = state && lastDrawnFrame.exchange(drawn) != drawn;
		if (!counted && a_now - lastWork < FRAME_FALLBACK) {
			return false;
		}
		lastWork = a_now;
		return true;
	}

	// Work queued for the main thread (dev channel commands, and work other threads hand over: MainThread::Post). Nothing
	// is ever dropped (a save's work is among it); past POSTED_WARN_AT waiting it is said once, and the most ever waiting
	// is in net status (postedMost): frames that don't take it (no window hooked) would let it grow.
	constexpr std::size_t              POSTED_WARN_AT = 1024;
	std::mutex                         postedLock;
	std::vector<std::function<void()>> posted;
	std::size_t                        postedMost = 0;  // under postedLock
	std::atomic<bool>                  postedWarned{ false };

	// The frame watch's view of the chain (FrameWatch.h): when each link last ran, and how the last frame
	// message ended. Stamped where each runs, read by the watch's thread.
	std::atomic<std::chrono::steady_clock::time_point> taskAt{};        // the F4SE task (OnFrame)
	std::atomic<std::chrono::steady_clock::time_point> dispatchedAt{};  // the window procedure got a frame message
	std::atomic<std::chrono::steady_clock::time_point> workedAt{};      // a frame's game work ran (RunFrame)
	std::atomic<FrameWatch::Outcome>                   lastOutcome{ FrameWatch::Outcome::kNone };

	// One part of the frame under a guard of its own, timed as a_name (a string literal): one that throws is logged, and the
	// parts after it still run. Each call has a watch of its own, as each lambda has a type of its own.
	template <class Work>
	void RunPart(const char* a_name, Work a_work)
	{
		static const Perf::Part part = Perf::Named(a_name);
		static PartGuard::Watch watch;
		PartGuard::Run(
			watch, std::chrono::steady_clock::now(),
			[&] {
				const Perf::Scope timed{ part };
				a_work();
			},
			[&](std::string_view a_what, std::uint32_t a_failures) {
				REX::ERROR("Frame: {} failed ({} so far); the other parts go on: {}", a_name, a_failures, a_what);
			});
	}

	// The game's work for one frame. Returns how it ended, for the frame watch.
	FrameWatch::Outcome RunFrame(bool a_onMain)
	{
		// What a save or load handed over (RunBeforeSaveOrLoad, RunAfterLoad) comes first, held or not.
		auto& hold = SaveLoadHold::Global();
		hold.RunPosted();
		// A loading screen is up. The engine may pump window messages from inside its load code, and game
		// work must not run in the middle of that; it waits for the load to finish.
		if (a_onMain && Hud::LoadingScreenUp()) {
			return FrameWatch::Outcome::kLoadingScreen;
		}
		// Entered under the hold's lock: a load that begins from here on waits for this frame to finish.
		const SaveLoadHold::Frame frame{ hold, std::chrono::steady_clock::now() };
		if (!frame) {
			return FrameWatch::Outcome::kHeld;  // a save or load is under way (counted, and logged after it)
		}
		workedAt = std::chrono::steady_clock::now();
		// Before any of our frame work (Drops, Gifts, RackDisplays...): the temporary flag a save left on what stayed in the world
		// through it, its end never told, comes off (none is left, normally).
		try {
			SaveGuard::TakeLeftFlagsOff();
		} catch (...) {
			REX::ERROR("Frame: the kept ones' flags: an exception");
		}
		CountFrameThread();
		// Our work's cost per frame, part by part (the dev channel's `perf`): on the main thread only, as a frame there is one
		// of the game's.
		std::optional<Perf::Frame> perfFrame;
		if (a_onMain) {
			perfFrame.emplace();
		}
		std::vector<std::function<void()>> work;
		{
			std::scoped_lock l{ postedLock };
			work.swap(posted);
		}
		for (auto& fn : work) {
			RunPart("Posted", [&] { fn(); });  // each on its own: one that throws leaves the others' work to do
		}
		const auto now = std::chrono::steady_clock::now();
		FrameStats::Global().Frame(now);
		if (gameDataReady) {
			RunPart("GameClock", [] { GameClock::Frame(); });  // the world's time this frame, for the sync work below (CopyWatch, WeaponFire)
			RunPart("DevCommands", [] { DevCommands::Frame(); });
			RunPart("Session", [] { Session::Frame(); });  // its parts are guarded and timed inside it
			RunPart("Background", [] { RunInBackground(); });
			if (a_onMain) {
				RunPart("Input", [] {
					GateInput();
					SyncAnimMark::Frame();  // a game that starts with the player marked as in a synced animation gets no input
					MemoryLounger::Frame();  // a press on a memory's lounger that took the controls and never seated the player
					BenchWatch::Frame();  // an E at a crafting bench, until its menu opens or what ended the way in is said (GitHub #816)
				});
				RunPart("UiDevHud", [] { UiDevHud::Frame(); });
				RunPart("UiTalkHud", [] { UiTalkHud::Frame(); });
				RunPart("UiPingHud", [] { UiPingHud::Frame(); });
			}
			RunPart("RealTime", [] { RealTime::Frame(InSession()); });
			RunPart("HavokGuard", [] { HavokGuard::Frame(); });
			RunPart("QuestWatch", [] { QuestWatch::Frame(); });  // the actors of a few quests, logged as they go missing or come back (GitHub #865)
			RunPart("EngineTrace", [] { EngineTrace::Frame(); });  // the engine trace's line while it records, and its players filter's list (dev and rig only)
			RunPart("InertShots", [] { InertShots::Frame(); });  // inert shots that are stale or in a cell no longer attached are ended
			RunPart("Menu", [] { UiPages::Frame(); });  // after Session: a button's action sees this frame's connection state
			RunPart("BugReport", [] { BugReport::Frame(); });  // once, after start-up: an earlier launch's crash or hang that has no bug report yet
		}
		return FrameWatch::Outcome::kWorked;
	}

	// The game work runs on the game's main thread, between frames, where the engine runs gameplay
	// itself. The F4SE task runs on the game's job threads, beside the main thread: reading the actor
	// lists from there raced the engine unloading actors (a crash leaving Red Rocket). So the task only
	// asks: once per drawn frame it posts a message to the game's window, and the window procedure, which
	// Windows runs on the thread that made the window (WinMain's), does the work.
	constexpr int            GWLP_WNDPROC = -4;
	constexpr auto           REPOST_AFTER = std::chrono::seconds(2);  // a message that got lost (it shouldn't)
	constexpr std::uintptr_t WAKE = 1;                                // the message's wparam: only a save's or load's work
	std::atomic<void*>         gameWindow{ nullptr };                   // also read by a load's thread (WakeMainThread)
	std::atomic<std::intptr_t> originalWndProc{ 0 };                   // the frame watch may hook a new window (CheckWindow)
	unsigned int               frameMessage = 0;
	std::atomic<bool>          windowFailed{ false };                 // read by net status (MainThread::HookState)
	bool                       inFrame = false;  // main thread only: an engine call can pump messages inside ours
	bool                       quitSeen = false;  // main thread only: a message came after the game began quitting (logged once)
	NestedPump::Check          pumpCheck = NestedPump::Check::kUnknown;  // main thread only
	std::atomic<bool>          framePosted{ false };
	std::atomic<std::chrono::steady_clock::time_point> postedAt{};  // the task's job threads, and the frame watch

	// Has the main thread do what a save or load handed over (and only that) now: the frame task may not
	// run while the engine loads.
	void WakeMainThread()
	{
		if (const auto window = gameWindow.load()) {
			PostMessageW(window, frameMessage, WAKE, 0);
		}
	}

	// The code of the function at a_address, from the game's unwind table (none when it has no entry, or a_address is
	// not where its entry begins).
	NestedPump::Range FunctionAt(std::uintptr_t a_address)
	{
		struct RuntimeFunction
		{
			std::uint32_t begin;
			std::uint32_t end;
			std::uint32_t unwind;
		};
		std::uint64_t base = 0;
		const auto    entry = static_cast<const RuntimeFunction*>(RtlLookupFunctionEntry(a_address, &base, nullptr));
		if (!entry || base + entry->begin != a_address) {
			return {};
		}
		return { base + entry->begin, base + entry->end };
	}

	// Where on the main thread's stack our frame message is being dispatched from (see NestedPump), by Address Library
	// ID (1.11.240): PositionPlayerJob::Run (+C3B030), the engine's pump while it moves the player; the game's message
	// loop, Main::Run_WindowsMessageLoop (+C336B0), and Main::Run (+C314F0), which calls it.
	NestedPump::Seen WhereDispatched()
	{
		// A function this runtime has no address for is no range: the check then finds neither and puts no frame off.
		const auto functionAt = [](const REL::ID& a_id) { return FunctionAt(Runtime::TryAddress(a_id).value_or(0)); };
		static const NestedPump::Range pump = functionAt(REL::ID{ 0, 0, 2228998 });
		static const std::array<NestedPump::Range, 2> outer{ functionAt(REL::ID{ 847266, 2228915, 2228915 }), functionAt(REL::ID{ 1125396, 2718225, 4484191 }) };
		void*      frames[48];
		const auto count = RtlCaptureStackBackTrace(1, static_cast<unsigned long>(std::size(frames)), frames, nullptr);
		std::array<std::uintptr_t, std::size(frames)> addresses{};
		for (unsigned short i = 0; i < count; ++i) {
			addresses[i] = reinterpret_cast<std::uintptr_t>(frames[i]);
		}
		const auto seen = NestedPump::Classify(std::span{ addresses.data(), count }, pump, outer);
		if (NestedPump::Decide(pumpCheck, seen)) {
			if (pumpCheck == NestedPump::Check::kOk) {
				REX::INFO("Frame: the stack check finds the game's message loop; frame messages inside the engine's own pump are put off");
			} else {
				REX::WARN("Frame: the stack check finds neither the game's message loop nor the engine's pump ({} frames); no frame is put off", count);
			}
			std::scoped_lock l{ frameThreadsLock };
			frameThreads.pumpCheck = pumpCheck;
		}
		return seen;
	}

	// What the window procedure calls for our message (see NestedPump::Dispatch).
	struct WindowCalls
	{
		void             Taken() { framePosted = false; }  // the next drawn frame posts another
		bool             Quitting() { return ::Quitting(); }
		NestedPump::Seen Where() { return WhereDispatched(); }
		void             Posted() { SaveLoadHold::Global().RunPosted(); }
		void             Frame()
		{
			// The engine trace orders the engine's calls against our frame work (trace/Mark.h); one byte read when it isn't on.
			Trace::Mark(Trace::MarkId::kFrame, 0, 0);
			struct End
			{
				~End() { Trace::Mark(Trace::MarkId::kFrame, 0, 1); }
			} end;
			lastOutcome = RunFrame(true);
		}
		void             Deferred()
		{
			std::scoped_lock l{ frameThreadsLock };
			++frameThreads.deferred;
		}
	};

	std::intptr_t __stdcall WndProc(void* a_window, unsigned int a_msg, std::uintptr_t a_wparam, std::intptr_t a_lparam)
	{
		if (a_msg == frameMessage && frameMessage != 0) {
			const bool wake = a_wparam == WAKE;
			if (!wake) {
				dispatchedAt = std::chrono::steady_clock::now();
			}
			// An exception must never escape into the game's message loop, the stack check's included.
			try {
				WindowCalls calls;
				const auto  action = NestedPump::Dispatch(wake, inFrame, calls);
				if (!wake) {
					// How a frame message ended, for the frame watch (a frame that ran told RunFrame's own outcome).
					switch (action) {
					case NestedPump::Action::kSkip:
						lastOutcome = FrameWatch::Outcome::kSkipped;
						break;
					case NestedPump::Action::kDefer:
						lastOutcome = FrameWatch::Outcome::kDeferred;
						break;
					case NestedPump::Action::kQuit:
						lastOutcome = FrameWatch::Outcome::kQuit;
						break;
					default:
						break;
					}
				}
				if (action == NestedPump::Action::kQuit && !std::exchange(quitSeen, true)) {
					REX::INFO("Frame: the game is quitting; no more game work runs");
				}
			} catch (const std::exception& e) {
				REX::ERROR("Frame: {}", e.what());
			}
			return 0;
		}
		return CallWindowProcW(originalWndProc.load(std::memory_order_relaxed), a_window, a_msg, a_wparam, a_lparam);
	}

	bool HookWindow()
	{
		if (gameWindow.load() || windowFailed) {
			return gameWindow.load() != nullptr;
		}
		const auto main = RE::Main::GetSingleton();
		const auto window = main ? reinterpret_cast<void*>(main->hwnd) : nullptr;
		if (!window) {
			return false;  // not made yet
		}
		frameMessage = RegisterWindowMessageW(L"F4Multiplayer.Frame");
		// The original first: the main thread may call ours the moment it is in.
		originalWndProc = GetWindowLongPtrW(window, GWLP_WNDPROC);
		if (frameMessage == 0 || originalWndProc == 0) {
			windowFailed = true;
		} else if (const auto previous = SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<std::intptr_t>(&WndProc)); previous == 0) {
			windowFailed = true;
		} else {
			originalWndProc = previous;
			gameWindow = window;
		}
		if (windowFailed) {
			REX::ERROR("Frame: couldn't hook the game window; multiplayer is off this run");
		} else {
			REX::INFO("Frame: game work runs on the main thread");
			MainThread::Capture();
		}
		return gameWindow.load() != nullptr;
	}

	bool WindowFailed()
	{
		return windowFailed;
	}

	// The frame watch (FrameWatch.h), on a thread of its own from the game's data being ready until the
	// game quits. Once a second it reads where each link of the chain got to. A stop is reported after
	// WATCH_LIMITS.stall without game work while the game is alive (a loading screen, a save or a load
	// after longStall: they hold frames by design), with its cause and where the main thread is, and
	// again every `again` while it lasts. The F4SE task dead, or the window not getting our message, is
	// re-armed once a tick from then on: the watch posts the frame message itself, to the game's window
	// as it is now.
	constexpr auto               WATCH_TICK = std::chrono::seconds(1);
	constexpr FrameWatch::Limits WATCH_LIMITS{ .lately = 3s, .stall = 15s, .longStall = 120s, .again = 60s };

	// Posts the frame message in the task's place.
	void PostFrameFromWatch()
	{
		if (const auto window = gameWindow.load()) {
			postedAt = std::chrono::steady_clock::now();
			framePosted = true;
			PostMessageW(window, frameMessage, 0, 0);
		}
	}

	// Whether the game's window is still the one hooked, with our procedure on it. Should the engine make
	// a new window, our message would go to a procedure that is not ours; the new one is hooked here, from
	// the watch's thread (a window of our own process can be). What was found, for the log.
	std::string CheckWindow()
	{
		const auto main = RE::Main::GetSingleton();
		const auto window = main ? reinterpret_cast<void*>(main->hwnd) : nullptr;
		const auto hooked = gameWindow.load();
		if (window && window != hooked) {
			const auto previous = SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<std::intptr_t>(&WndProc));
			if (previous == 0) {
				return "the game's window is a new one, which couldn't be hooked";
			}
			originalWndProc = previous;
			gameWindow = window;
			return "the game's window is a new one; it is hooked from here on";
		}
		const auto proc = hooked ? GetWindowLongPtrW(hooked, GWLP_WNDPROC) : 0;
		return proc == reinterpret_cast<std::intptr_t>(&WndProc) ? "the window and its procedure are still ours" : "another procedure has been put on the window since ours";
	}

	std::uint32_t FramesDeferred()
	{
		std::scoped_lock l{ frameThreadsLock };
		return frameThreads.deferred;
	}

	// The stop's cause, for the report. a_window: what CheckWindow found, when the message is not dispatched.
	std::string ExplainStop(FrameWatch::Stop a_stop, std::string_view a_window)
	{
		using FrameWatch::Stop;
		const auto where = [] { return HangWatch::DescribeMainThread(gameWindow.load()); };
		switch (a_stop) {
		case Stop::kNoTask:
			// The task runs from the game's frame loop, so a main thread held anywhere in it (the engine's pump, moving
			// the player, in the hang of 2026-10-17) stops it first: where it is says why.
			return std::format("the F4SE task has not run, so nothing posts the frame message; the watch posts it once a second instead; the main thread is {}", where());
		case Stop::kNotDispatched:
			return std::format("frame messages are posted, but the window procedure never gets them ({}); the watch posts one once a second", a_window);
		case Stop::kInFrame:
			return std::format("the main thread is still inside a frame of ours (an engine call in it pumps messages); it is {}", where());
		case Stop::kDeferred:
			return std::format("every frame message is put off: the main thread is inside the engine's pump, moving the player ({} put off); it is {}", FramesDeferred(), where());
		case Stop::kLoadingScreen:
			return "a loading screen is up, as far as the plugin heard";
		case Stop::kHeld:
			return "a save or load is under way (the hold ends on its own at its limit)";
		default:
			return std::format("the window procedure ran a frame, yet no game work came of it; the main thread is {}", where());
		}
	}

	void RunFrameWatch()
	{
		FrameWatch::Watch watch{ WATCH_LIMITS };
		for (;;) {
			std::this_thread::sleep_for(WATCH_TICK);
			if (Quitting()) {
				return;
			}
			const auto               state = RE::BSGraphics::State::GetSingleton();
			const FrameWatch::Sample sample{
				.now = std::chrono::steady_clock::now(),
				.drawn = state ? state->frameCount : 0u,
				.quitting = false,
				.hooked = gameWindow.load() != nullptr,
				.loading = Hud::LoadingScreenUp(),  // under a lock (UiHold::Guard): safe from this thread
				.task = taskAt.load(),
				.dispatched = dispatchedAt.load(),
				.worked = workedAt.load(),
				.last = lastOutcome.load(),
			};
			// An exception must never end this thread (std::terminate would take the game with it).
			try {
				const auto result = watch.Tick(sample);
				const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(result.stalled).count();
				std::string window;
				if (result.past && FrameWatch::Rearmable(result.stop)) {
					if (result.stop == FrameWatch::Stop::kNotDispatched) {
						window = CheckWindow();
					}
					PostFrameFromWatch();
				}
				if (result.event == FrameWatch::Watch::Event::kStalled) {
					// With the main thread in the engine's pump, the texture wait's state too (TextureWait.h): what the job it
					// waits for is waiting on.
					const auto pump = TextureWait::DescribePump(gameWindow.load());
					REX::WARN("Frame watch: no game work has run for {} s while the game drew {} frame(s): {}{}{}", seconds, result.drawn, ExplainStop(result.stop, window),
						pump.empty() ? "" : "; ", pump);
				} else if (result.event == FrameWatch::Watch::Event::kResumed) {
					REX::INFO("Frame watch: game work runs again, after {} s", seconds);
				}
				// Fast loading's vsync comes back once a loading screen has been up for its limit, or at once when
				// the game is stuck under one (a stop past its limit while the game draws): from this thread, which
				// runs whatever holds the main thread (FastLoadCap.h).
				FastLoad::Tick(result.past, sample.loading);
				// The graphics driver taking the game's device away: logged once, before the crash with no plugin frame
				// that follows (GpuDevice.h).
				GpuWatch::Tick(Quitting);
			} catch (const std::exception& e) {
				REX::ERROR("Frame watch: {}", e.what());
			}
		}
	}

	void StartFrameWatch()
	{
		try {
			std::thread{ RunFrameWatch }.detach();
		} catch (const std::exception& e) {
			REX::ERROR("Frame watch: couldn't start ({})", e.what());
		}
	}

	// The F4SE permanent task (see NewFrame for when it runs).
	void OnFrame()
	{
		const auto now = std::chrono::steady_clock::now();
		taskAt = now;
		// The game is on its way out: nothing more is posted (the window may be gone), nor run here.
		if (gameDataReady && Quitting()) {
			return;
		}
		if (!NewFrame(now)) {
			return;
		}
		if (!HookWindow()) {
			// The window could not be hooked: nothing runs. Game work on this job thread raced the engine (reading the
			// actor lists crashed leaving Red Rocket), and what a save or load hands over would take the stand-ins out
			// beside a frame. The log said so once; net status says so too.
			if (windowFailed) {
				return;
			}
			RunFrame(false);  // no window yet: startup, which comes before the game's data is ready
			return;
		}
		if (!framePosted.exchange(true) || now - postedAt.load() > REPOST_AFTER) {
			postedAt = now;
			if (!PostMessageW(gameWindow.load(), frameMessage, 0, 0)) {
				framePosted = false;
			}
		}
	}
}

namespace MainThread
{
	void Post(std::function<void()> a_fn)
	{
		std::size_t waiting = 0;
		{
			std::scoped_lock l{ postedLock };
			posted.push_back(std::move(a_fn));
			waiting = posted.size();
			postedMost = (std::max)(postedMost, waiting);
		}
		if (waiting > POSTED_WARN_AT && !postedWarned.exchange(true)) {
			REX::WARN("MainThread: {} pieces of work wait for the main thread (frame hook {}); none is dropped", waiting, HookState());
		}
	}

	void RunPosted()
	{
		std::vector<std::function<void()>> work;
		{
			std::scoped_lock l{ postedLock };
			work.swap(posted);
		}
		for (auto& fn : work) {
			fn();
		}
	}

	std::size_t PostedMost()
	{
		std::scoped_lock l{ postedLock };
		return postedMost;
	}

	void Capture()
	{
		mainThreadChecked = true;  // the thread itself was taken at plugin load
	}

	void Assert(std::string_view a_where)
	{
		if (!mainThreadChecked || OnMainThread()) {
			return;
		}
		if (offThreadCalls++ == 0) {
			REX::ERROR("MainThread: {} ran off the main thread", a_where);
		}
	}

	std::uint32_t OffThread()
	{
		return offThreadCalls;
	}

	bool IsMain()
	{
		return OnMainThread();
	}

	const char* HookState()
	{
		return gameWindow.load() ? "hooked" : (windowFailed ? "failed" : "pending");
	}
}

namespace
{
	RuntimeSupport::Version ToSupport(const REL::Version& a_version)
	{
		return { a_version.major(), a_version.minor(), a_version.patch(), a_version.build() };
	}

	void OnFrame();  // the F4SE permanent task, above
}

F4SE_PLUGIN_LOAD(const F4SE::LoadInterface* a_f4se)
{
	mainThread = std::this_thread::get_id();  // first: the old game's core asks for it too (MainThread::IsMain)
	// Old Fallout 4, 1.10.163, with bExperimentalOldGame on: a small core of its own runs, and nothing below (OldGame.h).
	if (OldGame::Wanted(a_f4se)) {
		return OldGame::Load(a_f4se);
	}
	// A game the mod is not built for gets no further: it is told so in a log and a box of our own, and nothing touches
	// the game or the Address Library (Startup.h; the query, which an old-gen F4SE calls first, does the same).
	if (!Startup::GameAllowed(a_f4se)) {
		return false;
	}
	// Before F4SE::Init opens (and empties) the log: the last launches' logs are kept.
	const auto notKept = Log::RotateBeforeInit(a_f4se->GetSaveFolderName());
	// 1382 of 2048 bytes used: eighty-nine 14-byte call stubs, one per distinct hook (REL::Trampoline shares a stub between
	// calls to the same hook) (WorkshopSync::InstallNumbers' thirteen, one for each figure the
	// workshop bar asks for; WorkshopSync::InstallSettlers' four (the give-command and InstallTransfers' three);
	// WorkshopSync::InstallTaken's one (the workshop card's question of an owner) and InstallJobs' one (of a settler's job);
	// WorkshopSync::InstallBenchUse's two (the activate event and the workshop key's search);
	// WorkshopSync::InstallBenchDoor's call and jump share one (workshop mode's start);
	// TextureWait::Install's one call, LoadStart::Install's two door teleport calls share one, ConsoleQueue::Install's one, PlacePick::Install's one, Face::Install's six share one,
	// Equipment::InstallFrameUse's two, Equipment::InstallFrameGate's three share one (the container menu's item move), RollHook::Install's one, ItemRollHook::Install's forty-three calls share ten (the
	// random float, an inventory's start, a container's leveled entries, an outfit, death items, a leveled list, the two
	// levels and the player's level in a list's pick and its use-all branch), WorkshopSync::InstallCrafting's, InstallProduce's and InstallLights' one each,
	// WorkshopSync::InstallPicks' nineteen calls share fifteen (the pick test, the store test, the scrap button, the scrap key,
	// the move button, the menu's Accept, the menu's Store key, the scrap confirmation's Yes, the store box's Yes, the general
	// pick's run and filter, the wire pick's run and filter, and both picks' casts and hits), CombatReactions::Install's
	// two, EffectTasks::Install's one, PatrolSleep::Install's one, ExitInventory::Install's one, ExitAnimation::Install's one, KillBlasts::Install's two share one, Puppets::InstallMoveStep's one, Puppets::InstallControllerPlace's one,
	// SyncAnimProbe::Install's two share one, KillMoveSync::InstallXpHook's one, CreatureKills::Install's two,
	// CellEffects::Install's five calls share four (debris's two share one; an effect's attach, an explosion's strike and its reach one each),
	// FriendBlasts::Install's five share three (the explosion's targets' one call, and a hazard's NPCs' and its player's two each),
	// FriendBot::Install's two share one (dev channel only), AutoSave::Install's nine share five (the save gate, the three kinds of save it tells apart, and the exit save's name),
	// Storage::InstallGather's two share one,
	// VatsTargets::Install's four share one, BoneStrengths::Install's eight share three, Downed::Install's ten share one and its one more, Sneaking::Install's eight share four, EventTap::Install's two share one), HavokGuard::Install's
	// two detours (2 x 56), and
	// InertShots::Install's jump (a 14-byte branch stub and a 10-byte continuation) and its impact check's four calls (sharing one stub).
	// The engine trace (src/trace) takes none of it: its stubs are in 64 KB of its own near the game's code.
	F4SE::Init(a_f4se, { .trampoline = true, .trampolineSize = 2048 });
	Log::InstallScrubber();
	if (notKept) {
		REX::WARN("Log: could not keep the previous log ({}); it was overwritten", notKept.message());
	}

	REX::INFO("F4Multiplayer loaded");
	REX::INFO("Runtime: {} (F4SE {})", Runtime::Describe(), a_f4se->F4SEVersion());  // one DLL for every runtime (Runtime.h)
	if constexpr (sizeof(F4MP_BUILD_LABEL) > 1) {
		REX::INFO("F4Multiplayer build {}", F4MP_BUILD_LABEL);  // a release candidate names itself
	}
	// The game, F4SE, the Address Library file and Steam first: what a player's log is asked about first.
	const auto setup = Startup::LogFacts(a_f4se);
	Platform::LogStartup();  // Windows or Wine, and how the game was started (Steam, its overlay)

	Config::Load();
	Text::Load();
	// A missing or broken Address Library file turns the mod off with a box that names the file, before the first
	// REL::ID would close the game with CommonLib's own. Nothing of ours is installed yet (no handler, task or hook),
	// so F4SE may unload the plugin once the load says no.
	if (!Startup::Allowed(setup)) {
		return false;
	}
	CrashWatch::Install();  // a crash to desktop is written up before the game closes (CrashReport.h; bCrashReport)
	CallGuardSetup::Install();  // the mod's calls into Windows' network and timer functions are checked as they come back (CallGuard.h; bCallGuard)
	BugReport::Install();   // what of this PC the bug report takes out, read now (BugReport.h)
	Perf::StartTracy();  // a developer build with Tracy only (Perf.h)

	if (!F4SE::GetMessagingInterface()->RegisterListener(OnF4SEMessage)) {
		REX::ERROR("Failed to register F4SE message listener");
		return false;
	}

	// The frame's driver: F4SE's permanent task (F4SE 0.7, next-gen and the Anniversary update), or on old-gen's F4SE
	// 0.6, which has none, a thread of ours (FrameDriver.h). Chosen by F4SE's version, never by the task interface's
	// (RuntimeSupport::HasPermanentTasks): the thread never runs where the permanent task exists.
	if (RuntimeSupport::HasPermanentTasks(ToSupport(a_f4se->F4SEVersion()))) {
		const auto tasks = F4SE::GetTaskInterface();
		if (!tasks) {
			REX::ERROR("Frame: F4SE gave no task interface; multiplayer is off this run");
			return false;
		}
		tasks->AddTaskPermanent(OnFrame);
	} else if (!FrameDriver::Start(OnFrame, [] { return gameDataReady && Quitting(); })) {
		return false;
	}
	TextureWait::Install();  // before every move, the texture requests the walk owes are handed over (TextureFlush.h)
	EngineCheck::Install(EngineIds::Feature::kLoadStart, &LoadStart::Install);    // a door's Activate notes the move it queues, told as a door's (LoadingNotice.h)
	EngineCheck::Install(EngineIds::Feature::kPlacePick, &PlacePick::Install);  // a friend's job whose marker isn't loaded here gets that very marker from its place (PlacePickRules.h)
	EngineCheck::Install(EngineIds::Feature::kConsoleQueue, &ConsoleQueue::Install);  // our console commands asked for while the engine runs its console queue (a console save or load) wait for its end (ConsoleHold.h)
	EngineCheck::Install(EngineIds::Feature::kFormTypeGuard, &FormTypeGuard::Install);  // the game's record type lookup never answers with another thread's type (FormTypeLookup.h)
	EngineCheck::Install(EngineIds::Feature::kHavokGuard, &HavokGuard::Install);   // Havok's angle loop ends on a NaN instead of spinning for ever (HavokNan.h)
	EngineCheck::Install(EngineIds::Feature::kInertShots, &InertShots::Install);   // a friend's or a copy's missile flies here with no blast of its own (InertShot.h)
	CombatReactions::Install();  // a queued hit reaction skips a victim disabled since (a replaced stand-in), which crashed in EnterCombat, and a companion stays calm when a friend hits it (CombatReaction.h)
	Sneaking::Install();         // enemies notice a friend by the friend's own sneaking, and a sneak attack goes by what the real enemy noticed (SneakRules.h)
	EventTap::Install();         // every hit event the engine sends is seen before any sink, so one another plugin's sink stops before ours is still handled (EventTapRules.h)
	EngineCheck::Install(EngineIds::Feature::kEffectTasks, &EffectTasks::Install);      // a queued hit-effect refresh skips an effect freed since (a replaced stand-in's), which crashed on a pure virtual call (EffectTask.h)
	EngineCheck::Install(EngineIds::Feature::kExitInventory, &ExitInventory::Install);    // quitting from workshop mode crashed at the shutdown's end in an inventory list's destructor (ExitInventory.h)
	EngineCheck::Install(EngineIds::Feature::kExitAnimation, &ExitAnimation::Install);    // and with somebody in furniture, in VATS; and in the exit handlers, in an animation graph (ExitAnimation.h)
	AutoSave::Install();         // no save while down in a session but the host's bSaveOnDown autosave (AutoSaveRules::SaveGate)
	FriendBot::Install();        // dev channel only: the friend bot lets go of the player before the engine's save check and Pip-Boy key ask whether it is AI-driven (FriendBotPlan.h)
	EngineCheck::Install(EngineIds::Feature::kEngineTrace, &EngineTrace::Install);      // dev and rig only: with bDevChannel, sEngineTrace's probes are put in at the first frame; none otherwise (docs/ENGINE-TRACE.md)
	FriendBlasts::Install();     // a friend's explosion, and the fire it leaves, pass our player and our companions by with friendly fire off (FriendBlast.h)
	ActivateWatch::Install();    // dev channel only: the player's activate presses can be logged (controls watch; ActivateWatch.h)
	EngineCheck::Install(EngineIds::Feature::kSyncAnimMark, &SyncAnimMark::InstallConstructorFix);  // no actor built from now on starts marked as in a synced animation
	SyncAnimProbe::Install();    // paired animations (kill moves) seen as they start, for KillMoveSync (and logged with the dev channel)
	Dialogue::Install();         // a conversation never puts our player in a scene of other people's, where its menu has no choices (TalkScene.h)
	GrabSync::Install();         // a paired clip's own stop, which tells a creature's grab played to its end from one cut off (PlayerGrabs.h)
	CreatureKills::Install();    // a creature's kill move can play on a player its blow would put down, who goes down as it ends (KillPairs.h)
	KillMoveSync::InstallXpHook();  // a friend's kill move replayed here doesn't also give our player its kill XP (KillMoves.h)
	KillBlasts::Install();       // the console's kill (which lands a friend's game's deaths here) and Papyrus's Actor.Kill crashed on a torso with no limb value: a flying ant swarm's (KillBlast.h)
	EngineCheck::Install(EngineIds::Feature::kCellEffects, &CellEffects::Install);      // debris, effects and explosions thrown in a cell that isn't loaded here are left out: a quest stage that cripples a robot far away crashed the game (CellEffect.h)
	WeaponFire::SetHandThrowables(Config::Get().grenadeInHand);  // a friend's grenade in their stand-in's hand (HandThrowable.h)
	WeaponFire::SetShotTrails(Config::Get().friendShotTrails);  // a friend's plain bullet or beam flies inert (AttackKind::ShotReplay)
	EngineCheck::Install(EngineIds::Feature::kBoneStrengths, &BoneStrengths::Install);  // the game's table of face strengths is changed by one thread at a time (BoneStrengths.h)
	EngineCheck::Install(EngineIds::Feature::kPatrolSleep, &PatrolSleep::Install);  // sleeping with a slowed clock never runs a patrol's holds over (PatrolSleep.h)
	Face::Install();         // friends' stand-ins get their own head, built the way the player's is (FaceHeads.h)
	VatsTargets::Install();  // VATS never targets a friend's stand-in (bVatsSkipsFriends; VatsTargetRules.h)
	Downed::Install();       // the camera's way back from a down never loops on its own transition (DownRules::Camera::Pushed)
	Puppets::InstallControllerPlace();
	Puppets::InstallMoveStep();  // installed for everyone, bEngineMovement on or off: off, the hook only reads an atomic and does nothing, so the menu's switch applies at once. A live puppet can be moved by the engine's own movement step (dev puppetdrive move; EngineDrive.h)
	if (Config::Get().engineMovement) {
		Puppets::SetEngineDriven(true);  // [beta] bEngineMovement, the menu's New movement for other players (refused, logged, if not hooked)
	}
	Equipment::InstallFrameUse();  // what turns our player away from a power armor frame is mended first (FrameUse.h)
	Equipment::SetFrameGate(&RemotePlayers::KeepOutOfFrame);  // a copy of a friend's frame is theirs (FriendFrame.h)
	Equipment::InstallFrameGate();  // and its Transfer
	Trades::Install();  // the window our player gives a friend something in lists their caps too
	RollHook::Install();  // leveled NPCs built with the session's roll (SharedRoll.h; off with bSharedRolls = false)
	EngineCheck::Install(EngineIds::Feature::kItemRolls, &ItemRollHook::Install);  // leveled items (chests, NPCs' inventories, outfits, death items) rolled with the session's dice (ItemRoll.h)
	WorkshopSync::InstallCrafting();  // a friend's crafting station copied here reads our workbench's junk (CraftingWorkshop.h)
	WorkshopSync::InstallProduce();   // what the host powers at its settlements counts as powered here
	WorkshopSync::InstallLights();    // a friend's light bulb shown powered here casts its light
	WorkshopSync::InstallNumbers();   // a friend's workshop bar at the host's settlement shows the host's figures (WorkshopNumbers.h)
	WorkshopSync::InstallPicks();     // the host's pieces at its settlement can be wired by a friend, never grabbed, stored or scrapped (SharedWorkshop.h)
	WorkshopSync::InstallSettlers();  // a friend's job for one of the host's settlers is asked of the host's game (SettlerRequests.h)
	WorkshopSync::InstallJobs();      // the host's settlers have their jobs and are settlers to a friend (SettlerJobs.h)
	WorkshopSync::InstallTaken();     // the host's pieces that have a settler aren't shown as unoccupied to a friend (TakenPieces.h)
	WorkshopSync::InstallBenchUse();  // a friend's E at the host's workbench opens workshop mode there, their game claiming nothing
	WorkshopSync::InstallBenchDoor();  // workshop mode stays shut at the host's settlements for a friend the host doesn't let build
	WorkshopSync::InstallScrapAll();  // the console's ScrapAll is refused on a friend's game in a session (it scraps the host's pieces there alone)
	VirtualPad::Install();  // the dev channel's virtual gamepad: the game's XInput imports (dev channel only)
	UiMainMenuEntry::Install();  // a Multiplayer entry in the main and pause menus, after Load (UiMainMenuPlace.h)
	EngineCheck::Install(EngineIds::Feature::kCreationsReply, &CreationsReply::Install);   // Bethesda.net's answer for the Creations menu reaches only a menu that still exists (a vanilla crash)

	if (const auto serialization = F4SE::GetSerializationInterface()) {
		serialization->SetUniqueID(SERIALIZATION_ID);
		serialization->SetSaveCallback(OnGameSaved);
		serialization->SetLoadCallback(OnGameLoaded);
		serialization->SetRevertCallback(OnRevert);
	} else {
		REX::WARN("No serialization interface: loading a save mid-session may duplicate shared loot");
	}

	DevChannel::Start();
	Startup::LogSites();  // on an experimental game version, how many of the hooks' places were found

	return true;
}

namespace SaveLoadHold
{
	Hold& Global()
	{
		static Hold hold{ SAVE_OR_LOAD_LIMIT };
		return hold;
	}
}

namespace Perf
{
	Recorder& Global()
	{
		static Recorder recorder;
		return recorder;
	}
}

namespace FrameStats
{
	Tracker& Global()
	{
		static Tracker tracker;
		return tracker;
	}

	std::string TakeThreads()
	{
		std::scoped_lock l{ frameThreadsLock };
		const auto t = std::exchange(frameThreads, FrameThreads{ .lastDrawn = frameThreads.lastDrawn, .pumpCheck = frameThreads.pumpCheck });
		return std::format("main={} (repeats={} drawing={}) other={} (repeats={} drawing={} threads={}) deferred={} pumpCheck={}", t.mainCalls, t.mainRepeats, t.mainDrawing, t.otherCalls,
			t.otherRepeats, t.otherDrawing, t.others.size(), t.deferred, NestedPump::Name(t.pumpCheck));
	}
}
