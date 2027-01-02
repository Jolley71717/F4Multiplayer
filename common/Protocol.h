#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <compare>
#include <cstdint>
#include <cstring>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "FrameUseBook.h"
#include "VersionCheck.h"

// Wire protocol shared by the game plugin, the server and test tools.
// All values are little-endian. Every packet starts with a one-byte MessageType.
namespace Protocol
{
	inline constexpr std::uint32_t MAGIC = 0x504D3446;  // "F4MP"
	// 47: the next release's branches together, each of which took a number of its own for its test builds: 36 the
	// session's plugin table (load-order-ids), 37 items given by dropping them (give-items), 38 power wires on workshop
	// items (settlement-sync), 39 LooksMenu skins and overlays on the face (looksmenu-faces), 40 damage over time
	// (dot-damage-sync), 41 moved objects (moved-objects), 42 host controls (host-controls), 43 pings of what is under
	// the crosshair (better-pings), 45 the Minutemen's shared settlement requests (shared-radiants), 46 whether
	// workshop pieces are powered (settlement-power). 44 was a trial bundle's.
	// 48: the menu a player is in (PlayerStatus::menu, MenuKind): the Pip-Boy their stand-in raises, the icon over it.
	// 49: the host's session rules in the welcome (SessionRules: downed and revive, VATS in real time).
	// 50: the next release's branches together: world traps (kReportTrap, kTraps: a mine, a tripwire, a bear trap, a
	// grenade bouquet that went off, was disarmed or was taken), destructible objects' damage (Destruction:
	// kReportDestruction, kDestructions: a car, a barrel or a gas pump a player shot is as wrecked in every game, and goes
	// off once) and what a leveled NPC was rolled as in the game that runs it (kReportNpcIdentity, kNpcIdentity:
	// NpcIdentity). 51, 52 and 54 were those branches' own test builds (traps', destructibles', NPC identity's).
	// 55: 0.10.0's changes together, one number for the whole release: each wire change merged for it from here on
	// rides on it, and is listed in docs/DESIGN.md's protocol line as it lands (an NPC state's sentMs among them).
	// 0.9.2 (50) is refused at the hello.
	// 56: a hit on a copy is a numbered request the game that runs the NPC answers (ActorHealth::seq and playerId;
	// DamageAnswer: kReportDamageAnswer, kDamageAnswer), and the server sends damage to the runner alone
	// (docs/HEALTH-SYNC.md). 0.10.0 (55) is refused at the hello.
	// 57: one roll per leveled NPC for the session (docs/SHARED-ROLLS.md): the host's NPC level and legendary chance rules
	// in the welcome (SessionRules::npcLevel and legendary, a byte each after the limits), each game's difficulty and its
	// legendary chance multiplier in its status (PlayerStatus::difficulty, legendaryMult), the session's NPC level and
	// multiplier (kSessionWorld: SessionWorld), and the server keeps every NPC's roll for the session's life and tells a
	// joiner all of them (kNpcIdentities), and how many times each plugin's NPC died (kRollLives: RollLife), so one a cell
	// reset brings back is rolled anew. 0.10.1 (56) is refused at the hello.
	// 58: the host's sQuests in the welcome (SessionRules::quests, a byte after legendary): with "safe" more quests are
	// shared with the story (src/game/QuestFilter.h SAFE). 0.11.2 (57) is refused at the hello.
	// 59: what a player's workshop pieces count for in their settlement (food, water, defense, beds, power made and taken):
	// kReportWorkshopResources and kWorkshopResources (ResourceStates), so a friend's game counts them at its workbench
	// (src/game/ResourceMirror.h). 0.11.2 (57) is refused at the hello.
	// 60: with bSharedStorage the host's game lists the workbenches of its settlements too, and friends' workshop mode and
	// crafting menus view them (src/game/Storage.h); no message changes, but a game from before would keep a workbench
	// each player's own while viewing the host's copy in it, so its takes there would go unreported. 59 is refused at the
	// hello.
	// 61: a spawn names the quest alias that made it (Spawn::quest and alias: a creature a misc quest's alias creates in
	// every game, as Salem's mirelurks), so a friend's game pairs its own with it instead of placing a copy beside it, and
	// the server refuses a second game's report of the same alias (src/game/QuestActors.h); and the choices players make
	// at a quest's terminals (kReportTerminalChoice and kTerminalChoice: TerminalChoice), so a friend's game makes them
	// too (src/game/TerminalRules.h: Easy City Downs' race). 60 is refused at the hello.
	// 62: the host's supply lines feed a friend's builds at its settlements too: the host's game names the workbenches its
	// supply lines link to each of its workbenches (kReportBenchLinks), the server tells the others (kBenchLinks, a joiner
	// each after the owner table), and their workshop mode and crafting menus view those workbenches with the host's
	// (src/game/SupplyLines.h). The robot workbench's menu views the host's workbench too. 61 is refused at the hello.
	// 63: a spawn says what kind it is (Spawn::kind): a random encounter's actor is shared calm (a man held at gunpoint,
	// travellers), named with its encounter quest, and the twin refusal above is for quest actors alone, as an encounter
	// is each game's own run (src/game/Encounters.h); a line's speaker may be a spawn id, so an encounter actor's lines
	// reach the friends (Line::speaker). A spawn its owner reports again under its id, plain, says its encounter is over:
	// the server passes it on (kSpawned again) and the copies stay. 62 is refused at the hello.
	// 64: the host's iCatchUpXp in the welcome (SessionRules::catchUpXp, a byte after quests): a player below the players'
	// average level earns that percent more kill XP per level behind, and one above it gets that much less of friends'
	// kill XP (common/CatchUpXp.h); and iGroupDifficulty (SessionRules::groupDifficulty, the byte after): enemies that
	// much tougher per player beyond the first (common/GroupDifficulty.h). No message changes, and the server applies
	// neither. 63 is refused at the hello.
	// 65: one owner per companion (common/CompanionBook.h, src/game/Companions.cpp): a game reports an NPC its Followers
	// aliases hold, or let go of (kReportCompanion: CompanionReport), and the server names the companion's owner to the
	// reporter and to everyone (kCompanionOwner: CompanionOwner), first to recruit keeps them; a joiner gets the list after
	// the owner table. No welcome bytes. 64 is refused at the hello.
	// 66: settlement attacks are the host's (common/AttackBook.h, src/game/SettlementAttacks.h): the host's game reports
	// each attack on a settlement and its phases (kReportSettlementAttack), which the server passes on (kSettlementAttack);
	// a friend's game asks whose settlement its own attack is at (kReportSettlementAttack, rolled), the host's game answers
	// (kReportSettlementOwner) and the server tells the others (kSettlementOwner). A friend's game mirrors the host's
	// attack (the same quest, never fighting or resolving on its own) and stops a roll of its own at the host's settlement.
	// No welcome bytes. 65 is refused at the hello.
	// 67: the shared workshop (src/game/SharedWorkshop.h): the host's bSharedWorkshop in the welcome (SessionRules::sharedWorkshop,
	// the byte after 64's groupDifficulty), then the host's own game's id (Welcome::hostId, the welcome's last four bytes);
	// a friend's build or wire at a settlement the host owns is a numbered request the host's game performs on its own
	// pieces (kReportWorkshopRequest, kWorkshopRequest: WorkshopRequest) and answers (kReportWorkshopAnswer,
	// kWorkshopAnswer: WorkshopAnswer). 66 is refused at the hello.
	// 68: a friend's scrap of the host's piece is such a request too (WorkshopRequestOp::kScrap, its target last on
	// WorkshopRequest; WorkshopAnswer::Why gains kNotAllowed and kPieceBusy), and the host's bSharedWorkshopEdit in the
	// welcome (SessionRules::sharedWorkshopEdit, the byte after sharedWorkshop, before the host's id) says whether friends
	// may scrap the host's pieces there. 67 is refused at the hello.
	// 69: VATS and time (src/game/VatsTime.h, common/TimeScaleBook.h): each game reports whether its player is in VATS and
	// the time multiplier it runs at (kReportTimeScale: TimeScale), and the server tells the others the table with the host's
	// group VATS speed (kTimeScales: TimeScales; a joiner after its welcome). No welcome bytes. 68 is refused at the hello.
	// 70: a quest stage carries the globals its script decides by (QuestStage::globals: a count, then each one's form ID
	// and value, after the stage in kReportQuestStage and kQuestStage; at most MAX_STAGE_GLOBALS), and kWorldState's
	// stages gain a tail of per-stage globals after the lists, so Nuka-World's gang choice is the chooser's in every game
	// (src/game/StageRules.h CARRIES); the server keeps them with the stage. No new message ids, no welcome bytes. 69 is
	// refused at the hello.
	// 71: a friend's store of the host's piece is such a request too (WorkshopRequestOp::kStore, its target as a scrap's:
	// the host's game stores the piece into its own stored list), and the host's bSharedWorkshopEdit says whether friends
	// may scrap or store the host's pieces there. No new message ids, no welcome bytes. 70 is refused at the hello.
	// 72: a friend's move of the host's piece is such a request too (WorkshopRequestOp::kMove: its target as a scrap's, and
	// where the friend put its copy down in position and rotation; the host's game moves its own piece there, and the move
	// reaches everyone as that piece's placed report). WorkshopAnswer::Why gains kPieceWired and kPieceStacked (pieces the
	// host's game does not move for a friend). No new message ids, no new fields, no welcome bytes. 71 is refused at the hello.
	// 73: settlement damage and repair (src/game/WorkshopDamage.h): each game reports how damaged its own workshop pieces
	// are (kReportWorkshopDamage: PieceDamages), the server passes it to the others as that player's (kWorkshopDamage) and
	// keeps nothing, and their copies show it, mended as well as wrecked; a friend's repair of the host's piece is a request
	// (WorkshopRequestOp::kRepair, its target as a scrap's: the host's game pays from its workbench and repairs the piece
	// with the engine's own repair), and WorkshopAnswer::Why gains kNoMaterials and kNotDamaged. No welcome bytes. 72 is
	// refused at the hello.
	// 74: the host's settlement figures (src/game/WorkshopNumbers.h): the host's game reports what each settlement it owns
	// shows in its workshop bar (kReportBenchNumbers: BenchNumbers: power made and needed, food, water, defense, beds,
	// people, happiness and where it is heading, and which of them its bar shows short), on a change and at most once a
	// second, and the server keeps them and tells the others (kBenchNumbers; a joiner, all of them after the settlement
	// owners; none: the host left, forget them all). A friend's game shows them in its workshop bar there and puts no
	// worth of copies on that workbench. No welcome bytes. 73 is refused at the hello.
	// 75: 72 (move), 73 (repair) and 74 (settlement figures) were made side by side on separate branches; together they
	// are 75, which holds all three: kMove = 4 and kRepair = 5, the Why reasons of both (kPieceWired, kPieceStacked,
	// kNoMaterials, kNotDamaged), message ids 190-191 (damage) and 192-193 (figures). 74 is refused at the hello.
	// 76: a friend's job for a settler at the host's settlement is such a request too (WorkshopRequestOp::kAssign = 6: the
	// settler as the session knows it in WorkshopRequest::settler, a new field at the end of the request, and the host's
	// piece in target; the host's game assigns it with the workshop's own script), with two more reasons for a refusal
	// after kNotDamaged (WorkshopAnswer::Why::kNoSuchSettler, kNotAssignable). And the host's game tells which of its
	// settlers each of its settlements has, those it has loaded (kReportSettlers 194, kSettlers 195: BenchSettlers; the
	// server keeps them for a joiner): a friend's workshop mode offers Command on those, whatever its own save holds. And a
	// settler the host's game made at run time (a beacon's recruit) is shared calm as a spawn of a kind of its own
	// (SpawnKind::kSettler, its workbench in Spawn::quest), with places of its own beside a fight's
	// (MAX_SETTLER_SPAWNS_PER_PLAYER). And a friend's supply line or move for the host's settler is a request too
	// (WorkshopRequestOp::kSupplyLine = 7, kTransfer = 8: the settler, and the destination settlement's location in target),
	// with three more reasons after kNotAssignable (kBadDestination, kNoLocalLeader, kAlreadyLinked); the host's game tells
	// the workbenches of every settlement its player owns and its Local Leader rank (kReportHostSettlements 196,
	// kHostSettlements 197: HostSettlements; the server keeps them for a joiner). No welcome bytes. 75 is refused at the
	// hello.
	// 77: a shot carries where its shooter aimed as it left and which projectile their gun fires (Shot::heading, pitch and
	// projectile, three new fields at the end: a player's own gunshots only, an NPC's, a swing's and every other action's
	// none, and never a runtime record's id), so a
	// friend's game sends the stand-in's tracer or beam along that aim, not the last one its position updates brought, and
	// of the shooter's record, which the stand-in's bare copy of the gun can't name (its mods and ammo pick it). No welcome
	// bytes. 76 is refused at the hello.
	// 78: a radiant's start says how the job was given in its owner's game (RadiantStart::intro, a new byte at the end
	// of kReportRadiantStart and kRadiantStarted: RADIANT_INTRO_PRESTON, RADIANT_INTRO_RADIO), which a Minutemen
	// settlement job's script keeps from its story event and a friend's game, started with none, sets in its own. No
	// welcome bytes. 77 is refused at the hello.
	// 79: a health report (kReportHealth, kActorHealth, and the healths a joiner is sent as kActorHealth) carries the
	// sender's health maximum for the NPC, in points, after the fraction (ActorHealth::maximum; 0: not said), so a game
	// can tell when its copy's maximum is not the one the NPC has in the game that runs it: the fractions then stand for
	// different amounts of health in the two games (CopyHealth::Maxima). A damage (kReportDamage, kActorDamaged) is as
	// it was. No new message ids, no welcome bytes. 78 is refused at the hello.
	// 80: a death can name the player whose blow it was when that is not its reporter (ActorDeath::killerId, a new field
	// at the end of kReportDeath and kActorDied): the game that runs an NPC names the friend whose damage took the last of
	// its health there, the server passes the name on only when that player was fighting the NPC, and the kill feed and
	// the corpse's push go by it (KillerOf). No new message ids, no welcome bytes. 79 is refused at the hello.
	// 81: a game's time scale says how its own player is paced in it: TimeScale::playerFactor, a float last on
	// kReportTimeScale and on each row of kTimeScales (how many times its world's pace the game's own player runs at:
	// Jet slows the world and the one who took it by amounts of their own), so a friend slowed alone has a stand-in, and
	// NPCs, whose legs keep the pace they cover the ground at (src/game/VatsTime.h, src/game/StandInTime.h). No new
	// message ids, no welcome bytes. 80 is refused at the hello.
	// 82: a storage container the host's game kept can be given back. The host's game says a workbench it listed is no
	// longer storage it keeps (kReleaseStorage 198: StorageRelease; its player lost the settlement), and the server tells
	// every game with a kStorageOwners entry whose ownerId is 0 (nobody keeps it; since: the first change numbered after),
	// which 81 refused. No welcome bytes. 81 is refused at the hello.
	// 83: an NPC's gear report says what its own reference carries besides (NpcEquipment::modsRead, actorMods, frame and
	// modsChanged, new fields at the end): the mods on the NPC itself (a robot's parts from the robot workbench,
	// src/game/ActorMods.h), which its copy in a friend's game is given (the session's build, the first runner's, kept by
	// the server: common/SessionBuilds.h), and the power armor frame it is in (the frame's furniture base). And a
	// player's game tells the weapons its own weapon racks show (kReportRackWeapons 200, kRackWeapons 201: RackWeapons, the
	// whole list each time, passed on and not kept), which every other game shows as copies nobody can take
	// (src/game/RackShare.h). No welcome bytes. 82 is refused at the hello.
	// 84: each rack weapon says which rack holds it in its owner's game (RackWeapon::rackBase and rackX, rackY, rackZ, new
	// fields at the end of each entry): its base and its place, so a game shows it only where a rack of that base stands at
	// that spot, not wherever any rack stands near. No new message ids, no welcome bytes. 83 is refused at the hello.
	// 85: a join over UDP no longer sends the password as typed. A server holding a password answers a hello that doesn't
	// prove it with kChallenge (a salt and a nonce, Challenge); the joiner says hello again with Hello::proof, an HMAC of
	// the nonce under a key made from the password (common/JoinProof.h). Steam joins still send the password in the hello
	// (Steam's connection is private). And the host lets each joiner who comes by address in by hand: kJoinWait tells the
	// joiner it waits, HostInfo::waiting lists them for the host's game, HostAction::kAdmit and kRefuse answer, a refusal
	// or a wait too long is a Reject (REJECT_JOIN_REFUSED, REJECT_JOIN_TIMEOUT). The hello has the new field at its end.
	// No welcome bytes, no session layout change. 84 is refused at the hello.
	// 86: a plugin NPC's vendor factions, `NpcIdentity::kVendorFactions` (a new flag in kReportNpcIdentity and kNpcIdentity,
	// the factions list holding only the vendor factions its game's own scripts put it in, told by whichever game says so and kept by
	// the server as the union): a settler assigned to a store in the game whose scripts ran the job is put in the store's vendor faction in the
	// other games too, so their barter menu shows the store's stock (their own).
	// And in the same number:
	// a player's status names the NPC they are in a conversation with (PlayerStatus::talkingTo, an id as a claim names
	// it, 0: none; the new field is last): one conversation per NPC, whoever starts first owns it, and a friend who presses E
	// on an NPC another player talks to is told so instead of getting a conversation of their own (src/game/TalkOwner.h).
	// And in the same number: an invisible wall (a CollisionMarker, base 00000021, src/game/BlockerShare.h) that a game's script
	// took down is a RefState too: open = kYes says the marker is disabled (the way is open), kNo that it stands, locked is never said,
	// and only a wall coming down is reported and applied; the server keeps it in its ref-state table as any door's, and replays it to a joiner.
	// No new message ids, no welcome bytes, no session layout change. 85 is refused at the hello.
	// 86 is the last of these numbers: 0.23's (LAST_NUMBER).
	//
	// From 0.24.0 on the mod's version names the protocol (common/VersionCheck.h): the hello carries it as a string
	// (Hello::modVersion, "0.24.1"), and the server lets in a joiner of its own major.minor whatever the patch. A change
	// to what goes over the wire, or to the session file's layout, is a new minor version (docs/RELEASING.md); a patch
	// release never makes one. The hello's old number slot holds HELLO_NUMBER, for good, so a copy at 0.23 or older
	// reads a number other than its own and refuses a new one; a new server reads it to tell such a copy from a new one.
	// Neither number is ever shown to anyone: refusals, logs and docs name versions.
	// 0.33.0: a game starting a load says so first (kReportLoading 207, kPlayerLoading 208: Loading), and its next state
	// says it is back. New message ids only, no welcome bytes, no session layout change.
	// Also in 0.33.0, the pieces on a power armor frame a game made and shares as a spawn go with it (kReportFrameKit 215,
	// kFrameKit 216, FrameKit), so every copy shows the suit. New message ids only.
	// 0.34.0: a built machine's animation goes to its copies (kReportBuiltAnims 217, kBuiltAnims 218, BuiltAnims),
	// and a press on a part a machine's script placed at it (an elevator's button) names the part's base (BuiltWant::kPart,
	// Activation::part, on the wire for that want alone). What a machine moved goes as a sum, never numbered
	// (kReportMachineMoves 219, MachineMoves), and every game is told what the piece holds after it (kBuiltContents 220,
	// BuiltContents). The session file has those pieces' contents (layout 50).
	// 0.35.0: the stories of quest mods (common/StoryWire.h): the host's plan of them (221, 222) and a move one of their
	// scenes or lines makes (223, 224). New message ids only, no welcome bytes, no session layout change.
	// 0.36.0: an NPC's hit on a stand-in says what it was before the stand-in's armor took its share (PlayerHit::kind, weapon,
	// explosion, rawDamage, attack, flags, blast, new fields at the end), so the victim's game makes it a real hit on its own
	// player from its own copy of the NPC: its own perks, armor, limbs and stagger apply (src/game/RealHits.h).
	// No new message ids, no welcome bytes, no session layout change.
	//
	// From 0.36.0 on a connection over UDP (a join by address, a dedicated server) is encrypted before any message: a
	// handshake opens it and every packet after is sealed (common/SecureLink.h). A copy before 0.36 is refused at the
	// handshake with a version refusal, and a new copy tells an old server its version the same way. The password's answer
	// is tied to the connection, and the server proves the password back (kPasswordProof).
	//
	// The name a player gave an NPC of theirs, a robot named at the robot workbench (kReportNpcName 232, kNpcName 233,
	// NpcName): new message ids only, no welcome bytes, no session layout change.
	//
	// After 0.39.0 (the release that takes it is a new minor version): a player's state names what they stand on, a lift's car or
	// another animated static (PlayerState::platform, a U32 last in the state; only when it isn't 0, platformNode and px, py, pz
	// after it), and a press on a world activator says which floor of a lift it asked for (Activation::floor, a byte last in
	// the message of a plugin's reference). No new message ids, no welcome bytes, no session layout change.
	//
	// After 0.40.3 (the release that takes it is a new minor version): the factions a player is in, for their stand-ins to be in
	// too (kPlayerFactions 273, PlayerFactions). A new message id only, no welcome bytes, no session layout change.
	//
	// After 0.42.0 (the release that takes it is a new minor version): which pieces of the host's settlements have a settler
	// (kReportTakenPieces 274, kTakenPieces 275, TakenPieces). New message ids only, no welcome bytes, no session layout change.
	//
	// After 0.42.1 (the release that takes it is a new minor version): a lock's state says whether it was locked just before, or
	// that the session went back to it (RefState::mark: a byte last in kReportRefState and kRefStateChanged, a list last in
	// kWorldState), and the welcome how often the session went back (Welcome::wentBack, wentBackBeyond: eight bytes, last).
	// No new message ids; session layout 60.
	//
	// 0.44.0: the one pile of shared storage (278 to 287). New message ids only, no welcome bytes; session layout 61, only once there is
	// a pile.
	// The rules carry a byte more, last (SessionRules::storageKept).
	// With it, the furniture an NPC sits or lies in (kReportNpcSeat 276, kNpcSeat 277, NpcSeat). New message ids only, no welcome
	// bytes, no session layout change.
	//
	// 0.45.0: what the session had put into a friend's own copy of storage before it was kept (kStorageEarlier 288). A new message id
	// only, no welcome bytes, no session layout change.
	//
	// 0.45.0 too: kReportWorkshopPower and kWorkshopPower may name a piece the
	// plugins placed (IsPoweredRef), and a piece's worth has a seventh value, its artillery (RESOURCE_KINDS). No new message ids, no
	// welcome bytes, no session layout change.
	//
	// After 0.45.0 (the release that takes it is a new minor version): the vehicle of a mod that a player drives (kVehicle 289, Vehicle),
	// and where it is from its driver, in their state (PlayerState::vehicle: a byte last in the state, six F32 after it when it is 1);
	// and a player who stands on one (PlayerState::ride: that byte is 2, then the driver's number and three F32).
	// No welcome bytes, no session layout change.
	//
	// After 0.48.0 (the release that takes it is a new minor version): a player who sits in a passenger's seat of one: that byte is 3,
	// and after the same the seat's number (U8) and which way it faces (F32). No welcome bytes, no session layout change.
	//
	// After 0.45.1 (the release that takes it is a new minor version): the host's settlers and the job each does
	// (kReportSettlerJobs 294, kSettlerJobs 295, SettlerJobs). New message ids only, no welcome bytes, no session layout change.
	//
	// After 0.45.1 too: the numbers that stand for weapons and armor in shared storage
	// (kNameGear 290, kGearTable 291). New message ids only, no welcome bytes; session layout 62, only once there is
	// such a number, a gift in the pile or a container for some only.
	//
	// After 0.46.0 (the release that takes it is a new minor version): the settlements each player owns and those a friend's game runs
	// (kReportOwnSettlements 298, kSettlementRunners 299). New message ids only, no welcome bytes; session layout 64, only once a friend's game runs one.
	// What the runner of one had scrapped there before the session (kReportClearedPieces 300, kClearedPieces 301): new message ids only.
	// Nothing sends them yet.
	//
	// The same: who may use a container of shared storage (kSetStorageAccess 292, kStorageAccess 293), and the answer to a move or a
	// stash of one who may not (StorageReason::kNoAccess, StashReason::kNoAccess).
	// After 0.46.0 (the release that takes it is a new minor version): who last used each power armor frame a plugin placed
	// (kFrameUsed 296, FrameUses), and such a frame in a loan by its own id (FrameBorrow, FrameLending, FrameReturn). Its pieces (FrameKit)
	// name its base and whether it is worn, last, for such a frame alone. A new message id only, no welcome bytes; session layout 63, only once somebody used such a frame.
	//
	// The same: what an NPC took out of shared storage (kReportOthersTook 297, OthersTook). A new message id only, no welcome bytes,
	// no session layout change.
	//
	// After 0.47.0 (the release that takes it is a new minor version): a stage of the plan that only the host's game runs, with the objectives the others see (StoryStage::hostsBench). Two
	// bytes more for each stage of a plan's quest (kStoryPlan 222 and its report), and three for each objective; the session file keeps no stages of one.
	//
	// The same: which built piece an alias of a shared quest holds in the host's game (kAliasPiece 304, AliasPiece). A new message id only,
	// no welcome bytes; not in the session file: the host's game says it afresh after a restart.
	//
	// The same: a player's game asks before it makes a story choice that shuts another out (kAskChoice 305, ChoiceAsk), and the
	// server answers whose stands (kChoiceAnswer 306, ChoiceAnswer). New message ids only, no welcome bytes; not in the session
	// file: the stages are, and they settle it.
	//
	// The same: a pressure plate that went off (TrapState::kSprung, in
	// kReportTrap and a live kTraps alone). No new message ids, no welcome bytes, no session layout change.
	//
	// 0.48.0: the rules carry a byte more, last (SessionRules::storageGear and gearKept).
	//
	// After 0.48.0 (the release that takes it is a new minor version): raids on settlements (common/RaidBook.h). kReportOwnSettlements begins with which lists it holds and may hold the raids in
	// the sender's world, kSettlementRunners ends with the raids underway, a death (kReportDeath, kActorDied) with whether its reporter's
	// raid it was and in whose raids it died, a world state with the raids' dead. No new message id, no welcome bytes; session layout 65, only once somebody died in a raid.
	//
	// 0.50.0: a raid's goals, and how it ended (kRaidGoals 307, RaidGoals). A new message id only, no welcome bytes; not in the session file:
	// the raider's game says them afresh.
	inline constexpr std::uint16_t LAST_NUMBER = 86;
	// What every hello from 0.24.0 on holds in the old number's slot: above every number a release used, so no server
	// of an older release takes a new hello for its own, and it never changes again.
	inline constexpr std::uint16_t HELLO_NUMBER = 87;
	inline constexpr std::uint16_t DEFAULT_PORT = 7779;
	// A name's bytes on the wire: Name::MAX_CHARACTERS characters of UTF-8, up to four bytes each (common/Name.h).
	inline constexpr std::size_t   MAX_NAME_LENGTH = 128;
	inline constexpr std::size_t   MAX_REASON_LENGTH = 200;
	// A load order on the wire (a hello's, kLoadOrder's): at most this many names, the light plugins' mark among them (the
	// game allows 255 full plugins plus thousands of light ones; the rest are left off), each of at most this many bytes
	// (a file name on Windows is at most 260 characters).
	inline constexpr std::size_t   MAX_PLUGINS = 512;
	inline constexpr std::size_t   MAX_PLUGIN_NAME_LENGTH = 260;
	// The plugins a host lets differ (sIgnoredPlugins) that kLoadOrder carries: far more than a host lists.
	inline constexpr std::size_t   MAX_IGNORED_PLUGINS = 64;
	inline constexpr std::size_t   MAX_PASSWORD_LENGTH = 64;
	// The password challenge (common/JoinProof.h): the server's salt and nonce, the joiner's answer and the server's proof.
	inline constexpr std::size_t   CHALLENGE_SALT_SIZE = 16;
	inline constexpr std::size_t   CHALLENGE_NONCE_SIZE = 32;
	inline constexpr std::size_t   PROOF_SIZE = 32;
	inline constexpr std::size_t   MAX_LINE_LENGTH = 200;  // a spoken line (subtitle text)

	// How a Reject's reason for the load order starts (LoadOrderDifference). The joiner's game names the plugins that
	// differ from the session's list (kLoadOrder, sent just before), so the reason names none.
	inline constexpr std::string_view REJECT_LOAD_ORDER = "Your load order is different from the other players.";

	// A Reject's reason when a hosted server's own game hasn't joined yet: the host's world decides the
	// session, so nobody else may arrive first. The client knows this one and tries again soon, not in a
	// minute. (Only the text: older clients show it and retry as for any refusal.)
	inline constexpr std::string_view REJECT_HOST_NOT_READY = "The host isn't in the game yet";

	// A Reject's reason for a player the host banned (Server's ban list), and for anyone new while the host has locked
	// the session. The joining game knows both: a banned one stops trying, a locked-out one tries again in a minute.
	inline constexpr std::string_view REJECT_BANNED = "The host has banned you from this session";
	inline constexpr std::string_view REJECT_LOCKED = "The session is locked: the host isn't letting anyone new in";

	// A Reject's reason for a joiner by address the host turned away, one the host didn't answer in time (or couldn't ask:
	// too many wait already), and one whose address gave too many wrong passwords. Text only: older clients show them as
	// they come. The joining game stops trying after the first two (the player joins again from the menu).
	inline constexpr std::string_view REJECT_JOIN_REFUSED = "The host didn't let you in";
	inline constexpr std::string_view REJECT_JOIN_TIMEOUT = "The host didn't answer in time. Try again later.";
	inline constexpr std::string_view REJECT_TOO_MANY = "Too many wrong passwords from your address. Try again in a few minutes.";

	// A Reject's reason for a player whose messages about items or the world failed at the server again and again, however often
	// their game joined again (PartGuard::LetGo). The game leaves the session and says so in its own words (session.fault_left).
	inline constexpr std::string_view REJECT_FAULT = "Something in the mod keeps failing on what your game sends. Please report it with your F4Multiplayer.log";

	// The local player's reference. Never shared: each game has its own.
	inline constexpr std::uint32_t PLAYER_REF_ID = 0x14;

	// A ContainerChange whose item is this (count -1) says its container or corpse was emptied of everything the
	// session shares: each game rolls a chest's and an NPC's leveled loot on its own, so the receiver gives up every
	// shared stack its own copy holds (LootSync). The player's reference is never an inventory item, so an older
	// build takes it for something it can't share and leaves it, and an older server keeps and numbers it like any.
	inline constexpr std::uint32_t CONTAINER_EMPTIED = PLAYER_REF_ID;

	// References are shared by form ID. Since protocol 36 every form ID on the wire is the session's (its plugin table,
	// kPluginTable): each game translates its own to it and back by plugin name (common/FormIds.h, FormTranslate.h), so
	// players with other mods, or the same mods in another order, play together. Before, the load order had to match.
	// A coordinate the game world can hold: finite and well inside the engine's limits (the Commonwealth
	// spans about 150,000 units; a value like 1e38 from a bad client would break cell lookup).
	inline constexpr float MAX_COORDINATE = 1.0e6f;
	[[nodiscard]] inline bool InWorld(float a_v)
	{
		return std::isfinite(a_v) && a_v >= -MAX_COORDINATE && a_v <= MAX_COORDINATE;
	}

	// Every float a game reads from its own state is checked with these before it goes on the wire. The engine can hand
	// us an infinite value or no number at all (a broken actor value, a physics blow-up, a console command), and a
	// friend's game either refuses the message, the sender then sending it again and again, or worse, takes it. A sender
	// skips the report when the next one will do (a position, a health share), or sends it with the bad value cleared
	// when the message says more than that value (a death, a hit, an item).
	template <class... T>
	[[nodiscard]] inline bool Finite(T... a_v)
		requires(sizeof...(T) > 0 && (std::is_arithmetic_v<T> && ...))
	{
		return (std::isfinite(static_cast<double>(a_v)) && ...);
	}
	[[nodiscard]] inline bool Finite(std::span<const float> a_v)
	{
		return std::ranges::all_of(a_v, [](float a_x) { return std::isfinite(a_x); });
	}
	// a_v, or a_cleared when it is no finite number.
	[[nodiscard]] inline float FiniteOr(float a_v, float a_cleared)
	{
		return std::isfinite(a_v) ? a_v : a_cleared;
	}

	// A health maximum a share can be taken of: a finite number above 0.
	[[nodiscard]] inline bool SharableMaximum(float a_maximum)
	{
		return std::isfinite(a_maximum) && a_maximum > 0.0f;
	}

	// The share of its maximum an actor's health (or the damage it took) is, 0..1, for a report: none when the maximum
	// is not a finite number above 0, or the health is no finite number. An infinite maximum would make every share 0
	// and set a friend's copy to no health; a share from no number is one their game refuses.
	[[nodiscard]] inline std::optional<float> HealthFraction(float a_health, float a_maximum)
	{
		if (!SharableMaximum(a_maximum) || !std::isfinite(a_health)) {
			return std::nullopt;
		}
		return std::clamp(a_health / a_maximum, 0.0f, 1.0f);
	}

	// Runtime-created references (0xFF......) differ per game, and the player is per game.
	[[nodiscard]] constexpr bool IsShareableRef(std::uint32_t a_id)
	{
		return a_id != 0 && a_id != PLAYER_REF_ID && (a_id >> 24) != 0xFF;
	}

	// An NPC a game made at runtime (a random encounter's raider, an ambush) is shared under a spawn id that game picks
	// and the server grants it (kReportSpawn): every other game places a copy of it (kSpawned), and the game that made it
	// runs it for good. A spawn id is in the runtime range too, so no game ever takes one for a reference of its own: each
	// game looks it up in its own book of spawns (src/game/SpawnBook.h), and the server in its own.
	[[nodiscard]] constexpr bool IsSpawnRef(std::uint32_t a_id)
	{
		return (a_id >> 24) == 0xFF && a_id != 0xFF000000;
	}

	// A reference a game made at runtime (what a player builds): the only pieces whose power is reported.
	[[nodiscard]] constexpr bool IsRuntimeRef(std::uint32_t a_id)
	{
		return (a_id >> 24) == 0xFF && a_id != 0xFF000000;
	}

	// A workshop piece whose power is told: one a game made at runtime, or one the plugins placed, which every game has.
	[[nodiscard]] constexpr bool IsPoweredRef(std::uint32_t a_id)
	{
		return IsRuntimeRef(a_id) || IsShareableRef(a_id);
	}

	// An NPC the session can name: one from a plugin file, or a spawn.
	[[nodiscard]] constexpr bool IsActorRef(std::uint32_t a_id)
	{
		return IsShareableRef(a_id) || IsSpawnRef(a_id);
	}

	// Spawns one game may share at once (a settlement's attackers are a dozen or two).
	inline constexpr std::size_t MAX_SPAWNS_PER_PLAYER = 96;
	// ...and beside them, the settlers the host's game made at run time and shares calm (SpawnKind::kSettler,
	// src/game/SettlerSpawns.h): places of their own, so a full settlement takes none of a fight's and a fight none of a
	// settlement's. A settlement grows well past twenty with its beacon and the player's recruits, and a game can have
	// several loaded, so 128. A friend on an older patch holds 160 friends' spawns (SpawnBook::Theirs::MAX, then 128 + 32),
	// so 128 settlers and a fight still fit there, and an older dedicated server stops at 32 and refuses the rest gracefully,
	// as it refuses any spawn past a full share.
	inline constexpr std::size_t MAX_SETTLER_SPAWNS_PER_PLAYER = 128;

	// ...and the power armor frames it made during play (SpawnKind::kFrame, src/game/FrameShare.h), as the settlers. Until
	// 0.36 they had 12 of a fight's places, and a player with more suits at home missed the rest in a friend's game.
	inline constexpr std::size_t MAX_FRAME_SPAWNS_PER_PLAYER = 64;

	// Largest item count a single container change may move.
	inline constexpr std::int32_t MAX_ITEM_COUNT = 1'000'000;

	// ENet channels
	inline constexpr std::uint8_t CHANNEL_RELIABLE = 0;
	inline constexpr std::uint8_t CHANNEL_STATE = 1;  // unreliable, sequenced
	inline constexpr std::uint8_t CHANNEL_COUNT = 2;

	// Ids taken on other branches and open pull requests, so two never pick the same value. Main is merged into next-1.0
	// after every merge, so a clash breaks one of them. Take the next free value, add it here in the same pull request, and
	// drop a line once its change is merged on main (the enum then holds it).
	//   203, 204  next-1.0, kill moves (kReportKillMove, kKillMove)
	//   205       quest alias deaths (kQuestAliasDeaths)
	//   206       free
	//   207, 208  the loading notice (kReportLoading, kPlayerLoading)
	//   209, 210  using what someone built (switches, built doors)
	//   211-214   moving a body by hand, renumbered from its first 203-206
	//   215, 216  the pieces on a frame made at runtime (kReportFrameKit, kFrameKit)
	//   217, 218  the animation a built machine was last given (kReportBuiltAnims, kBuiltAnims)
	//   219, 220  what machines moved, and what a built piece holds since (kReportMachineMoves, kBuiltContents)
	//   221-224   the stories of quest mods (kReportStoryPlan, kStoryPlan, kReportStoryMove, kStoryMove)
	//   225, 226  the places and people such a quest picked (kReportStoryPicks, kStoryPicks)
	//   227, 228  who makes the plan where no game hosts (kStoryOffer, kStoryAsk)
	//   229, 230  what a player rides (kReportRide, kPlayerRide)
	//   231       a quest creature that died unshared (kReportQuestAliasDeath)
	//   232, 233  the name a player gave an NPC (kReportNpcName, kNpcName)
	//   234, 235  the radio everyone hears together (kReportRadio, kRadio)
	//   236       the server's proof of the password (kPasswordProof)
	//   237, 238  a creature's grab of a player (kReportPlayerGrab, kPlayerGrab)
	//   239, 240  what a blow must take to put a player down (kReportVitals, kPlayerVitals)
	//   241, 242  what a player's ping means, or that it is gone (kPingWord, kPingWordOf)
	//   243, 244  who may build at the host's settlements (kSetBuilders, kBuildRight)
	//   245-248   friends' logs in a bug report (kAskReports, kReportAsked, kReportAnswer, kReportPiece)
	//   249, 250  an item given to a friend directly (kReportTrade, kTrade)
	//   251       what waits of a friend's builds while the host is away (kWaitingPieces)
	//   252       the piece a player is placing in workshop mode (kPlacing)
	//   253       how a player sneaks, and what an NPC has noticed of them (kSneak, the same number both ways)
	//   254       kept for something sent very often; past it, take 256 and up.
	//   256, 257  high fives, hugs and holding hands (kReportTogether, kTogether)
	//   258       the whole group down (kGroupDown)
	//   260, 261  a line of text chat (kReportChat, kChat)
	//   262-269   kept for what other mods' interactions send
	//   270       Overboss Colter's shield (kBossShield, the same number both ways)
	//   271, 272  the armor on a player's armor racks (kReportRackGear, kRackGear)
	//   273       the factions a player is in (kPlayerFactions, the same number both ways)
	//   274, 275  the host's pieces that have a settler (kReportTakenPieces, kTakenPieces)
	//   276, 277  the furniture an NPC sits in (kReportNpcSeat, kNpcSeat)
	//   278-283   the one pile of shared storage: a stash put in, whose share is what, handing out (kReportStash to kGoodbye)
	//   284, 285  the pile's book in the session file, never sent (kPileBook, kPileRecords)
	//   286       what the pile's changes did in all, after a world state (kPileTotals)
	//   287       which saves a world was made from (kWorldOrigin, the same number both ways)
	//   288       what the session had put into a viewer's own copy of storage before anybody kept it (kStorageEarlier)
	//   289       the vehicle a player drives, or where they left it (kVehicle, the same number both ways)
	//   290, 291  the numbers that stand for weapons and armor in shared storage (kNameGear, kGearTable)
	//   292, 293  who may use a container of shared storage (kSetStorageAccess, kStorageAccess)
	//   294, 295  the host's settlers and their jobs (kReportSettlerJobs, kSettlerJobs)
	//   296       the placed power armor frames a player used (kFrameUsed)
	//   297       what an NPC in the host's game took out of shared storage (kReportOthersTook)
	//   298, 299  the settlements each player owns, and those a friend's game runs, each with the raids (kReportOwnSettlements, kSettlementRunners)
	//   300, 301  what the runner of a friend's settlement had scrapped there (kReportClearedPieces, kClearedPieces)
	//   304       the built piece an alias of a quest mod's story holds in the host's game (kAliasPiece, the same number both ways)
	//   305, 306  a story choice that shuts another out, asked before it is made (kAskChoice, kChoiceAnswer)
	//   307       the goals of a player's raid on a settlement, and how it ended (kRaidGoals, the same number both ways)
	// A new type also goes in IsMessageType() and Samples() in tests/ProtocolSamples.h (the tests fail to build or fail without them), so the robustness tests reach its decoder.
	// Up to 254 a type is one byte on the wire. 255 is none: it says that the real one follows in two bytes, and those
	// begin at 256, so each type has one way to be written (Writer, Reader::Type; PeekType for a packet not read yet).
	inline constexpr std::uint8_t  LONG_TYPE = 255;
	inline constexpr std::uint16_t FIRST_LONG_TYPE = 256;
	enum class MessageType : std::uint16_t
	{
		// client -> server
		kHello = 1,
		kPlayerState = 2,
		kReportDeath = 3,  // an actor died in the sender's world
		kReportHealth = 4,  // the sender damaged an actor; this is its health now
		kReportContainer = 5,  // the sender took items from / put items into a container (one a player built: by its piece's key, ContainerChange::builder)
		kReportPickup = 6,     // the sender picked up an item lying in the world (RefPickedUp: where it lay)
		kReportRefState = 7,   // a door/container the sender used is now open/closed, locked/unlocked
		kEquipment = 8,        // what the sender is wearing and holding
		kClaimActors = 9,      // the sender has these NPCs loaded and offers to run their AI
		kReleaseActors = 10,   // the sender no longer runs these NPCs (unloaded or dead)
		kActorStates = 11,     // positions of NPCs the sender runs
		kPlayerHit = 12,       // an NPC in the sender's world hit another player's stand-in
		kReportQuestStage = 13,  // a quest reached a new stage in the sender's game
		kRequestWorldState = 14,  // the sender loaded a save and needs the session's changes again
		kReportShot = 15,         // the sender (or an NPC it runs) fired a weapon
		kReportStatus = 16,       // the sender's location, health and level, for the player list
		kReportTime = 17,         // the sender's time of day and weather (only the first player's are used)
		kReportXp = 19,           // the sender got XP for a kill; the others get a share
		kHeartbeat = 20,          // answered right away with kHeartbeatAck, to measure the connection
		kReportQuestDone = 21,    // the sender completed a quest themselves
		kRevive = 22,             // the sender helped a downed player up
		kVoice = 23,              // a piece of the sender's voice (Steam-compressed)
		kReportMarkers = 24,      // map markers the sender discovered
		kReportNpcEquipment = 26,  // what an NPC the sender runs is wearing and holding
		kReportNpcIdentity = 67,   // what an NPC the sender runs was rolled as: its leveled templates, level and factions
		kReportStorage = 68,       // the host's game: what one of its storage containers holds that the session shares (StorageListing)
		kViewStorage = 69,         // the sender opened or closed a storage container another game keeps (StorageView)
		kReportStorageShort = 70,  // the host's game: a friend's take its storage container held less of than was taken (StorageShort)
		kStorageSettle = 71,       // a game caught up after a load or a hello: which of its own numbered moves at storage another game keeps its world lacks, and the moves the session never numbered (StorageSettle)
		kReportFace = 27,          // the sender's character's face and body shape
		kReportWorkshopItem = 28,  // the sender placed, moved or scrapped a workshop object
		kReportExplosion = 29,     // an explosion after one of the sender's throws
		kReportActivation = 30,    // the sender pressed a button, switch or lever
		kReportSpawn = 31,         // the sender's game made an NPC at runtime; it shares it under this spawn id (again, plain, once its encounter is over)
		kRename = 32,              // the sender's name changed (a new character named in the opening after connecting)
		kRequestLoadOrder = 33,    // the sender wants the session's load order (answered with kLoadOrder)
		kReportDestruction = 34,   // destructible objects (a car, a barrel) the sender's game damaged past a stage (Destructions)
		kReportWorkshopPower = 62,  // which of the sender's own workshop pieces their game powers now
		kReportTrap = 64,           // a world trap in the sender's game went off, was disarmed or was taken (TrapState)
		kHostCommand = 54,         // the host's own game: kick, ban, unban, lock, unlock or change the password (HostCommand)
		kRequestHostInfo = 55,     // the host's own game wants the host controls' state (answered with kHostInfo)
		// 18 and 120 were the ping before version 43, which named only where the sender stood.
		kPing = 56,                // the sender pinged what is under their crosshair: a spot, an NPC, an item or a friend
		kSneak = 253,              // both ways: how the sender's player sneaks, or what the NPCs the sender runs have noticed of a friend who does (Sneak)
		kPingWord = 241,           // what the sender's last ping means, when it is more than "look here", or that they took it away (PingWord)
		kReportRadiantStart = 58,  // a radiant quest started in the sender's game: who and where it sends them to (RadiantRules)
		kReportRadiantStage = 59,  // a shared radiant quest reached a new stage in the sender's game
		kReportLine = 25,         // the sender (or an NPC it runs) said something
		kReportDamage = 51,       // the sender took this much (ActorHealth: a fraction of the maximum) off an NPC another game runs
		kReportDrop = 40,         // the sender dropped an item for the others to take (protocol 37)
		kClaimDrop = 41,          // the sender wants to take a dropped item, or gives back one it couldn't take
		kDropRecord = 42,         // the drops the sender's world holds (after its welcome and each load)
		kReportObjectHold = 52,   // the sender holds a loose object in their hands: where it is, in their own frame (unreliable)
		kReportObjectRest = 53,   // an object the sender moved: let go of (dropped or thrown), or come to rest
		kBorrowFrame = 72,        // the sender asks to borrow a friend's power armor frame, a spawn of the friend's game (FrameBorrow)
		kLendFrame = 73,          // the sender's game lends its frame to the friend who asked, with its pieces and core, or says why not (FrameLending)
		kReturnFrame = 74,        // the sender got out of a frame lent to them: where it stands, and what came back of its pieces (FrameReturn)
		kReportDamageAnswer = 75,  // the game that runs an NPC answers a friend's numbered damage on it: applied, or refused and why (DamageAnswer)
		kReportWorkshopGone = 76,  // pieces the server keeps as the sender's own building that the sender's world no longer has (the answer to kOwnWorkshopItems; WorkshopAudit)
		kReportWorkshopResources = 77,  // what each of the sender's own workshop pieces counts for in their settlement now: food, water, defense, beds, power (ResourceStates)
		kReportTerminalChoice = 78,     // our player made a choice at a quest's terminal: its row and the value it set (TerminalChoice)
		kReportBenchLinks = 79,   // the host's game: the workbenches its supply lines link to one of the workbenches it keeps as shared storage (BenchLinks)
		kReportCompanion = 80,    // the sender's Followers aliases hold this NPC now (recruited), or let it go (CompanionReport)
		kReportWorkshopRequest = 81,  // the sender built or wired something at a settlement the host owns: the host's game is asked to make it its own (WorkshopRequest)
		kReportWorkshopAnswer = 82,   // the host's game answers one of those: made, or refused and why (WorkshopAnswer)
		kReportTimeScale = 83,    // the sender's game is in VATS or not, and the time multiplier it runs at (TimeScale)
		kReportSettlementAttack = 88,  // an attack on a settlement runs in the sender's game: the host's game reports its phases, a friend's asks whose settlement it is (SettlementAttack)
		kReportSettlementOwner = 89,   // the host's game: whether a settlement is the host's, the answer to a friend's attack (SettlementOwner)
		kReportWorkshopDamage = 190,   // how damaged the sender's own workshop pieces are now: health and destroyed (PieceDamages)
		kReportBenchNumbers = 192,     // the host's game: what its settlements' workshop bars show, those that changed (BenchNumbers; none: forget them all)
		kReportSettlers = 194,         // the host's game: the settlers of one of its settlements it has loaded, when they change (BenchSettlers; workbench 0: forget them all)
		kReportHostSettlements = 196,  // the host's game: every settlement its player owns, and its Local Leader rank, when they change (HostSettlements; none: forget them)
		kReleaseStorage = 198,         // the host's game: a storage container it kept is no longer storage it keeps (StorageRelease)
		kReportRackWeapons = 200,      // the weapons the sender's own weapon racks show now, all of them (RackWeapons; none: they show nothing)
		kReportPlayerGrab = 237,       // an NPC the sender's game runs began a paired animation on a friend's stand-in, or it is over (PlayerGrab)
		kAskReports = 245,             // the sender writes a bug report and asks the others for theirs (the type alone; common/ReportBook.h)
		kReportVitals = 239,           // what a blow must take to put the sender's player down, and whether a kill move may play on them (PlayerVitals)
		kSetBuilders = 243,            // the host's own game: who may build at its settlements, and the friends it chose for it (SetBuilders)
		kReportKillMove = 203,         // the sender's player or an NPC its game runs began a paired kill move on an NPC (KillMove)
		kReportBuiltStates = 209,      // the open state of the sender's own switches and built doors, those that changed or all of them (BuiltStates)
		kReportBuiltAnims = 217,       // the animation events the sender's own built machines were last given by their scripts (BuiltAnims; 0.34.0)
		kReportMachineMoves = 219,     // what scripts moved in containers the sender built, summed (MachineMoves; 0.34.0)
		kReportQuestReward = 35,  // what a quest turned in here gave our player that the friends' games won't give by its stages: a line's or a turn-in stage's (QuestReward)
		kReportLoading = 207,     // the sender's game starts a load (a door, a fast travel, a coc, a save's load): no states until it ends (Loading; 0.33.0)
		kReportFrameKit = 215,    // the pieces on a frame the sender's game made and shares as a spawn, now (FrameKit; 0.33.0)
		kReportStoryPlan = 221,   // the host's game: one quest of the plan of the quest mods' stories it shares (StoryQuest, common/StoryWire.h; 0.35.0)
		kReportStoryMove = 223,   // a planned story's scene or line takes the sender's player somewhere (StoryMove; 0.35.0)
		kStoryOffer = 227,        // the sender's game would share its quest mods' stories (bShareModQuests); only a dedicated server answers (StoryOffer; 0.35.0)
		kReportStoryPicks = 225,  // what the sender's game picked for a planned quest as it started, or a question whether it may pick (StoryPicks; 0.35.0)
		kReportRide = 229,        // the sender's player rides a vertibird, at which seat, or rides nothing now (Ride; 0.35.0)
		kReportRadio = 234,       // how a radio station is in the sender's game, and what it plays there when it leads (RadioState)
		kReportQuestAliasDeath = 231,  // a run-once quest's creature died in the sender's game that no spawn of theirs stood for (QuestAliasDeath)
		kReportNpcName = 232,     // the name a player gave an NPC the sender's game runs, or their companion, as it is now (NpcName)

		kReportTrade = 249,       // the sender gives a friend beside them an item, theirs alone to take (Trade: the item as in kReportDrop)

		// server -> client
		kWelcome = 101,
		kChallenge = 157,  // the password's challenge: a salt and a nonce to answer in a hello again (Challenge)
		kJoinWait = 161,   // the host is deciding whether to let you in (the type alone); a reject or the welcome follows
		kPasswordProof = 236,  // the server knows the password too: its proof for the challenge just answered (PasswordProof), before the welcome or the wait
		kReject = 102,
		kPlayerJoined = 103,
		kPlayerLeft = 104,
		kPlayerStates = 105,
		kActorDied = 106,     // an actor died in another player's world
		kWorldState = 107,    // sent on join: everything that already happened this session
		kActorHealth = 108,   // an actor's health changed in another player's world
		kContainerChanged = 109,  // a player changed a container's contents (also echoed to that player; a built one's key as it is to the receiver)
		kRefPickedUp = 110,       // another player picked up this world item (RefPickedUp, the picker named by the server)
		kRefStateChanged = 111,   // a door/container's open or lock state changed in another player's world
		kPlayerEquipment = 112,   // what another player is wearing and holding
		kActorOwners = 113,       // who runs these NPCs' AI (0 = nobody)
		kActorStatesRelay = 114,  // NPC positions from their owners
		kPlayerDamaged = 115,     // an NPC hit you in another player's world
		kQuestStage = 116,        // a quest reached a new stage in another player's game
		kShotFired = 117,         // another player (or an NPC they run) fired a weapon
		kPlayerStatus = 118,      // another player's location, health and level
		kWorldTime = 119,         // the session's time of day and weather
		kPartyXp = 121,           // another player got XP for a kill
		kNpcEquipment = 128,      // what an NPC run by another player is wearing and holding
		kNpcIdentity = 167,       // what an NPC another player's game runs was rolled as there: the session's roll of it
		kStorageContents = 168,   // what a storage container holds in the game that keeps it, for the player viewing it (StorageListing)
		kStorageOwners = 169,     // whose game keeps the one true copy of storage containers (StorageOwners)
		kStorageRefused = 170,    // a move of ours at a storage container that didn't go through, or our view of it closed (StorageRefusal)
		kStorageCaughtUp = 171,   // the world state just sent answers the requests up to this one: our storage moves are settled next (StorageCaughtUp)
		kStorageReversals = 172,  // the session file only, never sent: the moves of friends at storage the true copy undid (StorageReversals)
		kPlayerFace = 129,        // another player's face and body shape
		kWorkshopItem = 130,      // a workshop object another player placed, moved or scrapped
		kWorkshopItems = 131,     // several of those at once (a joiner's catch-up)
		kExplosion = 132,         // an explosion from another player's throw
		kActivation = 133,        // another player pressed one
		kSpawned = 134,           // an NPC another player's game made at runtime: place a copy of it
		kRenamed = 135,           // another player's name changed
		kLoadOrder = 136,         // the session's load order (the host's): after a hello whose load order differs, or when asked
		kDestructions = 137,      // destructible objects damaged in another player's game, or the session's (playerId 0: catching up)
		kTimeScales = 138,        // who is in VATS, each game's time multiplier and the host's group VATS speed: each change, and to a joiner (TimeScales)
		kWorkshopPower = 162,    // which of another player's workshop pieces their game powers: their copies here show it
		kTraps = 164,             // world traps spent in the session: one that just went off in another game (live), or the list (catching up)
		kRemoved = 154,           // the host removed you (kicked or banned); the connection closes after it
		kHostInfo = 155,          // to the host's own game: the session's lock, password and ban list (HostInfo)
		kPinged = 156,            // another player pinged something
		kObjectHeld = 152,        // another player holds this object (unreliable); to a player refused it, who holds it
		kObjectRested = 153,      // an object another player let go of, or moved, and where it came to rest (playerId 0: the session's, catching up)
		kRadiantStarted = 158,    // a radiant quest started in another player's game, with its fills
		kRadiantStage = 159,      // a shared radiant quest reached a new stage in another player's game
		kPlayerReloaded = 160,    // another player loaded a save (asked for the world state again): their game knows no radiant run of ours
		kPluginTable = 145,       // the session's plugin table, which numbers every form ID on the wire: before the welcome, and when it grows
		kHeartbeatAck = 122,
		kQuestDone = 123,         // another player completed a quest
		kRevived = 124,           // another player helped you up
		kVoiceRelay = 125,        // a piece of another player's voice
		kMarkersFound = 126,      // map markers another player discovered (playerId 0: catching up)
		kLineSpoken = 127,        // another player (or an NPC they run) said something
		kActorDamaged = 151,      // another player took this much off an NPC: the game that runs it takes it off too
		kDropPlaced = 140,        // an item lies in the session for anyone to take (offered to its dropper alone first: DropClaim)
		kDropGone = 141,          // a dropped item was taken (by takerId: that game takes it) or went back to its owner
		kDropList = 142,          // every item lying in the session now (the answer to kDropRecord)
		kLoanAsked = 173,         // to a frame's owner alone: a friend asks to borrow it (FrameBorrow, playerId the friend)
		kFrameLent = 174,         // a frame is lent (to everyone, and to a joiner for each loan there is); a refusal, to the friend who asked alone (FrameLending)
		kFrameReturned = 175,     // a lent frame came back, or the loan ended without a return (FrameReturn::ended)
		kDamageAnswer = 176,      // to the player whose damage it was: applied by the NPC's runner, or refused (by the runner or the server) and why (DamageAnswer)
		kSessionWorld = 177,      // the session's NPC level, after the welcome and whenever it changes (SessionWorld; also in the session file)
		kRollLives = 178,         // how many times plugins' NPCs died this session (RollLife): a life's roll is seeded with it (also in the session file)
		kNpcIdentities = 179,     // several kNpcIdentity at once: a joiner's catch-up of the session's rolls
		kOwnWorkshopItems = 180,  // after the welcome and each load: what the server keeps as built by you, for your game to say which it no longer has (WorkshopAudit)
		kWorkshopResources = 181,  // what another player's workshop pieces count for in their settlement: our copies of them count in ours (ResourceStates)
		kTerminalChoice = 182,     // a choice another player made at a quest's terminal, or the session's latest of each (to a joiner): our game makes it too (TerminalChoice)
		kBenchLinks = 183,        // the workbenches the keeper's supply lines link to one it keeps: a friend's builds there use them too (BenchLinks)
		kCompanionOwner = 184,    // whose companion an NPC is (CompanionOwner): the answer to a report, every change to everyone, and the list to a joiner
		kWorkshopRequest = 185,   // to the host's game alone: a friend asks for a build or a wire at one of the host's settlements (WorkshopRequest, playerId the friend)
		kWorkshopAnswer = 186,    // to the friend who asked: the host's game made it, or it was refused (by the host's game or the server) and why (WorkshopAnswer)
		kSettlementAttack = 188,  // the host's attack on a settlement, each phase, to the others (and the live ones to a joiner); to the host's game, a friend's game's ask (SettlementAttack)
		kSettlementOwner = 189,   // whether a settlement is the host's, as the host's game said (SettlementOwner); settlement 0: the host left, forget them all
		kWorkshopDamage = 191,    // how damaged another player's workshop pieces are in their game: their copies here show it, wrecked or mended (PieceDamages)
		kBenchNumbers = 193,      // what the host's settlements' workshop bars show, as the host's game said (BenchNumbers); none: the host left or loaded, forget them all
		kSettlers = 195,          // the settlers of one of the host's settlements, as the host's game said (BenchSettlers; a joiner gets them all); workbench 0: forget them all
		kHostSettlements = 197,   // the host's settlements and Local Leader rank, as the host's game said (HostSettlements; a joiner gets them); none: forget them
		kRackWeapons = 201,       // the weapons another player's weapon racks show in their game, all of them (RackWeapons): shown here as copies nobody takes
		kSessionRules = 202,      // the session's rules changed mid-session (SessionRulesChanged; the dev channel's `rules set` on the host): played by from now
		kPlayerGrab = 238,        // an NPC another game runs grabbed a player there, or let go (PlayerGrab, with that game's player): played here on our copies, or on our player
		kPlayerVitals = 240,      // another player's (PlayerVitals)
		kBuildRight = 244,        // whether a player may build at the host's settlements (BuildRight): to that player, and to the host's game
		kWaitingPieces = 251,     // to a builder who is back: which of their own pieces still wait for the host's game, which it made meanwhile, and which are gone (WaitingPieces)
		kKillMove = 204,          // another game's player or NPC began a paired kill move (KillMove, with the server's id): played here on our copies
		kQuestAliasDeaths = 205,  // the quest aliases whose creature died in the session, all of them (QuestAliasDeaths): a new one of ours from such an alias is killed quietly, never shared
		kBuiltStates = 210,       // the open state of another player's switches and built doors in their game (BuiltStates): their copies here are set so
		kBuiltAnims = 218,        // the same of another player's machines in their game (BuiltAnims): their copies here are given them (0.34.0)
		kBuiltContents = 220,     // what the session has in a built piece a machine moved things in (BuiltContents; 0.34.0)
		kQuestReward = 146,       // a reward another player's turn-in gave (QuestReward, with the server's id): our game gives it too, once
		kPlayerLoading = 208,     // another player's game starts a load (Loading, with the server's id): its NPCs' copies are held still, its stand-in goes (0.33.0)
		kFrameKit = 216,          // the pieces on a frame another game made and shares as a spawn (FrameKit, with its owner), for our copy to show (0.33.0)
		kStoryPlan = 222,         // one quest of the host's plan (StoryQuest; 0.35.0)
		kStoryMove = 224,         // a planned story's scene or line takes another player somewhere (StoryMove, with the server's id): ours goes with them (0.35.0)
		kStoryAsk = 228,          // a dedicated server, to one who offered: make the plan and send it, as a host's game does; with a number, to everyone: so many of its quests changed since the session was last played (StoryOffer; 0.35.0)
		kStoryPicks = 226,        // the picks of a planned quest every game starts it with, or who is to make them (StoryPicks, with the server's id; 0.35.0)
		kPlayerRide = 230,        // what another player rides now (Ride, with the server's id): their stand-in sits there (0.35.0)
		kNpcName = 233,           // the name the session has for an NPC, cleaned (NpcName, with whose game said it); empty: none
		kTrade = 250,             // an item given to one player (Trade): offered to its giver first, then waiting for its receiver; told to those two alone
		kRadio = 235,             // who leads a radio station and what plays on it (RadioState, with the leader's id): each change, and to a joiner
		kReportAsked = 246,       // a player writes a bug report: the moment for every log, and whether this player is asked for theirs (ReportAsked)
		kReportAnswer = 247,      // both ways: what became of an ask for a player's report (ReportAnswer)
		kReportPiece = 248,       // both ways: a piece of a report a player said yes to sending, passed to the asker alone (ReportPiece)
		kPingWordOf = 242,        // what another player's ping means, or that it is gone (PingWord, with their id)
		kReportTogether = 256,    // (client -> server) the sender asks a friend for a high five, a hug or to hold hands, answers, or stops (Together)
		kTogether = 257,          // a friend asks for one, or one begins or is over, to the two alone (Together, with the friend's id)
		kGroupDown = 258,         // both ways: where our downed player lies and the safe spot our game knows; and to that player alone: everybody is down, start again there (GroupDown)
		kReportChat = 260,        // (client -> server) a line of text chat the sender wrote (Chat)
		kChat = 261,              // a line another player wrote, to everyone else in the session (Chat, with the writer's id)
		kBossShield = 270,        // both ways: how Overboss Colter's shield stands in the game that runs him (BossShield)
		kReportRackGear = 271,    // (client -> server) the armor the sender's own armor racks wear now (RackGears)
		kRackGear = 272,          // the armor another player's armor racks wear in their game: their copies here show it, nobody takes it (RackGears)
		kPlayerFactions = 273,    // both ways: the factions the sender's player is in, or another player's (PlayerFactions; a joiner gets everyone's)
		kReportSettlerJobs = 294,  // the host's game: the settlers of one of its settlements, loaded or not, with their jobs, when they change (SettlerJobs; workbench 0: forget them all)
		kSettlerJobs = 295,       // the same, as the host's game said (SettlerJobs; a joiner gets them all)
		kReportOthersTook = 297,  // the host's game: an NPC took something out of a container it keeps (OthersTook)
		kReportOwnSettlements = 298,  // (client -> server) every settlement the sender's player owns, and every raid in their world, when that changes (OwnSettlements)
		kSettlementRunners = 299,     // the settlements a friend's game runs, and whose, and the raids underway: all of them, when that changes (SettlementRunners; a joiner gets them)
		kReportClearedPieces = 300,   // (client -> server) what the sender's world has scrapped, or has standing after all, of a settlement's own things where their game runs it (ClearedPieces)
		kClearedPieces = 301,         // the same, as that game said (ClearedPieces; a joiner gets all of it, after kSettlementRunners)
		kReportTakenPieces = 274,  // the host's game: the pieces of one of its settlements that have a settler, when they change (TakenPieces; workbench 0: forget them all)
		kTakenPieces = 275,       // the same, as the host's game said (TakenPieces; a joiner gets them all)
		kReportNpcSeat = 276,     // the furniture an NPC the sender runs sits or lies in now, or that it is in none any more (NpcSeat)
		kNpcSeat = 277,           // the same, of an NPC another player's game runs (NpcSeat; a joiner gets each one that sits)
		kReportStash = 278,       // (client -> server) the sender's own stash at a shared container goes into the pile, all of it at once (StashReport)
		kStashRefused = 279,      // what of it didn't go in, back to the sender's stash; to the host's game with no stacks: the pile takes no more (StashRefusal)
		kPileMarks = 280,         // which of the numbered changes sent next are the pile's: a stash put in, a share taken out, a share handed over (PileMarks)
		kReportPileDone = 281,    // the host's game: every numbered change before this one is in its world (PileDone)
		kLeaving = 282,           // (client -> server) the sender's player wants to leave: their shares are handed out first
		kGoodbye = 283,           // the answer: they may go (Goodbye); said back by their game, which then has every share sent before it
		kPileBook = 284,          // the session file's alone: whose share of a container's item is how much (PileEntry)
		kPileRecords = 285,       // the session file's alone: what the pile's book remembers of numbered changes (PileRecords)
		kPileTotals = 286,        // after a world state: what the receiver's game has done with the pile in all, by container and item (PileTotals)
		kWorldOrigin = 287,       // both ways: whose saves the sender's world was made from; the server hands friends the host's (WorldOrigin)
		kStorageEarlier = 288,    // before the contents a view shows: what the session had put into the viewer's own copy before anybody kept it (StorageListing)
		kVehicle = 289,           // both ways: the vehicle the sender (or another player) drives or left standing, or that there is none any more (Vehicle)
		kNameGear = 290,          // (client -> server) what the sender's own next numbers for weapons and armor stand for (GearNames)
		kGearTable = 291,         // the session's numbers for weapons and armor, and what each stands for (GearNumbers)
		kSetStorageAccess = 292,  // (client -> server) who may use a container of shared storage, from its owner alone (SetStorageAccess)
		kStorageAccess = 293,     // whether the receiver may use a container of shared storage, and what its owner set (StorageAccessRight)
		kPlacing = 252,           // both ways: the piece the sender (or another player) holds in workshop mode now, or that they hold none (Placing)
		kAliasPiece = 304,        // both ways, the host's game's: the built piece an alias of a shared quest holds there, or that it holds none (AliasPiece)
		kAskChoice = 305,         // (client -> server) may the sender's player make this story choice, or: they don't make it after all (ChoiceAsk)
		kChoiceAnswer = 306,      // whose choice stands, or that it is open again (ChoiceAnswer)
		kRaidGoals = 307,         // both ways: the goals of the sender's raid on a settlement, or of another player's, or how it ended (RaidGoals; a joiner gets those underway)
		kFrameUsed = 296,         // (client -> server) the placed power armor frames the sender's player used: just now, or as their save remembers them (FrameUses)
	};

	enum StateFlags : std::uint8_t
	{
		kNone = 0,
		kRunning = 1 << 0,
		kSneaking = 1 << 1,
		kWeaponDrawn = 1 << 2,
		kInAir = 1 << 3,      // off the ground (jumping or falling)
		kJumping = 1 << 4,    // left the ground by jumping rather than falling
		kSwimming = 1 << 5,
		kOwnDirection = 1 << 6,  // an NPC's direction is its owner's graph's own (ActorState::direction)
		kOwnGait = 1 << 7,       // an NPC's gait is its owner's graph's own (ActorState::gait and gaitRate), a person's or a creature's
	};

	// Where the vehicle a player drives is from where their state has them, and how it is turned (radians, as a reference's angles),
	// at that moment.
	struct VehiclePose
	{
		std::array<float, 3> offset{};
		std::array<float, 3> rotation{};

		// The largest are airships a few hundred metres long, driven from one end.
		static constexpr float MAX_OFFSET = 16384.0f;
		static constexpr float MAX_ANGLE = 64.0f;  // ten turns: no engine angle is near it

		bool operator==(const VehiclePose&) const = default;

		[[nodiscard]] bool Valid() const
		{
			const auto within = [](const std::array<float, 3>& a_values, float a_most) { return std::ranges::all_of(a_values, [&](float a_v) { return a_v >= -a_most && a_v <= a_most; }); };
			return within(offset, MAX_OFFSET) && within(rotation, MAX_ANGLE);
		}
	};

	// The vehicle a player stands on, by the number of who drives it or left it standing (it is that one's Vehicle), and where they are
	// on it, in its own axes (src/game/VehicleRide.h).
	struct VehicleRide
	{
		std::uint32_t        driver = 0;
		std::array<float, 3> at{};
		std::uint8_t         seat = 0;       // they sit in its seat of this number, from 1 in the mod's own list; 0: they stand
		float                facing = 0.0f;  // seated: radians, from the way the vehicle faces

		bool operator==(const VehicleRide&) const = default;

		[[nodiscard]] bool Valid() const
		{
			return driver != 0 && std::isfinite(facing) && std::abs(facing) <= 8.0f && std::ranges::all_of(at, [](float a_v) { return a_v >= -VehiclePose::MAX_OFFSET && a_v <= VehiclePose::MAX_OFFSET; });
		}
	};

	// A player's transform and movement, sampled on the owning client.
	struct PlayerState
	{
		std::uint32_t sequence = 0;    // increases per sample; receivers drop older ones
		std::uint32_t cell = 0;        // interior cell form ID, or 0 when outside
		std::uint32_t worldspace = 0;  // worldspace form ID, or 0 when inside
		float         x = 0, y = 0, z = 0;
		float         heading = 0;  // radians
		float         speed = 0;     // units/second, for picking walk/run animations
		std::uint16_t moveMode = 0;  // ActorState::moveMode bits (walk/run/sprint/sneak), copied to the puppet
		std::uint8_t  flags = kNone;
		// The sender's clock when it was sampled, in ms (any start; it wraps after 49 days), so the receiver can
		// place it in time however late it came; 0 when not known.
		std::uint32_t sentMs = 0;
		// Where the owner goes and looks: their graph's Direction, travel relative to facing in 256ths of a turn
		// (0 forward, 64 right, 128 back, 192 left), and the pitch they aim at, up (+) or down (-) in degrees.
		std::uint8_t direction = 0;
		std::int8_t  pitch = 0;
		// What they stand on when the game's own animation moves such things (a lift's car; src/game/PlatformRide.h): the
		// reference, the node of its 3D under their feet by name (empty: the root of its 3D), and where they are from that
		// node. A friend's game places the stand-in from its own copy of the node, so it rides the car drawn there. 0: the
		// ground, or anything else, and then nothing more of this is on the wire.
		std::uint32_t platform = 0;
		std::string   platformNode;
		float         px = 0, py = 0, pz = 0;
		// The vehicle of a mod they drive (Vehicle says which): in the same packet as their own place, so the two are never drawn apart.
		std::optional<VehiclePose> vehicle;
		// Or a friend's that they stand on: nobody does both, and with both only the one they drive is sent.
		std::optional<VehicleRide> ride;

		static constexpr std::size_t MAX_PLATFORM_NODE = 64;
		// A car is a room, and its node is in it or near it: a longer way from the node is no place on it.
		static constexpr float       MAX_PLATFORM_OFFSET = 2048.0f;

		// Nothing named, or a reference every game has, a node name of printable characters, and a place near the node.
		[[nodiscard]] bool PlatformValid() const
		{
			if (platform == 0) {
				return platformNode.empty() && px == 0.0f && py == 0.0f && pz == 0.0f;
			}
			const auto close = [](float a_v) { return std::isfinite(a_v) && a_v >= -MAX_PLATFORM_OFFSET && a_v <= MAX_PLATFORM_OFFSET; };
			return IsShareableRef(platform) && platformNode.size() <= MAX_PLATFORM_NODE &&
			       std::ranges::all_of(platformNode, [](char a_c) { return a_c >= 0x20 && a_c < 0x7F; }) && close(px) && close(py) && close(pz);
		}

		[[nodiscard]] bool IsFinite() const
		{
			return InWorld(x) && InWorld(y) && InWorld(z) &&
			       std::isfinite(heading) && std::isfinite(speed) && PlatformValid() && (!vehicle || vehicle->Valid()) && (!ride || ride->Valid());
		}
	};

	// PlayerState::direction from the graph's Direction (a fraction of a turn), and back.
	inline std::uint8_t PackDirection(float a_turns)
	{
		if (!std::isfinite(a_turns)) {
			return 0;
		}
		return static_cast<std::uint8_t>(std::lround((a_turns - std::floor(a_turns)) * 256.0f) & 0xFF);
	}
	inline float UnpackDirection(std::uint8_t a_direction)
	{
		return static_cast<float>(a_direction) / 256.0f;
	}

	// PlayerState::pitch from a pitch in degrees, held to a quarter turn either way.
	inline std::int8_t PackPitch(float a_degrees)
	{
		return std::isfinite(a_degrees) ? static_cast<std::int8_t>(std::clamp(std::lround(a_degrees), -90L, 90L)) : std::int8_t{ 0 };
	}

	// PlayerState::sentMs for a moment on the sender's steady clock (never 0, which means not known).
	inline std::uint32_t SentMs(std::chrono::steady_clock::time_point a_at)
	{
		const auto ms = static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(a_at.time_since_epoch()).count());
		return ms ? ms : 1;
	}

	// Which of a session's container changes a player's world already contains: the changes
	// before containerFrom, if sessionId is the server's current session (otherwise none).
	struct WorldRequest
	{
		// Why the world is asked for (reason): the hello's request is in Hello, never sent on its own.
		static constexpr std::uint8_t kHello = 0;
		static constexpr std::uint8_t kLoad = 1;  // a save was loaded: the game's world is another one
		static constexpr std::uint8_t kGap = 2;   // a change is still missing: the world is the same, asked again

		std::uint64_t sessionId = 0;
		std::uint32_t containerFrom = 0;
		std::uint8_t  reason = kHello;
	};

	struct Hello
	{
		std::uint32_t magic = MAGIC;
		// The old protocol number's slot: HELLO_NUMBER from 0.24.0 on; a copy at 0.23 or older has its own number here.
		std::uint16_t number = HELLO_NUMBER;
		// The joiner's mod version, "0.24.1" (VersionCheck::OWN). Right after the number, for good: whatever else a later
		// version changes in the hello, every version reads this much of it.
		std::string   modVersion{ VersionCheck::OWN };
		std::uint32_t contentHash = 0;  // hash of the client's load order; all players must match
		std::string   name;
		std::string   password;
		std::uint32_t appearance = 0;  // NPC base form others should use for this player (0 = their default)
		WorldRequest  world;
		// Random, kept on the player's PC: the server gives a player who comes back the same player
		// ID, so their own changes to the world are still known as theirs. 0 = none.
		std::uint64_t identity = 0;
		// The load order (plugin file names, in order: ComparedLoadOrder), so a refusal can say which plugins differ
		// and a joiner can be sent the session's to compare with its own (kLoadOrder). At most MAX_PLUGINS.
		std::vector<std::string> plugins;
		// The answer to a server's kChallenge (protocol 85), PROOF_SIZE bytes; empty in a hello that answers none. With it the
		// password field is empty (a join over UDP never sends the password).
		std::vector<std::uint8_t> proof;
		// The joiner's Fallout 4, "1.11.191" (GameCheck.h), only when it is not the one the mod is built for: empty for
		// 1.11.240, whose hello is the same bytes as before. One that names a version sets the byte at the old list's place
		// too, so a server from before this, which would let it in without a word, refuses it.
		std::string gameVersion;
	};

	// kChallenge: what a server holding a password asks of a hello that doesn't prove it: HMAC-SHA256 of the nonce and the
	// connection's channel binding under Argon2id(password, salt) (common/JoinProof.h). The salt is the server's for its
	// run; the nonce is new for each connection and good for one answer.
	struct Challenge
	{
		std::vector<std::uint8_t> salt;   // CHALLENGE_SALT_SIZE bytes
		std::vector<std::uint8_t> nonce;  // CHALLENGE_NONCE_SIZE bytes

		bool operator==(const Challenge&) const = default;
	};

	// The session's load order as the server has it (the host's hello's, or a dedicated server's first arrival's), for a
	// joiner to compare with its own (src/net/ModDiff.h): sent before a refusal for the load order, before the welcome
	// of a joiner whose list differs only in plugins the host lets differ, and when a player asks (kRequestLoadOrder).
	// Information only: whether a joiner is let in is still decided by the hello's hash.
	struct LoadOrder
	{
		std::vector<std::string> plugins;  // as Hello::plugins
		// The plugins the host lets differ (sIgnoredPlugins: SameLoadOrderIgnoring), for the joiner's game to leave out
		// as the server does. At most MAX_IGNORED_PLUGINS.
		std::vector<std::string> ignored;

		bool operator==(const LoadOrder&) const = default;
	};

	// kRequestLoadOrder: the type alone.
	struct LoadOrderRequest
	{};

	// The host's rules for everyone in the session (protocol 49): the host's ini (F4MPServer: its options), sent with the
	// welcome, so every game, the host's own included, plays by the same ones. The defaults are the mod's behaviour before
	// there were rules (and VATS in real time, which is new).
	// The level every game rolls leveled NPCs at (sNpcLevel; common/SessionLevel.h, docs/SHARED-ROLLS.md).
	enum class NpcLevelRule : std::uint8_t
	{
		kOwn = 0,      // each game its own player's: the rolls are made the same only by the reports (before 0.10.2's way)
		kHighest = 1,  // the highest any player has had in the session
		kHost = 2,     // the host's
		kAverage = 3,  // the mean of the players' here now, rounded (the default)
	};
	inline constexpr std::uint8_t NPC_LEVEL_RULES = 4;

	// The legendary chance's multiplier every game rolls leveled NPCs with (sLegendaryDifficulty; common/SessionLevel.h):
	// the game's own comes from its difficulty (Survival's is higher than Normal's), so each player's game had its own.
	enum class LegendaryRule : std::uint8_t
	{
		kOwn = 0,      // each game its own difficulty's
		kAverage = 1,  // the mean of the multipliers of the players here now (the default)
		kHost = 2,     // the host's
	};
	inline constexpr std::uint8_t LEGENDARY_RULES = 3;

	// Which quests a session shares besides the side quests (sQuests; src/game/QuestFilter.h): only with the story shared
	// (sStory = shared), which decides the main story's, the factions' and the dialogue quests'.
	enum class QuestRule : std::uint8_t
	{
		kStory = 0,  // the story's only (what every session shared before protocol 58; the default until 0.44.0)
		kSafe = 1,   // the default: and QuestFilter::SAFE's: misc quests and quests under no type with objectives that are the same in every game
	};
	inline constexpr std::uint8_t QUEST_RULES = 2;

	// Who may build at the host's settlements: build, wire, scrap, store, move, repair, and give its settlers jobs. The host
	// always may. The chosen friends are the server's to keep, by their game's identity (SetBuilders).
	enum class BuildRule : std::uint8_t
	{
		kEveryone = 0,  // every player (the default, as before 0.37.0)
		kChosen = 1,    // the friends the host chose
		kHostOnly = 2,  // nobody but the host
	};
	inline constexpr std::uint8_t BUILD_RULES = 3;

	struct SessionRules
	{
		// Downed and revive (src/game/DownRules.h).
		bool          revive = true;              // a lethal hit knocks a player down for friends to help up (bRevive)
		std::uint16_t bleedOutSeconds = 45;       // down this long without help: dead (iBleedOutSeconds)
		std::uint16_t helpTenths = 20;            // staying next to a downed friend this long (tenths of a second) helps them up (fReviveSeconds)
		std::uint8_t  reviveHealth = 30;          // percent of their health a player gets up with (iReviveHealth)
		std::uint8_t  maxRevives = 0;             // times a player can be helped up within the window; 0 = no limit (iMaxRevives)
		std::uint16_t reviveWindowMinutes = 0;    // that window; 0 = per fight (iReviveWindowMinutes)
		std::uint16_t downCooldownSeconds = 0;    // helped up, a lethal hit within this long kills (iReviveCooldownSeconds)
		bool          reviveOutsideCombat = false;  // friends can only help while they are not in a fight (bReviveOutOfCombat)
		// A downed player can crawl slowly with their movement keys while they wait (bDownedCrawl; experimental, off).
		// Welcome flag bit 16, with no version of its own: a game from before it ignores the bit and does not crawl,
		// which moves nobody but its own player.
		bool          downedCrawl = false;

		// Time (src/game/RealTime.h): in a session, VATS runs in real time instead of slowing the game.
		bool realTimeVats = true;  // VATS (bRealTimeVats)

		// Settlements (src/game/BuiltWalk.h): a guest's game also reports what its player built before the session, not only
		// the host's (bShareGuestBuilds). A flag bit no older build sets or reads, so the protocol stays as it was.
		bool shareGuestBuilds = false;

		// Storage (src/game/StorageView.h, common/StorageBook.h): the host's game keeps the one true copy of a home's or a
		// settlement's containers, and a friend's game shows them and moves through it (bSharedStorage; a game that
		// hosts has it on by default since 0.45.0, a dedicated server never).
		// Welcome flag bit 32, as shareGuestBuilds: a build that neither sets nor reads it keeps 0.9.2's way.
		bool sharedStorage = false;
		// With sharedStorage off: whether the session keeps storage all the same. The server says so once a session has shared any,
		// also of an earlier run. The host's game goes on listing its containers and every game goes on settling its loads, but
		// friends are shown their own copies and have their shares back. So the switch may be turned as the session runs, and a
		// save loaded after it still finds its moves undone or done again. No setting: only the server sets it.
		bool storageKept = false;
		[[nodiscard]] bool KeepsStorage() const { return sharedStorage || storageKept; }
		// Weapons and armor are in shared storage too, each kind of them under a number (common/GearTable.h; bSharedStorageGear, on
		// by default there). Nothing without sharedStorage. It may go on as the session runs, never off: turned off, it counts from
		// the next time the host starts hosting.
		bool storageGear = false;
		// With storageGear off: the session has such numbers from when it was on. The host's game goes on counting them in its
		// containers, and each friend is handed theirs; nobody is shown any, and none go in. The server's word, no setting.
		bool gearKept = false;

		// Gifts (src/game/GiftBook.h): a weapon or armor a player puts in a container (not a workbench, a vendor's or a
		// companion's) is given: it lies there in every friend's copy of the container, and the server grants it to whoever
		// takes it first (bContainerGifts; on by default since 0.30.0, which also gives through the containers players built).
		// Welcome flag bit 64, as sharedStorage: off, the server refuses a gift's report, and the item stays in its player's own
		// copy of the container, as in 0.9.2.
		bool containerGifts = true;

		// Saves (src/game/AutoSaveRules.h): a player's game makes an autosave as they go down, so a bleed-out loads the
		// moment they went down instead of whatever save was newest (bSaveOnDown; off by default). Welcome flag bit 128, as
		// sharedStorage: a build that neither sets nor reads it makes no such save, which changes no game but its own.
		// Bit 128 is the flag byte's last: a further rule needs a byte of its own after the limits.
		bool saveOnDown = false;

		// Leveled NPCs (src/game/SharedRoll.h): the level every game rolls them at (sNpcLevel; protocol 57, a byte of its own
		// after the limits). With kOwn each game rolls at its own player's level and only the reports make the rolls agree.
		NpcLevelRule npcLevel = NpcLevelRule::kAverage;
		// Their legendary chance (sLegendaryDifficulty; protocol 57, the byte after npcLevel): whose difficulty's multiplier.
		LegendaryRule legendary = LegendaryRule::kAverage;

		// Quests (src/game/QuestSync.cpp): with kSafe, QuestFilter::SAFE's too (sQuests; protocol 58, the byte after
		// legendary).
		QuestRule quests = QuestRule::kSafe;

		// Catch-up XP (common/CatchUpXp.h): the percent of extra kill XP a player gets for each level they are below the
		// players' average level (at most doubling it), and the percent less of friends' kill XP for each level above
		// (iCatchUpXp; protocol 64, the byte after quests). 0: off, every game's XP as the game gives it. On at 10 unless
		// the host says otherwise.
		std::uint8_t catchUpXp = 10;
		// Group difficulty (common/GroupDifficulty.h): the percent tougher enemies are for each player in the session
		// beyond the first, as every game's hits taking that much less off NPCs (iGroupDifficulty; protocol 64, the byte
		// after catchUpXp). 0: off.
		std::uint8_t groupDifficulty = 0;
		// The shared workshop (src/game/SharedWorkshop.h): at a settlement the host owns, a friend's build or wire is made by the
		// host's game as the host's own piece, and the friend sees a copy, as of any of the host's pieces (bSharedWorkshop; on
		// by default; protocol 67, the byte after groupDifficulty). Off: a friend's piece there stays their own, as before.
		bool sharedWorkshop = true;
		// ...and whether a friend may scrap or store (later: move) the host's pieces there, a request the host's game performs
		// on its own piece (bSharedWorkshopEdit; on by default; protocol 68, the byte after sharedWorkshop; a store since
		// 71). Off: a friend's workshop mode refuses the key on the host's piece, as phase 1 did, and the host's game refuses
		// the request too.
		bool sharedWorkshopEdit = true;
		// Loot (src/game/LootSync.h PerPlayerHolder): each player loots on their own at every holder shared storage doesn't
		// keep and no player built (chests, corpses, and homes' and settlements' containers while shared storage is off), and
		// the loose items and plants in the world; no game reports its player's moves there or applies a friend's
		// (bPerPlayerLoot; off by default; 0.25.0, the byte after sharedWorkshopEdit, before the host's id). The host's rule,
		// never a player's own: with one game keeping its loot and another sharing it, what one player took would stay in a
		// friend's copy, and the session's loot would split. Shared storage, built containers, gifts and the rest sync as ever.
		bool perPlayerLoot = false;
		// A creature's kill move plays on a player whom its blow would put down (src/game/KillPairs.h; bCreatureKillMoves; on by
		// default; 0.37.0, the byte after perPlayerLoot). Off: such a blow lands as any other, and no move plays on a player.
		bool creatureKillMoves = true;
		// Who may build at the host's settlements (0.37.0, the byte after creatureKillMoves). For one who may, sharedWorkshopEdit
		// goes on saying whether they may also scrap, store, move and repair; the server refuses every request of one who may not.
		BuildRule whoBuilds = BuildRule::kEveryone;
		// With everybody down, the group starts again together at the last safe spot instead of each one dying and loading
		// (common/GroupBook.h; bGroupRestart; on; the byte after whoBuilds).
		bool groupRestart = true;

		// Limits: what an ini or the wire may ask for is brought within them (Clamped).
		static constexpr std::uint16_t MIN_BLEED_OUT = 5, MAX_BLEED_OUT = 600;
		static constexpr std::uint16_t MIN_HELP_TENTHS = 5, MAX_HELP_TENTHS = 300;
		static constexpr std::uint8_t  MIN_REVIVE_HEALTH = 1, MAX_REVIVE_HEALTH = 100;
		static constexpr std::uint16_t MAX_REVIVE_WINDOW = 600;
		static constexpr std::uint16_t MAX_DOWN_COOLDOWN = 3600;
		static constexpr std::uint8_t  MAX_CATCH_UP_XP = 100;        // one level behind doubles the XP already
		static constexpr std::uint8_t  MAX_GROUP_DIFFICULTY = 200;  // GroupDifficulty::MAX_PERCENT: two players, thrice as tough

		[[nodiscard]] SessionRules Clamped() const
		{
			auto out = *this;
			out.bleedOutSeconds = std::clamp(bleedOutSeconds, MIN_BLEED_OUT, MAX_BLEED_OUT);
			out.helpTenths = std::clamp(helpTenths, MIN_HELP_TENTHS, MAX_HELP_TENTHS);
			out.reviveHealth = std::clamp(reviveHealth, MIN_REVIVE_HEALTH, MAX_REVIVE_HEALTH);
			out.reviveWindowMinutes = (std::min)(reviveWindowMinutes, MAX_REVIVE_WINDOW);
			out.downCooldownSeconds = (std::min)(downCooldownSeconds, MAX_DOWN_COOLDOWN);
			if (static_cast<std::uint8_t>(npcLevel) >= NPC_LEVEL_RULES) {
				out.npcLevel = NpcLevelRule::kAverage;
			}
			if (static_cast<std::uint8_t>(legendary) >= LEGENDARY_RULES) {
				out.legendary = LegendaryRule::kAverage;
			}
			if (static_cast<std::uint8_t>(quests) >= QUEST_RULES) {
				out.quests = QuestRule::kStory;
			}
			if (static_cast<std::uint8_t>(whoBuilds) >= BUILD_RULES) {
				out.whoBuilds = BuildRule::kEveryone;
			}
			out.catchUpXp = (std::min)(catchUpXp, MAX_CATCH_UP_XP);
			out.groupDifficulty = (std::min)(groupDifficulty, MAX_GROUP_DIFFICULTY);
			return out;
		}

		// These rules with the ones of a_asked that may change as the session runs. The rest stay as the session began with
		// them: what they keep apart or bring together (the story's catch-up, loot, the shared workshop) is set up as a game
		// joins. Shared storage opens and closes (storageKept). Who may build has a message of its own (SetBuilders).
		[[nodiscard]] SessionRules WithLive(const SessionRules& a_asked) const
		{
			auto out = a_asked;
			out.quests = quests;
			out.perPlayerLoot = perPlayerLoot;
			out.containerGifts = containerGifts;
			out.storageKept = storageKept;  // the server's alone to say
			out.storageGear = storageGear || a_asked.storageGear;  // on as it runs, off only from the next hosting
			out.gearKept = gearKept;
			out.sharedWorkshop = sharedWorkshop;
			out.whoBuilds = whoBuilds;
			return out.Clamped();
		}

		bool operator==(const SessionRules&) const = default;
	};

	// What the host may change as the session runs, all of it at once (HostAction::kSetRules): the rules (those of
	// SessionRules::WithLive), and what the server alone or the welcome carries.
	struct LiveRules
	{
		SessionRules rules;
		bool         friendlyFire = false;
		bool         sharedRadio = true;
		float        groupVatsSpeed = 0.0f;  // 0 = off (TimeScaleBook::GroupSpeed)
		std::uint8_t maxPlayers = 4;         // for those who join from now on: nobody is sent away
		bool         saveSession = true;     // whether the server keeps the session on disk (Server::Options::saveSession)

		bool operator==(const LiveRules&) const = default;
	};

	// Host controls (protocol 42). Only the host's own game may send kHostCommand and kRequestHostInfo (the server
	// refuses and logs anyone else's); a dedicated server takes the same from its console.
	enum class HostAction : std::uint8_t
	{
		kKick = 1,         // playerId: dropped, told they were removed by the host; may join again
		kBan = 2,          // playerId: kicked, and refused at every later join (kept on the host's disk)
		kUnban = 3,        // ban: the ban's id (HostInfo::Ban::id), 0 = every ban
		kLock = 4,         // nobody new may join (those in the session stay)
		kUnlock = 5,
		kSetPassword = 6,  // password; "" = none
		kAdmit = 7,        // playerId: a joiner by address who waits (HostInfo::Waiting::id): let in
		kRefuse = 8,       // playerId: the same, turned away
		kSetRules = 9,     // rules: the ones that may change as the session runs (LiveRules); every game is told (SessionRulesChanged)
	};
	[[nodiscard]] constexpr bool IsHostAction(std::uint8_t a_value)
	{
		return a_value >= static_cast<std::uint8_t>(HostAction::kKick) && a_value <= static_cast<std::uint8_t>(HostAction::kSetRules);
	}

	struct HostCommand
	{
		HostAction    action = HostAction::kKick;
		std::uint32_t playerId = 0;
		std::uint64_t ban = 0;
		std::string   password;  // at most MAX_PASSWORD_LENGTH
		LiveRules     rules;     // with kSetRules alone (the others leave it out)

		bool operator==(const HostCommand&) const = default;
	};

	// kSetBuilders: the host's own game says who may build at its settlements (the server refuses and logs anyone else's). The
	// rule, and the friends chosen or no longer chosen, by player id. One it doesn't name stays as they were, so a friend who
	// is away keeps their right; the server keeps the list by identity, with the session.
	struct SetBuilders
	{
		struct Change
		{
			std::uint32_t playerId = 0;
			bool          chosen = false;

			bool operator==(const Change&) const = default;
		};
		static constexpr std::size_t MAX_CHANGES = 64;

		BuildRule           rule = BuildRule::kEveryone;
		std::vector<Change> changes;

		bool operator==(const SetBuilders&) const = default;
	};

	// kBuildRight: whether the player may build at the host's settlements now, and whether the host chose them (which counts
	// with BuildRule::kChosen alone). Told to that player as they join and at each change, and to the host's own game for its menu.
	struct BuildRight
	{
		std::uint32_t playerId = 0;
		bool          mayBuild = true;
		bool          chosen = false;

		bool operator==(const BuildRight&) const = default;
	};

	// kRequestHostInfo: the type alone.
	struct HostInfoRequest
	{};

	// What the last host command did, for the host's menu to say.
	enum class HostResult : std::uint8_t
	{
		kNone = 0,          // no command (asked for the state, or a change from the console)
		kDone = 1,
		kNoSuchPlayer = 2,  // nobody of that number is in the session
		kNotTheHost = 3,    // the host can't kick or ban themselves
		kNoSuchBan = 4,
		kNoIdentity = 5,    // banned by nothing: their game and transport name no account (kicked all the same)
		kNotSaved = 6,      // done, but the ban list could not be written (it holds until the server stops)
	};

	// kRemoved: why the host removed you.
	enum class RemovedReason : std::uint8_t
	{
		kKicked = 1,
		kBanned = 2,
	};
	struct Removed
	{
		RemovedReason reason = RemovedReason::kKicked;

		bool operator==(const Removed&) const = default;
	};

	// Bans kHostInfo carries (the list on disk may hold more; the menu pages through these).
	inline constexpr std::size_t MAX_BANS_SENT = 64;
	inline constexpr std::size_t MAX_ALIAS_LENGTH = 16;
	// Joiners by address kHostInfo says wait for the host, and the most the server lets wait at once.
	inline constexpr std::size_t MAX_WAITING_SENT = 8;

	// kHostInfo: the host controls' state, sent to the host's own game when it joins, after each change and when asked.
	struct HostInfo
	{
		struct Ban
		{
			std::uint64_t id = 0;        // what kUnban names
			std::string   alias;         // "~3fa2c1": stands for the account, as the log's lines about the ban name it
			std::string   name;          // as they were called when banned in this server run; "" after a restart (never saved)
			std::uint64_t bannedAt = 0;  // seconds since 1970 (UTC)

			bool operator==(const Ban&) const = default;
		};
		// A joiner by address the host has to decide on.
		struct Waiting
		{
			std::uint32_t id = 0;  // what kAdmit and kRefuse name; not a player id
			std::string   name;

			bool operator==(const Waiting&) const = default;
		};
		bool             locked = false;
		bool             password = false;  // a password is set (not which: the host's game has it)
		HostResult       result = HostResult::kNone;
		HostAction       action = HostAction::kKick;  // the command result answers (when it isn't kNone)
		std::uint32_t    bans = 0;  // how many there are (at most MAX_BANS_SENT of them in list)
		std::vector<Ban> list;
		std::vector<Waiting> waiting;  // at most MAX_WAITING_SENT, the oldest first

		bool operator==(const HostInfo&) const = default;
	};

	// The session's plugin table (protocol 36): the plugins that number every form ID on the wire, as Hello::plugins
	// lays a load order out (the full ones, LIGHT_PLUGINS, the light ones). It is the host's load order (a dedicated
	// server's first arrival's, or the saved session's) with each later joiner's other plugins added after the rest of
	// their kind, so an ID it gave stays what it was. Every game translates its own form IDs to it and back by plugin
	// name (common/FormIds.h). Sent before the welcome, and to everyone when a joiner's plugins make it grow.
	struct PluginTable
	{
		std::vector<std::string> plugins;

		bool operator==(const PluginTable&) const = default;
	};

	struct Welcome
	{
		std::uint32_t playerId = 0;
		std::uint64_t sessionId = 0;  // random per server run
		bool          friendlyFire = false;  // players can hurt each other
		bool          sharedStory = false;   // main story and faction quests are shared too, not just side quests
		SessionRules  rules;
		// The host's own game's player id (protocol 67, the welcome's last four bytes, after the rules): whose pieces the
		// shared workshop wires, and whose game takes its requests. 0: none in the session (a dedicated server), so no game
		// hands over.
		std::uint32_t hostId = 0;
		// How many times the session went back with a save of the host's (common/SessionBack.h), and which of those times was the
		// last to undo something a running game can't take back (0: none). A friend's game that stood through one tells its player.
		std::uint32_t wentBack = 0;
		std::uint32_t wentBackBeyond = 0;
	};

	// kSessionRules: the session's rules, changed while it runs (by the host's menu, or the dev channel's `rules set` on the
	// host, for the rig: a rule tried both ways without hosting again). The same bytes as the welcome's rules, then whether
	// players can hurt each other. Each game plays by them from here, as it would have from a welcome that carried them.
	struct SessionRulesChanged
	{
		SessionRules rules;
		bool         friendlyFire = false;
	};

	struct Reject
	{
		std::string reason;
	};

	struct PlayerJoined
	{
		std::uint32_t playerId = 0;
		std::string   name;
		std::uint32_t appearance = 0;
	};

	struct PlayerLeft
	{
		std::uint32_t playerId = 0;
	};

	// Another player's game loaded a save (kRequestWorldState): what it knew of the others' radiant runs went with the
	// world it threw away, so each game sends its runs going again (RadiantSync).
	struct PlayerReloaded
	{
		std::uint32_t playerId = 0;
	};

	// A player's name changed after their hello: a joiner who connected before naming a new character in the
	// opening (Vault 111) sends it once the name is there. kRename: playerId is ignored client -> server; kRenamed:
	// whose name it is, cleaned by the server as a hello's (common/Name.h).
	struct Rename
	{
		std::uint32_t playerId = 0;
		std::string   name;

		bool operator==(const Rename&) const = default;
	};

	// Actors are identified by reference form ID, in the session's numbering (common/FormIds.h). Only references
	// from plugin files (not runtime-created ones, whose IDs start with 0xFF and differ per game) are synced.
	struct ActorDeath
	{
		std::uint32_t refId = 0;
		std::uint32_t playerId = 0;  // who reported it (set by the server)
		bool          killed = false;  // that player killed it
		float         x = 0, y = 0, z = 0;  // where the corpse lies in the reporter's game (all zero: unknown)
		// Found already dead in the reporter's save, not seen dying (the host's game reports those: WorldSync's
		// CheckFoundDead). Nobody killed it there and it fell nowhere known, so killed is false and the place
		// all zero. Only such a report, from the host's game, counts over the NPC's runner (Server's handleDeath).
		bool          foundDead = false;
		// Whose blow killed it when it was not the reporter's own (killed is false): the player whose damage took the last
		// of its health in the game that runs it (kReportDamage: NpcHold::FriendsBlows), 0 for nobody. The server passes
		// it on only when that player was fighting the NPC (Server's friendsKill); the kill feed and the corpse's push
		// name them (KillerOf). Never with killed or foundDead.
		std::uint32_t killerId = 0;
		// (client -> server) It died in a raid of the reporter's own on a settlement (common/RaidBook.h), now or long ago. Counts
		// only for a settler on one of the raids their game told (OwnSettlements::raids).
		bool ofRaid = false;
		// In whose raids it died (the server fills it): only in those players' worlds is it dead. None: an ordinary death.
		std::vector<std::uint32_t> raiders;  // at most MAX_RAIDERS, ascending, each once

		bool operator==(const ActorDeath&) const = default;
	};

	inline constexpr std::size_t MAX_RAIDERS = 32;  // named for one death

	// The player whose kill a death was: its reporter's, or the one its reporter's game names; 0 for nobody's.
	[[nodiscard]] constexpr std::uint32_t KillerOf(const ActorDeath& a_death)
	{
		return a_death.killed ? a_death.playerId : a_death.killerId;
	}

	// A game that reports a death as the NPC starts to fall (WorldSync::ReportFalling) sends it once more when the fall
	// is over if the corpse came to rest elsewhere (thrown by a blast, off a ledge): the same death, not killed, with
	// where it lies now. The server takes that only from the death's own reporter, once, within this long of the death
	// (Server.cpp, handleDeath), and passes it on; games that heard the death from that player move their corpse.
	inline constexpr auto CORPSE_REST_WINDOW = std::chrono::seconds(30);

	// Health as a fraction of maximum: leveled actors can have different max health in each
	// player's world, so absolute values don't transfer. kReportDamage and kActorDamaged carry the damage dealt the same
	// way (a fraction of the maximum taken off).
	//
	// A hit on a copy of an NPC another game runs is a numbered request (docs/HEALTH-SYNC.md): kReportDamage carries the
	// sender's number for it (seq, counting up per sender; 0 is unnumbered), kActorDamaged the same with the sender's
	// id (playerId), and the game that runs the NPC answers each one (DamageAnswer). A health report (kReportHealth,
	// kActorHealth) carries neither.
	//
	// A health report carries the maximum its fraction is of, in points, as the game that runs the NPC reads it
	// (maximum; 0: not said, and one that is no number or under nothing is read as 0, the report kept). Nothing is set
	// from it: a copy's health is still the fraction of the copy's own maximum.
	// It is there so that a game can tell, and say in its log, when its copy's maximum is another (a console command or
	// a mod's script that changed the NPC's health in one game only): the same fraction is then a different amount of
	// health in each game, and a hit on the copy takes more or less off the NPC than it took off the copy
	// (CopyHealth::Maxima). A damage carries none.
	//
	// A damage says whose blow it was in the sender's game (since 0.29.0): their player's own, or an NPC their game runs
	// (their companion, a settler, a turret, an enemy of ours their game runs), and which (by: a plugin's reference or a
	// spawn id, IsActorRef; 0 for one the sender can't name on the wire, a robot companion only its game has, or one of a
	// plugin the receiver lacks: FormTranslate). Up to 0.28 every relayed blow was booked as the player's: an NPC our game
	// runs that a friend's ghoul killed was reported as that friend's kill (NpcHold::FriendsBlows), where the game names the
	// ghoul (no player's kill, no quest's akKiller == player). The game that runs the NPC names its copy of that NPC as the
	// killer of a blow that takes the last of its health (WorldSync's TakeDamage), and credits the sender's player with
	// the kill only for their own blow or their companion's, as the sender's own game credits its kills
	// (CopyHealth::Credited).
	enum class BlowBy : std::uint8_t
	{
		kPlayer = 0,     // the sender's player (by is 0)
		kCompanion = 1,  // an NPC that follows the sender's player: their kill, as their own game counts it
		kNpc = 2,        // any other NPC the sender's game runs: nobody's kill
	};
	inline constexpr BlowBy LAST_BLOW_BY = BlowBy::kNpc;

	struct ActorHealth
	{
		std::uint32_t refId = 0;
		float         health = 0.0f;  // 0..1
		std::uint32_t seq = 0;        // damage: the sender's number for this hit (0: none)
		std::uint32_t playerId = 0;   // kActorDamaged: whose hit it is (the server sets it; 0 otherwise)
		float         maximum = 0.0f;  // a health report: the sender's health maximum for the NPC, in points (0: not said)
		BlowBy        byKind = BlowBy::kPlayer;  // damage: whose blow it was (a health report carries none)
		std::uint32_t by = 0;                    // damage: the NPC whose blow it was (0: the player's, or one not named)
	};

	// A damage's striker as it can be: the player's names no NPC; an NPC's names one an actor reference may be (or none).
	[[nodiscard]] constexpr bool ValidBlowBy(BlowBy a_kind, std::uint32_t a_by)
	{
		if (std::to_underlying(a_kind) > std::to_underlying(LAST_BLOW_BY)) {
			return false;
		}
		return a_kind == BlowBy::kPlayer ? a_by == 0 : a_by == 0 || IsActorRef(a_by);
	}

	constexpr const char* Name(BlowBy a_kind)
	{
		switch (a_kind) {
		case BlowBy::kPlayer:
			return "player";
		case BlowBy::kCompanion:
			return "companion";
		case BlowBy::kNpc:
			return "NPC";
		}
		return "?";
	}

	// The answer to a numbered damage report (ActorHealth::seq): the game that runs the NPC took it off (kApplied),
	// or it was refused, by that game or by the server, and why. The player whose hit it was gives their copy the health
	// back on any refusal but kYouRunIt (their hit's claim took the NPC over: the copy's health is the truth now).
	// kReportDamageAnswer is the runner's (playerId: whose hit); kDamageAnswer the server's to the hitter (playerId: who
	// answered, 0 the server). health: the damage, as sent, so the server can send a refused one on to the runner it
	// has on record when the refuser's table was behind (Server.cpp, handleDamageAnswer).
	struct DamageAnswer
	{
		enum class Why : std::uint8_t
		{
			kApplied = 0,
			kDeadInSession,  // the server: the session has the NPC dead
			kNobodyRuns,     // the server: nobody runs it (the hit's claim was not granted)
			kYouRunIt,       // the server: the sender runs it (its hit's claim took it over): the drop is the truth
			kNotTheRunner,   // the runner: its game doesn't run the NPC (its table is behind; the server sends it on once)
			kDeadThere,      // the runner: the NPC is dead in its game, or in its ledger
			kNoActorThere,   // the runner: no such actor there
			kNoHealthThere,  // the runner: the NPC has no maximum health to take a share of
			kHeldTooLong,    // the runner: held (a loading screen, not loaded there) past its hold
			kOverBudget,     // the server: the sender's event budget was spent
			kHoldFull,       // the runner: it holds as many hits as it will already
		};
		static constexpr Why LAST_WHY = Why::kHoldFull;

		std::uint32_t refId = 0;
		std::uint32_t seq = 0;
		std::uint32_t playerId = 0;
		Why           why = Why::kApplied;
		float         health = 0.0f;  // the damage answered, as it was sent (0..1)
	};

	constexpr const char* Name(DamageAnswer::Why a_why)
	{
		switch (a_why) {
		case DamageAnswer::Why::kApplied:
			return "applied";
		case DamageAnswer::Why::kDeadInSession:
			return "the session has it dead";
		case DamageAnswer::Why::kNobodyRuns:
			return "nobody runs it";
		case DamageAnswer::Why::kYouRunIt:
			return "the sender runs it";
		case DamageAnswer::Why::kNotTheRunner:
			return "the game it went to doesn't run it";
		case DamageAnswer::Why::kDeadThere:
			return "it is dead in the runner's game";
		case DamageAnswer::Why::kNoActorThere:
			return "the runner's game has no such actor";
		case DamageAnswer::Why::kNoHealthThere:
			return "it has no health there";
		case DamageAnswer::Why::kHeldTooLong:
			return "the runner's game held it too long";
		case DamageAnswer::Why::kOverBudget:
			return "over our event budget";
		case DamageAnswer::Why::kHoldFull:
			return "the runner's game holds as many hits as it will";
		}
		return "?";
	}

	// Items added to (count > 0) or removed from (count < 0) a container or corpse.
	//
	// The container is a plugin's reference (IsShareableRef: every game has it under that ID), or a container a player built
	// in workshop mode (a built holder: builder not 0). A built piece's reference is one its builder's game made at runtime
	// (FF......), which no other game has, so the change names the piece as the workshop's copies are keyed (WorkshopSync's
	// copy book, WorkshopStore::Key): the builder (the player id, or the builder id of pieces kept apart, that the server
	// relays the piece's kWorkshopItem under) and the builder's own reference ID. The receiving game maps that key to its copy
	// of the piece, or, when the piece is its own, to the piece itself. On the wire the builder follows the container only
	// when the container is in the runtime range (WriteHolder), so a change at a plugin's reference is the bytes it always was.
	// A sender names its own piece with its own player id; the server keeps and relays the key the piece is kept under, and
	// tells each game a key of one of its own pieces as its own player id when the piece is of the world it plays now, as
	// BUILT_ELSEWHERE when it is of another of its characters' worlds (WorkshopStore::BuilderFor).
	struct ContainerChange
	{
		std::uint32_t container = 0;
		std::uint32_t item = 0;  // base object form ID
		std::int32_t  count = 0;
		std::uint32_t builder = 0;  // 0: the container is a plugin's reference; else whose game built it (see above)

		bool operator==(const ContainerChange&) const = default;
	};

	// The builder of a built holder that is of another world of the receiver's own (see ContainerChange): it names nothing
	// in the receiving game, which counts the change and puts it nowhere. No player has this id, and no builder id is it in
	// practice (it would be the 32768th character's of player 0xFFFF: WorkshopStore::BUILDER_BASE).
	inline constexpr std::uint32_t BUILT_ELSEWHERE = 0xFFFF'FFFF;

	// A reference a game made at runtime: what a built holder's container is (its builder's own ID for the piece).
	[[nodiscard]] constexpr bool IsBuiltHolderRef(std::uint32_t a_id)
	{
		return (a_id >> 24) == 0xFF && a_id != 0xFF000000;
	}

	// Whether the change names a container a player built (ContainerChange::builder).
	[[nodiscard]] constexpr bool IsBuiltHolder(const ContainerChange& a_change)
	{
		return a_change.builder != 0;
	}

	// A container change as the server relays it: numbered in session order, with who made it.
	struct IndexedContainerChange
	{
		std::uint32_t   index = 0;
		std::uint32_t   playerId = 0;
		ContainerChange change;

		bool operator==(const IndexedContainerChange&) const = default;
	};

	// Shared storage (SessionRules::sharedStorage): a home's or a settlement's container (LootScope::IsStorage in the
	// host's game) has one true copy, the host's game's. Its game tells the server what the container holds of what the
	// session shares (kReportStorage, which also claims it), the server keeps that and every move since (StorageBook.h),
	// and a friend who opens their copy is sent it to show (kStorageContents). Their takes and puts are ordinary
	// kReportContainer moves, checked against it first: one that can't be checked (the host away, the container not
	// listed by the host's world since its last load) or that takes what isn't there is refused (kStorageRefused), never
	// numbered, and their game undoes it.
	inline constexpr std::size_t   MAX_STORAGE_STACKS = 1024;          // stacks of one container's listing
	inline constexpr std::size_t   MAX_STORAGE_OWNERS_PER_PACKET = 1024;
	inline constexpr std::uint32_t STORAGE_NOT_NUMBERED = 0xFFFFFFFF;  // StorageRefusal::index of a move the server never numbered
	// A friend's moves at storage another game keeps that may be on their way at once: a Take All and a Store All of the
	// fullest container (MAX_STORAGE_STACKS stacks each), and more. Their game sends no more unanswered (it undoes the
	// rest), and the server takes a burst of this many before its per-second budget.
	inline constexpr std::size_t   MAX_STORAGE_MOVES_UNANSWERED = 2 * MAX_STORAGE_STACKS + 256;

	struct StorageStack
	{
		std::uint32_t item = 0;  // base form
		std::int32_t  count = 0;  // 1 to MAX_ITEM_COUNT

		bool operator==(const StorageStack&) const = default;
	};

	// kReportStorage (the host's game: its world's, as of its ledger's next change asOf) and kStorageContents (the server's,
	// as of the next number it gives: every change numbered from asOf on goes into the viewer's copy too). A weapon or armor is a
	// number for it (IsGearNumber): the host's game's own in its report (OwnGearItem), the session's in the contents.
	struct StorageListing
	{
		std::uint32_t             container = 0;
		std::uint32_t             asOf = 0;
		std::vector<StorageStack> stacks;  // at most MAX_STORAGE_STACKS, one per item
		std::uint8_t              flags = 0;

		static constexpr std::uint8_t kHostUsed = 1;  // the host's player has used this container (what it holds first is their share)
		static constexpr std::uint8_t KNOWN_FLAGS = kHostUsed;  // the rest must be 0

		bool operator==(const StorageListing&) const = default;
	};

	// kViewStorage: the sender's container menu opened (or closed) on its copy of a container another game keeps.
	struct StorageView
	{
		std::uint32_t container = 0;
		bool          open = true;

		bool operator==(const StorageView&) const = default;
	};

	// kReleaseStorage: the host's game no longer keeps a container it listed (a workbench of a settlement its player lost).
	// Its views close, and it is ordinary (for a workbench: each player's own) from the next change on.
	struct StorageRelease
	{
		std::uint32_t container = 0;

		bool operator==(const StorageRelease&) const = default;
	};

	struct StorageOwner
	{
		std::uint32_t container = 0;
		std::uint32_t ownerId = 0;  // the player whose game keeps it; 0: nobody any more (its keeper gave it back)
		std::uint32_t since = 0;    // the first change numbered while it was kept: a move there before it was ordinary loot (given back: the first numbered after)

		bool operator==(const StorageOwner&) const = default;
	};

	// kStorageOwners: the whole table after a welcome (before the world state), and each new entry as it is claimed or
	// given back (ownerId 0; a welcome's table holds none of those).
	struct StorageOwners
	{
		std::vector<StorageOwner> entries;  // at most MAX_STORAGE_OWNERS_PER_PACKET

		bool operator==(const StorageOwners&) const = default;
	};

	// Settling (after a load or a hello). A friend's player can move items out of their own inventory before anything
	// reaches it, but can't touch the true copy except through the server, so what a load or a lost connection leaves
	// wrong is put right in the true copy, never in their inventory: their world keeps what its save has.
	// - The server answers each hello and world request with a world state, then kStorageCaughtUp: `asked`, how many of
	//   the connection's requests (the hello first) that world state answers. Until the game's kStorageSettle for its
	//   latest request comes, the server answers its storage views closed and refuses its moves at storage another game
	//   keeps (a game whose catch-up is owed can't take what its load is about to undo).
	// - kStorageSettle, once the catch-up for its latest request has come: the game's own numbered moves at storage another
	//   game keeps that its world lacks (`lacking`, all it knows of: the loaded save's, and those its catch-ups judged
	//   since), and its moves the session never numbered (`late`: made before the request, unanswered after its catch-up:
	//   lost with the connection). The server undoes each lacking move in the true copy (a put becomes a take by nobody, no
	//   more than the book holds; a take a put by nobody), once, and does again one it undid that the world has after all
	//   (between `lacksFrom` and `next`, not in `lacking`: a later save loaded). A late move goes through as a move at the
	//   container the player viewed last, without a view.
	// kReportBenchLinks / kBenchLinks: the workbenches the keeper's supply lines link to `bench`, one of the settlement
	// workbenches its game keeps as shared storage, as its own workshop mode gathers them (Workshop::AddOtherContainers: every
	// settlement reachable by supply lines, not the bench itself). Only those of settlements the keeper owns. The host's game
	// sends one as it lists the workbench and whenever its supply lines change; the server keeps the latest per workbench
	// from its keeper alone and tells the others (a joiner, all of them after the owner table). None: no supply lines there.
	// A settlement's supply-line network: never more than the other settlements, some fifty in the base game and its DLC and
	// more with settlement mods. 64 up to 0.30, 256 from 0.31.0 (as many as MAX_HOST_SETTLEMENTS).
	inline constexpr std::size_t MAX_BENCH_LINKS = 256;

	struct BenchLinks
	{
		std::uint32_t              bench = 0;
		std::vector<std::uint32_t> links;  // at most MAX_BENCH_LINKS, each once, never the bench itself

		bool operator==(const BenchLinks&) const = default;
	};

	inline constexpr std::size_t MAX_STORAGE_LACKING = 4096;            // a settle's lacking moves (the game forgets the oldest past it)
	inline constexpr std::size_t MAX_STORAGE_REVERSALS_PER_PACKET = 4096;  // the session file's record of them

	struct StorageCaughtUp
	{
		std::uint32_t asked = 0;

		bool operator==(const StorageCaughtUp&) const = default;
	};

	struct StorageSettle
	{
		std::uint32_t                asked = 0;      // the kStorageCaughtUp it answers
		std::uint32_t                next = 0;       // the first numbered change our world lacks
		std::uint32_t                lacksFrom = 0;  // `lacking` holds every lacking move of ours from here on (older ones forgotten)
		std::vector<std::uint32_t>   lacking;        // at most MAX_STORAGE_LACKING, ascending
		std::vector<ContainerChange> late;           // at most MAX_STORAGE_MOVES_UNANSWERED
		// What the sender's world owes the one pile: of the stash it has in there by its own account (PileTotals), how much that
		// world could not give, by container and item. One not named owes nothing. At most MAX_STORAGE_LACKING.
		struct Debt
		{
			std::uint32_t container = 0;
			std::uint32_t item = 0;
			std::int32_t  count = 0;  // 1 to MAX_ITEM_COUNT

			bool operator==(const Debt&) const = default;
		};
		std::vector<Debt> debts;

		bool operator==(const StorageSettle&) const = default;
	};

	// A friend's numbered move (index) the true copy undid: what the undoing did to it (count: < 0 taken out, > 0 put back),
	// so doing it again does the opposite. The session file keeps them (kStorageReversals), so none is undone twice.
	struct StorageReversal
	{
		std::uint32_t index = 0;
		std::uint32_t playerId = 0;
		std::int32_t  count = 0;

		bool operator==(const StorageReversal&) const = default;
	};

	struct StorageReversals
	{
		std::vector<StorageReversal> entries;  // at most MAX_STORAGE_REVERSALS_PER_PACKET

		bool operator==(const StorageReversals&) const = default;
	};

	// kReportStorageShort: the host's game applied a friend's numbered take (index) and its container held `missing` fewer
	// than taken (its world was reloaded since the server last heard what it holds).
	struct StorageShort
	{
		std::uint32_t index = 0;
		std::int32_t  missing = 0;  // 1 to MAX_ITEM_COUNT

		bool operator==(const StorageShort&) const = default;
	};

	// kReportOthersTook: an NPC in the host's game, no player and no companion, took `count` of an item out of a container it
	// keeps, in its place among the host's own moves. The server gives it no number: it goes off nobody's and the host's shares, and
	// what was friends' is put back (StoragePile::Book::OthersTook). Told once, as a move is: one made while the link is down goes
	// after the next welcome, one sent never again. A move to another container (a script's, a supply line's) is never told.
	struct OthersTook
	{
		std::uint32_t container = 0;
		std::uint32_t item = 0;   // a weapon or armor: the host's game's own number for it (OwnGearItem), named before
		std::int32_t  count = 0;  // 1 to MAX_ITEM_COUNT

		bool operator==(const OthersTook&) const = default;
	};

	// The one pile of shared storage (common/StoragePile.h): everyone's own stash at a shared container goes into the true copy,
	// the server counts whose share of it is how much, and what is left of a share goes back to its owner's copy as they leave,
	// or the host turns shared storage off or stops the session.
	//
	// A stash goes in with kReportStash: the server numbers one change per item (kMerge). A share comes back in two: one takes it
	// out of the true copy (kBack), and once the host's game says that is done (kReportPileDone) the other hands its owner what
	// there was (kGive). All three are numbered as changes by nobody (player 0), and kPileMarks, sent just before them (live and
	// in a world state), says which they are and whose. A game that missed the mark so never takes one for its own move. A give's
	// change has count 0 (nothing moves in the true copy) and its mark the real count: without the mark it does nothing.
	//
	// kUnput is no change of the pile's, only marked with them: what a friend put into a container while it was ordinary loot, out of
	// the host's copy again as its game first keeps it (StorageBook::BeforeClaim). Theirs alone from there on, so it may go into the
	// pile with their stash, while whatever else the session put into their copy is still in the host's (StashWorld::Mirrored).
	enum class PileKind : std::uint8_t
	{
		kMerge = 1,
		kBack = 2,
		kGive = 3,
		kUnput = 4,
	};

	struct PileMark
	{
		std::uint32_t index = 0;
		PileKind      kind = PileKind::kMerge;
		std::uint32_t playerId = 0;  // whose stash or share, never 0
		std::int32_t  count = 0;     // how many, whatever the kind: 0 (a share that wasn't there any more) to MAX_ITEM_COUNT

		bool operator==(const PileMark&) const = default;
	};
	inline constexpr std::size_t MAX_PILE_MARKS = 4096;  // in one packet: a world state's chunk has no more changes

	struct PileMarks
	{
		std::vector<PileMark> entries;  // ascending by index

		bool operator==(const PileMarks&) const = default;
	};

	// kPileTotals, after each world state: what the pile's numbered changes did, in all of the session, to what the receiver's
	// world keeps: a friend's own stash (their merges less their gives, > 0: in the pile), or the host's containers (all merges less all
	// backs). A world keeps the same count of its own in its save; what differs once the world state is in, it does. So a round
	// that came to nothing can leave the session's log (IsEmpty), and a save from any time, copied or not, still comes right.
	struct PileTotals
	{
		struct Entry
		{
			std::uint32_t container = 0;
			std::uint32_t item = 0;
			std::int64_t  count = 0;  // never 0

			bool operator==(const Entry&) const = default;
		};
		bool               last = true;  // no more of them come
		std::uint32_t      next = 0;     // the session's changes up to here are in them: a world that isn't there (it loaded since it asked) has another answer coming
		std::vector<Entry> entries;      // at most MAX_PILE_TOTALS

		bool operator==(const PileTotals&) const = default;
	};
	inline constexpr std::size_t MAX_PILE_TOTALS = 4096;  // in one packet

	// kWorldOrigin: what tells whether two games' worlds were made from the same save, so their containers hold the same things and
	// a friend's must not go into the pile (src/game/StashWorld.h). key: the world's own (DropRecord::character); characters: the
	// game's IDs of every character it was played as, the first first.
	inline constexpr std::size_t MAX_ORIGIN_CHARACTERS = 16;
	struct WorldOrigin
	{
		std::uint64_t              key = 0;
		std::vector<std::uint32_t> characters;  // never 0, each once

		bool operator==(const WorldOrigin&) const = default;
	};

	// kReportStash: what the sender's own copy of a container held of what the session shares, taken out of it.
	struct StashReport
	{
		std::uint32_t             container = 0;
		std::vector<StorageStack> stacks;  // at most MAX_STORAGE_STACKS, one per item

		bool operator==(const StashReport&) const = default;
	};

	enum class StashReason : std::uint8_t
	{
		kClosed = 1,    // the container can't be used now
		kCantHold = 2,  // the host's game lacks the item, or the container is full of kinds
		kPileFull = 3,  // the pile may use no more of the session's log: the stash stays its player's own
		kNoAccess = 4,  // the container isn't theirs to use (kStorageAccess): none of it went in
	};

	struct StashRefusal
	{
		std::uint32_t             container = 0;
		StashReason               reason = StashReason::kClosed;
		std::vector<StorageStack> stacks;

		bool operator==(const StashRefusal&) const = default;
	};

	// kReportPileDone: the host's game has every numbered change before this one in its world, but for the takes that wait for
	// their container to load (its cell isn't in memory): whether it holds them isn't known yet.
	struct PileDone
	{
		std::uint32_t              before = 0;
		std::vector<std::uint32_t> waiting;  // ascending, each below before

		bool operator==(const PileDone&) const = default;
	};
	inline constexpr std::size_t MAX_PILE_WAITING = 1024;  // past it, before is the next one that waits

	struct Goodbye
	{
		bool all = true;  // every share was handed out; false: the time was up, and the rest waits for them in the session

		bool operator==(const Goodbye&) const = default;
	};

	// How many of something each of some players has or owes, by player id. Player 0: nobody's.
	struct PileShare
	{
		std::uint32_t playerId = 0;
		std::int64_t  count = 0;

		bool operator==(const PileShare&) const = default;
	};
	inline constexpr std::size_t  MAX_PILE_SHARES = 1024;                  // in one list of a file's entry
	inline constexpr std::int64_t MAX_PILE_COUNT = std::int64_t{ 1 } << 40;  // of one item

	// kPileBook, one per item of a container.
	struct PileEntry
	{
		struct Owes
		{
			std::uint32_t playerId = 0;
			std::uint32_t whose = 0;
			std::int64_t  count = 0;  // below 0: they gave back more than they turned out to have used (a shortfall came after)

			bool operator==(const Owes&) const = default;
		};
		std::uint32_t          container = 0;
		std::uint32_t          access = 0;  // who may use it: 0, everybody. The room for a list to come: nothing else is read.
		std::uint32_t          item = 0;    // 0: the container is known to the book and holds nothing
		std::vector<PileShare> shares;
		std::vector<Owes>      owes;
		bool                   storage = true;  // the book has its shares; false: only what follows (the container is no storage any more)
		// What the pile's changes did in all (PileTotals): to each friend's stash, and to the container.
		std::vector<PileShare> out;  // (a count may be below 0: handed more than their stash was)
		std::int64_t           in = 0;
		struct Debt
		{
			std::uint32_t          playerId = 0;
			std::int32_t           want = 0;  // what their world owes,
			std::vector<PileShare> paid;      // and whose shares paid it: their own, or nobody's

			bool operator==(const Debt&) const = default;
		};
		std::vector<Debt> debts;

		bool operator==(const PileEntry&) const = default;
	};

	// kPileRecords: what the book remembers of one numbered change.
	struct PileRecord
	{
		static constexpr std::uint8_t kPending = 1;   // a share out of the true copy and not handed over yet
		static constexpr std::uint8_t kUndone = 2;    // a move of the host's its own load undid
		static constexpr std::uint8_t KNOWN_FLAGS = kPending | kUndone;

		std::uint32_t          index = 0;
		std::uint8_t           flags = 0;
		std::uint32_t          shortPlayer = 0;  // told of a shortfall (StorageBook::Short): whose, and how many
		std::int32_t           shortCount = 0;   // 0: none
		std::vector<PileShare> from;             // a take: whose shares it used; a put: whose it became
		std::vector<PileShare> paid;             // an undone put: whose shares paid for it

		bool operator==(const PileRecord&) const = default;
	};
	inline constexpr std::size_t MAX_PILE_RECORDS = 1024;  // in one packet

	// Who may use a container of shared storage.
	enum class AccessRule : std::uint8_t
	{
		kEveryone = 0,
		kChosen = 1,     // its owner and the players they chose
		kOwnerOnly = 2,
	};
	inline constexpr std::uint8_t ACCESS_RULES = 3;

	// kSetStorageAccess: a container's owner (the host, for one of a plugin's) says who may use it; from anyone else the server refuses
	// it and logs it once. The rule, and the players chosen or no longer chosen, by player id. One it doesn't name stays as they were
	// while the rule is kChosen, so a friend who is away keeps their place: the server keeps the list by identity, with the session.
	struct SetStorageAccess
	{
		using Change = SetBuilders::Change;
		static constexpr std::size_t MAX_CHANGES = SetBuilders::MAX_CHANGES;

		std::uint32_t       container = 0;
		AccessRule          rule = AccessRule::kEveryone;
		std::vector<Change> changes;

		bool operator==(const SetStorageAccess&) const = default;
	};

	// kStorageAccess: whether the receiver may use a container now, and whether they are its owner. After a welcome for each container
	// that isn't everybody's, and at each change, also as it is everybody's again. The rule and who is chosen (by player id, ascending)
	// go to the owner alone: on the wire they follow only then.
	struct StorageAccessRight
	{
		std::uint32_t              container = 0;
		bool                       mayUse = true;
		bool                       owner = false;
		AccessRule                 rule = AccessRule::kEveryone;
		std::vector<std::uint32_t> chosen;

		bool operator==(const StorageAccessRight&) const = default;
	};
	inline constexpr std::size_t MAX_STORAGE_ACCESS_CHOSEN = 64;

	enum class StorageReason : std::uint8_t
	{
		kClosed = 1,      // the game that keeps it is away, or its world hasn't said what it holds since its last load
		kNotHeld = 2,     // a take of more than the container holds
		kCantHold = 3,    // a put of an item the game that keeps it doesn't have (a mod it lacks), or the container is full
		kShort = 4,       // a numbered take the keeper's container held less of than taken (index: that change)
		kNotViewing = 5,  // a move at a container the sender isn't viewing (an old copy's contents are their own)
		kNoAccess = 6,    // the container isn't theirs to use (kStorageAccess)
	};

	// kStorageRefused: the sender's move (container, item, count as reported) didn't go through, all of it, or for kShort
	// `count` of a numbered take (index). item 0: the sender's view of the container closed (kClosed, or kNoAccess). Container 0
	// with item 0: storage others keep is closed to the sender altogether, as their settle after a load could not be made
	// (past their share of the log, or a full one), until a later load's settle can.
	//
	// Without an index it answers the sender's own move, so a weapon or armor in it has the number their own game sent
	// (OwnGearItem). With one it is about a numbered change, and has the session's number, as that change has.
	//
	// A move of the sender's at a container a player built (a built holder: ContainerChange::builder) that the session
	// didn't number is answered the same way (kClosed: no such piece kept now; kCantHold: past a budget, a share or the
	// session's table), with the builder as the sender named it, so their game undoes it (LootSync::Loot::BuiltRefused).
	// On the wire the builder follows the container only when the container is in the runtime range, as in a
	// ContainerChange: a storage refusal is the bytes it always was.
	struct StorageRefusal
	{
		std::uint32_t container = 0;
		std::uint32_t item = 0;
		std::int32_t  count = 0;
		std::uint32_t index = STORAGE_NOT_NUMBERED;
		StorageReason reason = StorageReason::kClosed;
		std::uint32_t builder = 0;  // a built holder's (ContainerChange::builder); 0 for storage

		bool operator==(const StorageRefusal&) const = default;
	};

	// A pickup of an item lying in the world (kReportPickup, kRefPickedUp; a plant picked too). playerId is the picker: the
	// server sets it to the sender's id when it passes the pickup on, and ignores whatever a sender put there. With
	// `placed`, where the item lay as it was picked up in the picker's game: cell and worldspace as a PlayerState's (an
	// interior cell and worldspace 0, or cell 0 and the worldspace outside) and its position. A receiving game judges a
	// live pickup by how near the picker's stand-in is to the item (WorldSync::ApplyRemotePickup); a world state's list names
	// pickups with no picker and no place.
	struct RefPickedUp
	{
		std::uint32_t        refId = 0;
		std::uint32_t        playerId = 0;
		bool                 placed = false;
		std::uint32_t        cell = 0;
		std::uint32_t        worldspace = 0;
		std::array<float, 3> position{};

		bool operator==(const RefPickedUp&) const = default;
	};

	// Open and lock state of a door (or anything else that opens) or a lockable container.
	struct RefState
	{
		enum Value : std::uint8_t
		{
			kNo = 0,
			kYes = 1,
			kUnknown = 2,  // the reference has no such state; leave it alone
		};

		// What else is known of a lock, for a session that goes back with the host's save (common/SessionBack.h).
		enum Mark : std::uint8_t
		{
			kPlain = 0,
			kWasLocked = 1,  // in a report: our game had it locked just before; as the session keeps it: it was at the first word of it
			kWentBack = 2,   // the session went back to before anybody unlocked it: locked again, in friends' games alone
		};

		std::uint32_t refId = 0;
		std::uint8_t  open = kUnknown;
		std::uint8_t  locked = kUnknown;
		std::uint32_t playerId = 0;  // who reported it (set by the server); 0 in a world state
		std::uint8_t  mark = kPlain;

		// The same change, whoever reported it.
		[[nodiscard]] bool SameState(const RefState& a_other) const { return refId == a_other.refId && open == a_other.open && locked == a_other.locked; }
		bool operator==(const RefState&) const = default;
	};

	inline constexpr std::size_t MAX_EQUIPMENT = 32;
	// NPCs one player's game may run at once (a busy cell is a few dozen); one client cannot fill the owner table.
	inline constexpr std::size_t MAX_OWNED_PER_PLAYER = 4096;

	// Mods (OMOD forms) one item may carry: a weapon has a handful of attach points, a power armor piece a few more.
	inline constexpr std::size_t MAX_ITEM_MODS = 32;

	// One mod on the owner's copy of an item, as the engine keeps it there (BGSMod::ObjectIndexData): the mod, the
	// attach point it is in and its rank.
	struct ItemMod
	{
		std::uint32_t mod = 0;
		std::uint8_t  index = 0;
		std::uint8_t  rank = 0;

		bool operator==(const ItemMod&) const = default;
	};

	// The mods on the owner's copy of one item they wear or hold (its BGSObjectInstanceExtra), so the stand-in's copy is
	// built with the same barrel, receiver and sights. Without them the receiver's game rolls the item's object template
	// for its own level, and a stock 10mm shows up with a long barrel. templateIndex is the extra's own item index.
	struct ItemMods
	{
		std::uint32_t        item = 0;
		std::uint16_t        templateIndex = 0;
		std::vector<ItemMod> mods;

		bool operator==(const ItemMods&) const = default;
	};

	// How many of an item an NPC holds (0.25.0, NpcEquipment::counts): its throwables, the gear it spends.
	struct ItemCount
	{
		std::uint32_t item = 0;
		std::uint16_t count = 0;

		bool operator==(const ItemCount&) const = default;
	};

	// ---- items given between players (protocol 37) ---------------------------------------------------

	// A player gives an item by dropping it: it then lies in the session, in every game at the same spot, until one
	// player takes it, and the server grants each one to a single taker (common/DropStore.h): it moves once, never into two
	// inventories and never into none. A dropped stack is one reference: its count is the engine's 16-bit one.
	inline constexpr std::int32_t MAX_DROP_COUNT = 32767;
	// A name the player gave the item (a renamed gun), in bytes of UTF-8.
	inline constexpr std::size_t  MAX_ITEM_NAME_LENGTH = 128;
	// What a kDropRecord lists at most of each kind.
	inline constexpr std::size_t  MAX_DROP_RECORD = 4096;
	// Drops in one kDropList packet.
	inline constexpr std::size_t  MAX_DROPS_PER_PACKET = 64;

	// What tells one weapon or armor from another of its base, as the shared pile keeps it (common/GearTable.h gives each a number).
	inline constexpr std::uint16_t NO_GEAR_TEMPLATE = 0xFFFF;
	struct GearEntry
	{
		std::uint32_t        base = 0;
		std::vector<ItemMod> mods;
		std::uint16_t        templateIndex = NO_GEAR_TEMPLATE;
		std::string          name;          // the player's name for it; empty: the game's own
		std::int16_t         percent = -1;  // its condition; -1: none

		bool operator==(const GearEntry&) const = default;
	};

	// Something every game could make: a form a game made at runtime, base or mod, means nothing in another.
	[[nodiscard]] inline bool IsGearEntry(const GearEntry& a_entry)
	{
		const auto shared = [](std::uint32_t a_form) { return a_form != 0 && (a_form >> 24) != 0xFF; };
		return shared(a_entry.base) && a_entry.mods.size() <= MAX_ITEM_MODS && std::ranges::all_of(a_entry.mods, shared, &ItemMod::mod) &&
		       a_entry.name.size() <= MAX_ITEM_NAME_LENGTH && a_entry.percent >= -1 && a_entry.percent <= 100;
	}

	// No gear at all: the number it is sent for stands for nothing (GearNames).
	[[nodiscard]] inline bool IsBlankGear(const GearEntry& a_entry) { return a_entry == GearEntry{}; }

	// The session's numbers for gear: the first, how many there can be, and whether an ID is one.
	inline constexpr std::uint32_t FIRST_GEAR_NUMBER = 0xFF000001;
	inline constexpr std::size_t   MAX_GEAR_NUMBERS = 8192;
	[[nodiscard]] constexpr bool IsGearNumber(std::uint32_t a_id)
	{
		return a_id >= FIRST_GEAR_NUMBER && a_id - FIRST_GEAR_NUMBER < MAX_GEAR_NUMBERS;
	}

	// A game's own number (GearNames: 1, 2, 3 and so on) where a message has an item, and back (0: that item is no gear). It looks
	// like one of the session's: what a game sends has its own, what the server sends has the session's.
	[[nodiscard]] constexpr std::uint32_t OwnGearItem(std::uint32_t a_own) { return FIRST_GEAR_NUMBER + a_own - 1; }
	[[nodiscard]] constexpr std::uint32_t OwnGearNumber(std::uint32_t a_item) { return IsGearNumber(a_item) ? a_item - FIRST_GEAR_NUMBER + 1 : 0; }

	// Entries in one kNameGear or kGearTable packet. An entry is at most 330 bytes: base 4, template 2, the mods' count 1 and
	// 32 mods of 6, condition 2, the name's length 1 and its 128. So the largest kNameGear is 64 * 330 + 8 (type 3, first 4,
	// count 1) = 21,128 bytes, and the largest kGearTable, with 4 more for each number, 64 * 334 + 4 = 21,380. The least a
	// link takes in one packet is Steam's 512 KB (src/steam/SteamTransport.cpp; ENet's is set to 1 MB): 24 times that.
	inline constexpr std::size_t MAX_GEAR_PER_PACKET = 64;

	// kNameGear: the sender's own numbers from first on, one for each entry in turn. Its own, so it can use one at once; the
	// server knows which of the session's each is (GearTable::Names). They last through a load, and start at 1 again with every
	// hello. At least one entry, none past MAX_GEAR_NUMBERS.
	struct GearNames
	{
		std::uint32_t          first = 1;
		std::vector<GearEntry> entries;  // a blank one (IsBlankGear) keeps its number, which stands for nothing

		bool operator==(const GearNames&) const = default;
	};

	// kGearTable: the session's numbers, and what each stands for. At least one entry.
	struct GearNumbers
	{
		struct Numbered
		{
			std::uint32_t number = 0;  // IsGearNumber
			GearEntry     entry;       // never blank

			bool operator==(const Numbered&) const = default;
		};
		std::vector<Numbered> entries;  // ascending by number, each once

		bool operator==(const GearNumbers&) const = default;
	};

	// One dropped item. In a report (kReportDrop) dropId, ownerId and takerId are 0; the server sets the first two. The
	// item is carried as the dropper's game had it: its mods (OMODs: barrel, receiver, a legendary effect) with the
	// template combination they were built from, a power armor piece's condition and a name the player gave it, so the
	// taker's copy is that item, not a fresh roll of its base. takerId is only ever set in the server's own book and its
	// session file: an item someone took no longer lies anywhere.
	struct DroppedItem
	{
		std::uint32_t        dropId = 0;
		std::uint32_t        ownerId = 0;
		std::uint64_t        nonce = 0;          // the dropper's game's own number for it (DropRecord::made)
		std::uint32_t        base = 0;           // a base form every game has (a weapon, armor, ammo, aid, junk)
		std::int32_t         count = 0;          // 1 .. MAX_DROP_COUNT
		std::uint16_t        templateIndex = 0;  // the instance's template combination (0xFFFF: none named)
		std::vector<ItemMod> mods;               // none: a plain item with no instance data of its own
		float                health = -1.0f;     // 0..1 for an item with a condition (a power armor piece); -1: none
		std::string          name;               // a name the player gave it; empty: the game's own
		std::uint32_t        cell = 0;           // interior cell form ID, or 0 when outside
		std::uint32_t        worldspace = 0;     // worldspace form ID, or 0 when inside
		float                x = 0, y = 0, z = 0;
		std::uint32_t        takerId = 0;
		// The container it was put in (a gift: src/game/GiftBook.h); 0: it lies loose in the world. A plugin's reference every
		// game has, or a container a player built (a built holder: its builder's own reference ID, in the runtime range, with
		// holderBuilder). A gift's place is its container's. The server takes a gift's report only under the host's
		// bContainerGifts (SessionRules::containerGifts).
		std::uint32_t        holder = 0;
		// A built holder's builder, as a ContainerChange's builder names it (the piece's key: the builder and the builder's
		// own reference ID for it); 0 for a plugin's reference. The sender names its own piece with its own player id; the
		// server keeps the key the piece is kept under and tells each game the key as it is to them
		// (WorkshopStore::BuilderFor). On the wire it follows the holder only when the holder is in the runtime range
		// (WriteDrop), so a gift in a plugin's container is the bytes it always was. 0.30.0.
		std::uint32_t        holderBuilder = 0;
		// The character whose world it left and the one whose world took it in (DropRecord::character), set only in the
		// server's own book and its session file, like takerId (never sent): a record of another character's world neither
		// takes it back nor lays it down again. 0: not known (an older build's record or file), which any character matches.
		std::uint64_t        ownerCharacter = 0;
		std::uint64_t        takerCharacter = 0;
		// The player it was given to directly (Trade); 0: a drop or a gift, anyone's to take. Set only in the server's own
		// book and its session file: on the wire the receiver is Trade's.
		std::uint32_t        receiverId = 0;

		bool operator==(const DroppedItem&) const = default;
	};

	// kReportTrade / kTrade: an item one player gives another directly (common/DropStore.h, a drop with a receiver). The item
	// lies nowhere, so it has no holder; its place is where its giver stood. In a report the item's ids are 0, as in a
	// drop's. The server answers the giver with the offer (drop ID 0: refused, the item stays theirs); once their game says
	// the item left their inventory (kClaimDrop kPlaced), it is the receiver's to take: told to them and the giver alone,
	// again with every list of what lies there, and taken with kTake as a drop is, by the receiver's game at once, or by the
	// giver's to have it back. kDropGone goes to those two.
	struct Trade
	{
		std::uint32_t receiverId = 0;
		DroppedItem   item;

		bool operator==(const Trade&) const = default;
	};

	// ---- weapons on weapon racks (protocol 83; their racks, 84) --------------------------------------------------------

	// A weapon one of the sender's own weapon racks shows (Contraptions Workshop's rack: its script drops the weapon put in
	// it and holds it still at a node of the rack), as their game has it: the weapon (base, mods, template and name, a count
	// of 1, in a DroppedItem's fields; its ids, nonce, holder and taker unused) where it is and how it is turned (radians).
	// key: the weapon's reference in their game, made at runtime there: a name for the entry alone, never looked up.
	// rackBase and rackX, rackY, rackZ (protocol 84): the rack that holds it in their game, its base and its place (in the
	// weapon's space), so another game shows the weapon only where a rack of that base stands at that spot.
	struct RackWeapon
	{
		std::uint32_t key = 0;
		DroppedItem   item;
		float         angleX = 0, angleY = 0, angleZ = 0;
		std::uint32_t rackBase = 0;
		float         rackX = 0, rackY = 0, rackZ = 0;

		bool operator==(const RackWeapon&) const = default;
	};

	// kReportRackWeapons / kRackWeapons: every weapon the sender's racks show now that its game has loaded (none: they show
	// nothing, or nothing loaded), at most MAX_RACK_WEAPONS. Each list replaces the last one from that player.
	struct RackWeapons
	{
		std::uint32_t           playerId = 0;  // stamped by the server
		std::vector<RackWeapon> entries;

		bool operator==(const RackWeapons&) const = default;
	};

	inline constexpr std::size_t MAX_RACK_WEAPONS = 64;

	// What one of the sender's own armor racks (an actor their game built in workshop mode) wears now: its armor, as Equipment
	// lists a player's. None: the rack is bare. It replaces what was said of that rack before.
	struct RackGear
	{
		std::uint32_t              refId = 0;
		std::vector<std::uint32_t> items;
		std::vector<ItemMods>      mods;

		bool operator==(const RackGear&) const = default;
	};

	// kReportRackGear / kRackGear: the racks whose armor changed, or all of them (someone joined), MAX_RACK_GEAR at most a
	// packet. Passed on as the sender's, and not kept. Shown on the friends' copies of those racks (src/game/RackGearShare.h).
	struct RackGears
	{
		std::uint32_t         playerId = 0;  // stamped by the server
		std::vector<RackGear> entries;

		bool operator==(const RackGears&) const = default;
	};

	inline constexpr std::size_t MAX_RACK_GEAR = 8;

	// A gift's offer as the server's session file keeps it (its takerId there; never sent): its giver's game may have taken
	// the item out of its world before the link went, so the offer waits for their next record (DropStore::DropOffers).
	inline constexpr std::uint32_t DROP_OFFERED = 0xFFFFFFFF;

	// kClaimDrop. kTake: the sender's player pressed Take on its copy; the server grants it to the first who asks (kDropGone
	// naming them). kGiveBack: a grant the sender's game could not finish (its copy was gone, a load came first): it lies
	// there again for anyone.
	//
	// A new drop is offered to its dropper's game alone (kDropPlaced), and goes to the others only once that game has
	// swapped the item it dropped for a copy: kPlaced says it has. kKept: their player picked the item up again before the
	// offer came, so it never lay anywhere. An offer that is neither goes when its dropper leaves. So nobody can take an
	// item that is still in its dropper's world.
	enum class DropClaim : std::uint8_t
	{
		kTake = 0,
		kGiveBack = 1,
		kPlaced = 2,
		kKept = 3,
	};

	struct ClaimDrop
	{
		std::uint32_t dropId = 0;
		DropClaim     op = DropClaim::kTake;

		bool operator==(const ClaimDrop&) const = default;
	};

	// kDropGone: the item no longer lies anywhere. takerId: the player it was granted to (their game takes it now; every
	// other game removes its copy), or 0: it went back to its owner (their save from before they dropped it has it again).
	struct DropGone
	{
		std::uint32_t dropId = 0;
		std::uint32_t takerId = 0;

		bool operator==(const DropGone&) const = default;
	};

	// kDropRecord: what the sender's world holds of the session's transfers, as its save had it (the F4SE co-save) and its
	// play since: the drops it made (by nonce) and the ones it took (by drop ID), in sessionId (0: its save has no record of
	// this session, so is from before any of it). The server makes the session agree: a drop of theirs not listed is back in
	// their inventory (a save from before they dropped it), so it is withdrawn; one they took and don't list isn't in their
	// inventory (a save from before they took it), so it lies there again. Answered with kDropList.
	//
	// character: which character's world it is (CharacterBinding::World: a key of its own, kept in its saves, not the
	// engine's character ID, which can't tell two characters apart). Only that character's saves are its takes and drops:
	// a new character's world, or another character's save, holds none of them, so it neither lays down again what an
	// older character took nor takes back what one gave. 0: not known, which matches any character (a world always
	// sends its own key; 0 is left for drops a session file from before SessionFile::CHARACTERS holds).
	struct DropRecord
	{
		std::uint64_t              sessionId = 0;
		std::vector<std::uint64_t> made;
		std::vector<std::uint32_t> taken;
		std::uint64_t              character = 0;

		bool operator==(const DropRecord&) const = default;
	};

	// kDropList: the items lying in the session, in packets; the last has last set. A game removes its copies of any not
	// listed by then.
	struct DropList
	{
		bool                     last = true;
		std::vector<DroppedItem> drops;

		bool operator==(const DropList&) const = default;
	};

	// Base forms of a player's equipped armor and weapons, and the mods on those that carry any (an item without an
	// entry has none on record: the stand-in's copy is given the item's default combination). playerId is ignored
	// client -> server.
	struct Equipment
	{
		std::uint32_t              playerId = 0;
		std::vector<std::uint32_t> items;
		std::vector<ItemMods>      mods;

		bool operator==(const Equipment&) const = default;
	};

	// A player's face and body shape, as the game stores it on their character's base NPC: head
	// parts (hair, eyes, beard, scars, ...), the complexion, sculpting sliders (by region and by
	// morph), bone sculpting, make-up and skin tints, and the body shape triangle. The others build
	// their stand-in's look from it.
	// Head parts: a vanilla face has about a dozen, and hair, scar and face-extra mods add more. 24 up to 0.30, 64 from 0.31.0.
	inline constexpr std::size_t MAX_FACE_HEAD_PARTS = 64;
	inline constexpr std::size_t MAX_FACE_SLIDERS = 256;
	inline constexpr std::size_t MAX_FACE_MORPHS = 256;
	inline constexpr std::size_t MAX_FACE_BONES = 256;
	// A face's tint layers (makeup, skin details). A makeup mod (LooksMenu Customization Compendium) gives a race hundreds
	// of templates, and a face edited with it holds a layer for many of them. Up to 0.30 the count was one byte and the
	// limit 96, which cut such a face's makeup off. From 0.31.0 the count is two bytes and the limit
	// 512 (twelve bytes a layer, 6 KB at most). A game from before it never joins one that sends them.
	inline constexpr std::size_t MAX_FACE_TINTS = 512;
	// LooksMenu's body sliders (F4EE body morphs), for players who have it: a morph's name as BodySlide
	// built it into the body's meshes, and its strength. Only that many, with names that long, travel; a
	// value is brought into the range below (LooksMenu's own sliders stay well inside it), so a modified
	// game cannot stretch a friend's stand-in out of shape in every game. CBBE alone has some 120 sliders and outfit mods add
	// their own, so up to 0.30's 128 (a one-byte count) a heavily edited body lost the last ones by name. From 0.31.0
	// the count is two bytes and the limit 512 (about 35 KB at most).
	inline constexpr std::size_t MAX_BODY_MORPHS = 512;
	inline constexpr std::size_t MAX_BODY_MORPH_NAME = 64;
	inline constexpr float       MAX_BODY_MORPH_VALUE = 2.0f;
	// LooksMenu's overlays (tattoos, face and body paint: F4EE overlays), for players who have it: a template's ID as an
	// overlay mod's json names it, laid over the skin at a priority with a tint and a placement. Only that many, with IDs
	// that long, travel; the placement is brought into the range below (LooksMenu's own sliders stay well inside it). 64 with
	// a one-byte count up to 0.30, 256 with a two-byte count from 0.31.0 (about 45 KB at most).
	inline constexpr std::size_t MAX_OVERLAYS = 256;
	inline constexpr std::size_t MAX_OVERLAY_TEMPLATE = 128;
	inline constexpr float       MAX_OVERLAY_UV = 10.0f;

	// A workshop object (a wall, a turret, a crop...) placed, moved or scrapped by a player. refId is
	// the object's reference ID in the sender's game (runtime IDs differ per game, so receivers map
	// (playerId, refId) to their own copy). workshop is the settlement's workbench reference.
	namespace WorkshopOp
	{
		inline constexpr std::uint8_t kPlaced = 0;  // placed, or moved (same message, new transform)
		inline constexpr std::uint8_t kScrapped = 1;
		// Only in kOwnWorkshopItems and the server's session file: a piece kept as the receiver's own building that their world
		// said it lacked (WorkshopStore's lost pieces). Taken out for everyone, but its game looks for it still: one it finds
		// standing (a later save loaded) it reports placed again, and it comes back for everyone.
		inline constexpr std::uint8_t kLost = 2;
	}

	// An explosion the sender's player (or an NPC its game runs) set off: a grenade, a Molotov, a missile, a shell, an
	// explosive bullet, a mine they shot. The others set off the same explosion at the same spot, once: a stand-in's shot
	// that would go off flies with no blast of its own, and it throws no grenade (docs/DESIGN.md, "Who sets off an
	// explosion"). Sent reliably: the game that runs an NPC it reaches deals its blow there, so a lost report is a blow
	// dealt nowhere.
	//
	// The server passes one on from near where its reporter or another player is (REPORTED_EXPLOSION_RANGE: the sender
	// reports one wherever any player could be hit by it, as only a player's own game deals their blows), within the
	// reporter's budget (a burst, then a few a second). Each game judges its own reports by stricter numbers before it sends them
	// (RemoteEdits::ReportGate): one it sends is sure to reach the others.
	inline constexpr float  REPORTED_EXPLOSION_RANGE = 8000.0f;
	inline constexpr double REPORTED_EXPLOSION_BURST = 16.0;
	inline constexpr double REPORTED_EXPLOSIONS_PER_SECOND = 4.0;
	struct Explosion
	{
		std::uint32_t playerId = 0;  // who reported it (set by the server)
		std::uint32_t base = 0;      // the BGSExplosion form
		float         x = 0.0f, y = 0.0f, z = 0.0f;
		std::uint32_t cell = 0;        // interior cell, or 0 outside
		std::uint32_t worldspace = 0;
		// The NPC the reporter's game runs that set it off (a plugin's reference or a spawn id, IsActorRef), 0 for the
		// reporter's player or no actor. A game with no copy of that NPC (a DLC's it lacks: FormTranslate drops the
		// message; a spawn it couldn't place) never sees the fight, and sets off nothing.
		std::uint32_t source = 0;

		bool operator==(const Explosion&) const = default;
	};

	// What a press on someone's built piece asks of its builder's game (Activation::want). Press it, or set it open or
	// closed (a switch, a generator, a built door, src/game/BuiltUse.h). Open is a switch's "off".
	enum class BuiltWant : std::uint8_t
	{
		kPress = 0,
		kOpen = 1,
		kClosed = 2,
		kPart = 3,  // press the part of the piece whose base is Activation::part (0.34.0)
	};

	// Which end of a lift's shaft (Activation::floor).
	enum class LiftFloor : std::uint8_t
	{
		kNone = 0,
		kBottom = 1,
		kTop = 2,
	};

	// A button, switch or lever the sender pressed: the others press the same one, so what it drives
	// (a door, an elevator, a light) happens in their games too. Only activators travel; doors,
	// containers and pickups have their own messages.
	//
	// A piece someone built is a reference their game made at runtime, and every other game holds a copy of its own
	// (WorkshopSync). A press on a copy names the piece as its builder's game knows it. refId is that game's reference,
	// builder whose it is (the session's key, as for a built container), and want what the press asks for. The server
	// sends it to the builder's game alone, which presses its own piece (src/game/BuiltUse.h). The two fields are written
	// only for a runtime reference. A game from before them refuses that (a runtime reference was never shareable), so it
	// presses nothing.
	struct Activation
	{
		std::uint32_t playerId = 0;  // who pressed it (set by the server)
		std::uint32_t refId = 0;
		std::uint32_t builder = 0;   // a built piece's builder (the session's key going up, the builder's own id coming down)
		BuiltWant     want = BuiltWant::kPress;
		// BuiltWant::kPart only (0 otherwise, and not on the wire): the base form of the reference pressed, one the piece's
		// script placed and linked to it (an elevator's button). That reference has no name in the session, as each game's
		// script places its own. refId is the piece it is linked to.
		std::uint32_t part = 0;
		// A plugin's reference only: the floor the press sends its lift to in the presser's own game (src/game/LiftRules.h), so
		// a friend's lift goes to that floor too, never the other way. kNone: no lift we know, press it and see.
		LiftFloor floor = LiftFloor::kNone;

		bool operator==(const Activation&) const = default;
	};

	// One of the sender's own switches or built doors (a reference their game made at runtime) and whether it stands open
	// (a switch's "off": the game's power grid breaks at an open switch).
	struct BuiltState
	{
		std::uint32_t refId = 0;
		bool          open = false;

		bool operator==(const BuiltState&) const = default;
	};

	// kReportBuiltStates / kBuiltStates: what changed, or all of them (a snapshot), MAX_BUILT_STATE_ENTRIES at most a
	// packet. Not kept by the server. The builder's game sends them all again when someone joins, after a load, and now
	// and then.
	struct BuiltStates
	{
		std::uint32_t           playerId = 0;  // stamped by the server
		std::vector<BuiltState> entries;

		bool operator==(const BuiltStates&) const = default;
	};

	inline constexpr std::size_t MAX_BUILT_STATE_ENTRIES = 255;

	// The animation event one of the sender's own built machines was last given by a script (ObjectReference.PlayAnimation or
	// PlayAnimationAndWait: a builder's "Manufacture", an elevator's floor). fresh: it was given just now, and a copy plays it
	// even if it was given the same before. Otherwise a reminder, for a copy that never had it.
	struct BuiltAnim
	{
		std::uint32_t refId = 0;
		bool          fresh = false;
		std::string   event;  // 1 to MAX_BUILT_ANIM_NAME characters (IsBuiltAnimName)

		bool operator==(const BuiltAnim&) const = default;
	};

	// kReportBuiltAnims / kBuiltAnims: MAX_BUILT_ANIM_ENTRIES at most a packet. Not kept by the server. The builder's game
	// sends them all again when someone joins, and now and then.
	struct BuiltAnims
	{
		std::uint32_t          playerId = 0;  // stamped by the server
		std::vector<BuiltAnim> entries;

		bool operator==(const BuiltAnims&) const = default;
	};

	inline constexpr std::size_t MAX_BUILT_ANIM_ENTRIES = 64;
	inline constexpr std::size_t MAX_BUILT_ANIM_NAME = 48;

	// What a script (no player) moved in a container the sender built, summed since the last one (count < 0: out of it).
	struct MachineMove
	{
		std::uint32_t refId = 0;  // the sender's own reference for the piece
		std::uint32_t item = 0;
		std::int32_t  count = 0;  // as a ContainerChange's

		bool operator==(const MachineMove&) const = default;
	};

	// kReportMachineMoves: 1 to MAX_MACHINE_MOVES. Never numbered and never answered: a machine runs for hours, and what it
	// moved can't be undone. The server moves on what the session has in the piece (BuiltStock) and says so (BuiltContents).
	struct MachineMoves
	{
		std::vector<MachineMove> moves;

		bool operator==(const MachineMoves&) const = default;
	};

	inline constexpr std::size_t MAX_MACHINE_MOVES = 64;

	// kBuiltContents: how many of each item the session has in a container a player built, for a piece machines moved things
	// in (kReportMachineMoves). A count, not a change: whatever a game missed, it is right after one. As of the container
	// changes numbered before asOf: a game that lacks some of those takes it once it has them. whole: the piece holds nothing
	// the entries don't name (one packet for each such piece after a world state; more than a packet's follow in others, not
	// whole). Otherwise only the items named (none left: 0) are told.
	struct BuiltContents
	{
		std::uint32_t             builder = 0;  // as ContainerChange::builder
		std::uint32_t             refId = 0;
		std::uint32_t             asOf = 0;
		bool                      whole = false;
		// How many kReportContainer messages the server had read from the receiver since their hello. Those are in the count, or
		// were refused; the piece's builder adds their later ones to it (LootSync's TakeContents). 0 in a session file.
		std::uint32_t             heard = 0;
		std::vector<StorageStack> items;  // at most MAX_BUILT_CONTENTS; count 0 to MAX_ITEM_COUNT

		bool operator==(const BuiltContents&) const = default;
	};

	inline constexpr std::size_t MAX_BUILT_CONTENTS = 64;

	// An animation event a built machine may pass on: printable ASCII, no longer than MAX_BUILT_ANIM_NAME.
	[[nodiscard]] constexpr bool IsBuiltAnimName(std::string_view a_name)
	{
		if (a_name.empty() || a_name.size() > MAX_BUILT_ANIM_NAME) {
			return false;
		}
		for (const char c : a_name) {
			if (c < 0x20 || c > 0x7E) {
				return false;
			}
		}
		return true;
	}

	// A world trap from a plugin (a placed mine, a tripwire, a tension trigger, a grenade bouquet or another of the game's
	// TrapBase traps, a bear trap) that is spent in the sender's game: it went off, a player disarmed it, or a player took it
	// (a mine picked up, a sprung bear trap carried off). Kept by the server, first come first kept (a take still follows a
	// disarm), and sent to everyone: live as it happens (each game whose copy is armed sets it off), and in the list a joiner
	// or a loaded save gets (spent quietly). A pressure plate sets itself again: that it went off (kSprung) is passed on as
	// it happens and never kept, and only its disarming spends it. src/game/TrapRules.h has the rules.
	struct TrapState
	{
		enum State : std::uint8_t
		{
			kFired = 1,     // it went off (stepped on, shot, set off by its trigger)
			kDisarmed = 2,  // a player disarmed it
			kTaken = 3,     // a player took it away: it is gone from the world
			kSprung = 4,    // a pressure plate went off, and is set again: news alone, kept by no one
		};

		std::uint32_t playerId = 0;  // who reported it (set by the server)
		std::uint32_t refId = 0;
		std::uint8_t  state = kFired;
		std::uint32_t cell = 0;        // where it is: interior cell, or 0 outside
		std::uint32_t worldspace = 0;  // ... or its worldspace
		float         x = 0.0f, y = 0.0f, z = 0.0f;

		bool operator==(const TrapState&) const = default;
	};

	// kTraps: live (one just spent in a friend's game) or caught up (part of the session's list, MAX_TRAPS_PER_PACKET at most).
	struct TrapStates
	{
		bool                   live = false;
		std::vector<TrapState> traps;

		bool operator==(const TrapStates&) const = default;
	};

	inline constexpr std::size_t MAX_TRAPS_PER_PACKET = 1000;

	// Whether a trap's new state replaces the one the session has: none yet, or a take after a spring or a disarm (the trap is
	// gone from the world now: a sprung bear trap carried off, a disarmed mine picked up). Never the other way: a trap taken
	// stays taken. A take is believed only from a player standing at the trap (the server's TRAP_REACH), so a report can't
	// take away every spent trap around its sender. A plate going off (kSprung) is no state to keep.
	[[nodiscard]] constexpr bool TrapSupersedes(std::uint8_t a_new, std::optional<std::uint8_t> a_old)
	{
		return a_new != TrapState::kSprung && (!a_old || (a_new == TrapState::kTaken && *a_old != TrapState::kTaken));
	}

	// A power wire's shape. The game makes a wire (a BGSBendableSpline reference) between two things the
	// player wired: its reference stands halfway between its ends, each end halfExtents away (one plus, one
	// minus), and it sags by slack. The game draws it from these alone, so a friend's game draws the same
	// wire whatever its ends are there.
	struct WireShape
	{
		float halfExtents[3] = { 0.0f, 0.0f, 0.0f };
		float slack = 0.0f;
		float thickness = 1.5f;

		bool operator==(const WireShape&) const = default;
	};

	// How far a wire's ends may be from its middle, and how much it may sag and how thick it may be: a
	// friend's message can say anything (the game's own wires reach a few thousand units at most).
	inline constexpr float MAX_WIRE_HALF_LENGTH = 4096.0f;
	inline constexpr float MAX_WIRE_SLACK = 2.0f;
	inline constexpr float MAX_WIRE_THICKNESS = 16.0f;

	[[nodiscard]] inline bool Sane(const WireShape& a_wire)
	{
		for (const float v : a_wire.halfExtents) {
			if (!std::isfinite(v) || v < -MAX_WIRE_HALF_LENGTH || v > MAX_WIRE_HALF_LENGTH) {
				return false;
			}
		}
		return std::isfinite(a_wire.slack) && a_wire.slack >= 0.0f && a_wire.slack <= MAX_WIRE_SLACK && std::isfinite(a_wire.thickness) && a_wire.thickness > 0.0f &&
		       a_wire.thickness <= MAX_WIRE_THICKNESS;
	}

	// Loose objects a player moves by hand (grabbed with the use key: a broom, a bottle, a tire; carried, dropped or
	// thrown) or knocks about (walking into it, shooting it). Only references a plugin placed (IsShareableRef): the same
	// reference in every game. One player at a time moves an object (the server's ObjectMovers::Book: the first grab
	// wins); src/game/MovedObjects.h says what each game does with them.
	//
	// kReportObjectHold / kObjectHeld, unreliable, at most HOLDS_PER_SECOND while held: where the object is in the
	// holder's hands, in the holder's own frame (the offset from their feet: to their right, ahead, up; its angles with
	// the holder's heading taken off z), so each game draws it in front of its stand-in of the holder however that is
	// drawn. sequence counts the holder's holds of all objects, so one that comes late (after their let-go) is dropped.
	inline constexpr float MAX_HOLD_OFFSET = 512.0f;    // the game holds an object about a body's length away at most
	inline constexpr float MAX_OBJECT_ANGLE = 8.0f;     // radians either way: a little over a full turn
	inline constexpr float MAX_OBJECT_SPEED = 5000.0f;  // units a second (a throw is a few hundred)
	inline constexpr int   HOLDS_PER_SECOND = 20;       // the server's budget per player; games send 15

	struct ObjectHold
	{
		std::uint32_t        playerId = 0;  // the holder (set by the server)
		std::uint32_t        refId = 0;
		std::uint32_t        sequence = 0;
		std::array<float, 3> offset{};    // right, ahead, up from the holder's feet
		std::array<float, 3> rotation{};  // the object's angles (radians), z less the holder's heading

		bool operator==(const ObjectHold&) const = default;
	};

	// kReportObjectRest / kObjectRested, reliable: an object the sender moved, in the world. kLetGo: the sender's player
	// let go of it (dropped it, or threw it: velocity is how it left their hands, units a second), and sequence is the
	// last hold they sent of it; kRest: where it came to rest (after a let-go, or knocked about), velocity zero. The
	// server keeps each object's last kRest (ObjectMovers::Places) and sends them after a join or a load as kObjectRested
	// naming nobody (playerId 0: a catch-up).
	namespace ObjectRestKind
	{
		inline constexpr std::uint8_t kLetGo = 0;
		inline constexpr std::uint8_t kRest = 1;
	}

	struct ObjectRest
	{
		std::uint32_t        playerId = 0;  // who moved it (set by the server)
		std::uint32_t        refId = 0;
		std::uint8_t         kind = ObjectRestKind::kRest;
		std::uint32_t        sequence = 0;
		std::uint32_t        cell = 0;  // interior cell, or 0 outside
		std::uint32_t        worldspace = 0;
		std::array<float, 3> position{};
		std::array<float, 3> rotation{};
		std::array<float, 3> velocity{};

		bool operator==(const ObjectRest&) const = default;
	};

	struct WorkshopItem
	{
		std::uint32_t            playerId = 0;
		std::uint32_t            refId = 0;
		std::uint8_t             op = WorkshopOp::kPlaced;
		std::uint32_t            base = 0;
		std::uint32_t            workshop = 0;
		float                    position[3] = { 0.0f, 0.0f, 0.0f };
		float                    rotation[3] = { 0.0f, 0.0f, 0.0f };
		float                    scale = 1.0f;
		std::optional<WireShape> wire;  // a power wire's shape (since protocol 38); none for anything else
		// Whose world built it (the builder's DropRecord::character when the server heard the report; 0 not known): the server's
		// own, never on the wire but in its session file (EncodeKeptWorkshopItems). Only that character's world is asked
		// whether it still has the piece (WorkshopStore::BuiltBy).
		std::uint64_t character = 0;

		bool operator==(const WorkshopItem&) const = default;
	};

	// A workshop item's place, angles and scale as a report may carry them (the decoder refuses any other): a position
	// inside the world, finite angles, a scale above 0 and at most 100.
	[[nodiscard]] inline bool SaneTransform(const WorkshopItem& a_item)
	{
		return InWorld(a_item.position[0]) && InWorld(a_item.position[1]) && InWorld(a_item.position[2]) && Finite(a_item.rotation) && std::isfinite(a_item.scale) &&
		       a_item.scale > 0.0f && a_item.scale <= 100.0f;
	}

	// One of the sender's own workshop pieces (a reference their game made: something they built), and whether their
	// game powers it now. From the host's game also a piece the plugins placed at a settlement of the host's (the Castle's
	// radio transmitter), the same reference in every game.
	struct PowerState
	{
		std::uint32_t refId = 0;
		bool          powered = false;

		bool operator==(const PowerState&) const = default;
	};

	// kReportWorkshopPower / kWorkshopPower: what changed, or all of them (a snapshot), MAX_POWER_ENTRIES at most a
	// packet.
	struct PowerStates
	{
		std::uint32_t                   playerId = 0;  // stamped by the server
		std::vector<PowerState> entries;

		bool operator==(const PowerStates&) const = default;
	};

	inline constexpr std::size_t MAX_POWER_ENTRIES = 255;

	// One of the sender's own workshop pieces (a reference their game made: something they built) whose base has
	// destruction data, as their game has it now: its health (the engine's own units, as Destruction's; NO_PIECE_HEALTH
	// while it has none: never damaged, or repaired) and whether the engine counts it destroyed (what workshop mode's
	// Repair goes by). Unlike Destruction it is the builder's game's say alone and goes both ways: a copy is wrecked to
	// it and mended to it (src/game/WorkshopDamage.h). An entry may name a turret: destroyed is down, and it has no health.
	inline constexpr float NO_PIECE_HEALTH = -1.0f;
	inline constexpr float MAX_PIECE_HEALTH = 1.0e7f;  // past this a message is no game's: dropped

	struct PieceDamage
	{
		std::uint32_t refId = 0;
		float         health = NO_PIECE_HEALTH;
		bool          destroyed = false;

		bool operator==(const PieceDamage&) const = default;
	};

	// kReportWorkshopDamage / kWorkshopDamage: what changed, or all of them (a snapshot), MAX_DAMAGE_ENTRIES at most a
	// packet.
	struct PieceDamages
	{
		std::uint32_t            playerId = 0;  // stamped by the server
		std::vector<PieceDamage> entries;

		bool operator==(const PieceDamages&) const = default;
	};

	inline constexpr std::size_t MAX_DAMAGE_ENTRIES = 128;

	// What one of the sender's own workshop pieces (a reference their game made: something they built) counts for in their
	// settlement now, as their game counts it: its food, water, defense, beds, power made, power needed and artillery, in that order (all
	// 0: nothing now, or the piece is gone). ResourceMirror.h.
	inline constexpr std::size_t RESOURCE_KINDS = 7;
	inline constexpr float       MAX_RESOURCE_VALUE = 100000.0f;  // past this a message is no game's: dropped
	// The most one piece counts for of each kind; more is taken as this. Over the biggest vanilla piece of each (the PRPS of
	// Fallout4.esm and the DLCs: a greenhouse planter's 2 food, an industrial water purifier's 40 water, a missile turret's
	// 15 defense, a double bed's 2 beds, an interior fusebox's 100 power, the Institute beam emitter's 20 power taken, an artillery piece's 1).
	inline constexpr std::array<float, RESOURCE_KINDS> MAX_RESOURCE_PIECE{ 10.0f, 100.0f, 50.0f, 10.0f, 200.0f, 50.0f, 5.0f };

	struct ResourceState
	{
		std::uint32_t                     refId = 0;
		std::array<float, RESOURCE_KINDS> values{};

		bool operator==(const ResourceState&) const = default;
	};

	// kReportWorkshopResources / kWorkshopResources: what changed, or all of them (a snapshot), MAX_RESOURCE_ENTRIES at most a
	// packet.
	struct ResourceStates
	{
		std::uint32_t              playerId = 0;  // stamped by the server
		std::vector<ResourceState> entries;

		bool operator==(const ResourceStates&) const = default;
	};

	inline constexpr std::size_t MAX_RESOURCE_ENTRIES = 128;

	// The shared workshop (SessionRules::sharedWorkshop, src/game/SharedWorkshop.h): a friend's build, wire, scrap or store at
	// a settlement the host owns is a numbered request (seq: the sender's own count), which the server sends to the host's game
	// alone (kWorkshopRequest, playerId the friend), and which that game performs on its own pieces and answers
	// (WorkshopAnswer). A build names the piece as the friend's workshop mode placed it (base, where, how big); a wire names
	// its two ends as the host's references, which the friend knows as its copies' keys; a scrap names the host's piece the
	// same way (target), and the host's game scraps it with the engine's own scrap, the yield into the settlement's workbench;
	// a store names it the same way, and the host's game stores it with the engine's own store, into the settlement's stored list;
	// a move names it the same way with where it should stand (position, rotation), and the host's game moves its own piece;
	// a repair names it the same way, and the host's game pays the repair from the settlement's workbench and mends the piece
	// with the engine's own repair (src/game/WorkshopDamage.h).
	// An assignment names a settler of that settlement (settler: a plugin's NPC, or a spawn) and the host's piece it is to
	// work at or sleep in (target, as a scrap's): the host's game assigns it with the workshop's own script. A supply line
	// and a move name a settler of that settlement the same way and the settlement it is to go to by its location (target:
	// a plugin's BGSLocation, what the engine's caravan menu picks): the host's game sends the engine's own event for it.
	namespace WorkshopRequestOp
	{
		inline constexpr std::uint8_t kBuild = 0;
		inline constexpr std::uint8_t kWire = 1;
		inline constexpr std::uint8_t kScrap = 2;
		inline constexpr std::uint8_t kStore = 3;
		inline constexpr std::uint8_t kMove = 4;
		inline constexpr std::uint8_t kRepair = 5;
		inline constexpr std::uint8_t kAssign = 6;
		inline constexpr std::uint8_t kSupplyLine = 7;  // the settler runs a supply line to another of the host's settlements
		inline constexpr std::uint8_t kTransfer = 8;    // the settler moves to another of the host's settlements
		inline constexpr std::uint8_t LAST = kTransfer;

		// A scrap, a store, a move or a repair: a request naming one of the host's pieces (target), done to it by the host's engine.
		[[nodiscard]] constexpr bool IsEdit(std::uint8_t a_op) { return a_op == kScrap || a_op == kStore || a_op == kMove || a_op == kRepair; }

		// A settler sent to another settlement (target: its location).
		[[nodiscard]] constexpr bool IsTransfer(std::uint8_t a_op) { return a_op == kSupplyLine || a_op == kTransfer; }

		// A request about one of the settlement's settlers (settler), carried out by the host's game on its own NPC.
		[[nodiscard]] constexpr bool IsSettler(std::uint8_t a_op) { return a_op == kAssign || IsTransfer(a_op); }

		// Whether it is a request at all.
		[[nodiscard]] constexpr bool IsKnown(std::uint8_t a_op) { return a_op <= LAST; }
	}

	constexpr const char* OpName(std::uint8_t a_op)
	{
		switch (a_op) {
		case WorkshopRequestOp::kBuild:
			return "build";
		case WorkshopRequestOp::kWire:
			return "wire";
		case WorkshopRequestOp::kScrap:
			return "scrap";
		case WorkshopRequestOp::kStore:
			return "store";
		case WorkshopRequestOp::kMove:
			return "move";
		case WorkshopRequestOp::kRepair:
			return "repair";
		case WorkshopRequestOp::kAssign:
			return "assign";
		case WorkshopRequestOp::kSupplyLine:
			return "supply line";
		case WorkshopRequestOp::kTransfer:
			return "settler move";  // (a piece's move, kMove, is "move")
		}
		return "?";
	}

	//
	// While the host is away from that settlement the server keeps the request (common/WaitingBuilds.h) and asks the host's game
	// later, under a number of its own: WAITING_SEQ and up, which no friend's game may use. The host's game knows by it that
	// the friend may be anywhere by now, and goes by where they stood as they asked (askedAt, the server's note). A build
	// names the friend's own piece (target: its reference in their world), and that is how a wire's end or an edit names it
	// while it waits: that reference, and who built it (builder for the target or wireFrom, toBuilder for wireTo; 0: a piece
	// of the host's).
	inline constexpr std::uint32_t WAITING_SEQ = 0x8000'0000;

	struct WorkshopRequest
	{
		std::uint32_t        playerId = 0;  // who asks (the server sets it)
		std::uint32_t        seq = 0;       // the sender's number for this request (never 0)
		std::uint8_t         op = WorkshopRequestOp::kBuild;
		std::uint32_t        workshop = 0;  // the settlement's workbench
		std::uint32_t        base = 0;      // kBuild: the object to build
		std::array<float, 3> position{};    // kBuild: where; kMove: where the piece should stand
		std::array<float, 3> rotation{};
		float                scale = 1.0f;
		std::uint32_t        wireFrom = 0;  // kWire: the host's pieces at each end
		std::uint32_t        wireTo = 0;
		std::uint32_t        target = 0;    // kBuild: the friend's own piece (0: not said). kScrap, kStore, kMove, kRepair: the host's piece. kAssign: the host's piece the settler is given. kSupplyLine, kTransfer: the location it goes to
		std::uint32_t        settler = 0;   // kAssign, kSupplyLine, kTransfer: the settler, as the session knows it (a plugin's NPC, or a spawn id)
		std::uint32_t        builder = 0;   // whose piece the target or wireFrom is, while it waits (0: the host's)
		std::uint32_t        toBuilder = 0; // ...and wireTo
		std::uint32_t        askedCell = 0;  // the server's: where the friend stood as they asked (PlayerState's cell, worldspace, place); all 0 as they send it
		std::uint32_t        askedWorldspace = 0;
		std::array<float, 3> askedAt{};

		bool operator==(const WorkshopRequest&) const = default;
	};

	// The answer: the host's game made it (kApplied, refId the piece it made, which the friend's own piece becomes a copy of),
	// or it was refused, by the host's game or by the server, and why. kReportWorkshopAnswer is the host's game's (playerId:
	// whose request); kWorkshopAnswer the server's to the friend (playerId: who answered, 0 the server).
	struct WorkshopAnswer
	{
		enum class Why : std::uint8_t
		{
			kApplied = 0,
			kOff,              // the server: the host's rule is off
			kHostAway,         // the server: no host's game is in the session (a dedicated server), or the host left before answering
			kNotHostOwned,     // the host's game: that settlement isn't the host's (a friend's own, or nobody's)
			kBenchNotLoaded,   // the host's game: the host isn't near that settlement
			kHostBusy,         // the host's game: the host is in workshop mode there, for too long to wait
			kNoSuchPiece,      // the host's game: a wire's end isn't one of its pieces at that settlement
			kNotWorkshopItem,  // the host's game: the object isn't one workshop mode builds, or its game lacks it
			kOverBudget,       // the server: the sender's event budget was spent
			kOutOfReach,       // the host's game: the spot is too far from the workbench
			kFailed,           // the host's game: the engine made no piece
			kBenchUnopened,    // the host's game: that workbench has no workshop data yet (the host never opened its workshop in this game)
			kNotWireEnd,       // the host's game: a wire's end takes no wire (neither the workshopPowerConnection value nor the keyword)
			kAlreadyWired,     // the host's game: its grids already join the wire's two ends (it would be a second wire between them)
			kNoAnswer,        // never on the wire: the friend's game heard no answer in time (the request dropped, the host's game stuck)
			kNotAllowed,      // the host's game: its bSharedWorkshopEdit is off (friends build and wire there, nothing more). The server: the asker may not build there (BuildRule)
			kPieceBusy,       // the host's game: the host holds that very piece in workshop mode
			kPieceWired,      // the host's game: a move of a piece on a power grid (wired, or powered through a snap): not moved for a friend
			kPieceStacked,    // the host's game: a move of a piece something stands on (the engine would carry those along)
			kNoMaterials,     // the host's game: the settlement's workbench lacks what the repair costs
			kNotDamaged,      // the host's game: the piece needs no repair there (mended already, or never wrecked)
			kNoSuchSettler,   // the host's game: the settler isn't a living settler of that settlement in its game
			kNotAssignable,   // the host's game: the piece takes no settler (neither a bed nor something to work at)
			kBadDestination,  // the host's game: the settlement to go to isn't another one its player owns
			kNoLocalLeader,   // the host's game: its player lacks Local Leader (a supply line needs it)
			kAlreadyLinked,   // the host's game: a supply line already links the two settlements (it would be a second one)
			kNoSuchForm,      // the server: the host's game lacks the plugin of something the request names, so its game would never see it (0.36.0)
			kWaits,           // the server: the host isn't near that settlement; the request is kept and done once they are (common/WaitingBuilds.h). Another answer to the same request comes then
		};
		static constexpr Why LAST_WHY = Why::kWaits;

		std::uint32_t seq = 0;
		std::uint32_t playerId = 0;
		std::uint8_t  op = WorkshopRequestOp::kBuild;
		Why           why = Why::kApplied;
		std::uint32_t workshop = 0;  // the workbench asked about
		std::uint32_t refId = 0;     // kApplied: the piece the host's game made (a build: the piece; a wire: the wire; a scrap or a store: the piece taken away; a repair: the piece mended; an assignment: the piece the settler was given; a supply line or a settler's move: the location). kNoSuchForm: what the host's game lacks (0: not known)

		bool operator==(const WorkshopAnswer&) const = default;
	};

	// kWaitingPieces: pieces in the world the player plays now that they built at the host's settlements while the host was away.
	// Sent as their game says whose world it is, as one of them is done while they play another run of their game, and as
	// another friend moves one. The piece is theirs by its reference and only if its base is this one, and, made or gone, it
	// stands at this place: another save may have another piece there.
	struct WaitingPiece
	{
		enum class State : std::uint8_t
		{
			kWaits = 0,  // stays standing as their own, at this place
			kMade,       // the host's game made it (made): theirs is taken over as a copy of that
			kGone,       // another friend scrapped it: theirs goes
		};
		static constexpr State LAST_STATE = State::kGone;

		std::uint32_t        refId = 0;  // in their own world
		State                state = State::kWaits;
		std::uint32_t        workshop = 0;
		std::uint32_t        base = 0;
		std::array<float, 3> position{};
		std::array<float, 3> rotation{};
		std::uint32_t        made = 0;  // kMade: the host's piece

		bool operator==(const WaitingPiece&) const = default;
	};

	struct WaitingPieces
	{
		std::uint32_t             hostId = 0;  // whose pieces `made` are
		std::vector<WaitingPiece> pieces;

		bool operator==(const WaitingPieces&) const = default;
	};

	inline constexpr std::size_t MAX_WAITING_PIECES_PER_PACKET = 100;

	constexpr const char* Name(WorkshopAnswer::Why a_why)
	{
		switch (a_why) {
		case WorkshopAnswer::Why::kApplied:
			return "applied";
		case WorkshopAnswer::Why::kOff:
			return "the rule is off";
		case WorkshopAnswer::Why::kHostAway:
			return "no host's game";
		case WorkshopAnswer::Why::kNotHostOwned:
			return "not the host's settlement";
		case WorkshopAnswer::Why::kBenchNotLoaded:
			return "the host isn't near the settlement";
		case WorkshopAnswer::Why::kHostBusy:
			return "the host is in workshop mode";
		case WorkshopAnswer::Why::kNoSuchPiece:
			return "no such piece of the host's";
		case WorkshopAnswer::Why::kNotWorkshopItem:
			return "not something workshop mode builds";
		case WorkshopAnswer::Why::kOverBudget:
			return "over budget";
		case WorkshopAnswer::Why::kOutOfReach:
			return "too far from the workbench";
		case WorkshopAnswer::Why::kFailed:
			return "the engine made no piece";
		case WorkshopAnswer::Why::kBenchUnopened:
			return "the host hasn't opened that workshop yet";
		case WorkshopAnswer::Why::kNotWireEnd:
			return "an end takes no wire";
		case WorkshopAnswer::Why::kAlreadyWired:
			return "its ends are wired already";
		case WorkshopAnswer::Why::kNoAnswer:
			return "no answer in time";
		case WorkshopAnswer::Why::kNotAllowed:
			return "the host doesn't allow it";
		case WorkshopAnswer::Why::kPieceBusy:
			return "the host holds that piece";
		case WorkshopAnswer::Why::kPieceWired:
			return "the piece is wired or powered";
		case WorkshopAnswer::Why::kPieceStacked:
			return "something stands on the piece";
		case WorkshopAnswer::Why::kNoMaterials:
			return "the workbench lacks the materials";
		case WorkshopAnswer::Why::kNotDamaged:
			return "the piece needs no repair";
		case WorkshopAnswer::Why::kNoSuchSettler:
			return "no such settler of the host's settlement";
		case WorkshopAnswer::Why::kNotAssignable:
			return "the piece takes no settler";
		case WorkshopAnswer::Why::kBadDestination:
			return "not another settlement the host owns";
		case WorkshopAnswer::Why::kNoLocalLeader:
			return "the host lacks Local Leader";
		case WorkshopAnswer::Why::kAlreadyLinked:
			return "a supply line links them already";
		case WorkshopAnswer::Why::kNoSuchForm:
			return "the host's game lacks its plugin";
		case WorkshopAnswer::Why::kWaits:
			return "waits until the host is near";
		}
		return "unknown";
	}

	// A destructible object placed by a plugin (a car, an explosive barrel, a gas pump: a reference whose base has
	// destruction data, IsShareableRef), damaged in the sender's game: its health there (the engine's, in its own units: a
	// station wagon has 500), and whether the engine counts it destroyed. Each game works out from the health which of the
	// object's stages it has passed, as the engine does (src/game/DestructionRules.h). The session keeps the lowest health
	// and destroyed for good (a wreck is never mended), and so does each game.
	//
	// explode: in a report, the change passed a stage that sets off an explosion in the sender's game; relayed, the
	// server lets it through only after one of the sender's shots or throws, within their explosion budget. A game that
	// gets it sets off the explosion of each stage the change moves its own copy past, once: a stage it had passed
	// already went off there. Never in a catch-up (a world state after joining or loading: playerId 0), which is the
	// wreck alone.
	struct Destruction
	{
		std::uint32_t refId = 0;
		float         health = 0.0f;
		bool          destroyed = false;
		bool          explode = false;
		// In a report only (kReportDestruction): where the object stands in the sender's game, an interior cell (worldspace
		// 0) or a worldspace (cell 0), for the server to hold against where the sender is (a report is otherwise a way to
		// wreck any car, and set it off, at anyone). Never relayed nor kept: a game knows where its own copy is.
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		float         x = 0.0f, y = 0.0f, z = 0.0f;

		bool operator==(const Destruction&) const = default;
	};

	// kReportDestruction / kDestructions, reliable: what changed, MAX_DESTRUCTION_ENTRIES at most a packet.
	struct Destructions
	{
		std::uint32_t            playerId = 0;  // stamped by the server; 0 in a catch-up
		std::vector<Destruction> entries;

		bool operator==(const Destructions&) const = default;
	};

	inline constexpr std::size_t MAX_DESTRUCTION_ENTRIES = 255;
	// The game's toughest destructible (a vertibird's wreck, a bus) has a few thousand; a friend's message can say anything.
	inline constexpr float MAX_DESTRUCTIBLE_HEALTH = 1000000.0f;

	struct FaceBone
	{
		std::uint32_t region = 0;
		float         position[3] = {};
		float         rotation[3] = {};
		float         scale[3] = {};

		bool operator==(const FaceBone&) const = default;
	};

	struct FaceTint
	{
		std::uint16_t templateId = 0;  // the race's tint template entry (uniqueID)
		std::uint8_t  type = 0;        // 0 mask, 1 palette, 2 texture set
		std::uint8_t  value = 0;       // strength 0..100 (tintingValue)
		std::uint32_t color = 0;       // palette: tinting colour (ARGB)
		std::uint16_t swatch = 0;      // palette: swatch ID

		bool operator==(const FaceTint&) const = default;
	};

	// One of the character menu's sculpting sliders (a race morph slider, by its unique ID) and where it
	// was left, as the base NPC keeps them (morphSliderValues; the region sliders are a list apart).
	struct FaceMorph
	{
		std::uint32_t id = 0;
		float         value = 0.0f;

		bool operator==(const FaceMorph&) const = default;
	};

	struct BodyMorph
	{
		std::string name;  // the morph (a BodySlide slider), at most MAX_BODY_MORPH_NAME long
		float       value = 0.0f;

		bool operator==(const BodyMorph&) const = default;
	};

	// One of LooksMenu's overlays on a character, as its Papyrus script Overlays keeps it (Overlays#Entry): the template,
	// its priority (the order overlays are laid in, one per priority), its tint and alpha as LooksMenu saves them (a byte
	// each), and where it sits on the skin's texture.
	struct Overlay
	{
		std::string  templateId;  // at most MAX_OVERLAY_TEMPLATE long
		std::int32_t priority = 0;
		std::uint8_t tint[4] = {};  // RGBA
		float        offset[2] = {};
		float        scale[2] = { 1.0f, 1.0f };

		bool operator==(const Overlay&) const = default;
	};

	struct Face
	{
		std::uint32_t              playerId = 0;  // ignored client -> server
		bool                       female = false;
		std::uint32_t              race = 0;  // form ID; the look only applies to a stand-in of the same race
		std::vector<std::uint32_t> headParts;  // BGSHeadPart form IDs
		std::uint32_t              hairColor = 0;        // BGSColorForm, 0 = none
		std::uint32_t              facialHairColor = 0;  // BGSColorForm, 0 = none
		std::uint32_t              faceDetails = 0;      // BGSTextureSet: the complexion (skin detail), 0 = the race's default
		float                      weight[3] = {};       // thin, muscular, fat
		std::vector<float>         sliders;  // morph region slider values, by index
		std::vector<FaceMorph>     morphs;   // morph slider values, by slider ID
		std::vector<FaceBone>      bones;
		std::vector<FaceTint>      tints;
		std::uint8_t               bodyTint[4] = {};  // RGBA
		// LooksMenu's body sliders, sorted by name; empty when the sender has no LooksMenu (or never moved one).
		// A receiver without LooksMenu leaves them be.
		std::vector<BodyMorph>     bodyMorphs;
		// The skin (a TESObjectARMO: the naked body and hands, and their textures) when the base NPC has one of its own
		// rather than the race's, as a LooksMenu skin override leaves it; 0 = the race's.
		std::uint32_t              skin = 0;
		// LooksMenu's overlays, sorted by priority; empty when the sender has no LooksMenu (or wears none). A receiver
		// without LooksMenu, or without the overlay mod a template comes from, goes without them.
		std::vector<Overlay>       overlays;

		bool operator==(const Face&) const = default;
	};

	// An NPC's armor and weapons, from the player who runs it (each game rolls NPC gear on its own,
	// so without this a raider has a different weapon in every game). playerId is ignored client ->
	// server; the server relays only the owner's.
	struct NpcEquipment
	{
		std::uint32_t              playerId = 0;
		std::uint32_t              refId = 0;
		std::vector<std::uint32_t> items;
		// Protocol 83. The mods on the NPC's own reference (its BGSObjectInstanceExtra: a robot's head, arms, legs, torso,
		// armor and paint from the robot workbench), as the owner's game has them; modsRead false when they are not known (an
		// older report, or one with a mod the receiving game lacks): then its copy keeps its own.
		bool                       modsRead = false;
		std::vector<ItemMod>       actorMods;
		// Protocol 83. The base of the power armor frame (furniture) the NPC is in in its owner's game; 0: it is in none.
		std::uint32_t              frame = 0;
		// Protocol 83, with modsRead. The runner's game saw these mods change while it ran the NPC (its player at the robot
		// workbench), not as its copy took a friend's build: they replace the session's (common/SessionBuilds.h), which
		// another runner's different report doesn't.
		bool                       modsChanged = false;
		// 0.25.0. The rest of the NPC's armor and weapons, so a friend's copy is made to carry and wear what its owner's game
		// rolled (src/game/RolledGear.h): each game rolls an NPC's outfit and weapon from its leveled lists on its own, and a
		// raider had a knife and no goggles in one game, a pool cue and goggles in the other. rolledRead: carried and mods are
		// said, and with items they are everything it has of armor and weapons. carried: what it carries and doesn't wear;
		// mods: the mods on its worn items that carry any (as a player's Equipment says them). Off when the NPC has more than
		// the wire carries, or when an item or mod has no ID in the receiving game (FormTranslate): its copy is then dressed
		// from its own inventory only (GearPlan), as before.
		bool                       rolledRead = false;
		std::vector<std::uint32_t> carried;
		std::vector<ItemMods>      mods;
		// With rolledRead: how many it holds of each throwable it has, worn or carried (a grenade, a mine, a molotov), the
		// one gear an NPC spends. A friend's copy holds no more of one than this (RolledGear::Plan::trim): a raider that threw
		// its molotovs in its owner's game left a friend's copy with its own two, on a corpse whose loot is the owner's.
		std::vector<ItemCount>     counts;

		bool operator==(const NpcEquipment&) const = default;
	};

	// A name on the wire, in bytes of UTF-8. What may be in it, and how many characters: NpcNames::Clean (common/NpcNames.h).
	inline constexpr std::size_t MAX_NPC_NAME_LENGTH = 128;

	// The name a player gave an NPC: a robot at Automatron's robot workbench, or a companion of a mod that lets them
	// be named. The game keeps it on the reference, which no friend's game reads. refId: a plugin's NPC or a spawn. name:
	// empty when it has none (any more). changed (client -> server only): the sender's game saw it change while it looked,
	// so it is its player's doing and replaces the session's. playerId is ignored client -> server. The text is one another
	// player typed: the server takes it only as whole UTF-8 and cleans it, a game cleans it again, and neither logs it.
	struct NpcName
	{
		std::uint32_t playerId = 0;
		std::uint32_t refId = 0;
		bool          changed = false;
		std::string   name;

		bool operator==(const NpcName&) const = default;
	};

	// Mods on one NPC's own reference: a robot has a few attach points (torso, head, two arms, legs, armor and paint on
	// each).
	inline constexpr std::size_t MAX_ACTOR_MODS = 48;

	// What an NPC was rolled as in the game that runs it. A leveled NPC (a raider, a bloatfly, a ghoul placed from a
	// leveled list) is put together by each game on its own as it first loads: its list is rolled at that game's player's
	// level, and so is the chance of a legendary one. So one game had a legendary bloatfly where the other had a plain
	// one. The engine keeps the roll as one NPC per template slot (ExtraLeveledCreature: traits, stats, factions, spells
	// and the rest, in TEMPLATE_USE_FLAG's order), and a legendary roll is in them (its name, keyword and mutation). The
	// owner reports them, and the others make their own NPC that roll (src/game/NpcRoll.h). factions: for a spawn only
	// (kFactions), what its owner's copy is in, the runtime changes of a random encounter or a settlement included.
	// playerId is ignored client -> server: the server sets it, and keeps the first runner's (the session's roll).
	inline constexpr std::size_t   IDENTITY_TEMPLATES = 13;
	inline constexpr std::size_t   MAX_IDENTITY_FACTIONS = 32;
	inline constexpr std::uint16_t MAX_IDENTITY_LEVEL = 1000;

	struct FactionRank
	{
		std::uint32_t faction = 0;
		std::int8_t   rank = 0;

		bool operator==(const FactionRank&) const = default;
	};

	struct NpcIdentity
	{
		enum Flags : std::uint8_t
		{
			kLegendary = 1 << 0,    // its owner's game rolled it legendary (logged and shown; the templates make it so)
			kFactions = 1 << 1,     // factions lists what it is in (else they were not sent)
			kFactionsCut = 1 << 2,  // ... and it is in more than MAX_IDENTITY_FACTIONS: the list is the first of them
			kVendorFactions = 1 << 3,  // factions lists only the vendor factions it is in at its owner's (a settler's store); never with kFactions
		};
		static constexpr std::uint8_t ALL_FLAGS = kLegendary | kFactions | kFactionsCut | kVendorFactions;

		std::uint32_t playerId = 0;
		std::uint32_t refId = 0;         // a plugin's reference or a spawn id
		std::uint32_t originalBase = 0;  // the NPC it was placed as (its leveled data's), 0 if it isn't leveled
		std::uint16_t level = 0;         // in a vendor list: how many level chests its store sells from (src/game/StoreLevel.h)
		std::uint8_t  flags = 0;
		// The slots the owner's roll filled: bit i for templates[i].
		std::uint16_t mask = 0;
		// Slot i's NPC (0 where the roll left it empty). Translated, one the other side lacks becomes 0 with its bit still
		// in mask: the receiver can tell the roll is not whole there.
		std::array<std::uint32_t, IDENTITY_TEMPLATES> templates{};
		std::vector<FactionRank>                      factions;

		bool operator==(const NpcIdentity&) const = default;
	};

	// NPC AI ownership: one player's game runs each NPC; the others copy its movement.
	inline constexpr std::size_t MAX_ACTORS_PER_PACKET = 64;

	// a_visit(first, last, isLast) for each run of at most a_max of a_items, in order: a list that goes out, or into the
	// session file, many to a packet. Nothing for an empty list.
	template <class Items, class Visit>
	void ForEachChunk(const Items& a_items, std::size_t a_max, Visit&& a_visit)
	{
		for (std::size_t i = 0; i < a_items.size(); i += a_max) {
			const auto end = (std::min)(a_items.size(), i + a_max);
			a_visit(a_items.begin() + static_cast<std::ptrdiff_t>(i), a_items.begin() + static_cast<std::ptrdiff_t>(end), end == a_items.size());
		}
	}

	enum class ClaimReason : std::uint8_t
	{
		kUnowned = 0,    // the sender has it loaded; run it if nobody does
		kInteract = 1,   // the sender is fighting or talking to it
		kCompanion = 2,  // it follows the sender
	};

	struct ActorClaim
	{
		std::uint32_t refId = 0;
		ClaimReason   reason = ClaimReason::kUnowned;
		// The sender's game won't let it die (essential: at the end of its health it goes down and gets up), so a
		// death the session has for it was never applied there. From the host's game, this claim undoes a death an
		// older build saved by mistake (Dogmeat went down and was taken for dead): Server's handleClaims.
		bool          essential = false;
	};

	struct ActorOwner
	{
		std::uint32_t refId = 0;
		std::uint32_t playerId = 0;  // 0 = nobody
	};

	// What a spawn is, for what the server and the receivers make of its quest and alias (Spawn::kind).
	enum class SpawnKind : std::uint8_t
	{
		kPlain = 0,       // an NPC its game made that names no quest: a copy is placed of it, as of any spawn
		kQuestActor = 1,  // a shared quest's alias created it in every game's run of that quest (src/game/QuestActors.h): a friend's
		                  // game pairs its own from the alias with it, and the server refuses a second game's report of the alias
		kEncounter = 2,   // a random encounter's actor (src/game/Encounters.h): shared calm or fighting, named with its encounter
		                  // quest, which is its owner's game's own run (no twin refusal); a game that rolls its own encounter
		                  // where a friend's already runs stops its own. Once the encounter is over (its quest stopped) its
		                  // owner reports the actor again under its id as plain: the server takes the new kind and sends the
		                  // spawn again (kSpawned) to the others, whose copies stay
		kSettler = 3,     // a settler the host's game made at run time (a recruitment beacon's arrival), at a settlement it runs
		                  // under the shared workshop's rule (src/game/SettlerSpawns.h): shared calm, named with its workbench (a
		                  // reference) in quest and no alias, and counted against places of its own. Only the host's own game's
		                  // word: the server takes anyone else's as plain
		kFrame = 4,       // a power armor frame its game made during play (src/game/FrameShare.h): no quest and no alias, and
		                  // counted against places of its own
	};

	// An NPC the sender's game made at runtime (see IsSpawnRef), as it was when shared: what to place a copy from, and
	// where. playerId is its owner (ignored client -> server; the server sets it). Its owner's states move the copies on.
	struct Spawn
	{
		std::uint32_t playerId = 0;
		std::uint32_t refId = 0;       // the spawn id
		std::uint32_t base = 0;        // the NPC to place: one from a plugin file, never a runtime one
		std::uint32_t cell = 0;        // interior cell form ID, or 0 when outside
		std::uint32_t worldspace = 0;  // worldspace form ID, or 0 when inside
		float         x = 0, y = 0, z = 0;
		float         heading = 0;
		// The quest alias that made it, when one created it in its owner's game: the quest's form ID (0: none) and the
		// alias's ID in it. For a quest actor (src/game/QuestActors.h) every game's run of that quest creates its own, and
		// a friend's game pairs that one with this spawn instead of placing a copy beside it; for an encounter's actor
		// (src/game/Encounters.h) the quest is the encounter its owner's game rolled, which a friend's game stops its own
		// run of where the two meet. The kind says which; plain names no quest.
		std::uint32_t quest = 0;
		std::uint16_t alias = 0;
		SpawnKind     kind = SpawnKind::kPlain;

		bool operator==(const Spawn&) const = default;
	};

	// The most quest aliases QuestAliasDeaths holds: the session forgets its oldest past these.
	inline constexpr std::size_t MAX_QUEST_ALIAS_DEATHS = 512;

	// A quest alias (src/game/QuestActors.h): the quest's form ID and the alias's ID in it.
	struct QuestAliasKey
	{
		std::uint32_t quest = 0;
		std::uint16_t alias = 0;

		auto operator<=>(const QuestAliasKey&) const = default;
	};

	// kQuestAliasDeaths: every quest alias whose creature died in the session, the whole list each time,
	// oldest first. The server sends it as it changes, and in each world state ahead of the quest stages. A shared
	// quest's creature that died as a spawn of that kind (SpawnKind::kQuestActor) puts its alias on the list, and a new
	// one of that alias granted as a spawn takes it off (a respawn, or a new run). A game whose catch-up starts the quest
	// again, or that joins after the fight, makes a new creature for each such alias: there it is killed quietly (no
	// killer, no XP) and never shared, so a fight that was won stays won (GitHub #771; src/game/QuestAliasDeaths.h).
	struct QuestAliasDeaths
	{
		std::vector<QuestAliasKey> aliases;

		bool operator==(const QuestAliasDeaths&) const = default;
	};

	// kReportQuestAliasDeath: the creature of a run-once quest's single alias died in the sender's game while the session did
	// not share it (killed in one blow before it turned hostile, past the sender's share of spawns, or before the server
	// answered its report): no spawn's death says so. The server puts the alias on the list (QuestAliasDeaths) as it does for
	// a spawn's, unless a live spawn of it is another game's. A server that doesn't know the message drops it.
	struct QuestAliasDeath
	{
		QuestAliasKey key;
		std::uint32_t spawnId = 0;          // the id the sender last reported it under and heard no answer for (0: not reported)
		float         x = 0, y = 0, z = 0;  // where the corpse lies in the sender's game (all zero: unknown), as ActorDeath's

		bool operator==(const QuestAliasDeath&) const = default;
	};

	// ActorState::aimPitch while the owner's copy aims at nothing: a value PackPitch never gives.
	inline constexpr std::int8_t NO_AIM = -128;

	struct ActorState
	{
		std::uint32_t refId = 0;
		std::uint32_t cell = 0;        // interior cell form ID, or 0 when outside
		std::uint32_t worldspace = 0;  // worldspace form ID, or 0 when inside
		float         x = 0, y = 0, z = 0;
		float         heading = 0;
		float         speed = 0;  // what its legs play (0 while its graph stands, however it is carried: MirrorGait::Reported)
		std::uint16_t moveMode = 0;
		std::uint8_t  flags = kNone;  // StateFlags
		std::uint8_t  direction = 0;  // with kOwnDirection: the owner's graph's Direction, as PlayerState::direction
		// With kOwnGait: the state its owner's graph moves in, as that graph numbers it (MirrorGait.h): a person's walk, jog
		// or run (its weapon-drawn walk or run while the weapon is out), a dog's walk, trot or run (CreatureGait.h), another
		// creature's locomotion range.
		std::uint8_t  gait = 0;
		std::uint8_t  gaitRate = 0;  // with kOwnGait: the rate that state's clip plays at there, in 64ths (0: not known)
		// The pitch its owner's copy aims its gun at, up (+) or down (-) in degrees (AimPoint.h), or NO_AIM while that
		// copy has no aim point. The flags have no bit left to say which.
		std::int8_t aimPitch = NO_AIM;
		// How far that aim is turned from the body's heading (PackAimTurn), 0 with no aim: an NPC shoots to its side as it
		// walks, and its copies would point the gun and fire along the body.
		std::int8_t aimTurn = 0;
		// When the owner's game sampled it, on the owner's clock (SentMs; 0: not said), as PlayerState::sentMs: the copies
		// draw the states as far apart as they were sampled, however they arrive (MirrorClock.h).
		std::uint32_t sentMs = 0;
		// ActorLife: down in its owner's game (since 0.29.0), and the copies go down with it (NpcSync, CopyDown.h).
		std::uint8_t life = 0;

		[[nodiscard]] bool IsFinite() const
		{
			return InWorld(x) && InWorld(y) && InWorld(z) && std::isfinite(heading) && std::isfinite(speed);
		}
	};

	// ActorState::life. An NPC down and getting up again in the game that runs it (essential-down: a protected or essential
	// NPC at the end of its health, a companion downed; bleeding out) was sent no states up to 0.28 (the engine's IsDead
	// answers true for it), and the friends' copies stood on, fighting, while it lay there: Scribe Haylen, knocked down in
	// the host's game by the joiner's ghouls, stood and fought in the joiner's (rig, 2026-12-02). Its runner sends its
	// states while it is down, saying so, and the copies lie down with it and get up with it. A value no sender makes is
	// read as kUp.
	namespace ActorLife
	{
		inline constexpr std::uint8_t kUp = 0;
		inline constexpr std::uint8_t kDown = 1;
	}

	// ActorState::aimPitch from the pitch an NPC aims at in degrees (held to a quarter turn either way), or from none.
	inline std::int8_t PackAimPitch(std::optional<float> a_degrees)
	{
		return a_degrees && std::isfinite(*a_degrees) ? PackPitch(*a_degrees) : NO_AIM;
	}

	// The pitch an ActorState says its owner's copy aims at, or none (NO_AIM, or a value no sender makes).
	inline std::optional<float> UnpackAimPitch(std::int8_t a_aimPitch)
	{
		if (a_aimPitch < -90 || a_aimPitch > 90) {
			return std::nullopt;
		}
		return static_cast<float>(a_aimPitch);
	}

	// ActorState::aimTurn from the angle an NPC's aim is turned from its body's heading (radians, clockwise positive, as
	// headings are): 256 steps a turn, about 1.4 degrees each. No finite angle is no turn.
	inline std::int8_t PackAimTurn(float a_radians)
	{
		constexpr float TURN = 2.0f * 3.14159265358979f;
		if (!std::isfinite(a_radians)) {
			return 0;
		}
		const auto steps = static_cast<int>(std::lround(std::remainder(a_radians, TURN) / TURN * 256.0f));
		return static_cast<std::int8_t>(steps >= 128 ? steps - 256 : steps);
	}

	inline float UnpackAimTurn(std::int8_t a_aimTurn)
	{
		return static_cast<float>(a_aimTurn) / 256.0f * 2.0f * 3.14159265358979f;
	}

	// kPlayerHit: playerId is the victim; byPlayer = the sender hit them (friendly fire), not an
	// NPC in the sender's world. kPlayerDamaged: playerId is the sender of the kPlayerHit.
	// attacker: the NPC that hit them (0 when byPlayer); the victim checks it's there in their world, and takes a hit
	// by one that isn't when the sender is near (PlayerHits). Since protocol 55 an NPC hit may name no attacker (0): one
	// the sender's game can't name on the wire, of a plugin the other side lacks (FormTranslate), and the victim takes
	// it by the sender's distance alone.
	//
	// Since 0.36.0 an NPC's hit also says what it was before the stand-in's armor took its share (kind, weapon,
	// explosion, rawDamage, attack, flags), so the victim's game can make it a real hit on its own player from its own copy
	// of the NPC, and its own perks, armor, limbs and stagger apply (src/game/RealHits.h). damage stays the
	// hit as the stand-in took it: the server's budget counts it, and the victim takes it when it can't make the real hit.
	namespace HitKind
	{
		inline constexpr std::uint8_t kNone = 0;       // only the damage (friendly fire, or a hit the sender couldn't read)
		inline constexpr std::uint8_t kMelee = 1;      // a swing, a punch, a bite or a claw
		inline constexpr std::uint8_t kRanged = 2;     // a shot (a bullet, a laser, a flamer's, a spit)
		inline constexpr std::uint8_t kExplosion = 3;  // an explosion's blow
		inline constexpr std::uint8_t kMax = kExplosion;
	}
	inline constexpr std::size_t MAX_ATTACK_EVENT_LENGTH = 64;  // an attack's animation event ("attackPowerStart")

	struct PlayerHit
	{
		std::uint32_t playerId = 0;
		float         damage = 0.0f;
		bool          byPlayer = false;
		std::uint32_t attacker = 0;
		std::uint8_t  kind = HitKind::kNone;
		std::uint32_t weapon = 0;     // the weapon the hit came from (an NPC's unarmed one for a bite), 0 for none
		std::uint32_t explosion = 0;  // kExplosion: the explosion's base form
		float         rawDamage = 0.0f;  // kExplosion: its physical damage where it struck, before any armor
		std::string   attack;            // the attack's event in the attacker's race ("attackPowerStart"), or empty
		std::uint32_t flags = 0;         // the hit's power attack and bash flags (HitData's)
		// kExplosion: the explosion's reference in the sender's game, when it is known to have gone off there alone, so the
		// victim's game casts its enchantment too, once (net/BlastCasts.h). 0: not known, nothing is cast. A name only: it
		// means nothing in another game, so it is never translated.
		std::uint32_t blast = 0;
	};

	// What a weapon-holding actor just did (a shot, by default), for the animation on their stand-in.
	namespace ShotAction
	{
		inline constexpr std::uint8_t kShot = 0;      // fired, or swung a melee weapon
		inline constexpr std::uint8_t kReload = 1;
		inline constexpr std::uint8_t kAimStart = 2;  // aiming down the sights
		inline constexpr std::uint8_t kAimStop = 3;
		inline constexpr std::uint8_t kLightOn = 4;   // the Pip-Boy light (players only)
		inline constexpr std::uint8_t kLightOff = 5;
		inline constexpr std::uint8_t kPoint = 6;  // emotes (players only): an idle played on the stand-in
		inline constexpr std::uint8_t kCheer = 7;
		inline constexpr std::uint8_t kClap = 8;
		inline constexpr std::uint8_t kThrow = 9;  // a grenade or mine thrown (the stand-in throws whatever grenade it holds)
		// A player drinks from water (a sink, a pump, open water), and no longer does: the start is said again about every
		// second while the drink lasts, and a stand-in drinks only a moment past the last one it heard (ActionState.h). Players
		// only. They arrive with the 0.30.0 minor release, and a game from before it never joins one that sends them.
		inline constexpr std::uint8_t kDrinkStart = 10;
		inline constexpr std::uint8_t kDrinkStop = 11;
		// What two friends do together, for everyone who sees them (src/game/TogetherPose.h): said again every second while it
		// lasts, and the figure lets go some seconds past the last one it heard. Players only.
		inline constexpr std::uint8_t kHugRight = 12;
		inline constexpr std::uint8_t kHugLeft = 13;
		inline constexpr std::uint8_t kHighFive = 14;
		inline constexpr std::uint8_t kHandLeft = 15;
		inline constexpr std::uint8_t kHandRight = 16;
		inline constexpr std::uint8_t kLetGo = 17;
		// Emotes that play files of the game's own (src/game/EmoteRules.h has them in this order): a gesture is said once, a pose
		// held again every second. Players only.
		inline constexpr std::uint8_t kEmoteFirst = 18;
		inline constexpr std::uint8_t kEmoteLast = 27;
		inline constexpr std::uint8_t kEmoteUp = 28;    // the pose ends by its way out (they stand up)
		inline constexpr std::uint8_t kEmoteOver = 29;  // it ends at once (they walk off)
		inline constexpr std::uint8_t kMax = kEmoteOver;
	}

	// A weapon shot (or another ShotAction), for the animation. refId 0 = the player themselves,
	// otherwise an NPC they run. playerId is ignored client -> server.
	struct Shot
	{
		std::uint32_t playerId = 0;
		std::uint32_t refId = 0;
		std::uint8_t  action = ShotAction::kShot;
		// The sound the shooter's game picked for their gun (a keyword sound mapping's form ID, chosen
		// by the gun's mods), 0 if none: the receiver's copy of the gun has none of those mods.
		std::uint32_t sound = 0;
		// Where the shooter aimed as the shot left, a player's own shot only: the heading as the game keeps it (radians, 0
		// along +y, a quarter turn along +x) and the pitch in whole degrees, up positive (PackPitch). pitch NO_AIM = none sent
		// (an NPC's shot, an action that is no shot, a shot whose aim was not caught): the receiver goes by what the
		// shooter's position updates last said. See ShotHasAim.
		float        heading = 0.0f;
		std::int8_t  pitch = NO_AIM;
		// The projectile record the shooter's gun fires, the gun's record at the send (read once for all of a send's
		// shots; a form ID: the gun's mods and its ammo pick it, and the receiver's copy of the gun has no mods), 0 if none
		// or not known: the receiver goes by its own copy of the gun. Only a record
		// from a plugin file (IsDataFileForm): one a game made at runtime (0xFF......) names something else in every game.
		std::uint32_t projectile = 0;
	};

	// A paired kill move began (a melee or gun-bash kill animation that plays on two actors at once): the game that runs
	// the attacker saw the engine start it (SyncAnimProbe's hook on the two-actor start; src/game/KillMoves.h). attacker 0 =
	// the sender's player, otherwise an NPC the sender runs; victim the NPC it is played on; idle the paired idle (a
	// TESIdleForm from a plugin file) the attacker plays. The others play the same idle on their copies of the two, and
	// hold the victim's death until it ends. playerId is ignored client -> server.
	struct KillMove
	{
		std::uint32_t playerId = 0;
		std::uint32_t attacker = 0;
		std::uint32_t victim = 0;
		std::uint32_t idle = 0;
	};

	// A creature's grab or throw of a player: the game that runs the NPC saw the engine start a paired animation of it on a
	// friend's stand-in (src/game/PlayerGrabs.h). attacker an NPC the sender runs, victim the player, idle the paired idle (a
	// plugin file's record). number counts the sender's grabs, so an end is for its own grab only. over: 0 it begins, 1 it
	// played to its end, 2 it was broken off, 3 the victim's own game refuses the kill move (blow): said by the victim, with
	// the runner it is for as playerId, and passed on to that player alone. playerId is ignored client -> server otherwise.
	// blow: only a kill move's beginning has one, the blow it stands for, as the runner's game tried it on the stand-in. The
	// victim's game works out what it would really take, and refuses the move when they would still be up.
	struct KillBlow
	{
		float         damage = 0.0f;  // what the stand-in would take, before any difficulty
		std::uint8_t  kind = HitKind::kMelee;  // or kRanged
		std::uint32_t weapon = 0;
		std::string   attack;     // as PlayerHit's
		std::uint32_t flags = 0;

		friend bool operator==(const KillBlow&, const KillBlow&) = default;
	};
	struct PlayerGrab
	{
		std::uint32_t playerId = 0;
		std::uint32_t attacker = 0;
		std::uint32_t victim = 0;
		std::uint32_t idle = 0;
		std::uint32_t number = 0;
		std::uint8_t  over = 0;
		std::optional<KillBlow> blow;
		static constexpr std::uint8_t REFUSED = 3;
		static constexpr std::uint8_t MAX_OVER = REFUSED;

		friend bool operator==(const PlayerGrab&, const PlayerGrab&) = default;
	};

	// What a blow must take to put the sender's player down, before their difficulty's share, and whether a kill move may
	// play on them now (src/game/KillPairs.h). Said as it changes, and every few seconds: a game that stops saying it gets
	// none. kReportVitals: playerId is ignored. kPlayerVitals: whose it is.
	struct PlayerVitals
	{
		std::uint32_t playerId = 0;
		float         health = 0.0f;
		bool          free = false;

		friend bool operator==(const PlayerVitals&, const PlayerVitals&) = default;
	};

	// What the game's detection reads of a player beyond where they are and whether they sneak (RE::DetectionFormulaData), as
	// their own game has it, their perks reckoned in (src/game/SneakRules.h).
	struct SneakSelf
	{
		static constexpr float MOST = 100000.0f;

		float agility = 0;
		float sneak = 0;       // the sneak value
		float noise = 1;       // how loud their movement is
		float weight = 0;      // what they wear weighs
		float light = 0;       // how lit they are
		float lightTimes = 1;  // perks on the light: times this ...
		float lightPlus = 0;   // ... and this more
		float moving = 1;      // perks on being seen moving: times this
		float unseen = 0;      // invisibility, of 100
		bool  lightFoot = false;  // a perk has their running not heard
		bool  moves = false;      // on the move, and running, as their own game has it: a stand-in is placed, so it goes at no speed
		bool  runs = false;

		friend bool operator==(const SneakSelf&, const SneakSelf&) = default;
	};

	// How far an NPC has noticed a sneaking player: the game's detection level, above 0 noticed.
	inline constexpr std::size_t MAX_SNEAK_SEEN = 32;
	inline constexpr int         MAX_SNEAK_LEVEL = 100;  // either way: the game's own go further, and mean no more
	inline constexpr std::int8_t SNEAK_ASIDE = 127;         // instead of a level: whatever it noticed says nothing (a player's companion), in any game
	struct SneakSight
	{
		std::uint32_t refId = 0;
		std::int8_t   level = 0;

		friend bool operator==(const SneakSight&, const SneakSight&) = default;
	};

	// kSneak. kSelf: how a player sneaks, said as it changes, to everyone and to a joiner; playerId is the server's to set.
	// kSeen: what the NPCs a game runs have noticed of a friend who sneaks, to that friend's game alone; playerId is the friend
	// to the server, and from it the player whose game runs the NPCs.
	struct Sneak
	{
		static constexpr std::uint8_t kSelf = 1;
		static constexpr std::uint8_t kSeen = 2;

		std::uint8_t            kind = kSelf;
		std::uint32_t           playerId = 0;
		SneakSelf               self;
		std::vector<SneakSight> npcs;

		friend bool operator==(const Sneak&, const Sneak&) = default;
	};

	// kBossShield: how Overboss Colter's shield stands in the game that runs him, for the copies to follow
	// (src/game/OverbossRules.h). value: 0 it is up, to 1 just brought down, as his script keeps it.
	struct BossShield
	{
		std::uint32_t refId = 0;
		float         value = 0.0f;

		friend bool operator==(const BossShield&, const BossShield&) = default;
	};

	// kPlayerFactions: every faction a player is in, their base's and the game's changes together, for their stand-in to be in
	// the same (src/game/StandInFactions.h). The whole list each time: as it changes, and now and then again. PlayerFaction,
	// which every stand-in is in anyway, is not listed. playerId is the server's to set.
	inline constexpr std::size_t MAX_PLAYER_FACTIONS = 64;
	struct PlayerFactions
	{
		std::uint32_t            playerId = 0;
		std::vector<FactionRank> factions;

		friend bool operator==(const PlayerFactions&, const PlayerFactions&) = default;
	};

	// A form from a plugin file, the same record in every game with the same load order (or translated: FormTranslate);
	// not one a game made at runtime (0xFF......), whose id names whatever that game made at that number.
	[[nodiscard]] constexpr bool IsDataFileForm(std::uint32_t a_id)
	{
		return a_id != 0 && (a_id >> 24) != 0xFF;
	}

	// A heading no game sends is further from zero than this (a full turn is 6.28...).
	inline constexpr float MAX_SHOT_HEADING = 7.0f;

	// Whether a shot says where its shooter aimed.
	inline bool ShotHasAim(const Shot& a_shot)
	{
		return a_shot.pitch >= -90 && a_shot.pitch <= 90;
	}

	// The power armor frame a player got out of last (their game's last used one), while they are out of it: where it
	// stands in their world, so friends show a copy of it there, parked at a station or wherever they left it.
	struct ParkedFrame
	{
		std::uint32_t base = 0;        // its base form (furniture that is a frame)
		std::uint32_t ref = 0;         // the frame itself when every game has it (a pre-placed one), 0 for one made in their game
		std::uint32_t cell = 0;        // interior cell form ID, or 0 when outside
		std::uint32_t worldspace = 0;  // worldspace form ID, or 0 when inside
		float         x = 0, y = 0, z = 0;
		float         heading = 0;  // radians

		bool operator==(const ParkedFrame&) const = default;

		[[nodiscard]] bool Valid() const
		{
			return base != 0 && (ref == 0 || IsShareableRef(ref)) && ((cell != 0) != (worldspace != 0)) && InWorld(x) && InWorld(y) && InWorld(z) &&
			       std::isfinite(heading);
		}
	};

	// The furniture a player sits, lies or works in (a chair, a bed, a workbench, a terminal; never a power armor frame nor
	// a seat on an actor such as a vertibird), so friends put their stand-in in the same one.
	struct Seat
	{
		std::uint32_t ref = 0;   // the furniture itself when every game has it (a pre-placed one), 0 for one made in their game
		std::uint32_t base = 0;  // its base form: one made in their game (a settlement's chair) is found by base and place
		float         x = 0, y = 0, z = 0;  // where it stands in their world

		bool operator==(const Seat&) const = default;

		[[nodiscard]] bool Valid() const
		{
			return base != 0 && (ref == 0 || IsShareableRef(ref)) && InWorld(x) && InWorld(y) && InWorld(z);
		}
	};

	// The furniture an NPC sits or lies in, in the game that runs it (kReportNpcSeat, kNpcSeat): its copies in the other games
	// are put in the same one (src/game/NpcSeatRules.h). None: it is in none any more. Sent on a change only. playerId is
	// ignored client -> server.
	struct NpcSeat
	{
		std::uint32_t       playerId = 0;
		std::uint32_t       refId = 0;  // a plugin's NPC or a spawn
		std::optional<Seat> seat;

		bool operator==(const NpcSeat&) const = default;
	};

	// The kind of menu a player is in (PlayerStatus::menu, protocol 48), for their stand-in in friends' games: the
	// Pip-Boy, which it raises, or another menu; either shows an icon over it. Only which kind, never what is in it.
	namespace MenuKind
	{
		inline constexpr std::uint8_t kNone = 0;
		inline constexpr std::uint8_t kPipboy = 1;
		inline constexpr std::uint8_t kPaused = 2;     // the pause menu, the console, sleeping or waiting, a level up
		inline constexpr std::uint8_t kLooting = 3;    // a container, a corpse, or trading
		inline constexpr std::uint8_t kTerminal = 4;   // a terminal
		inline constexpr std::uint8_t kCrafting = 5;   // a workbench, cooking, a power armor station, or building (workshop mode)
		inline constexpr std::uint8_t kTalking = 6;    // a conversation
		inline constexpr std::uint8_t kOther = 7;      // another menu that holds the player (a lock, a message box, the looks menu)
		inline constexpr std::uint8_t kMax = kOther;

		// The kind's name, as the logs and the developer HUD say it: "" for none, "unknown" past kMax.
		constexpr std::string_view Name(std::uint8_t a_kind)
		{
			constexpr std::array<std::string_view, kMax + 1> NAMES{ "", "pipboy", "paused", "looting", "terminal", "crafting", "talking", "other" };
			return a_kind <= kMax ? NAMES[a_kind] : std::string_view{ "unknown" };
		}
	}

	// playerId is ignored client -> server in all of these.
	inline constexpr std::uint8_t  NO_DIFFICULTY = 0xFF;
	inline constexpr std::uint8_t  MAX_DIFFICULTY = 6;
	inline constexpr std::uint16_t MAX_LEGENDARY_MULT = 10000;  // 10x, in thousandths: past any difficulty's

	struct PlayerStatus
	{
		std::uint32_t playerId = 0;
		std::uint32_t location = 0;  // BGSLocation form ID, or 0
		std::uint32_t cell = 0;      // interior cell form ID, or 0 when outside
		std::uint8_t  health = 0;    // percent of maximum; 0 = dead or downed
		std::uint16_t level = 0;
		bool          downed = false;  // knocked down, waiting for a friend to help them up
		bool          opening = false;  // still in the game's opening (before leaving Vault 111)
		bool          light = false;    // Pip-Boy light on
		bool          powerArmor = false;     // in power armor
		std::uint32_t powerArmorFrame = 0;   // base form of the frame they are in (0 = none): the hearer places one for the stand-in
		// The frame reference itself when every game has it (placed in the world by a plugin, such as the museum's suit
		// in Concord), 0 for one made in their game: the hearer hides its own copy of that frame while they wear theirs.
		// A spawn id (IsSpawnRef) for a friend's frame lent to them (FrameLending): the hearer hides its own of that
		// spawn, the owner's real frame or a copy of it, while they wear it.
		std::uint32_t powerArmorFrameRef = 0;
		// Climbing out of it now: powerArmor stays true until the game has let go of the frame, seconds after the climb out
		// begins, so a stand-in that waited for that would start its own climb out as theirs ends. Flag bit 128, which
		// older builds neither set nor read: they show the friend out once powerArmor goes, as before. Only with powerArmor.
		bool leavingArmor = false;
		// Out of power armor: the frame they got out of last, where it stands now (none while they are in one).
		std::optional<ParkedFrame> parked;
		// The furniture they are in or getting into (protocol 31); none while they stand, and in power armor.
		std::optional<Seat> seat;
		// The menu they are in (MenuKind; protocol 48).
		std::uint8_t menu = MenuKind::kNone;
		// They lend a frame they parked to a friend who asks (their bLendPowerArmor; protocol 55): the server passes on
		// a friend's kBorrowFrame to them only then.
		bool lends = false;
		// Their game's difficulty (RE::DifficultyLevel, 0 Very Easy to 6 Survival; NO_DIFFICULTY unknown) and the legendary
		// chance multiplier it gives, in thousandths (0 unknown; protocol 57): the session's legendary chance is made of
		// these (sLegendaryDifficulty, common/SessionLevel.h).
		std::uint8_t  difficulty = NO_DIFFICULTY;
		std::uint16_t legendaryMult = 0;
		// The NPC they are in a conversation with, as a claim names it (0: none; protocol 86). Only while the conversation
		// is theirs: one a friend owns first is ended in their game and never named (TalkOwner).
		std::uint32_t talkingTo = 0;

		bool operator==(const PlayerStatus&) const = default;
	};

	// What a player's game is loading (Loading::kind). A value a game doesn't know is still a load, named "a load".
	namespace LoadingKind
	{
		inline constexpr std::uint8_t kOther = 0;         // a move the game queued with no door and no marker (a console coc, a script's move)
		inline constexpr std::uint8_t kDoor = 1;          // a load door: the queued move names the door walked through
		inline constexpr std::uint8_t kFastTravel = 2;    // a fast travel: the queued move names a map marker
		inline constexpr std::uint8_t kSaveLoad = 3;      // a save being loaded
		inline constexpr std::uint8_t kMax = kSaveLoad;
	}

	// A player's game starts a load (0.33.0): its main thread is about to stop in the engine's move of the player (a load
	// door, a fast travel, a coc) or in a save's load, and it sends nothing until that is over. Said once, before the
	// stop, from the main thread; the network thread sends it while the game loads (NetClient, SteamClient). No message
	// says the load ended: the sender's next player state, numbered after lastSequence, does. kReportLoading: playerId is
	// ignored (the server puts the sender's). kPlayerLoading: whose game it is. Friends' games hold the NPCs that game
	// runs still instead of running them, and take its stand-in away at once (src/game/LoadingNotice.h). A game from
	// before 0.33.0 drops both types unread (neither its client's nor its server's dispatch has a case for them), and
	// never joins a 0.33.0 session anyway (common/VersionCheck.h). Trailing bytes are let be, for fields a later version adds.
	struct Loading
	{
		std::uint32_t playerId = 0;
		std::uint8_t  kind = LoadingKind::kOther;  // LoadingKind; a value past kMax (a later version's kind) is kept as it came
		std::uint32_t lastSequence = 0;            // PlayerState::sequence of the last state the sender sent before the load (0: none yet)

		bool operator==(const Loading&) const = default;
	};

	// Where a player sits in a vertibird (0.35.0), by the seat's own keyword (Fallout4.esm's p-AttachGunner, ...;
	// src/game/RideRules.h). kNone: they ride nothing.
	enum class RideSeat : std::uint8_t
	{
		kNone = 0,
		kGunner = 1,  // the door gun: every player's in their own game
		kPilot = 2,
		kCopilot = 3,
		kPassenger = 4,
		kSlot1 = 5,
		kSlot2 = 6,
	};
	inline constexpr std::uint8_t MAX_RIDE_SEAT = static_cast<std::uint8_t>(RideSeat::kSlot2);

	// What a player rides, said when it changes and kept by the server for who joins later (0.35.0). Two names for the bird,
	// each when there is one: the reference every game has or the spawn id their game shares it under, and the quest alias
	// that holds it, which in a friend's game holds that game's own bird of the same flight. No place in it: the seat says that,
	// and the friend's game puts their stand-in in the seat of its own bird.
	struct Ride
	{
		std::uint32_t playerId = 0;  // ignored client -> server; the server sets it
		RideSeat      seat = RideSeat::kNone;
		std::uint32_t vehicle = 0;
		std::uint32_t quest = 0;
		std::uint16_t alias = 0;

		bool operator==(const Ride&) const = default;

		// Riding nothing names nothing, and an alias is a plugin quest's.
		[[nodiscard]] bool Valid() const
		{
			if (static_cast<std::uint8_t>(seat) > MAX_RIDE_SEAT || (vehicle != 0 && !IsActorRef(vehicle)) || (quest != 0 && !IsShareableRef(quest)) || (quest == 0 && alias != 0)) {
				return false;
			}
			return seat != RideSeat::kNone || (vehicle == 0 && quest == 0);
		}
	};

	// Two players aboard one bird: the very same one, or each their own game's bird of one flight (the same quest alias). Each game
	// flies its own along the path in its own time, so their places can be thousands of units apart while each sees the other in the
	// seat beside them. For any rule that asks whether two players are beside each other, they are.
	constexpr bool RideTogether(const Ride& a_one, const Ride& a_other)
	{
		return a_one.seat != RideSeat::kNone && a_other.seat != RideSeat::kNone &&
		       ((a_one.vehicle != 0 && a_one.vehicle == a_other.vehicle) || (a_one.quest != 0 && a_one.quest == a_other.quest && a_one.alias == a_other.alias));
	}

	// The radio everyone hears together (kReportRadio, kRadio with the server's id; common/RadioRules.h, RadioBook.h): how a station is
	// in the sender's game, and from its leader what plays on it. A game reports when it starts or stops listening, at a pause, and
	// again every few seconds; the leader each item as well, and again when it is given the lead. The server tells everyone who leads
	// (playerId, 0: nobody) and what plays. That is a station's. A Pip-Boy's radio (kPipBoy) and a
	// holotape (kTape) are each player's own: nobody leads them, and the server passes each on under its player's name.
	struct RadioState
	{
		enum Kind : std::uint8_t
		{
			kStation = 0,
			kPipBoy = 1,  // a player's own radio: on, and its frequency
			kTape = 2,    // a holotape a player plays: source is its scene
		};

		enum Flags : std::uint8_t
		{
			kOn = 1,  // listening; a station of the server's: somebody leads. The Pip-Boy's radio is on, the holotape plays
			kPaused = 2,
			kYielded = 4,       // the leader's: it held its next item back, for the one who wishes to lead
			kYouLead = 8,       // the server's, to the leader
			kPleaseYield = 16,  // the server's, to the leader: when the station goes round (RadioRules::MayYield)
		};

		std::uint32_t playerId = 0;
		std::uint8_t  kind = kStation;
		std::uint8_t  flags = 0;
		std::uint16_t sequence = 0;  // the server's number of this lead; the leader's reports carry it back
		std::uint8_t  item = 0;      // the leader counts what it plays, so the same again is another
		std::uint32_t source = 0;    // the station: its transmitter reference
		std::uint32_t sound = 0;     // a song's sound descriptor, or
		std::uint32_t info = 0;      // a DJ's line: its info, response and voice type. Neither: nothing plays
		std::uint8_t  response = 0;
		std::uint32_t voiceType = 0;
		std::uint32_t positionMs = 0;
		std::uint32_t durationMs = 0;  // 0: not known yet
		float         frequency = 0.0f;

		void Silent()  // nothing plays
		{
			sound = info = voiceType = positionMs = durationMs = 0;
			response = 0;
		}

		bool operator==(const RadioState&) const = default;
	};

	inline constexpr std::uint32_t MAX_RADIO_MS = 30 * 60 * 1000;      // the longest song or line
	inline constexpr float         MAX_RADIO_FREQUENCY = 1000.0f;
	inline constexpr std::size_t   MAX_RADIO_STATIONS_PER_PLAYER = 16;  // heard at once in one game: the Pip-Boy's and every radio's around

	// ---- power armor lent between players (protocol 55) ----------------------------------------------

	// A frame one game made at runtime is shared as a spawn (FrameShare::SharesMade): its owner's game runs it, and every
	// other game places an empty copy of it. A friend borrows it by its spawn id: the owner's game sends the pieces and
	// the fusion core it holds (the kit), the friend's copy is filled with copies of them and the friend climbs in, the
	// owner's real frame is hidden meanwhile, and at the return it stands where the friend left it with the wear they put
	// on it. The server keeps the loans beside the spawns, never in the session file (src/game/FrameLoan.h has the rules).
	inline constexpr std::size_t MAX_LENT_ITEMS = 16;  // a frame holds seven pieces and a core; the rest is room for mods' extras

	// One item of a lent frame, as the owner's game has it (a DroppedItem without a place or a count: one of each).
	struct LentItem
	{
		std::uint8_t         slot = 0;           // the owner's number for it in this loan, below MAX_LENT_ITEMS: the return answers by it
		std::uint32_t        base = 0;           // a base form every game has (a piece's armor, the core's ammo)
		std::uint16_t        templateIndex = 0;  // the instance's template combination, as DroppedItem's
		std::vector<ItemMod> mods;
		float                health = -1.0f;     // 0..1: a piece's condition, the core's charge; -1: none
		std::string          name;               // a name the owner gave it; empty: the game's own
		bool                 core = false;       // the fusion core

		bool operator==(const LentItem&) const = default;
	};

	// Why a frame is not lent (FrameLending::refusal).
	enum class LoanRefusal : std::uint8_t
	{
		kNone = 0,
		kNotLending = 1,   // its owner does not lend (their bLendPowerArmor is off)
		kLent = 2,         // it is lent to someone else already, or the one who asked has another
		kUnavailable = 3,  // its owner's game can't lend it now: it is not theirs, someone is in it, or it is not parked
		kMax = kUnavailable,
	};

	// kBorrowFrame (playerId ignored), kLoanAsked (playerId: who asks).
	struct FrameBorrow
	{
		std::uint32_t playerId = 0;
		std::uint32_t spawnId = 0;  // the frame, by the spawn id its owner's game shares it under, or a placed one's reference

		bool operator==(const FrameBorrow&) const = default;
	};

	// kLendFrame (ownerId ignored: the server sets it), kFrameLent. With a refusal the kit is empty.
	struct FrameLending
	{
		std::uint32_t         ownerId = 0;
		std::uint32_t         borrowerId = 0;
		std::uint32_t         spawnId = 0;
		LoanRefusal           refusal = LoanRefusal::kNone;
		std::vector<LentItem> kit;

		bool operator==(const FrameLending&) const = default;
	};

	// What came back of one lent item (FrameReturn::items): its condition now, or that the friend's game found it no more.
	struct ReturnedItem
	{
		std::uint8_t slot = 0;      // LentItem::slot
		bool         found = false;
		float        health = -1.0f;  // 0..1, or -1: none (and always -1 when not found)

		bool operator==(const ReturnedItem&) const = default;
	};

	// kReturnFrame (borrowerId and ownerId ignored: the server sets them), kFrameReturned. ended: the loan ended without
	// a return (the borrower left or loaded a save, the owner's spawn of the frame ended), and the rest is empty: the
	// owner's frame is shown again where it stood, as it was lent. Else the place is where the frame stands now in the
	// borrower's game, or none (cell and worldspace both 0) when that game can't name it: the owner's game then puts it
	// back where it was lent from.
	struct FrameReturn
	{
		std::uint32_t             borrowerId = 0;
		std::uint32_t             ownerId = 0;
		std::uint32_t             spawnId = 0;
		bool                      ended = false;
		std::uint32_t             cell = 0;        // interior cell form ID, or 0
		std::uint32_t             worldspace = 0;  // worldspace form ID, or 0
		float                     x = 0, y = 0, z = 0;
		float                     heading = 0;     // radians
		std::vector<ReturnedItem> items;

		bool operator==(const FrameReturn&) const = default;
	};

	// The pieces on a power armor frame a game made at runtime and shares as a spawn (0.33.0, src/game/FrameKit.h). Up to
	// 0.32 every copy of such a frame was placed empty. A frame's pieces stay each player's own loot (LootScope), and a
	// spawn names only the frame's base, so the host's new frame stood bare in a friend's game until a stand-in climbed in.
	// Now the owner's game sends what its frame holds (its pieces and core, as a loan's kit) once the spawn is granted, and
	// again whenever that changes. Every other game puts copies of the pieces on its copy, never the core. The copies only
	// show the suit. A copy of a friend's frame keeps our player out, its Transfer too (FriendFrame), so none of it can be
	// taken. kReportFrameKit has playerId ignored (the server puts the sender's), and only the spawn's owner's word counts.
	// kFrameKit names whose frame it is. The server keeps the latest kit with its spawn and tells it to a joiner after the
	// spawn. Slots are numbered as a loan's (each once, below MAX_LENT_ITEMS) and mean nothing more here. Trailing bytes
	// are let be, for fields a later version adds.
	// 0.46.0: also of a frame a plugin placed, by its own id, from the game that runs it (its word alone, and only while it
	// runs it). Every other game draws the pieces on its own reference and leaves what that holds alone (src/game/SuitBook.h).
	struct FrameKit
	{
		std::uint32_t         playerId = 0;
		std::uint32_t         spawnId = 0;  // or the placed frame's reference
		std::vector<LentItem> kit;
		// 0.47.0, for a placed frame alone (0 for a spawn, which names its base itself): the frame's base, so a game that has not
		// loaded the frame's cell knows what to place the suit from.
		std::uint32_t         base = 0;
		// Its player is in it and its pieces are on them: whose suit it is, with the kit left unsaid (empty).
		bool                  worn = false;
		// Nobody's suit: an NPC got out of it there (a raider walked off in it) and no player ever used it (FrameUseBook::Left).
		// The host's game's word alone, from what it saw; the others' own untouched frame goes there. The kit is empty.
		std::optional<FrameUseBook::Place> left;
		// ... and that word is over: a player used the frame. The server's to say.
		bool                  leftOver = false;

		bool operator==(const FrameKit&) const = default;
	};

	// The power armor frames plugins placed that the sender's player used (common/FrameUseBook.h). Live: they got in or out, or put
	// a piece on, just now: the server notes them as its last user at its own time, and their game takes the frame over as a
	// claim would. Not live: every such frame their save holds as their own suit, told once after a join and after each load,
	// also with none (the server judges friends' lists only once it has the host's): the frame goes to them only if the
	// session doesn't know of a later user. Answered with kActorOwners. Up to 0.46.0 a game claimed the last suit its save knew.
	inline constexpr std::size_t MAX_FRAME_USES = 256;  // as many suits as a game keeps for its player (src/game/SuitBook.h)

	struct FrameUse
	{
		std::uint32_t frame = 0;   // the placed reference
		std::uint32_t base = 0;    // its furniture
		std::uint64_t usedAt = 0;  // UTC seconds by the sender's clock, or 0: not known (and always 0 when live)

		bool operator==(const FrameUse&) const = default;
	};

	struct FrameUses
	{
		bool                  live = false;
		std::vector<FrameUse> uses;  // each frame once

		bool operator==(const FrameUses&) const = default;
	};

	// playerId: whose clock it is (ignored client -> server).
	struct WorldTime
	{
		std::uint32_t playerId = 0;
		float         gameHour = 0.0f;    // 0..24
		float         daysPassed = 0.0f;  // GameDaysPassed: tells a long sleep from a short one
		std::uint32_t worldspace = 0;     // where the weather applies (0 = inside)
		std::uint32_t weather = 0;        // TESWeather form ID, or 0
		// The weather change under way in the sender's sky (Sky::lastWeather, currentWeatherPct): from `outgoing` to
		// `weather`, `transition` of the way there. Outgoing 0 and transition 1: none. Not in the session file
		// (EncodeKeptWorldTime): a saved session starts with none.
		std::uint32_t outgoing = 0;
		float         transition = 1.0f;  // 0..1
		// Where the weather applies within the worldspace: the weather region of the sender's cell (TESRegion form ID, 0 =
		// none could be read) and where it stands (x, y), for a follower to tell whether its own weather region is the
		// sender's (WeatherFollow::Range). Not in the session file either.
		std::uint32_t region = 0;
		float         x = 0.0f;
		float         y = 0.0f;
	};

	// What a ping points at (Ping::kind).
	enum class PingKind : std::uint8_t
	{
		kSpot = 0,    // a place: the surface under the crosshair, or where the sender stands ("over here")
		kActor = 1,   // an NPC or a creature
		kItem = 2,    // something lying in the world (a weapon, a Stimpak, ammo, junk)
		kPlayer = 3,  // a friend (their stand-in in the sender's game)
	};

	// A ping's name on the wire: what the sender's game calls the target ("Raider"), for a game with no copy of it.
	inline constexpr std::size_t MAX_PING_NAME_LENGTH = 64;

	// How often the server passes on a player's pings, by when they arrive, after PING_SERVER_BURST at once. More often than
	// a game sends them (PingRules::MIN_GAP, 1 s): pings a second apart reach the server a little sooner or later than that
	// with the network's jitter, and one dropped here would show on the pinger's own screen and on no friend's.
	inline constexpr auto PING_SERVER_GAP = std::chrono::milliseconds{ 800 };

	// A ping: "look at this". playerId: who pinged (ignored client -> server). The spot is where the target was in the
	// sender's game, inside (cell) or outside (worldspace). target: for kActor the id the session knows the NPC by
	// (NpcSync::SessionId: a plugin's reference, or a spawn id; 0 for one the session does not share), for kItem its
	// reference (0 for one made at runtime, which is another reference in every game), for kPlayer the friend's player
	// id, 0 for a spot. base: the target's base form (0 for a spot or a friend). name: what the sender's game called it
	// ("" for a spot).
	struct Ping
	{
		std::uint32_t playerId = 0;
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		float         x = 0, y = 0, z = 0;
		PingKind      kind = PingKind::kSpot;
		std::uint32_t target = 0;
		std::uint32_t base = 0;
		std::string   name;
	};

	// How many pings the server passes on at once, and how many of their words (PingWord), each then one per
	// PING_SERVER_GAP and two per PING_SERVER_GAP: a ping has two at most, its meaning and its end.
	inline constexpr int PING_SERVER_BURST = 2;
	inline constexpr int PING_WORD_BURST = 4;

	struct GroupPoint
	{
		float x = 0, y = 0, z = 0;

		bool operator==(const GroupPoint&) const = default;
	};

	// The whole group down (the server's book: common/GroupBook.h). kOffer, from a game whose player is down: the interior
	// cell or the worldspace they lie in, where in it, and the last safe spot there its game knows (spot; at and heading),
	// which may be on this side of something that shut behind them (shut). Said again when it changes. kStart, from the server
	// to one player: start again at that spot, or, with none, get up where you lie. A place the reader lacks reads 0 and 0.
	struct GroupDown
	{
		enum Kind : std::uint8_t
		{
			kOffer = 0,
			kStart = 1,
		};
		std::uint8_t  kind = kOffer;
		std::uint32_t number = 0;  // which of its downs, by the player's own game; a start says the offer's again
		std::uint32_t cell = 0;
		std::uint32_t worldspace = 0;
		GroupPoint    lies;
		bool          spot = false;
		bool          shut = false;
		GroupPoint    at;
		float         heading = 0;

		[[nodiscard]] bool IsFinite() const
		{
			return InWorld(lies.x) && InWorld(lies.y) && InWorld(lies.z) && InWorld(at.x) && InWorld(at.y) && InWorld(at.z) && std::isfinite(heading);
		}

		bool operator==(const GroupDown&) const = default;
	};

	// High fives, hugs and holding hands (common/TogetherBook.h, src/game/TogetherRules.h).
	enum class TogetherKind : std::uint8_t
	{
		kNone = 0,
		kHighFive = 1,
		kHug = 2,
		kHands = 3,
	};
	enum class TogetherWord : std::uint8_t
	{
		// from a game
		kAsk = 1,
		kYes = 2,
		kNo = 3,  // and from the server: the friend said no
		kStop = 4,
		// from the server
		kAsked = 5,     // the friend asks
		kBegun = 6,     // to both
		kOver = 7,      // the one of that number, begun or only asked for
		kNoAnswer = 8,  // the asker's ask ran out
		kCant = 9,      // the asker's ask can't be: too far, one of the two is down or in one already, asked again too soon
	};
	inline constexpr auto  TOGETHER_ASK_LASTS = std::chrono::seconds{ 10 };
	inline constexpr auto  TOGETHER_ASK_AGAIN = std::chrono::seconds{ 10 };  // the same friend, after their no or an ask they didn't answer
	inline constexpr auto  HIGH_FIVE_LASTS = std::chrono::seconds{ 3 };
	inline constexpr float TOGETHER_REACH = 200.0f;  // how near the two are for one to begin
	inline constexpr float TOGETHER_APART = 300.0f;  // farther than this ends it
	inline constexpr float HANDS_APART = 250.0f;     // and this, holding hands
	inline constexpr int   TOGETHER_ASK_BURST = 4;   // a player's asks at once, then one every two seconds. No other word has a limit.
	struct Together
	{
		TogetherWord  word = TogetherWord::kStop;
		TogetherKind  kind = TogetherKind::kNone;
		std::uint32_t playerId = 0;  // the friend: whom, or from the server who
		std::uint32_t number = 0;    // the server's number for the ask and what it begins; in a stop 0: whatever the sender is in or asked for
		std::uint32_t ask = 0;       // the asker's own number for their ask, back to them alone (0: none)

		bool operator==(const Together&) const = default;
	};

	// A line of text chat (common/ChatRules.h). playerId: who wrote it (ignored client -> server: always the sender's). The
	// text is what someone else typed: whoever takes it cleans it (ChatRules::Cleaned) before showing or passing it on, and
	// never writes it to a log.
	inline constexpr std::size_t MAX_CHAT_LENGTH = 800;  // in bytes: 200 characters of UTF-8, up to four each
	struct Chat
	{
		std::uint32_t playerId = 0;
		std::string   text;

		bool operator==(const Chat&) const = default;
	};

	// A word about a player's last ping: what it means (PingGestures::Meaning by its number; one this version doesn't know
	// reads as "look here"), or that it is gone. playerId: whose word it is, and ping (ignored client -> server: always the
	// sender's). about: 0, or whose ping the word answers instead: then it is ON_MY_WAY, which is said of no other.
	struct PingWord
	{
		static constexpr std::uint8_t GONE = 255;
		static constexpr std::uint8_t ON_MY_WAY = 254;

		std::uint32_t playerId = 0;
		std::uint8_t  word = 0;
		std::uint32_t about = 0;

		friend bool operator==(const PingWord&, const PingWord&) = default;
	};

	// The piece a player holds in workshop mode, not built yet: what the others show a see-through copy of (the rules:
	// src/game/PlacingRules.h). base 0: they hold none any more, and the rest is nothing. The server keeps no piece, only
	// whether a player shows one, so that it can say the end of it when they leave. Moves go unreliable, so each word has a
	// number, and one that isn't newer is dropped.
	struct Placing
	{
		std::uint32_t        playerId = 0;  // whose (set by the server)
		std::uint32_t        sequence = 0;
		std::uint32_t        base = 0;
		std::uint32_t        cell = 0;  // interior cell, or 0 outside
		std::uint32_t        worldspace = 0;
		std::array<float, 3> position{};
		std::array<float, 3> rotation{};
		float                scale = 1.0f;
		bool                 canPlace = false;  // it could be put down where it is

		friend bool operator==(const Placing&, const Placing&) = default;
	};

	// How many words of a held piece the server passes on at once, and a second after that (a game sends ten at most).
	inline constexpr int PLACING_BURST = 15;
	inline constexpr int PLACING_PER_SECOND = 12;

	// Whether a number that counts up, and may wrap, is past another.
	[[nodiscard]] constexpr bool IsNewerSequence(std::uint32_t a_sequence, std::uint32_t a_than)
	{
		return static_cast<std::int32_t>(a_sequence - a_than) > 0;
	}

	// A held piece as a word may name it: a plugin's object, in one space (an interior or a worldspace), with a place, angles
	// and a scale that SaneTransform takes.
	[[nodiscard]] inline bool IsSanePlacing(const Placing& a_msg)
	{
		WorkshopItem item;
		std::ranges::copy(a_msg.position, item.position);
		std::ranges::copy(a_msg.rotation, item.rotation);
		item.scale = a_msg.scale;
		return IsShareableRef(a_msg.base) && (a_msg.cell == 0) != (a_msg.worldspace == 0) && SaneTransform(item);
	}

	// The vehicle of a mod that a player drives, or where it stands since they got out: what the others show a copy of (the rules:
	// src/game/VehicleRules.h). base 0: there is none any more, and the rest is nothing. While they drive, their states say where it
	// is (VehiclePose), so it has no place here. Said on each change and every 2 s, reliably. The server keeps the newest for whoever
	// joins. Never the reference: most are made as the game runs, and its number means nothing in another game.
	struct Vehicle
	{
		std::uint32_t        playerId = 0;  // whose (set by the server)
		std::uint32_t        sequence = 0;
		std::uint32_t        base = 0;  // furniture of a plugin
		bool                 driving = false;
		std::uint32_t        cell = 0;  // parked: its interior cell, or 0 outside
		std::uint32_t        worldspace = 0;
		std::array<float, 3> position{};
		std::array<float, 3> rotation{};
		// Driving, once they sit still in it: where their hips are from their own place (right, ahead, up as they face). Each
		// seat has a pose of its own, and the others' games play another one, so they put it where this says.
		std::optional<std::array<float, 3>> hips;

		static constexpr float MAX_HIPS = 256.0f;

		friend bool operator==(const Vehicle&, const Vehicle&) = default;
	};

	// How many words of a vehicle the server passes on at once, and a second after that (a game sends four at most).
	inline constexpr int VEHICLE_BURST = 10;
	inline constexpr int VEHICLE_PER_SECOND = 5;
	// One not said again for this long is not told to a joiner: the others show it no more either.
	inline constexpr std::chrono::seconds VEHICLE_SILENCE{ 5 };

	[[nodiscard]] inline bool IsSaneVehicle(const Vehicle& a_msg)
	{
		if (a_msg.base == 0) {
			return true;
		}
		if (!IsShareableRef(a_msg.base)) {
			return false;
		}
		if (a_msg.hips && !(a_msg.driving && std::ranges::all_of(*a_msg.hips, [](float a_v) { return std::isfinite(a_v) && std::abs(a_v) <= Vehicle::MAX_HIPS; }))) {
			return false;
		}
		return a_msg.driving || ((a_msg.cell == 0) != (a_msg.worldspace == 0) && std::ranges::all_of(a_msg.position, [](float a_v) { return InWorld(a_v); }) &&
		                            VehiclePose{ .rotation = a_msg.rotation }.Valid());
	}

	// A line of dialogue. speaker: the NPC who said it (a plugin's reference, or the spawn id of an NPC the sender's game
	// made and shares: IsActorRef), or 0 for the player (playerId) themselves.
	// playerId is ignored client -> server. info and response name the recorded line (its voice file)
	// and voiceType the voice it is said in: the hearer plays that file at its copy of the speaker. All
	// three are 0 when the speaker's game couldn't place the line; it is then shown as text only.
	struct Line
	{
		std::uint32_t playerId = 0;
		std::uint32_t speaker = 0;
		std::string   text;
		std::uint32_t info = 0;       // the TOPIC_INFO the line is from
		std::uint8_t  response = 0;   // its response number, 1 and up (the "_1" of the voice file)
		std::uint32_t voiceType = 0;  // the speaker's voice type (for a player, the male or female player voice)
	};

	struct Heartbeat
	{
		std::uint32_t token = 0;
	};

	inline constexpr float MAX_XP_SHARE = 10000.0f;

	struct XpGain
	{
		std::uint32_t playerId = 0;
		float         xp = 0.0f;
	};

	inline constexpr std::size_t MAX_VOICE_BYTES = 4000;
	inline constexpr std::size_t MAX_MARKERS_PER_PACKET = 200;
	inline constexpr std::size_t MAX_SESSION_MARKERS = 8192;
	// New places one joiner's game may add to the session in a server's run, kept across rejoins (the host's game has no
	// limit): more than any load order's places, a quarter of the session's room, so one player can't fill it for the
	// others.
	inline constexpr std::size_t MAX_MARKERS_PER_PLAYER = MAX_SESSION_MARKERS / 4;

	struct MapMarker
	{
		std::uint32_t refId = 0;
		std::uint8_t  flags = 0;  // 1 = on the map, 2 = discovered (fast travel)
	};

	// playerId is ignored client -> server.
	struct MarkersFound
	{
		std::uint32_t          playerId = 0;
		std::vector<MapMarker> markers;
	};

	// Compressed voice as Steam produces it. playerId is ignored client -> server.
	struct VoiceData
	{
		std::uint32_t             playerId = 0;
		std::vector<std::uint8_t> data;
	};

	// Friends' logs in one bug report (common/ReportBook.h has the server's rules, src/ReportShare.h the games').
	inline constexpr std::size_t MAX_REPORT_BYTES = 2 * 1024 * 1024;  // one player's report
	inline constexpr std::size_t MAX_REPORT_PIECE = 8 * 1024;         // every piece but the last is this long

	struct ReportAsk
	{};

	struct ReportAsked
	{
		std::uint32_t ask = 0;       // the server's number for it, from 1
		std::uint32_t playerId = 0;  // who asks
		bool          asked = false;  // this player is asked for theirs (false: only the moment, for the log)
	};

	enum class ReportWord : std::uint8_t
	{
		// A player's game, and passed on to the asker:
		kYes,      // sends it, `size` bytes, when it is their turn
		kNo,
		kCant,     // it could not be written there
		kStopped,  // it goes no further: they stopped it, left, broke the rules, or (to the sender) the asker left
		// The server's own:
		kAsked,     // to the asker: this player was asked
		kBegin,     // it is this player's turn to send
		kNoAnswer,  // the question lapsed
		kRefused,   // to the asker: nobody is asked now (another ask is open, or theirs came too soon)
	};
	inline constexpr std::uint8_t REPORT_WORDS_FROM_PLAYERS = 4;
	inline constexpr std::uint8_t REPORT_WORDS = 8;

	struct ReportAnswer
	{
		std::uint32_t ask = 0;       // 0 with kRefused alone
		std::uint32_t playerId = 0;  // whose report it is about (from a player: ignored, the server names them)
		ReportWord    word = ReportWord::kNo;
		std::uint32_t size = 0;      // with kYes alone
	};

	struct ReportPiece
	{
		std::uint32_t             ask = 0;
		std::uint32_t             playerId = 0;  // whose report (from a player: ignored, the server names them)
		std::uint32_t             offset = 0;
		std::vector<std::uint8_t> data;
	};

	// kRevive: playerId is the downed player. kRevived: playerId is the helper.
	struct Revive
	{
		std::uint32_t playerId = 0;
	};

	// playerId is ignored client -> server.
	struct QuestDone
	{
		std::uint32_t playerId = 0;
		std::uint32_t quest = 0;
	};

	// A global the sender's game had a value for when it reached a stage, carried with the stage (QuestStage::globals): the
	// receiving game writes it just before it sets the stage, so a script that reads it there decides as it did for the
	// sender (Nuka-World's gang choice; src/game/StageRules.h CARRIES says which stages carry which).
	struct StageGlobal
	{
		std::uint32_t global = 0;
		float         value = 0.0f;

		bool operator==(const StageGlobal&) const = default;
	};

	// Globals one stage may carry (StageRules::CARRIES's longest row is six).
	inline constexpr std::size_t MAX_STAGE_GLOBALS = 8;

	// playerId is ignored client -> server (the server stamps who reported it), and not kept in a WorldState. But for one value:
	// a stage the sender's game did some time ago, told now (the host's catch-up, a quest's early stages), is reported with
	// QUEST_STAGE_EARLIER, and relayed with playerId 0. The others' games take it as caught up from the session, not as just
	// done by a friend. New in 0.35.0. A game or server from before it never plays with one that has it (common/VersionCheck.h).
	inline constexpr std::uint32_t QUEST_STAGE_EARLIER = 0xFFFFFFFF;
	struct QuestStage
	{
		std::uint32_t            quest = 0;
		std::uint16_t            stage = 0;
		std::uint32_t            playerId = 0;
		std::vector<StageGlobal> globals;  // the sender's values of the globals the stage carries (protocol 70), if any

		bool operator==(const QuestStage&) const = default;
	};

	// A radiant quest's alias and what fills it in the sender's game (RadiantRules): a reference (a plugin's, or a
	// spawn id for an NPC a game made at runtime that the session shares, RADIANT_UNSHARED_REF for one it doesn't, or
	// PLAYER_REF_ID for a player, the sender's or a friend's stand-in there, which each game reads as its own player: a
	// death's killer) or a location; 0 when it is empty.
	struct RadiantFill
	{
		std::uint32_t alias = 0;  // BGSBaseAlias::aliasID
		std::uint8_t  kind = 0;   // 0 a reference, 1 a location
		std::uint32_t form = 0;

		bool operator==(const RadiantFill&) const = default;
	};

	// A radiant's reference that the sender's game made at runtime and the session doesn't share (a settler): the same in
	// no other game. Not a spawn id (IsSpawnRef).
	inline constexpr std::uint32_t RADIANT_UNSHARED_REF = 0xFF000000;

	inline constexpr std::size_t MAX_RADIANT_FILLS = 128;  // Fallout4.esm's radiants have at most 60 aliases
	inline constexpr std::size_t MAX_RADIANT_STAGES = 64;  // and at most 20 stages

	// A radiant quest started in the sender's game (kReportRadiantStart, kRadiantStarted): the friends' games start
	// the same quest with the same fills. One run of it is told apart by its origin's player id and a serial number
	// that game picks (a radiant runs again and again). stages: those done already, ascending. playerId, client ->
	// server: 0 for the sender's own run (the server stamps them, who is the origin), or a player who has left, whose run
	// the sender's game holds and sends for them (taken only for a run the server has passed on: RadiantRuns.h). intro: how the job was given in the owner's
	// game (RADIANT_INTRO_*: what a Minutemen settlement job's script keeps from its story event; 0 for every other
	// quest, and until that script's handler has run: the run is sent again then).
	inline constexpr std::uint8_t RADIANT_INTRO_PRESTON = 1;  // Preston offers the job (MinRecruitQuestScript.PrestonIntroOn)
	inline constexpr std::uint8_t RADIANT_INTRO_RADIO = 2;    // Radio Freedom sends the player (RadioIntroOn)
	inline constexpr std::uint8_t RADIANT_INTRO_MASK = RADIANT_INTRO_PRESTON | RADIANT_INTRO_RADIO;
	inline constexpr std::uint8_t RADIANT_FRESH = 0x80;  // in the same byte on the wire: RadiantStart::fresh

	struct RadiantStart
	{
		std::uint32_t              playerId = 0;
		std::uint32_t              quest = 0;
		std::uint32_t              serial = 0;
		std::vector<RadiantFill>   fills;
		std::vector<std::uint16_t> stages;
		std::uint8_t               intro = 0;
		bool                       fresh = false;  // its game saw it start: a new run for sure, not one taken up again after a load

		bool operator==(const RadiantStart&) const = default;
	};

	// A stage of a shared radiant's run, whoever's game did it: origin and serial name the run (RadiantStart).
	// playerId is ignored client -> server.
	struct RadiantStage
	{
		std::uint32_t playerId = 0;
		std::uint32_t quest = 0;
		std::uint32_t origin = 0;
		std::uint32_t serial = 0;
		std::uint16_t stage = 0;

		bool operator==(const RadiantStage&) const = default;
	};

	// Everything that happened this session, sent on join and after loading a save. Large states
	// are split over several packets; each is applied on top of the previous ones.
	// A settler who died in raids, and whose (common/RaidBook.h): dead in those players' worlds, never told to them again, and in
	// everybody else's alive and out of sight for the session.
	struct RaidDead
	{
		std::uint32_t              settler = 0;
		std::vector<std::uint32_t> raiders;  // 1 to MAX_RAIDERS, ascending, each once

		bool operator==(const RaidDead&) const = default;
	};

	struct WorldState
	{
		std::vector<std::uint32_t>    deadActors;
		std::uint32_t                       containerFirstIndex = 0;  // session index of containerChanges[0]
		std::vector<IndexedContainerChange> containerChanges;  // in order (the index isn't sent)
		std::vector<std::uint32_t>    pickedUp;
		std::vector<RefState>         refStates;  // latest per reference
		std::vector<QuestStage>       questStages;  // in order
		// The player who picked up each of pickedUp (same order; 0: not known), in the server's session file alone
		// (EncodeKeptWorldState), never on the wire: empty in every WorldState a game gets.
		std::vector<std::uint32_t>    pickers;
		// Who died in raids: on the wire alone, the session file has a list of its own (layout 65). Never among deadActors.
		std::vector<RaidDead>         raidDead;
	};

	inline constexpr std::size_t MAX_WORLD_STATE_ACTORS = 60000;
	// Entries per list in one WorldState packet (keeps packets well under transport limits).
	inline constexpr std::size_t WORLD_STATE_CHUNK = 4000;

	struct RemoteState
	{
		std::uint32_t playerId = 0;
		PlayerState   state;
	};

	struct PlayerStates
	{
		std::uint32_t            serverTick = 0;
		std::vector<RemoteState> players;
	};

	// ---- serialization -------------------------------------------------------------

	// The longest start of a_text that is at most a_maxBytes long and doesn't end inside a UTF-8 character: a cut name
	// loses its last character whole, never leaving half of one (which the game would show as junk).
	[[nodiscard]] inline std::string_view Utf8Prefix(std::string_view a_text, std::size_t a_maxBytes)
	{
		if (a_text.size() <= a_maxBytes) {
			return a_text;
		}
		std::size_t length = a_maxBytes;
		// Back off continuation bytes (10xxxxxx) to the start of the character cut through, at most three.
		for (int i = 0; i < 3 && length > 0 && (static_cast<unsigned char>(a_text[length]) & 0xC0) == 0x80; ++i) {
			--length;
		}
		return a_text.substr(0, length);
	}

	// Takes the control characters out of a_text, as every string read off the wire has lost them (Reader::Str).
	inline void DropControls(std::string& a_text)
	{
		std::erase_if(a_text, [](const unsigned char c) { return c < 0x20 || c == 0x7F; });
	}

	// a_text as another game reads it once we have sent it (Writer::Str cuts it, then Reader::Str drops its control characters).
	[[nodiscard]] inline std::string AsRead(std::string_view a_text, std::size_t a_maxLength)
	{
		std::string out{ Utf8Prefix(a_text, a_maxLength) };
		DropControls(out);
		return out;
	}

	class Writer
	{
	public:
		explicit Writer(MessageType a_type)
		{
			const auto type = static_cast<std::uint16_t>(a_type);
			if (type < LONG_TYPE) {
				U8(static_cast<std::uint8_t>(type));
			} else {
				U8(LONG_TYPE);
				U16(type);  // 255 itself is no type: no reader takes it
			}
		}

		void U8(std::uint8_t a_value) { buffer.push_back(a_value); }
		void U16(std::uint16_t a_value) { Raw(&a_value, sizeof(a_value)); }
		void U32(std::uint32_t a_value) { Raw(&a_value, sizeof(a_value)); }
		void U64(std::uint64_t a_value) { Raw(&a_value, sizeof(a_value)); }
		void F32(float a_value) { Raw(&a_value, sizeof(a_value)); }

		// Cut short at a whole character (Utf8Prefix).
		void Str(std::string_view a_value, std::size_t a_maxLength)
		{
			const auto length = Utf8Prefix(a_value, (std::min<std::size_t>)(a_maxLength, 255)).size();
			U8(static_cast<std::uint8_t>(length));
			Raw(a_value.data(), length);
		}

		// A string longer than Str's 255 bytes may be (a plugin's file name): a U16 length, then the bytes.
		void LongStr(std::string_view a_value, std::size_t a_maxLength)
		{
			const auto length = Utf8Prefix(a_value, (std::min<std::size_t>)(a_maxLength, 0xFFFF)).size();
			U16(static_cast<std::uint16_t>(length));
			Raw(a_value.data(), length);
		}

		// A length-prefixed byte string (at most 65535 bytes).
		void Bytes(std::span<const std::uint8_t> a_value)
		{
			const auto length = (std::min<std::size_t>)(a_value.size(), 0xFFFF);
			U16(static_cast<std::uint16_t>(length));
			Raw(a_value.data(), length);
		}

		[[nodiscard]] const std::vector<std::uint8_t>& Data() const { return buffer; }

	private:
		void Raw(const void* a_data, std::size_t a_size)
		{
			const auto bytes = static_cast<const std::uint8_t*>(a_data);
			buffer.insert(buffer.end(), bytes, bytes + a_size);
		}

		std::vector<std::uint8_t> buffer;
	};

	// Reads values from a packet. Any read past the end sets the failed flag and
	// returns zero, so decoders can read everything and check Ok() once at the end.
	class Reader
	{
	public:
		explicit Reader(std::span<const std::uint8_t> a_data) :
			data(a_data)
		{}

		// The type a packet begins with. After LONG_TYPE only one of FIRST_LONG_TYPE and up counts: a lower one has its own byte.
		MessageType Type()
		{
			std::uint16_t type = U8();
			if (type == LONG_TYPE) {
				type = U16();
				failed = failed || type < FIRST_LONG_TYPE;
			}
			return failed ? MessageType{} : static_cast<MessageType>(type);
		}

		std::uint8_t  U8() { return Read<std::uint8_t>(); }
		std::uint16_t U16() { return Read<std::uint16_t>(); }
		std::uint32_t U32() { return Read<std::uint32_t>(); }
		std::uint64_t U64() { return Read<std::uint64_t>(); }
		float         F32() { return Read<float>(); }

		std::string Str(std::size_t a_maxLength)
		{
			const auto length = U8();
			if (length > a_maxLength || offset + length > data.size()) {
				failed = true;
				return {};
			}
			std::string out(reinterpret_cast<const char*>(data.data() + offset), length);
			offset += length;
			// Every string on the wire is text someone reads (a name, a reason, a line): control
			// characters are dropped here, before any of it reaches a HUD, a log or a status line.
			DropControls(out);
			return out;
		}

		// Writer::LongStr's string, its control characters dropped as Str's are.
		std::string LongStr(std::size_t a_maxLength)
		{
			const auto length = U16();
			if (failed || length > a_maxLength || offset + length > data.size()) {
				failed = true;
				return {};
			}
			std::string out(reinterpret_cast<const char*>(data.data() + offset), length);
			offset += length;
			DropControls(out);
			return out;
		}

		std::vector<std::uint8_t> Bytes(std::size_t a_maxLength)
		{
			const auto length = U16();
			if (failed || length > a_maxLength || offset + length > data.size()) {
				failed = true;
				return {};
			}
			std::vector<std::uint8_t> out(data.begin() + offset, data.begin() + offset + length);
			offset += length;
			return out;
		}

		[[nodiscard]] bool Ok() const { return !failed; }
		// Everything read, and all of it there: a read that ran past the end leaves the offset short of it, except one
		// that began exactly at the end, which read nothing and must not pass as the end reached.
		[[nodiscard]] bool AtEnd() const { return !failed && offset == data.size(); }

	private:
		template <class T>
		T Read()
		{
			if (failed || offset + sizeof(T) > data.size()) {
				failed = true;
				return T{};
			}
			T value;
			std::memcpy(&value, data.data() + offset, sizeof(T));
			offset += sizeof(T);
			return value;
		}

		std::span<const std::uint8_t> data;
		std::size_t                   offset = 0;
		bool                          failed = false;
	};

	// The type of a packet, or none if it doesn't begin with one. Whoever asks turns away a type they don't know.
	inline std::optional<MessageType> PeekType(std::span<const std::uint8_t> a_data)
	{
		Reader     r{ a_data };
		const auto type = r.Type();
		return r.Ok() ? std::optional{ type } : std::nullopt;
	}

	// Each Encode returns a complete packet; each Decode expects one (including the type byte)
	// and returns nullopt if it is malformed.

	inline void WriteState(Writer& a_writer, const PlayerState& a_state)
	{
		a_writer.U32(a_state.sequence);
		a_writer.U32(a_state.cell);
		a_writer.U32(a_state.worldspace);
		a_writer.F32(a_state.x);
		a_writer.F32(a_state.y);
		a_writer.F32(a_state.z);
		a_writer.F32(a_state.heading);
		a_writer.F32(a_state.speed);
		a_writer.U16(a_state.moveMode);
		a_writer.U8(a_state.flags);
		a_writer.U32(a_state.sentMs);
		a_writer.U8(a_state.direction);
		a_writer.U8(static_cast<std::uint8_t>(a_state.pitch));
		a_writer.U32(a_state.platform);
		if (a_state.platform != 0) {
			a_writer.Str(a_state.platformNode, PlayerState::MAX_PLATFORM_NODE);
			a_writer.F32(a_state.px);
			a_writer.F32(a_state.py);
			a_writer.F32(a_state.pz);
		}
		a_writer.U8(a_state.vehicle ? 1 : a_state.ride ? (a_state.ride->seat != 0 ? 3 : 2) : 0);
		if (a_state.vehicle) {
			for (const auto* values : { &a_state.vehicle->offset, &a_state.vehicle->rotation }) {
				for (const auto v : *values) {
					a_writer.F32(v);
				}
			}
		} else if (a_state.ride) {
			a_writer.U32(a_state.ride->driver);
			for (const auto v : a_state.ride->at) {
				a_writer.F32(v);
			}
			if (a_state.ride->seat != 0) {
				a_writer.U8(a_state.ride->seat);
				a_writer.F32(a_state.ride->facing);
			}
		}
	}

	inline PlayerState ReadState(Reader& a_reader)
	{
		PlayerState state;
		state.sequence = a_reader.U32();
		state.cell = a_reader.U32();
		state.worldspace = a_reader.U32();
		state.x = a_reader.F32();
		state.y = a_reader.F32();
		state.z = a_reader.F32();
		state.heading = a_reader.F32();
		state.speed = a_reader.F32();
		state.moveMode = a_reader.U16();
		state.flags = a_reader.U8();
		state.sentMs = a_reader.U32();
		state.direction = a_reader.U8();
		state.pitch = static_cast<std::int8_t>(a_reader.U8());
		state.platform = a_reader.U32();
		if (state.platform != 0) {
			state.platformNode = a_reader.Str(PlayerState::MAX_PLATFORM_NODE);
			state.px = a_reader.F32();
			state.py = a_reader.F32();
			state.pz = a_reader.F32();
		}
		if (const auto what = a_reader.U8(); what == 2 || what == 3) {
			auto& ride = state.ride.emplace();
			ride.driver = a_reader.U32();
			for (auto& v : ride.at) {
				v = a_reader.F32();
			}
			if (what == 3) {
				ride.seat = a_reader.U8();
				ride.facing = a_reader.F32();
			}
		} else if (what != 0) {
			auto& vehicle = state.vehicle.emplace();
			for (auto* values : { &vehicle.offset, &vehicle.rotation }) {
				for (auto& v : *values) {
					v = a_reader.F32();
				}
			}
		}
		return state;
	}

	// A list of plugins: a U16 count (at most a_max, MAX_PLUGINS for a load order; past it the rest are left off), then
	// each name (LongStr, at most MAX_PLUGIN_NAME_LENGTH bytes).
	inline void WritePlugins(Writer& a_writer, const std::vector<std::string>& a_plugins, std::size_t a_max = MAX_PLUGINS)
	{
		const auto count = (std::min)(a_plugins.size(), a_max);
		a_writer.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			a_writer.LongStr(a_plugins[i], MAX_PLUGIN_NAME_LENGTH);
		}
	}

	// None for more than a_max names or a name too long (the reader has failed then).
	inline std::optional<std::vector<std::string>> ReadPlugins(Reader& a_reader, std::size_t a_max = MAX_PLUGINS)
	{
		const auto count = a_reader.U16();
		if (!a_reader.Ok() || count > a_max) {
			return std::nullopt;
		}
		std::vector<std::string> plugins;
		plugins.reserve(count);
		for (std::uint16_t i = 0; i < count && a_reader.Ok(); ++i) {
			plugins.push_back(a_reader.LongStr(MAX_PLUGIN_NAME_LENGTH));
		}
		if (!a_reader.Ok()) {
			return std::nullopt;
		}
		return plugins;
	}

	inline std::vector<std::uint8_t> Encode(const Hello& a_msg)
	{
		Writer w{ MessageType::kHello };
		w.U32(a_msg.magic);
		w.U16(a_msg.number);
		w.Str(a_msg.modVersion, VersionCheck::MAX_LENGTH);
		w.U32(a_msg.contentHash);
		w.Str(a_msg.name, MAX_NAME_LENGTH);
		w.Str(a_msg.password, MAX_PASSWORD_LENGTH);
		w.U32(a_msg.appearance);
		w.U64(a_msg.world.sessionId);
		w.U32(a_msg.world.containerFrom);
		w.U64(a_msg.identity);
		// Where versions before 35 had their list (a byte's count of names of up to 80 bytes): empty, so a server of
		// one of those still reads the hello whole and says the version differs. The list follows.
		// (1 instead when a game version comes at the end, which no older server takes.)
		w.U8(a_msg.gameVersion.empty() ? 0 : 1);
		WritePlugins(w, a_msg.plugins);
		w.Bytes(a_msg.proof);
		if (!a_msg.gameVersion.empty()) {
			w.Str(a_msg.gameVersion, VersionCheck::MAX_LENGTH);
		}
		return w.Data();
	}

	inline std::vector<std::uint8_t> Encode(const Challenge& a_msg)
	{
		Writer w{ MessageType::kChallenge };
		w.Bytes(a_msg.salt);
		w.Bytes(a_msg.nonce);
		return w.Data();
	}

	inline std::optional<Challenge> DecodeChallenge(std::span<const std::uint8_t> a_data)
	{
		Reader    r{ a_data };
		Challenge msg;
		r.Type();
		msg.salt = r.Bytes(CHALLENGE_SALT_SIZE);
		msg.nonce = r.Bytes(CHALLENGE_NONCE_SIZE);
		if (!r.Ok() || !r.AtEnd() || msg.salt.size() != CHALLENGE_SALT_SIZE || msg.nonce.size() != CHALLENGE_NONCE_SIZE) {
			return std::nullopt;
		}
		return msg;
	}

	// kPasswordProof: once a joiner's answer to kChallenge checked out, the server's own answer for the same nonce and
	// connection under another label (JoinProof::ServerProof). A joiner who answered a challenge takes no welcome (nor a
	// wait for the host) before it: someone without the password can't play the host to them.
	struct PasswordProof
	{
		std::vector<std::uint8_t> proof;  // PROOF_SIZE bytes

		bool operator==(const PasswordProof&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const PasswordProof& a_msg)
	{
		Writer w{ MessageType::kPasswordProof };
		w.Bytes(a_msg.proof);
		return w.Data();
	}

	inline std::optional<PasswordProof> DecodePasswordProof(std::span<const std::uint8_t> a_data)
	{
		Reader        r{ a_data };
		PasswordProof msg;
		r.Type();
		msg.proof = r.Bytes(PROOF_SIZE);
		if (!r.Ok() || !r.AtEnd() || msg.proof.size() != PROOF_SIZE) {
			return std::nullopt;
		}
		return msg;
	}

	// kJoinWait: the type alone.
	struct JoinWait
	{};

	inline std::vector<std::uint8_t> Encode(JoinWait)
	{
		return Writer{ MessageType::kJoinWait }.Data();
	}

	inline std::optional<JoinWait> DecodeJoinWait(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return JoinWait{};
	}

	// A hello of another version (or with another magic) is read up to its version only: the rest may be laid out
	// otherwise, and the server needs no more to say the versions differ. A copy at 0.23 or older is read up to its
	// number (modVersion stays empty); a newer one up to its modVersion, and on only when that is of our major.minor.
	inline std::optional<Hello> DecodeHello(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Hello msg;
		msg.modVersion.clear();
		msg.magic = r.U32();
		msg.number = r.U16();
		if (!r.Ok()) {
			return std::nullopt;
		}
		if (msg.magic != MAGIC || msg.number != HELLO_NUMBER) {
			return msg;
		}
		msg.modVersion = r.Str(VersionCheck::MAX_LENGTH);
		if (!r.Ok()) {
			return std::nullopt;
		}
		if (VersionCheck::Compare(VersionCheck::OWN, msg.modVersion) != VersionCheck::Verdict::kJoins) {
			return msg;
		}
		msg.contentHash = r.U32();
		msg.name = r.Str(MAX_NAME_LENGTH);
		msg.password = r.Str(MAX_PASSWORD_LENGTH);
		msg.appearance = r.U32();
		msg.world.sessionId = r.U64();
		msg.world.containerFrom = r.U32();
		msg.identity = r.U64();
		const auto more = r.U8();
		if (more > 1) {
			return std::nullopt;  // the old list's place, empty since version 35
		}
		auto plugins = ReadPlugins(r);
		msg.proof = r.Bytes(PROOF_SIZE);
		if (more == 1) {
			msg.gameVersion = r.Str(VersionCheck::MAX_LENGTH);
			if (msg.gameVersion.empty()) {
				return std::nullopt;
			}
		}
		if (!plugins || !r.Ok() || (!msg.proof.empty() && msg.proof.size() != PROOF_SIZE)) {
			return std::nullopt;
		}
		msg.plugins = std::move(*plugins);
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const LoadOrder& a_msg)
	{
		Writer w{ MessageType::kLoadOrder };
		WritePlugins(w, a_msg.plugins);
		WritePlugins(w, a_msg.ignored, MAX_IGNORED_PLUGINS);
		return w.Data();
	}

	inline std::optional<LoadOrder> DecodeLoadOrder(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		auto plugins = ReadPlugins(r);
		auto ignored = plugins ? ReadPlugins(r, MAX_IGNORED_PLUGINS) : std::nullopt;
		if (!plugins || !ignored || !r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return LoadOrder{ std::move(*plugins), std::move(*ignored) };
	}

	inline std::vector<std::uint8_t> Encode(const PluginTable& a_msg)
	{
		Writer w{ MessageType::kPluginTable };
		WritePlugins(w, a_msg.plugins);
		return w.Data();
	}

	inline std::optional<PluginTable> DecodePluginTable(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		auto plugins = ReadPlugins(r);
		if (!plugins || !r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return PluginTable{ std::move(*plugins) };
	}

	inline std::vector<std::uint8_t> Encode(LoadOrderRequest)
	{
		return Writer{ MessageType::kRequestLoadOrder }.Data();
	}

	inline std::optional<LoadOrderRequest> DecodeLoadOrderRequest(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return LoadOrderRequest{};
	}

	inline void         WriteRules(Writer& a_w, const SessionRules& a_rules);
	inline SessionRules ReadRules(Reader& a_r);

	inline std::vector<std::uint8_t> Encode(const HostCommand& a_msg)
	{
		Writer w{ MessageType::kHostCommand };
		w.U8(static_cast<std::uint8_t>(a_msg.action));
		w.U32(a_msg.playerId);
		w.U64(a_msg.ban);
		w.Str(a_msg.password, MAX_PASSWORD_LENGTH);
		if (a_msg.action == HostAction::kSetRules) {
			WriteRules(w, a_msg.rules.rules);
			w.U8(a_msg.rules.friendlyFire ? 1 : 0);
			w.U8(a_msg.rules.sharedRadio ? 1 : 0);
			w.F32(a_msg.rules.groupVatsSpeed);
			w.U8(a_msg.rules.maxPlayers);
			w.U8(a_msg.rules.saveSession ? 1 : 0);
		}
		return w.Data();
	}

	inline std::optional<HostCommand> DecodeHostCommand(std::span<const std::uint8_t> a_data)
	{
		Reader      r{ a_data };
		HostCommand msg;
		r.Type();
		const auto action = r.U8();
		msg.playerId = r.U32();
		msg.ban = r.U64();
		msg.password = r.Str(MAX_PASSWORD_LENGTH);
		if (action == static_cast<std::uint8_t>(HostAction::kSetRules)) {
			msg.rules.rules = ReadRules(r);
			msg.rules.friendlyFire = r.U8() != 0;
			msg.rules.sharedRadio = r.U8() != 0;
			msg.rules.groupVatsSpeed = r.F32();
			msg.rules.maxPlayers = r.U8();
			msg.rules.saveSession = r.U8() != 0;
			if (!std::isfinite(msg.rules.groupVatsSpeed) || msg.rules.maxPlayers == 0) {
				return std::nullopt;
			}
		}
		if (!r.Ok() || !r.AtEnd() || !IsHostAction(action)) {
			return std::nullopt;
		}
		msg.action = static_cast<HostAction>(action);
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const SetBuilders& a_msg)
	{
		Writer     w{ MessageType::kSetBuilders };
		const auto count = (std::min)(a_msg.changes.size(), SetBuilders::MAX_CHANGES);
		w.U8(static_cast<std::uint8_t>(a_msg.rule));
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.changes[i].playerId);
			w.U8(a_msg.changes[i].chosen ? 1 : 0);
		}
		return w.Data();
	}

	inline std::optional<SetBuilders> DecodeSetBuilders(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		SetBuilders msg;
		const auto  rule = r.U8();
		const auto  count = r.U8();
		if (!r.Ok() || rule >= BUILD_RULES || count > SetBuilders::MAX_CHANGES) {
			return std::nullopt;
		}
		msg.rule = static_cast<BuildRule>(rule);
		for (std::uint8_t i = 0; i < count; ++i) {
			SetBuilders::Change change;
			change.playerId = r.U32();
			const auto chosen = r.U8();
			if (!r.Ok() || change.playerId == 0 || chosen > 1) {
				return std::nullopt;
			}
			change.chosen = chosen != 0;
			msg.changes.push_back(change);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const BuildRight& a_msg)
	{
		Writer w{ MessageType::kBuildRight };
		w.U32(a_msg.playerId);
		w.U8(a_msg.mayBuild ? 1 : 0);
		w.U8(a_msg.chosen ? 1 : 0);
		return w.Data();
	}

	inline std::optional<BuildRight> DecodeBuildRight(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		BuildRight msg;
		msg.playerId = r.U32();
		const auto mayBuild = r.U8();
		const auto chosen = r.U8();
		if (!r.Ok() || !r.AtEnd() || msg.playerId == 0 || mayBuild > 1 || chosen > 1) {
			return std::nullopt;
		}
		msg.mayBuild = mayBuild != 0;
		msg.chosen = chosen != 0;
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(HostInfoRequest)
	{
		return Writer{ MessageType::kRequestHostInfo }.Data();
	}

	inline std::optional<HostInfoRequest> DecodeHostInfoRequest(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return HostInfoRequest{};
	}

	inline std::vector<std::uint8_t> Encode(const Removed& a_msg)
	{
		Writer w{ MessageType::kRemoved };
		w.U8(static_cast<std::uint8_t>(a_msg.reason));
		return w.Data();
	}

	inline std::optional<Removed> DecodeRemoved(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		const auto reason = r.U8();
		if (!r.Ok() || !r.AtEnd() || (reason != static_cast<std::uint8_t>(RemovedReason::kKicked) && reason != static_cast<std::uint8_t>(RemovedReason::kBanned))) {
			return std::nullopt;
		}
		return Removed{ static_cast<RemovedReason>(reason) };
	}

	inline std::vector<std::uint8_t> Encode(const HostInfo& a_msg)
	{
		Writer w{ MessageType::kHostInfo };
		w.U8(static_cast<std::uint8_t>((a_msg.locked ? 1 : 0) | (a_msg.password ? 2 : 0)));
		w.U8(static_cast<std::uint8_t>(a_msg.result));
		w.U8(static_cast<std::uint8_t>(a_msg.action));
		const auto count = (std::min)(a_msg.list.size(), MAX_BANS_SENT);
		w.U32((std::max)(a_msg.bans, static_cast<std::uint32_t>(count)));
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			const auto& ban = a_msg.list[i];
			w.U64(ban.id);
			w.Str(ban.alias, MAX_ALIAS_LENGTH);
			w.Str(ban.name, MAX_NAME_LENGTH);
			w.U64(ban.bannedAt);
		}
		const auto waiting = (std::min)(a_msg.waiting.size(), MAX_WAITING_SENT);
		w.U8(static_cast<std::uint8_t>(waiting));
		for (std::size_t i = 0; i < waiting; ++i) {
			w.U32(a_msg.waiting[i].id);
			w.Str(a_msg.waiting[i].name, MAX_NAME_LENGTH);
		}
		return w.Data();
	}

	inline std::optional<HostInfo> DecodeHostInfo(std::span<const std::uint8_t> a_data)
	{
		Reader   r{ a_data };
		HostInfo msg;
		r.Type();
		const auto flags = r.U8();
		const auto result = r.U8();
		const auto action = r.U8();
		msg.bans = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || flags > 3 || result > static_cast<std::uint8_t>(HostResult::kNotSaved) || !IsHostAction(action) || count > MAX_BANS_SENT || count > msg.bans) {
			return std::nullopt;
		}
		msg.locked = (flags & 1) != 0;
		msg.password = (flags & 2) != 0;
		msg.result = static_cast<HostResult>(result);
		msg.action = static_cast<HostAction>(action);
		for (std::uint8_t i = 0; i < count && r.Ok(); ++i) {
			HostInfo::Ban ban;
			ban.id = r.U64();
			ban.alias = r.Str(MAX_ALIAS_LENGTH);
			ban.name = r.Str(MAX_NAME_LENGTH);
			ban.bannedAt = r.U64();
			msg.list.push_back(std::move(ban));
		}
		const auto waiting = r.U8();
		if (!r.Ok() || waiting > MAX_WAITING_SENT) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < waiting && r.Ok(); ++i) {
			HostInfo::Waiting one;
			one.id = r.U32();
			one.name = r.Str(MAX_NAME_LENGTH);
			msg.waiting.push_back(std::move(one));
		}
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const WorldRequest& a_msg)
	{
		Writer w{ MessageType::kRequestWorldState };
		w.U64(a_msg.sessionId);
		w.U32(a_msg.containerFrom);
		w.U8(a_msg.reason);
		return w.Data();
	}

	inline std::optional<WorldRequest> DecodeWorldRequest(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		WorldRequest msg;
		msg.sessionId = r.U64();
		msg.containerFrom = r.U32();
		msg.reason = r.U8();
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const PlayerState& a_msg)
	{
		Writer w{ MessageType::kPlayerState };
		WriteState(w, a_msg);
		return w.Data();
	}

	inline std::optional<PlayerState> DecodePlayerState(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		auto state = ReadState(r);
		if (!r.Ok() || !r.AtEnd() || !state.IsFinite()) {
			return std::nullopt;
		}
		return state;
	}

	// The session's rules on the wire, as the welcome and kSessionRules carry them.
	inline void WriteRules(Writer& a_w, const SessionRules& a_rules)
	{
		const auto& rules = a_rules;
		const std::uint8_t flags = (rules.revive ? 1 : 0) | (rules.reviveOutsideCombat ? 2 : 0) | (rules.realTimeVats ? 4 : 0) | (rules.shareGuestBuilds ? 8 : 0) | (rules.downedCrawl ? 16 : 0) |
		                           (rules.sharedStorage ? 32 : 0) | (rules.containerGifts ? 64 : 0) | (rules.saveOnDown ? 128 : 0);
		a_w.U8(flags);
		a_w.U16(rules.bleedOutSeconds);
		a_w.U16(rules.helpTenths);
		a_w.U8(rules.reviveHealth);
		a_w.U8(rules.maxRevives);
		a_w.U16(rules.reviveWindowMinutes);
		a_w.U16(rules.downCooldownSeconds);
		a_w.U8(static_cast<std::uint8_t>(rules.npcLevel));  // protocol 57
		a_w.U8(static_cast<std::uint8_t>(rules.legendary));
		a_w.U8(static_cast<std::uint8_t>(rules.quests));  // protocol 58
		a_w.U8(rules.catchUpXp);  // protocol 64
		a_w.U8(rules.groupDifficulty);
		a_w.U8(rules.sharedWorkshop ? 1 : 0);  // protocol 67
		a_w.U8(rules.sharedWorkshopEdit ? 1 : 0);  // protocol 68
		a_w.U8(rules.perPlayerLoot ? 1 : 0);  // 0.25.0
		a_w.U8(rules.creatureKillMoves ? 1 : 0);  // 0.37.0
		a_w.U8(static_cast<std::uint8_t>(rules.whoBuilds));  // 0.37.0
		a_w.U8(rules.groupRestart ? 1 : 0);
		a_w.U8(rules.storageKept ? 1 : 0);  // 0.44.0
		a_w.U8(static_cast<std::uint8_t>((rules.storageGear ? 1 : 0) | (rules.gearKept ? 2 : 0)));  // 0.48.0
	}

	// WriteRules' bytes, clamped (a rule the wire names past the known ones becomes its default, as any other out-of-range
	// value); a_r says whether they were all there.
	inline SessionRules ReadRules(Reader& a_r)
	{
		SessionRules rules;
		const auto   flags = a_r.U8();
		rules.revive = (flags & 1) != 0;
		rules.reviveOutsideCombat = (flags & 2) != 0;
		rules.realTimeVats = (flags & 4) != 0;
		rules.shareGuestBuilds = (flags & 8) != 0;  // an older host never sets it: off, as it was
		rules.downedCrawl = (flags & 16) != 0;
		rules.sharedStorage = (flags & 32) != 0;  // a host without it never sets it: each game keeps its own copy, as in 0.9.2
		rules.containerGifts = (flags & 64) != 0;  // a host without it never sets it: a weapon put in a chest stays its player's own
		rules.saveOnDown = (flags & 128) != 0;  // likewise: no autosave on going down, as in 0.9.2
		rules.bleedOutSeconds = a_r.U16();
		rules.helpTenths = a_r.U16();
		rules.reviveHealth = a_r.U8();
		rules.maxRevives = a_r.U8();
		rules.reviveWindowMinutes = a_r.U16();
		rules.downCooldownSeconds = a_r.U16();
		rules.npcLevel = static_cast<NpcLevelRule>(a_r.U8());  // protocol 57
		rules.legendary = static_cast<LegendaryRule>(a_r.U8());
		rules.quests = static_cast<QuestRule>(a_r.U8());  // protocol 58
		rules.catchUpXp = a_r.U8();  // protocol 64
		rules.groupDifficulty = a_r.U8();
		rules.sharedWorkshop = a_r.U8() != 0;  // protocol 67
		rules.sharedWorkshopEdit = a_r.U8() != 0;  // protocol 68
		rules.perPlayerLoot = a_r.U8() != 0;  // 0.25.0
		rules.creatureKillMoves = a_r.U8() != 0;  // 0.37.0
		rules.whoBuilds = static_cast<BuildRule>(a_r.U8());  // 0.37.0
		rules.groupRestart = a_r.U8() != 0;
		rules.storageKept = a_r.U8() != 0;  // 0.44.0
		const auto gear = a_r.U8();  // 0.48.0
		rules.storageGear = (gear & 1) != 0;
		rules.gearKept = (gear & 2) != 0;
		return rules.Clamped();
	}

	inline std::vector<std::uint8_t> Encode(const Welcome& a_msg)
	{
		Writer w{ MessageType::kWelcome };
		w.U32(a_msg.playerId);
		w.U64(a_msg.sessionId);
		w.U8(a_msg.friendlyFire ? 1 : 0);
		w.U8(a_msg.sharedStory ? 1 : 0);
		WriteRules(w, a_msg.rules);
		w.U32(a_msg.hostId);
		w.U32(a_msg.wentBack);
		w.U32(a_msg.wentBackBeyond);
		return w.Data();
	}

	inline std::optional<Welcome> DecodeWelcome(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Welcome msg;
		msg.playerId = r.U32();
		msg.sessionId = r.U64();
		msg.friendlyFire = r.U8() != 0;
		msg.sharedStory = r.U8() != 0;
		// The rules (protocol 49; a welcome only answers a hello of the same version). Trailing bytes after them are
		// left for a later version, as for the rest of the handshake.
		msg.rules = ReadRules(r);
		msg.hostId = r.U32();
		msg.wentBack = r.U32();
		msg.wentBackBeyond = r.U32();
		if (!r.Ok()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const SessionRulesChanged& a_msg)
	{
		Writer w{ MessageType::kSessionRules };
		WriteRules(w, a_msg.rules);
		w.U8(a_msg.friendlyFire ? 1 : 0);
		return w.Data();
	}

	inline std::optional<SessionRulesChanged> DecodeSessionRules(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		SessionRulesChanged msg{ ReadRules(r) };
		msg.friendlyFire = r.U8() != 0;
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// In a hello's load order, between the full plugins and the light ones (.esl files, and plugins flagged light).
	// The two kinds are numbered apart: a full plugin's form IDs start with its place among the full ones (09000004),
	// a light one's with FE and its place among the light ones.
	inline constexpr std::string_view LIGHT_PLUGINS = "--light--";

	// The free high resolution texture pack's plugin. It holds no records, so a player without it can play with one
	// who has it; but it takes a place in the load order like any other plugin.
	inline constexpr std::string_view TEXTURE_PACK = "DLCUltraHighResolution.esm";

	[[nodiscard]] inline bool SamePluginName(std::string_view a_a, std::string_view a_b)
	{
		return std::ranges::equal(a_a, a_b, [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
	}

	// The full plugins, in load order, as players' load orders are compared: the texture pack is left out only when no
	// other full plugin loads after it. With mods after it, it moves them all up a place: a story mod's NPC is 09000004
	// with the pack and 08000004 without, and shared by form ID it would be some other mod's form, or nothing, in a
	// friend's game.
	[[nodiscard]] inline std::vector<std::string> ComparedFullPlugins(std::vector<std::string> a_full)
	{
		if (!a_full.empty() && SamePluginName(a_full.back(), TEXTURE_PACK)) {
			a_full.pop_back();
		}
		return a_full;
	}

	// A game's load order as its hello carries it: the full plugins (ComparedFullPlugins), LIGHT_PLUGINS, the light ones.
	[[nodiscard]] inline std::vector<std::string> ComparedLoadOrder(std::vector<std::string> a_full, const std::vector<std::string>& a_light)
	{
		auto out = ComparedFullPlugins(std::move(a_full));
		out.emplace_back(LIGHT_PLUGINS);
		out.insert(out.end(), a_light.begin(), a_light.end());
		return out;
	}

	// FNV-1a over a load order (ComparedLoadOrder), names in any case: the hello's content hash. Players whose hashes
	// match play together without the lists being compared.
	[[nodiscard]] inline std::uint32_t LoadOrderHash(const std::vector<std::string>& a_plugins)
	{
		std::uint32_t hash = 2166136261u;
		for (const auto& name : a_plugins) {
			for (const char c : name) {
				hash ^= static_cast<std::uint8_t>(std::tolower(static_cast<unsigned char>(c)));
				hash *= 16777619u;
			}
			hash ^= '|';
			hash *= 16777619u;
		}
		return hash;
	}

	// The hash older versions sent for a hello's load order: the texture pack left out wherever it loads. A session
	// saved with it is this load order's when it matches, so a host whose pack now counts keeps their shared world.
	// None for a list that is missing or cut short (MAX_PLUGINS).
	[[nodiscard]] inline std::optional<std::uint32_t> LoadOrderHashBeforeTexturePack(const std::vector<std::string>& a_plugins)
	{
		if (a_plugins.empty() || a_plugins.size() >= MAX_PLUGINS) {
			return std::nullopt;
		}
		auto plugins = a_plugins;
		std::erase_if(plugins, [](const std::string& a_name) { return SamePluginName(a_name, TEXTURE_PACK); });
		return LoadOrderHash(plugins);
	}

	// Whether two load orders give every plugin the same form IDs once the ignored plugins (the host's list) are left
	// out of both: the same plugins, in the same order, and each at the same place among its kind (full or light, split
	// by LIGHT_PLUGINS; a list without it is taken as all full). An ignored plugin that only one player has moves every
	// plugin of its kind after it, so it may differ only after the rest: the ones after it would be other forms in each
	// game. False when either list is unknown.
	inline bool SameLoadOrderIgnoring(const std::vector<std::string>& a_theirs, const std::vector<std::string>& a_sessions, const std::vector<std::string>& a_ignored)
	{
		if (a_theirs.empty() || a_sessions.empty()) {
			return false;
		}
		const auto lower = [](std::string a_s) {
			for (char& c : a_s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return a_s;
		};
		// Each kept plugin: its name, whether it is light, and its place among its kind.
		const auto kept = [&](const std::vector<std::string>& a_names) {
			std::vector<std::tuple<std::string, bool, std::size_t>> out;
			bool                                                    light = false;
			std::size_t                                             place = 0;
			for (const auto& name : a_names) {
				if (name == LIGHT_PLUGINS) {
					light = true;
					place = 0;
					continue;
				}
				if (std::ranges::none_of(a_ignored, [&](const std::string& a_ignore) { return SamePluginName(a_ignore, name); })) {
					out.emplace_back(lower(name), light, place);
				}
				++place;
			}
			return out;
		};
		return kept(a_theirs) == kept(a_sessions);
	}

	// What a player refused for their load order hears: that it differs (REJECT_LOAD_ORDER), and that texture plugins
	// may differ only last when one the host lets differ (or the texture pack) is only in one game. No names: the
	// joiner's game names every plugin that differs (src/net/ModDiff.h) from the session's list, which the server
	// sends just before (kLoadOrder). Fits a Reject.
	inline std::string LoadOrderDifference(const std::vector<std::string>& a_theirs, const std::vector<std::string>& a_sessions, const std::vector<std::string>& a_ignored = {})
	{
		std::string out{ REJECT_LOAD_ORDER };
		if (a_theirs.empty() || a_sessions.empty()) {
			return out + " Everyone needs the same mods in the same order.";  // a list is missing: nothing to compare
		}
		const auto has = [](const std::vector<std::string>& a_names, std::string_view a_name) {
			return std::ranges::any_of(a_names, [&](const std::string& a_other) { return SamePluginName(a_other, a_name); });
		};
		// A plugin that may differ (the texture pack, or one the host lets differ) only one game has: others load after it.
		const auto mayDiffer = [&](const std::string& a_name) {
			return SamePluginName(a_name, TEXTURE_PACK) || has(a_ignored, a_name);
		};
		const auto onlyOne = [&](const std::vector<std::string>& a_in, const std::vector<std::string>& a_notIn) {
			return std::ranges::any_of(a_in, [&](const std::string& a_name) { return mayDiffer(a_name) && !has(a_notIn, a_name); });
		};
		if (onlyOne(a_theirs, a_sessions) || onlyOne(a_sessions, a_theirs)) {
			out += " Texture plugins may differ only when they load last.";
		}
		return out;
	}

	inline std::vector<std::uint8_t> Encode(const Reject& a_msg)
	{
		Writer w{ MessageType::kReject };
		w.Str(a_msg.reason, MAX_REASON_LENGTH);
		return w.Data();
	}

	inline std::optional<Reject> DecodeReject(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Reject msg;
		msg.reason = r.Str(MAX_REASON_LENGTH);
		if (!r.Ok()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const PlayerJoined& a_msg)
	{
		Writer w{ MessageType::kPlayerJoined };
		w.U32(a_msg.playerId);
		w.Str(a_msg.name, MAX_NAME_LENGTH);
		w.U32(a_msg.appearance);
		return w.Data();
	}

	inline std::optional<PlayerJoined> DecodePlayerJoined(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PlayerJoined msg;
		msg.playerId = r.U32();
		msg.name = r.Str(MAX_NAME_LENGTH);
		msg.appearance = r.U32();
		if (!r.Ok()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const PlayerLeft& a_msg)
	{
		Writer w{ MessageType::kPlayerLeft };
		w.U32(a_msg.playerId);
		return w.Data();
	}

	inline std::optional<PlayerLeft> DecodePlayerLeft(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PlayerLeft msg;
		msg.playerId = r.U32();
		if (!r.Ok()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const PlayerReloaded& a_msg)
	{
		Writer w{ MessageType::kPlayerReloaded };
		w.U32(a_msg.playerId);
		return w.Data();
	}

	inline std::optional<PlayerReloaded> DecodePlayerReloaded(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PlayerReloaded msg;
		msg.playerId = r.U32();
		if (!r.Ok()) {
			return std::nullopt;
		}
		return msg;
	}

	// kReportLoading or kPlayerLoading.
	inline std::vector<std::uint8_t> Encode(const Loading& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U8(a_msg.kind);
		w.U32(a_msg.lastSequence);
		return w.Data();
	}

	inline std::optional<Loading> DecodeLoading(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Loading msg;
		msg.playerId = r.U32();
		msg.kind = r.U8();
		msg.lastSequence = r.U32();
		if (!r.Ok()) {
			return std::nullopt;
		}
		return msg;
	}

	// kReportRide or kPlayerRide.
	inline std::vector<std::uint8_t> Encode(const Ride& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U8(static_cast<std::uint8_t>(a_msg.seat));
		w.U32(a_msg.vehicle);
		w.U32(a_msg.quest);
		w.U16(a_msg.alias);
		return w.Data();
	}

	inline std::optional<Ride> DecodeRide(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Ride msg;
		msg.playerId = r.U32();
		msg.seat = static_cast<RideSeat>(r.U8());
		msg.vehicle = r.U32();
		msg.quest = r.U32();
		msg.alias = r.U16();
		if (!r.Ok() || !r.AtEnd() || !msg.Valid()) {
			return std::nullopt;
		}
		return msg;
	}

	// kReportRadio or kRadio.
	inline std::vector<std::uint8_t> Encode(const RadioState& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U8(a_msg.kind);
		w.U8(a_msg.flags);
		w.U16(a_msg.sequence);
		w.U8(a_msg.item);
		w.U32(a_msg.source);
		w.U32(a_msg.sound);
		w.U32(a_msg.info);
		w.U8(a_msg.response);
		w.U32(a_msg.voiceType);
		w.U32(a_msg.positionMs);
		w.U32(a_msg.durationMs);
		w.F32(a_msg.frequency);
		return w.Data();
	}

	// Whether it says something a game can say: a song or a whole line, not both, a place within it, and what its kind has.
	[[nodiscard]] inline bool RadioStateOk(const RadioState& a_msg)
	{
		constexpr auto known = RadioState::kOn | RadioState::kPaused | RadioState::kYielded | RadioState::kYouLead | RadioState::kPleaseYield;
		const auto     shared = [](std::uint32_t a_id) { return a_id == 0 || IsShareableRef(a_id); };
		const bool     song = a_msg.sound != 0;
		const bool     line = a_msg.info != 0;
		if (a_msg.kind > RadioState::kTape || (a_msg.flags & ~known) != 0 || !shared(a_msg.source) || !shared(a_msg.sound) || !shared(a_msg.info) || !shared(a_msg.voiceType)) {
			return false;
		}
		if ((song && line) || line != (a_msg.response != 0) || line != (a_msg.voiceType != 0)) {
			return false;
		}
		if (a_msg.durationMs > MAX_RADIO_MS || a_msg.positionMs > (a_msg.durationMs != 0 ? a_msg.durationMs : MAX_RADIO_MS) || (!song && !line && (a_msg.positionMs != 0 || a_msg.durationMs != 0))) {
			return false;
		}
		if (!std::isfinite(a_msg.frequency) || a_msg.frequency < 0.0f || a_msg.frequency > MAX_RADIO_FREQUENCY) {
			return false;
		}
		switch (a_msg.kind) {
		case RadioState::kStation:
			return a_msg.source != 0 && a_msg.frequency == 0.0f;
		case RadioState::kPipBoy:
			return a_msg.source == 0 && !song && !line;
		default:
			return a_msg.frequency == 0.0f && (a_msg.source != 0 || (a_msg.flags & RadioState::kOn) == 0);
		}
	}

	inline std::optional<RadioState> DecodeRadioState(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		RadioState msg;
		msg.playerId = r.U32();
		msg.kind = r.U8();
		msg.flags = r.U8();
		msg.sequence = r.U16();
		msg.item = r.U8();
		msg.source = r.U32();
		msg.sound = r.U32();
		msg.info = r.U32();
		msg.response = r.U8();
		msg.voiceType = r.U32();
		msg.positionMs = r.U32();
		msg.durationMs = r.U32();
		msg.frequency = r.F32();
		if (!r.Ok() || !r.AtEnd() || !RadioStateOk(msg)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Rename& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.Str(a_msg.name, MAX_NAME_LENGTH);
		return w.Data();
	}

	inline std::optional<Rename> DecodeRename(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Rename msg;
		msg.playerId = r.U32();
		msg.name = r.Str(MAX_NAME_LENGTH);
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const PlayerStates& a_msg)
	{
		Writer w{ MessageType::kPlayerStates };
		w.U32(a_msg.serverTick);
		const auto count = (std::min<std::size_t>)(a_msg.players.size(), 255);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.players[i].playerId);
			WriteState(w, a_msg.players[i].state);
		}
		return w.Data();
	}

	inline std::optional<PlayerStates> DecodePlayerStates(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PlayerStates msg;
		msg.serverTick = r.U32();
		const auto count = r.U8();
		for (std::uint8_t i = 0; i < count && r.Ok(); ++i) {
			RemoteState entry;
			entry.playerId = r.U32();
			entry.state = ReadState(r);
			if (!entry.state.IsFinite()) {
				return std::nullopt;
			}
			msg.players.push_back(entry);
		}
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	namespace detail
	{
		inline void WriteRaiders(Writer& a_writer, const std::vector<std::uint32_t>& a_raiders)
		{
			const auto count = (std::min)(a_raiders.size(), MAX_RAIDERS);
			a_writer.U8(static_cast<std::uint8_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				a_writer.U32(a_raiders[i]);
			}
		}

		// False for too many, a nobody, or not each once in ascending order.
		inline bool ReadRaiders(Reader& a_reader, std::vector<std::uint32_t>& a_out)
		{
			const auto count = a_reader.U8();
			if (!a_reader.Ok() || count > MAX_RAIDERS) {
				return false;
			}
			for (std::uint8_t i = 0; i < count; ++i) {
				const auto raider = a_reader.U32();
				if (!a_reader.Ok() || raider <= (a_out.empty() ? 0 : a_out.back())) {
					return false;
				}
				a_out.push_back(raider);
			}
			return true;
		}
	}

	inline std::vector<std::uint8_t> Encode(const ActorDeath& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.refId);
		w.U32(a_msg.playerId);
		w.U8(a_msg.killed ? 1 : 0);
		w.F32(a_msg.x);
		w.F32(a_msg.y);
		w.F32(a_msg.z);
		w.U8(a_msg.foundDead ? 1 : 0);
		w.U32(a_msg.killerId);
		w.U8(a_msg.ofRaid ? 1 : 0);
		detail::WriteRaiders(w, a_msg.raiders);
		return w.Data();
	}

	inline std::optional<ActorDeath> DecodeActorDeath(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ActorDeath msg;
		msg.refId = r.U32();
		msg.playerId = r.U32();
		msg.killed = r.U8() != 0;
		msg.x = r.F32();
		msg.y = r.F32();
		msg.z = r.F32();
		msg.foundDead = r.U8() != 0;
		msg.killerId = r.U32();
		msg.ofRaid = r.U8() != 0;
		if (!detail::ReadRaiders(r, msg.raiders)) {
			return std::nullopt;
		}
		if (!r.Ok() || !r.AtEnd() || !InWorld(msg.x) || !InWorld(msg.y) || !InWorld(msg.z)) {
			return std::nullopt;
		}
		if (msg.foundDead && (msg.killed || msg.x != 0.0f || msg.y != 0.0f || msg.z != 0.0f)) {
			return std::nullopt;  // nobody saw it die
		}
		if (msg.killerId != 0 && (msg.killed || msg.foundDead)) {
			return std::nullopt;  // the reporter's own kill, or nobody's: no one else to name
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Explosion& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.base);
		w.F32(a_msg.x);
		w.F32(a_msg.y);
		w.F32(a_msg.z);
		w.U32(a_msg.cell);
		w.U32(a_msg.worldspace);
		w.U32(a_msg.source);
		return w.Data();
	}

	inline std::optional<Explosion> DecodeExplosion(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Explosion msg;
		msg.playerId = r.U32();
		msg.base = r.U32();
		msg.x = r.F32();
		msg.y = r.F32();
		msg.z = r.F32();
		msg.cell = r.U32();
		msg.worldspace = r.U32();
		msg.source = r.U32();
		if (!r.Ok() || !r.AtEnd() || msg.base == 0 || (msg.source != 0 && !IsActorRef(msg.source)) || !std::isfinite(msg.x) || !std::isfinite(msg.y) || !std::isfinite(msg.z)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Activation& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.refId);
		if (IsRuntimeRef(a_msg.refId)) {
			w.U32(a_msg.builder);
			w.U8(static_cast<std::uint8_t>(a_msg.want));
			if (a_msg.want == BuiltWant::kPart) {
				w.U32(a_msg.part);
			}
		} else {
			w.U8(static_cast<std::uint8_t>(a_msg.floor));
		}
		return w.Data();
	}

	// A press on a world activator (a plugin's reference), or on a built piece (a runtime reference, with its builder,
	// never 0, and a want there is). None otherwise.
	inline std::optional<Activation> DecodeActivation(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Activation msg;
		msg.playerId = r.U32();
		msg.refId = r.U32();
		if (r.Ok() && IsRuntimeRef(msg.refId)) {
			msg.builder = r.U32();
			const auto want = r.U8();
			if (!r.Ok() || msg.builder == 0 || want > static_cast<std::uint8_t>(BuiltWant::kPart)) {
				return std::nullopt;
			}
			msg.want = static_cast<BuiltWant>(want);
			if (msg.want == BuiltWant::kPart) {
				msg.part = r.U32();
				if (msg.part == 0 || IsRuntimeRef(msg.part)) {
					return std::nullopt;  // a base every game may have, never a form one game made
				}
			}
			if (!r.Ok() || !r.AtEnd()) {
				return std::nullopt;
			}
			return msg;
		}
		const auto floor = r.U8();
		if (!r.Ok() || !r.AtEnd() || !IsShareableRef(msg.refId) || floor > static_cast<std::uint8_t>(LiftFloor::kTop)) {
			return std::nullopt;
		}
		msg.floor = static_cast<LiftFloor>(floor);
		return msg;
	}

	namespace detail
	{
		inline void WriteTrap(Writer& a_w, const TrapState& a_trap)
		{
			a_w.U32(a_trap.playerId);
			a_w.U32(a_trap.refId);
			a_w.U8(a_trap.state);
			a_w.U32(a_trap.cell);
			a_w.U32(a_trap.worldspace);
			a_w.F32(a_trap.x);
			a_w.F32(a_trap.y);
			a_w.F32(a_trap.z);
		}

		// False for one that names no trap a session can share, a state there is none of, or a place outside the world.
		inline bool ReadTrap(Reader& a_r, TrapState& a_trap)
		{
			a_trap.playerId = a_r.U32();
			a_trap.refId = a_r.U32();
			a_trap.state = a_r.U8();
			a_trap.cell = a_r.U32();
			a_trap.worldspace = a_r.U32();
			a_trap.x = a_r.F32();
			a_trap.y = a_r.F32();
			a_trap.z = a_r.F32();
			return a_r.Ok() && IsShareableRef(a_trap.refId) && a_trap.state >= TrapState::kFired && a_trap.state <= TrapState::kSprung && InWorld(a_trap.x) &&
			       InWorld(a_trap.y) && InWorld(a_trap.z);
		}
	}

	// kReportTrap: the sender's one trap.
	inline std::vector<std::uint8_t> Encode(const TrapState& a_msg)
	{
		Writer w{ MessageType::kReportTrap };
		detail::WriteTrap(w, a_msg);
		return w.Data();
	}

	inline std::optional<TrapState> DecodeTrapState(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		TrapState msg;
		if (!detail::ReadTrap(r, msg) || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// Up to MAX_TRAPS_PER_PACKET traps (any more are left off: the server splits its list).
	inline std::vector<std::uint8_t> Encode(const TrapStates& a_msg)
	{
		Writer     w{ MessageType::kTraps };
		const auto count = (std::min)(a_msg.traps.size(), MAX_TRAPS_PER_PACKET);
		w.U8(a_msg.live ? 1 : 0);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			detail::WriteTrap(w, a_msg.traps[i]);
		}
		return w.Data();
	}

	// None if any trap in it is bad (see ReadTrap), or a live one isn't one trap alone, or a list to catch up on (the session
	// file's too) has a plate going off, which is only ever news.
	inline std::optional<TrapStates> DecodeTrapStates(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		TrapStates msg;
		const auto live = r.U8();
		const auto count = r.U16();
		if (!r.Ok() || live > 1 || count > MAX_TRAPS_PER_PACKET || (live == 1 && count != 1)) {
			return std::nullopt;
		}
		msg.live = live == 1;
		msg.traps.resize(count);
		for (auto& trap : msg.traps) {
			if (!detail::ReadTrap(r, trap) || (!msg.live && trap.state == TrapState::kSprung)) {
				return std::nullopt;
			}
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// An object's angles: finite and within a little over a turn either way.
	[[nodiscard]] inline bool ObjectAngles(const std::array<float, 3>& a_angles)
	{
		return std::ranges::all_of(a_angles, [](float a_v) { return std::isfinite(a_v) && a_v >= -MAX_OBJECT_ANGLE && a_v <= MAX_OBJECT_ANGLE; });
	}

	// Finite, and no longer than a_max.
	[[nodiscard]] inline bool WithinLength(const std::array<float, 3>& a_v, float a_max)
	{
		return std::ranges::all_of(a_v, [](float a_x) { return std::isfinite(a_x); }) && a_v[0] * a_v[0] + a_v[1] * a_v[1] + a_v[2] * a_v[2] <= a_max * a_max;
	}

	inline std::vector<std::uint8_t> Encode(const ObjectHold& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.refId);
		w.U32(a_msg.sequence);
		for (const auto v : a_msg.offset) {
			w.F32(v);
		}
		for (const auto v : a_msg.rotation) {
			w.F32(v);
		}
		return w.Data();
	}

	// A plugin's reference, held within MAX_HOLD_OFFSET of the holder, at angles ObjectAngles takes.
	inline std::optional<ObjectHold> DecodeObjectHold(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ObjectHold msg;
		msg.playerId = r.U32();
		msg.refId = r.U32();
		msg.sequence = r.U32();
		for (auto& v : msg.offset) {
			v = r.F32();
		}
		for (auto& v : msg.rotation) {
			v = r.F32();
		}
		if (!r.Ok() || !r.AtEnd() || !IsShareableRef(msg.refId) || !ObjectAngles(msg.rotation) || !WithinLength(msg.offset, MAX_HOLD_OFFSET)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const ObjectRest& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.refId);
		w.U8(a_msg.kind);
		w.U32(a_msg.sequence);
		w.U32(a_msg.cell);
		w.U32(a_msg.worldspace);
		for (const auto* values : { &a_msg.position, &a_msg.rotation, &a_msg.velocity }) {
			for (const auto v : *values) {
				w.F32(v);
			}
		}
		return w.Data();
	}

	// A plugin's reference, a known kind, in one space (an interior or a worldspace), a place in the world, angles
	// ObjectAngles takes, and a speed under MAX_OBJECT_SPEED (none at rest).
	inline std::optional<ObjectRest> DecodeObjectRest(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ObjectRest msg;
		msg.playerId = r.U32();
		msg.refId = r.U32();
		msg.kind = r.U8();
		msg.sequence = r.U32();
		msg.cell = r.U32();
		msg.worldspace = r.U32();
		for (auto* values : { &msg.position, &msg.rotation, &msg.velocity }) {
			for (auto& v : *values) {
				v = r.F32();
			}
		}
		if (!r.Ok() || !r.AtEnd() || !IsShareableRef(msg.refId) || msg.kind > ObjectRestKind::kRest || (msg.cell == 0) == (msg.worldspace == 0)) {
			return std::nullopt;
		}
		if (!std::ranges::all_of(msg.position, InWorld) || !ObjectAngles(msg.rotation) || !WithinLength(msg.velocity, MAX_OBJECT_SPEED)) {
			return std::nullopt;
		}
		if (msg.kind == ObjectRestKind::kRest && msg.velocity != std::array<float, 3>{}) {
			return std::nullopt;  // at rest is still
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Spawn& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.refId);
		w.U32(a_msg.base);
		w.U32(a_msg.cell);
		w.U32(a_msg.worldspace);
		w.F32(a_msg.x);
		w.F32(a_msg.y);
		w.F32(a_msg.z);
		w.F32(a_msg.heading);
		w.U32(a_msg.quest);
		w.U16(a_msg.alias);
		w.U8(static_cast<std::uint8_t>(a_msg.kind));
		return w.Data();
	}

	// A spawn id, a base every game has, a place in the world, and in one space: an interior or a worldspace. A quest
	// alias only with a plugin's quest (with none, alias 0).
	inline std::optional<Spawn> DecodeSpawn(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Spawn msg;
		msg.playerId = r.U32();
		msg.refId = r.U32();
		msg.base = r.U32();
		msg.cell = r.U32();
		msg.worldspace = r.U32();
		msg.x = r.F32();
		msg.y = r.F32();
		msg.z = r.F32();
		msg.heading = r.F32();
		msg.quest = r.U32();
		msg.alias = r.U16();
		msg.kind = static_cast<SpawnKind>(r.U8());
		if (!r.Ok() || !r.AtEnd() || !IsSpawnRef(msg.refId) || !IsShareableRef(msg.base) || !InWorld(msg.x) || !InWorld(msg.y) || !InWorld(msg.z) ||
			!std::isfinite(msg.heading) || (msg.cell == 0) == (msg.worldspace == 0) || (msg.quest == 0 ? msg.alias != 0 : !IsShareableRef(msg.quest))) {
			return std::nullopt;
		}
		// A plain spawn and a frame name no quest; a quest actor's and an encounter's name theirs, and a settler's its workbench (in
		// quest's place) and no alias.
		if (msg.kind > SpawnKind::kFrame || (msg.kind == SpawnKind::kPlain || msg.kind == SpawnKind::kFrame) != (msg.quest == 0) || (msg.kind == SpawnKind::kSettler && msg.alias != 0)) {
			return std::nullopt;
		}
		return msg;
	}

	// Up to MAX_QUEST_ALIAS_DEATHS aliases (any more are left off: the server keeps no more).
	inline std::vector<std::uint8_t> Encode(const QuestAliasDeaths& a_msg)
	{
		Writer     w{ MessageType::kQuestAliasDeaths };
		const auto count = (std::min)(a_msg.aliases.size(), MAX_QUEST_ALIAS_DEATHS);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.aliases[i].quest);
			w.U16(a_msg.aliases[i].alias);
		}
		return w.Data();
	}

	// None if it names a quest that is no plugin's (none, or one made at runtime: no other game has it), or holds too many.
	inline std::optional<QuestAliasDeaths> DecodeQuestAliasDeaths(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		QuestAliasDeaths msg;
		const auto       count = r.U16();
		if (!r.Ok() || count > MAX_QUEST_ALIAS_DEATHS) {
			return std::nullopt;
		}
		msg.aliases.resize(count);
		for (auto& key : msg.aliases) {
			key.quest = r.U32();
			key.alias = r.U16();
			if (!r.Ok() || !IsShareableRef(key.quest)) {
				return std::nullopt;
			}
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const QuestAliasDeath& a_msg)
	{
		Writer w{ MessageType::kReportQuestAliasDeath };
		w.U32(a_msg.key.quest);
		w.U16(a_msg.key.alias);
		w.U32(a_msg.spawnId);
		w.F32(a_msg.x);
		w.F32(a_msg.y);
		w.F32(a_msg.z);
		return w.Data();
	}

	// None if it names a quest that is no plugin's, an id that is no spawn's, or a place outside the world.
	inline std::optional<QuestAliasDeath> DecodeQuestAliasDeath(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		QuestAliasDeath msg;
		msg.key.quest = r.U32();
		msg.key.alias = r.U16();
		msg.spawnId = r.U32();
		msg.x = r.F32();
		msg.y = r.F32();
		msg.z = r.F32();
		if (!r.Ok() || !r.AtEnd() || !IsShareableRef(msg.key.quest) || (msg.spawnId != 0 && !IsSpawnRef(msg.spawnId)) || !InWorld(msg.x) || !InWorld(msg.y) || !InWorld(msg.z)) {
			return std::nullopt;
		}
		return msg;
	}

	// A damage report (kReportDamage, kActorDamaged) carries its number and whose it is; a health report (the most
	// frequent NPC message, to everyone) carries neither, and the sender's maximum instead (ActorHealth::maximum).
	constexpr bool DamageNumbered(MessageType a_type)
	{
		return a_type == MessageType::kReportDamage || a_type == MessageType::kActorDamaged;
	}

	inline std::vector<std::uint8_t> Encode(const ActorHealth& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.refId);
		w.F32(a_msg.health);
		if (DamageNumbered(a_type)) {
			w.U32(a_msg.seq);
			w.U32(a_msg.playerId);
			w.U8(std::to_underlying(a_msg.byKind));
			w.U32(a_msg.by);
		} else {
			w.F32(a_msg.maximum);
		}
		return w.Data();
	}

	inline std::optional<ActorHealth> DecodeActorHealth(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		const auto type = r.Type();
		ActorHealth msg;
		msg.refId = r.U32();
		msg.health = r.F32();
		if (DamageNumbered(type)) {
			msg.seq = r.U32();
			msg.playerId = r.U32();
			msg.byKind = static_cast<BlowBy>(r.U8());
			msg.by = r.U32();
		} else {
			msg.maximum = r.F32();
		}
		if (!r.Ok() || !r.AtEnd() || !std::isfinite(msg.health) || !ValidBlowBy(msg.byKind, msg.by)) {
			return std::nullopt;
		}
		// A maximum that is no number, or less than nothing, is one not said (0). The report is still the fraction's:
		// refusing it for its maximum would lose the health with it, and nothing is ever set from the maximum.
		if (!std::isfinite(msg.maximum) || msg.maximum < 0.0f) {
			msg.maximum = 0.0f;
		}
		return msg;
	}

	// kReportDamageAnswer (client -> server) or kDamageAnswer (server -> client).
	inline std::vector<std::uint8_t> Encode(const DamageAnswer& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.refId);
		w.U32(a_msg.seq);
		w.U32(a_msg.playerId);
		w.U8(std::to_underlying(a_msg.why));
		w.F32(a_msg.health);
		return w.Data();
	}

	inline std::optional<DamageAnswer> DecodeDamageAnswer(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		DamageAnswer msg;
		msg.refId = r.U32();
		msg.seq = r.U32();
		msg.playerId = r.U32();
		const auto why = r.U8();
		msg.why = static_cast<DamageAnswer::Why>(why);
		msg.health = r.F32();
		if (!r.Ok() || !r.AtEnd() || why > std::to_underlying(DamageAnswer::LAST_WHY) || !std::isfinite(msg.health) || msg.health < 0.0f || msg.health > 1.0f) {
			return std::nullopt;
		}
		return msg;
	}

	// A container change's holder, item and count on the wire (kReportContainer, kContainerChanged, a WorldState's changes):
	// the container, then its builder only when the container is in the runtime range (a built holder: ContainerChange),
	// then the item and the count. A change at a plugin's reference is the bytes it always was.
	inline void WriteHolder(Writer& a_w, const ContainerChange& a_change)
	{
		a_w.U32(a_change.container);
		if ((a_change.container >> 24) == 0xFF) {
			a_w.U32(a_change.builder);
		}
		a_w.U32(a_change.item);
		a_w.U32(static_cast<std::uint32_t>(a_change.count));
	}

	inline void ReadHolder(Reader& a_r, ContainerChange& a_change)
	{
		a_change.container = a_r.U32();
		if ((a_change.container >> 24) == 0xFF) {
			a_change.builder = a_r.U32();
		}
		a_change.item = a_r.U32();
		a_change.count = static_cast<std::int32_t>(a_r.U32());
	}

	inline std::vector<std::uint8_t> Encode(const ContainerChange& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		WriteHolder(w, a_msg);
		return w.Data();
	}

	inline std::optional<ContainerChange> DecodeContainerChange(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ContainerChange msg;
		ReadHolder(r, msg);
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// A plugin's reference with no builder, or a reference made at runtime with one (a built holder).
	[[nodiscard]] inline bool IsValid(const ContainerChange& a_change)
	{
		const bool holder = a_change.builder == 0 ? IsShareableRef(a_change.container) : IsBuiltHolderRef(a_change.container);
		return holder && a_change.item != 0 && a_change.count != 0 && a_change.count >= -MAX_ITEM_COUNT && a_change.count <= MAX_ITEM_COUNT;
	}

	// A numbered change our game can't hold (protocol 36): its container or its item is of a plugin we don't have, so
	// FormTranslate empties it rather than drop it, and the session's count of changes stays ours (ContainerLedger
	// numbers it and applies nothing: it isn't IsValid). Never on the wire from the server.
	[[nodiscard]] inline bool IsEmpty(const ContainerChange& a_change)
	{
		return a_change.container == 0 && a_change.item == 0 && a_change.count == 0 && a_change.builder == 0;
	}

	// A numbered change that moves nothing in the true copy: a share handed over (PileKind::kGive).
	[[nodiscard]] inline bool IsHandOver(const ContainerChange& a_change)
	{
		return a_change.count == 0 && a_change.builder == 0 && a_change.item != 0 && a_change.item != CONTAINER_EMPTIED && IsShareableRef(a_change.container);
	}

	// A number whose change left the session's log (a round of the one pile that came to nothing: StoragePile::Book::Folded): the
	// count of changes stays everybody's. In a world state a run of them is one entry and how many.
	inline constexpr std::uint32_t NO_CHANGE = 0xFFFFFFFF;  // no number at all: what a game does by the session's counts (PileTotals)
	[[nodiscard]] inline IndexedContainerChange Blank(std::uint32_t a_index) { return { a_index, 0, {} }; }
	[[nodiscard]] inline bool IsBlank(const IndexedContainerChange& a_change) { return a_change.playerId == 0 && IsEmpty(a_change.change); }

	// kContainerChanged
	inline std::vector<std::uint8_t> Encode(const IndexedContainerChange& a_msg)
	{
		Writer w{ MessageType::kContainerChanged };
		w.U32(a_msg.index);
		w.U32(a_msg.playerId);
		WriteHolder(w, a_msg.change);
		return w.Data();
	}

	inline std::optional<IndexedContainerChange> DecodeIndexedContainerChange(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		IndexedContainerChange msg;
		msg.index = r.U32();
		msg.playerId = r.U32();
		ReadHolder(r, msg.change);
		if (!r.Ok() || !r.AtEnd() || (!IsValid(msg.change) && !IsEmpty(msg.change) && !(msg.playerId == 0 && IsHandOver(msg.change)))) {
			return std::nullopt;
		}
		return msg;
	}

	// A list of stacks, as kReportStorage, kStorageContents, kReportStash and kStashRefused carry it. Nothing when it is too
	// long or a stack is no such thing.
	inline void WriteStacks(Writer& a_w, const std::vector<StorageStack>& a_stacks)
	{
		const auto count = (std::min)(a_stacks.size(), MAX_STORAGE_STACKS);
		a_w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			a_w.U32(a_stacks[i].item);
			a_w.U32(static_cast<std::uint32_t>(a_stacks[i].count));
		}
	}

	inline std::optional<std::vector<StorageStack>> ReadStacks(Reader& a_r)
	{
		const auto count = a_r.U16();
		if (!a_r.Ok() || count > MAX_STORAGE_STACKS) {
			return std::nullopt;
		}
		std::vector<StorageStack> out;
		out.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			StorageStack stack;
			stack.item = a_r.U32();
			stack.count = static_cast<std::int32_t>(a_r.U32());
			if (!a_r.Ok() || stack.item == 0 || stack.count <= 0 || stack.count > MAX_ITEM_COUNT) {
				return std::nullopt;
			}
			out.push_back(stack);
		}
		return out;
	}

	// kReportStorage, kStorageContents, kStorageEarlier
	inline std::vector<std::uint8_t> Encode(const StorageListing& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.container);
		w.U32(a_msg.asOf);
		WriteStacks(w, a_msg.stacks);
		w.U8(a_msg.flags);
		return w.Data();
	}

	inline std::optional<StorageListing> DecodeStorageListing(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StorageListing msg;
		msg.container = r.U32();
		msg.asOf = r.U32();
		auto stacks = ReadStacks(r);
		msg.flags = r.U8();
		if (!stacks || !r.Ok() || !r.AtEnd() || !IsShareableRef(msg.container) || (msg.flags & ~StorageListing::KNOWN_FLAGS) != 0) {
			return std::nullopt;
		}
		msg.stacks = std::move(*stacks);
		return msg;
	}


	inline std::vector<std::uint8_t> Encode(const StorageView& a_msg)
	{
		Writer w{ MessageType::kViewStorage };
		w.U32(a_msg.container);
		w.U8(a_msg.open ? 1 : 0);
		return w.Data();
	}

	inline std::optional<StorageView> DecodeStorageView(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StorageView msg;
		msg.container = r.U32();
		const auto open = r.U8();
		if (!r.Ok() || !r.AtEnd() || open > 1 || !IsShareableRef(msg.container)) {
			return std::nullopt;
		}
		msg.open = open == 1;
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const StorageRelease& a_msg)
	{
		Writer w{ MessageType::kReleaseStorage };
		w.U32(a_msg.container);
		return w.Data();
	}

	inline std::optional<StorageRelease> DecodeStorageRelease(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StorageRelease msg;
		msg.container = r.U32();
		if (!r.Ok() || !r.AtEnd() || !IsShareableRef(msg.container)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const StorageOwners& a_msg)
	{
		Writer w{ MessageType::kStorageOwners };
		const auto count = (std::min)(a_msg.entries.size(), MAX_STORAGE_OWNERS_PER_PACKET);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.entries[i].container);
			w.U32(a_msg.entries[i].ownerId);
			w.U32(a_msg.entries[i].since);
		}
		return w.Data();
	}

	inline std::optional<StorageOwners> DecodeStorageOwners(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StorageOwners msg;
		const auto    count = r.U16();
		if (!r.Ok() || count > MAX_STORAGE_OWNERS_PER_PACKET) {
			return std::nullopt;
		}
		msg.entries.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			StorageOwner entry;
			entry.container = r.U32();
			entry.ownerId = r.U32();
			entry.since = r.U32();
			if (!r.Ok() || !IsShareableRef(entry.container)) {  // ownerId 0: given back
				return std::nullopt;
			}
			msg.entries.push_back(entry);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const BenchLinks& a_msg, MessageType a_type)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.links.size(), MAX_BENCH_LINKS);
		w.U32(a_msg.bench);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.links[i]);
		}
		return w.Data();
	}

	// None if a workbench isn't a reference every game shares, one is named twice, or the bench links to itself.
	inline std::optional<BenchLinks> DecodeBenchLinks(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		BenchLinks msg;
		msg.bench = r.U32();
		const auto count = r.U16();
		if (!r.Ok() || !IsShareableRef(msg.bench) || count > MAX_BENCH_LINKS) {
			return std::nullopt;
		}
		msg.links.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			const auto link = r.U32();
			if (!r.Ok() || !IsShareableRef(link) || link == msg.bench || std::ranges::find(msg.links, link) != msg.links.end()) {
				return std::nullopt;
			}
			msg.links.push_back(link);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const StorageCaughtUp& a_msg)
	{
		Writer w{ MessageType::kStorageCaughtUp };
		w.U32(a_msg.asked);
		return w.Data();
	}

	inline std::optional<StorageCaughtUp> DecodeStorageCaughtUp(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StorageCaughtUp msg;
		msg.asked = r.U32();
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const StorageSettle& a_msg)
	{
		Writer w{ MessageType::kStorageSettle };
		w.U32(a_msg.asked);
		w.U32(a_msg.next);
		w.U32(a_msg.lacksFrom);
		const auto lacking = (std::min)(a_msg.lacking.size(), MAX_STORAGE_LACKING);
		w.U16(static_cast<std::uint16_t>(lacking));
		for (std::size_t i = 0; i < lacking; ++i) {
			w.U32(a_msg.lacking[i]);
		}
		const auto late = (std::min)(a_msg.late.size(), MAX_STORAGE_MOVES_UNANSWERED);
		w.U16(static_cast<std::uint16_t>(late));
		for (std::size_t i = 0; i < late; ++i) {
			w.U32(a_msg.late[i].container);
			w.U32(a_msg.late[i].item);
			w.U32(static_cast<std::uint32_t>(a_msg.late[i].count));
		}
		const auto debts = (std::min)(a_msg.debts.size(), MAX_STORAGE_LACKING);
		w.U16(static_cast<std::uint16_t>(debts));
		for (std::size_t i = 0; i < debts; ++i) {
			w.U32(a_msg.debts[i].container);
			w.U32(a_msg.debts[i].item);
			w.U32(static_cast<std::uint32_t>(a_msg.debts[i].count));
		}
		return w.Data();
	}

	inline std::optional<StorageSettle> DecodeStorageSettle(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StorageSettle msg;
		msg.asked = r.U32();
		msg.next = r.U32();
		msg.lacksFrom = r.U32();
		const auto lacking = r.U16();
		if (!r.Ok() || lacking > MAX_STORAGE_LACKING) {
			return std::nullopt;
		}
		msg.lacking.reserve(lacking);
		for (std::uint16_t i = 0; i < lacking; ++i) {
			msg.lacking.push_back(r.U32());
		}
		const auto late = r.U16();
		if (!r.Ok() || late > MAX_STORAGE_MOVES_UNANSWERED) {
			return std::nullopt;
		}
		msg.late.reserve(late);
		for (std::uint16_t i = 0; i < late; ++i) {
			ContainerChange change;
			change.container = r.U32();
			change.item = r.U32();
			change.count = static_cast<std::int32_t>(r.U32());
			if (!r.Ok() || !IsValid(change)) {
				return std::nullopt;
			}
			msg.late.push_back(change);
		}
		const auto debts = r.U16();
		if (!r.Ok() || debts > MAX_STORAGE_LACKING) {
			return std::nullopt;
		}
		msg.debts.reserve(debts);
		for (std::uint16_t i = 0; i < debts; ++i) {
			StorageSettle::Debt debt;
			debt.container = r.U32();
			debt.item = r.U32();
			debt.count = static_cast<std::int32_t>(r.U32());
			if (!r.Ok() || debt.count <= 0 || debt.count > MAX_ITEM_COUNT || !IsShareableRef(debt.container) || debt.item == 0) {
				return std::nullopt;
			}
			msg.debts.push_back(debt);
		}
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const StorageReversals& a_msg)
	{
		Writer w{ MessageType::kStorageReversals };
		const auto count = (std::min)(a_msg.entries.size(), MAX_STORAGE_REVERSALS_PER_PACKET);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.entries[i].index);
			w.U32(a_msg.entries[i].playerId);
			w.U32(static_cast<std::uint32_t>(a_msg.entries[i].count));
		}
		return w.Data();
	}

	inline std::optional<StorageReversals> DecodeStorageReversals(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StorageReversals msg;
		const auto       count = r.U16();
		if (!r.Ok() || count > MAX_STORAGE_REVERSALS_PER_PACKET) {
			return std::nullopt;
		}
		msg.entries.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			StorageReversal entry;
			entry.index = r.U32();
			entry.playerId = r.U32();
			entry.count = static_cast<std::int32_t>(r.U32());
			if (!r.Ok() || entry.playerId == 0 || entry.count < -MAX_ITEM_COUNT || entry.count > MAX_ITEM_COUNT) {
				return std::nullopt;
			}
			msg.entries.push_back(entry);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// ---- the one pile (PileKind) ---------------------------------------------------------------------------------

	inline std::vector<std::uint8_t> Encode(const StashReport& a_msg)
	{
		Writer w{ MessageType::kReportStash };
		w.U32(a_msg.container);
		WriteStacks(w, a_msg.stacks);
		return w.Data();
	}

	inline std::optional<StashReport> DecodeStashReport(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StashReport msg;
		msg.container = r.U32();
		auto stacks = ReadStacks(r);
		if (!stacks || stacks->empty() || !r.AtEnd() || !IsShareableRef(msg.container)) {
			return std::nullopt;
		}
		std::set<std::uint32_t> items;
		for (const auto& stack : *stacks) {
			if (stack.item == CONTAINER_EMPTIED || !items.insert(stack.item).second) {
				return std::nullopt;
			}
		}
		msg.stacks = std::move(*stacks);
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const StashRefusal& a_msg)
	{
		Writer w{ MessageType::kStashRefused };
		w.U32(a_msg.container);
		w.U8(static_cast<std::uint8_t>(a_msg.reason));
		WriteStacks(w, a_msg.stacks);
		return w.Data();
	}

	inline std::optional<StashRefusal> DecodeStashRefusal(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StashRefusal msg;
		msg.container = r.U32();
		const auto reason = r.U8();
		auto       stacks = ReadStacks(r);
		if (!stacks || !r.AtEnd() || !IsShareableRef(msg.container) || reason < 1 || reason > static_cast<std::uint8_t>(StashReason::kNoAccess)) {
			return std::nullopt;
		}
		msg.reason = static_cast<StashReason>(reason);
		msg.stacks = std::move(*stacks);
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const PileMarks& a_msg)
	{
		Writer     w{ MessageType::kPileMarks };
		const auto count = (std::min)(a_msg.entries.size(), MAX_PILE_MARKS);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			const auto& mark = a_msg.entries[i];
			w.U32(mark.index);
			w.U8(static_cast<std::uint8_t>(mark.kind));
			w.U32(mark.playerId);
			w.U32(static_cast<std::uint32_t>(mark.count));
		}
		return w.Data();
	}

	inline std::optional<PileMarks> DecodePileMarks(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PileMarks  msg;
		const auto count = r.U16();
		if (!r.Ok() || count > MAX_PILE_MARKS) {
			return std::nullopt;
		}
		msg.entries.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			PileMark mark;
			mark.index = r.U32();
			const auto kind = r.U8();
			mark.kind = static_cast<PileKind>(kind);
			mark.playerId = r.U32();
			mark.count = static_cast<std::int32_t>(r.U32());
			if (!r.Ok() || kind < 1 || kind > static_cast<std::uint8_t>(PileKind::kUnput) || mark.playerId == 0 || mark.count < 0 || mark.count > MAX_ITEM_COUNT ||
				(!msg.entries.empty() && mark.index <= msg.entries.back().index)) {
				return std::nullopt;
			}
			msg.entries.push_back(mark);
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const PileDone& a_msg)
	{
		const auto waiting = (std::min)(a_msg.waiting.size(), MAX_PILE_WAITING);
		Writer     w{ MessageType::kReportPileDone };
		w.U32(waiting < a_msg.waiting.size() ? a_msg.waiting[waiting] : a_msg.before);
		w.U16(static_cast<std::uint16_t>(waiting));
		for (std::size_t i = 0; i < waiting; ++i) {
			w.U32(a_msg.waiting[i]);
		}
		return w.Data();
	}

	inline std::optional<PileDone> DecodePileDone(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PileDone   msg{ r.U32(), {} };
		const auto waiting = r.U16();
		if (!r.Ok() || waiting > MAX_PILE_WAITING) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < waiting; ++i) {
			const auto index = r.U32();
			if (!r.Ok() || index >= msg.before || (!msg.waiting.empty() && index <= msg.waiting.back())) {
				return std::nullopt;
			}
			msg.waiting.push_back(index);
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	inline std::vector<std::uint8_t> EncodeLeaving() { return Writer{ MessageType::kLeaving }.Data(); }

	inline bool DecodeLeaving(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		return r.Ok() && r.AtEnd();
	}

	inline std::vector<std::uint8_t> Encode(const Goodbye& a_msg)
	{
		Writer w{ MessageType::kGoodbye };
		w.U8(a_msg.all ? 1 : 0);
		return w.Data();
	}

	inline std::optional<Goodbye> DecodeGoodbye(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		const auto all = r.U8();
		return r.Ok() && r.AtEnd() && all <= 1 ? std::optional{ Goodbye{ all == 1 } } : std::nullopt;
	}

	[[nodiscard]] inline bool IsPileCount(std::int64_t a_count) { return a_count > 0 && a_count <= MAX_PILE_COUNT; }
	[[nodiscard]] inline bool IsPileSum(std::int64_t a_count) { return a_count >= -MAX_PILE_COUNT && a_count <= MAX_PILE_COUNT; }

	inline std::vector<std::uint8_t> Encode(const PileTotals& a_msg)
	{
		Writer     w{ MessageType::kPileTotals };
		const auto count = (std::min)(a_msg.entries.size(), MAX_PILE_TOTALS);
		w.U8(a_msg.last ? 1 : 0);
		w.U32(a_msg.next);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.entries[i].container);
			w.U32(a_msg.entries[i].item);
			w.U64(static_cast<std::uint64_t>(a_msg.entries[i].count));
		}
		return w.Data();
	}

	inline std::optional<PileTotals> DecodePileTotals(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		const auto last = r.U8();
		const auto next = r.U32();
		const auto count = r.U16();
		if (!r.Ok() || last > 1 || count > MAX_PILE_TOTALS) {
			return std::nullopt;
		}
		PileTotals msg{ last == 1, next, {} };
		msg.entries.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			PileTotals::Entry entry;
			entry.container = r.U32();
			entry.item = r.U32();
			entry.count = static_cast<std::int64_t>(r.U64());
			if (!r.Ok() || !IsShareableRef(entry.container) || entry.item == 0 || !IsPileSum(entry.count) || entry.count == 0) {
				return std::nullopt;
			}
			msg.entries.push_back(entry);
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const WorldOrigin& a_msg)
	{
		Writer     w{ MessageType::kWorldOrigin };
		const auto count = (std::min)(a_msg.characters.size(), MAX_ORIGIN_CHARACTERS);
		w.U64(a_msg.key);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.characters[i]);
		}
		return w.Data();
	}

	inline std::optional<WorldOrigin> DecodeWorldOrigin(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		WorldOrigin msg;
		msg.key = r.U64();
		const auto count = r.U8();
		if (!r.Ok() || count > MAX_ORIGIN_CHARACTERS) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < count; ++i) {
			const auto id = r.U32();
			if (!r.Ok() || id == 0 || std::ranges::contains(msg.characters, id)) {
				return std::nullopt;
			}
			msg.characters.push_back(id);
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	// The lists of the session file's two: every count above 0 (a_signed: or below), each player once.
	inline void WriteShares(Writer& a_w, const std::vector<PileShare>& a_shares)
	{
		const auto count = (std::min)(a_shares.size(), MAX_PILE_SHARES);
		a_w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			a_w.U32(a_shares[i].playerId);
			a_w.U64(static_cast<std::uint64_t>(a_shares[i].count));
		}
	}

	inline std::optional<std::vector<PileShare>> ReadShares(Reader& a_r, bool a_signed = false)
	{
		const auto count = a_r.U16();
		if (!a_r.Ok() || count > MAX_PILE_SHARES) {
			return std::nullopt;
		}
		std::vector<PileShare> out;
		for (std::uint16_t i = 0; i < count; ++i) {
			PileShare share;
			share.playerId = a_r.U32();
			share.count = static_cast<std::int64_t>(a_r.U64());
			if (!a_r.Ok() || !(IsPileCount(share.count) || (a_signed && IsPileCount(-share.count))) || std::ranges::contains(out, share.playerId, &PileShare::playerId)) {
				return std::nullopt;
			}
			out.push_back(share);
		}
		return out;
	}

	inline std::vector<std::uint8_t> Encode(const PileEntry& a_msg)
	{
		Writer w{ MessageType::kPileBook };
		w.U32(a_msg.container);
		w.U32(a_msg.access);
		w.U32(a_msg.item);
		WriteShares(w, a_msg.shares);
		const auto owes = (std::min)(a_msg.owes.size(), MAX_PILE_SHARES);
		w.U16(static_cast<std::uint16_t>(owes));
		for (std::size_t i = 0; i < owes; ++i) {
			w.U32(a_msg.owes[i].playerId);
			w.U32(a_msg.owes[i].whose);
			w.U64(static_cast<std::uint64_t>(a_msg.owes[i].count));
		}
		w.U8(a_msg.storage ? 1 : 0);
		WriteShares(w, a_msg.out);
		w.U64(static_cast<std::uint64_t>(a_msg.in));
		const auto debts = (std::min)(a_msg.debts.size(), MAX_PILE_SHARES);
		w.U16(static_cast<std::uint16_t>(debts));
		for (std::size_t i = 0; i < debts; ++i) {
			w.U32(a_msg.debts[i].playerId);
			w.U32(static_cast<std::uint32_t>(a_msg.debts[i].want));
			WriteShares(w, a_msg.debts[i].paid);
		}
		return w.Data();
	}

	inline std::optional<PileEntry> DecodePileEntry(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PileEntry msg;
		msg.container = r.U32();
		msg.access = r.U32();
		msg.item = r.U32();
		auto shares = ReadShares(r);
		if (!shares || !IsShareableRef(msg.container) || msg.access != 0) {
			return std::nullopt;  // (a container not everybody may use: a later version's)
		}
		msg.shares = std::move(*shares);
		const auto owes = r.U16();
		if (!r.Ok() || owes > MAX_PILE_SHARES) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < owes; ++i) {
			PileEntry::Owes entry;
			entry.playerId = r.U32();
			entry.whose = r.U32();
			entry.count = static_cast<std::int64_t>(r.U64());
			if (!r.Ok() || entry.playerId == 0 || entry.playerId == entry.whose || (!IsPileCount(entry.count) && !IsPileCount(-entry.count))) {
				return std::nullopt;
			}
			msg.owes.push_back(entry);
		}
		const auto storage = r.U8();
		auto       out = ReadShares(r, true);
		msg.in = static_cast<std::int64_t>(r.U64());
		const auto debts = r.U16();
		if (!r.Ok() || storage > 1 || !out || !IsPileSum(msg.in) || debts > MAX_PILE_SHARES) {
			return std::nullopt;
		}
		msg.storage = storage == 1;
		msg.out = std::move(*out);
		for (std::uint16_t i = 0; i < debts; ++i) {
			PileEntry::Debt debt;
			debt.playerId = r.U32();
			debt.want = static_cast<std::int32_t>(r.U32());
			auto paid = ReadShares(r);
			if (!paid || debt.playerId == 0 || debt.want <= 0 || debt.want > MAX_ITEM_COUNT || std::ranges::contains(msg.debts, debt.playerId, &PileEntry::Debt::playerId)) {
				return std::nullopt;
			}
			std::int64_t sum = 0;
			for (const auto& share : *paid) {
				if ((share.playerId != 0 && share.playerId != debt.playerId) || share.count > debt.want || (sum += share.count) > debt.want) {
					return std::nullopt;  // (nobody pays for another's save)
				}
			}
			debt.paid = std::move(*paid);
			msg.debts.push_back(std::move(debt));
		}
		const bool shared = !msg.shares.empty() || !msg.owes.empty();
		if (!r.AtEnd() || (msg.item == 0 && (shared || !msg.out.empty() || msg.in != 0 || !msg.debts.empty() || !msg.storage)) || (!msg.storage && shared)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const std::vector<PileRecord>& a_records)
	{
		Writer     w{ MessageType::kPileRecords };
		const auto count = (std::min)(a_records.size(), MAX_PILE_RECORDS);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			const auto& record = a_records[i];
			w.U32(record.index);
			w.U8(record.flags);
			w.U32(record.shortPlayer);
			w.U32(static_cast<std::uint32_t>(record.shortCount));
			WriteShares(w, record.from);
			WriteShares(w, record.paid);
		}
		return w.Data();
	}

	inline std::optional<std::vector<PileRecord>> DecodePileRecords(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		const auto count = r.U16();
		if (!r.Ok() || count > MAX_PILE_RECORDS) {
			return std::nullopt;
		}
		const auto              fits = [](std::int32_t a_count) { return a_count >= 0 && a_count <= MAX_ITEM_COUNT; };
		std::vector<PileRecord> out;
		for (std::uint16_t i = 0; i < count; ++i) {
			PileRecord record;
			record.index = r.U32();
			record.flags = r.U8();
			record.shortPlayer = r.U32();
			record.shortCount = static_cast<std::int32_t>(r.U32());
			auto from = ReadShares(r);
			auto paid = from ? ReadShares(r) : std::nullopt;
			if (!paid || (record.flags & ~PileRecord::KNOWN_FLAGS) != 0 || !fits(record.shortCount) ||
				(!out.empty() && record.index <= out.back().index)) {
				return std::nullopt;
			}
			record.from = std::move(*from);
			record.paid = std::move(*paid);
			out.push_back(std::move(record));
		}
		return r.AtEnd() ? std::optional{ std::move(out) } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const OthersTook& a_msg)
	{
		Writer w{ MessageType::kReportOthersTook };
		w.U32(a_msg.container);
		w.U32(a_msg.item);
		w.U32(static_cast<std::uint32_t>(a_msg.count));
		return w.Data();
	}

	inline std::optional<OthersTook> DecodeOthersTook(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		OthersTook msg;
		msg.container = r.U32();
		msg.item = r.U32();
		msg.count = static_cast<std::int32_t>(r.U32());
		const bool valid = IsShareableRef(msg.container) && msg.item != 0 && msg.item != CONTAINER_EMPTIED && ((msg.item >> 24) != 0xFF || IsGearNumber(msg.item)) && msg.count > 0 && msg.count <= MAX_ITEM_COUNT;
		return r.AtEnd() && valid ? std::optional{ msg } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const StorageShort& a_msg)
	{
		Writer w{ MessageType::kReportStorageShort };
		w.U32(a_msg.index);
		w.U32(static_cast<std::uint32_t>(a_msg.missing));
		return w.Data();
	}

	inline std::optional<StorageShort> DecodeStorageShort(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StorageShort msg;
		msg.index = r.U32();
		msg.missing = static_cast<std::int32_t>(r.U32());
		if (!r.Ok() || !r.AtEnd() || msg.missing <= 0 || msg.missing > MAX_ITEM_COUNT) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const SetStorageAccess& a_msg)
	{
		Writer     w{ MessageType::kSetStorageAccess };
		const auto count = (std::min)(a_msg.changes.size(), SetStorageAccess::MAX_CHANGES);
		w.U32(a_msg.container);
		w.U8(static_cast<std::uint8_t>(a_msg.rule));
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.changes[i].playerId);
			w.U8(a_msg.changes[i].chosen ? 1 : 0);
		}
		return w.Data();
	}

	inline std::optional<SetStorageAccess> DecodeSetStorageAccess(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		SetStorageAccess msg;
		msg.container = r.U32();
		const auto rule = r.U8();
		const auto count = r.U8();
		if (!r.Ok() || !IsShareableRef(msg.container) || rule >= ACCESS_RULES || count > SetStorageAccess::MAX_CHANGES) {
			return std::nullopt;
		}
		msg.rule = static_cast<AccessRule>(rule);
		for (std::uint8_t i = 0; i < count; ++i) {
			SetStorageAccess::Change change;
			change.playerId = r.U32();
			const auto chosen = r.U8();
			if (!r.Ok() || change.playerId == 0 || chosen > 1) {
				return std::nullopt;
			}
			change.chosen = chosen != 0;
			msg.changes.push_back(change);
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const StorageAccessRight& a_msg)
	{
		Writer w{ MessageType::kStorageAccess };
		w.U32(a_msg.container);
		w.U8(static_cast<std::uint8_t>((a_msg.mayUse ? 1 : 0) | (a_msg.owner ? 2 : 0)));
		if (a_msg.owner) {
			const auto count = (std::min)(a_msg.chosen.size(), MAX_STORAGE_ACCESS_CHOSEN);
			w.U8(static_cast<std::uint8_t>(a_msg.rule));
			w.U8(static_cast<std::uint8_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				w.U32(a_msg.chosen[i]);
			}
		}
		return w.Data();
	}

	inline std::optional<StorageAccessRight> DecodeStorageAccessRight(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StorageAccessRight msg;
		msg.container = r.U32();
		const auto flags = r.U8();
		if (!r.Ok() || !IsShareableRef(msg.container) || flags > 3 || flags == 2) {  // (an owner always may)
			return std::nullopt;
		}
		msg.mayUse = (flags & 1) != 0;
		msg.owner = (flags & 2) != 0;
		if (msg.owner) {
			const auto rule = r.U8();
			const auto count = r.U8();
			if (!r.Ok() || rule >= ACCESS_RULES || count > MAX_STORAGE_ACCESS_CHOSEN || (count != 0 && rule != static_cast<std::uint8_t>(AccessRule::kChosen))) {
				return std::nullopt;
			}
			msg.rule = static_cast<AccessRule>(rule);
			for (std::uint8_t i = 0; i < count; ++i) {
				const auto id = r.U32();
				if (!r.Ok() || id == 0 || (!msg.chosen.empty() && id <= msg.chosen.back())) {
					return std::nullopt;
				}
				msg.chosen.push_back(id);
			}
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const StorageRefusal& a_msg)
	{
		Writer w{ MessageType::kStorageRefused };
		w.U32(a_msg.container);
		if ((a_msg.container >> 24) == 0xFF) {
			w.U32(a_msg.builder);  // a built holder's (see StorageRefusal)
		}
		w.U32(a_msg.item);
		w.U32(static_cast<std::uint32_t>(a_msg.count));
		w.U32(a_msg.index);
		w.U8(static_cast<std::uint8_t>(a_msg.reason));
		return w.Data();
	}

	inline std::optional<StorageRefusal> DecodeStorageRefusal(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		StorageRefusal msg;
		msg.container = r.U32();
		if ((msg.container >> 24) == 0xFF) {
			msg.builder = r.U32();
		}
		msg.item = r.U32();
		msg.count = static_cast<std::int32_t>(r.U32());
		msg.index = r.U32();
		const auto reason = r.U8();
		const bool closedToAll = msg.container == 0 && msg.item == 0 && msg.index == STORAGE_NOT_NUMBERED && reason == static_cast<std::uint8_t>(StorageReason::kClosed);
		// A built holder's: one move of the sender's that was never numbered (never a view's end, nor an emptying).
		const bool built = msg.builder != 0 && IsValid(ContainerChange{ msg.container, msg.item, msg.count, msg.builder }) && msg.item != CONTAINER_EMPTIED &&
		                   msg.index == STORAGE_NOT_NUMBERED;
		if (!r.Ok() || !r.AtEnd() || !(IsShareableRef(msg.container) || closedToAll || built) || reason < 1 || reason > static_cast<std::uint8_t>(StorageReason::kNoAccess) ||
			msg.count < -MAX_ITEM_COUNT || msg.count > MAX_ITEM_COUNT || ((msg.item == 0) != (msg.count == 0))) {
			return std::nullopt;
		}
		msg.reason = static_cast<StorageReason>(reason);
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const RefPickedUp& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.refId);
		w.U32(a_msg.playerId);
		w.U8(a_msg.placed ? 1 : 0);
		if (a_msg.placed) {
			w.U32(a_msg.cell);
			w.U32(a_msg.worldspace);
			for (const auto v : a_msg.position) {
				w.F32(v);
			}
		}
		return w.Data();
	}

	inline std::optional<RefPickedUp> DecodeRefPickedUp(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		RefPickedUp msg;
		msg.refId = r.U32();
		msg.playerId = r.U32();
		const auto placed = r.U8();
		if (placed > 1) {
			return std::nullopt;
		}
		msg.placed = placed == 1;
		if (msg.placed) {
			msg.cell = r.U32();
			msg.worldspace = r.U32();
			for (auto& v : msg.position) {
				v = r.F32();
			}
		}
		// A place is an interior cell or a worldspace, never both or neither, at a position the world can hold.
		if (!r.Ok() || !r.AtEnd() ||
			(msg.placed && ((msg.cell == 0) == (msg.worldspace == 0) || !std::ranges::all_of(msg.position, [](float a_v) { return InWorld(a_v); })))) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const RefState& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.refId);
		w.U8(a_msg.open);
		w.U8(a_msg.locked);
		w.U32(a_msg.playerId);
		w.U8(a_msg.mark);
		return w.Data();
	}

	inline std::optional<RefState> DecodeRefState(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		RefState msg;
		msg.refId = r.U32();
		msg.open = r.U8();
		msg.locked = r.U8();
		msg.playerId = r.U32();
		msg.mark = r.U8();
		if (!r.Ok() || !r.AtEnd() || msg.open > RefState::kUnknown || msg.locked > RefState::kUnknown || msg.mark > RefState::kWentBack) {
			return std::nullopt;
		}
		return msg;
	}

	namespace detail
	{
		// Worn gear: the items (MAX_EQUIPMENT at most), then the mods of the items sent, one entry each (one for an item left
		// off, or a second for the same item, is not).
		inline void WriteWorn(Writer& w, const std::vector<std::uint32_t>& a_items, const std::vector<ItemMods>& a_mods)
		{
			const auto count = (std::min)(a_items.size(), MAX_EQUIPMENT);
			w.U8(static_cast<std::uint8_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				w.U32(a_items[i]);
			}
			const auto sent = std::span(a_items).first(count);
			std::vector<const ItemMods*> mods;
			for (const auto& entry : a_mods) {
				if (mods.size() < MAX_EQUIPMENT && std::ranges::contains(sent, entry.item) &&
					std::ranges::none_of(mods, [&](const ItemMods* a_other) { return a_other->item == entry.item; })) {
					mods.push_back(&entry);
				}
			}
			w.U8(static_cast<std::uint8_t>(mods.size()));
			for (const auto entry : mods) {
				w.U32(entry->item);
				w.U16(entry->templateIndex);
				const auto modCount = (std::min)(entry->mods.size(), MAX_ITEM_MODS);
				w.U8(static_cast<std::uint8_t>(modCount));
				for (std::size_t i = 0; i < modCount; ++i) {
					w.U32(entry->mods[i].mod);
					w.U8(entry->mods[i].index);
					w.U8(entry->mods[i].rank);
				}
			}
		}

		// False if it breaks a limit, names mods for an item it doesn't list or names an item's twice, or runs out.
		inline bool ReadWorn(Reader& r, std::vector<std::uint32_t>& a_items, std::vector<ItemMods>& a_mods)
		{
			const auto count = r.U8();
			if (count > MAX_EQUIPMENT) {
				return false;
			}
			for (std::uint8_t i = 0; i < count && r.Ok(); ++i) {
				a_items.push_back(r.U32());
			}
			const auto modded = r.U8();
			if (modded > MAX_EQUIPMENT) {
				return false;
			}
			for (std::uint8_t i = 0; i < modded && r.Ok(); ++i) {
				ItemMods entry;
				entry.item = r.U32();
				entry.templateIndex = r.U16();
				const auto modCount = r.U8();
				if (modCount > MAX_ITEM_MODS || !std::ranges::contains(a_items, entry.item) ||
					std::ranges::any_of(a_mods, [&](const ItemMods& a_other) { return a_other.item == entry.item; })) {
					return false;
				}
				for (std::uint8_t m = 0; m < modCount && r.Ok(); ++m) {
					ItemMod mod;
					mod.mod = r.U32();
					mod.index = r.U8();
					mod.rank = r.U8();
					entry.mods.push_back(mod);
				}
				a_mods.push_back(std::move(entry));
			}
			return r.Ok();
		}
	}

	inline std::vector<std::uint8_t> Encode(const Equipment& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		detail::WriteWorn(w, a_msg.items, a_msg.mods);
		return w.Data();
	}

	inline std::optional<Equipment> DecodeEquipment(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Equipment msg;
		msg.playerId = r.U32();
		if (!detail::ReadWorn(r, msg.items, msg.mods) || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// kReportRackGear, kRackGear: the player, a count, and each entry: the rack, and what it wears. Up to MAX_RACK_GEAR
	// entries (any more are left off: the sender splits them, RackGearShare::Chunks).
	inline std::vector<std::uint8_t> Encode(const RackGears& a_msg, MessageType a_type)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.entries.size(), MAX_RACK_GEAR);
		w.U32(a_msg.playerId);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.entries[i].refId);
			detail::WriteWorn(w, a_msg.entries[i].items, a_msg.entries[i].mods);
		}
		return w.Data();
	}

	// None if it names no rack, one no game made at runtime, one twice, or an item twice or of no ID.
	inline std::optional<RackGears> DecodeRackGears(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		RackGears msg;
		msg.playerId = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count == 0 || count > MAX_RACK_GEAR) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < count; ++i) {
			RackGear entry;
			entry.refId = r.U32();
			if (!detail::ReadWorn(r, entry.items, entry.mods) || !IsRuntimeRef(entry.refId) || std::ranges::contains(msg.entries, entry.refId, &RackGear::refId)) {
				return std::nullopt;
			}
			for (auto it = entry.items.begin(); it != entry.items.end(); ++it) {
				if (*it == 0 || std::find(entry.items.begin(), it, *it) != it) {
					return std::nullopt;
				}
			}
			msg.entries.push_back(std::move(entry));
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	namespace detail
	{
		inline void WriteWorkshopItem(Writer& w, const WorkshopItem& a_msg)
		{
			w.U32(a_msg.playerId);
			w.U32(a_msg.refId);
			w.U8(a_msg.op);
			w.U32(a_msg.base);
			w.U32(a_msg.workshop);
			for (const float v : a_msg.position) {
				w.F32(v);
			}
			for (const float v : a_msg.rotation) {
				w.F32(v);
			}
			w.F32(a_msg.scale);
			w.U8(a_msg.wire ? 1 : 0);
			if (a_msg.wire) {
				for (const float v : a_msg.wire->halfExtents) {
					w.F32(v);
				}
				w.F32(a_msg.wire->slack);
				w.F32(a_msg.wire->thickness);
			}
		}

		// False if the item is not one we would accept. a_withWire: the wire's byte is there (written since
		// protocol 38; a session file of an older layout has none). a_lost: kLost may be its op (kOwnWorkshopItems, the session
		// file), which no player's report may have.
		inline bool ReadWorkshopItem(Reader& r, WorkshopItem& msg, bool a_withWire = true, bool a_lost = false)
		{
			msg.playerId = r.U32();
			msg.refId = r.U32();
			msg.op = r.U8();
			msg.base = r.U32();
			msg.workshop = r.U32();
			bool finite = true;
			for (float& v : msg.position) {
				v = r.F32();
				finite = finite && InWorld(v);  // position and rotation alike: both must be sane numbers
			}
			for (float& v : msg.rotation) {
				v = r.F32();
				finite = finite && std::isfinite(v);
			}
			msg.scale = r.F32();
			finite = finite && std::isfinite(msg.scale) && msg.scale > 0.0f && msg.scale <= 100.0f;
			if (a_withWire) {
				const auto hasWire = r.U8();
				if (hasWire > 1) {
					return false;
				}
				if (hasWire == 1) {
					WireShape wire;
					for (float& v : wire.halfExtents) {
						v = r.F32();
					}
					wire.slack = r.F32();
					wire.thickness = r.F32();
					finite = finite && Sane(wire);
					msg.wire = wire;
				}
			}
			return r.Ok() && finite && msg.refId != 0 && (msg.op <= WorkshopOp::kScrapped || (a_lost && msg.op == WorkshopOp::kLost)) &&
			       (msg.op == WorkshopOp::kScrapped || (msg.base != 0 && (msg.base >> 24) != 0xFF));
		}
	}

	inline std::vector<std::uint8_t> Encode(const WorkshopItem& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		detail::WriteWorkshopItem(w, a_msg);
		return w.Data();
	}

	inline std::optional<WorkshopItem> DecodeWorkshopItem(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		WorkshopItem msg;
		if (!detail::ReadWorkshopItem(r, msg) || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// kWorkshopItems: up to MAX_ACTORS_PER_PACKET items in one packet (a joiner's catch-up). The same list is kOwnWorkshopItems
	// (what the server keeps as the receiver's own building) and kReportWorkshopGone (which of those the sender's world lacks,
	// each kScrapped).
	inline std::vector<std::uint8_t> Encode(const std::vector<WorkshopItem>& a_msg, MessageType a_type = MessageType::kWorkshopItems)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.size(), MAX_ACTORS_PER_PACKET);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			detail::WriteWorkshopItem(w, a_msg[i]);
		}
		return w.Data();
	}

	namespace detail
	{
		// a_characters: each item is followed by its character (the session file's, EncodeKeptWorkshopItems).
		inline std::optional<std::vector<WorkshopItem>> DecodeWorkshopItems(std::span<const std::uint8_t> a_data, bool a_withWire, bool a_characters = false)
		{
			Reader     r{ a_data };
			const auto type = r.Type();
			const bool lost = a_characters || type == MessageType::kOwnWorkshopItems;  // what the server keeps: kLost may be there
			const auto count = r.U8();
			if (!r.Ok() || count > MAX_ACTORS_PER_PACKET) {
				return std::nullopt;
			}
			std::vector<WorkshopItem> items(count);
			for (auto& item : items) {
				if (!ReadWorkshopItem(r, item, a_withWire, lost)) {
					return std::nullopt;
				}
				if (type == MessageType::kReportWorkshopGone && item.op != WorkshopOp::kScrapped) {
					return std::nullopt;  // a gone report says only what is gone (WorkshopAudit sends each as a scrap)
				}
				if (a_characters) {
					item.character = r.U64();
				}
			}
			if (!r.AtEnd()) {
				return std::nullopt;
			}
			return items;
		}
	}

	inline std::optional<std::vector<WorkshopItem>> DecodeWorkshopItems(std::span<const std::uint8_t> a_data)
	{
		return detail::DecodeWorkshopItems(a_data, true);
	}

	// A session file's packet of a layout before protocol 38: its items have no wire byte (SessionFile::Decode).
	inline std::optional<std::vector<WorkshopItem>> DecodeWorkshopItemsBeforeWires(std::span<const std::uint8_t> a_data)
	{
		return detail::DecodeWorkshopItems(a_data, false);
	}

	// The server's session file since its layout 42 (SessionFile::WORKSHOP_CHARACTERS): kWorkshopItems with each item's
	// character after it, and its lost pieces (kLost) among them.
	inline std::vector<std::uint8_t> EncodeKeptWorkshopItems(const std::vector<WorkshopItem>& a_msg)
	{
		Writer     w{ MessageType::kWorkshopItems };
		const auto count = (std::min)(a_msg.size(), MAX_ACTORS_PER_PACKET);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			detail::WriteWorkshopItem(w, a_msg[i]);
			w.U64(a_msg[i].character);
		}
		return w.Data();
	}

	inline std::optional<std::vector<WorkshopItem>> DecodeKeptWorkshopItems(std::span<const std::uint8_t> a_data)
	{
		return detail::DecodeWorkshopItems(a_data, true, true);
	}

	// Up to MAX_POWER_ENTRIES entries (any more are left off: the sender splits them, WorkshopPower::Chunks).
	inline std::vector<std::uint8_t> Encode(const PowerStates& a_msg, MessageType a_type)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.entries.size(), MAX_POWER_ENTRIES);
		w.U32(a_msg.playerId);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.entries[i].refId);
			w.U8(a_msg.entries[i].powered ? 1 : 0);
		}
		return w.Data();
	}

	// None if it names no piece, or one no game made at runtime.
	inline std::optional<PowerStates> DecodePowerStates(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PowerStates msg;
		msg.playerId = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count == 0) {
			return std::nullopt;
		}
		msg.entries.resize(count);
		for (auto& entry : msg.entries) {
			entry.refId = r.U32();
			const auto powered = r.U8();
			if (!r.Ok() || powered > 1 || !IsPoweredRef(entry.refId)) {
				return std::nullopt;
			}
			entry.powered = powered == 1;
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// Up to MAX_BUILT_STATE_ENTRIES entries (any more are left off, the sender splits them: BuiltUse::Chunks).
	inline std::vector<std::uint8_t> Encode(const BuiltStates& a_msg, MessageType a_type)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.entries.size(), MAX_BUILT_STATE_ENTRIES);
		w.U32(a_msg.playerId);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.entries[i].refId);
			w.U8(a_msg.entries[i].open ? 1 : 0);
		}
		return w.Data();
	}

	// None if it names no piece, or one no game made at runtime.
	inline std::optional<BuiltStates> DecodeBuiltStates(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		BuiltStates msg;
		msg.playerId = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count == 0) {
			return std::nullopt;
		}
		msg.entries.resize(count);
		for (auto& entry : msg.entries) {
			entry.refId = r.U32();
			const auto open = r.U8();
			if (!r.Ok() || open > 1 || !IsRuntimeRef(entry.refId)) {
				return std::nullopt;
			}
			entry.open = open == 1;
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// Up to MAX_BUILT_ANIM_ENTRIES entries (any more are left off, the sender splits them). Each is its reference, whether it is
	// fresh, the name's length and its characters. One whose name may not go (IsBuiltAnimName) is left out.
	inline std::vector<std::uint8_t> Encode(const BuiltAnims& a_msg, MessageType a_type)
	{
		std::vector<const BuiltAnim*> kept;
		for (const auto& entry : a_msg.entries) {
			if (kept.size() < MAX_BUILT_ANIM_ENTRIES && IsBuiltAnimName(entry.event)) {
				kept.push_back(&entry);
			}
		}
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U8(static_cast<std::uint8_t>(kept.size()));
		for (const auto entry : kept) {
			w.U32(entry->refId);
			w.U8(entry->fresh ? 1 : 0);
			w.U8(static_cast<std::uint8_t>(entry->event.size()));
			for (const char c : entry->event) {
				w.U8(static_cast<std::uint8_t>(c));
			}
		}
		return w.Data();
	}

	// None if it names no piece, one no game made at runtime, or an event that may not go.
	inline std::optional<BuiltAnims> DecodeBuiltAnims(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		BuiltAnims msg;
		msg.playerId = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count == 0 || count > MAX_BUILT_ANIM_ENTRIES) {
			return std::nullopt;
		}
		msg.entries.resize(count);
		for (auto& entry : msg.entries) {
			entry.refId = r.U32();
			const auto fresh = r.U8();
			const auto length = r.U8();
			if (!r.Ok() || fresh > 1 || length > MAX_BUILT_ANIM_NAME || !IsRuntimeRef(entry.refId)) {
				return std::nullopt;
			}
			entry.fresh = fresh == 1;
			for (std::uint8_t i = 0; i < length; ++i) {
				entry.event.push_back(static_cast<char>(r.U8()));
			}
			if (!r.Ok() || !IsBuiltAnimName(entry.event)) {
				return std::nullopt;
			}
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// Up to MAX_MACHINE_MOVES (any more are left off: the sender splits them).
	inline std::vector<std::uint8_t> Encode(const MachineMoves& a_msg)
	{
		Writer     w{ MessageType::kReportMachineMoves };
		const auto count = (std::min)(a_msg.moves.size(), MAX_MACHINE_MOVES);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.moves[i].refId);
			w.U32(a_msg.moves[i].item);
			w.U32(static_cast<std::uint32_t>(a_msg.moves[i].count));
		}
		return w.Data();
	}

	// None for one that moves nothing, or a move no built container could have.
	inline std::optional<MachineMoves> DecodeMachineMoves(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		const auto count = r.U8();
		if (!r.Ok() || count == 0 || count > MAX_MACHINE_MOVES) {
			return std::nullopt;
		}
		MachineMoves msg;
		msg.moves.resize(count);
		for (auto& move : msg.moves) {
			move.refId = r.U32();
			move.item = r.U32();
			move.count = static_cast<std::int32_t>(r.U32());
			// (any builder will do for the check: the sender is it)
			if (!r.Ok() || move.item == CONTAINER_EMPTIED || !IsValid(ContainerChange{ move.refId, move.item, move.count, 1 })) {
				return std::nullopt;
			}
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// Up to MAX_BUILT_CONTENTS items (any more are left off: the sender splits them).
	inline std::vector<std::uint8_t> Encode(const BuiltContents& a_msg)
	{
		Writer     w{ MessageType::kBuiltContents };
		const auto count = (std::min)(a_msg.items.size(), MAX_BUILT_CONTENTS);
		w.U32(a_msg.builder);
		w.U32(a_msg.refId);
		w.U32(a_msg.asOf);
		w.U8(a_msg.whole ? 1 : 0);
		w.U32(a_msg.heard);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.items[i].item);
			w.U32(static_cast<std::uint32_t>(a_msg.items[i].count));
		}
		return w.Data();
	}

	inline std::optional<BuiltContents> DecodeBuiltContents(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		BuiltContents msg;
		msg.builder = r.U32();
		msg.refId = r.U32();
		msg.asOf = r.U32();
		const auto whole = r.U8();
		msg.heard = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || msg.builder == 0 || !IsBuiltHolderRef(msg.refId) || whole > 1 || count > MAX_BUILT_CONTENTS) {
			return std::nullopt;
		}
		msg.whole = whole == 1;
		msg.items.resize(count);
		for (auto& stack : msg.items) {
			stack.item = r.U32();
			stack.count = static_cast<std::int32_t>(r.U32());
			if (!r.Ok() || stack.item == 0 || stack.item == CONTAINER_EMPTIED || stack.count < 0 || stack.count > MAX_ITEM_COUNT) {
				return std::nullopt;
			}
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// Up to MAX_DAMAGE_ENTRIES entries (any more are left off: the sender splits them, WorkshopDamage::Chunks). Each entry
	// is its reference, a byte (bit 0: destroyed; bit 1: it has a health, which follows), and the health if so.
	inline std::vector<std::uint8_t> Encode(const PieceDamages& a_msg, MessageType a_type)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.entries.size(), MAX_DAMAGE_ENTRIES);
		w.U32(a_msg.playerId);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			const auto& entry = a_msg.entries[i];
			const bool  damaged = !(entry.health < 0.0f);  // a health that is no number is sent, and refused when read
			w.U32(entry.refId);
			w.U8(static_cast<std::uint8_t>((entry.destroyed ? 1 : 0) | (damaged ? 2 : 0)));
			if (damaged) {
				w.F32(entry.health);
			}
		}
		return w.Data();
	}

	// None if it names no piece, one no game made at runtime, or a health that is none (negative, past MAX_PIECE_HEALTH,
	// not a number).
	inline std::optional<PieceDamages> DecodePieceDamages(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PieceDamages msg;
		msg.playerId = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count == 0 || count > MAX_DAMAGE_ENTRIES) {
			return std::nullopt;
		}
		msg.entries.resize(count);
		for (auto& entry : msg.entries) {
			entry.refId = r.U32();
			const auto flags = r.U8();
			if (!r.Ok() || !IsRuntimeRef(entry.refId) || (flags >> 2) != 0) {
				return std::nullopt;
			}
			entry.destroyed = (flags & 1) != 0;
			if (flags & 2) {
				entry.health = r.F32();
				if (!r.Ok() || !std::isfinite(entry.health) || entry.health < 0.0f || entry.health > MAX_PIECE_HEALTH) {
					return std::nullopt;
				}
			}
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// Up to MAX_RESOURCE_ENTRIES entries (any more are left off: the sender splits them, ResourceMirror::Chunks). Each entry is
	// its reference, a byte with a bit for each value that isn't 0 (food first), and those values.
	inline std::vector<std::uint8_t> Encode(const ResourceStates& a_msg, MessageType a_type)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.entries.size(), MAX_RESOURCE_ENTRIES);
		w.U32(a_msg.playerId);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			const auto& entry = a_msg.entries[i];
			w.U32(entry.refId);
			std::uint8_t mask = 0;
			for (std::size_t k = 0; k < RESOURCE_KINDS; ++k) {
				if (entry.values[k] != 0.0f) {
					mask |= static_cast<std::uint8_t>(1u << k);
				}
			}
			w.U8(mask);
			for (std::size_t k = 0; k < RESOURCE_KINDS; ++k) {
				if (mask & (1u << k)) {
					w.F32(entry.values[k]);
				}
			}
		}
		return w.Data();
	}

	// None if it names no piece, one no game made at runtime, or a value that is no count (negative, past MAX_RESOURCE_VALUE,
	// not a number). A value over its kind's MAX_RESOURCE_PIECE is read as that.
	inline std::optional<ResourceStates> DecodeResourceStates(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ResourceStates msg;
		msg.playerId = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count == 0 || count > MAX_RESOURCE_ENTRIES) {
			return std::nullopt;
		}
		msg.entries.resize(count);
		for (auto& entry : msg.entries) {
			entry.refId = r.U32();
			const auto mask = r.U8();
			if (!r.Ok() || !IsRuntimeRef(entry.refId) || (mask >> RESOURCE_KINDS) != 0) {
				return std::nullopt;
			}
			for (std::size_t k = 0; k < RESOURCE_KINDS; ++k) {
				if (mask & (1u << k)) {
					const auto value = r.F32();
					if (!r.Ok() || !std::isfinite(value) || value <= 0.0f || value > MAX_RESOURCE_VALUE) {
						return std::nullopt;
					}
					entry.values[k] = (std::min)(value, MAX_RESOURCE_PIECE[k]);  // the server relays it so clamped, and the receiver keeps it so
				}
			}
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// How far a request's piece may stand from where the sender says, and how big it may be: what workshop mode itself allows,
	// with room (the host's game checks the workbench's reach besides).
	inline constexpr float MAX_REQUEST_COORDINATE = 1.0e6f;
	inline constexpr float MAX_REQUEST_ANGLE = 12.566371f;  // radians either way: two full turns (the engine's own are within one)
	inline constexpr float MIN_REQUEST_SCALE = 0.01f;
	inline constexpr float MAX_REQUEST_SCALE = 10.0f;

	// A build names an object of a plugin at a finite spot, a sane size, and no wire ends; a wire names two different ends and
	// no object; a scrap, a store or a repair names its target and nothing else; a move names its target, a finite spot and angles
	// within MAX_REQUEST_ANGLE (a move turns a piece that is saved: no angle of 1e30 reaches the host's engine); an assignment
	// names a settler the session can name (a plugin's NPC or a spawn) and its target, and nothing else; a supply line or a
	// settler's move the same, its target a plugin's form (the location). None names a workbench of 0, nor a number of 0,
	// and only those name a settler.
	[[nodiscard]] inline bool IsValid(const WorkshopRequest& a_msg)
	{
		if (a_msg.seq == 0 || a_msg.workshop == 0 || !WorkshopRequestOp::IsKnown(a_msg.op)) {
			return false;
		}
		// Whose piece an end is: only an edit's target and a wire's ends have a builder, and only a piece made at run time.
		const bool wire = a_msg.op == WorkshopRequestOp::kWire;
		if (a_msg.builder != 0 && !(wire && (a_msg.wireFrom >> 24) == 0xFF) && !(WorkshopRequestOp::IsEdit(a_msg.op) && (a_msg.target >> 24) == 0xFF)) {
			return false;
		}
		if (a_msg.toBuilder != 0 && !(wire && (a_msg.wireTo >> 24) == 0xFF)) {
			return false;
		}
		if (!std::ranges::all_of(a_msg.askedAt, [](float a_v) { return std::isfinite(a_v); })) {
			return false;
		}
		if (WorkshopRequestOp::IsTransfer(a_msg.op)) {
			return IsActorRef(a_msg.settler) && a_msg.target != 0 && (a_msg.target >> 24) != 0xFF && a_msg.target != a_msg.workshop && a_msg.base == 0 && a_msg.wireFrom == 0 &&
			       a_msg.wireTo == 0;
		}
		if (WorkshopRequestOp::IsSettler(a_msg.op)) {
			return IsActorRef(a_msg.settler) && a_msg.target != 0 && a_msg.target != a_msg.settler && a_msg.base == 0 && a_msg.wireFrom == 0 && a_msg.wireTo == 0;
		}
		if (a_msg.settler != 0) {
			return false;
		}
		if (WorkshopRequestOp::IsEdit(a_msg.op)) {
			if (a_msg.target == 0 || a_msg.base != 0 || a_msg.wireFrom != 0 || a_msg.wireTo != 0) {
				return false;
			}
			if (a_msg.op == WorkshopRequestOp::kMove) {
				for (std::size_t i = 0; i < 3; ++i) {
					if (!std::isfinite(a_msg.position[i]) || std::abs(a_msg.position[i]) > MAX_REQUEST_COORDINATE || !std::isfinite(a_msg.rotation[i]) ||
						std::abs(a_msg.rotation[i]) > MAX_REQUEST_ANGLE) {
						return false;
					}
				}
			}
			return true;
		}
		if (wire) {
			return a_msg.target == 0 && a_msg.wireFrom != 0 && a_msg.wireTo != 0 && (a_msg.wireFrom != a_msg.wireTo || a_msg.builder != a_msg.toBuilder) && a_msg.base == 0;
		}
		if (a_msg.target != 0 && (a_msg.target >> 24) != 0xFF) {
			return false;  // a build: the friend's own piece, made at run time
		}
		if (a_msg.base == 0 || (a_msg.base >> 24) == 0xFF || a_msg.wireFrom != 0 || a_msg.wireTo != 0) {
			return false;
		}
		for (std::size_t i = 0; i < 3; ++i) {
			if (!std::isfinite(a_msg.position[i]) || std::abs(a_msg.position[i]) > MAX_REQUEST_COORDINATE || !std::isfinite(a_msg.rotation[i])) {
				return false;
			}
		}
		return std::isfinite(a_msg.scale) && a_msg.scale >= MIN_REQUEST_SCALE && a_msg.scale <= MAX_REQUEST_SCALE;
	}

	// kReportWorkshopRequest (client -> server) or kWorkshopRequest (server -> the host's game).
	inline std::vector<std::uint8_t> Encode(const WorkshopRequest& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.seq);
		w.U8(a_msg.op);
		w.U32(a_msg.workshop);
		w.U32(a_msg.base);
		for (const float v : a_msg.position) {
			w.F32(v);
		}
		for (const float v : a_msg.rotation) {
			w.F32(v);
		}
		w.F32(a_msg.scale);
		w.U32(a_msg.wireFrom);
		w.U32(a_msg.wireTo);
		w.U32(a_msg.target);
		w.U32(a_msg.settler);
		w.U32(a_msg.builder);
		w.U32(a_msg.toBuilder);
		w.U32(a_msg.askedCell);
		w.U32(a_msg.askedWorldspace);
		for (const float v : a_msg.askedAt) {
			w.F32(v);
		}
		return w.Data();
	}

	inline std::optional<WorkshopRequest> DecodeWorkshopRequest(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		WorkshopRequest msg;
		msg.playerId = r.U32();
		msg.seq = r.U32();
		msg.op = r.U8();
		msg.workshop = r.U32();
		msg.base = r.U32();
		for (float& v : msg.position) {
			v = r.F32();
		}
		for (float& v : msg.rotation) {
			v = r.F32();
		}
		msg.scale = r.F32();
		msg.wireFrom = r.U32();
		msg.wireTo = r.U32();
		msg.target = r.U32();
		msg.settler = r.U32();
		msg.builder = r.U32();
		msg.toBuilder = r.U32();
		msg.askedCell = r.U32();
		msg.askedWorldspace = r.U32();
		for (float& v : msg.askedAt) {
			v = r.F32();
		}
		if (!r.Ok() || !r.AtEnd() || !IsValid(msg)) {
			return std::nullopt;
		}
		return msg;
	}

	// At most MAX_WAITING_PIECES_PER_PACKET (any more are left off: the server splits them).
	inline std::vector<std::uint8_t> Encode(const WaitingPieces& a_msg)
	{
		Writer     w{ MessageType::kWaitingPieces };
		const auto count = (std::min)(a_msg.pieces.size(), MAX_WAITING_PIECES_PER_PACKET);
		w.U32(a_msg.hostId);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			const auto& piece = a_msg.pieces[i];
			w.U32(piece.refId);
			w.U8(std::to_underlying(piece.state));
			w.U32(piece.workshop);
			w.U32(piece.base);
			for (const float v : piece.position) {
				w.F32(v);
			}
			for (const float v : piece.rotation) {
				w.F32(v);
			}
			w.U32(piece.made);
		}
		return w.Data();
	}

	// None if a piece is none made at run time, stands nowhere, or says the host's game made it without its piece.
	inline std::optional<WaitingPieces> DecodeWaitingPieces(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		WaitingPieces msg;
		msg.hostId = r.U32();
		const std::size_t count = r.U8();
		if (!r.Ok() || count == 0 || count > MAX_WAITING_PIECES_PER_PACKET) {
			return std::nullopt;
		}
		msg.pieces.resize(count);
		for (auto& piece : msg.pieces) {
			piece.refId = r.U32();
			const auto state = r.U8();
			piece.state = static_cast<WaitingPiece::State>(state);
			piece.workshop = r.U32();
			piece.base = r.U32();
			for (float& v : piece.position) {
				v = r.F32();
			}
			for (float& v : piece.rotation) {
				v = r.F32();
			}
			piece.made = r.U32();
			if (!r.Ok() || (piece.refId >> 24) != 0xFF || state > std::to_underlying(WaitingPiece::LAST_STATE) || piece.workshop == 0 || piece.base == 0 ||
				(piece.state == WaitingPiece::State::kMade) != (piece.made != 0 && msg.hostId != 0) ||
				!std::ranges::all_of(piece.position, [](float a_v) { return InWorld(a_v); }) || !std::ranges::all_of(piece.rotation, [](float a_v) { return std::isfinite(a_v); })) {
				return std::nullopt;
			}
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// The server's session file since its layout 58 (SessionFile::WAITING_BUILDS): a request that waits, as the host's game is
	// asked it, with what the server knows of it besides.
	struct KeptWaiting
	{
		WorkshopRequest request;
		WorkshopRequest original;         // as the friend asked it
		std::uint64_t   character = 0;    // whose world a build's own piece is in
		std::uint64_t   fromCharacter = 0;  // ...the piece the target or wireFrom names, and wireTo
		std::uint64_t   toCharacter = 0;
		std::uint32_t   fromPlayer = 0;   // whose those are (0: the host's)
		std::uint32_t   toPlayer = 0;
		std::uint8_t    flags = 0;        // kMayHaveRun, kGone

		static constexpr std::uint8_t kMayHaveRun = 1 << 0;
		static constexpr std::uint8_t kGone = 1 << 1;

		bool operator==(const KeptWaiting&) const = default;
	};

	// ...and a build done or scrapped that its builder hasn't been told of: a WaitingPieces of that one piece, with whose it is.
	struct KeptOwed
	{
		std::uint32_t player = 0;
		std::uint64_t character = 0;
		WaitingPiece  piece;

		bool operator==(const KeptOwed&) const = default;
	};

	inline std::vector<std::uint8_t> EncodeKeptWaiting(const KeptWaiting& a_msg)
	{
		Writer     w{ MessageType::kWorkshopRequest };
		const auto request = Encode(a_msg.request, MessageType::kWorkshopRequest);
		const auto original = Encode(a_msg.original, MessageType::kWorkshopRequest);
		for (const auto* packet : { &request, &original }) {
			w.U8(static_cast<std::uint8_t>(packet->size()));
			for (const auto byte : *packet) {
				w.U8(byte);
			}
		}
		w.U64(a_msg.character);
		w.U64(a_msg.fromCharacter);
		w.U64(a_msg.toCharacter);
		w.U32(a_msg.fromPlayer);
		w.U32(a_msg.toPlayer);
		w.U8(a_msg.flags);
		return w.Data();
	}

	inline std::optional<KeptWaiting> DecodeKeptWaiting(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		KeptWaiting msg;
		for (auto* request : { &msg.request, &msg.original }) {
			std::vector<std::uint8_t> packet(r.U8());
			for (auto& byte : packet) {
				byte = r.U8();
			}
			const auto decoded = r.Ok() && !packet.empty() ? DecodeWorkshopRequest(packet) : std::nullopt;
			if (!decoded) {
				return std::nullopt;
			}
			*request = *decoded;
		}
		msg.character = r.U64();
		msg.fromCharacter = r.U64();
		msg.toCharacter = r.U64();
		msg.fromPlayer = r.U32();
		msg.toPlayer = r.U32();
		msg.flags = r.U8();
		if (!r.Ok() || !r.AtEnd() || msg.request.seq < WAITING_SEQ || msg.original.seq >= WAITING_SEQ || msg.request.op != msg.original.op || msg.request.op > WorkshopRequestOp::kRepair ||
			msg.request.playerId == 0 || msg.flags > (KeptWaiting::kMayHaveRun | KeptWaiting::kGone)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> EncodeKeptOwed(const KeptOwed& a_msg)
	{
		Writer w{ MessageType::kWaitingPieces };
		w.U32(a_msg.player);
		w.U64(a_msg.character);
		for (const auto byte : Encode(WaitingPieces{ 1, { a_msg.piece } })) {
			w.U8(byte);
		}
		return w.Data();
	}

	inline std::optional<KeptOwed> DecodeKeptOwed(std::span<const std::uint8_t> a_data)
	{
		constexpr std::size_t HEAD = 1 + sizeof(std::uint32_t) + sizeof(std::uint64_t);
		if (a_data.size() <= HEAD) {
			return std::nullopt;
		}
		Reader r{ a_data };
		r.Type();
		KeptOwed msg;
		msg.player = r.U32();
		msg.character = r.U64();
		const auto word = DecodeWaitingPieces(a_data.subspan(HEAD));
		if (!word || word->pieces.size() != 1 || word->pieces[0].state == WaitingPiece::State::kWaits || msg.player == 0) {
			return std::nullopt;
		}
		msg.piece = word->pieces[0];
		return msg;
	}

	// kReportWorkshopAnswer (client -> server) or kWorkshopAnswer (server -> client).
	inline std::vector<std::uint8_t> Encode(const WorkshopAnswer& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.seq);
		w.U32(a_msg.playerId);
		w.U8(a_msg.op);
		w.U8(std::to_underlying(a_msg.why));
		w.U32(a_msg.workshop);
		w.U32(a_msg.refId);
		return w.Data();
	}

	inline std::optional<WorkshopAnswer> DecodeWorkshopAnswer(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		WorkshopAnswer msg;
		msg.seq = r.U32();
		msg.playerId = r.U32();
		msg.op = r.U8();
		const auto why = r.U8();
		msg.why = static_cast<WorkshopAnswer::Why>(why);
		msg.workshop = r.U32();
		msg.refId = r.U32();
		if (!r.Ok() || !r.AtEnd() || msg.seq == 0 || !WorkshopRequestOp::IsKnown(msg.op) || why > std::to_underlying(WorkshopAnswer::LAST_WHY) ||
			(msg.why != WorkshopAnswer::Why::kNoSuchForm && (msg.why == WorkshopAnswer::Why::kApplied) != (msg.refId != 0))) {
			return std::nullopt;  // an applied answer names what was made, and a refusal names nothing (but what the host's game lacks, if known)
		}
		return msg;
	}

	// The rows of src/game/TerminalRules.h ROWS: a quest's script property a terminal of it sets, in every game alike.
	inline constexpr std::uint8_t TERMINAL_ROWS = 5;

	// The values a row's terminals set, and whether it is set once (its own timers count on from there: shared as "it
	// happened", live only, never in a joiner's catch-up or made again after a load). Checked as a choice is read, by the
	// server too, so a bad report never replaces the latest a joiner gets.
	struct TerminalValues
	{
		std::uint8_t low = 0;
		std::uint8_t high = 0;
		bool         once = false;
	};
	inline constexpr std::array<TerminalValues, TERMINAL_ROWS> TERMINAL_VALUES{ {
		{ 0, 1, false },  // DN035 RaceState: the race running (0) or stopped (1)
		{ 0, 2, false },  // RaceTargeting: the player, the raiders, or each other
		{ 0, 1, false },  // RaceCombatInhibitors: off or on
		{ 1, 1, true },   // RaceReserves: released
		{ 1, 1, true },   // RaceSelfDestruct: set off (stage 35)
	} };

	constexpr bool TerminalValueOk(std::uint8_t a_row, std::uint8_t a_value)
	{
		return a_row < TERMINAL_ROWS && a_value >= TERMINAL_VALUES[a_row].low && a_value <= TERMINAL_VALUES[a_row].high;
	}

	// kReportTerminalChoice / kTerminalChoice: a player's choice at a quest's terminal (TerminalRules.h), the value it set
	// the row's property to. playerId is stamped by the server (in a joiner's catch-up, the player who made it), and so is
	// ageSeconds: how long ago it was made (0 live; a catch-up's own age, so a joiner's wait for it ends when the server's
	// does). A report's is ignored.
	struct TerminalChoice
	{
		std::uint32_t playerId = 0;
		std::uint8_t  row = 0;
		std::uint8_t  value = 0;
		std::uint16_t ageSeconds = 0;

		bool operator==(const TerminalChoice&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const TerminalChoice& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U8(a_msg.row);
		w.U8(a_msg.value);
		w.U16(a_msg.ageSeconds);
		return w.Data();
	}

	// None for a row past TERMINAL_ROWS or a value its terminals don't set (TerminalValueOk).
	inline std::optional<TerminalChoice> DecodeTerminalChoice(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		TerminalChoice msg;
		msg.playerId = r.U32();
		msg.row = r.U8();
		msg.value = r.U8();
		msg.ageSeconds = r.U16();
		if (!r.Ok() || !r.AtEnd() || !TerminalValueOk(msg.row, msg.value)) {
			return std::nullopt;
		}
		return msg;
	}

	// Up to MAX_DESTRUCTION_ENTRIES entries (any more are left off: the sender splits them).
	inline std::vector<std::uint8_t> Encode(const Destructions& a_msg, MessageType a_type)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.entries.size(), MAX_DESTRUCTION_ENTRIES);
		w.U32(a_msg.playerId);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			const auto& entry = a_msg.entries[i];
			w.U32(entry.refId);
			w.F32(entry.health);
			w.U8(static_cast<std::uint8_t>((entry.destroyed ? 1 : 0) | (entry.explode ? 2 : 0)));
			if (a_type == MessageType::kReportDestruction) {
				w.U32(entry.cell);
				w.U32(entry.worldspace);
				w.F32(entry.x);
				w.F32(entry.y);
				w.F32(entry.z);
			}
		}
		return w.Data();
	}

	// None if it names nothing, a reference no plugin placed, or a health no object has.
	inline std::optional<Destructions> DecodeDestructions(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		const bool report = r.Type() == MessageType::kReportDestruction;
		Destructions msg;
		msg.playerId = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count == 0) {
			return std::nullopt;
		}
		msg.entries.resize(count);
		for (auto& entry : msg.entries) {
			entry.refId = r.U32();
			entry.health = r.F32();
			const auto flags = r.U8();
			if (!r.Ok() || (flags & ~3u) != 0 || !IsShareableRef(entry.refId) || !std::isfinite(entry.health) || entry.health < 0.0f ||
				entry.health > MAX_DESTRUCTIBLE_HEALTH) {
				return std::nullopt;
			}
			entry.destroyed = (flags & 1) != 0;
			entry.explode = (flags & 2) != 0;
			if (report) {
				entry.cell = r.U32();
				entry.worldspace = r.U32();
				entry.x = r.F32();
				entry.y = r.F32();
				entry.z = r.F32();
				if (!r.Ok() || !std::isfinite(entry.x) || !std::isfinite(entry.y) || !std::isfinite(entry.z)) {
					return std::nullopt;
				}
			}
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Face& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U8(a_msg.female ? 1 : 0);
		w.U32(a_msg.race);
		const auto parts = (std::min)(a_msg.headParts.size(), MAX_FACE_HEAD_PARTS);
		w.U8(static_cast<std::uint8_t>(parts));
		for (std::size_t i = 0; i < parts; ++i) {
			w.U32(a_msg.headParts[i]);
		}
		w.U32(a_msg.hairColor);
		w.U32(a_msg.facialHairColor);
		w.U32(a_msg.faceDetails);
		for (const float v : a_msg.weight) {
			w.F32(v);
		}
		const auto sliders = (std::min)(a_msg.sliders.size(), MAX_FACE_SLIDERS);
		w.U16(static_cast<std::uint16_t>(sliders));
		for (std::size_t i = 0; i < sliders; ++i) {
			w.F32(a_msg.sliders[i]);
		}
		const auto faceMorphs = (std::min)(a_msg.morphs.size(), MAX_FACE_MORPHS);
		w.U16(static_cast<std::uint16_t>(faceMorphs));
		for (std::size_t i = 0; i < faceMorphs; ++i) {
			w.U32(a_msg.morphs[i].id);
			w.F32(a_msg.morphs[i].value);
		}
		const auto bones = (std::min)(a_msg.bones.size(), MAX_FACE_BONES);
		w.U16(static_cast<std::uint16_t>(bones));
		for (std::size_t i = 0; i < bones; ++i) {
			const auto& b = a_msg.bones[i];
			w.U32(b.region);
			for (const float v : b.position) {
				w.F32(v);
			}
			for (const float v : b.rotation) {
				w.F32(v);
			}
			for (const float v : b.scale) {
				w.F32(v);
			}
		}
		const auto tints = (std::min)(a_msg.tints.size(), MAX_FACE_TINTS);
		w.U16(static_cast<std::uint16_t>(tints));
		for (std::size_t i = 0; i < tints; ++i) {
			const auto& t = a_msg.tints[i];
			w.U16(t.templateId);
			w.U8(t.type);
			w.U8(t.value);
			w.U32(t.color);
			w.U16(t.swatch);
		}
		for (const auto v : a_msg.bodyTint) {
			w.U8(v);
		}
		// A name too long to travel whole is left out rather than cut to another morph's name.
		std::vector<const BodyMorph*> morphs;
		for (const auto& m : a_msg.bodyMorphs) {
			if (morphs.size() < MAX_BODY_MORPHS && !m.name.empty() && m.name.size() <= MAX_BODY_MORPH_NAME) {
				morphs.push_back(&m);
			}
		}
		w.U16(static_cast<std::uint16_t>(morphs.size()));
		for (const auto m : morphs) {
			w.Str(m->name, MAX_BODY_MORPH_NAME);
			w.F32(m->value);
		}
		w.U32(a_msg.skin);
		// As the sliders: a template ID too long to travel whole is left out, not cut to another's.
		std::vector<const Overlay*> overlays;
		for (const auto& o : a_msg.overlays) {
			if (overlays.size() < MAX_OVERLAYS && !o.templateId.empty() && o.templateId.size() <= MAX_OVERLAY_TEMPLATE) {
				overlays.push_back(&o);
			}
		}
		w.U16(static_cast<std::uint16_t>(overlays.size()));
		for (const auto o : overlays) {
			w.Str(o->templateId, MAX_OVERLAY_TEMPLATE);
			w.U32(static_cast<std::uint32_t>(o->priority));
			for (const auto v : o->tint) {
				w.U8(v);
			}
			for (const float v : o->offset) {
				w.F32(v);
			}
			for (const float v : o->scale) {
				w.F32(v);
			}
		}
		return w.Data();
	}

	inline std::optional<Face> DecodeFace(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Face msg;
		msg.playerId = r.U32();
		msg.female = r.U8() != 0;
		msg.race = r.U32();
		const auto parts = r.U8();
		if (parts > MAX_FACE_HEAD_PARTS) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < parts && r.Ok(); ++i) {
			msg.headParts.push_back(r.U32());
		}
		msg.hairColor = r.U32();
		msg.facialHairColor = r.U32();
		msg.faceDetails = r.U32();
		for (float& v : msg.weight) {
			v = r.F32();
		}
		const auto sliders = r.U16();
		if (sliders > MAX_FACE_SLIDERS) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < sliders && r.Ok(); ++i) {
			msg.sliders.push_back(r.F32());
		}
		const auto faceMorphs = r.U16();
		if (faceMorphs > MAX_FACE_MORPHS) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < faceMorphs && r.Ok(); ++i) {
			FaceMorph m;
			m.id = r.U32();
			m.value = r.F32();
			msg.morphs.push_back(m);
		}
		const auto bones = r.U16();
		if (bones > MAX_FACE_BONES) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < bones && r.Ok(); ++i) {
			FaceBone b;
			b.region = r.U32();
			for (float& v : b.position) {
				v = r.F32();
			}
			for (float& v : b.rotation) {
				v = r.F32();
			}
			for (float& v : b.scale) {
				v = r.F32();
			}
			msg.bones.push_back(b);
		}
		const auto tints = r.U16();
		if (tints > MAX_FACE_TINTS) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < tints && r.Ok(); ++i) {
			FaceTint t;
			t.templateId = r.U16();
			t.type = r.U8();
			t.value = r.U8();
			t.color = r.U32();
			t.swatch = r.U16();
			if (t.type > 2) {
				return std::nullopt;
			}
			msg.tints.push_back(t);
		}
		for (auto& v : msg.bodyTint) {
			v = r.U8();
		}
		const auto morphs = r.U16();
		if (morphs > MAX_BODY_MORPHS) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < morphs && r.Ok(); ++i) {
			BodyMorph m;
			m.name = r.Str(MAX_BODY_MORPH_NAME);
			m.value = r.F32();
			if (r.Ok() && (m.name.empty() || !std::isfinite(m.value))) {
				return std::nullopt;
			}
			m.value = std::clamp(m.value, -MAX_BODY_MORPH_VALUE, MAX_BODY_MORPH_VALUE);
			msg.bodyMorphs.push_back(std::move(m));
		}
		msg.skin = r.U32();
		const auto overlays = r.U16();
		if (overlays > MAX_OVERLAYS) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < overlays && r.Ok(); ++i) {
			Overlay o;
			o.templateId = r.Str(MAX_OVERLAY_TEMPLATE);
			o.priority = static_cast<std::int32_t>(r.U32());
			for (auto& v : o.tint) {
				v = r.U8();
			}
			for (float& v : o.offset) {
				v = r.F32();
			}
			for (float& v : o.scale) {
				v = r.F32();
			}
			const auto uv = [](float a_v) { return std::isfinite(a_v); };
			if (r.Ok() && (o.templateId.empty() || !std::ranges::all_of(o.offset, uv) || !std::ranges::all_of(o.scale, uv))) {
				return std::nullopt;
			}
			// Brought into range, as a slider's value is: a modified game cannot smear a tattoo over a friend's stand-in.
			for (float& v : o.offset) {
				v = std::clamp(v, -MAX_OVERLAY_UV, MAX_OVERLAY_UV);
			}
			for (float& v : o.scale) {
				v = std::clamp(v, -MAX_OVERLAY_UV, MAX_OVERLAY_UV);
			}
			msg.overlays.push_back(std::move(o));
		}
		if (!r.Ok() || !r.AtEnd() || msg.race == 0) {
			return std::nullopt;
		}
		const auto finite = [](float a_v) { return std::isfinite(a_v); };
		if (!std::ranges::all_of(msg.weight, finite) || !std::ranges::all_of(msg.sliders, finite) ||
			!std::ranges::all_of(msg.morphs, [&](const FaceMorph& m) { return finite(m.value); }) ||
			!std::ranges::all_of(msg.bones, [&](const FaceBone& b) { return std::ranges::all_of(b.position, finite) && std::ranges::all_of(b.rotation, finite) && std::ranges::all_of(b.scale, finite); })) {
			return std::nullopt;
		}
		// Body weight is a mix of three, each 0..1 in the game's own menus; it is what every receiver applies
		// (Face::MakeBase), so a modified game's 7 or -3 is brought back into range rather than deforming bodies.
		for (float& v : msg.weight) {
			v = std::clamp(v, 0.0f, 1.0f);
		}
		return msg;
	}

	inline void WriteSeat(Writer& a_w, const Seat& a_seat)
	{
		a_w.U32(a_seat.ref);
		a_w.U32(a_seat.base);
		a_w.F32(a_seat.x);
		a_w.F32(a_seat.y);
		a_w.F32(a_seat.z);
	}

	inline Seat ReadSeat(Reader& a_r)
	{
		Seat seat;
		seat.ref = a_r.U32();
		seat.base = a_r.U32();
		seat.x = a_r.F32();
		seat.y = a_r.F32();
		seat.z = a_r.F32();
		return seat;
	}

	// kReportNpcSeat or kNpcSeat.
	inline std::vector<std::uint8_t> Encode(const NpcSeat& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.refId);
		w.U8(a_msg.seat ? 1 : 0);
		if (a_msg.seat) {
			WriteSeat(w, *a_msg.seat);
		}
		return w.Data();
	}

	inline std::optional<NpcSeat> DecodeNpcSeat(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		NpcSeat msg;
		msg.playerId = r.U32();
		msg.refId = r.U32();
		const auto seated = r.U8();
		if (seated == 1) {
			msg.seat = ReadSeat(r);
		}
		if (!r.Ok() || !r.AtEnd() || seated > 1 || !IsActorRef(msg.refId) || (msg.seat && !msg.seat->Valid())) {
			return std::nullopt;
		}
		return msg;
	}

	// kReportNpcName or kNpcName.
	inline std::vector<std::uint8_t> Encode(const NpcName& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.refId);
		w.U8(a_msg.changed ? 1 : 0);
		w.Str(a_msg.name, MAX_NPC_NAME_LENGTH);
		return w.Data();
	}

	inline std::optional<NpcName> DecodeNpcName(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		NpcName msg;
		msg.playerId = r.U32();
		msg.refId = r.U32();
		const auto changed = r.U8();
		msg.name = r.Str(MAX_NPC_NAME_LENGTH);
		if (!r.Ok() || !r.AtEnd() || changed > 1 || !IsActorRef(msg.refId)) {
			return std::nullopt;
		}
		msg.changed = changed != 0;
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const NpcEquipment& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.refId);
		const auto count = (std::min)(a_msg.items.size(), MAX_EQUIPMENT);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.items[i]);
		}
		// 83: a byte (bit 0: the actor's mods follow; bit 1: they changed where it runs, modsChanged), the mods (a count, then
		// each mod, its attach index and rank), the frame. More mods than MAX_ACTOR_MODS are not said at all (modsRead off): a
		// part of a robot's build would be another robot.
		const bool mods = a_msg.modsRead && a_msg.actorMods.size() <= MAX_ACTOR_MODS;
		w.U8(static_cast<std::uint8_t>(mods ? (a_msg.modsChanged ? 3 : 1) : 0));
		if (mods) {
			w.U8(static_cast<std::uint8_t>(a_msg.actorMods.size()));
			for (const auto& mod : a_msg.actorMods) {
				w.U32(mod.mod);
				w.U8(mod.index);
				w.U8(mod.rank);
			}
		}
		w.U32(a_msg.frame);
		// 0.25.0: a byte (bit 0: the rolled gear follows), then what it carries (a count, the items), the mods of its worn
		// items (a count, then each item, its template index and its mods) and how many it holds of each throwable (a count,
		// then each item and a u16). Not said when a list is longer than the wire
		// carries (items cut above would make a list that is not everything it has).
		const bool rolled = a_msg.rolledRead && a_msg.items.size() <= MAX_EQUIPMENT && a_msg.carried.size() <= MAX_EQUIPMENT;
		w.U8(static_cast<std::uint8_t>(rolled ? 1 : 0));
		if (rolled) {
			w.U8(static_cast<std::uint8_t>(a_msg.carried.size()));
			for (const auto item : a_msg.carried) {
				w.U32(item);
			}
			// One entry for each worn item that has mods (one for an item not worn, or a second for the same item, is not).
			std::vector<const ItemMods*> worn;
			for (const auto& entry : a_msg.mods) {
				if (worn.size() < MAX_EQUIPMENT && std::ranges::contains(a_msg.items, entry.item) &&
					std::ranges::none_of(worn, [&](const ItemMods* a_other) { return a_other->item == entry.item; })) {
					worn.push_back(&entry);
				}
			}
			w.U8(static_cast<std::uint8_t>(worn.size()));
			for (const auto entry : worn) {
				w.U32(entry->item);
				w.U16(entry->templateIndex);
				const auto modCount = (std::min)(entry->mods.size(), MAX_ITEM_MODS);
				w.U8(static_cast<std::uint8_t>(modCount));
				for (std::size_t i = 0; i < modCount; ++i) {
					w.U32(entry->mods[i].mod);
					w.U8(entry->mods[i].index);
					w.U8(entry->mods[i].rank);
				}
			}
			// How many of each throwable (an item of the lists above, once, at least one; the rest are not sent).
			std::vector<const ItemCount*> counts;
			for (const auto& entry : a_msg.counts) {
				if (counts.size() < MAX_EQUIPMENT && entry.count != 0 && (std::ranges::contains(a_msg.items, entry.item) || std::ranges::contains(a_msg.carried, entry.item)) &&
					std::ranges::none_of(counts, [&](const ItemCount* a_other) { return a_other->item == entry.item; })) {
					counts.push_back(&entry);
				}
			}
			w.U8(static_cast<std::uint8_t>(counts.size()));
			for (const auto entry : counts) {
				w.U32(entry->item);
				w.U16(entry->count);
			}
		}
		return w.Data();
	}

	inline std::optional<NpcEquipment> DecodeNpcEquipment(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		NpcEquipment msg;
		msg.playerId = r.U32();
		msg.refId = r.U32();
		const auto count = r.U8();
		if (count > MAX_EQUIPMENT) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < count && r.Ok(); ++i) {
			msg.items.push_back(r.U32());
		}
		const auto flags = r.U8();
		if (!r.Ok() || (flags >> 2) != 0 || flags == 2) {  // a change of mods that aren't said: nobody sends that
			return std::nullopt;
		}
		msg.modsRead = (flags & 1) != 0;
		msg.modsChanged = (flags & 2) != 0;
		if (msg.modsRead) {
			const auto mods = r.U8();
			if (mods > MAX_ACTOR_MODS) {
				return std::nullopt;
			}
			for (std::uint8_t i = 0; i < mods && r.Ok(); ++i) {
				ItemMod mod;
				mod.mod = r.U32();
				mod.index = r.U8();
				mod.rank = r.U8();
				if (!IsShareableRef(mod.mod)) {
					return std::nullopt;
				}
				msg.actorMods.push_back(mod);
			}
		}
		msg.frame = r.U32();
		const auto rolled = r.U8();
		if (!r.Ok() || rolled > 1) {
			return std::nullopt;
		}
		msg.rolledRead = rolled == 1;
		if (msg.rolledRead) {
			const auto carried = r.U8();
			if (carried > MAX_EQUIPMENT) {
				return std::nullopt;
			}
			for (std::uint8_t i = 0; i < carried && r.Ok(); ++i) {
				msg.carried.push_back(r.U32());
			}
			const auto modded = r.U8();
			if (modded > MAX_EQUIPMENT) {
				return std::nullopt;
			}
			for (std::uint8_t i = 0; i < modded && r.Ok(); ++i) {
				ItemMods entry;
				entry.item = r.U32();
				entry.templateIndex = r.U16();
				const auto modCount = r.U8();
				// Only for a worn item, once.
				if (modCount > MAX_ITEM_MODS || !std::ranges::contains(msg.items, entry.item) ||
					std::ranges::any_of(msg.mods, [&](const ItemMods& a_other) { return a_other.item == entry.item; })) {
					return std::nullopt;
				}
				for (std::uint8_t m = 0; m < modCount && r.Ok(); ++m) {
					ItemMod mod;
					mod.mod = r.U32();
					mod.index = r.U8();
					mod.rank = r.U8();
					if (!IsShareableRef(mod.mod)) {
						return std::nullopt;
					}
					entry.mods.push_back(mod);
				}
				msg.mods.push_back(std::move(entry));
			}
			const auto counted = r.U8();
			if (counted > MAX_EQUIPMENT) {
				return std::nullopt;
			}
			for (std::uint8_t i = 0; i < counted && r.Ok(); ++i) {
				ItemCount entry;
				entry.item = r.U32();
				entry.count = r.U16();
				// An item it has (worn or carried), once, at least one of it.
				if (entry.count == 0 || (!std::ranges::contains(msg.items, entry.item) && !std::ranges::contains(msg.carried, entry.item)) ||
					std::ranges::any_of(msg.counts, [&](const ItemCount& a_other) { return a_other.item == entry.item; })) {
					return std::nullopt;
				}
				msg.counts.push_back(entry);
			}
		}
		if (!r.Ok() || !r.AtEnd() || !IsActorRef(msg.refId) || (msg.frame != 0 && !IsShareableRef(msg.frame))) {
			return std::nullopt;
		}
		return msg;
	}

	// The filled slots' NPCs in mask order, then the factions.
	inline std::vector<std::uint8_t> Encode(const NpcIdentity& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.refId);
		w.U32(a_msg.originalBase);
		w.U16(a_msg.level);
		w.U8(a_msg.flags);
		const auto mask = static_cast<std::uint16_t>(a_msg.mask & ((1u << IDENTITY_TEMPLATES) - 1));
		w.U16(mask);
		for (std::size_t i = 0; i < IDENTITY_TEMPLATES; ++i) {
			if (mask & (1u << i)) {
				w.U32(a_msg.templates[i]);
			}
		}
		const auto count = (std::min)(a_msg.factions.size(), MAX_IDENTITY_FACTIONS);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.factions[i].faction);
			w.U8(static_cast<std::uint8_t>(a_msg.factions[i].rank));
		}
		return w.Data();
	}

	// An NPC the session names, a level of at most MAX_IDENTITY_LEVEL, slots only with the NPC it was placed as, and
	// factions only when flagged, none 0 and none twice. A slot's NPC may be 0 (a translation had none for it).
	inline std::optional<NpcIdentity> DecodeNpcIdentity(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		NpcIdentity msg;
		msg.playerId = r.U32();
		msg.refId = r.U32();
		msg.originalBase = r.U32();
		msg.level = r.U16();
		msg.flags = r.U8();
		msg.mask = r.U16();
		if (!r.Ok() || msg.mask >= (1u << IDENTITY_TEMPLATES) || (msg.flags & ~NpcIdentity::ALL_FLAGS) != 0) {
			return std::nullopt;
		}
		for (std::size_t i = 0; i < IDENTITY_TEMPLATES; ++i) {
			if (msg.mask & (1u << i)) {
				msg.templates[i] = r.U32();
			}
		}
		const auto count = r.U8();
		if (count > MAX_IDENTITY_FACTIONS) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < count && r.Ok(); ++i) {
			FactionRank entry;
			entry.faction = r.U32();
			entry.rank = static_cast<std::int8_t>(r.U8());
			if (entry.faction == 0 || std::ranges::any_of(msg.factions, [&](const FactionRank& a_other) { return a_other.faction == entry.faction; })) {
				return std::nullopt;
			}
			msg.factions.push_back(entry);
		}
		const bool listed = (msg.flags & (NpcIdentity::kFactions | NpcIdentity::kVendorFactions)) != 0;
		if ((msg.flags & NpcIdentity::kFactions) != 0 && (msg.flags & NpcIdentity::kVendorFactions) != 0) {
			return std::nullopt;
		}
		if (!r.Ok() || !r.AtEnd() || !IsActorRef(msg.refId) || msg.level > MAX_IDENTITY_LEVEL || (msg.mask != 0 && msg.originalBase == 0) ||
			(!listed && (!msg.factions.empty() || (msg.flags & NpcIdentity::kFactionsCut) != 0))) {
			return std::nullopt;
		}
		return msg;
	}

	// kNpcIdentities: a joiner's catch-up of the session's rolls, up to MAX_IDENTITIES_PER_PACKET in one packet (the
	// sender splits more), each a kNpcIdentity packet as it would go alone. One reliable send per packet, not per roll.
	inline constexpr std::size_t MAX_IDENTITIES_PER_PACKET = 16;

	inline std::vector<std::uint8_t> Encode(const std::vector<NpcIdentity>& a_msg)
	{
		Writer     w{ MessageType::kNpcIdentities };
		const auto count = (std::min)(a_msg.size(), MAX_IDENTITIES_PER_PACKET);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.Bytes(Encode(a_msg[i], MessageType::kNpcIdentity));
		}
		return w.Data();
	}

	inline std::optional<std::vector<NpcIdentity>> DecodeNpcIdentities(std::span<const std::uint8_t> a_data)
	{
		Reader     r{ a_data };
		r.Type();
		const auto count = r.U8();
		if (!r.Ok() || count > MAX_IDENTITIES_PER_PACKET) {
			return std::nullopt;
		}
		std::vector<NpcIdentity> out;
		out.reserve(count);
		for (std::uint8_t i = 0; i < count; ++i) {
			const auto packet = r.Bytes(0xFFFF);
			if (!r.Ok() || PeekType(packet) != MessageType::kNpcIdentity) {
				return std::nullopt;
			}
			auto identity = DecodeNpcIdentity(packet);
			if (!identity) {
				return std::nullopt;
			}
			out.push_back(std::move(*identity));
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return out;
	}

	// The session's NPC level and legendary chance multiplier (protocol 57, common/SessionLevel.h): what every game rolls
	// a leveled NPC at, server -> client whenever either changes and after the welcome. 0 = none for either (the host's
	// rule is "own": each game its own player's level, or its own difficulty's multiplier).
	inline constexpr std::size_t MAX_SESSION_ROLLS = 4096;  // the NPC rolls the server keeps for a session

	struct SessionWorld
	{
		std::uint16_t level = 0;
		std::uint16_t legendaryMult = 0;  // thousandths (1000 = 1x, Normal's), 0 = none

		bool operator==(const SessionWorld&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const SessionWorld& a_msg)
	{
		Writer w{ MessageType::kSessionWorld };
		w.U16(a_msg.level);
		w.U16(a_msg.legendaryMult);
		return w.Data();
	}

	inline std::optional<SessionWorld> DecodeSessionWorld(std::span<const std::uint8_t> a_data)
	{
		Reader       r{ a_data };
		r.Type();
		SessionWorld msg;
		msg.level = r.U16();
		msg.legendaryMult = r.U16();
		if (!r.Ok() || !r.AtEnd() || msg.level > MAX_IDENTITY_LEVEL || msg.legendaryMult > MAX_LEGENDARY_MULT) {
			return std::nullopt;
		}
		return msg;
	}

	// How many times a plugin's NPC died in the session (protocol 57, docs/SHARED-ROLLS.md): its roll's seed takes it, so
	// one a cell reset brings back is rolled anew, the same in every game. Server -> client: each accepted death to every
	// game (the reporter's too) and a joiner all of them; the session file keeps them. At most MAX_SESSION_ROLLS NPCs.
	struct RollLife
	{
		std::uint32_t refId = 0;
		std::uint16_t lives = 0;

		bool operator==(const RollLife&) const = default;
	};

	// Generic list packets: a count byte followed by fixed-size entries.
	template <class T, class WriteFn>
	std::vector<std::uint8_t> EncodeList(MessageType a_type, const std::vector<T>& a_items, WriteFn a_write)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_items.size(), MAX_ACTORS_PER_PACKET);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			a_write(w, a_items[i]);
		}
		return w.Data();
	}

	template <class T, class ReadFn>
	std::optional<std::vector<T>> DecodeList(std::span<const std::uint8_t> a_data, ReadFn a_read)
	{
		Reader r{ a_data };
		r.Type();
		const auto count = r.U8();
		if (count > MAX_ACTORS_PER_PACKET) {
			return std::nullopt;
		}
		std::vector<T> items;
		items.reserve(count);
		for (std::uint8_t i = 0; i < count && r.Ok(); ++i) {
			items.push_back(a_read(r));
		}
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return items;
	}

	// Up to MAX_ACTORS_PER_PACKET entries (the sender splits more).
	inline std::vector<std::uint8_t> Encode(const std::vector<RollLife>& a_msg)
	{
		return EncodeList(MessageType::kRollLives, a_msg, [](Writer& w, const RollLife& a) { w.U32(a.refId); w.U16(a.lives); });
	}

	// Plugins' NPCs (no spawn, no runtime form), each once, each of at least one life.
	inline std::optional<std::vector<RollLife>> DecodeRollLives(std::span<const std::uint8_t> a_data)
	{
		auto lives = DecodeList<RollLife>(a_data, [](Reader& r) {
			RollLife a;
			a.refId = r.U32();
			a.lives = r.U16();
			return a;
		});
		if (!lives) {
			return std::nullopt;
		}
		for (std::size_t i = 0; i < lives->size(); ++i) {
			const auto& entry = (*lives)[i];
			if (!IsShareableRef(entry.refId) || entry.lives == 0 ||
				std::any_of(lives->begin(), lives->begin() + static_cast<std::ptrdiff_t>(i), [&](const RollLife& a_other) { return a_other.refId == entry.refId; })) {
				return std::nullopt;
			}
		}
		return lives;
	}

	inline std::vector<std::uint8_t> Encode(const std::vector<ActorClaim>& a_msg)
	{
		return EncodeList(MessageType::kClaimActors, a_msg, [](Writer& w, const ActorClaim& a) { w.U32(a.refId); w.U8(std::to_underlying(a.reason)); w.U8(a.essential ? 1 : 0); });
	}

	inline auto DecodeClaims(std::span<const std::uint8_t> a_data)
	{
		bool flagsKnown = true;  // the essential byte is 0 or 1
		auto claims = DecodeList<ActorClaim>(a_data, [&](Reader& r) {
			ActorClaim a;
			a.refId = r.U32();
			a.reason = static_cast<ClaimReason>(r.U8());
			const auto essential = r.U8();
			flagsKnown = flagsKnown && essential <= 1;
			a.essential = essential != 0;
			return a;
		});
		if (claims && (!flagsKnown || !std::ranges::all_of(*claims, [](const ActorClaim& a) { return a.reason <= ClaimReason::kCompanion; }))) {
			return decltype(claims){};
		}
		return claims;
	}

	// kReleaseActors
	inline std::vector<std::uint8_t> EncodeRelease(const std::vector<std::uint32_t>& a_msg)
	{
		return EncodeList(MessageType::kReleaseActors, a_msg, [](Writer& w, std::uint32_t a) { w.U32(a); });
	}

	inline auto DecodeRelease(std::span<const std::uint8_t> a_data)
	{
		return DecodeList<std::uint32_t>(a_data, [](Reader& r) { return r.U32(); });
	}

	inline std::vector<std::uint8_t> Encode(const std::vector<ActorOwner>& a_msg)
	{
		return EncodeList(MessageType::kActorOwners, a_msg, [](Writer& w, const ActorOwner& a) { w.U32(a.refId); w.U32(a.playerId); });
	}

	inline auto DecodeOwners(std::span<const std::uint8_t> a_data)
	{
		return DecodeList<ActorOwner>(a_data, [](Reader& r) { ActorOwner a; a.refId = r.U32(); a.playerId = r.U32(); return a; });
	}

	// Companions (protocol 65): one owner per companion, the first to recruit them. The sender's game reports an NPC its
	// Followers quest's aliases (Companion, DogmeatCompanion) hold now, or no longer hold (kReportCompanion), and the server
	// keeps the book (common/CompanionBook.h): the first to recruit an NPC is its owner until their game lets it go, or they
	// leave (a crashed or disconnected owner's companion is held for them for a while, then free). The answer names the
	// owner (kCompanionOwner); a game whose recruit was refused dismisses its copy (src/game/Companions.cpp).
	struct CompanionReport
	{
		std::uint32_t refId = 0;
		bool          recruited = false;  // the aliases hold it now; false: they let it go (a dismissal, a load without it)
	};

	enum class CompanionState : std::uint8_t
	{
		kFree = 0,   // nobody's (playerId 0)
		kOwner = 1,  // playerId's companion, and they are here
		kHeld = 2,   // playerId's, and they left: kept for them until the hold is up, then free
		kFull = 3,   // to the reporter alone: refused, they have as many companions as the server keeps for one player
	};

	struct CompanionOwner
	{
		std::uint32_t  refId = 0;
		std::uint32_t  playerId = 0;  // the owner (0 with kFree and kFull)
		CompanionState state = CompanionState::kFree;
	};

	inline std::vector<std::uint8_t> Encode(const CompanionReport& a_msg, MessageType a_type = MessageType::kReportCompanion)
	{
		Writer w{ a_type };
		w.U32(a_msg.refId);
		w.U8(a_msg.recruited ? 1 : 0);
		return w.Data();
	}

	inline std::optional<CompanionReport> DecodeCompanionReport(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		CompanionReport msg;
		msg.refId = r.U32();
		const auto recruited = r.U8();
		if (!r.Ok() || !r.AtEnd() || recruited > 1 || !IsActorRef(msg.refId)) {
			return std::nullopt;
		}
		msg.recruited = recruited != 0;
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const CompanionOwner& a_msg, MessageType a_type = MessageType::kCompanionOwner)
	{
		Writer w{ a_type };
		w.U32(a_msg.refId);
		w.U32(a_msg.playerId);
		w.U8(std::to_underlying(a_msg.state));
		return w.Data();
	}

	inline std::optional<CompanionOwner> DecodeCompanionOwner(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		CompanionOwner msg;
		msg.refId = r.U32();
		msg.playerId = r.U32();
		const auto state = r.U8();
		if (!r.Ok() || !r.AtEnd() || state > std::to_underlying(CompanionState::kFull) || !IsActorRef(msg.refId)) {
			return std::nullopt;
		}
		msg.state = static_cast<CompanionState>(state);
		// Nobody's and a full reporter's name no owner; an owner's and a held one's name one.
		if ((msg.state == CompanionState::kFree || msg.state == CompanionState::kFull) != (msg.playerId == 0)) {
			return std::nullopt;
		}
		return msg;
	}

	// Settlement attacks (common/AttackBook.h): an attack on the host's settlement is the host's, and its outcome is the host
	// game's alone. The host's game reports each attack its game runs (a Workshop*Attack quest the story manager starts
	// from WorkshopParent's roll), as it is rolled, as it begins, as its attackers die and as it is over, and the server
	// passes them on (kSettlementAttack): a friend's game runs the same quest at the same settlement as a mirror that never
	// fights or resolves on its own, and stops a roll of its own there. A friend's game reports an attack its own game
	// rolled (kRolled alone) as a question: is that settlement the host's? The server answers from what the host's game
	// said (kSettlementOwner) or asks the host's game (kSettlementAttack to it), whose answer (kReportSettlementOwner) goes
	// to everyone.
	enum class AttackPhase : std::uint8_t
	{
		kRolled = 0,    // the quest runs: its attackers are made, not yet there
		kUnderway = 1,  // the attack began (its start stage is done): the message, the attackers at the settlement
		kDefended = 2,  // its attackers are dead (its done stage is done); the quest still runs
		kOver = 3,      // the quest stopped (the outcome says how)
	};

	enum class AttackOutcome : std::uint8_t
	{
		kNone = 0,      // not over
		kDefended = 1,  // the attackers died (its done stage is done)
		kResolved = 2,  // it began and ended undefended: the game rolled the damage
		kCalledOff = 3, // it ended before it began
	};

	struct SettlementAttack
	{
		std::uint32_t workshop = 0;  // the settlement's workbench (WorkshopScript's reference)
		std::uint32_t quest = 0;     // the attack quest
		std::uint32_t location = 0;  // the location the story event gave the quest (its myLocation alias); 0: none known
		AttackPhase   phase = AttackPhase::kRolled;
		AttackOutcome outcome = AttackOutcome::kNone;
	};

	struct SettlementOwner
	{
		std::uint32_t workshop = 0;  // the settlement's workbench; 0 with hostOwned false: the host left, forget every answer
		bool          hostOwned = false;
	};

	inline std::vector<std::uint8_t> Encode(const SettlementAttack& a_msg, MessageType a_type = MessageType::kReportSettlementAttack)
	{
		Writer w{ a_type };
		w.U32(a_msg.workshop);
		w.U32(a_msg.quest);
		w.U32(a_msg.location);
		w.U8(std::to_underlying(a_msg.phase));
		w.U8(std::to_underlying(a_msg.outcome));
		return w.Data();
	}

	inline std::optional<SettlementAttack> DecodeSettlementAttack(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		SettlementAttack msg;
		msg.workshop = r.U32();
		msg.quest = r.U32();
		msg.location = r.U32();
		const auto phase = r.U8();
		const auto outcome = r.U8();
		// A plugin's workbench, quest and location: a runtime form is one game's alone. A roll may name no quest: a friend's
		// question about a quest of an add-on the reader's game lacks (common/FormTranslate.h), which needs only the workbench.
		const bool questless = msg.quest == 0 && phase == std::to_underlying(AttackPhase::kRolled);
		if (!r.Ok() || !r.AtEnd() || !IsShareableRef(msg.workshop) || (!questless && !IsShareableRef(msg.quest)) || (msg.location != 0 && !IsShareableRef(msg.location)) ||
			phase > std::to_underlying(AttackPhase::kOver) ||
			outcome > std::to_underlying(AttackOutcome::kCalledOff)) {
			return std::nullopt;
		}
		msg.phase = static_cast<AttackPhase>(phase);
		msg.outcome = static_cast<AttackOutcome>(outcome);
		// Only an attack that is over has an outcome, and one that is over has one.
		if ((msg.phase == AttackPhase::kOver) != (msg.outcome != AttackOutcome::kNone)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const SettlementOwner& a_msg, MessageType a_type = MessageType::kReportSettlementOwner)
	{
		Writer w{ a_type };
		w.U32(a_msg.workshop);
		w.U8(a_msg.hostOwned ? 1 : 0);
		return w.Data();
	}

	inline std::optional<SettlementOwner> DecodeSettlementOwner(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		SettlementOwner msg;
		msg.workshop = r.U32();
		const auto owned = r.U8();
		if (!r.Ok() || !r.AtEnd() || owned > 1 || (msg.workshop != 0 && !IsShareableRef(msg.workshop)) || (msg.workshop == 0 && owned != 0)) {
			return std::nullopt;
		}
		msg.hostOwned = owned != 0;
		return msg;
	}

	// The host's settlement figures (src/game/WorkshopNumbers.h): what the workshop bar shows at a settlement the host owns
	// is the host's game's alone. The host's game reports, for each settlement its player owns, the whole numbers its own
	// bar would show (the engine's Workshop getters), the ones that changed since it last told them, at most once a second
	// (kReportBenchNumbers); the server keeps the latest per workbench, from the host's game alone, and tells the others
	// (kBenchNumbers), a joiner all of them. An entry without kHosts: that settlement isn't the host's any more (its
	// figures all 0). No entries at all: every settlement's figures are forgotten (the host's game after its welcome and
	// each load, before it tells them again; the server when the host leaves).
	inline constexpr std::size_t MAX_BENCH_NUMBERS = 64;  // entries in one message (the game has some 40 settlements)

	struct BenchFigures
	{
		enum Flags : std::uint8_t
		{
			kHosts = 1 << 0,         // the host's settlement: the figures are in force
			kFoodShort = 1 << 1,     // the host's bar shows that figure as short (red)
			kWaterShort = 1 << 2,
			kDefenseShort = 1 << 3,
			kBedsShort = 1 << 4,
			kPowerShort = 1 << 5,
			kAllFlags = (1 << 6) - 1,
		};

		std::uint32_t bench = 0;            // the settlement's workbench (WorkshopScript's reference)
		std::uint8_t  flags = 0;
		std::uint16_t power = 0;            // power made
		std::uint16_t powerUsed = 0;        // power its pieces need
		std::uint16_t food = 0;
		std::uint16_t water = 0;
		std::uint16_t defense = 0;
		std::uint16_t beds = 0;
		std::uint16_t population = 0;       // settlers, robots among them
		std::uint8_t  happiness = 0;        // 0 to 100
		std::uint8_t  happinessTarget = 0;  // 0 to 100: where happiness is heading
		// The percent the host's own game shows of a job open there that asks for more of that (the Minutemen's food, water
		// and power jobs, whose target each game works out from its own settlement), plus 1; 0: no such job.
		std::uint8_t foodJob = 0;
		std::uint8_t waterJob = 0;
		std::uint8_t powerJob = 0;

		static constexpr std::uint8_t MAX_JOB = 101;

		bool operator==(const BenchFigures&) const = default;
	};

	struct BenchNumbers
	{
		std::vector<BenchFigures> benches;  // at most MAX_BENCH_NUMBERS, each workbench once; none: forget them all

		bool operator==(const BenchNumbers&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const BenchNumbers& a_msg, MessageType a_type = MessageType::kReportBenchNumbers)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.benches.size(), MAX_BENCH_NUMBERS);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			const auto& figures = a_msg.benches[i];
			w.U32(figures.bench);
			w.U8(figures.flags);
			w.U16(figures.power);
			w.U16(figures.powerUsed);
			w.U16(figures.food);
			w.U16(figures.water);
			w.U16(figures.defense);
			w.U16(figures.beds);
			w.U16(figures.population);
			w.U8(figures.happiness);
			w.U8(figures.happinessTarget);
			w.U8(figures.foodJob);
			w.U8(figures.waterJob);
			w.U8(figures.powerJob);
		}
		return w.Data();
	}

	// None if a workbench isn't a reference every game shares or is named twice, a flag is unknown, happiness or a job's
	// percent is past 100, or an entry without kHosts carries anything (a settlement that isn't the host's has no figures).
	inline std::optional<BenchNumbers> DecodeBenchNumbers(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		const auto count = r.U8();
		if (!r.Ok() || count > MAX_BENCH_NUMBERS) {
			return std::nullopt;
		}
		BenchNumbers msg;
		msg.benches.reserve(count);
		for (std::uint8_t i = 0; i < count; ++i) {
			BenchFigures figures;
			figures.bench = r.U32();
			figures.flags = r.U8();
			figures.power = r.U16();
			figures.powerUsed = r.U16();
			figures.food = r.U16();
			figures.water = r.U16();
			figures.defense = r.U16();
			figures.beds = r.U16();
			figures.population = r.U16();
			figures.happiness = r.U8();
			figures.happinessTarget = r.U8();
			figures.foodJob = r.U8();
			figures.waterJob = r.U8();
			figures.powerJob = r.U8();
			if (figures.foodJob > BenchFigures::MAX_JOB || figures.waterJob > BenchFigures::MAX_JOB || figures.powerJob > BenchFigures::MAX_JOB) {
				return std::nullopt;
			}
			if (!r.Ok() || !IsShareableRef(figures.bench) || (figures.flags & ~BenchFigures::kAllFlags) != 0 || figures.happiness > 100 || figures.happinessTarget > 100 ||
				std::ranges::any_of(msg.benches, [&](const BenchFigures& a_other) { return a_other.bench == figures.bench; })) {
				return std::nullopt;
			}
			if ((figures.flags & BenchFigures::kHosts) == 0 && figures != BenchFigures{ .bench = figures.bench }) {
				return std::nullopt;
			}
			msg.benches.push_back(figures);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// The pieces of one of the host's settlements that have a settler (common/TakenPieces.h): stores, crops, beds, guard posts.
	// Each is a piece the host's game built (its own id there, as WorkshopRequest::target) or one of the settlement's own.
	// More than this is cut (4 KB at most).
	inline constexpr std::size_t MAX_TAKEN_PIECES = 1024;

	struct TakenPieces
	{
		std::uint32_t              bench = 0;  // the settlement's workbench (a plugin's reference); 0, with no pieces: forget them all
		std::vector<std::uint32_t> pieces;     // ascending, each once

		bool operator==(const TakenPieces&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const TakenPieces& a_msg, MessageType a_type = MessageType::kReportTakenPieces)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.pieces.size(), MAX_TAKEN_PIECES);
		w.U32(a_msg.bench);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.pieces[i]);
		}
		return w.Data();
	}

	// None if the workbench is no plugin's reference (or 0 with pieces), a piece is no reference of the world or the
	// workbench itself, or they don't ascend.
	inline std::optional<TakenPieces> DecodeTakenPieces(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		TakenPieces msg;
		msg.bench = r.U32();
		const auto count = r.U16();
		if (!r.Ok() || count > MAX_TAKEN_PIECES || (msg.bench != 0 && !IsShareableRef(msg.bench)) || (msg.bench == 0 && count != 0)) {
			return std::nullopt;
		}
		msg.pieces.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			const auto piece = r.U32();
			if (!r.Ok() || !(IsRuntimeRef(piece) || IsShareableRef(piece)) || piece == msg.bench || (!msg.pieces.empty() && piece <= msg.pieces.back())) {
				return std::nullopt;
			}
			msg.pieces.push_back(piece);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// The settlers of the host's settlements (common/SettlerRoster.h): the host's game names, for each settlement it owns,
	// the settlers it has loaded there (a plugin's NPC or a spawn, as the session knows them; NpcSync streams their states),
	// whenever that list changes, and an empty list once there are none. The server keeps the latest per workbench, tells
	// the others each change and a joiner all of them, and forgets them all when the host's game leaves or loads (bench 0).
	// A friend's game offers workshop mode's Command on those at that settlement (a job for one is a request the host's
	// game judges: SettlerRequests.h), not only on the settlers its own save holds.
	// A settlement holds about twenty in the base game, and population mods raise that past a hundred. 64 up to 0.30, 512 from 0.31.0
	// (2 KB at most). More is cut, in the host's order.
	inline constexpr std::size_t MAX_BENCH_SETTLERS = 512;

	struct BenchSettlers
	{
		std::uint32_t              bench = 0;  // the settlement's workbench (a plugin's reference); 0, with no settlers: forget them all
		std::vector<std::uint32_t> settlers;   // at most MAX_BENCH_SETTLERS NPCs as the session knows them (Protocol::IsActorRef), each once

		bool operator==(const BenchSettlers&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const BenchSettlers& a_msg, MessageType a_type = MessageType::kReportSettlers)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.settlers.size(), MAX_BENCH_SETTLERS);
		w.U32(a_msg.bench);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.settlers[i]);
		}
		return w.Data();
	}

	// None if the workbench is no plugin's reference (or 0 with settlers), a settler is no NPC the session can name, or one
	// is named twice.
	inline std::optional<BenchSettlers> DecodeBenchSettlers(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		BenchSettlers msg;
		msg.bench = r.U32();
		const auto count = r.U16();
		if (!r.Ok() || count > MAX_BENCH_SETTLERS || (msg.bench != 0 && !IsShareableRef(msg.bench)) || (msg.bench == 0 && count != 0)) {
			return std::nullopt;
		}
		msg.settlers.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			const auto settler = r.U32();
			if (!r.Ok() || !IsActorRef(settler) || settler == msg.bench || std::ranges::find(msg.settlers, settler) != msg.settlers.end()) {
				return std::nullopt;
			}
			msg.settlers.push_back(settler);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// The settlers of one of the host's settlements, loaded or not, and the job each does (common/SettlerJobs.h).
	struct SettlerJob
	{
		// The workshop card's names, in the game's order (+2F2E6B0): Unassigned, Food, Safety, Provisioner, Scavenger, a vendor of
		// general goods, a clinic, clothing, armor, weapons or drinks, Miscellaneous.
		static constexpr std::uint8_t JOBS = 12;
		static constexpr std::uint8_t JOB_UNKNOWN = 0xFF;  // its settlement hasn't been loaded since the host's game began

		std::uint32_t settler = 0;  // as the session knows it (IsActorRef)
		std::uint8_t  job = JOB_UNKNOWN;

		bool operator==(const SettlerJob&) const = default;
	};

	struct SettlerJobs
	{
		std::uint32_t           bench = 0;  // the settlement's workbench (a plugin's reference); 0, with no settlers: forget them all
		std::vector<SettlerJob> settlers;   // at most MAX_BENCH_SETTLERS, ascending, each once

		bool operator==(const SettlerJobs&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const SettlerJobs& a_msg, MessageType a_type = MessageType::kReportSettlerJobs)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.settlers.size(), MAX_BENCH_SETTLERS);
		w.U32(a_msg.bench);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.settlers[i].settler);
			w.U8(a_msg.settlers[i].job);
		}
		return w.Data();
	}

	// None if the workbench is no plugin's reference (or 0 with settlers), a settler is no NPC the session can name, a job is
	// none of the game's, or the settlers don't ascend.
	inline std::optional<SettlerJobs> DecodeSettlerJobs(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		SettlerJobs msg;
		msg.bench = r.U32();
		const auto count = r.U16();
		if (!r.Ok() || count > MAX_BENCH_SETTLERS || (msg.bench != 0 && !IsShareableRef(msg.bench)) || (msg.bench == 0 && count != 0)) {
			return std::nullopt;
		}
		msg.settlers.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			const auto settler = r.U32();
			const auto job = r.U8();
			if (!r.Ok() || !IsActorRef(settler) || settler == msg.bench || (job >= SettlerJob::JOBS && job != SettlerJob::JOB_UNKNOWN) ||
				(!msg.settlers.empty() && settler <= msg.settlers.back().settler)) {
				return std::nullopt;
			}
			msg.settlers.push_back({ settler, job });
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// The host's settlements (src/game/SettlerTransfers.h): the host's game names the workbench of every settlement its player
	// owns, and its player's Local Leader rank, whenever either changes. The server keeps the latest, tells the others and a
	// joiner, and has them forget it (none) when the host's game leaves. A friend's game at a settlement the host's game runs
	// shows those settlements in the caravan menu (a supply line's or a move's list), and the host's rank where workshop mode
	// asks for its player's (a supply line needs Local Leader): the host's game does the work, so its player's perk counts.
	// The base game and its DLC have about fifty, and settlement mods add their own. 128 with a one-byte count up to 0.30,
	// 256 with a two-byte count from 0.31.0 (as many as the server's tables keep, SettlerRoster::MAX_BENCHES).
	inline constexpr std::size_t MAX_HOST_SETTLEMENTS = 256;

	struct HostSettlements
	{
		std::uint8_t               localLeader = 0;  // the host's player's Local Leader rank (0: none)
		std::vector<std::uint32_t> benches;          // the workbenches (plugins' references), each once, ascending; none: forget them

		bool operator==(const HostSettlements&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const HostSettlements& a_msg, MessageType a_type = MessageType::kReportHostSettlements)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.benches.size(), MAX_HOST_SETTLEMENTS);
		w.U8(a_msg.localLeader);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.benches[i]);
		}
		return w.Data();
	}

	// None if a workbench is no plugin's reference, or they are not each once in ascending order.
	inline std::optional<HostSettlements> DecodeHostSettlements(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		HostSettlements msg;
		msg.localLeader = r.U8();
		const auto count = r.U16();
		if (!r.Ok() || count > MAX_HOST_SETTLEMENTS) {
			return std::nullopt;
		}
		msg.benches.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			const auto bench = r.U32();
			if (!r.Ok() || !IsShareableRef(bench) || (!msg.benches.empty() && bench <= msg.benches.back())) {
				return std::nullopt;
			}
			msg.benches.push_back(bench);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// Whose settlement it is (common/SettlementRunners.h). Every game names the settlements its player owns, with the place of
	// each one's workbench, so the server can tell whether anybody stands there; the server answers everyone with those a friend's
	// game runs. The host's own are not in that list: they are the host's, as a settlement in no list is.
	struct OwnSettlement
	{
		std::uint32_t bench = 0;       // the workbench (a plugin's reference)
		std::uint32_t cell = 0;        // its interior cell, or 0 outside
		std::uint32_t worldspace = 0;  // ...and then its worldspace
		float         x = 0.0f;
		float         y = 0.0f;
		float         z = 0.0f;

		[[nodiscard]] bool Valid() const
		{
			return IsShareableRef(bench) && (cell != 0) != (worldspace != 0) && InWorld(x) && InWorld(y) && InWorld(z);
		}

		bool operator==(const OwnSettlement&) const = default;
	};

	// A raid of Nuka-World's on a settlement, in one player's world (common/RaidBook.h).
	struct SettlementRaid
	{
		std::uint32_t              bench = 0;   // the raided workbench
		std::uint32_t              raider = 0;  // whose raid it is (server -> client; a game's own report has none)
		std::vector<std::uint32_t> settlers;    // at most MAX_RAID_SETTLERS plugins' references, ascending, each once
		// (client -> server) It is over, and settlers are those who died in it: told so that the server can judge its player's word on
		// a death of that raid, whenever that comes. It protects nobody.
		bool over = false;

		bool operator==(const SettlementRaid&) const = default;
	};

	inline constexpr std::size_t MAX_RAIDS_EACH = 8;       // underway, of one player
	inline constexpr std::size_t MAX_PAST_RAIDS = 64;      // over, of one player: a workbench each
	inline constexpr std::size_t MAX_RAIDS = 32;           // underway, in the session
	inline constexpr std::size_t MAX_RAID_SETTLERS = 512;  // of one raid

	enum class RaidEnd : std::uint8_t
	{
		kUnderway,
		kWon,
		kFailed,
		kCalledOff,
		kForgotten,  // no longer underway, and nothing to say about it: its raider left, or loaded a save without it
	};

	struct RaidGoal
	{
		std::uint16_t index = 0;  // the objective's
		std::string   text;       // the raider's own text of it; none: their game couldn't read it

		bool operator==(const RaidGoal&) const = default;
	};

	inline constexpr std::size_t MAX_RAID_GOALS = 16;
	inline constexpr std::size_t MAX_RAID_GOAL_TEXT = 200;  // bytes of UTF-8

	// What a raid's quest asks of its raider now, or how the raid ended (common/RaidGoals.h).
	struct RaidGoals
	{
		std::uint32_t         raider = 0;  // server -> client; 0 in a game's own report
		std::uint32_t         bench = 0;   // the raided workbench
		std::uint32_t         quest = 0;   // the raid's own quest; 0 if it is of a plugin the session or the receiver lacks (FormTranslate)
		RaidEnd               end = RaidEnd::kUnderway;
		std::vector<RaidGoal> goals;  // shown and not done, ascending by index, each once; none once it ended

		bool operator==(const RaidGoals&) const = default;
	};

	namespace detail
	{
		// Whether a_text is UTF-8 throughout (Name::Decode's rules) with no control character in it: C0, DEL or C1.
		[[nodiscard]] inline bool IsPlainText(std::string_view a_text)
		{
			for (std::size_t at = 0; at < a_text.size();) {
				const auto first = static_cast<unsigned char>(a_text[at]);
				const auto length = first < 0x80 ? 1u : (first & 0xE0) == 0xC0 ? 2u : (first & 0xF0) == 0xE0 ? 3u : (first & 0xF8) == 0xF0 ? 4u : 0u;
				if (length == 0 || length > a_text.size() - at) {
					return false;
				}
				std::uint32_t point = length == 1 ? first : first & (0x7Fu >> length);
				for (std::size_t i = 1; i < length; ++i) {
					const auto next = static_cast<unsigned char>(a_text[at + i]);
					if ((next & 0xC0) != 0x80) {
						return false;
					}
					point = (point << 6) | (next & 0x3Fu);
				}
				constexpr std::array<std::uint32_t, 5> LEAST{ 0, 0, 0x80, 0x800, 0x10000 };  // the smallest that needs so many bytes
				if (point < LEAST[length] || point > 0x10FFFF || (point >= 0xD800 && point <= 0xDFFF) || point < 0x20 || (point >= 0x7F && point < 0xA0)) {
					return false;
				}
				at += length;
			}
			return true;
		}
	}

	inline std::vector<std::uint8_t> Encode(const RaidGoals& a_msg)
	{
		Writer w{ MessageType::kRaidGoals };
		w.U32(a_msg.raider);
		w.U32(a_msg.bench);
		w.U32(a_msg.quest);
		w.U8(static_cast<std::uint8_t>(a_msg.end));
		const auto count = (std::min)(a_msg.goals.size(), MAX_RAID_GOALS);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U16(a_msg.goals[i].index);
			w.LongStr(a_msg.goals[i].text, MAX_RAID_GOAL_TEXT);
		}
		return w.Data();
	}

	// None if the workbench is no plugin's, nor the quest one's or 0, the end is none known, or the goals are too many, not each once in ascending
	// order, or there at all once it ended; or if a text isn't plain (it is refused whole, not mended as Reader::Str does).
	inline std::optional<RaidGoals> DecodeRaidGoals(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		RaidGoals msg;
		msg.raider = r.U32();
		msg.bench = r.U32();
		msg.quest = r.U32();
		const auto end = r.U8();
		const auto count = r.U8();
		if (!r.Ok() || !IsShareableRef(msg.bench) || (msg.quest != 0 && !IsShareableRef(msg.quest)) || end > static_cast<std::uint8_t>(RaidEnd::kForgotten) || count > MAX_RAID_GOALS) {
			return std::nullopt;
		}
		msg.end = static_cast<RaidEnd>(end);
		if (msg.end != RaidEnd::kUnderway && count != 0) {
			return std::nullopt;
		}
		msg.goals.reserve(count);
		for (std::uint8_t i = 0; i < count; ++i) {
			const auto  index = r.U16();
			const auto  bytes = r.Bytes(MAX_RAID_GOAL_TEXT);  // as LongStr wrote it
			std::string text(bytes.begin(), bytes.end());
			if (!r.Ok() || !detail::IsPlainText(text) || (!msg.goals.empty() && index <= msg.goals.back().index)) {
				return std::nullopt;
			}
			msg.goals.push_back({ index, std::move(text) });
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	struct OwnSettlements
	{
		std::vector<OwnSettlement> owned;  // at most MAX_HOST_SETTLEMENTS, each once, ascending; none: the player owns none
		// All raids in the player's world, those underway (at most MAX_RAIDS_EACH) and those over (MAX_PAST_RAIDS), ascending by
		// workbench, one over behind one underway.
		std::vector<SettlementRaid> raids;
		// Which of the two lists the message holds, at least one: a game tells its raids whatever the session shares, and before it
		// has looked at what its player owns.
		bool tellsOwned = true;
		bool tellsRaids = false;

		bool operator==(const OwnSettlements&) const = default;
	};

	namespace detail
	{
		inline void WriteRaid(Writer& a_writer, const SettlementRaid& a_raid, bool a_report)
		{
			a_writer.U32(a_raid.bench);
			if (a_report) {
				a_writer.U8(a_raid.over ? 1 : 0);
			} else {
				a_writer.U32(a_raid.raider);
			}
			const auto count = (std::min)(a_raid.settlers.size(), MAX_RAID_SETTLERS);
			a_writer.U16(static_cast<std::uint16_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				a_writer.U32(a_raid.settlers[i]);
			}
		}

		inline std::optional<SettlementRaid> ReadRaid(Reader& a_reader, bool a_report)
		{
			SettlementRaid raid;
			raid.bench = a_reader.U32();
			if (a_report) {
				const auto over = a_reader.U8();
				if (over > 1) {
					return std::nullopt;
				}
				raid.over = over == 1;
			} else {
				raid.raider = a_reader.U32();
			}
			const auto count = a_reader.U16();
			if (!a_reader.Ok() || !IsShareableRef(raid.bench) || (!a_report && raid.raider == 0) || count > MAX_RAID_SETTLERS) {
				return std::nullopt;
			}
			raid.settlers.reserve(count);
			for (std::uint16_t i = 0; i < count; ++i) {
				const auto settler = a_reader.U32();
				if (!a_reader.Ok() || !IsShareableRef(settler) || (!raid.settlers.empty() && settler <= raid.settlers.back())) {
					return std::nullopt;
				}
				raid.settlers.push_back(settler);
			}
			return raid;
		}
	}

	inline std::vector<std::uint8_t> Encode(const OwnSettlements& a_msg, MessageType a_type = MessageType::kReportOwnSettlements)
	{
		Writer w{ a_type };
		w.U8(static_cast<std::uint8_t>((a_msg.tellsOwned ? 1 : 0) | (a_msg.tellsRaids ? 2 : 0)));
		if (a_msg.tellsOwned) {
			const auto count = (std::min)(a_msg.owned.size(), MAX_HOST_SETTLEMENTS);
			w.U16(static_cast<std::uint16_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				const auto& one = a_msg.owned[i];
				w.U32(one.bench);
				w.U32(one.cell);
				w.U32(one.worldspace);
				w.F32(one.x);
				w.F32(one.y);
				w.F32(one.z);
			}
		}
		if (a_msg.tellsRaids) {
			const auto count = (std::min)(a_msg.raids.size(), MAX_RAIDS_EACH + MAX_PAST_RAIDS);
			w.U16(static_cast<std::uint16_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				detail::WriteRaid(w, a_msg.raids[i], true);
			}
		}
		return w.Data();
	}

	// None if one is no settlement's (OwnSettlement::Valid), there are too many raids, or they are not each once in ascending order.
	inline std::optional<OwnSettlements> DecodeOwnSettlements(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		OwnSettlements msg;
		const auto     lists = r.U8();
		if (!r.Ok() || lists == 0 || lists > 3) {
			return std::nullopt;
		}
		msg.tellsOwned = (lists & 1) != 0;
		msg.tellsRaids = (lists & 2) != 0;
		if (msg.tellsOwned) {
			const auto count = r.U16();
			if (!r.Ok() || count > MAX_HOST_SETTLEMENTS) {
				return std::nullopt;
			}
			msg.owned.reserve(count);
			for (std::uint16_t i = 0; i < count; ++i) {
				OwnSettlement one;
				one.bench = r.U32();
				one.cell = r.U32();
				one.worldspace = r.U32();
				one.x = r.F32();
				one.y = r.F32();
				one.z = r.F32();
				if (!r.Ok() || !one.Valid() || (!msg.owned.empty() && one.bench <= msg.owned.back().bench)) {
					return std::nullopt;
				}
				msg.owned.push_back(one);
			}
		}
		if (msg.tellsRaids) {
			const auto  count = r.U16();
			std::size_t over = 0;
			if (!r.Ok() || count > MAX_RAIDS_EACH + MAX_PAST_RAIDS) {
				return std::nullopt;
			}
			for (std::uint16_t i = 0; i < count; ++i) {
				auto raid = detail::ReadRaid(r, true);
				if (!raid || (!msg.raids.empty() && std::pair{ raid->bench, raid->over } <= std::pair{ msg.raids.back().bench, msg.raids.back().over })) {
					return std::nullopt;
				}
				over += raid->over;
				msg.raids.push_back(std::move(*raid));
			}
			if (over > MAX_PAST_RAIDS || msg.raids.size() - over > MAX_RAIDS_EACH) {
				return std::nullopt;
			}
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	struct SettlementRunner
	{
		std::uint32_t bench = 0;
		std::uint32_t player = 0;  // whose game runs it (they may have left: their pieces stand)

		bool operator==(const SettlementRunner&) const = default;
	};

	inline constexpr std::size_t MAX_SETTLEMENT_RUNNERS = 1024;

	struct SettlementRunners
	{
		std::vector<SettlementRunner> runners;  // at most MAX_SETTLEMENT_RUNNERS, each workbench once, ascending
		std::vector<SettlementRaid>   raids;    // underway, in anybody's world: at most MAX_RAIDS, ascending by workbench, then raider

		bool operator==(const SettlementRunners&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const SettlementRunners& a_msg, MessageType a_type = MessageType::kSettlementRunners)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.runners.size(), MAX_SETTLEMENT_RUNNERS);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.runners[i].bench);
			w.U32(a_msg.runners[i].player);
		}
		const auto raids = (std::min)(a_msg.raids.size(), MAX_RAIDS);
		w.U8(static_cast<std::uint8_t>(raids));
		for (std::size_t i = 0; i < raids; ++i) {
			detail::WriteRaid(w, a_msg.raids[i], false);
		}
		return w.Data();
	}

	// None if a workbench or a settler is no plugin's reference, one has no player, or they are not each once in ascending order.
	inline std::optional<SettlementRunners> DecodeSettlementRunners(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		SettlementRunners msg;
		const auto        count = r.U16();
		if (!r.Ok() || count > MAX_SETTLEMENT_RUNNERS) {
			return std::nullopt;
		}
		msg.runners.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			const auto bench = r.U32();
			const auto player = r.U32();
			if (!r.Ok() || !IsShareableRef(bench) || player == 0 || (!msg.runners.empty() && bench <= msg.runners.back().bench)) {
				return std::nullopt;
			}
			msg.runners.push_back({ bench, player });
		}
		const auto raids = r.U8();
		if (!r.Ok() || raids > MAX_RAIDS) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < raids; ++i) {
			auto raid = detail::ReadRaid(r, false);
			if (!raid || (!msg.raids.empty() && std::pair{ raid->bench, raid->raider } <= std::pair{ msg.raids.back().bench, msg.raids.back().raider })) {
				return std::nullopt;
			}
			msg.raids.push_back(std::move(*raid));
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}
	// What the runner of a settlement had scrapped there of the settlement's own things before the session, or has standing after all
	// (ClearedJunk.h): only what is news, never the whole list.
	inline constexpr std::size_t MAX_CLEARED_PIECES = 512;

	struct ClearedPieces
	{
		std::uint32_t              bench = 0;
		bool                       cleared = true;  // false: they stand in the runner's world
		std::vector<std::uint32_t> pieces;          // plugins' references, 1 to MAX_CLEARED_PIECES, each once, ascending

		bool operator==(const ClearedPieces&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const ClearedPieces& a_msg, MessageType a_type = MessageType::kReportClearedPieces)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.pieces.size(), MAX_CLEARED_PIECES);
		w.U32(a_msg.bench);
		w.U8(a_msg.cleared ? 1 : 0);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.pieces[i]);
		}
		return w.Data();
	}

	// None if the workbench or a piece is no plugin's reference, a piece is the workbench, there is none, or they don't ascend.
	inline std::optional<ClearedPieces> DecodeClearedPieces(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ClearedPieces msg;
		msg.bench = r.U32();
		const auto cleared = r.U8();
		const auto count = r.U16();
		if (!r.Ok() || !IsShareableRef(msg.bench) || cleared > 1 || count == 0 || count > MAX_CLEARED_PIECES) {
			return std::nullopt;
		}
		msg.cleared = cleared != 0;
		msg.pieces.reserve(count);
		for (std::uint16_t i = 0; i < count; ++i) {
			const auto piece = r.U32();
			if (!r.Ok() || !IsShareableRef(piece) || piece == msg.bench || (!msg.pieces.empty() && piece <= msg.pieces.back())) {
				return std::nullopt;
			}
			msg.pieces.push_back(piece);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}


	// VATS and time (src/game/VatsTime.h, common/TimeScaleBook.h). Each game reports whether its player is in VATS (its
	// menu, or a shot playing out) and the global time multiplier it runs at (kReportTimeScale), on each change and again
	// every few seconds (a dropped report is not lost for good); the server
	// keeps the table and sends all of it to the others on each change, and to a joiner after its welcome (kTimeScales),
	// with the host's group VATS speed (bGroupVatsSlowdown, fGroupVatsSpeed; 0: off): while it is on and anyone is in
	// VATS, every game runs at that speed. Protocol 69; no welcome byte changes. Since protocol 81 a report, and each row
	// of the table, ends with the pace the game's own player keeps in it (playerFactor): the others' games step that
	// player's stand-in, and the NPCs that game runs, at the pace they really move at (VatsTime::PlayerRate, WorldRate).
	enum TimeScaleFlags : std::uint8_t
	{
		kTimeVats = 1 << 0,    // in VATS: its menu, or a shot playing out
		kTimeSlowed = 1 << 1,  // its game runs slower than real time (Jet, VATS without real time, the group's slow motion)
	};
	inline constexpr std::uint8_t TIME_SCALE_FLAGS = kTimeVats | kTimeSlowed;
	inline constexpr float        MAX_TIME_MULTIPLIER = 10.0f;    // the console's sgtm can speed a game up; past this is nonsense
	inline constexpr float        MIN_GROUP_VATS_SPEED = 0.05f;   // slower than this, a friend's own game all but stops
	inline constexpr std::size_t  MAX_TIME_SCALES = 64;           // rows in kTimeScales: far more players than a session has
	inline constexpr float        MAX_PLAYER_TIME_FACTOR = 100.0f;  // a player at full speed in VATS's 0.04 is 25; past this is nonsense

	struct TimeScale
	{
		std::uint32_t playerId = 0;  // ignored client -> server
		std::uint8_t  flags = 0;     // TimeScaleFlags
		float         multiplier = 1.0f;
		// How many times its world's pace the game's own player runs at: 1 unless a slowdown paces the player apart from
		// the world (the engine's player slowdown over its world slowdown: Jet), so the player's own rate is multiplier
		// times this. Protocol 81.
		float         playerFactor = 1.0f;

		bool operator==(const TimeScale&) const = default;
	};

	struct TimeScales
	{
		float                  groupSpeed = 0.0f;  // 0: off; else in [MIN_GROUP_VATS_SPEED, 1)
		std::vector<TimeScale> players;

		bool operator==(const TimeScales&) const = default;
	};

	namespace detail
	{
		[[nodiscard]] inline bool TimeScaleOk(std::uint8_t a_flags, float a_multiplier, float a_playerFactor)
		{
			return (a_flags & ~TIME_SCALE_FLAGS) == 0 && std::isfinite(a_multiplier) && a_multiplier >= 0.0f && a_multiplier <= MAX_TIME_MULTIPLIER &&
			       std::isfinite(a_playerFactor) && a_playerFactor >= 0.0f && a_playerFactor <= MAX_PLAYER_TIME_FACTOR;
		}
	}

	inline std::vector<std::uint8_t> Encode(const TimeScale& a_msg, MessageType a_type = MessageType::kReportTimeScale)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U8(a_msg.flags);
		w.F32(a_msg.multiplier);
		w.F32(a_msg.playerFactor);
		return w.Data();
	}

	inline std::optional<TimeScale> DecodeTimeScale(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		TimeScale msg;
		msg.playerId = r.U32();
		msg.flags = r.U8();
		msg.multiplier = r.F32();
		msg.playerFactor = r.F32();
		if (!r.Ok() || !r.AtEnd() || !detail::TimeScaleOk(msg.flags, msg.multiplier, msg.playerFactor)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const TimeScales& a_msg, MessageType a_type = MessageType::kTimeScales)
	{
		Writer w{ a_type };
		w.F32(a_msg.groupSpeed);
		const auto count = (std::min)(a_msg.players.size(), MAX_TIME_SCALES);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.players[i].playerId);
			w.U8(a_msg.players[i].flags);
			w.F32(a_msg.players[i].multiplier);
			w.F32(a_msg.players[i].playerFactor);
		}
		return w.Data();
	}

	inline std::optional<TimeScales> DecodeTimeScales(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		TimeScales msg;
		msg.groupSpeed = r.F32();
		const auto count = r.U8();
		const bool speedOk = msg.groupSpeed == 0.0f || (std::isfinite(msg.groupSpeed) && msg.groupSpeed >= MIN_GROUP_VATS_SPEED && msg.groupSpeed < 1.0f);
		if (!r.Ok() || !speedOk || count > MAX_TIME_SCALES) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < count; ++i) {
			TimeScale row;
			row.playerId = r.U32();
			row.flags = r.U8();
			row.multiplier = r.F32();
			row.playerFactor = r.F32();
			if (!r.Ok() || row.playerId == 0 || !detail::TimeScaleOk(row.flags, row.multiplier, row.playerFactor)) {
				return std::nullopt;
			}
			msg.players.push_back(row);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// Shared quest rewards (common/RewardBook.h, src/game/QuestRewards.cpp): what our player got from a quest that the
	// friends' games never give by running its stages, so that both players get the full reward when either turns it in.
	// A line's (kLine): what a dialogue line's script handed our player (src/game/RewardLines.h: the line's own items,
	// claimed as they came); a turn-in stage's (kStage): what a stage the friends' games skip gave (a StageRules kPays
	// stage: the deliverer's payment is theirs alone, the reward is everyone's), with its quest XP. The server keeps each
	// reward for its run (RewardBook::Ledger), sends it to every other player there now and to one who joins later, once
	// each, and refuses one of the same line or stage another player reported within RewardBook::SAME_TURN_IN (both did
	// it: each game gave its own). Added without a protocol version change: a game or server without them ignores them.
	enum class RewardKind : std::uint8_t
	{
		kLine = 0,   // source: the dialogue line (INFO) whose script gave it
		kStage = 1,  // source: the quest stage that gave it
	};

	struct RewardItem
	{
		std::uint32_t form = 0;
		std::int32_t  count = 0;

		bool operator==(const RewardItem&) const = default;
	};

	inline constexpr std::size_t   MAX_REWARD_ITEMS = 16;
	inline constexpr std::uint32_t MAX_REWARD_XP = 100'000;

	// kReportQuestReward (client -> server: id, playerId and run 0, ignored) or kQuestReward (server -> client: the ledger's
	// id, the player who turned it in, and the server's run).
	struct QuestReward
	{
		std::uint32_t           id = 0;
		std::uint32_t           playerId = 0;
		RewardKind              kind = RewardKind::kLine;
		std::uint32_t           quest = 0;
		std::uint32_t           source = 0;  // the line's INFO (kLine) or the stage (kStage)
		std::uint32_t           xp = 0;
		std::vector<RewardItem> items;
		// The server's run (RewardBook::Ledger: random, non-zero, new each time the server starts): ids are numbered within
		// a run, so a game that stays up through a server's restart (a Steam host's address doesn't change) knows the new
		// run's ids from the old one's.
		std::uint32_t run = 0;

		bool operator==(const QuestReward&) const = default;
	};

	inline std::vector<std::uint8_t> Encode(const QuestReward& a_msg, MessageType a_type = MessageType::kReportQuestReward)
	{
		Writer w{ a_type };
		w.U32(a_msg.id);
		w.U32(a_msg.playerId);
		w.U32(a_msg.run);
		w.U8(std::to_underlying(a_msg.kind));
		w.U32(a_msg.quest);
		w.U32(a_msg.source);
		w.U32(a_msg.xp);
		const auto count = (std::min)(a_msg.items.size(), MAX_REWARD_ITEMS);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.items[i].form);
			w.U32(static_cast<std::uint32_t>(a_msg.items[i].count));
		}
		return w.Data();
	}

	// A reward of something: at least one item or some XP, each item a plugin's form and a count a container change may
	// move, the XP within MAX_REWARD_XP; a line's source an INFO of a plugin, a stage's a stage number. From the server, an
	// id, the player who turned it in and the server's run.
	inline std::optional<QuestReward> DecodeQuestReward(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		const auto type = r.Type();
		QuestReward msg;
		msg.id = r.U32();
		msg.playerId = r.U32();
		msg.run = r.U32();
		const auto kind = r.U8();
		msg.quest = r.U32();
		msg.source = r.U32();
		msg.xp = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count > MAX_REWARD_ITEMS || kind > std::to_underlying(RewardKind::kStage)) {
			return std::nullopt;
		}
		msg.kind = static_cast<RewardKind>(kind);
		msg.items.reserve(count);
		for (std::uint8_t i = 0; i < count; ++i) {
			RewardItem item;
			item.form = r.U32();
			item.count = static_cast<std::int32_t>(r.U32());
			if (!IsShareableRef(item.form) || item.count <= 0 || item.count > MAX_ITEM_COUNT) {
				return std::nullopt;
			}
			msg.items.push_back(item);
		}
		if (!r.Ok() || !r.AtEnd() || !IsShareableRef(msg.quest) || msg.xp > MAX_REWARD_XP || (msg.items.empty() && msg.xp == 0)) {
			return std::nullopt;
		}
		if (msg.kind == RewardKind::kLine ? !IsShareableRef(msg.source) : msg.source > 0xFFFF) {
			return std::nullopt;
		}
		if (type == MessageType::kQuestReward && (msg.id == 0 || msg.playerId == 0 || msg.run == 0)) {
			return std::nullopt;
		}
		return msg;
	}

	// kActorStates (client -> server) or kActorStatesRelay (server -> client).
	inline std::vector<std::uint8_t> Encode(const std::vector<ActorState>& a_msg, MessageType a_type)
	{
		return EncodeList(a_type, a_msg, [](Writer& w, const ActorState& a) {
			w.U32(a.refId);
			w.U32(a.cell);
			w.U32(a.worldspace);
			w.F32(a.x);
			w.F32(a.y);
			w.F32(a.z);
			w.F32(a.heading);
			w.F32(a.speed);
			w.U16(a.moveMode);
			w.U8(a.flags);
			w.U8(a.direction);
			w.U8(a.gait);
			w.U8(a.gaitRate);
			w.U8(static_cast<std::uint8_t>(a.aimPitch));
			w.U8(static_cast<std::uint8_t>(a.aimTurn));
			w.U32(a.sentMs);
			w.U8(a.life);
		});
	}

	inline std::optional<std::vector<ActorState>> DecodeActorStates(std::span<const std::uint8_t> a_data)
	{
		auto states = DecodeList<ActorState>(a_data, [](Reader& r) {
			ActorState a;
			a.refId = r.U32();
			a.cell = r.U32();
			a.worldspace = r.U32();
			a.x = r.F32();
			a.y = r.F32();
			a.z = r.F32();
			a.heading = r.F32();
			a.speed = r.F32();
			a.moveMode = r.U16();
			a.flags = r.U8();
			a.direction = r.U8();
			a.gait = r.U8();
			a.gaitRate = r.U8();
			a.aimPitch = static_cast<std::int8_t>(r.U8());
			a.aimTurn = static_cast<std::int8_t>(r.U8());
			a.sentMs = r.U32();
			a.life = r.U8() == ActorLife::kDown ? ActorLife::kDown : ActorLife::kUp;
			return a;
		});
		if (states && !std::ranges::all_of(*states, [](const ActorState& a) { return a.IsFinite(); })) {
			return std::nullopt;
		}
		return states;
	}

	inline std::vector<std::uint8_t> Encode(const PlayerHit& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.F32(a_msg.damage);
		w.U8(a_msg.byPlayer ? 1 : 0);
		w.U32(a_msg.attacker);
		w.U8(a_msg.kind);
		w.U32(a_msg.weapon);
		w.U32(a_msg.explosion);
		w.F32(a_msg.rawDamage);
		w.Str(a_msg.attack, MAX_ATTACK_EVENT_LENGTH);
		w.U32(a_msg.flags);
		w.U32(a_msg.blast);
		return w.Data();
	}

	inline std::optional<PlayerHit> DecodePlayerHit(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PlayerHit msg;
		msg.playerId = r.U32();
		msg.damage = r.F32();
		msg.byPlayer = r.U8() != 0;
		msg.attacker = r.U32();
		msg.kind = r.U8();
		msg.weapon = r.U32();
		msg.explosion = r.U32();
		msg.rawDamage = r.F32();
		msg.attack = r.Str(MAX_ATTACK_EVENT_LENGTH);
		msg.flags = r.U32();
		msg.blast = r.U32();
		if (!r.Ok() || !r.AtEnd() || !std::isfinite(msg.damage) || msg.damage < 0.0f ||
			(msg.byPlayer ? msg.attacker != 0 : msg.attacker != 0 && !IsActorRef(msg.attacker))) {
			return std::nullopt;
		}
		// What the hit was is only ever an NPC's (friendly fire is taken as it came), and an explosion's base and raw
		// damage only an explosion's.
		if (msg.kind > HitKind::kMax || (msg.byPlayer && msg.kind != HitKind::kNone) || !std::isfinite(msg.rawDamage) || msg.rawDamage < 0.0f ||
			(msg.kind != HitKind::kExplosion && (msg.explosion != 0 || msg.rawDamage != 0.0f || msg.blast != 0)) ||
			(msg.kind == HitKind::kNone && (msg.weapon != 0 || !msg.attack.empty() || msg.flags != 0))) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Shot& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.refId);
		w.U8(a_msg.action);
		w.U32(a_msg.sound);
		w.F32(a_msg.heading);
		w.U8(static_cast<std::uint8_t>(a_msg.pitch));
		w.U32(a_msg.projectile);
		return w.Data();
	}

	inline std::optional<Shot> DecodeShot(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Shot msg;
		msg.playerId = r.U32();
		msg.refId = r.U32();
		msg.action = r.U8();
		msg.sound = r.U32();
		msg.heading = r.F32();
		msg.pitch = static_cast<std::int8_t>(r.U8());
		msg.projectile = r.U32();
		if (!r.Ok() || !r.AtEnd() || (msg.refId != 0 && !IsActorRef(msg.refId)) || msg.action > ShotAction::kMax) {
			return std::nullopt;
		}
		// The pitch is one PackPitch gives or none; an aim comes with a heading a game could send; only a player's own shot
		// has an aim or a projectile (a reload, a throw, an emote or an NPC's shot has neither); and the projectile is a
		// plugin file's record, never a runtime one (IsDataFileForm), which no game sends.
		const bool aimed = ShotHasAim(msg);
		if ((!aimed && msg.pitch != NO_AIM) || !std::isfinite(msg.heading) || std::abs(msg.heading) > MAX_SHOT_HEADING || (!aimed && msg.heading != 0.0f) ||
			((msg.action != ShotAction::kShot || msg.refId != 0) && (aimed || msg.projectile != 0)) || (msg.projectile != 0 && !IsDataFileForm(msg.projectile))) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const KillMove& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.attacker);
		w.U32(a_msg.victim);
		w.U32(a_msg.idle);
		return w.Data();
	}

	inline std::optional<KillMove> DecodeKillMove(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		KillMove msg;
		msg.playerId = r.U32();
		msg.attacker = r.U32();
		msg.victim = r.U32();
		msg.idle = r.U32();
		// The attacker is the sender's player (0) or an NPC; the victim always an NPC, never the attacker; the idle a
		// plugin file's record (a game's runtime forms name something else in every other game).
		if (!r.Ok() || !r.AtEnd() || (msg.attacker != 0 && !IsActorRef(msg.attacker)) || !IsActorRef(msg.victim) || msg.victim == msg.attacker ||
			!IsDataFileForm(msg.idle)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const PlayerGrab& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.attacker);
		w.U32(a_msg.victim);
		w.U32(a_msg.idle);
		w.U32(a_msg.number);
		w.U8(a_msg.over);
		w.U8(a_msg.blow ? 1 : 0);
		if (a_msg.blow) {
			w.F32(a_msg.blow->damage);
			w.U8(a_msg.blow->kind);
			w.U32(a_msg.blow->weapon);
			w.Str(a_msg.blow->attack, MAX_ATTACK_EVENT_LENGTH);
			w.U32(a_msg.blow->flags);
		}
		return w.Data();
	}

	inline std::vector<std::uint8_t> Encode(const PlayerVitals& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.F32(a_msg.health);
		w.U8(a_msg.free ? 1 : 0);
		return w.Data();
	}

	inline std::optional<PlayerVitals> DecodePlayerVitals(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PlayerVitals msg;
		msg.playerId = r.U32();
		msg.health = r.F32();
		msg.free = r.U8() != 0;
		if (!r.Ok() || !r.AtEnd() || !std::isfinite(msg.health) || msg.health < 0.0f) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::optional<PlayerGrab> DecodePlayerGrab(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PlayerGrab msg;
		msg.playerId = r.U32();
		msg.attacker = r.U32();
		msg.victim = r.U32();
		msg.idle = r.U32();
		msg.number = r.U32();
		msg.over = r.U8();
		if (r.U8() != 0) {
			auto& blow = msg.blow.emplace();
			blow.damage = r.F32();
			blow.kind = r.U8();
			blow.weapon = r.U32();
			blow.attack = r.Str(MAX_ATTACK_EVENT_LENGTH);
			blow.flags = r.U32();
			if (msg.over != 0 || !std::isfinite(blow.damage) || blow.damage <= 0.0f || (blow.kind != HitKind::kMelee && blow.kind != HitKind::kRanged)) {
				return std::nullopt;
			}
		}
		if (!r.Ok() || !r.AtEnd() || !IsActorRef(msg.attacker) || msg.victim == 0 || !IsDataFileForm(msg.idle) || msg.number == 0 || msg.over > PlayerGrab::MAX_OVER) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const PlayerStatus& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.location);
		w.U32(a_msg.cell);
		w.U8(a_msg.health);
		w.U16(a_msg.level);
		w.U8(static_cast<std::uint8_t>((a_msg.downed ? 1 : 0) | (a_msg.opening ? 2 : 0) | (a_msg.light ? 4 : 0) | (a_msg.powerArmor ? 8 : 0) | (a_msg.parked ? 16 : 0) |
		                                   (a_msg.seat ? 32 : 0) | (a_msg.lends ? 64 : 0) | (a_msg.powerArmor && a_msg.leavingArmor ? 128 : 0)));
		w.U32(a_msg.powerArmorFrame);
		w.U32(a_msg.powerArmorFrameRef);
		if (a_msg.parked) {
			const auto& parked = *a_msg.parked;
			w.U32(parked.base);
			w.U32(parked.ref);
			w.U32(parked.cell);
			w.U32(parked.worldspace);
			w.F32(parked.x);
			w.F32(parked.y);
			w.F32(parked.z);
			w.F32(parked.heading);
		}
		if (a_msg.seat) {
			WriteSeat(w, *a_msg.seat);
		}
		w.U8(a_msg.menu);
		w.U8(a_msg.difficulty);  // protocol 57
		w.U16(a_msg.legendaryMult);
		w.U32(a_msg.talkingTo);  // protocol 86
		return w.Data();
	}

	inline std::optional<PlayerStatus> DecodePlayerStatus(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PlayerStatus msg;
		msg.playerId = r.U32();
		msg.location = r.U32();
		msg.cell = r.U32();
		msg.health = r.U8();
		msg.level = r.U16();
		const auto flags = r.U8();
		msg.downed = (flags & 1) != 0;
		msg.opening = (flags & 2) != 0;
		msg.light = (flags & 4) != 0;
		msg.powerArmor = (flags & 8) != 0;
		msg.lends = (flags & 64) != 0;
		msg.leavingArmor = msg.powerArmor && (flags & 128) != 0;
		msg.powerArmorFrame = r.U32();
		msg.powerArmorFrameRef = r.U32();
		if ((flags & 16) != 0) {
			ParkedFrame parked;
			parked.base = r.U32();
			parked.ref = r.U32();
			parked.cell = r.U32();
			parked.worldspace = r.U32();
			parked.x = r.F32();
			parked.y = r.F32();
			parked.z = r.F32();
			parked.heading = r.F32();
			msg.parked = parked;
		}
		if ((flags & 32) != 0) {
			msg.seat = ReadSeat(r);
		}
		msg.menu = r.U8();
		msg.difficulty = r.U8();
		msg.legendaryMult = r.U16();
		msg.talkingTo = r.U32();
		if ((msg.difficulty > MAX_DIFFICULTY && msg.difficulty != NO_DIFFICULTY) || msg.legendaryMult > MAX_LEGENDARY_MULT) {
			return std::nullopt;
		}
		// A frame is parked, and a seat is told, only while they are out of power armor (a frame is furniture too, but
		// a frame's own path handles that).
		if (!r.Ok() || !r.AtEnd() || msg.health > 100 || msg.menu > MenuKind::kMax || (msg.powerArmorFrameRef != 0 && !IsActorRef(msg.powerArmorFrameRef)) ||
			(msg.talkingTo != 0 && !IsActorRef(msg.talkingTo)) || (msg.parked && (msg.powerArmor || !msg.parked->Valid())) || (msg.seat && (msg.powerArmor || !msg.seat->Valid()))) {
			return std::nullopt;
		}
		return msg;
	}

	namespace detail
	{
		// a_change: with the weather change under way (outgoing, transition), as on the wire; without, as the session file
		// has kept it since before there was one.
		inline std::vector<std::uint8_t> EncodeWorldTime(const WorldTime& a_msg, MessageType a_type, bool a_change)
		{
			Writer w{ a_type };
			w.U32(a_msg.playerId);
			w.F32(a_msg.gameHour);
			w.F32(a_msg.daysPassed);
			w.U32(a_msg.worldspace);
			w.U32(a_msg.weather);
			if (a_change) {
				w.U32(a_msg.outgoing);
				w.F32(a_msg.transition);
				w.U32(a_msg.region);
				w.F32(a_msg.x);
				w.F32(a_msg.y);
			}
			return w.Data();
		}

		inline std::optional<WorldTime> DecodeWorldTime(std::span<const std::uint8_t> a_data, bool a_change)
		{
			Reader r{ a_data };
			r.Type();
			WorldTime msg;
			msg.playerId = r.U32();
			msg.gameHour = r.F32();
			msg.daysPassed = r.F32();
			msg.worldspace = r.U32();
			msg.weather = r.U32();
			if (a_change) {
				msg.outgoing = r.U32();
				msg.transition = r.F32();
				msg.region = r.U32();
				msg.x = r.F32();
				msg.y = r.F32();
			}
			if (!r.Ok() || !r.AtEnd() || !std::isfinite(msg.gameHour) || msg.gameHour < 0.0f || msg.gameHour >= 24.0f ||
				!std::isfinite(msg.daysPassed) || msg.daysPassed < 0.0f || msg.daysPassed > 1.0e6f || !std::isfinite(msg.transition) ||
				msg.transition < 0.0f || msg.transition > 1.0f || !std::isfinite(msg.x) || !std::isfinite(msg.y)) {
				return std::nullopt;
			}
			return msg;
		}
	}

	inline std::vector<std::uint8_t> Encode(const WorldTime& a_msg, MessageType a_type)
	{
		return detail::EncodeWorldTime(a_msg, a_type, true);
	}

	inline std::optional<WorldTime> DecodeWorldTime(std::span<const std::uint8_t> a_data)
	{
		return detail::DecodeWorldTime(a_data, true);
	}

	// The server's session file's kWorldTime: without the weather change under way (it would be long over when the file is
	// read), so the file's layout stays as it was. Reads as none under way.
	inline std::vector<std::uint8_t> EncodeKeptWorldTime(const WorldTime& a_msg)
	{
		return detail::EncodeWorldTime(a_msg, MessageType::kWorldTime, false);
	}

	inline std::optional<WorldTime> DecodeKeptWorldTime(std::span<const std::uint8_t> a_data)
	{
		return detail::DecodeWorldTime(a_data, false);
	}

	inline std::vector<std::uint8_t> Encode(const Ping& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.cell);
		w.U32(a_msg.worldspace);
		w.F32(a_msg.x);
		w.F32(a_msg.y);
		w.F32(a_msg.z);
		w.U8(static_cast<std::uint8_t>(a_msg.kind));
		w.U32(a_msg.target);
		w.U32(a_msg.base);
		w.Str(a_msg.name, MAX_PING_NAME_LENGTH);
		return w.Data();
	}

	inline std::vector<std::uint8_t> Encode(const BossShield& a_msg)
	{
		Writer w{ MessageType::kBossShield };
		w.U32(a_msg.refId);
		w.F32(a_msg.value);
		return w.Data();
	}

	// None for a reference of no plugin file or a value that is no number from 0 to 1.
	inline std::optional<BossShield> DecodeBossShield(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		BossShield msg;
		msg.refId = r.U32();
		msg.value = r.F32();
		return r.Ok() && r.AtEnd() && IsShareableRef(msg.refId) && msg.value >= 0.0f && msg.value <= 1.0f ? std::optional{ msg } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const PlayerFactions& a_msg)
	{
		Writer w{ MessageType::kPlayerFactions };
		w.U32(a_msg.playerId);
		const auto count = (std::min)(a_msg.factions.size(), MAX_PLAYER_FACTIONS);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.factions[i].faction);
			w.U8(static_cast<std::uint8_t>(a_msg.factions[i].rank));
		}
		return w.Data();
	}

	// None for more than MAX_PLAYER_FACTIONS, a form of no plugin file, a faction named twice or a rank below 0 (no member).
	inline std::optional<PlayerFactions> DecodePlayerFactions(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PlayerFactions msg;
		msg.playerId = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count > MAX_PLAYER_FACTIONS) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < count && r.Ok(); ++i) {
			FactionRank entry;
			entry.faction = r.U32();
			entry.rank = static_cast<std::int8_t>(r.U8());
			if (!IsShareableRef(entry.faction) || entry.rank < 0 || std::ranges::contains(msg.factions, entry.faction, &FactionRank::faction)) {
				return std::nullopt;
			}
			msg.factions.push_back(entry);
		}
		return r.Ok() && r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const Sneak& a_msg)
	{
		Writer w{ MessageType::kSneak };
		w.U8(a_msg.kind);
		w.U32(a_msg.playerId);
		if (a_msg.kind == Sneak::kSelf) {
			const auto& s = a_msg.self;
			for (const auto v : { s.agility, s.sneak, s.noise, s.weight, s.light, s.lightTimes, s.lightPlus, s.moving, s.unseen }) {
				w.F32(v);
			}
			w.U8(static_cast<std::uint8_t>((s.lightFoot ? 1 : 0) | (s.moves ? 2 : 0) | (s.runs ? 4 : 0)));
			return w.Data();
		}
		const auto count = (std::min)(a_msg.npcs.size(), MAX_SNEAK_SEEN);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.npcs[i].refId);
			const auto level = a_msg.npcs[i].level;
			w.U8(level == SNEAK_ASIDE ? std::uint8_t{ 0xFF } : static_cast<std::uint8_t>(std::clamp<int>(level, -MAX_SNEAK_LEVEL, MAX_SNEAK_LEVEL) + MAX_SNEAK_LEVEL));
		}
		return w.Data();
	}

	// None for a kind or a flag it doesn't know, a number that is none or past MOST, more than MAX_SNEAK_SEEN NPCs, one of no id, a level
	// past MAX_SNEAK_LEVEL, or a byte too many or few. A list of none reads: the form translation may leave every NPC out.
	inline std::optional<Sneak> DecodeSneak(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Sneak msg;
		msg.kind = r.U8();
		msg.playerId = r.U32();
		if (msg.kind == Sneak::kSelf) {
			auto& s = msg.self;
			for (const auto v : { &s.agility, &s.sneak, &s.noise, &s.weight, &s.light, &s.lightTimes, &s.lightPlus, &s.moving, &s.unseen }) {
				*v = r.F32();
				if (!(*v >= -SneakSelf::MOST && *v <= SneakSelf::MOST)) {
					return std::nullopt;
				}
			}
			const auto flags = r.U8();
			s.lightFoot = (flags & 1) != 0;
			s.moves = (flags & 2) != 0;
			s.runs = (flags & 4) != 0;
			return r.Ok() && r.AtEnd() && flags <= 7 ? std::optional{ msg } : std::nullopt;
		}
		const auto count = r.U8();
		if (!r.Ok() || msg.kind != Sneak::kSeen || count > MAX_SNEAK_SEEN) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < count; ++i) {
			const auto ref = r.U32();
			const auto byte = r.U8();
			const int  level = byte == 0xFF ? 0 : byte - MAX_SNEAK_LEVEL;
			if (!r.Ok() || ref == 0 || level > MAX_SNEAK_LEVEL) {
				return std::nullopt;
			}
			msg.npcs.push_back({ ref, byte == 0xFF ? SNEAK_ASIDE : static_cast<std::int8_t>(level) });
		}
		return r.AtEnd() ? std::optional{ msg } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const PingWord& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U8(a_msg.word);
		w.U32(a_msg.about);
		return w.Data();
	}

	inline std::optional<PingWord> DecodePingWord(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		PingWord msg;
		msg.playerId = r.U32();
		msg.word = r.U8();
		msg.about = r.U32();
		return r.Ok() && r.AtEnd() ? std::optional{ msg } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const GroupDown& a_msg)
	{
		Writer w{ MessageType::kGroupDown };
		w.U8(a_msg.kind);
		w.U32(a_msg.number);
		w.U32(a_msg.cell);
		w.U32(a_msg.worldspace);
		w.U8(static_cast<std::uint8_t>((a_msg.spot ? 1 : 0) | (a_msg.shut ? 2 : 0)));
		for (const auto v : { a_msg.lies.x, a_msg.lies.y, a_msg.lies.z, a_msg.at.x, a_msg.at.y, a_msg.at.z, a_msg.heading }) {
			w.F32(v);
		}
		return w.Data();
	}

	// None for a kind or a flag there isn't, or a place no world has.
	inline std::optional<GroupDown> DecodeGroupDown(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		GroupDown msg;
		msg.kind = r.U8();
		msg.number = r.U32();
		msg.cell = r.U32();
		msg.worldspace = r.U32();
		const auto flags = r.U8();
		msg.spot = (flags & 1) != 0;
		msg.shut = (flags & 2) != 0;
		for (auto* v : { &msg.lies.x, &msg.lies.y, &msg.lies.z, &msg.at.x, &msg.at.y, &msg.at.z, &msg.heading }) {
			*v = r.F32();
		}
		if (!r.Ok() || !r.AtEnd() || msg.kind > GroupDown::kStart || flags > 3 || !msg.IsFinite()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Together& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U8(static_cast<std::uint8_t>(a_msg.word));
		w.U8(static_cast<std::uint8_t>(a_msg.kind));
		w.U32(a_msg.playerId);
		w.U32(a_msg.number);
		w.U32(a_msg.ask);
		return w.Data();
	}

	// None for a word or a kind there isn't.
	inline std::optional<Together> DecodeTogether(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Together   msg;
		const auto word = r.U8();
		const auto kind = r.U8();
		msg.playerId = r.U32();
		msg.number = r.U32();
		msg.ask = r.U32();
		if (!r.AtEnd() || word < static_cast<std::uint8_t>(TogetherWord::kAsk) || word > static_cast<std::uint8_t>(TogetherWord::kCant) || kind > static_cast<std::uint8_t>(TogetherKind::kHands)) {
			return std::nullopt;
		}
		msg.word = static_cast<TogetherWord>(word);
		msg.kind = static_cast<TogetherKind>(kind);
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Chat& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.LongStr(a_msg.text, MAX_CHAT_LENGTH);
		return w.Data();
	}

	inline std::optional<Chat> DecodeChat(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Chat msg;
		msg.playerId = r.U32();
		msg.text = r.LongStr(MAX_CHAT_LENGTH);
		return r.Ok() && r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const Placing& a_msg)
	{
		Writer w{ MessageType::kPlacing };
		w.U32(a_msg.playerId);
		w.U32(a_msg.sequence);
		w.U32(a_msg.base);
		if (a_msg.base == 0) {
			return w.Data();
		}
		w.U32(a_msg.cell);
		w.U32(a_msg.worldspace);
		for (const auto* values : { &a_msg.position, &a_msg.rotation }) {
			for (const auto v : *values) {
				w.F32(v);
			}
		}
		w.F32(a_msg.scale);
		w.U8(a_msg.canPlace ? 1 : 0);
		return w.Data();
	}

	inline std::optional<Placing> DecodePlacing(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Placing msg;
		msg.playerId = r.U32();
		msg.sequence = r.U32();
		msg.base = r.U32();
		if (msg.base == 0) {
			return r.Ok() && r.AtEnd() ? std::optional{ msg } : std::nullopt;
		}
		msg.cell = r.U32();
		msg.worldspace = r.U32();
		for (auto* values : { &msg.position, &msg.rotation }) {
			for (auto& v : *values) {
				v = r.F32();
			}
		}
		msg.scale = r.F32();
		const auto canPlace = r.U8();
		msg.canPlace = canPlace == 1;
		return r.Ok() && r.AtEnd() && canPlace <= 1 && IsSanePlacing(msg) ? std::optional{ msg } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const Vehicle& a_msg)
	{
		Writer w{ MessageType::kVehicle };
		w.U32(a_msg.playerId);
		w.U32(a_msg.sequence);
		w.U32(a_msg.base);
		if (a_msg.base == 0) {
			return w.Data();
		}
		w.U8(a_msg.driving ? 1 : 0);
		if (a_msg.driving) {
			w.U8(a_msg.hips ? 1 : 0);
			if (a_msg.hips) {
				for (const auto v : *a_msg.hips) {
					w.F32(v);
				}
			}
			return w.Data();
		}
		w.U32(a_msg.cell);
		w.U32(a_msg.worldspace);
		for (const auto* values : { &a_msg.position, &a_msg.rotation }) {
			for (const auto v : *values) {
				w.F32(v);
			}
		}
		return w.Data();
	}

	inline std::optional<Vehicle> DecodeVehicle(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Vehicle msg;
		msg.playerId = r.U32();
		msg.sequence = r.U32();
		msg.base = r.U32();
		const auto driving = msg.base != 0 ? r.U8() : std::uint8_t{ 0 };
		msg.driving = driving == 1;
		const auto hips = msg.driving ? r.U8() : std::uint8_t{ 0 };
		if (hips == 1) {
			for (auto& v : msg.hips.emplace()) {
				v = r.F32();
			}
		}
		if (msg.base != 0 && !msg.driving) {
			msg.cell = r.U32();
			msg.worldspace = r.U32();
			for (auto* values : { &msg.position, &msg.rotation }) {
				for (auto& v : *values) {
					v = r.F32();
				}
			}
		}
		return r.Ok() && r.AtEnd() && driving <= 1 && hips <= 1 && IsSaneVehicle(msg) ? std::optional{ msg } : std::nullopt;
	}

	// Whether a ping's target fits its kind: a spot names nothing; an NPC or an item names, if anything, a base form and
	// a reference the session can name (one made at runtime goes as 0); a friend is a player id.
	[[nodiscard]] inline bool PingTargetOk(const Ping& a_msg)
	{
		switch (a_msg.kind) {
		case PingKind::kSpot:
			return a_msg.target == 0 && a_msg.base == 0 && a_msg.name.empty();
		case PingKind::kActor:
			return (a_msg.base == 0 || IsShareableRef(a_msg.base)) && (a_msg.target == 0 || IsActorRef(a_msg.target));
		case PingKind::kItem:
			return (a_msg.base == 0 || IsShareableRef(a_msg.base)) && (a_msg.target == 0 || IsShareableRef(a_msg.target));
		case PingKind::kPlayer:
			return a_msg.target != 0 && a_msg.base == 0;
		}
		return false;
	}

	inline std::optional<Ping> DecodePing(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Ping msg;
		msg.playerId = r.U32();
		msg.cell = r.U32();
		msg.worldspace = r.U32();
		msg.x = r.F32();
		msg.y = r.F32();
		msg.z = r.F32();
		const auto kind = r.U8();
		msg.target = r.U32();
		msg.base = r.U32();
		msg.name = r.Str(MAX_PING_NAME_LENGTH);
		if (!r.Ok() || !r.AtEnd() || !InWorld(msg.x) || !InWorld(msg.y) || !InWorld(msg.z) || kind > static_cast<std::uint8_t>(PingKind::kPlayer)) {
			return std::nullopt;
		}
		msg.kind = static_cast<PingKind>(kind);
		// Inside (a cell) or outside (a worldspace): one of the two.
		if ((msg.cell == 0) == (msg.worldspace == 0) || !PingTargetOk(msg)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Line& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.speaker);
		w.Str(a_msg.text, MAX_LINE_LENGTH);
		w.U32(a_msg.info);
		w.U8(a_msg.response);
		w.U32(a_msg.voiceType);
		return w.Data();
	}

	inline std::optional<Line> DecodeLine(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Line msg;
		msg.playerId = r.U32();
		msg.speaker = r.U32();
		msg.text = r.Str(MAX_LINE_LENGTH);
		msg.info = r.U32();
		msg.response = r.U8();
		msg.voiceType = r.U32();
		// The speaker is a plugin's NPC, or a spawn (an encounter's actor, under its spawn id); 0 is the sender's own line.
		if (!r.Ok() || !r.AtEnd() || msg.text.empty() || (msg.speaker != 0 && !IsActorRef(msg.speaker))) {
			return std::nullopt;
		}
		// A voiced line names its info and its response together, and a voice type only with them.
		if ((msg.info == 0) != (msg.response == 0) || (msg.info != 0 && !IsShareableRef(msg.info)) ||
			(msg.voiceType != 0 && (msg.info == 0 || !IsShareableRef(msg.voiceType)))) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Heartbeat& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.token);
		return w.Data();
	}

	inline std::optional<Heartbeat> DecodeHeartbeat(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Heartbeat msg;
		msg.token = r.U32();
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const XpGain& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.F32(a_msg.xp);
		return w.Data();
	}

	inline std::optional<XpGain> DecodeXpGain(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		XpGain msg;
		msg.playerId = r.U32();
		msg.xp = r.F32();
		if (!r.Ok() || !r.AtEnd() || !std::isfinite(msg.xp) || msg.xp <= 0.0f || msg.xp > MAX_XP_SHARE) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const MarkersFound& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		const auto count = (std::min)(a_msg.markers.size(), MAX_MARKERS_PER_PACKET);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.markers[i].refId);
			w.U8(a_msg.markers[i].flags);
		}
		return w.Data();
	}

	inline std::optional<MarkersFound> DecodeMarkers(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		MarkersFound msg;
		msg.playerId = r.U32();
		const auto count = r.U16();
		if (count > MAX_MARKERS_PER_PACKET) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < count && r.Ok(); ++i) {
			MapMarker marker;
			marker.refId = r.U32();
			marker.flags = r.U8() & 0x03;
			if (IsShareableRef(marker.refId) && marker.flags != 0) {
				msg.markers.push_back(marker);
			}
		}
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const VoiceData& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.Bytes(a_msg.data);
		return w.Data();
	}

	inline std::optional<VoiceData> DecodeVoice(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		VoiceData msg;
		msg.playerId = r.U32();
		msg.data = r.Bytes(MAX_VOICE_BYTES);
		if (!r.Ok() || !r.AtEnd() || msg.data.empty()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(ReportAsk)
	{
		return Writer{ MessageType::kAskReports }.Data();
	}

	inline std::optional<ReportAsk> DecodeReportAsk(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		return r.Ok() && r.AtEnd() ? std::optional{ ReportAsk{} } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const ReportAsked& a_msg)
	{
		Writer w{ MessageType::kReportAsked };
		w.U32(a_msg.ask);
		w.U32(a_msg.playerId);
		w.U8(a_msg.asked ? 1 : 0);
		return w.Data();
	}

	inline std::optional<ReportAsked> DecodeReportAsked(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ReportAsked msg;
		msg.ask = r.U32();
		msg.playerId = r.U32();
		const auto asked = r.U8();
		if (!r.Ok() || !r.AtEnd() || msg.ask == 0 || msg.playerId == 0 || asked > 1) {
			return std::nullopt;
		}
		msg.asked = asked != 0;
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const ReportAnswer& a_msg)
	{
		Writer w{ MessageType::kReportAnswer };
		w.U32(a_msg.ask);
		w.U32(a_msg.playerId);
		w.U8(static_cast<std::uint8_t>(a_msg.word));
		w.U32(a_msg.size);
		return w.Data();
	}

	inline std::optional<ReportAnswer> DecodeReportAnswer(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ReportAnswer msg;
		msg.ask = r.U32();
		msg.playerId = r.U32();
		const auto word = r.U8();
		msg.size = r.U32();
		if (!r.Ok() || !r.AtEnd() || word >= REPORT_WORDS || msg.size > MAX_REPORT_BYTES) {
			return std::nullopt;
		}
		msg.word = static_cast<ReportWord>(word);
		if ((msg.word == ReportWord::kYes) != (msg.size != 0) || (msg.word == ReportWord::kRefused) != (msg.ask == 0)) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const ReportPiece& a_msg)
	{
		Writer w{ MessageType::kReportPiece };
		w.U32(a_msg.ask);
		w.U32(a_msg.playerId);
		w.U32(a_msg.offset);
		w.Bytes(a_msg.data);
		return w.Data();
	}

	inline std::optional<ReportPiece> DecodeReportPiece(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ReportPiece msg;
		msg.ask = r.U32();
		msg.playerId = r.U32();
		msg.offset = r.U32();
		msg.data = r.Bytes(MAX_REPORT_PIECE);
		if (!r.Ok() || !r.AtEnd() || msg.ask == 0 || msg.data.empty() || msg.offset > MAX_REPORT_BYTES - msg.data.size()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const Revive& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		return w.Data();
	}

	inline std::optional<Revive> DecodeRevive(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		Revive msg;
		msg.playerId = r.U32();
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const QuestDone& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.quest);
		return w.Data();
	}

	inline std::optional<QuestDone> DecodeQuestDone(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		QuestDone msg;
		msg.playerId = r.U32();
		msg.quest = r.U32();
		if (!r.Ok() || !r.AtEnd() || !IsShareableRef(msg.quest)) {
			return std::nullopt;
		}
		return msg;
	}

	// ---- items given between players ------------------------------------------------------------------

	namespace detail
	{
		// a_holders false: as the session files from before gifts held a drop (SessionFile::GIFTS), with no holder.
		// a_characters: as a session file since SessionFile::CHARACTERS holds it, with its owner's and taker's characters
		// (never on the wire). a_receivers: as one since SessionFile::TRADES holds it, with who it was given to as well.
		inline void WriteDrop(Writer& w, const DroppedItem& a_drop, bool a_holders = true, bool a_characters = false, bool a_receivers = false)
		{
			w.U32(a_drop.dropId);
			w.U32(a_drop.ownerId);
			w.U64(a_drop.nonce);
			w.U32(a_drop.base);
			w.U32(static_cast<std::uint32_t>(a_drop.count));
			w.U16(a_drop.templateIndex);
			const auto modCount = (std::min)(a_drop.mods.size(), MAX_ITEM_MODS);
			w.U8(static_cast<std::uint8_t>(modCount));
			for (std::size_t i = 0; i < modCount; ++i) {
				w.U32(a_drop.mods[i].mod);
				w.U8(a_drop.mods[i].index);
				w.U8(a_drop.mods[i].rank);
			}
			w.F32(a_drop.health);
			w.Str(a_drop.name, MAX_ITEM_NAME_LENGTH);
			w.U32(a_drop.cell);
			w.U32(a_drop.worldspace);
			w.F32(a_drop.x);
			w.F32(a_drop.y);
			w.F32(a_drop.z);
			w.U32(a_drop.takerId);
			if (a_holders) {
				w.U32(a_drop.holder);
				if ((a_drop.holder >> 24) == 0xFF) {
					w.U32(a_drop.holderBuilder);  // a built holder's (DroppedItem::holderBuilder)
				}
			}
			if (a_holders && a_characters) {
				w.U64(a_drop.ownerCharacter);
				w.U64(a_drop.takerCharacter);
				if (a_receivers) {
					w.U32(a_drop.receiverId);
				}
			}
		}

		// An item every game has, a count a dropped reference can hold, mods from plugin files, a condition in 0..1 (or
		// none), and one place: an interior or a worldspace, at a coordinate the world holds. A gift's holder is a plugin's
		// reference with no builder, or a built holder (a runtime reference) with one, and a gift is one item (each item put in
		// is given on its own).
		inline std::optional<DroppedItem> ReadDrop(Reader& r, bool a_holders = true, bool a_characters = false, bool a_receivers = false)
		{
			DroppedItem drop;
			drop.dropId = r.U32();
			drop.ownerId = r.U32();
			drop.nonce = r.U64();
			drop.base = r.U32();
			drop.count = static_cast<std::int32_t>(r.U32());
			drop.templateIndex = r.U16();
			const auto modCount = r.U8();
			if (modCount > MAX_ITEM_MODS) {
				return std::nullopt;
			}
			for (std::uint8_t i = 0; i < modCount && r.Ok(); ++i) {
				ItemMod mod;
				mod.mod = r.U32();
				mod.index = r.U8();
				mod.rank = r.U8();
				if (!IsShareableRef(mod.mod)) {
					return std::nullopt;
				}
				drop.mods.push_back(mod);
			}
			drop.health = r.F32();
			drop.name = r.Str(MAX_ITEM_NAME_LENGTH);
			drop.cell = r.U32();
			drop.worldspace = r.U32();
			drop.x = r.F32();
			drop.y = r.F32();
			drop.z = r.F32();
			drop.takerId = r.U32();
			drop.holder = a_holders ? r.U32() : 0;
			if ((drop.holder >> 24) == 0xFF) {
				drop.holderBuilder = r.U32();
			}
			if (a_holders && a_characters) {
				drop.ownerCharacter = r.U64();
				drop.takerCharacter = r.U64();
				if (a_receivers) {
					drop.receiverId = r.U32();
				}
			}
			if (drop.receiverId != 0 && (drop.holder != 0 || drop.receiverId == drop.ownerId)) {
				return std::nullopt;  // given to a player, so in no container, and never to its giver
			}
			const bool healthOk = drop.health == -1.0f || (std::isfinite(drop.health) && drop.health >= 0.0f && drop.health <= 1.0f);
			const bool holderOk = drop.holder == 0          ? drop.holderBuilder == 0 :
			                      IsShareableRef(drop.holder) ? drop.count == 1 :
			                                                    IsBuiltHolderRef(drop.holder) && drop.holderBuilder != 0 && drop.count == 1;
			if (!r.Ok() || !IsShareableRef(drop.base) || drop.count < 1 || drop.count > MAX_DROP_COUNT || !healthOk || (drop.cell == 0) == (drop.worldspace == 0) ||
				!InWorld(drop.x) || !InWorld(drop.y) || !InWorld(drop.z) || !holderOk) {
				return std::nullopt;
			}
			return drop;
		}
	}

	// kReportDrop, kDropPlaced
	inline std::vector<std::uint8_t> Encode(const DroppedItem& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		detail::WriteDrop(w, a_msg);
		return w.Data();
	}

	inline std::optional<DroppedItem> DecodeDroppedItem(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		auto drop = detail::ReadDrop(r);
		if (!drop || !r.AtEnd()) {
			return std::nullopt;
		}
		return drop;
	}

	// kReportTrade, kTrade
	inline std::vector<std::uint8_t> Encode(const Trade& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.receiverId);
		detail::WriteDrop(w, a_msg.item, false);
		return w.Data();
	}

	inline std::optional<Trade> DecodeTrade(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		const auto receiver = r.U32();
		auto       item = detail::ReadDrop(r, false);
		if (!item || !r.AtEnd() || receiver == 0 || receiver == item->ownerId) {
			return std::nullopt;
		}
		return Trade{ receiver, std::move(*item) };
	}

	// kReportRackWeapons, kRackWeapons: the player, a count, and each entry: its key, the weapon as a drop (no holder), its
	// three angles, and its rack's base and place. Up to MAX_RACK_WEAPONS entries (any more are left off).
	inline std::vector<std::uint8_t> Encode(const RackWeapons& a_msg, MessageType a_type)
	{
		Writer     w{ a_type };
		const auto count = (std::min)(a_msg.entries.size(), MAX_RACK_WEAPONS);
		w.U32(a_msg.playerId);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			const auto& entry = a_msg.entries[i];
			w.U32(entry.key);
			detail::WriteDrop(w, entry.item, false);
			w.F32(entry.angleX);
			w.F32(entry.angleY);
			w.F32(entry.angleZ);
			w.U32(entry.rackBase);
			w.F32(entry.rackX);
			w.F32(entry.rackY);
			w.F32(entry.rackZ);
		}
		return w.Data();
	}

	// None if an entry's key is no reference made at runtime, two entries share one, its weapon is no item of a count of 1
	// in one place (ReadDrop), an angle is no number or past a few turns, or it names no rack (a base of 0, or a place
	// that is no number).
	inline std::optional<RackWeapons> DecodeRackWeapons(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		RackWeapons msg;
		msg.playerId = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count > MAX_RACK_WEAPONS) {
			return std::nullopt;
		}
		const auto angleOk = [](float a_angle) { return std::isfinite(a_angle) && std::fabs(a_angle) <= 100.0f; };
		for (std::uint8_t i = 0; i < count; ++i) {
			RackWeapon entry;
			entry.key = r.U32();
			auto item = detail::ReadDrop(r, false);
			entry.angleX = r.F32();
			entry.angleY = r.F32();
			entry.angleZ = r.F32();
			entry.rackBase = r.U32();
			entry.rackX = r.F32();
			entry.rackY = r.F32();
			entry.rackZ = r.F32();
			if (!r.Ok() || !item || item->count != 1 || !IsRuntimeRef(entry.key) || !angleOk(entry.angleX) || !angleOk(entry.angleY) || !angleOk(entry.angleZ) ||
				entry.rackBase == 0 || !std::isfinite(entry.rackX) || !std::isfinite(entry.rackY) || !std::isfinite(entry.rackZ) ||
				std::ranges::find(msg.entries, entry.key, &RackWeapon::key) != msg.entries.end()) {
				return std::nullopt;
			}
			entry.item = std::move(*item);
			msg.entries.push_back(std::move(entry));
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const ClaimDrop& a_msg)
	{
		Writer w{ MessageType::kClaimDrop };
		w.U32(a_msg.dropId);
		w.U8(static_cast<std::uint8_t>(a_msg.op));
		return w.Data();
	}

	inline std::optional<ClaimDrop> DecodeClaimDrop(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		ClaimDrop msg;
		msg.dropId = r.U32();
		const auto op = r.U8();
		if (!r.Ok() || !r.AtEnd() || msg.dropId == 0 || op > static_cast<std::uint8_t>(DropClaim::kKept)) {
			return std::nullopt;
		}
		msg.op = static_cast<DropClaim>(op);
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const DropGone& a_msg)
	{
		Writer w{ MessageType::kDropGone };
		w.U32(a_msg.dropId);
		w.U32(a_msg.takerId);
		return w.Data();
	}

	inline std::optional<DropGone> DecodeDropGone(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		DropGone msg;
		msg.dropId = r.U32();
		msg.takerId = r.U32();
		if (!r.Ok() || !r.AtEnd() || msg.dropId == 0) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const DropRecord& a_msg)
	{
		Writer w{ MessageType::kDropRecord };
		w.U64(a_msg.sessionId);
		const auto made = (std::min)(a_msg.made.size(), MAX_DROP_RECORD);
		w.U16(static_cast<std::uint16_t>(made));
		for (std::size_t i = 0; i < made; ++i) {
			w.U64(a_msg.made[i]);
		}
		const auto taken = (std::min)(a_msg.taken.size(), MAX_DROP_RECORD);
		w.U16(static_cast<std::uint16_t>(taken));
		for (std::size_t i = 0; i < taken; ++i) {
			w.U32(a_msg.taken[i]);
		}
		w.U64(a_msg.character);
		return w.Data();
	}

	inline std::optional<DropRecord> DecodeDropRecord(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		DropRecord msg;
		msg.sessionId = r.U64();
		const auto made = r.U16();
		if (made > MAX_DROP_RECORD) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < made && r.Ok(); ++i) {
			msg.made.push_back(r.U64());
		}
		const auto taken = r.U16();
		if (taken > MAX_DROP_RECORD) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < taken && r.Ok(); ++i) {
			msg.taken.push_back(r.U32());
		}
		msg.character = r.U64();
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	namespace detail
	{
		inline std::vector<std::uint8_t> EncodeDropList(const DropList& a_msg, bool a_holders, bool a_characters = false, bool a_receivers = false)
		{
			Writer w{ MessageType::kDropList };
			w.U8(a_msg.last ? 1 : 0);
			const auto count = (std::min)(a_msg.drops.size(), MAX_DROPS_PER_PACKET);
			w.U8(static_cast<std::uint8_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				detail::WriteDrop(w, a_msg.drops[i], a_holders, a_characters, a_receivers);
			}
			return w.Data();
		}

		inline std::optional<DropList> DecodeDropList(std::span<const std::uint8_t> a_data, bool a_holders, bool a_characters = false, bool a_receivers = false)
		{
			Reader r{ a_data };
			r.Type();
			DropList msg;
			const auto last = r.U8();
			const auto count = r.U8();
			if (!r.Ok() || last > 1 || count > MAX_DROPS_PER_PACKET) {
				return std::nullopt;
			}
			msg.last = last == 1;
			for (std::uint8_t i = 0; i < count; ++i) {
				auto drop = ReadDrop(r, a_holders, a_characters, a_receivers);
				if (!drop) {
					return std::nullopt;
				}
				msg.drops.push_back(std::move(*drop));
			}
			if (!r.AtEnd()) {
				return std::nullopt;
			}
			return msg;
		}
	}

	inline std::vector<std::uint8_t> Encode(const DropList& a_msg)
	{
		return detail::EncodeDropList(a_msg, true);
	}

	// A session file's list as the layouts from before gifts held it (SessionFile::GIFTS): no holder on any drop. Every
	// drop such a file holds lies loose.
	inline std::vector<std::uint8_t> EncodeBeforeHolders(const DropList& a_msg)
	{
		return detail::EncodeDropList(a_msg, false);
	}

	inline std::optional<DropList> DecodeDropList(std::span<const std::uint8_t> a_data)
	{
		return detail::DecodeDropList(a_data, true);
	}

	inline std::optional<DropList> DecodeDropListBeforeHolders(std::span<const std::uint8_t> a_data)
	{
		return detail::DecodeDropList(a_data, false);
	}

	// A session file's list since SessionFile::CHARACTERS: each drop with its owner's and taker's characters too (the
	// server's own book; the wire's kDropList never carries them).
	inline std::vector<std::uint8_t> EncodeWithCharacters(const DropList& a_msg)
	{
		return detail::EncodeDropList(a_msg, true, true);
	}

	// ... and since SessionFile::TRADES: with the player each was given to as well.
	inline std::vector<std::uint8_t> EncodeWithReceivers(const DropList& a_msg)
	{
		return detail::EncodeDropList(a_msg, true, true, true);
	}

	inline std::optional<DropList> DecodeDropListWithReceivers(std::span<const std::uint8_t> a_data)
	{
		return detail::DecodeDropList(a_data, true, true, true);
	}

	inline std::optional<DropList> DecodeDropListWithCharacters(std::span<const std::uint8_t> a_data)
	{
		return detail::DecodeDropList(a_data, true, true);
	}

	// ---- weapons and armor in shared storage -----------------------------------------------------------

	namespace detail
	{
		inline void WriteGear(Writer& w, const GearEntry& a_entry)
		{
			w.U32(a_entry.base);
			w.U16(a_entry.templateIndex);
			const auto modCount = (std::min)(a_entry.mods.size(), MAX_ITEM_MODS);
			w.U8(static_cast<std::uint8_t>(modCount));
			for (std::size_t i = 0; i < modCount; ++i) {
				w.U32(a_entry.mods[i].mod);
				w.U8(a_entry.mods[i].index);
				w.U8(a_entry.mods[i].rank);
			}
			w.U16(static_cast<std::uint16_t>(a_entry.percent));
			w.Str(a_entry.name, MAX_ITEM_NAME_LENGTH);
		}

		// As it is written; whether it is gear is for the message's decoder to ask (IsGearEntry, IsBlankGear).
		inline std::optional<GearEntry> ReadGear(Reader& r)
		{
			GearEntry entry;
			entry.base = r.U32();
			entry.templateIndex = r.U16();
			const auto modCount = r.U8();
			if (!r.Ok() || modCount > MAX_ITEM_MODS) {
				return std::nullopt;
			}
			for (std::uint8_t i = 0; i < modCount; ++i) {
				ItemMod mod;
				mod.mod = r.U32();
				mod.index = r.U8();
				mod.rank = r.U8();
				entry.mods.push_back(mod);
			}
			entry.percent = static_cast<std::int16_t>(r.U16());
			entry.name = r.Str(MAX_ITEM_NAME_LENGTH);
			return r.Ok() ? std::optional{ std::move(entry) } : std::nullopt;
		}
	}

	inline std::vector<std::uint8_t> Encode(const GearNames& a_msg)
	{
		Writer     w{ MessageType::kNameGear };
		const auto count = (std::min)(a_msg.entries.size(), MAX_GEAR_PER_PACKET);
		w.U32(a_msg.first);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			detail::WriteGear(w, a_msg.entries[i]);
		}
		return w.Data();
	}

	inline std::optional<GearNames> DecodeGearNames(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		GearNames msg;
		msg.first = r.U32();
		const auto count = r.U8();
		// (first is checked alone before the sum, which could else run over)
		if (!r.Ok() || count == 0 || count > MAX_GEAR_PER_PACKET || msg.first == 0 || msg.first > MAX_GEAR_NUMBERS || msg.first + count - 1 > MAX_GEAR_NUMBERS) {
			return std::nullopt;
		}
		for (std::uint8_t i = 0; i < count; ++i) {
			auto entry = detail::ReadGear(r);
			if (!entry || !(IsBlankGear(*entry) || IsGearEntry(*entry))) {
				return std::nullopt;
			}
			msg.entries.push_back(std::move(*entry));
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	inline std::vector<std::uint8_t> Encode(const GearNumbers& a_msg)
	{
		Writer     w{ MessageType::kGearTable };
		const auto count = (std::min)(a_msg.entries.size(), MAX_GEAR_PER_PACKET);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.entries[i].number);
			detail::WriteGear(w, a_msg.entries[i].entry);
		}
		return w.Data();
	}

	inline std::optional<GearNumbers> DecodeGearNumbers(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		const auto count = r.U8();
		if (!r.Ok() || count == 0 || count > MAX_GEAR_PER_PACKET) {
			return std::nullopt;
		}
		GearNumbers msg;
		for (std::uint8_t i = 0; i < count; ++i) {
			const auto number = r.U32();
			auto       entry = detail::ReadGear(r);
			if (!entry || !IsGearNumber(number) || !IsGearEntry(*entry) || (!msg.entries.empty() && number <= msg.entries.back().number)) {
				return std::nullopt;
			}
			msg.entries.push_back({ number, std::move(*entry) });
		}
		return r.AtEnd() ? std::optional{ std::move(msg) } : std::nullopt;
	}

	namespace detail
	{
		// A stage's carried globals: a count, then each one's form ID and value (QuestStage::globals).
		inline void WriteStageGlobals(Writer& a_writer, const std::vector<StageGlobal>& a_globals)
		{
			const auto count = (std::min)(a_globals.size(), MAX_STAGE_GLOBALS);
			a_writer.U8(static_cast<std::uint8_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				a_writer.U32(a_globals[i].global);
				a_writer.F32(a_globals[i].value);
			}
		}

		// False for more than a stage may carry, a global named 0 or a value no global can hold (not finite).
		inline bool ReadStageGlobals(Reader& a_reader, std::vector<StageGlobal>& a_globals)
		{
			const auto count = a_reader.U8();
			if (!a_reader.Ok() || count > MAX_STAGE_GLOBALS) {
				return false;
			}
			a_globals.reserve(count);
			for (std::uint8_t i = 0; i < count && a_reader.Ok(); ++i) {
				StageGlobal global;
				global.global = a_reader.U32();
				global.value = a_reader.F32();
				if (global.global == 0 || !std::isfinite(global.value)) {
					return false;
				}
				a_globals.push_back(global);
			}
			return a_reader.Ok();
		}
	}

	inline std::vector<std::uint8_t> Encode(const QuestStage& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.quest);
		w.U16(a_msg.stage);
		w.U32(a_msg.playerId);
		detail::WriteStageGlobals(w, a_msg.globals);
		return w.Data();
	}

	inline std::optional<QuestStage> DecodeQuestStage(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		QuestStage msg;
		msg.quest = r.U32();
		msg.stage = r.U16();
		msg.playerId = r.U32();
		if (!detail::ReadStageGlobals(r, msg.globals) || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const RadiantStart& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.quest);
		w.U32(a_msg.serial);
		const auto fills = (std::min)(a_msg.fills.size(), MAX_RADIANT_FILLS);
		w.U16(static_cast<std::uint16_t>(fills));
		for (std::size_t i = 0; i < fills; ++i) {
			w.U32(a_msg.fills[i].alias);
			w.U8(a_msg.fills[i].kind);
			w.U32(a_msg.fills[i].form);
		}
		const auto stages = (std::min)(a_msg.stages.size(), MAX_RADIANT_STAGES);
		w.U16(static_cast<std::uint16_t>(stages));
		for (std::size_t i = 0; i < stages; ++i) {
			w.U16(a_msg.stages[i]);
		}
		w.U8(static_cast<std::uint8_t>(a_msg.intro | (a_msg.fresh ? RADIANT_FRESH : 0)));
		return w.Data();
	}

	inline std::optional<RadiantStart> DecodeRadiantStart(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		RadiantStart msg;
		msg.playerId = r.U32();
		msg.quest = r.U32();
		msg.serial = r.U32();
		const auto fills = r.U16();
		if (fills > MAX_RADIANT_FILLS || !IsShareableRef(msg.quest)) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < fills && r.Ok(); ++i) {
			RadiantFill fill;
			fill.alias = r.U32();
			fill.kind = r.U8();
			fill.form = r.U32();
			// A location is a plugin's form; a reference a plugin's or a spawn, or a player (PLAYER_REF_ID: each game's own); nothing else names
			// the same thing in two games.
			const bool known = fill.form == 0 || (fill.kind == 0 ? IsActorRef(fill.form) || fill.form == RADIANT_UNSHARED_REF || fill.form == PLAYER_REF_ID : fill.kind == 1 && IsShareableRef(fill.form));
			if (fill.kind > 1 || !known) {
				return std::nullopt;
			}
			msg.fills.push_back(fill);
		}
		const auto stages = r.U16();
		if (stages > MAX_RADIANT_STAGES) {
			return std::nullopt;
		}
		for (std::uint16_t i = 0; i < stages && r.Ok(); ++i) {
			msg.stages.push_back(r.U16());
		}
		const auto intro = r.U8();
		msg.intro = static_cast<std::uint8_t>(intro & ~RADIANT_FRESH);
		msg.fresh = (intro & RADIANT_FRESH) != 0;
		if (!r.Ok() || !r.AtEnd() || (msg.intro & ~RADIANT_INTRO_MASK) != 0) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const RadiantStage& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.quest);
		w.U32(a_msg.origin);
		w.U32(a_msg.serial);
		w.U16(a_msg.stage);
		return w.Data();
	}

	inline std::optional<RadiantStage> DecodeRadiantStage(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		RadiantStage msg;
		msg.playerId = r.U32();
		msg.quest = r.U32();
		msg.origin = r.U32();
		msg.serial = r.U32();
		msg.stage = r.U16();
		if (!r.Ok() || !r.AtEnd() || !IsShareableRef(msg.quest) || msg.origin == 0) {
			return std::nullopt;
		}
		return msg;
	}

	namespace detail
	{
		// A world state: its lists, then, with a_globals, the globals its stages carry (a count of stages that carry any,
		// then each one's index among the stages, ascending, and its globals as a QuestStage's), then, with a_pickers,
		// who picked up each of pickedUp (a count, 0 or one for each, then the IDs). The wire's has the globals and no
		// pickers; the session file's has what its layout says (SessionFile: pickers since 43, globals since 45).
		inline std::vector<std::uint8_t> EncodeWorldState(const WorldState& a_msg, bool a_globals, bool a_pickers, bool a_marks, bool a_raids);
		inline std::optional<WorldState> DecodeWorldState(std::span<const std::uint8_t> a_data, bool a_globals, bool a_pickers, bool a_marks, bool a_raids);
	}

	inline std::vector<std::uint8_t> Encode(const WorldState& a_msg)
	{
		return detail::EncodeWorldState(a_msg, true, false, true, true);
	}

	// The server's session file's: with the pickers' tail since its layout 43 (SessionFile::PICKERS) and the stages' globals
	// since 45 (SessionFile::STAGE_GLOBALS), and the locks' marks since 60 (SessionFile::LOCK_MARKS). A packet without the pickers' tail reads as one naming none.
	inline std::vector<std::uint8_t> EncodeKeptWorldState(const WorldState& a_msg, bool a_globals, bool a_pickers, bool a_marks)
	{
		return detail::EncodeWorldState(a_msg, a_globals, a_pickers, a_marks, false);
	}

	inline std::optional<WorldState> DecodeWorldState(std::span<const std::uint8_t> a_data)
	{
		return detail::DecodeWorldState(a_data, true, false, true, true);
	}

	inline std::optional<WorldState> DecodeKeptWorldState(std::span<const std::uint8_t> a_data, bool a_globals, bool a_pickers, bool a_marks)
	{
		return detail::DecodeWorldState(a_data, a_globals, a_pickers, a_marks, false);
	}

	inline std::vector<std::uint8_t> detail::EncodeWorldState(const WorldState& a_msg, bool a_globals, bool a_pickers, bool a_marks, bool a_raids)
	{
		Writer w{ MessageType::kWorldState };
		const auto writeIds = [&](const std::vector<std::uint32_t>& a_ids) {
			const auto count = (std::min)(a_ids.size(), MAX_WORLD_STATE_ACTORS);
			w.U32(static_cast<std::uint32_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				w.U32(a_ids[i]);
			}
		};
		writeIds(a_msg.deadActors);
		w.U32(a_msg.containerFirstIndex);
		const auto changes = (std::min)(a_msg.containerChanges.size(), MAX_WORLD_STATE_ACTORS);
		w.U32(static_cast<std::uint32_t>(changes));
		for (std::size_t i = 0; i < changes; ++i) {
			const auto& change = a_msg.containerChanges[i];
			if (IsBlank(change)) {
				std::uint32_t run = 1;
				while (i + 1 < changes && IsBlank(a_msg.containerChanges[i + 1])) {
					++run;
					++i;
				}
				WriteHolder(w, change.change);
				w.U32(0);
				w.U32(run);
				continue;
			}
			WriteHolder(w, change.change);  // a built holder's builder too
			w.U32(change.playerId);
		}
		writeIds(a_msg.pickedUp);
		const auto states = (std::min)(a_msg.refStates.size(), MAX_WORLD_STATE_ACTORS);
		w.U32(static_cast<std::uint32_t>(states));
		for (std::size_t i = 0; i < states; ++i) {
			w.U32(a_msg.refStates[i].refId);
			w.U8(a_msg.refStates[i].open);
			w.U8(a_msg.refStates[i].locked);
		}
		const auto quests = (std::min)(a_msg.questStages.size(), MAX_WORLD_STATE_ACTORS);
		w.U32(static_cast<std::uint32_t>(quests));
		for (std::size_t i = 0; i < quests; ++i) {
			w.U32(a_msg.questStages[i].quest);
			w.U16(a_msg.questStages[i].stage);
		}
		if (a_globals) {
			std::uint32_t carrying = 0;
			for (std::size_t i = 0; i < quests; ++i) {
				carrying += !a_msg.questStages[i].globals.empty();
			}
			w.U32(carrying);
			for (std::size_t i = 0; i < quests; ++i) {
				if (!a_msg.questStages[i].globals.empty()) {
					w.U32(static_cast<std::uint32_t>(i));
					WriteStageGlobals(w, a_msg.questStages[i].globals);
				}
			}
		}
		if (a_marks) {
			const auto marked = [](const RefState& a_state) { return a_state.mark != RefState::kPlain; };
			w.U32(static_cast<std::uint32_t>(std::count_if(a_msg.refStates.begin(), a_msg.refStates.begin() + static_cast<std::ptrdiff_t>(states), marked)));
			for (std::size_t i = 0; i < states; ++i) {
				if (marked(a_msg.refStates[i])) {
					w.U32(static_cast<std::uint32_t>(i));
					w.U8(a_msg.refStates[i].mark);
				}
			}
		}
		if (a_pickers) {
			const auto picked = (std::min)(a_msg.pickedUp.size(), MAX_WORLD_STATE_ACTORS);
			const auto count = a_msg.pickers.empty() ? 0 : picked;
			w.U32(static_cast<std::uint32_t>(count));
			for (std::size_t i = 0; i < count; ++i) {
				w.U32(i < a_msg.pickers.size() ? a_msg.pickers[i] : 0);
			}
		}
		if (a_raids) {
			const auto dead = (std::min)(a_msg.raidDead.size(), MAX_WORLD_STATE_ACTORS);
			w.U32(static_cast<std::uint32_t>(dead));
			for (std::size_t i = 0; i < dead; ++i) {
				w.U32(a_msg.raidDead[i].settler);
				WriteRaiders(w, a_msg.raidDead[i].raiders);
			}
		}
		return w.Data();
	}

	inline std::optional<WorldState> detail::DecodeWorldState(std::span<const std::uint8_t> a_data, bool a_globals, bool a_pickers, bool a_marks, bool a_raids)
	{
		Reader r{ a_data };
		r.Type();
		WorldState msg;
		const auto readIds = [&](std::vector<std::uint32_t>& a_out) {
			const auto count = r.U32();
			if (count > MAX_WORLD_STATE_ACTORS) {
				return false;
			}
			a_out.reserve(count);
			for (std::uint32_t i = 0; i < count && r.Ok(); ++i) {
				a_out.push_back(r.U32());
			}
			return r.Ok();
		};
		if (!readIds(msg.deadActors)) {
			return std::nullopt;
		}
		msg.containerFirstIndex = r.U32();
		const auto changes = r.U32();
		if (changes > MAX_WORLD_STATE_ACTORS) {
			return std::nullopt;
		}
		for (std::uint32_t i = 0; i < changes && r.Ok(); ++i) {
			IndexedContainerChange change;
			change.index = msg.containerFirstIndex + i;
			ReadHolder(r, change.change);  // a built holder's builder too (WriteHolder)
			change.playerId = r.U32();
			msg.containerChanges.push_back(change);
			if (IsBlank(change)) {
				const auto run = r.U32();
				if (!r.Ok() || run == 0 || run > changes - i) {
					return std::nullopt;
				}
				for (std::uint32_t k = 1; k < run; ++k) {
					msg.containerChanges.push_back(Blank(change.index + k));
				}
				i += run - 1;
			}
		}
		if (!r.Ok() || !readIds(msg.pickedUp)) {
			return std::nullopt;
		}
		const auto states = r.U32();
		if (states > MAX_WORLD_STATE_ACTORS) {
			return std::nullopt;
		}
		for (std::uint32_t i = 0; i < states && r.Ok(); ++i) {
			RefState state;
			state.refId = r.U32();
			state.open = r.U8();
			state.locked = r.U8();
			if (state.open > RefState::kUnknown || state.locked > RefState::kUnknown) {
				return std::nullopt;
			}
			msg.refStates.push_back(state);
		}
		const auto quests = r.U32();
		if (!r.Ok() || quests > MAX_WORLD_STATE_ACTORS) {
			return std::nullopt;
		}
		for (std::uint32_t i = 0; i < quests && r.Ok(); ++i) {
			QuestStage stage;
			stage.quest = r.U32();
			stage.stage = r.U16();
			msg.questStages.push_back(stage);
		}
		if (a_globals) {
			const auto carrying = r.U32();
			if (!r.Ok() || carrying > quests) {
				return std::nullopt;
			}
			std::uint32_t last = 0;
			for (std::uint32_t i = 0; i < carrying && r.Ok(); ++i) {
				const auto index = r.U32();
				// Each stage once, in order, with globals (a stage with none isn't listed).
				if (!r.Ok() || index >= quests || (i > 0 && index <= last) || !ReadStageGlobals(r, msg.questStages[index].globals) || msg.questStages[index].globals.empty()) {
					return std::nullopt;
				}
				last = index;
			}
		}
		if (a_marks) {
			const auto marked = r.U32();
			if (!r.Ok() || marked > states) {
				return std::nullopt;
			}
			std::uint32_t last = 0;
			for (std::uint32_t i = 0; i < marked; ++i) {
				// Each state once, in order, with a mark (a plain one isn't listed).
				const auto index = r.U32();
				const auto mark = r.U8();
				if (!r.Ok() || index >= states || (i > 0 && index <= last) || mark == RefState::kPlain || mark > RefState::kWentBack) {
					return std::nullopt;
				}
				msg.refStates[index].mark = mark;
				last = index;
			}
		}
		if (a_pickers && r.Ok() && !r.AtEnd()) {  // (a packet that ends here names none, as a file before them has it)
			const auto pickers = r.U32();
			if (!r.Ok() || (pickers != 0 && pickers != msg.pickedUp.size())) {
				return std::nullopt;
			}
			msg.pickers.reserve(pickers);
			for (std::uint32_t i = 0; i < pickers && r.Ok(); ++i) {
				msg.pickers.push_back(r.U32());
			}
		}
		if (a_raids) {
			const auto dead = r.U32();
			if (!r.Ok() || dead > MAX_WORLD_STATE_ACTORS) {
				return std::nullopt;
			}
			for (std::uint32_t i = 0; i < dead; ++i) {
				RaidDead one{ .settler = r.U32(), .raiders = {} };
				if (!ReadRaiders(r, one.raiders) || !IsShareableRef(one.settler) || one.raiders.empty()) {
					return std::nullopt;
				}
				msg.raidDead.push_back(std::move(one));
			}
		}
		if (!r.Ok() || !r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// ---- power armor frames: who used them, and lent between players ------------------------------------

	inline std::vector<std::uint8_t> Encode(const FrameUses& a_msg)
	{
		Writer     w{ MessageType::kFrameUsed };
		const auto count = (std::min)(a_msg.uses.size(), MAX_FRAME_USES);
		w.U8(a_msg.live ? 1 : 0);
		w.U16(static_cast<std::uint16_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U32(a_msg.uses[i].frame);
			w.U32(a_msg.uses[i].base);
			w.U64(a_msg.uses[i].usedAt);
		}
		return w.Data();
	}

	// None if a frame or its base is no plugin's, a frame is named twice, or a live one says a time or names nothing.
	inline std::optional<FrameUses> DecodeFrameUses(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		FrameUses  msg;
		const auto live = r.U8();
		const auto count = r.U16();
		if (!r.Ok() || live > 1 || count > MAX_FRAME_USES || (live == 1 && count == 0)) {
			return std::nullopt;
		}
		msg.live = live == 1;
		msg.uses.reserve(count);
		std::set<std::uint32_t> named;
		for (std::uint16_t i = 0; i < count; ++i) {
			FrameUse use;
			use.frame = r.U32();
			use.base = r.U32();
			use.usedAt = r.U64();
			if (!r.Ok() || !IsShareableRef(use.frame) || !IsShareableRef(use.base) || (msg.live && use.usedAt != 0) || !named.insert(use.frame).second) {
				return std::nullopt;
			}
			msg.uses.push_back(use);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// A frame a loan can name: a spawn's id, or a placed frame's own.
	inline bool IsLoanFrame(std::uint32_t a_id)
	{
		return IsSpawnRef(a_id) || IsShareableRef(a_id);
	}

	inline std::vector<std::uint8_t> Encode(const FrameBorrow& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.spawnId);
		return w.Data();
	}

	inline std::optional<FrameBorrow> DecodeFrameBorrow(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		FrameBorrow msg;
		msg.playerId = r.U32();
		msg.spawnId = r.U32();
		if (!r.Ok() || !r.AtEnd() || !IsLoanFrame(msg.spawnId)) {
			return std::nullopt;
		}
		return msg;
	}

	namespace detail
	{
		// A condition in 0..1, or none (-1), as DroppedItem's.
		inline bool HealthOk(float a_health)
		{
			return a_health == -1.0f || (std::isfinite(a_health) && a_health >= 0.0f && a_health <= 1.0f);
		}

		inline void WriteLent(Writer& w, const LentItem& a_item)
		{
			w.U8(a_item.slot);
			w.U32(a_item.base);
			w.U16(a_item.templateIndex);
			const auto modCount = (std::min)(a_item.mods.size(), MAX_ITEM_MODS);
			w.U8(static_cast<std::uint8_t>(modCount));
			for (std::size_t i = 0; i < modCount; ++i) {
				w.U32(a_item.mods[i].mod);
				w.U8(a_item.mods[i].index);
				w.U8(a_item.mods[i].rank);
			}
			w.F32(a_item.health);
			w.Str(a_item.name, MAX_ITEM_NAME_LENGTH);
			w.U8(a_item.core ? 1 : 0);
		}

		// An item every game has, mods from plugin files, a condition in 0..1 (or none), and a slot of the kit.
		inline std::optional<LentItem> ReadLent(Reader& r)
		{
			LentItem item;
			item.slot = r.U8();
			item.base = r.U32();
			item.templateIndex = r.U16();
			const auto modCount = r.U8();
			if (modCount > MAX_ITEM_MODS) {
				return std::nullopt;
			}
			for (std::uint8_t i = 0; i < modCount && r.Ok(); ++i) {
				ItemMod mod;
				mod.mod = r.U32();
				mod.index = r.U8();
				mod.rank = r.U8();
				if (!IsShareableRef(mod.mod)) {
					return std::nullopt;
				}
				item.mods.push_back(mod);
			}
			item.health = r.F32();
			item.name = r.Str(MAX_ITEM_NAME_LENGTH);
			const auto core = r.U8();
			item.core = core == 1;
			if (!r.Ok() || item.slot >= MAX_LENT_ITEMS || !IsShareableRef(item.base) || !HealthOk(item.health) || core > 1) {
				return std::nullopt;
			}
			return item;
		}
	}

	inline std::vector<std::uint8_t> Encode(const FrameLending& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.ownerId);
		w.U32(a_msg.borrowerId);
		w.U32(a_msg.spawnId);
		w.U8(static_cast<std::uint8_t>(a_msg.refusal));
		const auto count = a_msg.refusal == LoanRefusal::kNone ? (std::min)(a_msg.kit.size(), MAX_LENT_ITEMS) : 0;
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			detail::WriteLent(w, a_msg.kit[i]);
		}
		return w.Data();
	}

	// A spawn, a borrower, and a kit of at most MAX_LENT_ITEMS whose slots are each named once; none with a refusal.
	inline std::optional<FrameLending> DecodeFrameLending(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		FrameLending msg;
		msg.ownerId = r.U32();
		msg.borrowerId = r.U32();
		msg.spawnId = r.U32();
		const auto refusal = r.U8();
		const auto count = r.U8();
		if (!r.Ok() || refusal > static_cast<std::uint8_t>(LoanRefusal::kMax) || count > MAX_LENT_ITEMS || (refusal != 0 && count != 0)) {
			return std::nullopt;
		}
		msg.refusal = static_cast<LoanRefusal>(refusal);
		std::uint32_t slots = 0;
		for (std::uint8_t i = 0; i < count; ++i) {
			auto item = detail::ReadLent(r);
			if (!item || (slots & (1u << item->slot)) != 0) {
				return std::nullopt;
			}
			slots |= 1u << item->slot;
			msg.kit.push_back(std::move(*item));
		}
		if (!r.Ok() || !r.AtEnd() || !IsLoanFrame(msg.spawnId) || msg.borrowerId == 0) {
			return std::nullopt;
		}
		return msg;
	}

	inline std::vector<std::uint8_t> Encode(const FrameReturn& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.borrowerId);
		w.U32(a_msg.ownerId);
		w.U32(a_msg.spawnId);
		w.U8(a_msg.ended ? 1 : 0);
		if (a_msg.ended) {
			return w.Data();
		}
		w.U32(a_msg.cell);
		w.U32(a_msg.worldspace);
		w.F32(a_msg.x);
		w.F32(a_msg.y);
		w.F32(a_msg.z);
		w.F32(a_msg.heading);
		const auto count = (std::min)(a_msg.items.size(), MAX_LENT_ITEMS);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			w.U8(a_msg.items[i].slot);
			w.U8(a_msg.items[i].found ? 1 : 0);
			w.F32(a_msg.items[i].health);
		}
		return w.Data();
	}

	// A spawn; ended, or a place that is one interior, one worldspace or none, at a coordinate the world holds, and at most
	// MAX_LENT_ITEMS answers whose slots are each named once (an item not found has no condition).
	inline std::optional<FrameReturn> DecodeFrameReturn(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		FrameReturn msg;
		msg.borrowerId = r.U32();
		msg.ownerId = r.U32();
		msg.spawnId = r.U32();
		const auto ended = r.U8();
		if (!r.Ok() || ended > 1 || !IsLoanFrame(msg.spawnId)) {
			return std::nullopt;
		}
		msg.ended = ended == 1;
		if (msg.ended) {
			if (!r.AtEnd()) {
				return std::nullopt;
			}
			return msg;
		}
		msg.cell = r.U32();
		msg.worldspace = r.U32();
		msg.x = r.F32();
		msg.y = r.F32();
		msg.z = r.F32();
		msg.heading = r.F32();
		const auto count = r.U8();
		if (!r.Ok() || count > MAX_LENT_ITEMS || (msg.cell != 0 && msg.worldspace != 0) || !InWorld(msg.x) || !InWorld(msg.y) || !InWorld(msg.z) || !std::isfinite(msg.heading)) {
			return std::nullopt;
		}
		std::uint32_t slots = 0;
		for (std::uint8_t i = 0; i < count; ++i) {
			ReturnedItem item;
			item.slot = r.U8();
			const auto found = r.U8();
			item.found = found == 1;
			item.health = r.F32();
			if (!r.Ok() || found > 1 || item.slot >= MAX_LENT_ITEMS || (slots & (1u << item.slot)) != 0 || !detail::HealthOk(item.health) || (!item.found && item.health != -1.0f)) {
				return std::nullopt;
			}
			slots |= 1u << item.slot;
			msg.items.push_back(item);
		}
		if (!r.AtEnd()) {
			return std::nullopt;
		}
		return msg;
	}

	// kReportFrameKit or kFrameKit. At most MAX_LENT_ITEMS items go, the rest are left off.
	inline std::vector<std::uint8_t> Encode(const FrameKit& a_msg, MessageType a_type)
	{
		Writer w{ a_type };
		w.U32(a_msg.playerId);
		w.U32(a_msg.spawnId);
		const auto count = (std::min)(a_msg.kit.size(), MAX_LENT_ITEMS);
		w.U8(static_cast<std::uint8_t>(count));
		for (std::size_t i = 0; i < count; ++i) {
			detail::WriteLent(w, a_msg.kit[i]);
		}
		if (a_msg.base != 0) {
			w.U32(a_msg.base);
			w.U8(a_msg.leftOver ? 3 : a_msg.left ? 2 : a_msg.worn ? 1 : 0);
			if (a_msg.left && !a_msg.leftOver) {
				w.U32(a_msg.left->cell);
				w.U32(a_msg.left->worldspace);
				for (const float one : { a_msg.left->x, a_msg.left->y, a_msg.left->z, a_msg.left->heading }) {
					w.F32(one);
				}
			}
		}
		return w.Data();
	}

	// A spawn id and a kit of at most MAX_LENT_ITEMS whose slots are each named once. An empty kit is a frame with nothing on it.
	inline std::optional<FrameKit> DecodeFrameKit(std::span<const std::uint8_t> a_data)
	{
		Reader r{ a_data };
		r.Type();
		FrameKit msg;
		msg.playerId = r.U32();
		msg.spawnId = r.U32();
		const auto count = r.U8();
		if (!r.Ok() || count > MAX_LENT_ITEMS || !(IsSpawnRef(msg.spawnId) || IsShareableRef(msg.spawnId))) {
			return std::nullopt;
		}
		std::uint32_t slots = 0;
		for (std::uint8_t i = 0; i < count; ++i) {
			auto item = detail::ReadLent(r);
			if (!item || (slots & (1u << item->slot)) != 0) {
				return std::nullopt;
			}
			slots |= 1u << item->slot;
			msg.kit.push_back(std::move(*item));
		}
		if (r.Ok() && !r.AtEnd()) {
			msg.base = r.U32();
			const auto what = r.U8();
			if (IsSpawnRef(msg.spawnId) || msg.base == 0 || what > 3 || (what != 0 && count != 0)) {
				return std::nullopt;
			}
			msg.worn = what == 1;
			msg.leftOver = what == 3;
			if (what == 2) {
				FrameUseBook::Place at;
				at.cell = r.U32();
				at.worldspace = r.U32();
				at.x = r.F32();
				at.y = r.F32();
				at.z = r.F32();
				at.heading = r.F32();
				if (!r.Ok() || !at.IsFinite()) {
					return std::nullopt;
				}
				msg.left = at;
			}
		}
		if (!r.Ok()) {
			return std::nullopt;
		}
		return msg;
	}
}
