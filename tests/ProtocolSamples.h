#pragma once

// One valid packet of every message type, with the decoder that reads it back. The protocol tests
// put each through prefix, trailing-byte and corruption checks; the server tests send them as a
// player would, broken in the same ways, and read back what the server relays.

#include "Protocol.h"
#include "StoryWire.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace ProtocolSamples
{
	using namespace Protocol;
	using MT = MessageType;
	using Bytes = std::vector<std::uint8_t>;
	using Decoder = std::function<bool(std::span<const std::uint8_t>)>;

	// A plugin reference that every game shares (not the player, not runtime-created).
	inline constexpr std::uint32_t REF_A = 0x0001F00D;
	inline constexpr std::uint32_t REF_B = 0x0A0B0C0D;
	inline constexpr std::uint32_t RUNTIME_REF = 0xFF001234;

	template <class Fn>
	Decoder D(Fn a_decode)
	{
		return [a_decode](std::span<const std::uint8_t> a_data) { return a_decode(a_data).has_value(); };
	}

	// One valid encoding of each message, with the decoder that reads it back.
	struct Sample
	{
		std::string name;
		Bytes       packet;
		Decoder     decode;
		bool        rejectsTrailing = true;
	};

	// A modded, renamed gun lying outside, as the server numbers it.
	inline DroppedItem MakeDrop()
	{
		DroppedItem d;
		d.dropId = 4;
		d.ownerId = 2;
		d.nonce = 0x0102030405060708ull;
		d.base = 0x0004F46A;
		d.count = 1;
		d.templateIndex = 3;
		d.mods = { { 0x0004F46B, 0, 0 }, { 0x001C3D37, 1, 0 } };
		d.health = 0.75f;
		d.name = "Old Reliable";
		d.worldspace = 0x0000003C;
		d.x = -59420.5f;
		d.y = 72560.25f;
		d.z = 6174.0f;
		return d;
	}

	inline PlayerState MakeState(std::uint32_t a_seed)
	{
		PlayerState s;
		s.sequence = a_seed;
		s.cell = 0x0001A2B3 + a_seed;
		s.worldspace = 0x0000003C;
		s.x = 1234.5f + a_seed;
		s.y = -987.25f;
		s.z = 42.0f;
		s.heading = 3.14159f;
		s.speed = 250.0f;
		s.moveMode = 0x1234;
		s.flags = kRunning | kWeaponDrawn | kSwimming;
		s.sentMs = 0xF0E1D2C3u + a_seed;
		s.direction = static_cast<std::uint8_t>(192 + a_seed);
		s.pitch = -37;
		// On a lift's car.
		s.platform = 0x00110358 + a_seed;
		s.platformNode = "ElevatorPlatform";
		s.px = 12.5f;
		s.py = -3.0f;
		s.pz = 64.0f + a_seed;
		s.vehicle = VehiclePose{ { 10.0f, -40.5f, 3.0f }, { 0.1f, -0.2f, 1.5f } };
		return s;
	}

	inline ActorState MakeActorState(std::uint32_t a_seed)
	{
		ActorState a;
		a.refId = REF_A + a_seed;
		a.cell = 0x0001A2B3;
		a.worldspace = a_seed;
		a.x = -1.5f;
		a.y = 2.25f + a_seed;
		a.z = 1e6f;
		a.heading = -0.5f;
		a.speed = 0.0f;
		a.moveMode = 0xBEEF;
		a.flags = kSneaking | kInAir | kJumping | kOwnDirection | kOwnGait;
		a.direction = static_cast<std::uint8_t>(64 + a_seed);
		a.gait = static_cast<std::uint8_t>(3 + a_seed);
		a.gaitRate = static_cast<std::uint8_t>(200 - a_seed);
		a.aimPitch = static_cast<std::int8_t>(-41 + static_cast<int>(a_seed));
		a.aimTurn = static_cast<std::int8_t>(-100 + static_cast<int>(a_seed));
		a.sentMs = 0x7A3B0000u + a_seed * 50;
		a.life = a_seed % 2 == 1 ? ActorLife::kDown : ActorLife::kUp;
		return a;
	}

	inline Hello MakeHello()
	{
		Hello h;
		h.contentHash = 0xC0FFEE11;
		h.name = "Alice";
		h.password = "hunter2";
		h.appearance = 0x0002F1E7;
		h.world.sessionId = 0x0123456789ABCDEFull;
		h.world.containerFrom = 77;
		h.identity = 0xFEDCBA9876543210ull;
		h.plugins = { "Fallout4.esm", "DLCCoast.esm", "MyMod.esp" };
		h.proof.assign(PROOF_SIZE, 0xA5);
		return h;
	}

	inline WorldState MakeWorldState()
	{
		WorldState w;
		w.deadActors = { REF_A, REF_B, 0x00012345 };
		w.containerFirstIndex = 1000;
		w.containerChanges = {
			{ 1000, 1, { REF_A, 0x0000000F, 250 } },
			{ 1001, 2, { REF_B, 0x0004D00D, -3 } },
			{ 1002, 7, { REF_A, 0x00000010, MAX_ITEM_COUNT } },
		};
		w.pickedUp = { 0x00055555, REF_B };
		w.refStates = { { REF_A, RefState::kYes, RefState::kNo }, { REF_B, RefState::kUnknown, RefState::kYes, 0, RefState::kWentBack } };
		w.questStages = { { 0x0001ED86, 10 }, { 0x0002A1B2, 65535 }, { 0x01000805, 8, 0, { { 0x0100D370, 2.0f } } } };
		w.raidDead = { { REF_A, { 1 } }, { REF_B, { 2, 3 } } };
		return w;
	}

	inline Face MakeFace()
	{
		Face f;
		f.playerId = 4;
		f.female = true;
		f.race = 0x00013746;
		f.headParts = { 0x0004DA7A, 0x00047B2B };
		f.hairColor = 0x0005D7A1;
		f.faceDetails = 0x000A5B2C;
		f.weight[0] = 0.2f, f.weight[1] = 0.5f, f.weight[2] = 0.3f;
		f.sliders = { 0.0f, 0.25f, -0.5f };
		f.morphs = { { 0x15F, 0.6f }, { 0x1A2, -0.35f } };
		f.bones = { { 7, { 0.1f, 0.0f, -0.2f }, { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.1f } } };
		f.tints = { { 1001, 1, 90, 0xFFC08060, 3 }, { 1003, 2, 100, 0, 0 } };
		f.bodyTint[0] = 200, f.bodyTint[3] = 255;
		f.bodyMorphs = { { "Breasts", 0.4f }, { "Waist", -0.25f } };
		f.skin = 0x0001D4B5;
		f.overlays = { { "Tattoo_Back01", 0, { 20, 20, 30, 230 }, { 0.0f, 0.1f }, { 1.0f, 1.0f } }, { "WarPaint03", 5, { 255, 0, 0, 128 }, { -0.2f, 0.0f }, { 0.8f, 1.2f } } };
		return f;
	}

	inline WorkshopItem MakeWorkshopItem()
	{
		WorkshopItem item;
		item.playerId = 2, item.refId = 0xFF000042, item.base = 0x0001F2A1, item.workshop = REF_A, item.scale = 0.5f;
		item.position[0] = 1.0f, item.position[1] = -2.0f, item.position[2] = 3.0f, item.rotation[2] = 1.5f;
		return item;
	}

	inline std::vector<Sample> Samples()
	{
		std::vector<Sample> s;
		s.push_back({ "Hello", Encode(MakeHello()), D(DecodeHello), false });
		s.push_back({ "WorldRequest", Encode(WorldRequest{ 0xABCDEF0123456789ull, 5 }), D(DecodeWorldRequest) });
		s.push_back({ "PlayerState", Encode(MakeState(3)), D(DecodePlayerState) });
		s.push_back({ "Welcome", Encode(Welcome{ 9, 0x1122334455667788ull, true, true, SessionRules{ .revive = true, .bleedOutSeconds = 60, .maxRevives = 2, .realTimeVats = false } }), D(DecodeWelcome), false });
		s.push_back({ "WelcomeNpcLevelHost", Encode(Welcome{ 9, 0x1122334455667788ull, false, true, SessionRules{ .npcLevel = NpcLevelRule::kHost } }), D(DecodeWelcome), false });
		s.push_back({ "WelcomeNpcLevelOwn", Encode(Welcome{ 9, 0x1122334455667788ull, false, true, SessionRules{ .npcLevel = NpcLevelRule::kOwn } }), D(DecodeWelcome), false });
		s.push_back({ "WelcomePerPlayerLoot", Encode(Welcome{ 9, 0x1122334455667788ull, false, true, SessionRules{ .perPlayerLoot = true }, 2 }), D(DecodeWelcome), false });
		s.push_back({ "SessionRules", Encode(SessionRulesChanged{ SessionRules{ .revive = false, .sharedStorage = true, .perPlayerLoot = true }, true }), D(DecodeSessionRules) });
		// Two aliases of quests whose creature died in the session (DN119Fight's first molerat, then Salem's mirelurk), and none.
		s.push_back({ "QuestAliasDeaths", Encode(QuestAliasDeaths{ { { 0x000BACBC, 3 }, { 0x001243D6, 26 } } }), D(DecodeQuestAliasDeaths) });
		s.push_back({ "QuestAliasDeath", Encode(QuestAliasDeath{ { 0x000BACBC, 3 }, RUNTIME_REF, 1000.0f, 2000.0f, 100.0f }), D(DecodeQuestAliasDeath) });
		s.push_back({ "QuestAliasDeathsNone", Encode(QuestAliasDeaths{}), D(DecodeQuestAliasDeaths) });
		s.push_back({ "SessionWorld", Encode(SessionWorld{ 23 }), D(DecodeSessionWorld) });
		s.push_back({ "SessionWorldNone", Encode(SessionWorld{ 0 }), D(DecodeSessionWorld) });
		s.push_back({ "Reject", Encode(Reject{ "Server is full" }), D(DecodeReject), false });
		s.push_back({ "PlayerJoined", Encode(PlayerJoined{ 4, "Bob", 0x0001ABCD }), D(DecodePlayerJoined), false });
		s.push_back({ "PlayerLeft", Encode(PlayerLeft{ 4 }), D(DecodePlayerLeft), false });
		s.push_back({ "PlayerReloaded", Encode(PlayerReloaded{ 4 }), D(DecodePlayerReloaded), false });
		for (const auto type : { MT::kReportStoryPlan, MT::kStoryPlan }) {
			s.push_back({ "StoryQuest", Encode(StoryQuest{ 7, 1, 3, 0x05000800, 0x1122334455667788ull, StoryQuest::kAnyOrder,
														{ { 10, StoryStage::kMoves, 10, 35, {} }, { 20, StoryStage::kHostile | StoryStage::kTakes, 0, 0, { 0x0001CBED, 0x05000A00 } } },
														{ { 0x05000B00, false, 10 }, { 0x05000C01, true, 0 } }, { { 2, true }, { 300 } }, { 0x05000900 }, { { 10, 3, 0xFFFF, true }, { 15, 4, 40, false, { 20, 30 } }, { 20, 0xFFFF, 50, true } } },
											  type), D(DecodeStoryQuest) });
			s.push_back({ "StoryQuest none", Encode(StoryQuest{ 8 }, type), D(DecodeStoryQuest) });
		}
		for (const auto type : { MT::kStoryOffer, MT::kStoryAsk }) {
			s.push_back({ "StoryOffer", Encode(StoryOffer{ 3 }, type), D(DecodeStoryOffer) });
		}
		for (const auto type : { MT::kReportStoryPicks, MT::kStoryPicks }) {
			s.push_back({ "StoryPicks", Encode(StoryPicks{ 2, 0x05000800, { { 2, 1, 0x05000200 }, { 3, 0, 0x0001ABCD }, { 9, 0, RADIANT_UNSHARED_REF }, { 11, 0, 0 } } }, type), D(DecodeStoryPicks) });
			s.push_back({ "StoryPicks asked", Encode(StoryPicks{ 2, 0x05000800 }, type), D(DecodeStoryPicks) });
		}
		s.push_back({ "AliasPiece", Encode(AliasPiece{ 0x05000800, 12, 2, RUNTIME_REF }), D(DecodeAliasPiece) });
		s.push_back({ "AliasPiece none", Encode(AliasPiece{ 0x05000800, 12 }), D(DecodeAliasPiece) });
		s.push_back({ "AliasPiece forget", Encode(AliasPiece{}), D(DecodeAliasPiece) });
		s.push_back({ "ChoiceAsk", Encode(ChoiceAsk{ 7, StoryChoices::kCabotHouse, 1 }), D(DecodeChoiceAsk) });
		s.push_back({ "ChoiceAsk given back", Encode(ChoiceAsk{ 0, StoryChoices::kMassFusion, StoryChoices::NO_SIDE }), D(DecodeChoiceAsk) });
		s.push_back({ "ChoiceAnswer", Encode(ChoiceAnswer{ 7, StoryChoices::kCabotHouse, 0, 2 }), D(DecodeChoiceAnswer) });
		s.push_back({ "ChoiceAnswer open again", Encode(ChoiceAnswer{ 0, StoryChoices::kMassFusion, StoryChoices::NO_SIDE, 0 }), D(DecodeChoiceAnswer) });
		for (const auto type : { MT::kReportStoryMove, MT::kStoryMove }) {
			s.push_back({ "StoryMove", Encode(StoryMove{ 2, 5, StoryStep::kLanded, 0x05000800, 0x05000B00, 0, 0x0000003C, 100.0f, -200.0f, 30.0f }, type), D(DecodeStoryMove) });
			s.push_back({ "StoryMove begun", Encode(StoryMove{ 2, 5, StoryStep::kBegun, 0x05000800, 0x05000B00 }, type), D(DecodeStoryMove) });
			s.push_back({ "StoryMove stage", Encode(StoryMove{ 2, 6, StoryStep::kRuns, 0x05000800, 0x05000800, 0, 0, 0.0f, 0.0f, 0.0f, 50 }, type), D(DecodeStoryMove) });
		}
		for (const auto type : { MT::kReportRadio, MT::kRadio }) {
			s.push_back({ "RadioState song", Encode(RadioState{ .playerId = 2, .flags = RadioState::kOn, .sequence = 7, .item = 3, .source = REF_A, .sound = REF_B, .positionMs = 12000, .durationMs = 180000 }, type), D(DecodeRadioState) });
			s.push_back({ "RadioState line", Encode(RadioState{ .playerId = 2, .flags = RadioState::kOn, .sequence = 7, .item = 4, .source = REF_A, .info = 0x0001ABCD, .response = 2, .voiceType = 0x0001CC01, .positionMs = 500 }, type), D(DecodeRadioState) });
			s.push_back({ "RadioState pip-boy", Encode(RadioState{ .playerId = 2, .kind = RadioState::kPipBoy, .flags = RadioState::kOn, .frequency = 98.5f }, type), D(DecodeRadioState) });
			s.push_back({ "RadioState tape", Encode(RadioState{ .playerId = 2, .kind = RadioState::kTape, .flags = RadioState::kOn, .item = 1, .source = REF_A, .info = 0x0001ABCD, .response = 1, .voiceType = 0x0001CC01, .positionMs = 700, .durationMs = 9000 }, type), D(DecodeRadioState) });
		}
		s.push_back({ "ReportLoading", Encode(Loading{ 0, LoadingKind::kDoor, 1234 }, MT::kReportLoading), D(DecodeLoading), false });
		s.push_back({ "PlayerLoading", Encode(Loading{ 4, LoadingKind::kFastTravel, 1234 }, MT::kPlayerLoading), D(DecodeLoading), false });
		s.push_back({ "ReportRide", Encode(Ride{ 0, RideSeat::kGunner, 0xFFB01234, 0x0002BF21, 7 }, MT::kReportRide), D(DecodeRide), false });
		s.push_back({ "PlayerRide", Encode(Ride{ 4, RideSeat::kPassenger, 0x00019FD4, 0, 0 }, MT::kPlayerRide), D(DecodeRide), false });
		s.push_back({ "PlayerStates", Encode(PlayerStates{ 99, { { 1, MakeState(1) }, { 2, MakeState(2) } } }), D(DecodePlayerStates) });
		for (const auto type : { MT::kReportDeath, MT::kActorDied }) {
			s.push_back({ "ActorDeath", Encode(ActorDeath{ REF_A, 3, true }, type), D(DecodeActorDeath) });
			s.push_back({ "ActorDeath found dead", Encode(ActorDeath{ .refId = REF_A, .playerId = 3, .foundDead = true }, type), D(DecodeActorDeath) });
			s.push_back({ "ActorDeath in raids", Encode(ActorDeath{ .refId = REF_A, .playerId = 3, .ofRaid = true, .raiders = { 1, 3 } }, type), D(DecodeActorDeath) });
			s.push_back({ "ActorDeath a friend's kill", Encode(ActorDeath{ .refId = REF_A, .playerId = 3, .x = 10.0f, .killerId = 4 }, type), D(DecodeActorDeath) });
		}
		for (const auto type : { MT::kReportHealth, MT::kActorHealth }) {
			s.push_back({ "ActorHealth", Encode(ActorHealth{ REF_A, 0.25f }, type), D(DecodeActorHealth) });
			s.push_back({ "ActorHealth with its maximum", Encode(ActorHealth{ REF_A, 0.25f, 0, 0, 185.0f }, type), D(DecodeActorHealth) });
		}
		for (const auto type : { MT::kReportDamage, MT::kActorDamaged }) {
			s.push_back({ "ActorHealth damage", Encode(ActorHealth{ REF_A, 0.25f, 7, 3 }, type), D(DecodeActorHealth) });
			s.push_back({ "ActorHealth damage by an NPC", Encode(ActorHealth{ .refId = REF_A, .health = 0.25f, .seq = 7, .playerId = 3, .byKind = BlowBy::kNpc, .by = REF_B }, type), D(DecodeActorHealth) });
		}
		for (const auto type : { MT::kReportDamageAnswer, MT::kDamageAnswer }) {
			s.push_back({ "DamageAnswer", Encode(DamageAnswer{ REF_A, 7, 3, DamageAnswer::Why::kHeldTooLong, 0.25f }, type), D(DecodeDamageAnswer) });
		}
		for (const auto type : { MT::kReportWorkshopRequest, MT::kWorkshopRequest }) {
			s.push_back({ "WorkshopRequest build", Encode(WorkshopRequest{ 3, 9, WorkshopRequestOp::kBuild, REF_A, 0x0001D971, { 1.0f, 2.0f, 3.0f }, { 0.0f, 0.0f, 1.5f }, 1.0f, 0, 0 }, type), D(DecodeWorkshopRequest) });
			s.push_back({ "WorkshopRequest wire", Encode(WorkshopRequest{ 3, 10, WorkshopRequestOp::kWire, REF_A, 0, {}, {}, 1.0f, RUNTIME_REF, RUNTIME_REF + 1 }, type), D(DecodeWorkshopRequest) });
			s.push_back({ "WorkshopRequest repair", Encode(WorkshopRequest{ 3, 11, WorkshopRequestOp::kRepair, REF_A, 0, {}, {}, 1.0f, 0, 0, RUNTIME_REF }, type), D(DecodeWorkshopRequest) });
			s.push_back({ "WorkshopRequest assign", Encode(WorkshopRequest{ 3, 11, WorkshopRequestOp::kAssign, REF_A, 0, {}, {}, 1.0f, 0, 0, RUNTIME_REF, REF_B }, type), D(DecodeWorkshopRequest) });
			s.push_back({ "WorkshopRequest supply line", Encode(WorkshopRequest{ 3, 12, WorkshopRequestOp::kSupplyLine, REF_A, 0, {}, {}, 1.0f, 0, 0, 0x0001F222, REF_B }, type), D(DecodeWorkshopRequest) });
			s.push_back({ "WorkshopRequest move", Encode(WorkshopRequest{ 3, 13, WorkshopRequestOp::kTransfer, REF_A, 0, {}, {}, 1.0f, 0, 0, 0x0001F222, REF_B }, type), D(DecodeWorkshopRequest) });
		}
		s.push_back({ "WorkshopRequest build with its own piece", Encode(WorkshopRequest{ 3, WAITING_SEQ | 9, WorkshopRequestOp::kBuild, REF_A, 0x0001D971, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0, RUNTIME_REF, 0, 0, 0, 0, 0x0000003C, { 4.0f, 5.0f, 6.0f } }, MT::kWorkshopRequest), D(DecodeWorkshopRequest) });
		s.push_back({ "WorkshopRequest wire to waiting pieces", Encode(WorkshopRequest{ 3, 14, WorkshopRequestOp::kWire, REF_A, 0, {}, {}, 1.0f, RUNTIME_REF, RUNTIME_REF, 0, 0, 3, 4 }, MT::kReportWorkshopRequest), D(DecodeWorkshopRequest) });
		s.push_back({ "WaitingPieces", Encode(WaitingPieces{ 1, { { RUNTIME_REF, WaitingPiece::State::kWaits, REF_A, 0x0001D971, { 1.0f, 2.0f, 3.0f } }, { RUNTIME_REF + 1, WaitingPiece::State::kMade, REF_A, 0x0001D971, {}, {}, RUNTIME_REF + 2 }, { RUNTIME_REF + 3, WaitingPiece::State::kGone, REF_A, 0x0001D971 } } }), D(DecodeWaitingPieces) });
		for (const auto type : { MT::kReportWorkshopAnswer, MT::kWorkshopAnswer }) {
			s.push_back({ "WorkshopAnswer applied", Encode(WorkshopAnswer{ 9, 3, WorkshopRequestOp::kBuild, WorkshopAnswer::Why::kApplied, REF_A, RUNTIME_REF }, type), D(DecodeWorkshopAnswer) });
			s.push_back({ "WorkshopAnswer refused", Encode(WorkshopAnswer{ 9, 3, WorkshopRequestOp::kWire, WorkshopAnswer::Why::kNoSuchPiece, REF_A, 0 }, type), D(DecodeWorkshopAnswer) });
			s.push_back({ "WorkshopAnswer no such form", Encode(WorkshopAnswer{ 10, 3, WorkshopRequestOp::kBuild, WorkshopAnswer::Why::kNoSuchForm, REF_A, REF_B }, type), D(DecodeWorkshopAnswer) });
			s.push_back({ "WorkshopAnswer no settler", Encode(WorkshopAnswer{ 11, 3, WorkshopRequestOp::kAssign, WorkshopAnswer::Why::kNoSuchSettler, REF_A, 0 }, type), D(DecodeWorkshopAnswer) });
			s.push_back({ "WorkshopAnswer no Local Leader", Encode(WorkshopAnswer{ 12, 3, WorkshopRequestOp::kSupplyLine, WorkshopAnswer::Why::kNoLocalLeader, REF_A, 0 }, type), D(DecodeWorkshopAnswer) });
			s.push_back({ "WorkshopAnswer already linked", Encode(WorkshopAnswer{ 13, 3, WorkshopRequestOp::kSupplyLine, WorkshopAnswer::Why::kAlreadyLinked, REF_A, 0 }, type), D(DecodeWorkshopAnswer) });
		}
		s.push_back({ "ContainerChange", Encode(ContainerChange{ REF_A, 0x0000000F, -12 }, MT::kReportContainer), D(DecodeContainerChange) });
		s.push_back({ "IndexedContainerChange", Encode(IndexedContainerChange{ 17, 2, { REF_A, 0x0000000F, 5 } }), D(DecodeIndexedContainerChange) });
		for (const auto type : { MT::kReportPickup, MT::kRefPickedUp }) {
			s.push_back({ "RefPickedUp", Encode(RefPickedUp{ REF_B }, type), D(DecodeRefPickedUp) });
			s.push_back({ "RefPickedUp placed", Encode(RefPickedUp{ REF_B, 3, true, 0, 0x0000003C, { 1024.5f, -2048.0f, 64.0f } }, type), D(DecodeRefPickedUp) });
		}
		for (const auto type : { MT::kReportRefState, MT::kRefStateChanged }) {
			s.push_back({ "RefState", Encode(RefState{ REF_A, RefState::kYes, RefState::kUnknown }, type), D(DecodeRefState) });
			s.push_back({ "RefStateWasLocked", Encode(RefState{ REF_A, RefState::kUnknown, RefState::kNo, 0, RefState::kWasLocked }, type), D(DecodeRefState) });
		}
		for (const auto type : { MT::kEquipment, MT::kPlayerEquipment }) {
			s.push_back({ "Equipment", Encode(Equipment{ 6, { 0x00011111, 0x00022222, 0x00033333 }, { { 0x00022222, 3, { { 0x00044444, 0, 0 }, { 0x00055555, 1, 2 } } } } }, type), D(DecodeEquipment) });
		}
		s.push_back({ "Claims", Encode(std::vector<ActorClaim>{ { REF_A, ClaimReason::kInteract }, { REF_B, ClaimReason::kCompanion } }), D(DecodeClaims) });
		s.push_back({ "Release", EncodeRelease({ REF_A, REF_B }), D(DecodeRelease) });
		s.push_back({ "Owners", Encode(std::vector<ActorOwner>{ { REF_A, 1 }, { REF_B, 0 } }), D(DecodeOwners) });
		for (const auto type : { MT::kActorStates, MT::kActorStatesRelay }) {
			s.push_back({ "ActorStates", Encode(std::vector<ActorState>{ MakeActorState(0), MakeActorState(1) }, type), D(DecodeActorStates) });
		}
		for (const auto type : { MT::kPlayerHit, MT::kPlayerDamaged }) {
			s.push_back({ "PlayerHit(npc)", Encode(PlayerHit{ 2, 12.5f, false, REF_A }, type), D(DecodePlayerHit) });
			s.push_back({ "PlayerHit(player)", Encode(PlayerHit{ 2, 7.0f, true, 0 }, type), D(DecodePlayerHit) });
			PlayerHit swing{ 2, 12.5f, false, REF_A };
			swing.kind = HitKind::kMelee, swing.weapon = REF_B, swing.attack = "attackPowerStart", swing.flags = 0x40;
			s.push_back({ "PlayerHit(melee)", Encode(swing, type), D(DecodePlayerHit) });
			PlayerHit blast{ 2, 30.0f, false, REF_A };
			blast.kind = HitKind::kExplosion, blast.weapon = REF_B, blast.explosion = 0x0001234A, blast.rawDamage = 90.0f, blast.blast = 5;
			s.push_back({ "PlayerHit(explosion)", Encode(blast, type), D(DecodePlayerHit) });
		}
		for (const auto type : { MT::kReportShot, MT::kShotFired }) {
			s.push_back({ "Shot", Encode(Shot{ 3, REF_A }, type), D(DecodeShot) });
			s.push_back({ "Shot(reload)", Encode(Shot{ 3, 0, ShotAction::kReload }, type), D(DecodeShot) });
			s.push_back({ "Shot(sound)", Encode(Shot{ 3, 0, ShotAction::kShot, 0x0012A3B4 }, type), D(DecodeShot) });
			s.push_back({ "Shot(aim)", Encode(Shot{ 3, 0, ShotAction::kShot, 0x0012A3B4, 1.5f, -12, 0x0001F00D }, type), D(DecodeShot) });
		}
		for (const auto type : { MT::kReportKillMove, MT::kKillMove }) {
			s.push_back({ "KillMove(player)", Encode(KillMove{ 3, 0, REF_A, 0x001EF20D }, type), D(DecodeKillMove) });
			s.push_back({ "KillMove(npc)", Encode(KillMove{ 3, REF_A, REF_B, 0x00047FBE }, type), D(DecodeKillMove) });
		}
		for (const auto type : { MT::kReportVitals, MT::kPlayerVitals }) {
			s.push_back({ "PlayerVitals", Encode(PlayerVitals{ 3, 42.5f, true }, type), D(DecodePlayerVitals) });
		}
		for (const auto type : { MT::kReportPlayerGrab, MT::kPlayerGrab }) {
			s.push_back({ "PlayerGrab", Encode(PlayerGrab{ 3, REF_A, 2, 0x001A6D8F, 7 }, type), D(DecodePlayerGrab) });
			s.push_back({ "PlayerGrab(kill)", Encode(PlayerGrab{ 3, REF_A, 2, 0x00024F16, 7, 0, KillBlow{ 80.0f, HitKind::kMelee, 0x0000F1A2, "attackStart", 1u << 17 } }, type), D(DecodePlayerGrab) });
			s.push_back({ "PlayerGrab(over)", Encode(PlayerGrab{ 3, REF_A, 2, 0x001A6D8F, 7, 2 }, type), D(DecodePlayerGrab) });
		}
		for (const auto type : { MT::kReportStatus, MT::kPlayerStatus }) {
			s.push_back({ "PlayerStatus", Encode(PlayerStatus{ 3, 0x0001D5E0, 0x0001A2B3, 87, 42, true, true, false, false, 0 }, type), D(DecodePlayerStatus) });
			s.push_back({ "PlayerStatus(armor)", Encode(PlayerStatus{ 3, 0x0001D5E0, 0, 87, 42, false, false, false, true, 0x0017F6E4, REF_A }, type), D(DecodePlayerStatus) });
			PlayerStatus seated{ 3, 0x0001D5E0, 0x0001A2B3, 87, 42 };
			seated.seat = Seat{ .ref = REF_B, .base = 0x0004A0F5, .x = 1200.0f, .y = -350.0f, .z = 64.0f };
			s.push_back({ "PlayerStatus(seat)", Encode(seated, type), D(DecodePlayerStatus) });
			PlayerStatus inPipboy{ 3, 0x0001D5E0, 0x0001A2B3, 87, 42 };
			inPipboy.menu = MenuKind::kPipboy;
			s.push_back({ "PlayerStatus(menu)", Encode(inPipboy, type), D(DecodePlayerStatus) });
			PlayerStatus talking{ 3, 0x0001D5E0, 0x0001A2B3, 87, 42 };
			talking.menu = MenuKind::kTalking;
			talking.talkingTo = REF_A;
			s.push_back({ "PlayerStatus(talking)", Encode(talking, type), D(DecodePlayerStatus) });
		}
		for (const auto type : { MT::kReportTime, MT::kWorldTime }) {
			s.push_back({ "WorldTime", Encode(WorldTime{ 1, 13.5f, 21.75f, 0x3C, 0x0001F2A3, 0x0002B52A, 0.25f, 0x0002A1B2, -4096.5f, 8192.25f }, type), D(DecodeWorldTime) });
		}
		for (const auto type : { MT::kPing, MT::kPinged }) {
			s.push_back({ "Ping", Encode(Ping{ 1, 0, 0x3C, 100.0f, -200.0f, 300.5f }, type), D(DecodePing) });
			s.push_back({ "Ping(actor)", Encode(Ping{ 1, 0, 0x3C, 100.0f, -200.0f, 300.5f, PingKind::kActor, REF_A, 0x0001B56D, "Raider" }, type), D(DecodePing) });
			s.push_back({ "Ping(item)", Encode(Ping{ 1, 0x0001A2B3, 0, 1.0f, 2.0f, 3.0f, PingKind::kItem, REF_B, 0x00023736, "Stimpak" }, type), D(DecodePing) });
			s.push_back({ "Ping(player)", Encode(Ping{ 1, 0, 0x3C, 5.0f, 6.0f, 7.0f, PingKind::kPlayer, 2, 0, "" }, type), D(DecodePing) });
		}
		s.push_back({ "BossShield", Encode(BossShield{ 0x0400A52F, 0.75f }), D(DecodeBossShield) });
		s.push_back({ "PlayerFactions", Encode(PlayerFactions{ 1, { { 0x0005E558, 0 }, { 0x00068043, 2 } } }), D(DecodePlayerFactions) });
		s.push_back({ "Sneak", Encode(Sneak{ Sneak::kSelf, 2, { 7, 3, 0.5f, 30, 40, 0.8f, -2, 0.5f, 75, true, true, true }, {} }), D(DecodeSneak) });
		s.push_back({ "Sneak(seen)", Encode(Sneak{ Sneak::kSeen, 2, {}, { { 0x0001F3A2, 40 }, { 0xFF000123, -100 } } }), D(DecodeSneak) });
		for (const auto type : { MT::kPingWord, MT::kPingWordOf }) {
			s.push_back({ "PingWord", Encode(PingWord{ 1, 1 }, type), D(DecodePingWord) });
			s.push_back({ "PingWord(answer)", Encode(PingWord{ 1, PingWord::ON_MY_WAY, 2 }, type), D(DecodePingWord) });
			s.push_back({ "PingWord(gone)", Encode(PingWord{ 1, PingWord::GONE }, type), D(DecodePingWord) });
		}
		s.push_back({ "Placing", Encode(Placing{ 1, 7, 0x0001D971, 0, 0x3C, { 100.0f, -200.0f, 300.5f }, { 0.0f, 0.0f, 1.5f }, 1.0f, true }), D(DecodePlacing) });
		s.push_back({ "Placing(indoors)", Encode(Placing{ 1, 8, 0x0001D971, 0x0001A2B3, 0, { 1.0f, 2.0f, 3.0f }, {}, 0.5f, false }), D(DecodePlacing) });
		s.push_back({ "Placing(ended)", Encode(Placing{ 1, 9 }), D(DecodePlacing) });
		s.push_back({ "Vehicle(driving)", Encode(Vehicle{ 1, 7, 0x0001D971, true }), D(DecodeVehicle) });
		s.push_back({ "Vehicle(parked)", Encode(Vehicle{ 1, 8, 0x0001D971, false, 0, 0x3C, { 100.0f, -200.0f, 300.5f }, { 0.1f, 0.0f, 1.5f } }), D(DecodeVehicle) });
		s.push_back({ "Vehicle(gone)", Encode(Vehicle{ 1, 9 }), D(DecodeVehicle) });
		for (const auto type : { MT::kReportLine, MT::kLineSpoken }) {
			s.push_back({ "Line", Encode(Line{ 1, REF_A, "Welcome to Diamond City!" }, type), D(DecodeLine) });
			s.push_back({ "Line", Encode(Line{ 1, REF_A, "Welcome to Diamond City!", 0x0002A2B3, 1, 0x0002F7A1 }, type), D(DecodeLine) });
		}
		for (const auto type : { MT::kHeartbeat, MT::kHeartbeatAck }) {
			s.push_back({ "Heartbeat", Encode(Heartbeat{ 0xDEADBEEF }, type), D(DecodeHeartbeat) });
		}
		for (const auto type : { MT::kReportXp, MT::kPartyXp }) {
			s.push_back({ "XpGain", Encode(XpGain{ 2, 37.5f }, type), D(DecodeXpGain) });
		}
		for (const auto type : { MT::kReportMarkers, MT::kMarkersFound }) {
			s.push_back({ "Markers", Encode(MarkersFound{ 2, { { REF_A, 1 }, { REF_B, 3 } } }, type), D(DecodeMarkers) });
		}
		for (const auto type : { MT::kVoice, MT::kVoiceRelay }) {
			s.push_back({ "Voice", Encode(VoiceData{ 2, { 1, 2, 3, 4, 5, 0, 255 } }, type), D(DecodeVoice) });
		}
		s.push_back({ "ReportAsk", Encode(ReportAsk{}), D(DecodeReportAsk) });
		s.push_back({ "ReportAsked", Encode(ReportAsked{ 4, 2, true }), D(DecodeReportAsked) });
		s.push_back({ "ReportAnswer", Encode(ReportAnswer{ 4, 2, ReportWord::kYes, 70000 }), D(DecodeReportAnswer) });
		s.push_back({ "ReportPiece", Encode(ReportPiece{ 4, 2, 8192, { 'l', 'o', 'g', '\n' } }), D(DecodeReportPiece) });
		for (const auto type : { MT::kRevive, MT::kRevived }) {
			s.push_back({ "Revive", Encode(Revive{ 5 }, type), D(DecodeRevive) });
		}
		for (const auto type : { MT::kReportQuestDone, MT::kQuestDone }) {
			s.push_back({ "QuestDone", Encode(QuestDone{ 5, 0x0001ED86 }, type), D(DecodeQuestDone) });
		}
		for (const auto type : { MT::kReportQuestStage, MT::kQuestStage }) {
			s.push_back({ "QuestStage", Encode(QuestStage{ 0x0001ED86, 30 }, type), D(DecodeQuestStage) });
			s.push_back({ "QuestStage with globals", Encode(QuestStage{ 0x01000805, 8, 0, { { 0x0100D370, 2.0f }, { 0x0103E418, 1.0f } } }, type), D(DecodeQuestStage) });
		}
		for (const auto type : { MT::kReportNpcEquipment, MT::kNpcEquipment }) {
			s.push_back({ "NpcEquipment", Encode(NpcEquipment{ 2, REF_A, { 0x00024F55, 0x000B3F4E } }, type), D(DecodeNpcEquipment) });
			s.push_back({ "NpcEquipment(robot, in a frame)", Encode(NpcEquipment{ 2, REF_A, { 0x00024F55 }, true, { { 0x0100A1B2, 0, 1 }, { 0x0100A1B3, 2, 0 } }, 0x0002DB1A }, type), D(DecodeNpcEquipment) });
			s.push_back({ "NpcEquipment(rolled gear)", Encode(NpcEquipment{ .playerId = 2, .refId = REF_A, .items = { 0x00024F55, 0x000B3F4E }, .rolledRead = true, .carried = { 0x0001F66B }, .mods = { { 0x00024F55, 4, { { 0x0100A1B2, 0, 1 } } } }, .counts = { { 0x0001F66B, 2 } } }, type), D(DecodeNpcEquipment) });
		}
		for (const auto type : { MT::kReportNpcIdentity, MT::kNpcIdentity }) {
			NpcIdentity roll{ .playerId = 2, .refId = REF_A, .originalBase = 0x0002A1B4, .level = 21, .flags = NpcIdentity::kLegendary, .mask = 0b0000'1000'1001 };
			roll.templates[0] = 0x0002A1B5;
			roll.templates[3] = 0x0002A1B6;
			roll.templates[7] = 0x0002A1B5;
			s.push_back({ "NpcIdentity", Encode(roll, type), D(DecodeNpcIdentity) });
			s.push_back({ "NpcIdentityFactions", Encode(NpcIdentity{ .playerId = 2, .refId = RUNTIME_REF, .level = 8, .flags = NpcIdentity::kFactions, .factions = { { 0x0001BCC0, 0 }, { 0x00058302, 1 } } }, type), D(DecodeNpcIdentity) });
			s.push_back({ "NpcIdentityVendor", Encode(NpcIdentity{ .playerId = 2, .refId = REF_A, .flags = NpcIdentity::kVendorFactions, .factions = { { 0x0006E7A1, 0 } } }, type), D(DecodeNpcIdentity) });
		}
		{
			NpcIdentity roll{ .playerId = 2, .refId = REF_A, .originalBase = 0x0002A1B4, .level = 21, .mask = 0b0000'0000'0001 };
			roll.templates[0] = 0x0002A1B5;
			s.push_back({ "NpcIdentities", Encode(std::vector<NpcIdentity>{ roll, NpcIdentity{ .playerId = 3, .refId = REF_B, .level = 4 } }), D(DecodeNpcIdentities) });
			s.push_back({ "RollLives", Encode(std::vector<RollLife>{ { REF_A, 1 }, { REF_B, 3 } }), D(DecodeRollLives) });
		}
		for (const auto type : { MT::kReportFace, MT::kPlayerFace }) {
			s.push_back({ "Face", Encode(MakeFace(), type), D(DecodeFace) });
		}
		for (const auto type : { MT::kReportWorkshopItem, MT::kWorkshopItem }) {
			s.push_back({ "WorkshopItem", Encode(MakeWorkshopItem(), type), D(DecodeWorkshopItem) });
		}
		auto wire = MakeWorkshopItem();
		wire.wire = WireShape{ { -62.7f, 24.0f, 37.8f }, 0.05f, 1.5f };
		s.push_back({ "WorkshopItem (wire)", Encode(wire, MT::kWorkshopItem), D(DecodeWorkshopItem) });
		s.push_back({ "WorkshopItems", Encode(std::vector<WorkshopItem>{ MakeWorkshopItem(), wire }), D(DecodeWorkshopItems) });
		s.push_back({ "OwnWorkshopItems", Encode(std::vector<WorkshopItem>{ MakeWorkshopItem(), wire }, MT::kOwnWorkshopItems), D(DecodeWorkshopItems) });
		{
			auto gone = MakeWorkshopItem();
			gone.op = WorkshopOp::kScrapped;
			s.push_back({ "WorkshopGone", Encode(std::vector<WorkshopItem>{ gone }, MT::kReportWorkshopGone), D(DecodeWorkshopItems) });
		}
		for (const auto type : { MT::kReportWorkshopPower, MT::kWorkshopPower }) {
			s.push_back({ "PowerStates", Encode(PowerStates{ 2, { { 0xFF000042, true }, { RUNTIME_REF, false } } }, type), D(DecodePowerStates) });
		}
		for (const auto type : { MT::kReportBuiltStates, MT::kBuiltStates }) {
			s.push_back({ "BuiltStates", Encode(BuiltStates{ 2, { { 0xFF000042, true }, { RUNTIME_REF, false } } }, type), D(DecodeBuiltStates) });
		}
		for (const auto type : { MT::kReportBuiltAnims, MT::kBuiltAnims }) {
			s.push_back({ "BuiltAnims", Encode(BuiltAnims{ 2, { { 0xFF000042, true, "Manufacture" }, { RUNTIME_REF, false, "Level02" } } }, type), D(DecodeBuiltAnims) });
		}
		s.push_back({ "MachineMoves", Encode(MachineMoves{ { { RUNTIME_REF, 0x0001F276, 12 }, { 0xFF000042, 0x000731A4, -4 } } }), D(DecodeMachineMoves) });
		s.push_back({ "BuiltContents", Encode(BuiltContents{ 3, RUNTIME_REF, 17, true, 6, { { 0x0001F276, 12 }, { 0x000731A4, 0 } } }), D(DecodeBuiltContents) });
		for (const auto type : { MT::kReportWorkshopDamage, MT::kWorkshopDamage }) {
			s.push_back({ "PieceDamages", Encode(PieceDamages{ 2, { { 0xFF000042, 120.0f, true }, { RUNTIME_REF, NO_PIECE_HEALTH, false } } }, type), D(DecodePieceDamages) });
		}
		for (const auto type : { MT::kReportWorkshopResources, MT::kWorkshopResources }) {
			s.push_back({ "ResourceStates", Encode(ResourceStates{ 2, { { 0xFF000042, { 0.5f, 0, 0, 0, 0, 0 } }, { RUNTIME_REF, { 0, 3, 0, 1, 0, 2 } } } }, type), D(DecodeResourceStates) });
		}
		for (const auto type : { MT::kReportTerminalChoice, MT::kTerminalChoice }) {
			s.push_back({ "TerminalChoice", Encode(TerminalChoice{ 2, 1, 2, 90 }, type), D(DecodeTerminalChoice) });
		}
		// The report stands beside where the PlayerState sample (MakeState(3)) puts its sender: a server believes it.
		for (const auto type : { MT::kReportDestruction, MT::kDestructions }) {
			s.push_back({ "Destructions", Encode(Destructions{ 2, { { 0x0001B8AA, 249.5f, true, true, 0x0001A2B6, 0x0000003C, 1300.0f, -900.0f, 42.0f }, { 0x000A1B2C, 0.0f, false, false } } }, type), D(DecodeDestructions) });
		}
		for (const auto type : { MT::kReportExplosion, MT::kExplosion }) {
			s.push_back({ "Explosion", Encode(Explosion{ 3, 0x0001D2EE, -59420.5f, 72560.25f, 6174.0f, 0, 0x0000003C, REF_B }, type), D(DecodeExplosion) });
		}
		for (const auto type : { MT::kReportActivation, MT::kActivation }) {
			s.push_back({ "Activation", Encode(Activation{ 2, 0x000A1B2C }, type), D(DecodeActivation) });
			s.push_back({ "Activation (a lift's button)", Encode(Activation{ .playerId = 2, .refId = 0x000A1B2C, .floor = LiftFloor::kTop }, type), D(DecodeActivation) });
			s.push_back({ "Activation (a built piece)", Encode(Activation{ 2, RUNTIME_REF, 3, BuiltWant::kOpen }, type), D(DecodeActivation) });
			s.push_back({ "Activation (a part of a built piece)", Encode(Activation{ 2, RUNTIME_REF, 3, BuiltWant::kPart, 0x000A1B2C }, type), D(DecodeActivation) });
		}
		s.push_back({ "TrapState", Encode(TrapState{ 2, 0x00181819, TrapState::kFired, 0, 0x0000003C, -59420.5f, 72560.25f, 6174.0f }), D(DecodeTrapState) });
		s.push_back({ "TrapStates(live)", Encode(TrapStates{ true, { TrapState{ 2, 0x00181819, TrapState::kDisarmed, 0x0001A2B3, 0, 120.0f, -40.5f, 6.0f } } }), D(DecodeTrapStates) });
		s.push_back({ "TrapState(sprung)", Encode(TrapState{ 0, 0x0016563D, TrapState::kSprung, 0x00074D28, 0, 12.0f, -8.5f, 96.0f }), D(DecodeTrapState) });
		s.push_back({ "TrapStates(live, sprung)", Encode(TrapStates{ true, { TrapState{ 1, 0x0016563D, TrapState::kSprung, 0x00074D28, 0, 12.0f, -8.5f, 96.0f } } }), D(DecodeTrapStates) });
		s.push_back({ "TrapStates", Encode(TrapStates{ false, { TrapState{ 0, 0x00181819, TrapState::kFired, 0, 0x0000003C, -59420.5f, 72560.25f, 6174.0f },
			TrapState{ 3, 0x0010BE7F, TrapState::kTaken, 0x0001A2B3, 0, 1.0f, 2.0f, 3.0f } } }), D(DecodeTrapStates) });
		for (const auto type : { MT::kReportObjectHold, MT::kObjectHeld }) {
			s.push_back({ "ObjectHold", Encode(ObjectHold{ 2, 0x000A1B2C, 77, { 4.5f, 95.0f, 110.25f }, { 0.1f, -0.2f, 1.5f } }, type), D(DecodeObjectHold) });
		}
		for (const auto type : { MT::kReportObjectRest, MT::kObjectRested }) {
			s.push_back({ "ObjectLetGo", Encode(ObjectRest{ 2, 0x000A1B2C, ObjectRestKind::kLetGo, 77, 0, 0x0000003C, { -59420.5f, 72560.25f, 6174.0f }, { 0.0f, 0.5f, 3.0f }, { 120.0f, 300.5f, 80.0f } }, type), D(DecodeObjectRest) });
			s.push_back({ "ObjectRest", Encode(ObjectRest{ 2, 0x000A1B2C, ObjectRestKind::kRest, 0, 0x0001F2A3, 0, { 120.0f, -40.5f, 6.0f }, { 1.5f, 0.0f, -2.0f }, {} }, type), D(DecodeObjectRest) });
		}
		for (const auto type : { MT::kReportSpawn, MT::kSpawned }) {
			s.push_back({ "Spawn", Encode(Spawn{ 2, RUNTIME_REF, 0x0001D4D2, 0, 0x0000003C, -59420.5f, 72560.25f, 6174.0f, 1.5f }, type), D(DecodeSpawn) });
			// A quest alias's creature (Salem's first mirelurk: DN083_Barney, alias 26).
			s.push_back({ "Spawn", Encode(Spawn{ 2, RUNTIME_REF, 0x001243FF, 0, 0x0000003C, -59420.5f, 72560.25f, 6174.0f, 1.5f, 0x001243D6, 26, SpawnKind::kQuestActor }, type), D(DecodeSpawn) });
			// A random encounter's actor (RESceneLC01's accused, alias 3), shared calm.
			s.push_back({ "Spawn", Encode(Spawn{ 2, RUNTIME_REF, 0x0017E78C, 0, 0x0000003C, -59420.5f, 72560.25f, 6174.0f, 1.5f, 0x0017E729, 3, SpawnKind::kEncounter }, type), D(DecodeSpawn) });
			// A settler the host's game made at run time, named with its settlement's workbench (Sanctuary's).
			s.push_back({ "Spawn", Encode(Spawn{ 2, RUNTIME_REF, 0x00020593, 0, 0x0000003C, -59420.5f, 72560.25f, 6174.0f, 1.5f, 0x000250FE, 0, SpawnKind::kSettler }, type), D(DecodeSpawn) });
			s.push_back({ "Spawn", Encode(Spawn{ 2, RUNTIME_REF, 0x000A9AAF, 0, 0x0000003C, -59420.5f, 72560.25f, 6174.0f, 1.5f, 0, 0, SpawnKind::kFrame }, type), D(DecodeSpawn) });
		}
		for (const auto type : { MT::kRename, MT::kRenamed }) {
			s.push_back({ "Rename", Encode(Rename{ 2, "\xD0\x9D\xD0\xB5\xD0\xB9\xD1\x82" }, type), D(DecodeRename) });  // "Нейт"
		}
		for (const auto type : { MT::kReportRadiantStart, MT::kRadiantStarted }) {
			s.push_back({ "RadiantStart", Encode(RadiantStart{ 2, 0x00098136, 7, { { 20, 0, 0x0001F0C9 }, { 9, 0, RUNTIME_REF }, { 4, 1, 0x0001F228 }, { 6, 0, RADIANT_UNSHARED_REF }, { 19, 0, 0 } }, { 10, 20, 50 }, RADIANT_INTRO_PRESTON }, type), D(DecodeRadiantStart) });
		}
		for (const auto type : { MT::kReportRadiantStage, MT::kRadiantStage }) {
			s.push_back({ "RadiantStage", Encode(RadiantStage{ 2, 0x00098136, 3, 7, 400 }, type), D(DecodeRadiantStage) });
		}
		s.push_back({ "LoadOrderRequest", Encode(LoadOrderRequest{}), D(DecodeLoadOrderRequest) });
		s.push_back({ "HostCommand", Encode(HostCommand{ HostAction::kSetPassword, 2, 0x0123456789ABCDEFull, "hunter2" }), D(DecodeHostCommand) });
		s.push_back({ "HostCommandRules", Encode(HostCommand{ .action = HostAction::kSetRules, .rules = { SessionRules{ .maxRevives = 3 }, true, false, 0.5f, 6, false } }), D(DecodeHostCommand) });
		s.push_back({ "SetBuilders", Encode(SetBuilders{ BuildRule::kChosen, { { 2, true }, { 3, false } } }), D(DecodeSetBuilders) });
		s.push_back({ "BuildRight", Encode(BuildRight{ 2, true, true }), D(DecodeBuildRight) });
		s.push_back({ "HostInfoRequest", Encode(HostInfoRequest{}), D(DecodeHostInfoRequest) });
		s.push_back({ "Removed", Encode(Removed{ RemovedReason::kBanned }), D(DecodeRemoved) });
		s.push_back({ "HostInfo", Encode(HostInfo{ true, true, HostResult::kDone, HostAction::kBan, 2,
			{ { 0x1111222233334444ull, "~3fa2c1", "\xD0\x9D\xD0\xB5\xD0\xB9\xD1\x82", 1792000000 }, { 0x5555666677778888ull, "~0b1c2d", "", 1792000100 } },
			{ { 7, "Alice" }, { 9, "ÐÐµÐ¹Ñ" } } }), D(DecodeHostInfo) });
		s.push_back({ "Challenge", Encode(Challenge{ std::vector<std::uint8_t>(CHALLENGE_SALT_SIZE, 0x11), std::vector<std::uint8_t>(CHALLENGE_NONCE_SIZE, 0x22) }), D(DecodeChallenge) });
		s.push_back({ "JoinWait", Encode(JoinWait{}), D(DecodeJoinWait) });
		s.push_back({ "PasswordProof", Encode(PasswordProof{ std::vector<std::uint8_t>(PROOF_SIZE, 0x33) }), D(DecodePasswordProof) });
		s.push_back({ "LoadOrder", Encode(LoadOrder{ { "Fallout4.esm", "DLCCoast.esm", "MyMod.esp", std::string{ LIGHT_PLUGINS }, "Light.esl" }, { "HDTextures.esm" } }), D(DecodeLoadOrder) });
		for (const auto type : { MT::kReportTrade, MT::kTrade }) {
			s.push_back({ "Trade", Encode(Trade{ 9, MakeDrop() }, type), D(DecodeTrade) });
		}
		for (const auto type : { MT::kReportDrop, MT::kDropPlaced }) {
			s.push_back({ "Drop", Encode(MakeDrop(), type), D(DecodeDroppedItem) });
			DroppedItem plain{ .nonce = 7, .base = 0x0001F276, .count = 120, .templateIndex = 0xFFFF, .cell = 0x0001A2B3 };
			s.push_back({ "Drop(plain)", Encode(plain, type), D(DecodeDroppedItem) });
			auto gift = MakeDrop();
			gift.holder = 0x0001D9F6;  // a chest: a gift (bContainerGifts)
			s.push_back({ "Drop(gift)", Encode(gift, type), D(DecodeDroppedItem) });
			auto built = MakeDrop();
			built.holder = 0xFF000A21;  // a chest player 2 built: a gift in a built holder (0.30.0)
			built.holderBuilder = 2;
			s.push_back({ "Drop(built gift)", Encode(built, type), D(DecodeDroppedItem) });
		}
		s.push_back({ "ClaimDrop", Encode(ClaimDrop{ 4, DropClaim::kGiveBack }), D(DecodeClaimDrop) });
		// The dropper's game swapped its item for a copy: drop 1, the first a fresh server numbers (the Drop above, from a
		// hostile client in ServerHostileTests), lies there for the others then.
		s.push_back({ "ClaimDrop(placed)", Encode(ClaimDrop{ 1, DropClaim::kPlaced }), D(DecodeClaimDrop) });
		s.push_back({ "ClaimDrop(kept)", Encode(ClaimDrop{ 9, DropClaim::kKept }), D(DecodeClaimDrop) });
		s.push_back({ "DropGone", Encode(DropGone{ 4, 2 }), D(DecodeDropGone) });
		s.push_back({ "DropRecord", Encode(DropRecord{ 0x1122334455667788ull, { 7, 8 }, { 3 } }), D(DecodeDropRecord) });
		s.push_back({ "DropList", Encode(DropList{ false, { MakeDrop(), MakeDrop() } }), D(DecodeDropList) });
		s.push_back({ "DropList(empty)", Encode(DropList{}), D(DecodeDropList) });
		s.push_back({ "PluginTable", Encode(PluginTable{ { "Fallout4.esm", "DLCCoast.esm", "MyMod.esp", std::string{ LIGHT_PLUGINS }, "Light.esl" } }), D(DecodePluginTable) });
		s.push_back({ "WorldState", Encode(MakeWorldState()), D(DecodeWorldState) });
		for (const auto type : { MT::kReportStorage, MT::kStorageContents, MT::kStorageEarlier }) {
			s.push_back({ "StorageListing", Encode(StorageListing{ REF_A, 41, { { 0x0001F276, 120 }, { 0x0004835D, 3 } }, StorageListing::kHostUsed }, type), D(DecodeStorageListing) });
			s.push_back({ "StorageListing(empty)", Encode(StorageListing{ REF_B, 0, {} }, type), D(DecodeStorageListing) });
		}
		s.push_back({ "StorageView", Encode(StorageView{ REF_A, true }), D(DecodeStorageView) });
		s.push_back({ "StorageView(closed)", Encode(StorageView{ REF_A, false }), D(DecodeStorageView) });
		s.push_back({ "StorageOwners", Encode(StorageOwners{ { { REF_A, 1, 0 }, { REF_B, 1, 17 } } }), D(DecodeStorageOwners) });
		s.push_back({ "StorageOwners(given back)", Encode(StorageOwners{ { { REF_A, 0, 9 } } }), D(DecodeStorageOwners) });
		s.push_back({ "StorageRelease", Encode(StorageRelease{ REF_A }), D(DecodeStorageRelease) });
		for (const auto type : { MT::kReportBenchLinks, MT::kBenchLinks }) {
			s.push_back({ "BenchLinks", Encode(BenchLinks{ REF_A, { REF_B, 0x0002'50FF } }, type), D(DecodeBenchLinks) });
		}
		s.push_back({ "CompanionReport", Encode(CompanionReport{ REF_A, true }), D(DecodeCompanionReport) });
		s.push_back({ "CompanionReport(let go)", Encode(CompanionReport{ REF_B, false }), D(DecodeCompanionReport) });
		s.push_back({ "CompanionOwner", Encode(CompanionOwner{ REF_A, 2, CompanionState::kOwner }), D(DecodeCompanionOwner) });
		s.push_back({ "CompanionOwner(held)", Encode(CompanionOwner{ REF_A, 3, CompanionState::kHeld }), D(DecodeCompanionOwner) });
		s.push_back({ "CompanionOwner(free)", Encode(CompanionOwner{ REF_B, 0, CompanionState::kFree }), D(DecodeCompanionOwner) });
		for (const auto type : { MT::kReportSettlementAttack, MT::kSettlementAttack }) {
			s.push_back({ "SettlementAttack", Encode(SettlementAttack{ REF_A, 0x001125E2, 0x0001F228, AttackPhase::kUnderway, AttackOutcome::kNone }, type), D(DecodeSettlementAttack) });
			s.push_back({ "SettlementAttack(over)", Encode(SettlementAttack{ REF_A, 0x001125E2, 0, AttackPhase::kOver, AttackOutcome::kDefended }, type), D(DecodeSettlementAttack) });
		}
		for (const auto type : { MT::kReportSettlementOwner, MT::kSettlementOwner }) {
			s.push_back({ "SettlementOwner", Encode(SettlementOwner{ REF_A, true }, type), D(DecodeSettlementOwner) });
			s.push_back({ "SettlementOwner(forget)", Encode(SettlementOwner{ 0, false }, type), D(DecodeSettlementOwner) });
		}
		for (const auto type : { MT::kReportBenchNumbers, MT::kBenchNumbers }) {
			s.push_back({ "BenchNumbers", Encode(BenchNumbers{ { BenchFigures{ REF_A, BenchFigures::kHosts | BenchFigures::kFoodShort, 5, 3, 2, 6, 8, 2, 3, 55, 50, 81, 0, 1 }, BenchFigures{ .bench = REF_B } } }, type), D(DecodeBenchNumbers) });
			s.push_back({ "BenchNumbers(forget)", Encode(BenchNumbers{}, type), D(DecodeBenchNumbers) });
		}
		for (const auto type : { MT::kReportSettlerJobs, MT::kSettlerJobs }) {
			s.push_back({ "SettlerJobs", Encode(SettlerJobs{ REF_A, { { REF_B, 2 }, { RUNTIME_REF, SettlerJob::JOB_UNKNOWN } } }, type), D(DecodeSettlerJobs) });
			s.push_back({ "SettlerJobs(forget)", Encode(SettlerJobs{}, type), D(DecodeSettlerJobs) });
		}
		for (const auto type : { MT::kReportTakenPieces, MT::kTakenPieces }) {
			s.push_back({ "TakenPieces", Encode(TakenPieces{ REF_A, { REF_B, RUNTIME_REF } }, type), D(DecodeTakenPieces) });
			s.push_back({ "TakenPieces(forget)", Encode(TakenPieces{}, type), D(DecodeTakenPieces) });
		}
		for (const auto type : { MT::kReportSettlers, MT::kSettlers }) {
			s.push_back({ "BenchSettlers", Encode(BenchSettlers{ REF_A, { REF_B, RUNTIME_REF } }, type), D(DecodeBenchSettlers) });
			s.push_back({ "BenchSettlers(none)", Encode(BenchSettlers{ REF_A, {} }, type), D(DecodeBenchSettlers) });
			s.push_back({ "BenchSettlers(forget)", Encode(BenchSettlers{}, type), D(DecodeBenchSettlers) });
		}
		s.push_back({ "OwnSettlements", Encode(OwnSettlements{ { { REF_A, 0, 0x3C, 1.0f, -2.0f, 3.0f }, { REF_B, 0x1F0, 0, 0.0f, 0.0f, 0.0f } } }), D(DecodeOwnSettlements) });
		s.push_back({ "OwnSettlements(none)", Encode(OwnSettlements{}), D(DecodeOwnSettlements) });
		s.push_back({ "OwnSettlements(raids)", Encode(OwnSettlements{ .raids = { { .bench = REF_A, .settlers = { REF_A, REF_B } }, { .bench = REF_A, .settlers = { REF_A }, .over = true } }, .tellsOwned = false, .tellsRaids = true }), D(DecodeOwnSettlements) });
		s.push_back({ "SettlementRunners", Encode(SettlementRunners{ { { REF_A, 2 }, { REF_B, 3 } } }), D(DecodeSettlementRunners) });
		s.push_back({ "SettlementRunners(raids)", Encode(SettlementRunners{ { { REF_A, 2 } }, { { .bench = REF_A, .raider = 1, .settlers = { REF_B } }, { .bench = REF_A, .raider = 3 } } }), D(DecodeSettlementRunners) });
		s.push_back({ "SettlementRunners(none)", Encode(SettlementRunners{}), D(DecodeSettlementRunners) });
		s.push_back({ "RaidGoals", Encode(RaidGoals{ .raider = 2, .bench = REF_A, .quest = REF_B, .goals = { { 10, "Goal one" }, { 20, "" }, { 30, "\xC3\x9C" } } }), D(DecodeRaidGoals) });
		s.push_back({ "RaidGoals(none)", Encode(RaidGoals{ .bench = REF_A, .quest = REF_B }), D(DecodeRaidGoals) });
		s.push_back({ "RaidGoals(won)", Encode(RaidGoals{ .raider = 2, .bench = REF_A, .quest = REF_B, .end = RaidEnd::kWon }), D(DecodeRaidGoals) });
		for (const auto type : { MT::kReportClearedPieces, MT::kClearedPieces }) {
			s.push_back({ "ClearedPieces", Encode(ClearedPieces{ REF_A, true, { REF_B } }, type), D(DecodeClearedPieces) });
			s.push_back({ "ClearedPieces(standing)", Encode(ClearedPieces{ REF_A, false, { REF_B } }, type), D(DecodeClearedPieces) });
		}
		for (const auto type : { MT::kReportHostSettlements, MT::kHostSettlements }) {
			s.push_back({ "HostSettlements", Encode(HostSettlements{ 1, { REF_A, REF_B } }, type), D(DecodeHostSettlements) });
			s.push_back({ "HostSettlements(forget)", Encode(HostSettlements{}, type), D(DecodeHostSettlements) });
		}
		for (const auto type : { MT::kReportRackWeapons, MT::kRackWeapons }) {
			auto gun = MakeDrop();
			gun.dropId = 0;
			gun.ownerId = 0;
			gun.nonce = 0;
			gun.health = -1.0f;
			// Its rack: a plugin's base (REF_B's plugin), where it stands, beside the weapon.
			const RackWeapon onRack{ RUNTIME_REF, gun, 0.0f, 1.5707964f, -3.1f, REF_B, gun.x + 20.0f, gun.y - 4.5f, gun.z - 40.0f };
			s.push_back({ "RackWeapons", Encode(RackWeapons{ 2, { onRack } }, type), D(DecodeRackWeapons) });
			s.push_back({ "RackWeapons(none)", Encode(RackWeapons{}, type), D(DecodeRackWeapons) });
		}
		for (const auto type : { MT::kReportRackGear, MT::kRackGear }) {
			s.push_back({ "RackGears", Encode(RackGears{ 2, { { RUNTIME_REF, { REF_A, REF_B }, { { REF_B, 2, { { REF_A, 1, 3 } } } } }, { 0xFF000042, {}, {} } } }, type), D(DecodeRackGears) });
		}
		s.push_back({ "TimeScale", Encode(TimeScale{ 0, kTimeVats | kTimeSlowed, 0.04f }), D(DecodeTimeScale) });
		s.push_back({ "TimeScale(full speed)", Encode(TimeScale{ 0, 0, 1.0f }), D(DecodeTimeScale) });
		s.push_back({ "TimeScale(on Jet)", Encode(TimeScale{ 0, kTimeSlowed, 0.3f, 2.0f }), D(DecodeTimeScale) });
		s.push_back({ "TimeScales", Encode(TimeScales{ 0.3f, { { 2, kTimeVats | kTimeSlowed, 0.3f }, { 3, kTimeSlowed, 0.3f, 2.0f } } }), D(DecodeTimeScales) });
		s.push_back({ "TimeScales(off, empty)", Encode(TimeScales{ 0.0f, {} }), D(DecodeTimeScales) });
		s.push_back({ "QuestReward(line)", Encode(QuestReward{ 0, 0, RewardKind::kLine, REF_A, REF_B, 0, { { 0x0000000F, 200 }, { 0x00033778, 4 } } }), D(DecodeQuestReward) });
		s.push_back({ "QuestReward(stage)", Encode(QuestReward{ 7, 2, RewardKind::kStage, REF_A, 30, 150, { { 0x0000000F, 50 } }, 0x5EED0001 }, MT::kQuestReward), D(DecodeQuestReward) });
		s.push_back({ "QuestReward(xp only)", Encode(QuestReward{ 0, 0, RewardKind::kStage, REF_A, 1000, 300, {} }), D(DecodeQuestReward) });
		s.push_back({ "OthersTook", Encode(OthersTook{ REF_A, 0x0000000F, 12 }), D(DecodeOthersTook) });
		s.push_back({ "StorageShort", Encode(StorageShort{ 17, 2 }), D(DecodeStorageShort) });
		s.push_back({ "StorageSettle", Encode(StorageSettle{ 3, 120, 40, { 41, 57 }, { { REF_A, 0x0000000F, -3 }, { REF_B, 0x0004835D, 2 } } }), D(DecodeStorageSettle) });
		s.push_back({ "StorageSettle(owed)", Encode(StorageSettle{ 3, 120, 40, {}, {}, { { REF_A, 0x0000000F, 5 }, { REF_B, 0x0004835D, 1 } } }), D(DecodeStorageSettle) });
		s.push_back({ "StashReport", Encode(StashReport{ REF_A, { { 0x0001F276, 120 }, { 0x0004835D, 3 } } }), D(DecodeStashReport) });
		s.push_back({ "StashRefusal", Encode(StashRefusal{ REF_A, StashReason::kPileFull, { { 0x0001F276, 120 } } }), D(DecodeStashRefusal) });
		s.push_back({ "StashRefusal(host told)", Encode(StashRefusal{ REF_A, StashReason::kPileFull, {} }), D(DecodeStashRefusal) });
		s.push_back({ "PileMarks", Encode(PileMarks{ { { 40, PileKind::kMerge, 2, 120 }, { 41, PileKind::kBack, 3, 7 }, { 45, PileKind::kGive, 3, 0 } } }), D(DecodePileMarks) });
		s.push_back({ "PileDone", Encode(PileDone{ 46, { 3, 45 } }), D(DecodePileDone) });
		s.push_back({ "Leaving", EncodeLeaving(), [](std::span<const std::uint8_t> a_data) { return DecodeLeaving(a_data); } });
		s.push_back({ "Goodbye", Encode(Goodbye{ false }), D(DecodeGoodbye) });
		s.push_back({ "WorldOrigin", Encode(WorldOrigin{ 0x1122'3344'5566'7788, { 0xA11C'E001, 0xB0B0'0002 } }), D(DecodeWorldOrigin) });
		s.push_back({ "PileEntry", Encode(PileEntry{ REF_A, 0, 0x0001F276, { { 0, 4 }, { 2, 120 } }, { { 3, 2, 5 }, { 3, 0, 1 } } }), D(DecodePileEntry) });
		s.push_back({ "PileEntry(what the worlds did)", Encode(PileEntry{ .container = REF_A, .item = 0x0001F276, .storage = false, .out = { { 2, 7 }, { 3, -4 } }, .in = 3, .debts = { { 2, 5, { { 0, 1 }, { 2, 3 } } } } }), D(DecodePileEntry) });
		s.push_back({ "PileTotals", Encode(PileTotals{ false, 57, { { REF_A, 0x0001F276, 120 }, { REF_A, 0x0000000F, -3 } } }), D(DecodePileTotals) });
		s.push_back({ "PileTotals(none)", Encode(PileTotals{ .next = 3 }), D(DecodePileTotals) });
		const GearEntry gear{ .base = REF_B, .mods = { { 0x0004F46B, 0, 0 }, { REF_B, 1, 2 } }, .templateIndex = 3, .name = "Old Reliable", .percent = 75 };
		const GearEntry plainGear{ .base = REF_A, .mods = {}, .name = {} };
		s.push_back({ "GearNames", Encode(GearNames{ 5, { gear, GearEntry{}, plainGear } }), D(DecodeGearNames) });
		s.push_back({ "SetStorageAccess", Encode(SetStorageAccess{ 0x0001'2345, AccessRule::kChosen, { { 2, true }, { 3, false } } }), D(DecodeSetStorageAccess) });
		s.push_back({ "StorageAccessRight", Encode(StorageAccessRight{ 0x0001'2345, true, true, AccessRule::kChosen, { 2, 3 } }), D(DecodeStorageAccessRight) });
		s.push_back({ "GearNumbers", Encode(GearNumbers{ { { FIRST_GEAR_NUMBER, gear }, { FIRST_GEAR_NUMBER + 6, plainGear } } }), D(DecodeGearNumbers) });
		s.push_back({ "PileEntry(empty container)", Encode(PileEntry{ REF_A, 0, 0, {}, {} }), D(DecodePileEntry) });
		s.push_back({ "PileRecords", Encode(std::vector<PileRecord>{ { 40, PileRecord::kPending, 2, 1, { { 2, 6 } }, {} }, { 44, PileRecord::kUndone, 0, 0, {}, { { 0, 1 }, { 3, 2 } } } }), D(DecodePileRecords) });
		s.push_back({ "StorageSettle(nothing)", Encode(StorageSettle{ 1, 0, 0, {}, {} }), D(DecodeStorageSettle) });
		s.push_back({ "StorageCaughtUp", Encode(StorageCaughtUp{ 2 }), D(DecodeStorageCaughtUp) });
		s.push_back({ "StorageReversals", Encode(StorageReversals{ { { 41, 2, -3 }, { 57, 2, 5 } } }), D(DecodeStorageReversals) });
		s.push_back({ "StorageRefusal", Encode(StorageRefusal{ REF_A, 0x0001F276, -5, STORAGE_NOT_NUMBERED, StorageReason::kNotHeld }), D(DecodeStorageRefusal) });
		s.push_back({ "StorageRefusal(short)", Encode(StorageRefusal{ REF_A, 0x0001F276, -2, 17, StorageReason::kShort }), D(DecodeStorageRefusal) });
		s.push_back({ "StorageRefusal(closed)", Encode(StorageRefusal{ REF_A, 0, 0, STORAGE_NOT_NUMBERED, StorageReason::kClosed }), D(DecodeStorageRefusal) });
		s.push_back({ "StorageRefusal(built)", Encode(StorageRefusal{ RUNTIME_REF, 0x0001F276, -5, STORAGE_NOT_NUMBERED, StorageReason::kClosed, 3 }), D(DecodeStorageRefusal) });
		for (const auto type : { MT::kBorrowFrame, MT::kLoanAsked }) {
			s.push_back({ "FrameBorrow", Encode(FrameBorrow{ 2, RUNTIME_REF }, type), D(DecodeFrameBorrow) });
		}
		for (const auto type : { MT::kLendFrame, MT::kFrameLent }) {
			FrameLending lent{ 3, 2, RUNTIME_REF, LoanRefusal::kNone, {} };
			lent.kit.push_back(LentItem{ .slot = 0, .base = 0x00154ABC, .templateIndex = 1, .mods = { { 0x0018ADA6, 0, 1 }, { REF_B, 1, 0 } }, .health = 0.5f });
			lent.kit.push_back(LentItem{ .slot = 3, .base = 0x00154AC5, .health = 1.0f, .name = "Old Faithful" });
			lent.kit.push_back(LentItem{ .slot = 7, .base = 0x00075FE4, .health = 0.25f, .core = true });
			s.push_back({ "FrameLending", Encode(lent, type), D(DecodeFrameLending) });
		}
		s.push_back({ "FrameUses(live)", Encode(FrameUses{ true, { { REF_A, REF_B, 0 } } }), D(DecodeFrameUses) });
		s.push_back({ "FrameUses(saved)", Encode(FrameUses{ false, { { REF_A, REF_B, 1'700'000'000 }, { REF_B, REF_A, 0 } } }), D(DecodeFrameUses) });
		s.push_back({ "FrameUses(none)", Encode(FrameUses{}), D(DecodeFrameUses) });
		for (const auto type : { MT::kReportFrameKit, MT::kFrameKit }) {
			FrameKit kit{ 3, RUNTIME_REF, {} };
			kit.kit.push_back(LentItem{ .slot = 0, .base = 0x00154ABC, .templateIndex = 1, .mods = { { 0x0018ADA6, 0, 1 }, { REF_B, 1, 0 } }, .health = 0.5f });
			kit.kit.push_back(LentItem{ .slot = 1, .base = 0x00154AC5, .health = 1.0f, .name = "Old Faithful" });
			kit.kit.push_back(LentItem{ .slot = 2, .base = 0x00075FE4, .health = 0.25f, .core = true });
			s.push_back({ "FrameKit", Encode(kit, type), D(DecodeFrameKit), false });
		}
		s.push_back({ "GroupDown(offer)", Encode(GroupDown{ .kind = GroupDown::kOffer, .number = 3, .cell = 0x0001A2B3, .lies = { 10.0f, 20.0f, 30.0f }, .shut = true }), D(DecodeGroupDown) });
		s.push_back({ "GroupDown(start)", Encode(GroupDown{ .kind = GroupDown::kStart, .number = 3, .worldspace = 0x0000003C, .spot = true, .at = { -59420.5f, 72560.25f, 6174.0f }, .heading = 1.5f }), D(DecodeGroupDown) });
		for (const auto type : { MT::kReportChat, MT::kChat }) {
			s.push_back({ "Chat", Encode(Chat{ 2, "behind you! \xD0\x9D\xD0\xB5\xD1\x82" }, type), D(DecodeChat) });
		}
		for (const auto type : { MT::kReportTogether, MT::kTogether }) {
			s.push_back({ "Together(ask)", Encode(Together{ TogetherWord::kAsk, TogetherKind::kHug, 2, 0, 7 }, type), D(DecodeTogether) });
			s.push_back({ "Together(begun)", Encode(Together{ TogetherWord::kBegun, TogetherKind::kHands, 2, 5, 7 }, type), D(DecodeTogether) });
			s.push_back({ "Together(stop)", Encode(Together{ TogetherWord::kStop, TogetherKind::kNone, 0, 0, 0 }, type), D(DecodeTogether) });
		}
		for (const auto type : { MT::kReportNpcSeat, MT::kNpcSeat }) {
			s.push_back({ "NpcSeat", Encode(NpcSeat{ 2, REF_A, Seat{ REF_B, 0x000B3F4E, 100.0f, 200.0f, 30.0f } }, type), D(DecodeNpcSeat) });
			s.push_back({ "NpcSeat(a settlement's chair)", Encode(NpcSeat{ 2, RUNTIME_REF, Seat{ 0, 0x000B3F4E, 100.0f, 200.0f, 30.0f } }, type), D(DecodeNpcSeat) });
			s.push_back({ "NpcSeat(up again)", Encode(NpcSeat{ 2, REF_A, {} }, type), D(DecodeNpcSeat) });
		}
		for (const auto type : { MT::kReportNpcName, MT::kNpcName }) {
			s.push_back({ "NpcName", Encode(NpcName{ 2, REF_B, type == MT::kReportNpcName, "Rusty" }, type), D(DecodeNpcName) });
			s.push_back({ "NpcName(a built robot's, none)", Encode(NpcName{ 2, RUNTIME_REF, false, "" }, type), D(DecodeNpcName) });
		}
		for (const auto type : { MT::kReturnFrame, MT::kFrameReturned }) {
			s.push_back({ "FrameReturn", Encode(FrameReturn{ 2, 3, RUNTIME_REF, false, 0, 0x0000003C, -59420.5f, 72560.25f, 6174.0f, 1.5f, { { 0, true, 0.25f }, { 3, false, -1.0f }, { 7, true, 0.0f } } }, type), D(DecodeFrameReturn) });
		}
		return s;
	}

	// The number of a packet's type, 0 for one that begins with none.
	inline std::uint16_t TypeNumber(std::span<const std::uint8_t> a_packet)
	{
		return static_cast<std::uint16_t>(Protocol::PeekType(a_packet).value_or(MT{}));
	}

	// Whether a number is a message type. The compiler keeps this list whole: a type added to the enum
	// and not here stops the tests building (C4062, turned into an error just for this switch), and the
	// protocol tests fail for a type here that has no entry in Samples(). gcc's -Wswitch (on, in -Wall)
	// is the same check.
#ifdef _MSC_VER
#	pragma warning(push)
#	pragma warning(error : 4062)
#else
#	pragma GCC diagnostic push
#	pragma GCC diagnostic error "-Wswitch"
#endif
	constexpr bool IsMessageType(std::uint16_t a_number)
	{
		switch (static_cast<MT>(a_number)) {
		case MT::kHello:
		case MT::kPlayerState:
		case MT::kReportDeath:
		case MT::kReportHealth:
		case MT::kReportDamage:
		case MT::kReportDamageAnswer:
		case MT::kReportWorkshopRequest:
		case MT::kReportWorkshopAnswer:
		case MT::kReportContainer:
		case MT::kReportPickup:
		case MT::kReportRefState:
		case MT::kEquipment:
		case MT::kClaimActors:
		case MT::kReleaseActors:
		case MT::kActorStates:
		case MT::kPlayerHit:
		case MT::kReportQuestStage:
		case MT::kRequestWorldState:
		case MT::kReportShot:
		case MT::kReportKillMove:
		case MT::kReportPlayerGrab:
		case MT::kAskReports:
		case MT::kReportAnswer:
		case MT::kReportPiece:
		case MT::kReportVitals:
		case MT::kReportStatus:
		case MT::kReportTime:
		case MT::kReportRadio:
		case MT::kRadio:
		case MT::kPing:
		case MT::kPingWord:
		case MT::kSneak:
		case MT::kBossShield:
		case MT::kPlayerFactions:
		case MT::kReportXp:
		case MT::kHeartbeat:
		case MT::kReportQuestDone:
		case MT::kRevive:
		case MT::kVoice:
		case MT::kReportMarkers:
		case MT::kReportLine:
		case MT::kReportNpcEquipment:
		case MT::kReportNpcIdentity:
		case MT::kReportFace:
		case MT::kReportWorkshopItem:
		case MT::kReportWorkshopGone:
		case MT::kReportExplosion:
		case MT::kReportActivation:
		case MT::kReportSpawn:
		case MT::kRename:
		case MT::kRequestLoadOrder:
		case MT::kReportDestruction:
		case MT::kReportDrop:
		case MT::kReportTrade:
		case MT::kClaimDrop:
		case MT::kDropRecord:
		case MT::kReportWorkshopPower:
		case MT::kReportWorkshopDamage:
		case MT::kReportWorkshopResources:
		case MT::kReportTerminalChoice:
		case MT::kHostCommand:
		case MT::kSetBuilders:
		case MT::kRequestHostInfo:
		case MT::kReportObjectHold:
		case MT::kReportObjectRest:
		case MT::kReportRadiantStart:
		case MT::kReportRadiantStage:
		case MT::kReportTrap:
		case MT::kBorrowFrame:
		case MT::kLendFrame:
		case MT::kReturnFrame:
		case MT::kFrameUsed:
		case MT::kReportFrameKit:
		case MT::kReportNpcSeat:
		case MT::kNpcSeat:
		case MT::kReportNpcName:
		case MT::kNpcName:
		case MT::kWelcome:
		case MT::kChallenge:
		case MT::kJoinWait:
		case MT::kPasswordProof:
		case MT::kSessionWorld:
		case MT::kSessionRules:
		case MT::kQuestAliasDeaths:
		case MT::kReportQuestAliasDeath:
		case MT::kRollLives:
		case MT::kNpcIdentities:
		case MT::kReject:
		case MT::kPlayerJoined:
		case MT::kPlayerLeft:
		case MT::kPlayerReloaded:
		case MT::kReportLoading:
		case MT::kReportStoryPlan:
		case MT::kStoryPlan:
		case MT::kReportStoryMove:
		case MT::kStoryMove:
		case MT::kStoryOffer:
		case MT::kStoryAsk:
		case MT::kReportStoryPicks:
		case MT::kStoryPicks:
		case MT::kPlayerLoading:
		case MT::kReportRide:
		case MT::kPlayerRide:
		case MT::kPlayerStates:
		case MT::kActorDied:
		case MT::kWorldState:
		case MT::kActorHealth:
		case MT::kActorDamaged:
		case MT::kDamageAnswer:
		case MT::kWorkshopRequest:
		case MT::kWorkshopAnswer:
		case MT::kContainerChanged:
		case MT::kRefPickedUp:
		case MT::kRefStateChanged:
		case MT::kPlayerEquipment:
		case MT::kActorOwners:
		case MT::kActorStatesRelay:
		case MT::kPlayerDamaged:
		case MT::kQuestStage:
		case MT::kShotFired:
		case MT::kKillMove:
		case MT::kPlayerGrab:
		case MT::kReportAsked:
		case MT::kPlayerVitals:
		case MT::kPlayerStatus:
		case MT::kWorldTime:
		case MT::kPinged:
		case MT::kPingWordOf:
		case MT::kPlacing:
		case MT::kAliasPiece:
		case MT::kAskChoice:
		case MT::kChoiceAnswer:
		case MT::kVehicle:
		case MT::kPartyXp:
		case MT::kHeartbeatAck:
		case MT::kQuestDone:
		case MT::kRevived:
		case MT::kVoiceRelay:
		case MT::kMarkersFound:
		case MT::kLineSpoken:
		case MT::kNpcEquipment:
		case MT::kNpcIdentity:
		case MT::kPlayerFace:
		case MT::kWorkshopItem:
		case MT::kWorkshopItems:
		case MT::kOwnWorkshopItems:
		case MT::kExplosion:
		case MT::kActivation:
		case MT::kSpawned:
		case MT::kRenamed:
		case MT::kRadiantStarted:
		case MT::kRadiantStage:
		case MT::kLoadOrder:
		case MT::kDestructions:
		case MT::kDropPlaced:
		case MT::kTrade:
		case MT::kDropGone:
		case MT::kDropList:
		case MT::kWorkshopPower:
		case MT::kWorkshopDamage:
		case MT::kWorkshopResources:
		case MT::kTerminalChoice:
		case MT::kRemoved:
		case MT::kBuildRight:
		case MT::kWaitingPieces:
		case MT::kReportTogether:
		case MT::kTogether:
		case MT::kGroupDown:
		case MT::kReportChat:
		case MT::kChat:
		case MT::kHostInfo:
		case MT::kObjectHeld:
		case MT::kObjectRested:
		case MT::kPluginTable:
		case MT::kTraps:
		case MT::kReportStorage:
		case MT::kViewStorage:
		case MT::kReleaseStorage:
		case MT::kReportStorageShort:
		case MT::kReportOthersTook:
		case MT::kStorageSettle:
		case MT::kStorageCaughtUp:
		case MT::kStorageReversals:
		case MT::kReportStash:
		case MT::kStashRefused:
		case MT::kPileMarks:
		case MT::kReportPileDone:
		case MT::kLeaving:
		case MT::kGoodbye:
		case MT::kWorldOrigin:
		case MT::kPileBook:
		case MT::kPileRecords:
		case MT::kPileTotals:
		case MT::kNameGear:
		case MT::kGearTable:
		case MT::kSetStorageAccess:
		case MT::kStorageAccess:
		case MT::kStorageContents:
		case MT::kStorageEarlier:
		case MT::kStorageOwners:
		case MT::kStorageRefused:
		case MT::kReportBenchLinks:
		case MT::kBenchLinks:
		case MT::kReportCompanion:
		case MT::kCompanionOwner:
		case MT::kReportSettlementAttack:
		case MT::kReportSettlementOwner:
		case MT::kSettlementAttack:
		case MT::kSettlementOwner:
		case MT::kReportBenchNumbers:
		case MT::kBenchNumbers:
		case MT::kReportSettlers:
		case MT::kSettlers:
		case MT::kReportSettlerJobs:
		case MT::kSettlerJobs:
		case MT::kReportTakenPieces:
		case MT::kTakenPieces:
		case MT::kReportOwnSettlements:
		case MT::kSettlementRunners:
		case MT::kRaidGoals:
		case MT::kReportClearedPieces:
		case MT::kClearedPieces:
		case MT::kReportHostSettlements:
		case MT::kHostSettlements:
		case MT::kReportRackWeapons:
		case MT::kRackWeapons:
		case MT::kReportRackGear:
		case MT::kRackGear:
		case MT::kReportBuiltStates:
		case MT::kReportBuiltAnims:
		case MT::kBuiltAnims:
		case MT::kReportMachineMoves:
		case MT::kBuiltContents:
		case MT::kBuiltStates:
		case MT::kReportTimeScale:
		case MT::kTimeScales:
		case MT::kReportQuestReward:
		case MT::kQuestReward:
		case MT::kLoanAsked:
		case MT::kFrameLent:
		case MT::kFrameReturned:
		case MT::kFrameKit:
			return true;
		}
		return false;
	}
#ifdef _MSC_VER
#	pragma warning(pop)
#else
#	pragma GCC diagnostic pop
#endif
}
