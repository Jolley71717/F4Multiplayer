# The engine trace

A rig run can prove what the game runs, not only what the decompile says it would: which engine functions were
called, how often, on which threads, and in what order against each other and against the plugin's own work. The
trace counts calls to a fixed list of engine functions (probes) while the game runs, keeps an ordered record of the
ones that matter for ordering, and writes both out on demand, in lines a rig plan's checks read.

It is a developer's tool. Nothing is patched until the dev channel's `enginetrace on` (or the rig's `sEngineTrace` ini
key, honoured only with `bDevChannel=1`) asks for probes by name, and a player's game never does either.

The same trace is also its own mod for other mod authors, [Berry Mentats](https://github.com/Jolley71717/BerryMentats),
on [Nexus Mods](https://www.nexusmods.com/fallout4/mods/112580) too. It takes any probe by Address Library ID or name, turns
on from the game's console and doesn't need F4Multiplayer.

## Probes

The probes are compiled in (`src/trace/Probes.h`), never typed in: `enginetrace on` takes names from that table only.
Each was read in the game's own code (1.11.240, decompiled) before it went in: its prologue, that no jump lands inside
the bytes it moves, and what its arguments are. The table's comment gives each one's evidence by +RVA. Kinds:

- **entry**: the function's first whole instructions (5 to 16 bytes) move to a stub of ours and a 5-byte jump takes
  their place. Every caller is seen, direct or through a vtable.
- **wrap**: as an entry, but the stub calls the rest of the function and records again as it returns: a row with
  extra 0 as it is entered and one with extra 1 as it returns, on the same thread. Only for code with no stack
  arguments whose moved instructions don't touch rsp. `JobList_MainStep` is one: +BD7240, wrapped at the 10-byte
  thunk +BD6D40 that is its only way in (DynamicJobList's handler table, an initialized pointer at +2F31048). Despite
  its name it never runs on the main thread: it is DynamicJobList's end callback, run by JobListManager::ServingThread
  (+BD7430) inside the serving cycle that Main::Update kicks (+BD5190) and waits for (+BD51C0).
- **call**: one `call rel32` points at a stub instead. That caller only (used where the function itself is too small to
  patch: `Actor_GetLevel` is 16 bytes, so its two calls from the leveled-list code are probed).
- **slot**: one vtable slot points at a stub. Calls through that class's vtable only (`Actor_Update`: Actor's vtable,
  slot 0xCF; the player's own vtable has its own update and is not counted).
- **mark**: nothing patched. A point in the plugin's own code, sent through `Trace::Mark` (below).

For the console's timing (what the plugin queues as a console line against what it now asks of the engine at once):
`Console_RunQueuedCommands` +1036880 (ID 2248538, the walk of the console queue, once a frame), `Script_CompileAndRun`
+5B2690 (2204287, each line the walk runs), `Actor_SetGhost` +C5D360 (2229669), `Actor_AddToFaction` +C8F9F0 (2230113),
`Actor_RemoveFromFaction` +C8FB70 (2230115), `Actor_KillImpl` +CA00C0 (2230339, extra: the killer),
`Actor_CalculateEssentialProtected` +C5B2B0 (2229621), `ActorEquipManager_EquipObject` +CE5E20 (2231392, extra: the item) and
`TESObjectREFR_AddInventoryItem` +502C70 (2200949, extra: the item; its tag a container or an actor, never filtered). The
last three are busy (the player's update works the protection out every frame; a cell's load equips and fills many
actors): counted, not in the default ring, so a plan names them with `ring` and narrows the first two with `only`.

`enginetrace list` shows them all, with their state. Today's table: `Actor_Reset3D` +C742F0, `Actor_Reset3DRun`
+CA2550, `AIProcess_Update3dModel` +D02600, `ReleaseList_4C18D0` +4C18D0, `TaskQueue_Drain` +C45150,
`JobList_MainStep` +BD7240 (wrap), `JobList_Wait` +16884A0, `Actor_Update` (slot 0xCF), `VM_DispatchMethodCall` +211D030 (a
method queued on a script object, counted only), `Actor_MoveStep` +C66910,
`Actor_ApplyMovementDelta` +CAB070, `Actor_SetPosition` +C60B50 and `REFR_SetLocation` +513DB0 (ID 2201138, the write every placing ends in; their extra is who called, an RVA of the game's in decimal, 0 for one of our hooks), `Actor_Swim` +CA5F90, `Actor_Subgraph_CB3560`,
`Actor_WeaponSubgraph_CB37A0`, `Actor_PerformAction` +CD6C60, `LoopingActivate_Handle` +E00360 (a drink's sip), `Anim_ReevaluateGraphState` +E00390,
`TESQuest_SetStage` +66B550, `TESQuest_SetCompleted` +66ACE0, `ExtraDataList_SetOwner` +27AC00 (a reference's owner set: a settler's assignment lands there; counted only), `QuestEvent_668260`,
`Sky_ForceWeather` +6BFCE0, `Sky_SetWeather` +6BFB60, `Regions_Pick_DA6DD0` +DA6DD0 (the regions over a position picked,
the weather region among them: on the player's cell change), `Budget_AddObject` +3903E0, `Budget_RemoveObject` +3905A0, `Actor_GetLevel_31939B`, `Actor_GetLevel_317960`, the
engine's window-message pumps `Pump_C336B0`, `Pump_C33950`, `Pump_C3A010`, `Pump_C3B030`, `Pump_C42470`, the scene walk's
probes `TESAnim_Queue` +BD5760 (its roots taken and walk jobs queued), `WalkJob_4C1A30` +4C1A30 (one walk run on a
worker; counted only), the disable's `Actor_Disable` +C5D0D0 and `REFR_DisableRun` +515FC0, `Actor_Drop3D` (the call at
+C58F81 in Actor::Set3D, reached only when an actor's 3D is dropped), `TESObjectREFR_SetDelete` +4FAAE0 (a reference deleted: a copy and the markers its scripts placed; counted only), and the
plugin's marks `f4mp_frame`, `f4mp_disable`, `f4mp_reset3d_queued`, `f4mp_friends_blow` (a friend's blow on an NPC we run, tagged with the NPC, extra 1 when it got the engine's hit reaction) (and `f4mp_drop3d_hold`, `f4mp_drop3d_release`,
reserved for when the plugin holds 3D drops).

For the ride on an elevator (Session.cpp's SupportOf, which copies the body our character stands on during `f4mp_frame`):
`CharController_SetSupportBody` +1897140 (ID 2278217, tag: the controller, extra: the body). It takes no lock, so a call from
another thread while we copy the pointer could free the body under us. `between f4mp_frame CharController_SetSupportBody`
answers that in its `concurrent` count, which must be 0. The verdict leaves that count out. Counted only, a plan names it
with `ring`.

For a friend's loot put into our world at once (InventoryNow): `TESObjectREFR_RemoveItem` +500BA0 (ID 2200919: every
reference's removal, an actor's too, as Actor's own +C9ACD0 calls it first), `TESObjectREFR_AddInventoryItem` +502C70
(2200949, extra: the item) and `TemplateItems_CreateInstanceData` +2550F0 (2189244, an item's instance built from its
template; tag: the item). The first two's tag is the reference, a container or an actor; none is filtered. All three are counted, not in the default
ring (a cell's load fills many inventories): a plan names them with `ring`.

For the shared workshop and the settlement's other syncs, each in the default ring, the engine's side:

- `Workshop_PlaceCurrentReference` +398CB0 (ID 2195155). Workshop mode's own placement, so a player's real build and never
  the plugin's finish of a friend's piece.
- `Workshop_PutDown` +397780 (2195152). Workshop mode puts the held piece down, new or moved. The menu's Accept
  reaches this one on a plain Enter, and PlaceCurrentReference only in one mode after it, so this is the one that counts a
  player's builds. The plugin never calls it.
- `Workshop_MakeReferenceStatic` +38C3B0 (2195055). The last step of a placement or a move's drop, and of the plugin's
  finish too. Its tag is the piece.
- `Workshop_ScrapReference` +393F30 (2195125). The engine's scrap.
- `Workshop_DestroyItem` +393220 (2195122). The engine's store, and a piece's wires taken with it. Its extra is the store
  flag.
- `Workshop_FinishDestroyItem` +393660 (2195123). What a scrap and a store both end in, the destroyed event and the budget.
- `PlayerCharacter_GiveCommand` +D733A0 (2233152). The player's command to an NPC. Its extra is the command, 10 for a
  settler's job.
- `SendCommandModeGiveCommand` +52C310 (2201591). That command's event to the scripts, which a friend's job at the host's
  settlement never reaches.
- `Console_ShowMap` +5C8770 (2204588). The console's ShowMap, which MapShare queues for a friend's discovery.

The plugin's marks for the same syncs:

- `f4mp_ws_request`, a workshop request sent to the host's game. Tag the host's piece or the base built, extra the op.
- `f4mp_ws_serve`, the host's game carrying a friend's request out, just before the finish of a build, the wire made, the
  scrap, the store or the settler's job queued. Tag the piece (for a wire its first end), extra the op.
- `f4mp_ws_adopt`, our piece taken as our copy of the host's, just before it leaves our budget.
- `f4mp_ws_copy` and `f4mp_ws_copy_gone`, a copy of another game's piece made or discarded.
- `f4mp_loot_sent` and `f4mp_loot_apply`, our container change reported or a friend's put in here. Tag the container,
  extra the item.
- `f4mp_map_apply`, a friend's map discovery queued here. Tag the marker.

`tools/rig/plans/` has a plan that counts them all in both games, so each change is seen to land once, in the right game,
with no echo back.

### How a probe runs

An entry, call or slot stub never wraps the engine's function. It saves every volatile register and the flags, calls
the recorder with the probe's number and the first three argument registers, puts everything back, runs the moved
instructions (an entry probe) and jumps on. The function then runs with exactly the arguments, stack and return
address its caller gave it, and returns its own value straight to that caller. So one stub serves every signature,
float and stack arguments included (the unit tests run stubs against functions written as bytes to prove it). A moved
instruction that reads memory relative to the instruction pointer (`Pump_C42470`'s) has its displacement set again for
the stub's place. A wrap's stub then calls the rest with a frame of its own (32 bytes of shadow space, 16-aligned),
keeps rax and xmm0 across its second record, and returns them.

Off, a stub reads one byte (`recording`) and goes straight on. The recorder takes no lock and allocates nothing: its
counters are relaxed atomics, and the ring is a fixed array of 262,144 rows (8 MB, made at the first `on`). A writer
claims its slot by compare-exchange, only from an older row, and writes its fields under that claim. A writer that
finds the slot already claimed, or holding a newer row (it was preempted while the ring went round), gives its row up
and counts it as `lost`, so no row is ever made of two calls. `clear` starts a new generation, so a write still in
flight from before it can't land in the cleared ring.

### Safety

- Before every patch the place is checked against 1.11.240: the moved bytes, the call's target, the slot's function
  (or one of the plugin's own hooks already in the slot, such as Puppets'). The Address Library's offset for the ID is
  checked against the table's +RVA too. Anything else is refused with a line in the log
  (`EngineTrace: <probe> refused: <why>`), never patched.
- Patching happens with every other thread of the game suspended. The threads are listed by the kernel
  (NtQuerySystemInformation) into memory made beforehand, and listed again once all are stopped. A thread started
  since, a live one that couldn't be stopped, or one stopped inside the instructions being moved means everything is
  resumed and tried again, up to 50 times. A probe a thread keeps standing in is then refused by itself and the rest
  are put in. Between suspend and resume only system calls run.
- The stubs live in 64 KB of the trace's own, allocated near the game's code. The plugin's shared trampoline (2048
  bytes, mostly used) is not touched.
- Each stub's framed stretches have x64 unwind data (RtlAddFunctionTable). The exception dispatch, debuggers and a
  crash dump's walker step from inside the recorder over the stub to the engine's caller (the unit tests walk one).
  RtlCaptureStackBackTrace and ETW's kernel-side walk don't read added tables and still stop at a stub, as they do at
  any code made at run time. So don't trust a WPR trace's stacks while the trace records.
- A form ID is read from an argument under `__try`: a stale pointer faults there and stops there.
- `sEngineTrace` is honoured only with `bDevChannel=1` (a warning names the probes), and its probes go in at the first
  frame after the game's data loaded, once every plugin has hooked what it hooks at load. A place another plugin has
  patched by then is refused.
- Patches stay in once made; `enginetrace off` stops recording.

## The command

| | |
|---|---|
| `enginetrace` / `status` | `enginetrace=on selected= in= refused= of= filter= ring=rows/capacity dropped= lost= frame=` |
| `enginetrace on [probe,...\|all]` | puts in the probes not in yet (all with no list), selects them, records |
| `enginetrace off` | stops recording; the counts and rows stay |
| `enginetrace dump` | one log line per probe, and the ring's rows to `F4Multiplayer_enginetrace.csv` beside the log |
| `enginetrace clear` | every count and row gone |
| `enginetrace list` | each probe: kind, +RVA, `on`/`idle`/`off`/`refused`, `ordered` |
| `enginetrace only <formid>\|players\|all` | actor probes' calls for one actor, for the players (ours and the stand-ins'), or everyone's. Probes whose tag is no actor (quests, job lists) and the plugin's own marks are never filtered |
| `enginetrace ring <probe,...\|all\|default\|none>` | which probes' calls become ring rows (`default`: the table's `ordered` ones). Busy probes (`JobList_Wait`, 39 callers, many a frame; `Actor_Update`; the movement probes) are counted only: named here, they fill the ring in seconds |
| `enginetrace order <a> <b> [same]` | over the ring: in each frame (with `same`, each frame and actor, and each item too when both probes' extra is a form, as a give's and an equip's are) where both ran, whether a's first call came before b's: `order a<b groups= held= broke= onlyA= onlyB= firstBroke= dropped= lost= verdict=` |
| `enginetrace between <span> <probe,...>` | over the ring: the listed probes' rows on the main thread inside each of the span probe's main-thread spans, entered (extra 0) to returned (extra 1): `between span spans= inside= concurrent= split= open= stale= offMain= firstInside= firstProbe= dropped= lost= verdict=`. The span is `f4mp_frame` or a wrap probe that runs on the main thread (`JobList_MainStep` runs on the serving thread: its rows are all `offMain`) |
| `enginetrace window <open> <close> <probe,...> [outside]` | over the ring, every thread: a window runs from a row of `open` to the next row of `close` (a wrap's or `f4mp_frame`'s rows open only as they begin and close only as they end); the listed probes' rows inside and outside windows: `window open close [outside] windows= inside= outside= early= pending= open= frames= firstInside= firstProbe= firstOutside= dropped= lost= verdict=`. With `outside` the check turns round: every listed row inside a window |

`verdict` is what a plan asserts:
- `pass`: there was evidence (`groups` or `spans` above 0) and the ring is whole (`dropped=0 lost=0`).
- `fail`: the rows show the order broken (`broke` or `inside` above 0; for `window ... outside`, `outside` above 0).
- `empty`: there was nothing to judge.
- `unproven`: the ring dropped or lost rows (a row written over could hide a break, and a row lost could fake one),
  or, for `between`, a span never returned (`stale`).

Turn recording `off` before asking, so no row is mid-write while the ring is read.

`between`'s other numbers:
- `concurrent`: listed rows from other threads during a span (not nested in it). The verdict leaves them out: a `pass` says none of
  ours ran nested inside the step on the main thread, not whether they raced the job threads.
- `split`: spans in which `BSGraphics::State::frameCount` ticked. The frame count is not the anchor, so this shows the
  rig where the counter turns against the step.
- `open`: a span cut off by the ring's start or not yet returned.
- `stale`: a begin that never returned and isn't the last, as when an exception unwinds out of the function past the
  stub. Every row after it would look inside, so the verdict is `unproven`.
- `offMain`: the span probe's rows on other threads. If the step ran there, `spans` stays 0 and the verdict `empty`.

`window` is for a stretch that crosses threads, as the scene walk does. `TESAnim_Queue` (PostAllRenderJobList's TESAnim
step, on a job list thread) takes each animated root with a reference and queues its walk on DynamicJobList, which runs
it in the next serving cycle; `JobList_MainStep` (+BD7240, at that cycle's end) lets go of those references first and
waits for the walk last. So a walk runs inside a `WalkJob_4C1A30` to `JobList_MainStep` window (a walk's row is written as
it begins, and +BD7240 returns after the last one ends), and a 3D detached outside every such window is never detached
under a walk. `window f4mp_frame f4mp_frame <probes>` reads the plugin's frames as windows (a begin opens, an end
closes). Its numbers:
- `early`: listed rows before the ring's first open (that window's open may be written over): not judged.
- `pending`: listed rows in a window still open at the ring's end: not judged.
- `frames`: `f4mp_frame` begins inside windows, whether listed or not. Above 0, the plugin's frame work runs inside the
  stretch, and `inside` then counts whatever of ours it did there.
- `windows` above 0 is the evidence for a `pass`; with `outside`, at least one listed row inside too.

The dump's line for a probe:

```
EngineTrace: Actor_Reset3D on calls=12 main=10 other=2 threads=2 frames=4501-4620 filtered=0 ring=12
```

`main` is the game's main thread (the one F4SE loaded the plugin on); `other` is any other (the game's job threads,
Havok's), as the plugin's frame counters call them. `threads` is how many distinct threads called it (`+` past 8).
`frames` is the first and last drawn frame (`BSGraphics::State::frameCount`) it was called in. While recording, a line
every 10 s gives each selected probe's calls: `EngineTrace: on at frame N, filter all, calls: Actor_Reset3D=3 ...`.

The CSV's columns: `seq,frame,probe,thread,main,tag,extra`. `tag` is the probe's subject (an actor's or a quest's form
ID, or a pointer's low bits). `extra` is a second number: a quest stage, a bool argument, a wrap's or `f4mp_frame`'s
0 for begin and 1 for end. To confirm the frame grouping `order` uses, look in the CSV: an `f4mp_frame` pair's rows
should carry the same frame number.

The ini key `sEngineTrace = <probe,...|all>` (in `Data/F4SE/Plugins/F4Multiplayer.ini`, not in the shipped file, and
only with `bDevChannel=1`) does `enginetrace on` at the first frame, so a rig run counts from the main menu on.

## In a rig plan

`runplan.sh` records a light set of probes in every plan by itself, and a plan names more with `trace` and `expect trace`
([the format](../tools/rig/plans/README.md#the-engine-trace)). What follows is for a plan that drives the trace itself.

A plan turns the trace on, clears it right before its scene, runs the scene, stops recording, dumps, and checks the
dump's lines and the order replies (`tools/rig/plans/README.md` has the format):

```
step reset-order
dc host enginetrace on Actor_Reset3D,Actor_Reset3DRun,AIProcess_Update3dModel,Actor_Drop3D,f4mp_frame,f4mp_disable,f4mp_reset3d_queued
dc host enginetrace ring default
dc host enginetrace only players
dc host enginetrace clear
run repro/standin-unseen-net.sh 'host vm'
dc host enginetrace off
dc host enginetrace dump
expect host has 'EngineTrace: Actor_Reset3DRun on calls=[1-9]' -- the reset ran
expect host none 'EngineTrace: [A-Za-z0-9_]+ refused:' -- every probe went in
dc host enginetrace order Actor_Reset3D AIProcess_Update3dModel same
expect reply 'groups=[1-9][0-9]* .*dropped=0 lost=0 verdict=pass' -- each actor's reset came before its model update, frame by frame
dc host enginetrace window f4mp_frame f4mp_frame Actor_Drop3D outside
expect reply 'windows=[1-9][0-9]* inside=[1-9][0-9]* outside=0 .*dropped=0 lost=0 verdict=pass' -- every stand-in 3D dropped inside our frame
```

The scene should fit in the ring: at the default probes' rate (a few rows a frame) that is over a minute. `status`
during the scene shows `dropped=` climbing if not. `expect host count 'EngineTrace: Pump_C3A010 on calls=0 ' == 1`
checks that no nested pump ran, and so on: every dump line is one regex away.

## Extracting it as its own mod

The trace is built to leave the plugin as a separate F4SE plugin with little work:

- `src/trace/` is its own xmake target, the static library `F4MPTrace`. It includes nothing of the plugin's (no
  `src/game`, `src/net`, the session): only CommonLibF4/REX, Windows and the standard library.
- What it needs from whoever loads it is `Trace::Host` (`src/trace/Host.h`): memory near the game's code for its stubs,
  log lines, a flush, and a file for the rows. The plugin's host is `src/game/EngineTrace.cpp`, which also reads
  `sEngineTrace`, registers the `enginetrace` dev command (a pass-through to `Trace::Command`) and hands the players
  filter its form IDs (`Trace::SetPlayers`). A plugin of its own would supply the same from its own log and ini.
- The plugin's own marks enter only through `Trace::Mark(MarkId, tag, extra)` (`src/trace/Mark.h`). As a separate
  plugin the trace would receive them as an F4SE message: `F4SE::MessagingInterface::Dispatch` to the receiver
  `F4MPTrace`, message type `MARK_MESSAGE` (0x4B4D5254, "TRMK"), the data a 16-byte `MarkMessage`
  `{ version = 1, mark (a MarkId), tag, extra }`. F4SE calls the receiver's listener at once on the sender's thread, so
  the thread and frame recorded are still the sender's; `Trace::OnMessage` already reads such a message. The sender's
  side changes from the call to `Dispatch`, nothing else. `MarkId` numbers are fixed (frame 1, disable 2, queued reset
  3, drop hold 4, drop release 5, workshop request 6, serve 7, adopt 8, copy 9, copy gone 10, loot sent 11, loot applied
  12, map applied 13); a new mark takes the next one.
- Left to do then: a DLL target linking `F4MPTrace` with its own `F4SE_PLUGIN_LOAD` (a host, `Trace::Init`, a
  messaging listener calling `Trace::OnMessage`, an ini), and the plugin's mark sites sending messages.
