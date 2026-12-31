#pragma once

// Messages that only count one after another, for ServerFuzz to start from: who sends each (1 the host's game or, with
// nobody hosting, a player; 2 and 3 players; 4 a stranger; 0: time passes, by the first byte in half seconds; with a password set,
// -4 and so on: that peer answers the challenge, the bytes say how, see ServerFuzz.cpp). The players' IDs are 1 to
// 3 too, as they join in that order.

#include "ProtocolSamples.h"

#include <string>
#include <utility>
#include <vector>

namespace Scenarios
{
	using namespace Protocol;
	using MT = MessageType;
	using Bytes = std::vector<std::uint8_t>;

	struct Scenario
	{
		std::string                        name;
		std::uint8_t                       setup = 0;  // 1: nobody hosts; 2: a password is set; 4: shared storage is one pile, gear in it
		std::vector<std::pair<int, Bytes>> steps;
	};

	inline const std::vector<Scenario>& All()
	{
		static const auto all = [] {
			constexpr std::uint32_t WORLD = 0x0000003C, FRAME = ProtocolSamples::RUNTIME_REF, NPC = 0x0001D162;
			constexpr std::uint32_t CHEST = 0x0001A2B3, STIMPAK = 0x00023736, BENCH = 0x000250FE, LAMP = 0x000560DF, MADE = 0xFF000123;
			auto                    stand = [sequence = 0u](float a_x) mutable {
				PlayerState s;
				s.sequence = ++sequence;
				s.worldspace = WORLD, s.x = a_x, s.y = 2000.0f, s.z = 100.0f;
				return Encode(s);
			};
			const auto put = [](std::int32_t a_count) { return Encode(ContainerChange{ CHEST, STIMPAK, a_count }, MT::kReportContainer); };
			const auto claim = [](ClaimReason a_reason) { return Encode(std::vector<ActorClaim>{ { NPC, a_reason } }); };
			const auto hit = [](std::uint32_t a_seq) { return Encode(ActorHealth{ NPC, 0.25f, a_seq }, MT::kReportDamage); };
			const auto took = [](std::uint32_t a_drop, DropClaim a_op) { return Encode(ClaimDrop{ a_drop, a_op }); };

			PlayerStatus lends;
			lends.health = 100;
			lends.level = 5;
			lends.lends = true;
			const auto         frame = Encode(Spawn{ 0, FRAME, 0x0019DED9, 0, WORLD, 1000.0f, 2000.0f, 100.0f, 0.5f }, MT::kReportSpawn);
			const auto         ask = Encode(FrameBorrow{ 0, FRAME }, MT::kBorrowFrame);
			const FrameLending lent{ 0, 3, FRAME, LoanRefusal::kNone, { LentItem{ .slot = 0, .base = 0x00154ABC, .health = 0.5f }, LentItem{ .slot = 1, .base = 0x00075FE4, .health = 0.9f, .core = true } } };
			const auto         back = Encode(FrameReturn{ 0, 0, FRAME, false, 0, WORLD, 1500.0f, 2000.0f, 100.0f, 0.25f, { { 0, true, 0.25f }, { 1, false, -1.0f } } }, MT::kReturnFrame);

			DroppedItem drop{ .nonce = 7, .base = 0x0001F276, .count = 12, .templateIndex = 0xFFFF, .worldspace = WORLD, .x = 1000.0f, .y = 2000.0f, .z = 100.0f };
			const auto  dropped = Encode(drop, MT::kReportDrop);
			drop.nonce = 8;
			const auto droppedToo = Encode(drop, MT::kReportDrop);
			const auto given = Encode(Trade{ 3, drop }, MT::kReportTrade);
			drop.nonce = 9;
			const auto givenToo = Encode(Trade{ 3, drop }, MT::kReportTrade);

			constexpr std::uint32_t STATION = 0x0001E8B2, TAPE = 0x0001E8B3, SONG = 0x0001E8B4, INFO = 0x0001E8B5, VOICE = 0x0002C001;
			const auto              radio = [](const RadioState& a_state) { return Encode(a_state, MT::kReportRadio); };
			RadioState              song{ .flags = RadioState::kOn, .item = 1, .source = STATION, .sound = SONG, .positionMs = 5000, .durationMs = 180000 };
			const auto              plays = radio(song);
			song.sequence = 1;
			const auto playsOn = radio(song);
			const auto yields = radio({ .flags = RadioState::kOn | RadioState::kYielded, .sequence = 1, .item = 1, .source = STATION });
			const auto line = radio({ .flags = RadioState::kOn, .sequence = 2, .item = 2, .source = STATION, .info = INFO, .response = 1, .voiceType = VOICE, .positionMs = 100, .durationMs = 4000 });
			const auto listens = radio({ .flags = RadioState::kOn, .source = STATION });
			const auto switchedOff = radio({ .source = STATION });
			const auto pipBoy = radio({ .kind = RadioState::kPipBoy, .flags = RadioState::kOn, .frequency = 98.0f });
			const auto pipBoyOff = radio({ .kind = RadioState::kPipBoy });
			const auto tape = radio({ .kind = RadioState::kTape, .flags = RadioState::kOn, .item = 1, .source = TAPE, .info = INFO, .response = 1, .voiceType = VOICE, .durationMs = 9000 });
			const auto tapeOff = radio({ .kind = RadioState::kTape });

			const GearEntry gun{ .base = 0x0004F46A, .mods = { { 0x0004F46B, 0, 0 } }, .templateIndex = 3, .name = "Old Reliable", .percent = 75 };
			const GearEntry vest{ .base = 0x0004B2A1 };
			const auto      stash = [](std::int32_t a_stimpaks) { return Encode(StashReport{ CHEST, { { STIMPAK, a_stimpaks }, { OwnGearItem(1), 1 } } }); };
			const auto      access = [](AccessRule a_rule, bool a_two) { return Encode(SetStorageAccess{ CHEST, a_rule, { { 2, a_two } } }); };
			const auto      opens = Encode(StorageView{ CHEST, true });

			const Bytes second{ 2 };
			return std::vector<Scenario>{
				// A frame shared, asked for, lent and brought back; then asked for again and refused.
				{ "loan", 0, { { 2, Encode(lends, MT::kReportStatus) }, { 2, stand(1000.0f) }, { 3, stand(1100.0f) }, { 2, frame }, { 3, ask }, { 2, Encode(lent, MT::kLendFrame) }, { 3, back }, { 3, ask },
									 { 2, Encode(FrameLending{ 0, 3, FRAME, LoanRefusal::kUnavailable, {} }, MT::kLendFrame) } } },
				// Dropped, there for all, taken, given back and taken by another; the next one kept by its dropper.
				{ "drop", 0, { { 2, stand(1000.0f) }, { 3, stand(1100.0f) }, { 2, dropped }, { 2, took(1, DropClaim::kPlaced) }, { 3, took(1, DropClaim::kTake) }, { 3, took(1, DropClaim::kGiveBack) }, { 1, took(1, DropClaim::kTake) },
									 { 2, droppedToo }, { 2, took(2, DropClaim::kKept) }, { 3, Encode(DropRecord{ 1, { 7 }, { 1 } }) } } },
				// Given to a friend: an outsider asks for it, the friend takes it, gives it back, takes it again after their record; the next one is taken back.
				{ "trade", 0, { { 2, stand(1000.0f) }, { 3, stand(1100.0f) }, { 2, given }, { 2, took(1, DropClaim::kPlaced) }, { 1, took(1, DropClaim::kTake) }, { 3, took(1, DropClaim::kTake) }, { 3, took(1, DropClaim::kGiveBack) },
									  { 3, Encode(DropRecord{ 1, {}, {} }) }, { 3, took(1, DropClaim::kTake) }, { 2, givenToo }, { 2, took(2, DropClaim::kPlaced) }, { 2, took(2, DropClaim::kTake) }, { 2, Encode(DropRecord{ 1, {}, {} }) } } },
				// The host's chest, after the friend's game settled its past moves: said, looked into, taken from and put into, then one take too many.
				{ "storage", 0, { { 2, Encode(StorageSettle{ 1 }) }, { 1, Encode(StorageListing{ CHEST, 0, { { STIMPAK, 5 } } }, MT::kReportStorage) }, { 2, Encode(StorageView{ CHEST, true }) }, { 2, put(-2) }, { 2, put(1) }, { 2, put(-90) },
										{ 1, Encode(StorageListing{ CHEST, 2, { { STIMPAK, 4 } } }, MT::kReportStorage) }, { 1, Encode(StorageShort{ 1, 1 }) }, { 2, Encode(WorldRequest{}) }, { 2, Encode(StorageSettle{ 2, 1, 0, { 0 }, {} }) }, { 1, Encode(StorageRelease{ CHEST }) } } },
				// One pile: both games name their gear, the friend's stash goes in as they open the chest, is the host's game's too, and
				// a gun is taken; they leave, and their share comes out before the goodbyes.
				{ "pile", 4, { { 1, Encode(GearNames{ 1, { gun, vest } }) }, { 2, Encode(GearNames{ 1, { vest, gun } }) }, { 2, Encode(StorageSettle{ 1 }) },
									 { 1, Encode(StorageListing{ CHEST, 0, { { STIMPAK, 5 }, { OwnGearItem(1), 2 } } }, MT::kReportStorage) }, { 2, opens }, { 2, stash(3) }, { 1, Encode(PileDone{ 2, {} }) },
									 { 2, Encode(ContainerChange{ CHEST, OwnGearItem(2), -1 }, MT::kReportContainer) }, { 2, put(1) }, { 2, EncodeLeaving() }, { 0, second }, { 1, Encode(PileDone{ 4, {} }) }, { 0, second },
									 { 1, Encode(PileDone{ 6, {} }) }, { 0, Bytes{ 30 } }, { 2, Encode(Goodbye{ true }) } } },
				// Who may use a chest: a friend with a stash in it is shut out, asks again, says a rule themselves, and is chosen.
				{ "access", 4, { { 2, Encode(GearNames{ 1, { gun } }) }, { 2, Encode(StorageSettle{ 1 }) }, { 3, Encode(StorageSettle{ 1 }) }, { 1, Encode(StorageListing{ CHEST, 0, { { STIMPAK, 5 } } }, MT::kReportStorage) },
									   { 2, opens }, { 2, stash(2) }, { 1, access(AccessRule::kChosen, false) }, { 2, put(-1) }, { 2, stash(1) }, { 2, opens }, { 1, Encode(PileDone{ 2, {} }) }, { 0, second },
									   { 2, access(AccessRule::kEveryone, true) }, { 1, access(AccessRule::kChosen, true) }, { 2, opens }, { 2, put(-1) }, { 1, access(AccessRule::kOwnerOnly, false) }, { 1, access(AccessRule::kEveryone, false) } } },
				// A friend's game runs a boss: its shield, and the seat it takes.
				{ "boss", 0, { { 2, stand(1000.0f) }, { 3, stand(1100.0f) }, { 2, claim(ClaimReason::kUnowned) }, { 2, Encode(BossShield{ NPC, 0.5f }) },
									 { 2, Encode(NpcSeat{ 0, NPC, Seat{ BENCH, 0x000B3F4E, 1000.0f, 2000.0f, 100.0f } }, MT::kReportNpcSeat) }, { 2, Encode(NpcSeat{ 0, NPC, {} }, MT::kReportNpcSeat) } } },
				// A friend builds at the host's settlement: asked, made, moved, refused.
				{ "workshop", 0, { { 2, Encode(WorkshopRequest{ 0, 5, WorkshopRequestOp::kBuild, BENCH, LAMP, { 1.0f, 2.0f, 3.0f } }, MT::kReportWorkshopRequest) },
										 { 1, Encode(WorkshopAnswer{ 5, 2, WorkshopRequestOp::kBuild, WorkshopAnswer::Why::kApplied, BENCH, MADE }, MT::kReportWorkshopAnswer) },
										 { 2, Encode(WorkshopRequest{ 0, 6, WorkshopRequestOp::kMove, BENCH, 0, { 64.0f, -32.0f, 8.0f }, { 0.0f, 0.0f, 1.0f }, 1.0f, 0, 0, MADE }, MT::kReportWorkshopRequest) },
										 { 1, Encode(WorkshopAnswer{ 6, 2, WorkshopRequestOp::kMove, WorkshopAnswer::Why::kPieceBusy, BENCH, 0 }, MT::kReportWorkshopAnswer) } } },
				// The host is away: a build waits, another friend moves it and wires it, its builder scraps it; one more is made late.
				{ "waiting", 0, { { 2, Encode(WorkshopRequest{ 0, 5, WorkshopRequestOp::kBuild, BENCH, LAMP, { 1.0f, 2.0f, 3.0f }, {}, 1.0f, 0, 0, MADE }, MT::kReportWorkshopRequest) },
										 { 1, Encode(WorkshopAnswer{ 5, 2, WorkshopRequestOp::kBuild, WorkshopAnswer::Why::kBenchNotLoaded, BENCH, 0 }, MT::kReportWorkshopAnswer) },
										 { 3, Encode(WorkshopRequest{ 0, 6, WorkshopRequestOp::kMove, BENCH, 0, { 64.0f, -32.0f, 8.0f }, {}, 1.0f, 0, 0, MADE, 0, 2 }, MT::kReportWorkshopRequest) },
										 { 3, Encode(WorkshopRequest{ 0, 7, WorkshopRequestOp::kWire, BENCH, 0, {}, {}, 1.0f, MADE, MADE, 0, 0, 2, 0 }, MT::kReportWorkshopRequest) },
										 { 1, Encode(WorkshopAnswer{ WAITING_SEQ | 1, 2, WorkshopRequestOp::kBuild, WorkshopAnswer::Why::kApplied, BENCH, MADE }, MT::kReportWorkshopAnswer) },
										 { 3, Encode(WorkshopRequest{ 0, 8, WorkshopRequestOp::kScrap, BENCH, 0, {}, {}, 1.0f, 0, 0, MADE, 0, 2 }, MT::kReportWorkshopRequest) } } },
				// The host chooses who builds: a friend is refused, chosen, asks again, says the list themselves, and loses the right.
				{ "builders", 0, { { 1, Encode(SetBuilders{ BuildRule::kChosen, {} }) }, { 2, Encode(WorkshopRequest{ 0, 5, WorkshopRequestOp::kBuild, BENCH, LAMP }, MT::kReportWorkshopRequest) },
										 { 1, Encode(SetBuilders{ BuildRule::kChosen, { { 2, true } } }) }, { 2, Encode(WorkshopRequest{ 0, 6, WorkshopRequestOp::kBuild, BENCH, LAMP }, MT::kReportWorkshopRequest) },
										 { 3, Encode(SetBuilders{ BuildRule::kChosen, { { 3, true } } }) }, { 1, Encode(SetBuilders{ BuildRule::kHostOnly, { { 2, false } } }) } } },
				// Damage on an NPC another game runs: answered by its runner, the runner changes, and it dies.
				{ "damage", 0, { { 2, stand(1000.0f) }, { 3, stand(1100.0f) }, { 2, claim(ClaimReason::kUnowned) }, { 3, hit(7) }, { 2, Encode(DamageAnswer{ NPC, 7, 3, DamageAnswer::Why::kApplied, 0.25f }, MT::kReportDamageAnswer) },
									   { 0, Bytes{ 20 } }, { 3, claim(ClaimReason::kInteract) }, { 2, hit(1) }, { 3, Encode(ActorDeath{ .refId = NPC, .x = 1050.0f }, MT::kReportDeath) }, { 2, hit(2) } } },
				// Two on one station, the host wishes for the lead and gets it; their Pip-Boys, and a holotape each plays.
				// Friends' logs in one bug report: two asked, one's report sent in two pieces, the other's stopped.
				{ "reports", 0, { { 1, Encode(ReportAsk{}) }, { 2, Encode(ReportAnswer{ 1, 0, ReportWord::kYes, 8200 }) }, { 3, Encode(ReportAnswer{ 1, 0, ReportWord::kYes, 5 }) },
										{ 2, Encode(ReportPiece{ 1, 0, 0, Bytes(MAX_REPORT_PIECE, 'a') }) }, { 2, Encode(ReportPiece{ 1, 0, 8192, Bytes(8, 'b') }) }, { 3, Encode(ReportAnswer{ 1, 0, ReportWord::kStopped }) } } },
				{ "radio", 0, { { 2, plays }, { 3, listens }, { 2, playsOn }, { 2, pipBoy }, { 3, pipBoy }, { 1, listens }, { 0, second }, { 2, yields }, { 1, line }, { 2, tape }, { 3, tape }, { 0, Bytes{ 30 } },
									  { 1, switchedOff }, { 3, pipBoyOff }, { 2, tapeOff }, { 2, switchedOff }, { 3, switchedOff } } },
				// The password: a stranger answers wrongly, with an old answer, and rightly, and speaks; a player whose answer is changed.
				{ "password", 2, { { 4, stand(1000.0f) }, { -4, Bytes{ 0, 1 } }, { -4, Bytes{ 1 } }, { 0, Bytes{ 200 } }, { -4, {} }, { 4, stand(1000.0f) }, { -2, Bytes{ 0, 0, 0xFF } }, { 0, second }, { -3, {} } } },
				{ "dedicated-password", 3, { { -1, Bytes{ 0, 1 } }, { 0, second }, { -2, {} }, { 3, stand(1000.0f) } } },
				// Nobody hosts: what only a host's game may say or answer, and what goes on without one.
				{ "dedicated", 1, { { 1, Encode(StorageListing{ CHEST, 0, { { STIMPAK, 5 } } }, MT::kReportStorage) }, { 2, put(-2) }, { 2, Encode(WorkshopRequest{ 0, 5, WorkshopRequestOp::kBuild, BENCH, LAMP }, MT::kReportWorkshopRequest) },
										  { 1, stand(1000.0f) }, { 1, dropped }, { 1, took(1, DropClaim::kPlaced) }, { 2, stand(1100.0f) }, { 2, took(1, DropClaim::kTake) }, { 3, Encode(WorldRequest{}) }, { 0, second },
										  { 1, Encode(StoryOffer{ 3 }, MT::kStoryOffer) }, { 0, second } } },
			};
		}();
		return all;
	}
}
