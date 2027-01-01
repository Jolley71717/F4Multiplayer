#pragma once

#include "game/BuiltWalk.h"
#include "game/PlacingRules.h"

#include "Protocol.h"

#include <array>
#include <functional>
#include <optional>
#include <span>

// Shared settlement building: what a player places, moves or scraps in workshop mode is copied
// into the other players' games (a plain copy of the object: it isn't part of their workshop, so
// they can't scrap or power it; the builder keeps that). A power wire's copy is drawn from its
// builder's shape; a piece the settlement came with, moved, moves in the others' games instead.
// Copies are removed when the session ends; what a player kept in a copy of a container comes to
// them first. The host also reports the settlement junk its save had scrapped before the session,
// and what it built before the session (BuiltWalk).
// Main thread only.
namespace WorkshopSync
{
	// Hooks the workshop's placed/moved/scrapped events. Call once the game is up; no-op after.
	void Install();

	// Patches the crafting menus' gather so a crafting station that is our copy of a friend's reads our settlement's workbench
	// (its junk and supply lines), as a station of ours does, not our player's things alone (CraftingWorkshop.h). At plugin
	// load (it takes a trampoline call stub); no-op after.
	void InstallCrafting();

	// Patches the game's light maker's power check, so a copy of a friend's light that waits for power (the light bulb) makes
	// its light while it is shown powered, as a powered light of ours does. At plugin load (it takes a trampoline call stub);
	// no-op after.
	void InstallLights();

	// Patches the engine's produce check's power check, so a piece the plugins placed at the host's settlement (the Castle's
	// radio transmitter) can produce here while the host's game powers it. At plugin load (it takes a trampoline call stub);
	// no-op after.
	void InstallProduce();

	// Patches the activate event the engine sends the scripts (TESObjectREFR::ActivateRef), so a friend's E at a workbench of a
	// settlement the host owns, which their own game doesn't, opens workshop mode there (SharedWorkshop::OpensHostBench) instead
	// of the vanilla refusal, without their game claiming anything. At plugin load (it takes a trampoline call stub); no-op
	// after. The site's bytes are checked first: not patched unless they are as 1.11.240 has them (vanilla's refusal then).
	void InstallBenchUse();

	// Patches the engine's two calls that start workshop mode, so it stays shut at the host's settlements for a friend the host
	// hasn't let build (SharedWorkshop::RefusesBench), with a notice. At plugin load (the two share one trampoline call stub);
	// no-op after. A call that isn't as 1.11.240 has it is left alone.
	void InstallBenchDoor();

	// Watches the console's ScrapAll (its execute in the console commands' table swapped for ours): in a session on a friend's
	// game it is refused (it would scrap or store the copies of the host's pieces there, past every scrap and store hook;
	// SharedWorkshop::RefusesScrapAll), said in the console and the log. At plugin load; no-op after. Not watched unless the
	// command runs 1.11.240's execute (another plugin's patch is left as it is).
	void InstallScrapAll();
	// Dev (wsmode): the workbench activation's counts.
	[[nodiscard]] std::string DescribeBenchUse();

	// Patches workshop mode's pick tests and gates for the shared workshop (SharedWorkshop.h): at a settlement the host owns,
	// our copy of one of the host's pieces may be picked and highlighted, to wire it (the pick test, 2195179, at the general and
	// the wire pick), and never grabbed or repaired (Workshop::WorkshopCanSelectRef, where the menu's Accept asks it), stored
	// (Workshop::CanStoreRef) or scrapped (Workshop::WorkshopCanScrapRef); a key's refusal is counted and said, a button hint's
	// is silent. At plugin load (it takes trampoline call stubs); no-op after. Each site's bytes are checked first: none
	// patched unless all are as 1.11.240 has them.
	void InstallPicks();

	// The piece our player holds in workshop mode, a new piece's ghost or one they grabbed, as it is drawn now: for the others to
	// see (PlacingPreview). None: nothing held, a wire, or an object no recipe makes. Main thread.
	[[nodiscard]] std::optional<PlacingRules::Held> HeldPiece();

	// The workbench of the settlement an NPC is a settler of: the one it is linked to here, else the one the host's game named it
	// at, else that of the settlement it stands in. Main thread.
	[[nodiscard]] RE::NiPointer<RE::TESObjectREFR> BenchOfSettler(const RE::Actor& a_actor, std::uint32_t a_sessionId);

	// ---- The host's settlement figures (WorkshopNumbers.h) ------------------------------------------------
	//
	// The host's game tells the session what its workshop bar shows at each settlement its player owns; a friend's game shows
	// those at that settlement instead of its own world's, and puts no worth of copies on its workbench there.

	// Patches the thirteen getter calls of the workshop bar's fill (2225013), so a friend's bar at a settlement the host owns
	// shows the host's figures: display only, nothing is written to the workbench. At plugin load (it takes thirteen
	// trampoline call stubs); no-op after. Every call's bytes are checked first: none patched unless all are as 1.11.240 has
	// them (the figures are then said in a line on entering workshop mode, as they are anyway).
	void InstallNumbers();
	// The figures of the settlements other players' games run, as the server told them (kBenchNumbers). Main thread.
	void OnBenchNumbers(const Protocol::BenchNumbers& a_numbers);
	// A friend's game: the host's figures at that settlement (people, beds, happiness and the rest), or none: the host's game
	// tells none for it (not its player's, the rule off, nothing heard yet). Never any on the host's own game, nor of a
	// settlement a friend's game runs. Any thread.
	[[nodiscard]] std::optional<Protocol::BenchFigures> HostFigures(std::uint32_t a_bench);
	// What friends' pieces count for at that settlement in this game, by ResourceMirror::Kind (all 0: none, or the host's
	// figures are the settlement's here). Their beds too, which are put on no workbench. Main thread.
	[[nodiscard]] std::array<float, Protocol::RESOURCE_KINDS> FriendsWorth(std::uint32_t a_bench);
	// Dev: the counters, and the figures at the workbench (null: the one workshop mode is open at) as key=value.
	[[nodiscard]] std::string DescribeNumbers(RE::TESObjectREFR* a_bench);
	// Dev: off, the bar asks the engine as if unpatched (this game's own figures); on again shows the host's.
	void SetBarForDev(bool a_on);

	// ---- The shared workshop (SharedWorkshop.h) ----------------------------------------------------------
	//
	// A friend's build or wire at a settlement the host owns is a numbered request the host's game performs on its own pieces.

	// Welcomed: the host's own game's player id (0: none, a dedicated server: no game hands over), whose pieces a friend may wire
	// and whose game takes the requests.
	// a_ourId: our player ID in the session. a_sameSession: welcomed back into the session the link failed in.
	void OnWelcome(std::uint32_t a_hostId, std::uint32_t a_ourId, bool a_sameSession);

	// The server has sent all it sends of the session's building after a welcome (the list of what lies about follows it): what a
	// link failure lost of our moves and scraps goes now (WorkshopResend).
	void OnCaughtUp();

	// The host's game: a friend asks for a build or a wire (kWorkshopRequest). Checked, made and finished over the next frames
	// (Frame), and answered.
	void OnRequest(const Protocol::WorkshopRequest& a_request);

	// A friend's game: the host's game (or the server) answered one of our requests (kWorkshopAnswer).
	void OnAnswer(const Protocol::WorkshopAnswer& a_answer);

	// A friend's game: the server names pieces of ours that waited while the host was away from the settlement, and how each
	// stands (kWaitingPieces, WaitingOwn.h). Acted on as each is loaded here.
	void OnWaitingPieces(const Protocol::WaitingPieces& a_word);

	// A friend's game: a packet of ours can't go, as it names a form of a plugin the session's table lacks (a_lacked, in our
	// numbering). A request of ours is answered so here, at once: nobody else will.
	void Unsent(std::span<const std::uint8_t> a_packet, std::uint32_t a_lacked);

	// Patches command mode's give-command for the shared workshop's settlers (SettlerRequests.h): at a settlement the host
	// owns, a friend's job for a settler (workshop mode's command) is kept from the friend's game's workshop scripts and asked
	// of the host's game, which assigns it. At plugin load (it takes a trampoline call stub); no-op after. The site's bytes are
	// checked first: not patched unless they are as 1.11.240 has them (the settlers are then run as before the rule).
	void InstallSettlers();
	// A friend's game: whether the settlement of this workbench is known to be run by the host's game (the rule hands requests
	// over, no answer said the workbench isn't the host's, and an applied answer or one of the host's pieces standing there
	// says it is): its settlers are not taken over here, a job for one is a request. The main thread.
	[[nodiscard]] bool HostRunsSettlement(std::uint32_t a_bench);
	// A friend's game: the host's game named the settlers it has loaded at one of its settlements (kSettlers; workbench 0:
	// forget them all). In workshop mode there, Command is offered on them (SettlerRoster.h). The main thread.
	void OnSettlers(const Protocol::BenchSettlers& a_list);
	// A friend's game: which of the host's pieces have a settler (kTakenPieces; common/TakenPieces.h). The workshop card's
	// warning is kept off those (InstallTaken, at plugin load). The main thread.
	void InstallTaken();
	void OnTakenPieces(const Protocol::TakenPieces& a_list);
	// A friend's game: the host's settlers, loaded or not, and the job each does (kSettlerJobs; common/SettlerJobs.h). The
	// workshop card names that job, and a condition that asks whether one of them is a settler hears yes (InstallJobs, at
	// plugin load). The main thread.
	void InstallJobs();
	void OnSettlerJobs(const Protocol::SettlerJobs& a_list);
	// Whether our player may build at the host's settlements, as the server says (kBuildRight). Taken away while workshop mode
	// is open at one, workshop mode is left at the next frame. The main thread.
	void OnBuildRight(bool a_mayBuild);
	// A friend's game: the host's game named every settlement its player owns and its Local Leader rank (kHostSettlements; none:
	// forget them). At a settlement the host's game runs, the caravan menu (Supply Line, Move) lists those, and workshop mode
	// is told the host's rank (SettlerTransfers.h). The main thread.
	void OnHostSettlements(const Protocol::HostSettlements& a_told);
	// Every game: the settlements a friend's game runs, and whose (kSettlementRunners; SettlementRunners.h). The main thread.
	void OnSettlementRunners(const Protocol::SettlementRunners& a_told);
	// The host's own game: the workbench whose settler that actor of ours is, when it is one to share with friends as a
	// settler (SettlerSpawns::BenchToName: the rule in force and ours the host's game, the actor alive, no companion of our
	// player's, commandable and no robot, and linked as a workshop's own to a settlement's workbench our player owns); 0 when not.
	// For an actor our game made at run time (Spawns::Share); a plugin's settler is every game's and NpcSync's. The main
	// thread.
	[[nodiscard]] std::uint32_t SettlerBenchToShare(RE::Actor& a_actor);
	// A friend's game: whether that actor of ours is a settler, robot or turret of our own world at one of the host's settlements, waiting to be
	// put away for the session (PutAway::SettlerAwaits). Never shared meanwhile (Spawns::Share). The main thread.
	[[nodiscard]] bool AwaitsPutAway(RE::Actor& a_actor);
	// Dev (wsmode): the settlers' counts.
	[[nodiscard]] std::string DescribeSettlers();

	// Dev: a wire between two of our copies of one friend's pieces asked of the host, as workshop mode's wiring is under the rule
	// (wswire takes this path first); what was asked, or none when the rule doesn't apply or the ends aren't such copies.
	[[nodiscard]] std::optional<std::string> RequestWireForDev(RE::TESObjectREFR* a_from, RE::TESObjectREFR* a_to);
	// Dev (wswire, after ConnectSpline): the wire given its shape between its ends by the workshop's own shaping (+38DB50), as
	// the host's wire for a friend is (SharedWorkshop::WireStep::kShape). Whether the workshop's wire check passed it.
	bool ShapeWireForDev(RE::TESObjectREFR& a_wire, RE::TESObjectREFR& a_from, RE::TESObjectREFR& a_to);
	// Dev (wswire, after its connection): the radiator half of the engine's wiring on a new wire's ends, as the host's wire for
	// a friend runs it (SharedWorkshop::WireStep::kRadiatorWireless): an end that radiates and takes no power gathers the
	// receivers in its range. What was done.
	[[nodiscard]] std::string GatherAtRadiatorsForDev(RE::TESObjectREFR& a_from, RE::TESObjectREFR& a_to, RE::TESObjectREFR& a_bench);
	// Dev: a piece of ours scrapped as the engine's scrap does, short of the yield (wsscrap: the rig's cleanup, so no grid names a
	// deleted reference): told to the workbench's scripts, off the grids, links, budget and workbench, reported, deleted. With
	// a_engine, the engine's own scrap instead, as a friend's request runs it (wsscrap <ref> engine: the yield into the workbench).
	[[nodiscard]] std::string ScrapForDev(RE::TESObjectREFR* a_ref, bool a_engine = false);
	// Dev: a piece of ours stored with the engine's own store, as a friend's store request runs it (wsstore: into the
	// workbench's stored list, inside the bench and budget scopes); what ran, and the stored list's count of its base before and after.
	[[nodiscard]] std::string StoreForDev(RE::TESObjectREFR* a_ref);
	// Dev: a move without the engine's grab (wsmove <ref> x y z heading; the heading in radians here). On our copy of the host's
	// piece (a friend's game): the copy put there and its move asked of the host, as a drop of a grabbed copy asks it, but
	// without the grab key's own tests (so the host's refusals can be met: a power piece's copy is asked too); never into
	// a cell that isn't loaded. On a piece of ours (the host's game): moved there with the steps a friend's request runs, its refusals
	// too; what ran, and whether it arrived.
	[[nodiscard]] std::string MoveForDev(RE::TESObjectREFR* a_ref, const std::array<float, 3>& a_position, float a_heading);
	// Dev: wsstack <child> <parent>: the child linked to the parent as a piece stacked on it (the rig has no workshop placement that stacks).
	[[nodiscard]] std::string StackForDev(RE::TESObjectREFR* a_child, RE::TESObjectREFR* a_parent);
	// Dev: whether workshop mode picks the host's copies up in this game (wsmode grab on|off; on by default since the rig proved
	// the engine's grab on a copy: with it off the grab key on a copy is refused).
	void                      SetGrabForDev(bool a_on);
	// Dev: a workbench's stored list (wsstored <bench>: each base and its count); with a_use, one of that reference's base taken off
	// it as placing a stored piece does (wsstored <bench> use <ref>: the dev stand-in for placing it back from the store).
	[[nodiscard]] std::string StoredForDev(RE::TESObjectREFR* a_bench, RE::TESObjectREFR* a_use);
	// Dev: the finish steps run now on a reference of ours, as one of the workbench's pieces (wsfinish); what each did.
	[[nodiscard]] std::string FinishForDev(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_bench);
	// Dev: the shared workshop forced on or off for this game (none: the host's rule), and its state (wsmode).
	void                      SetSharedModeForDev(std::optional<bool> a_on);
	// Dev, the host's game: friends' requests taken but not made or answered while held (wsmode hold), then served (wsmode serve).
	void                      HoldAnswersForDev(bool a_hold);
	void                      LoseAnswersForDev(bool a_lose);  // wsmode lose (dev): builds and wires made, their answers not sent
	// Dev: what workshop mode holds and highlights, for the workshop dev command: "held=<ref> heldBase=<base> newItem=<bool>
	// selected=<ref> editing=<bool> canPlace=<bool> placeStatus=<n> [wireStatus=<name> wireFrom=<ref> wireTarget=<ref>]
	// scrapGate=<n>". held is a new piece's ghost or a grabbed piece (00000000: nothing held); selected is the placement item
	// whatever it is (the highlighted piece at idle); canPlace is Workshop::CanPlaceItem (placeStatus == 1). While a wire is
	// held (its first end set), placeStatus is the spline status by name (SharedWorkshop::WireStatusName) and the wire's ends.
	// scrapGate: the byte the Scrap key needs 0 in before the engine's scrap test is asked.
	[[nodiscard]] std::string HeldForDev();
	// Dev (wsmode scraptest <ref>): the engine's scrap test of the reference (WorkshopCanScrapRef, as the Scrap key asks it)
	// and what it reads: "failed=<field>" first, the test that refused it (SharedWorkshop::ScrapFailName: none, base,
	// blockKeyword, loose, looseNotItem, recipe; a wire is always recipe), then each part, and the gate before it.
	[[nodiscard]] std::string ScrapTestForDev(RE::TESObjectREFR* a_ref);
	[[nodiscard]] std::string DescribeShared();
	// Dev: workshop mode's general pick watched (wsmode pick): a_watch set, a reference to watch (each run whose search reaches
	// something else then logged, and an unchanged one every 2 s, at most four a second) or none (null) to stop; then the
	// pick's counts, its last run (the ray, each hit the search reached near to far with what the pick made of it, what it
	// picked, and every hit of the cast: body, reference, layer, distance) and where the watched piece (or with null, the one
	// that was watched) stands from that ray (miss: how far its bound's center is off the ray, against its radius), with its
	// own bodies and whether the cast hit one (inCast). Then the wire pick's (it runs each frame the placement item is a wire, held or highlighted): its counts,
	// last run and target (what its filter passed), and where the watched piece stands from its ray ("| wire <ref>: ...").
	[[nodiscard]] std::string PickForDev(std::optional<RE::TESObjectREFR*> a_watch);

	// Places copies (and scraps pieces of the world) that were waiting for their cell to load and, on
	// the host (a_host), walks the loaded cells for junk scrapped, and pieces built, before the session. Call every frame
	// while in a session.
	void Frame(bool a_host);

	// The reports to send now: no more than SendPacer::WORKSHOP_PER_SECOND a second, the rest waiting their turn
	// in order. a_sending: false while they can't be (not in a session): all of them are dropped, but for moves and
	// scraps made while a session's link is down (WorkshopResend), and a piece of
	// the world they reported scrapped is reported again when the walk finds it.
	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeOutgoing(bool a_sending);

	// The reports still waiting from the world before the last load (OnGameLoaded fences them), to send just before the
	// request for the session's changes that follows the load: the server tags what a game builds with the world its next
	// record names, so one of the old world's sent after the request would be taken for the loaded world's, looked for
	// there, and removed for everyone. As many as the pacer lets go now; the rest of them are dropped (logged). But a_sameWorld
	// (the loaded world has the key the server last heard, Drops::SameWorldAsTold: a death reload, a quickload) sends none
	// ahead and drops none: after the request they are tagged with that same world, so they wait their turn as ever.
	[[nodiscard]] std::vector<std::vector<std::uint8_t>> TakeFromWorldBefore(bool a_sameWorld);

	// Another player built, moved or scrapped something: in line behind what came before, and placed a
	// few a frame (Frame). a_live: as it happened (kWorkshopItem), not the session's catch-up (kWorkshopItems).
	void Apply(const Protocol::WorkshopItem& a_item, bool a_live = false);

	// One packet of what the session keeps as built by us (after the welcome and each load): each piece is looked for in
	// our world, and what it lacks is reported gone, for the server to take out for everyone (WorkshopAudit).
	void AuditOwn(const std::vector<Protocol::WorkshopItem>& a_items);

	// Whether the reference is a settlement's workbench (whatever its state): what a friend's build or scrap
	// must name as its workbench, and a container no friend's loot changes.
	[[nodiscard]] bool IsWorkbenchAnchor(const RE::TESObjectREFR* a_ref);

	// A build our workshop mode placed at a friend's workbench is kept back from the host until the takes of its
	// components from the shared pile are answered (Storage::BuildPlaced says which builds). Storage then calls one of
	// these for the piece, on the main thread.
	enum class BuildTakeBack : std::uint8_t
	{
		kDone,   // the piece is gone from our game, and nothing was asked of the host
		kLater,  // the player holds the piece: to be asked again
		kKept,   // not to be taken back (not kept back any more, gone, or wired meanwhile): it stands
	};
	// Its components couldn't be paid: the piece goes, unasked.
	[[nodiscard]] BuildTakeBack TakeBackBuild(std::uint32_t a_piece);
	// It stands: asked of the host now.
	void BuildSettled(std::uint32_t a_piece);

	// The workbench the reference is linked to as one of its settlement's workshop items (a piece built there), if any.
	[[nodiscard]] RE::TESObjectREFR* WorkbenchOf(const RE::TESObjectREFR& a_ref);

	// Dev: whether workshop mode lets the player scrap the reference (the game's own test).
	[[nodiscard]] bool WorkshopModeScraps(RE::TESObjectREFR& a_ref);

	// Dev: a reference just made of a container that comes with things of its own is emptied, as workshop mode's build empties it
	// (+392A7A) before the placed event. Anything else is left alone. Main thread.
	void EmptyAsBuilt(RE::TESObjectREFR& a_ref);

	// Dev: reports an existing reference as if the player had just placed (or scrapped) it.
	void Report(RE::TESObjectREFR* a_ref, RE::TESObjectREFR* a_workshop, std::uint8_t a_op);

	// Removes every copy (leaving the session). One whose cell isn't loaded then is deleted when it is (Sweep).
	void Reset();

	// The session is left for good (after Reset: a switch of server, or leaving), not a link failure the game rejoins after:
	// nothing asked of the host is asked again, and our pieces still waiting for its answer go.
	void OnSessionLeft();

	// Out of a session, every frame: the copies left to delete (their cell wasn't loaded, or their 3D was still loading) go
	// once they may.
	void Sweep();

	// A save is about to load: the lights of the copies we showed powered are forgotten before the load's threads make the
	// loaded world's lights (an old copy's ID may name a light of ours there).
	void BeforeLoad();

	// A save was loaded (or, a_newGame, a new game started): the copies made before it are let go (the session sends its
	// building again), and its cells are walked again for scrapped junk.
	void OnGameLoaded(bool a_newGame);

	// A load's (or a new game's) work is over, whether or not OnGameLoaded ran (an earlier step of the session's may have
	// thrown): if the block on friends' values that the load set (ResourceMirror::Applier::BeforeLoad) is still on, the
	// new world's clear is done now (Applier::ForgetWorld), so the block can't outlast the load. Main thread.
	void AfterLoadWork(bool a_newGame);

	// The loaded save is another character's world (the session is left): the copies were placed in the world before
	// the load, and their handles name nothing of ours now (or something else). Forgotten, not removed.
	void OnWorldGone();

	[[nodiscard]] std::string Describe();

	// Copies of other games' pieces (and the host's pieces for a friend) made so far this game: the dev command scriptping
	// logs it with each ping. Main thread.
	[[nodiscard]] std::uint32_t CopiesMade();

	// Dev: what the reference is to the workshop: its base's type, whether it is one of our copies or a workbench,
	// its linked references, power links and wire (spline) data, and which extra data it carries.
	[[nodiscard]] std::string DescribeRef(RE::TESObjectREFR* a_ref);

	// Dev: the workbenches the walk found (or this one), with whether the player stands in each one's
	// build area; for any other reference, what the walk makes of it.
	[[nodiscard]] std::string DescribeBenches(RE::TESObjectREFR* a_ref = nullptr);

	// ---- Power (see WorkshopPower.h) -----------------------------------------------------------------
	//
	// Our copies of friends' pieces can't be picked in workshop mode (so no wire reaches one), and none is ever left on
	// one of our power grids: one found there is taken off (every few seconds, before every save, and before it is
	// deleted). Our own pieces' power is sent to the others, and their copies here show what their builder's game says.

	// Which of another player's pieces their game powers.
	void ApplyPower(const Protocol::PowerStates& a_power);

	// What another player's armor racks wear in their game: our copies of them show it (RackGearShare.h). a_us: our own number.
	void ApplyRackGear(const Protocol::RackGears& a_gear, std::uint32_t a_us);

	// The game moved an item between two inventories (or out of one, or into the world as a_ref). True when it is our work on a
	// friend's armor rack's copy, or something that got out of or into one, which is put right on the main thread. Any thread.
	[[nodiscard]] bool OnRackMoved(std::uint32_t a_from, std::uint32_t a_to, std::uint32_t a_item, std::int32_t a_count, std::uint32_t a_ref);

	// A save comes: no friend's armor rack's copy goes into it dressed. AfterSave lets them be dressed again.
	void BeforeSaveRacks();

	// Which of another player's pieces are damaged or destroyed in their game, and how far (WorkshopDamage.h): our copies
	// of them show that and nothing else, wrecked or mended to it. Our own pieces' damage is sent to the others the same way.
	void ApplyDamage(const Protocol::PieceDamages& a_damage);
	// Dev (`wsdamage`): the damage mirror's counters; one reference's damage here and what is said or wanted of it; and the
	// mirror's kill switch (off: copies are left as our own game has them; on: each is shown afresh).
	[[nodiscard]] std::string DescribeDamage();
	[[nodiscard]] std::string DescribeDamageOf(RE::TESObjectREFR* a_ref);
	void                      SetDamageMirrorForDev(bool a_on);
	// Dev (`wsdamage wreck`): a piece of ours left destroyed with no health, as the engine's damage leaves one, without the
	// damage (no explosion, no event): for a test of the mirror and the repair that can't shoot the piece down.
	[[nodiscard]] std::string WreckForDev(RE::TESObjectREFR* a_ref);
	// The dev channel's `wsdamage repairs on|off` (off: the host's game refuses friends' repairs, as with its setting off) and
	// `wsdamage cost <ref>`: what a piece of ours would cost to repair and whether its workbench can pay it.
	void                      SetRepairsForDev(bool a_on);
	[[nodiscard]] std::string RepairCostForDev(RE::TESObjectREFR* a_ref);

	// ---- Using what someone built (see BuiltUse.h) -----------------------------------------------------
	//
	// Our player's E on a copy of a friend's switch, button or built door goes to the friend's game, which presses its own
	// piece. Our own switches' and built doors' open state is sent to the others, and their copies here are set as their
	// builder's game has them.

	// A friend's press on their copy of one of our pieces (Protocol::Activation with its builder): pressed here by their
	// stand-in, or set as the press left their copy, as the piece's use says (BuiltUse::Decide).
	void ApplyBuiltPress(const Protocol::Activation& a_press);
	// The open state of another player's switches and built doors in their game.
	void ApplyBuiltStates(const Protocol::BuiltStates& a_states);
	// The animation events another player's built machines were last given in their game (MachineShare.h).
	void ApplyBuiltAnims(const Protocol::BuiltAnims& a_anims);
	// Dev (`wsuse`): the counters, and what a reference is to this (its use, its state, a copy's key and want).
	[[nodiscard]] std::string DescribeBuiltUse();
	[[nodiscard]] std::string DescribeBuiltUseOf(RE::TESObjectREFR* a_ref);
	// Dev (`wsuse copy <theirRefHex>`): our copy of a piece of anyone's, by its builder's reference ID (the rig presses it).
	[[nodiscard]] std::string FindCopyForDev(std::uint32_t a_theirRef);

	// Someone joined: all our pieces' power, and their damage, goes to them.
	void OnPlayerJoined();

	// Another player's report of what their pieces count for in their settlements: a friend's piece we have a copy of counts
	// at its workbench here too, as a modifier the session alone holds (ResourceMirror.h, WorkshopResources.h).
	void ApplyResources(const Protocol::ResourceStates& a_resources);
	// The co-save record of what a save held of friends' pieces on our workbenches (nothing, unless the hush before it
	// failed or didn't run; made fresh for each save), and the one a load read, taken off once the load is over. Run on the save's or the load's thread.
	[[nodiscard]] std::vector<std::uint8_t> ResourceSaveRecord();
	void LoadResourceRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve);
	void RevertResourceRecord();
	// The co-save record of the copies of friends' pieces a save may hold (SavedCopies.h: those kept, those waiting to be
	// deleted, and those an earlier load named that weren't found yet; made before each save), and the one a load read,
	// whose copies are removed as their cells load once out of a session. Run on the save's or the load's thread.
	[[nodiscard]] std::vector<std::uint8_t> CopiesSaveRecord();
	void LoadCopiesRecord(std::span<const std::uint8_t> a_bytes, const std::function<std::optional<std::uint32_t>(std::uint32_t)>& a_resolve);
	void RevertCopiesRecord();
	// Dev: the resource mirror's counters, and what is on each workbench.
	[[nodiscard]] std::string DescribeResources();

	// Someone left: their copies keep what they show, and are not shown again until their game says so (main thread).
	void OnPlayerLeft(std::uint32_t a_playerId);

	// A save is about to be written (main thread): no grid of ours may name a copy, and each friend's piece shown powered is shown
	// unpowered for it (Mirror::Hush: a save keeps what a copy's graph was told, and a load would bring a friend's generator back
	// running, with no session to stop it); AfterSave shows them as their builders' games say again.
	void BeforeSave();

	// A save is about to be written (main thread), a step of its own so nothing else before the save can keep it from running:
	// what friends' pieces count for comes off our workbenches (Applier::Hush), and this save's record says what didn't.
	void BeforeSaveResources();

	// The save is over (main thread): the copies shown unpowered for it are shown as their builders' games say again, and
	// friends' pieces' worth goes back on our workbenches.
	void AfterSave();

	// The save is written (its own post-save message, before anything else runs: not posted a frame later): our own settlers
	// put away at the host's settlements, whose disabled flag BeforeSave cleared so the save holds them standing, get it back.
	void AfterSaveSettlers();

	// Dev: a friend's game said this piece of theirs is powered or not, as the server's relay would say (wspower want).
	bool SetPowerWantForDev(std::uint32_t a_player, std::uint32_t a_ref, bool a_powered);

	// Dev: a log line for each copy a save's hush is about to touch (wspower hushlog on|off; off by default): the rig's hush
	// probe, so a crash in the middle of a hush names the copy in the log's last line. Says the new state.
	std::string SetHushLogForDev(bool a_each);

	// Whether the reference carries the keyword every workshop copy is given (the game's WorkshopBlockInteractionKeyword,
	// since 0.9.0, saved with the copy): a power armor frame made at runtime that has it is a copy an older version's
	// workshop sync made of a frame (FrameShare::Ghost), never a suit of the player's own.
	[[nodiscard]] bool IsCopyMarked(const RE::TESObjectREFR& a_ref);

	// Whether the reference is a player's own workshop piece: linked to a workbench as one of its items (or a workbench itself),
	// not deleted, and no copy of ours (a copy, a retired one, one marked as a copy). SaveGuard never drops such a one's record,
	// whatever buried id it holds (the engine hands a freed id out again). Main thread.
	[[nodiscard]] bool PlayersOwnPiece(RE::TESObjectREFR& a_ref);

	// What a runtime actor is to the workshop's sync (BuiltWalk::PieceActor): our copy of a friend's turret or robot, our own
	// that the others hold copies of, or an NPC as any other. One shared as a piece is never shared as a spawn too
	// (Spawns::Share asks). The main thread.
	[[nodiscard]] BuiltWalk::ActorPiece PieceActor(RE::Actor& a_actor);
	// Whether the actor is our copy of a friend's armor rack: nothing goes into it or comes out of it (ArmorRacks.h). Any thread.
	[[nodiscard]] bool IsFriendsRack(RE::Actor& a_actor);
	// Whether the spawn our game shares this actor of ours under ends, as it is a piece we reported since (BuiltWalk::EndsSpawn).
	// The main thread.
	[[nodiscard]] bool EndsSpawn(RE::Actor& a_actor);

	// Whether the reference holds anything in our game.
	[[nodiscard]] bool HoldsAnything(RE::TESObjectREFR* a_ref);

	// Dev: whether copies are kept out of workshop mode's reach (off: to try the repair), and the audit run now.
	void                      SetBlockCopies(bool a_block);
	[[nodiscard]] std::string AuditNow();
	// Dev: the reference shown powered (or not) as a friend's copy is; false if the game didn't take it.
	bool                      ShowPoweredForDev(RE::TESObjectREFR* a_ref, bool a_on);
	[[nodiscard]] std::string DescribePower();
	// Dev: what is put away of ours at the host's settlements (PutAway.h); and one reference by hand, for the experiment of
	// putting a piece away: 'cull', 'collision' or 'both' hide it, 'off' shows it. Said back: its 3D, culled, position.
	[[nodiscard]] std::string DescribePutAway();
	// Dev: an armor rack as our game sees it when it tells friends what its own racks wear: ours, linked, listed, worn, told.
	[[nodiscard]] std::string DescribeRack(RE::TESObjectREFR* a_ref);
	// What our game would hide of the settlement's own things around our player, had a friend scrapped them (WorkshopCleared):
	// how many are left standing and why, and the first 40 it would hide.
	[[nodiscard]] std::string DescribeClearable(RE::TESObjectREFR* a_bench, float a_radius);
	[[nodiscard]] std::string PutAwayByHand(RE::TESObjectREFR* a_ref, std::string_view a_mode);
	// Dev: each copy here, and whose piece it is: "copy=builder:theirRef".
	[[nodiscard]] std::string DescribeCopies();

	// ---- Built containers' loot (game/BuiltHolders.h) ------------------------------------------------
	//
	// A container a player built is named in the session's loot by its piece's key: (builder, their reference ID), the key
	// of our copy book. Main thread.

	// The piece a container our game made at runtime is: our own built container ({0, its ID}: one of a workbench's pieces,
	// no copy), or our copy of another player's ({builder, their ID}); none for anything else (no container, a workbench, a
	// copy on its way out).
	[[nodiscard]] std::optional<std::pair<std::uint32_t, std::uint32_t>> BuiltContainerKey(RE::TESObjectREFR& a_ref);
	// The same for a piece of any kind.
	[[nodiscard]] std::optional<std::pair<std::uint32_t, std::uint32_t>> BuiltPieceKey(RE::TESObjectREFR& a_ref);
	// Our copy of that player's piece, here or not: its reference ID, 0 when none.
	[[nodiscard]] std::uint32_t CopyOfPiece(std::uint32_t a_builder, std::uint32_t a_ref);
	// Our copy of that player's piece while it is here (in memory, in a cell) and a container: its reference ID, 0 when none.
	[[nodiscard]] std::uint32_t LiveCopyOf(std::uint32_t a_builder, std::uint32_t a_ref);
	// Dev: the power grids of this workbench (or of every one seen), with any copy or deleted reference they name.
	[[nodiscard]] std::string DescribeGrids(RE::TESObjectREFR* a_bench = nullptr);
}
