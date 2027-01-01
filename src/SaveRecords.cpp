#include "SaveRecords.h"

#include "RewardBook.h"
#include "SessionBack.h"
#include "game/AliasFills.h"
#include "game/BodySave.h"
#include "game/Drops.h"
#include "game/FrameLoan.h"
#include "game/FrameLoans.h"
#include "game/GearRecord.h"
#include "game/GhostLedger.h"
#include "game/LooksMenu.h"
#include "game/ParkedSuits.h"
#include "game/QuestRewards.h"
#include "game/QuestSync.h"
#include "game/RadiantSync.h"
#include "game/RaidDeaths.h"
#include "game/RaidSettlements.h"
#include "game/RemotePlayers.h"
#include "game/ResourceMirror.h"
#include "game/ResyncRecord.h"
#include "game/ShareRecord.h"
#include "game/Rolls.h"
#include "game/SaveHistory.h"
#include "game/SaveTable.h"
#include "game/SavedCopies.h"
#include "game/StashWorld.h"
#include "game/Storage.h"
#include "game/StorageRecord.h"
#include "game/StoryAliases.h"
#include "game/StoryHandOver.h"
#include "game/StoryNatives.h"
#include "game/StoryRuns.h"
#include "game/SuitBook.h"
#include "game/WeaponFire.h"
#include "game/WorkshopSync.h"
#include "game/WorldClock.h"
#include "game/WorldSync.h"
#include "net/Session.h"

#include <array>

namespace SaveRecords
{
	namespace
	{
		using SaveTable::Bytes;
		using SaveTable::Row;
		using SaveTable::Saved;
		using SaveTable::ToOurs;

		constexpr std::uint32_t SERIALIZATION_ID = 'F4MP';

		static_assert(17 + 16 * 262 + 1 + FrameLoan::MAX_FORFEITS * 262 <= 1u << 15);  // LOAN, below

		// A part that writes one version only.
		template <Bytes (*Part)()>
		Saved Of()
		{
			return { .bytes = Part() };
		}

		// Written in this order. A new record goes at the end, with a tag no save has had.
		constexpr std::array ROWS{
			// The frame copies this save keeps with the companions in them (RemotePlayers::BeforeSave): waited on again after its load.
			Row{ .tag = 'KEPT', .name = "the frames kept with their wearers", .oldest = 1, .newest = 1, .longest = 1u << 10,  // FriendFrame::Encode: at most 768 bytes
				.save = &Of<&RemotePlayers::SaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { RemotePlayers::LoadRecord(a_bytes, a_toOurs); },
				.revert = &RemotePlayers::RevertRecord },
			// Which of the session's container changes this save contains (ResyncRecord.h). One that can't be read is not none: our
			// copies of built containers may hold the session's loot.
			Row{ .tag = 'CONT', .name = "the session's container changes", .oldest = ResyncRecord::VERSION_1, .newest = ResyncRecord::VERSION_2, .longest = 64u << 20, .kept = true,  // far above any real one: 20 bytes a waiting change
				.save = [] {
					auto [bytes, version] = WorldSync::SaveResyncPoint();
					return Saved{ .bytes = std::move(bytes), .version = version };
				},
				.load = [](std::uint32_t a_version, const Bytes& a_bytes, const ToOurs& a_toOurs) { WorldSync::LoadResyncPoint(a_version, a_bytes, a_toOurs); },
				.revert = &WorldSync::RevertResyncPoint,
				.unread = &WorldSync::ResyncPointUnread },
			// What our world holds of the items given between players (Drops). Numbers of the session's, no form ids.
			Row{ .tag = 'DROP', .name = "the items given between players", .oldest = 1, .newest = 1, .longest = 1u << 20, .kept = true,
				.save = &Of<&Drops::SaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs&) { Drops::LoadRecord(a_bytes); },
				.revert = &Drops::RevertRecord },
			// Whose world that record speaks for (CharacterBinding::World): a key alone, so a build that knows no key reads 'DROP' as it always did.
			Row{ .tag = 'CHAR', .name = "the world's key", .oldest = 1, .newest = 1, .shortest = 8, .longest = 8, .kept = true,
				.save = &Of<&Drops::SaveWorld>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs&) { Drops::LoadWorld(a_bytes); },
				.revert = &Drops::RevertRecord },
			// The radiant runs our world shared in its session and those finished here (RadiantSync).
			Row{ .tag = 'RADI', .name = "the radiant quests", .oldest = 1, .newest = 1, .longest = 1u << 18,  // RadiantRules::Encode: at most about 80 KB
				.save = &Of<&RadiantSync::SaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { RadiantSync::LoadRecord(a_bytes, a_toOurs); },
				.revert = &RadiantSync::RevertRecord },
			// Our moves at a friend's shared storage still unanswered, and those numbered our world lacks (Storage): settled after a load.
			Row{ .tag = 'STOR', .name = "the shared storage", .oldest = StorageRecord::VERSION_2, .newest = StorageRecord::VERSION_4, .longest = StorageRecord::MAX_LENGTH, .kept = true,
				.save = [] {
					auto storage = Storage::SaveRecord();
					return Saved{ .bytes = std::move(storage.bytes), .version = storage.version };
				},
				.load = [](std::uint32_t a_version, const Bytes& a_bytes, const ToOurs& a_toOurs) { Storage::LoadRecord(a_version, a_bytes, a_toOurs); },
				.revert = &Storage::RevertRecord },
			// What our world knows for the shared pile whatever the session (StashWorld::Record): changes that wait for their
			// container, containers only the session changed, and the characters it was played as.
			Row{ .tag = 'STSH', .name = "the shared pile", .oldest = StashWorld::VERSION_1, .newest = StashWorld::VERSION, .longest = StashWorld::MAX_LENGTH, .kept = true,
				.save = &Of<&Storage::SaveWorldRecord>,
				.load = [](std::uint32_t a_version, const Bytes& a_bytes, const ToOurs& a_toOurs) { Storage::LoadWorldRecord(a_version, a_bytes, a_toOurs); },
				.revert = &Storage::RevertRecord },
			// The frame our player wears on loan from a friend (FrameLoans): sent out of it, and it goes, after this save's load.
			// Version 1: the loan alone. 2: the forfeited lent items after it. FrameLoan::Encode: 17 bytes, at most 16 tags of
			// 262, a byte and at most 64 forfeited of 262.
			Row{ .tag = 'LOAN', .name = "the borrowed power armor", .oldest = 1, .newest = FrameLoan::RECORD_VERSION, .longest = 1u << 15,
				.save = &Of<&FrameLoans::SaveRecord>,
				.load = [](std::uint32_t a_version, const Bytes& a_bytes, const ToOurs& a_toOurs) { FrameLoans::LoadRecord(a_bytes, a_version, a_toOurs); },
				.revert = &FrameLoans::RevertRecord },
			// The power armor frames our player used or fitted out (SuitBook.h).
			Row{ .tag = 'SUIT', .name = "our player's power armor", .oldest = SuitBook::RECORD_VERSION, .newest = SuitBook::RECORD_VERSION, .longest = SuitBook::MAX_RECORD,
				.save = &Of<&ParkedSuits::SaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { ParkedSuits::LoadRecord(a_bytes, a_toOurs); },
				.revert = &ParkedSuits::RevertRecord },
			// When each was used last. After the suits, as it is read onto them.
			Row{ .tag = 'SUTM', .name = "when our player's power armor was used", .oldest = SuitBook::TIMES_VERSION, .newest = SuitBook::TIMES_VERSION, .longest = SuitBook::MAX_TIMES_RECORD,
				.save = &Of<&ParkedSuits::SaveTimes>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { ParkedSuits::LoadTimes(a_bytes, a_toOurs); },
				.revert = &ParkedSuits::RevertRecord },
			// The form ids LooksMenu may still keep a friend's looks under in this same save (LooksMenu): cleared after its load.
			// Ids made at runtime only, which no load order changes. LooksSave::Encode: a count and at most BodyMorphs::MAX_SAVED ids.
			Row{ .tag = 'LOOK', .name = "the friends' looks", .oldest = 1, .newest = 1, .longest = 2 + 4 * 512,
				.save = &Of<&LooksMenu::SaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs&) { LooksMenu::LoadRecord(a_bytes); },
				.revert = &LooksMenu::RevertRecord },
			// What this save holds of friends' pieces on our workbenches (WorkshopSync::BeforeSaveResources): nothing, unless the
			// hush before it failed or didn't run. Taken off as it loads.
			Row{ .tag = 'RSRC', .name = "the friends' pieces on our workbenches", .oldest = 1, .newest = 1, .longest = 2 + ResourceMirror::MAX_RECORD_BENCHES * (5 + 4 * ResourceMirror::KINDS),
				.save = &Of<&WorkshopSync::ResourceSaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { WorkshopSync::LoadResourceRecord(a_bytes, a_toOurs); },
				.revert = &WorkshopSync::RevertResourceRecord },
			// The copies of friends' pieces this save may hold (WorkshopSync::BeforeSave named them, SavedCopies.h): removed as
			// their cells load after its load, out of a session. A version, a count, id and base each.
			Row{ .tag = 'WSCP', .name = "the copies of friends' pieces", .oldest = 1, .newest = 1, .longest = 6 + 8 * SavedCopies::MAX,
				.save = &Of<&WorkshopSync::CopiesSaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { WorkshopSync::LoadCopiesRecord(a_bytes, a_toOurs); },
				.revert = &WorkshopSync::RevertCopiesRecord },
			// The ghosts we set against friends' explosions and have yet to see off (WeaponFire, GhostLedger): taken off as each
			// copy loads after a load of this save. A version, a count, the ids.
			Row{ .tag = 'GHST', .name = "the ghosts", .oldest = 1, .newest = 1, .longest = 4 + 4 * GhostLedger::MAX,
				.save = &Of<&WeaponFire::SaveGhostRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { WeaponFire::LoadGhostRecord(a_bytes, a_toOurs); },
				.revert = &WeaponFire::RevertGhostRecord },
			// What we put NPCs in from a friend's report (a settler's store): taken off again after a load of this save (Rolls).
			Row{ .tag = 'VNDR', .name = "the stores' factions", .oldest = 1, .newest = 1, .longest = 2 + 256 * (4 + 1 + 4 * 32),
				.save = &Of<&Rolls::SaveVendorRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { Rolls::LoadVendorRecord(a_bytes, a_toOurs); },
				.revert = &Rolls::RevertVendorRecord },
			// The friends' rewards our game judged, by the server run's id (RewardBook::Receiver::SaveRecord): one sent again after a
			// leave the server wasn't sure of is had by a game that saved it. Hashes and counts, no form ids.
			Row{ .tag = 'QRWD', .name = "the rewards judged", .oldest = 1, .newest = 1, .longest = RewardBook::Receiver::MAX_RECORD, .kept = true,
				.save = &Of<&QuestRewards::SaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs&) { QuestRewards::LoadRecord(a_bytes); },
				.revert = &QuestRewards::RevertRecord },
			// The scripts of friends' stages this save keeps running with their calls on our player left out (StoryNatives): so they stay.
			Row{ .tag = 'STRY', .name = "the friends' stages still running", .oldest = StoryRuns::RECORD_VERSION, .newest = StoryRuns::RECORD_VERSION, .longest = StoryRuns::RECORD_SIZE * StoryRuns::MAX_RECORDS,
				.save = &Of<&StoryNatives::SaveRecord>,
				.load = [](std::uint32_t a_version, const Bytes& a_bytes, const ToOurs& a_toOurs) { StoryNatives::LoadRecord(a_version, a_bytes, a_toOurs); },
				.revert = &StoryNatives::RevertRecord },
			// The quests a plan held here as a script asked for them, and the stages (HandOver::Wanted).
			Row{ .tag = 'STRW', .name = "the quest starts held", .oldest = 1, .newest = 1, .longest = HandOver::Wanted::MAX * (5 + 2 * HandOver::Wanted::MAX_STAGES),
				.save = &Of<&StoryHandOver::SaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { StoryHandOver::LoadRecord(a_bytes, a_toOurs); },
				.revert = &StoryHandOver::RevertRecord },
			// The quests' aliases this save holds copies of the host's pieces in (StoryAliases): none, unless their quests started or
			// stopped as it was made. Emptied after its load.
			Row{ .tag = 'ALIP', .name = "the quests' aliases", .oldest = AliasFills::RECORD_VERSION, .newest = AliasFills::RECORD_VERSION, .longest = 6 + 12 * AliasFills::MAX_SAVED,
				.save = &Of<&StoryAliases::SaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { StoryAliases::LoadRecord(a_bytes, a_toOurs); },
				.revert = &StoryAliases::RevertRecord },
			// A companion's new body under way in this game (QuestSync's NewBody, BodySave: a few seconds, in a game that mirrors her
			// quest): the game that loads this save carries it on from the step it is in.
			Row{ .tag = 'BODY', .name = "a companion's new body", .oldest = 1, .newest = 1, .longest = BodySave::MAX_LENGTH,
				.save = &Of<&QuestSync::SaveBodyRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { QuestSync::LoadBodyRecord(a_bytes, a_toOurs); },
				.revert = &QuestSync::RevertBodyRecord },
			// The key of the copy of the session kept with this save: asked about when an earlier save is hosted.
			Row{ .tag = 'BACK', .name = "the key of the session's copy", .oldest = 1, .newest = 1, .shortest = SessionBack::World::LENGTH, .longest = SessionBack::World::LENGTH,
				.save = &Of<&Session::SaveBackRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs&) { Session::LoadBackRecord(a_bytes); },
				.revert = &Session::RevertBackRecord },
			// The host's weather, should this save hold it forced after all (WorldClock::BeforeSave unforces it): let go after its
			// load unless the session wants it.
			Row{ .tag = 'WTHR', .name = "the forced weather", .oldest = 1, .newest = 1, .shortest = 4, .longest = 4,
				.save = &Of<&WorldClock::SaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { WorldClock::LoadRecord(a_bytes, a_toOurs); },
				.revert = &WorldClock::RevertRecord },
			// Which of the container changes that wait ('CONT') hand our own player's share back to them (ShareRecord.h).
			Row{ .tag = 'SHAR', .name = "our player's shares that wait", .oldest = ShareRecord::VERSION, .newest = ShareRecord::VERSION, .longest = ShareRecord::MAX_LENGTH, .kept = true,
				.save = &Of<&WorldSync::SaveShares>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs&) { WorldSync::LoadShares(a_bytes); },
				.revert = &WorldSync::RevertShares },
			// The weapons and armor in shared storage that the records above would have, by their kinds (GearRecord.h).
			Row{ .tag = 'STGR', .name = "the weapons and armor in shared storage", .oldest = GearRecord::VERSION, .newest = GearRecord::VERSION, .longest = GearRecord::MAX_LENGTH, .kept = true,
				.save = &Of<&Storage::SaveGear>,
				.load = [](std::uint32_t a_version, const Bytes& a_bytes, const ToOurs& a_toOurs) { Storage::LoadGear(a_version, a_bytes, a_toOurs); },
				.revert = &Storage::RevertRecord },
			// Our raids on settlements underway, and who died in one (RaidDeaths): their deaths are never told as anybody else's.
			Row{ .tag = 'RAID', .name = "our raids' dead", .oldest = RaidDeaths::VERSION, .newest = RaidDeaths::VERSION, .longest = RaidDeaths::MAX_LENGTH, .kept = true,
				.save = &Of<&RaidSettlements::SaveRecord>,
				.load = [](std::uint32_t, const Bytes& a_bytes, const ToOurs& a_toOurs) { RaidSettlements::LoadRecord(a_bytes, a_toOurs); },
				.revert = &RaidSettlements::RevertRecord },
		};

		static_assert(SaveTable::Whole(ROWS));

		void Log(SaveTable::Say a_say, const std::string& a_line)
		{
			if (a_say == SaveTable::Say::kError) {
				REX::ERROR("Save: {}", a_line);
			} else {
				REX::WARN("Save: {}", a_line);
			}
		}

		void OnSave(const F4SE::SerializationInterface* a_file)
		{
			SaveHistory::Begin();
			SaveTable::Save(ROWS, *a_file, Log, &SaveHistory::Holds);
			SaveHistory::Saved();
		}

		void OnLoad(const F4SE::SerializationInterface* a_file)
		{
			SaveTable::Load(ROWS, *a_file, Log, &SaveHistory::Holds);
			SaveHistory::Read([&](std::uint32_t a_id) { return a_file->ResolveFormID(a_id); });
		}

		void OnRevert(const F4SE::SerializationInterface*)
		{
			SaveHistory::Begin();
			SaveTable::Revert(ROWS, Log);
		}
	}

	void Install()
	{
		const auto serialization = F4SE::GetSerializationInterface();
		if (!serialization) {
			REX::WARN("No serialization interface: loading a save mid-session may duplicate shared loot");
			return;
		}
		serialization->SetUniqueID(SERIALIZATION_ID);
		serialization->SetSaveCallback(OnSave);
		serialization->SetLoadCallback(OnLoad);
		serialization->SetRevertCallback(OnRevert);
	}

	void AfterLoad()
	{
		SaveHistory::AfterLoad([](const RecordHistory::Record& a_record, const ToOurs& a_toOurs) { SaveTable::PutBack(ROWS, a_record.type, a_record.version, a_record.bytes, a_toOurs, Log); });
		try {
			Storage::JoinGear();
		} catch (const std::exception& e) {
			REX::ERROR("Save: the weapons and armor in shared storage: {}", e.what());
		}
	}
}
