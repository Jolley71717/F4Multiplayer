# The engine trace

A rig run can prove what the game runs, not only what the decompile says it would: which engine functions were
called, how often, on which threads, and in what order against each other and against the plugin's own work. The
trace counts calls to a fixed list of engine functions (probes) while the game runs, keeps an ordered record of the
ones that matter for ordering, and writes both out on demand, in lines a rig plan's checks read.

It is a developer's tool. Nothing is patched until the dev channel's `enginetrace on` (or the rig's `sEngineTrace` ini
key) asks for probes by name, and a player's game never does either.

## Probes

The probes are compiled in (`src/trace/Probes.h`), never typed in: `enginetrace on` takes names from that table only.
Each was read in the game's own code (1.11.240, decompiled) before it went in: its prologue, that no jump lands inside
the bytes it moves, and what its arguments are. The table's comment gives each one's evidence by +RVA. Kinds:

- **entry**: the function's first whole instructions (5 to 16 bytes) move to a stub of ours and a 5-byte jump takes
  their place. Every caller is seen, direct or through a vtable.
- **call**: one `call rel32` points at a stub instead. That caller only (used where the function itself is too small to
  patch: `Actor_GetLevel` is 16 bytes, so its two calls from the leveled-list code are probed).
- **slot**: one vtable slot points at a stub. Calls through that class's vtable only (`Actor_Update`: Actor's vtable,
  slot 0xCF; the player's own vtable has its own update and is not counted).
- **mark**: nothing patched. A point in the plugin's own code, sent through `Trace::Mark` (below).

`enginetrace list` shows them all, with their state. Today's table: `Actor_Reset3D` +C742F0, `Actor_Reset3DRun`
+CA2550, `AIProcess_Update3dModel` +D02600, `ReleaseList_4C18D0` +4C18D0, `TaskQueue_Drain` +C45150,
`JobList_MainStep` +BD7240, `JobList_Wait` +16884A0, `Actor_Update` (slot 0xCF), `Actor_MoveStep` +C66910,
`Actor_ApplyMovementDelta` +CAB070, `Actor_SetPosition` +C60B50, `Actor_Swim` +CA5F90, `Actor_Subgraph_CB3560`,
`Actor_WeaponSubgraph_CB37A0`, `TESQuest_SetStage` +66B550, `TESQuest_SetCompleted` +66ACE0, `QuestEvent_668260`,
`Budget_AddObject` +3903E0, `Budget_RemoveObject` +3905A0, `Actor_GetLevel_31939B`, `Actor_GetLevel_317960`, the
engine's window-message pumps `Pump_C336B0`, `Pump_C33950`, `Pump_C3A010`, `Pump_C3B030`, `Pump_C42470`, and the
plugin's marks `f4mp_frame`, `f4mp_disable`, `f4mp_reset3d_queued` (and `f4mp_drop3d_hold`, `f4mp_drop3d_release`,
reserved for when the plugin holds 3D drops).

### How a probe runs

A stub never wraps the engine's function. It saves every volatile register and the flags, calls the recorder with
the probe's number and the first three argument registers, puts everything back, runs the moved instructions (an entry
probe) and jumps on. The function then runs with exactly the arguments, stack and return address its caller gave it,
and returns its own value straight to that caller. So one stub serves every signature, float and stack arguments
included (the unit tests run stubs against functions written as bytes to prove it). A moved instruction that reads
memory relative to the instruction pointer (`Pump_C42470`'s) has its displacement set again for the stub's place.

Off, a stub reads one byte (`recording`) and goes straight on. The recorder takes no lock and allocates nothing: its
counters are relaxed atomics and the ring is a fixed array filled seqlock-style.

### Safety

- Before every patch the place is checked against 1.11.240: the moved bytes, the call's target, the slot's function
  (or one of the plugin's own hooks already in the slot, such as Puppets'). The Address Library's offset for the ID is
  checked against the table's +RVA too. Anything else is refused with a line in the log
  (`EngineTrace: <probe> refused: <why>`), never patched.
- Patching happens with every other thread of the game suspended, and is refused and tried again (up to 50 times) when
  a thread is stopped inside the instructions being moved. Between suspend and resume only system calls run.
- The stubs live in 64 KB of the trace's own, allocated near the game's code. The plugin's shared trampoline (2048
  bytes, mostly used) is not touched.
- A form ID is read from an argument under `__try`: a stub's frame has no unwind data, so nothing may throw through it.
- Patches stay in once made; `enginetrace off` stops recording.
- Not done: unwind data for the stubs. A debugger's or a crash logger's stack walk taken while a thread is inside a
  stub shows that frame wrongly. The window is a few instructions.

## The command

| | |
|---|---|
| `enginetrace` / `status` | `enginetrace=on selected= in= refused= of= filter= ring=rows/capacity dropped= frame=` |
| `enginetrace on [probe,...\|all]` | puts in the probes not in yet (all with no list), selects them, records |
| `enginetrace off` | stops recording; the counts and rows stay |
| `enginetrace dump` | one log line per probe, and the ring's rows to `F4Multiplayer_enginetrace.csv` beside the log |
| `enginetrace clear` | every count and row gone |
| `enginetrace list` | each probe: kind, +RVA, `on`/`idle`/`off`/`refused`, `ordered` |
| `enginetrace only <formid>\|players\|all` | actor probes' calls for one actor, for the players (ours and the stand-ins'), or everyone's. Probes whose tag is no actor (quests, job lists) are never filtered |
| `enginetrace ring <probe,...\|all\|default\|none>` | which probes' calls become ring rows (`default`: the table's `ordered` ones; busy probes such as `JobList_Wait` and `Actor_Update` are counted only until named here) |
| `enginetrace order <a> <b> [same]` | over the ring: in each frame (with `same`, each frame and actor) where both ran, whether a's first call came before b's: `order a<b groups= held= broke= onlyA= onlyB= firstBroke=` |
| `enginetrace between <a> <b> <probe,...>` | over the ring: rows of the listed probes after a's first row and before b's last one in the same frame: `between a..b frames= inside= firstInside= firstProbe=` |

The dump's line for a probe:

```
EngineTrace: Actor_Reset3D on calls=12 main=10 other=2 threads=2 frames=4501-4620 filtered=0 ring=12
```

`main` is the game's main thread (the one F4SE loaded the plugin on); `other` is any other (the game's job threads,
Havok's), as the plugin's frame counters call them. `threads` is how many distinct threads called it (`+` past 8).
`frames` is the first and last drawn frame (`BSGraphics::State::frameCount`) it was called in. While recording, a line
every 10 s gives each selected probe's calls: `EngineTrace: on at frame N, filter all, calls: Actor_Reset3D=3 ...`.

The CSV's columns: `seq,frame,probe,thread,main,tag,extra`. `tag` is the probe's subject (an actor's or a quest's form
ID, or a pointer's low bits), `extra` a second number (a quest stage, a bool argument, `f4mp_frame`'s 0 for begin and 1
for end).

The ini key `sEngineTrace = <probe,...|all>` (in `Data/F4SE/Plugins/F4Multiplayer.ini`, not in the shipped file) does
`enginetrace on` at plugin load, so a rig run counts from the first frame.

## In a rig plan

A plan turns the trace on, runs its scene, dumps, and checks the dump's lines and the order replies
(`tools/rig/plans/README.md` has the format):

```
step reset-order
dc host enginetrace on Actor_Reset3D,Actor_Reset3DRun,AIProcess_Update3dModel,ReleaseList_4C18D0,JobList_Wait,f4mp_frame,f4mp_disable,f4mp_reset3d_queued
dc host enginetrace ring default
dc host enginetrace ring JobList_Wait
dc host enginetrace only players
run repro/standin-unseen-net.sh 'host vm'
dc host enginetrace dump
expect host has 'EngineTrace: Actor_Reset3DRun on calls=[1-9]' -- the reset ran
expect host none 'EngineTrace: .* refused' -- every probe went in
dc host enginetrace order Actor_Reset3D AIProcess_Update3dModel same
expect reply 'broke=0' -- each actor's reset came before its model update, frame by frame
dc host enginetrace between ReleaseList_4C18D0 JobList_Wait f4mp_disable,f4mp_reset3d_queued
expect reply 'inside=0' -- none of our teardowns landed inside the engine's job-list step
dc host enginetrace off
```

`expect host count 'EngineTrace: Pump_C3A010 on calls=0 ' == 1` checks that no nested pump ran, and so on: every
dump line is one regex away.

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
  3, drop hold 4, drop release 5); a new mark takes the next one.
- Left to do then: a DLL target linking `F4MPTrace` with its own `F4SE_PLUGIN_LOAD` (a host, `Trace::Init`, a
  messaging listener calling `Trace::OnMessage`, an ini), and the plugin's three mark sites sending messages.
