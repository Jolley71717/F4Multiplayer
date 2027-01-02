# Hooks and other mods

Every place the plugin changes the game's code or a vtable, and what happens when another mod has a hook on the same
place. Addresses are Fallout4.exe 1.11.240's, as `+RVA (ID n)` with the Address Library id. The decisions live in
`src/game/HookChain.h` (unit tested in `tests/HookChainTests.cpp`) and the memory reads in `src/game/HookChainGame.cpp`.

## The rule for a new hook

1. Read what the game does at the place first (tools/engine-audit/README.md), and cite `+RVA` and the id.
2. Get the place of a call from `HookChain::Site(function id, offset, expected)`, never as function + offset written
   out. On 1.11.240 that is all it is. On an experimental version the call may have moved, and Site finds it ("Other game
   versions" below). A test fails on a site that does not ask.
   Ask `HookChain::AtCall(site, expected)` for a call, or `HookChain::AtSlot(value, expected)` for a vtable slot or a
   function pointer, what holds the place now. A function that ends by jumping to another (`E9`, a tail call) is asked
   about with `HookChain::AtJump(site, expected)` and patched with `write_jmp<5>`, never `write_call`: a call would come
   back to bytes the jump skips. Decompiled text and call indexes show such a jump as a call: read the byte. Go in only
   if `Chains()` says so, and pass the result to `HookChain::Note` so a place another plugin hooked first is named in the
   log.
3. Call what was there, never the game's function by name. For a call that is what `write_call<5>` returns, and for a
   slot it is the value read before the write.
4. Calls that share one hook function share one trampoline stub and so one original. They go in only where they reach
   the same function. Use `HookChain::Common` when the calls only make sense together (all or none) and
   `HookChain::Pick` with `HookChain::Joins` when each call is whole on its own.
5. A hook that has to replace the game's code rather than wrap a call (an entry detour, a patch inside a loop) checks
   the bytes it replaces and logs one WARN line and steps aside when they are not the game's.
6. A new Address Library ID, in a hook or not, needs a row in `src/EngineIds.inl` ("Other game versions"). A test names
   the ones that have none.

What `HookChain` lets a hook wrap, and what it leaves alone.

| What holds the place | Hooked? | Why |
| --- | --- | --- |
| The game's own function, as 1.11.240 has it | yes | The plain case. Nothing changes from before. |
| Another module's function, called directly or through one `jmp [rip+0]` stub (CommonLibF4's and F4SE's trampolines write these) | yes | Another plugin's hook. Ours goes in front and calls it, so both run. One INFO line names the module. |
| Code in no module, at a call | no | Generated code (xbyak and the like) may read the caller's registers or stack, so it can't be called from a frame of ours. |
| Code in no module, in a vtable slot | yes | Every caller of a slot calls it as a whole function. |
| Another function of the game's | no | Not the code the hook was written against. |
| Our own hook | no | A second install would call itself. |
| No call at all, or memory that can't be read | no | Someone rewrote the place. |

## Other game versions

The mod is built for and tested in 1.11.240. `src/GameVersions.h` lists the other versions it may load in, which are
experimental. **None of them has been run in a game yet.** Every version that is not on the list is refused with a box.
One DLL serves them all, because the Address Library names a function by the same number from patch to patch.

A number that is in a version's file does not prove that it is the same function, and CommonLibF4's lookup does not
even notice one that is missing. It answers with the next number's address. So on an experimental version
`src/EngineCheck.h` looks at the game itself after F4SE loads the plugin and before any hook goes in.

- **A function** is compared by a fingerprint of its code (`src/CodePrint.h`), which leaves out the addresses in it but
  not a structure's offsets. Another fingerprint at the same length is what a moved field looks like. The log lists them,
  and when more than 5 in 100 differ that way the mod stays off, as it writes to those structures. One changed function in
  the core is enough too, unless it starts with another plugin's hook or its new code was read and is in
  `EngineIds::KNOWN_CODE`.
- **A global** has no code to compare, so the game's own code is asked. Up to three functions that refer to it are kept
  with the place of the reference, and where they lead must be where the number leads.
- **A vtable or a type** is known by the class name the game keeps with it. A vtable of another length counts as wrong
  unless it is in `EngineIds::LONGER_VTABLES`, where someone has looked at which entry was added.
- **A call** a hook goes on is looked for at 1.11.240's offset, and then as the function's only call to that target
  (`HookChain::Site`). With none or several the hook steps aside as it does for another plugin's patch.

`src/EngineIds.h` says which IDs belong to a part of the mod that can be left out on its own (`PARTS`). An ID in any
other file is the core's. What does not match turns its part off, and in the core it keeps the whole mod off with a box.
A part is one whose whole use of the game stands behind one `Install`, called through `EngineCheck::Install`.

`src/EngineIds.inl` is written by the unit tests, from the source, the built DLL (for the IDs CommonLibF4 brings) and a
1.11.240 game. It holds lengths, fingerprints and places, none of the game's code. After adding or removing an ID, build,
then run this in PowerShell and build again. The Address Library files and the game never go in the repository.

```
$env:F4MP_ADDRESS_FILES = '<folder with version-1-11-240-0.bin and the other versions'' files>'
$env:F4MP_GAME_FOLDER = '<the folder of a 1.11.240 Fallout4.exe>'
$env:F4MP_WRITE_ENGINE_IDS = 'src\EngineIds.inl'
build\windows\x64\releasedbg\F4MPTests.exe "engine ids: the tested game passes"
```

With `F4MP_OLD_GAMES` set to a folder that has `<version>\game\Fallout4.exe`, the same check runs on an older game's program
file, which says what a launch there would (every 1.11 version in `GameVersions::EXPERIMENTAL` passes; the exe of 1.10.984 is encrypted on disk and can't be read).
Run it before a version is tried in a game.

Without the last variable the same tests (`F4MPTests.exe "engine ids"`) check every version's file and say which IDs it
lacks and which functions have another length there. Without the files they are skipped, so run them with the files after
adding an ID: one that 1.10.980 and 1.10.984 have under another number needs a row in `EngineIds::FAMILY_IDS`.

**Next-gen, 1.10.980 and 1.10.984, is only looked at.** The mod loads there, compares the code, writes the result to its
log and stays off with a box. The functions are there under the same numbers and `EngineIds::FAMILY_IDS` has the other
numbers of the globals and types, so names are not what is missing. Structures are. The frame timer, the message box and the
script machine are known to be laid out otherwise there, and the plugin and CommonLibF4 read and
write them as 1.11.240 has them. The log of one launch says which of the mod's functions differ
(`Engine check: changed at the same length` and `another length`), which is where that work starts. Only when every
structure behind them is mapped may the version move to `EXPERIMENTAL`.

To try another version, look at its file that way first, then add it to `GameVersions::EXPERIMENTAL`. Then read the log
of a real run. The lines to look at begin with `Engine check:` and `Hook sites:`, and `Startup: hook sites on this
experimental game version:` has the counts. An ID with another number in another family of versions gets a row in
`EngineIds::FAMILY_IDS`. 1.10.163 has other numbers for everything, so it would need that column filled for every row.

Players of one session need the same version of the game (`common/GameCheck.h`), so nobody mixes them by accident.

## What another mod's hook on the same place meant before, and means now

Before this audit no hook of ours overwrote another plugin's patch. Each one checked the call or the slot first and,
finding anything but the game's function, logged a WARN and stayed out. So the other mod's hook kept working and ours
was off. Now a call or slot that holds another plugin's hook is wrapped and both run. When another plugin hooks the same
call after us, CommonLibF4's and F4SE's `write_call` hand it our hook as the original, so ours still runs behind
theirs. Vtable slot hooks read the slot when they go in and call what they read, so they chain in either order.

One thing changes for the other plugin when ours wraps it. Its hook is called from our hook, not straight from the
game's call, so a hook that tells its call sites apart by its own return address would see ours. None of the plugins
named below is known to do that. A player whose game crashes or misbehaves with such a mod sets `bChainHooks = false`
in F4Multiplayer.ini, with no new build. Then a call another plugin hooked first is left to it, with a WARN, as before
this audit, and that feature of ours stays out. Slot hooks chain either way, as they always did.

## Call hooks (`write_call<5>`)

All of these already checked the call and stepped aside. Now each chains to whatever the call held.

| File | Hook on | Called from | Sites | Shared original |
| --- | --- | --- | --- | --- |
| AutoSave.cpp:422 | SaveGame +BF9330 (ID 2228036), IsSavingAllowed +BFB3A0 (ID 2228045), BSFixedString assign +167C470 (ID 2268674) | the save tasks +BFED40 (ID 2228083), quicksave now +BFAFD0 (ID 2228041), autosave now +BFB1F0 (ID 2228043), SaveGame | 9 | Common per original (6 saves, 2 exit names, 1 ask), all or none |
| BoneStrengths.cpp:76 | the face strength table's insert +6637B0 (ID 2207568), removal +667430 (ID 2207675), reader +654E20 (ID 2207416) | TESNPC's copy +650FE0, clear +64EF50 and strength setter +654DC0, and two readers' +651E20 +654BB0 | 8 | all or none, and each function's calls reach one function |
| CellEffects.cpp:157 | BSTempEffectDebris's constructor +76C390 (ID 2212059) | debris spawn +42D500, shell casing +476060 | 2 | Common |
| CellEffects.cpp:171 | QueueNodeAttach +C45970 (ID 2229188) | an effect's attach +771440 (ID 2212112) | 1 | |
| CellEffects.cpp:133 | an explosion's strike +E287D0 (ID 2236666), its reach +E2A960 (ID 2236677) | Explosion's update +E265D0 (ID 2236648), its first step +E2B7A0 (ID 2236681) | 2 | no, one hook each |
| CombatReactions.cpp:66 | hit reaction +CD6F70 (ID 2231180) | task queue unpack +C4D320 (ID 2229323), Actor::DoHitMe +CD2CA0 (ID 2231148) | 2 | no, one hook each |
| ConsoleQueue.cpp:155 | +1036880 (ID 2248538) | Main::OnIdle +C339D0 (ID 2228917) | 1 | |
| HavokGuard.cpp (InstallClipSync) | a clip's time matched to another's +14B9D00 (ID 2261200) | its one caller +14B9B30 (ID 2261199) at +14B9C78 | 1 | |
| PickPastHook.cpp (Install) | the crosshair's picker +994B80 (ID 2219554), whether an actor counts to it +997330 (ID 2219556), its result's store +994570 (ID 2219550) | the player's update +D70BE0 (ID 2233116), the picker itself (two calls and one) | 4 | all or none, the two questions Common |
| RiderStrikes.cpp:57 | a queued knock-down +D46AB0 (ID 2232584) | task queue unpack +C4D320 (ID 2229323) | 1 | |
| CreatureKills.cpp:36 | whether an actor may be killed +C5B410 (ID 2229623) | the kill move's question +CCFA20 (ID 2231076) | 1 | |
| CreatureKills.cpp:259 | InitializeHitData +E36AD0 (ID 2236845) | the kill move's question +CCFA20 (ID 2231076) | 1 | |
| Downed.cpp:992 | camera push +102BCC0 (ID 2248443) | ten camera states | 10 | Pick and Joins, each call whole |
| Downed.cpp (InstallSeatKept) | an actor's ride +4FE6E0 (ID 2200870) | the kill +CA00C0 (ID 2230339) | 1 | |
| Downed.cpp (InstallGameLine) | HUD message +A37270 (ID 2222440) | the change of life state +C83990 (ID 2230031) | 1 | not called in a down of ours |
| EffectTasks.cpp:79 | effect refresh +B74950 (ID 2226006) | task queue unpack +C4D320 (ID 2229323) | 1 | |
| Equipment.cpp:2990 | container menu item move +103D910 (ID 2248607) | transfer, take all, store all junk | 3 | Pick and Joins |
| Equipment.cpp:3075 | player furniture use +D5D6B0 (ID 2232956) | TESFurniture::Activate +44CA40 (ID 2198054) | 1 | |
| Equipment.cpp:3080 | HUD message +A37270 (ID 2222440) | player furniture enter +D69B80 (ID 2233039) | 1 | |
| EventTap.cpp:265 | BSTEventSource Notify +546930 (ID 2202308) | the two hit event sends +52CF80, +52D0B0 | 2 | Common |
| ExitAnimation.cpp (Install) | queue a send-out +C4CC60 (ID 2229314) | furniture that goes +55F7B0 (ID 2202575) | 1 | |
| ExitInventory.cpp:77 | remove all agents +3486A0 (ID 2194033) | list destructor +34D730 (ID 2194154) | 1 | |
| Face.cpp:161 | UsesPreprocessedHead +6DF3A0 (ID 2209308) | six head builds | 6 | Common |
| FriendBlasts.cpp:415 | ProcessTargets +E27B70 (ID 2236664) | explosion update +E287D0 (ID 2236666) | 1 | |
| FriendBlasts.cpp:422 | hazard spell on actors +E35BD0 (ID 2236825) | hazard update and apply | 2 | Common |
| FriendBlasts.cpp:425 | hazard spell on the player +E35F40 (ID 2236830) | hazard update and apply | 2 | Common |
| FriendBot.cpp:322 (dev) | GetUnderAIControl +D6A3D0 (ID 2233042) | save check +BFB3A0, Pip-Boy key +1077010 | 2 | Pick and Joins |
| InertShots.cpp:785 | Projectile::IsValidImpact +E4DE70 (ID 2237061) | seven impact paths | 7 | Common |
| ItemRollHook.cpp:293 | ten roll functions (random float +165B6A0, inventory start +504D80, leveled entries +5045B0, outfit +989D90, death items +CBF220, leveled list +317630, levels +562AA0, +30A7E0, +C633E0) | 43 calls | 43 | Common per group |
| KillBlasts.cpp:85 | AI process test +CD5A30 (ID 2231157) | console kill +5C03D0, Actor.Kill +1108D30 | 2 | Pick and Joins |
| KillMoveSync.cpp:287 | Actor::RewardExperience +CA71B0 (ID 2230428) | the kill +CA00C0 (ID 2230339) | 1 | |
| PatrolSleep.cpp:51 | seconds since an NPC's last update +CEFF90 (ID 2231540) | the patrol package's update +7376E0 (ID 2211148) | 1 | |
| Puppets.cpp:3903 | an actor's place +513DB0 (ID 2201138) | the actors' places after the physics +E1BE80 (ID 2236494) | 1 | |
| Puppets.cpp:3647 | movement step +C66910 (ID 2229759) | the actor's movement and animation step +C66160 (ID 2229753) | 1 | |
| RollHook.cpp:687 | IsResolved +5639E0 (ID 2202656) | leveled actor resolve +309B10 (ID 2192884) | 1 | |
| Storage.cpp:517 | Workshop::AddOtherContainers +38A140 (ID 2195029) | workshop mode +392130, crafting +B28540 | 2 | Pick and Joins |
| StorageGuard.cpp (InstallNextToTake) | the next thing to take +506030 (ID 2200986) | a companion told to loot +C750B0 (ID 2229922), at +C7524A, +C7526D, +C75299, +C7569A, +C756C6 and +C756F2 | 6 | Pick and Joins |
| StorageGuard.cpp (InstallWeighWeapon) | a found weapon is weighed +F09540 (ID 2241002) | a fighting NPC's look for weapons +F09250 (ID 2241000), at +F09370 | 1 | |
| StorageGuard.cpp (InstallQuickTake) | the quick list's take +A0A5C0 (ID 2221653) | its button +A09F60 (ID 2221649), at +A09FC3 | 1 | |
| SyncAnimProbe.cpp:216 (dev) | paired start +811860 (ID 2214431) | idle start +CE97A0, restart +CE9A70 | 2 | Common |
| TextureWait.cpp:368 | PositionPlayerJob::Run | Main::OnIdle +C339D0 (ID 2228917) | 1 | |
| VatsTargets.cpp:228 | VATS IsValidTarget +B16220 (ID 2224729) | four target scans | 4 | Common |
| WorkshopFigures.cpp | the workshop bar's 13 figures | bar fill +B33110 (ID 2225013) | 13 | one hook each |
| WorkshopPicks.cpp | workshop picks (scrap, store, select, interaction checks) | nine checks | 11 | all or none, and sites sharing an original reach one function |
| WorkshopPicks.cpp | the picks' own calls (runs +3ABF60 +3AB130, cast sort +12A44E0, body ref +6AD2F0, filters +3BF6F0) | two picks | 8 | Pick and Joins per shared original |
| WorkshopSettlers.cpp | Local Leader rank +C923C0, caravan filter +B3ABF0, transfer event | caravan menu +B39C70 | 3 | all or none |
| WorkshopSettlers.cpp | send give command +52C310 (ID 2201591) | command mode +D733A0 (ID 2233152) | 1 | |
| WorkshopPutAway.cpp (InstallCountAway) | count a workbench's linked references +3A71D0 (ID 2195260) | the workshop's recount +386240 (ID 2194984) | 1 | without it none of a friend's own runtime settlers is put away: they stand beside the host's |
| WorkshopPowered.cpp (InstallProduce) | IsPowered +382530 (ID 2194916) | can produce +3868C0 (ID 2194986) | 1 | |
| WorkshopPowered.cpp (InstallLights) | IsPowered +382530 (ID 2194916) | light generation +454880 (ID 2198256) | 1 | |
| WorkshopBenchUse.cpp | send activate +52B880 (ID 2201555) | activate ref +5144B0 (ID 2201147) | 1 | |
| WorkshopBenchUse.cpp | IsActivationBlocked +514430 (ID 2201146) | find nearby workshop +37D5C0 (ID 2194879) | 1 | |
| WorkshopBenchUse.cpp (InstallBenchDoor) | Workshop::StartWorkshop +3960A0 (ID 2195134) | start nearby workshop +37D640 (ID 2194880), +37E390 (ID 2194903; a tail jump, hooked as one) | 2 | Pick and Joins |
| WorkshopBenchUse.cpp | GetWorkshop +385A80 (ID 2194973) | workbench gather +B28540 (ID 2224943) | 2 | the second for a power armor frame's station |

## Slot and pointer hooks (`WriteSafeData`)

These read the slot and call what they read. The ones marked "checked" used to step aside when the slot held anything
but the game's function and now chain to another plugin's hook there too. The rest always chained, and now also log one
INFO line when the slot already held another plugin's hook.

| File | Slot | Before |
| --- | --- | --- |
| RollHook.cpp:686 | TESNPC CopyFromTemplateForms +6580A0 (ID 2207448) | checked |
| Storage.cpp:1284 | the scripts' AddItem and RemoveItem functor Run (IDs 2253314, 2253317) | checked |
| CreationsReply.cpp:67 | the Creations server check's callback +B04960 (ID 11752899) | checked |
| WorkshopSettlers.cpp | a reference's GetActorValue +507ED0 (ID 2201003) | checked |
| WorkshopSettlers.cpp | Actor's HasKeyword thunk (vtable ID 48089 slot 1) | checked. The thunk's own bytes are still checked too. |
| WorkshopBenchUse.cpp | the console's ScrapAll execute +5FA9A0 (ID 2205648) | checked |
| Dialogue.cpp (Install) | the player's SetCurrentScene +C5C390 (ID 4484329), PlayerCharacter slot 0x5D | checked |
| Compass.cpp:371, 392 | PowerArmorHUDMenu and HUDMenu AdvanceMovie | chained |
| Equipment.cpp:3054, 3058 | ContainerMenu ProcessMessage and AdvanceMovie | chained |
| Trades.cpp | the container menu's list filter +1041000 (ID 2248640), slot 0 of nsContainerMenu::ValidFunc | chained |
| FriendMap.cpp:784 | PipboyMenu AdvanceMovie | chained |
| Puppets.cpp:1977 to 2216 | post-channel functor, MagicTarget AddTarget (an NPC's and our player's), Actor update 0xCF, animation 0x9F, combat 0xFF, ApplyMovementDelta 0xAD, base form Activate 0x40 and its text 0x60 | chained |
| SaveGuard.cpp:157 | an actor's AllowPromoteToPersistent 0x59 | chained |
| UiMainMenuEntry.cpp:328, 332 | MainMenu and PauseMenu AdvanceMovie and destructor | chained |
| WeaponFire.cpp:486, 870 | the player's and NPCs' animation event sink ProcessEvent | chained |
| Downed.cpp (InstallLook) | the bleed-out camera state's Update +101FB70 (ID 2248253), slot 0x0B | chained |
| PassengerSeat.cpp | the use button, ActivateHandler's OnButtonEvent +DDF390 (ID 2234876), slot 8 | chained, to whatever the slot holds |
| Downed.cpp (InstallInput) | the player's input +DDBE50 (ID 2234814), PlayerControls slot 0 | chained, to ActivateWatch's hook too (dev channel) |
| Downed.cpp (InstallNotices) | whether the HUD's notices are shown +9BC7D0 (ID 2220249), HUDMessages slot 7 | chained |
| Downed.cpp | the IsEssential condition +5A3090 (ID 2203930), its entry in the script function table | chained |
| CreatureKills.cpp | the ShouldAttackKill condition +5AA0B0 (ID 2204092), its entry in the script function table; KillActorHandler's call +DFDA90 (ID 2235293) and KillMoveEndHandler's +DFEB20 (ID 2235327), slot 1 of each | chained |
| Achievements.cpp | Game.AddAchievement's native, through a copy of its vtable (MarshallAndDispatch, slot 0x16) | chained to the slot as read. Now it calls the shared vtable's slot as it is at each call, so a plugin that hooks that slot later still runs for this native too. |
| GraphProbe.cpp, VirtualPad.cpp (dev) | probe slots, XInput imports, keyboard and mouse Poll | chained, left as they are |

## Left as they are, and why

| File | Place | Why it can't chain |
| --- | --- | --- |
| InertShots.cpp:822 | Projectile::Launch entry +E421E0 (ID 2236958), `write_jmp<5>` with a relocated continuation | An entry detour replaces the function's first bytes. When another plugin's detour is there first the bytes don't match and ours logs a WARN and stays out. A plugin that hooks the entry after ours finds a plain jmp, which detour libraries carry over, so both run. |
| HavokGuard.cpp:452 | a patch inside the constraint setup's angle loop in +156F5C0 (ID 2263389) | It replaces instructions, not a call, so there is nothing of another plugin's to call. A copy of the loop that isn't the game's is left alone with a WARN. |
| FormTypeGuard.cpp:29 | one byte in the game's record signature to form type lookup +312530 (ID 2193107), its `jne` at +8 made a `jmp` | It replaces an instruction, not a call. A function that doesn't start as the game's is left alone with a WARN. |
| EventTap.cpp StarveSink (dev) | a hit event sink that returns kStop | Only the dev channel's SetStarve puts it in, to test what a plugin that stops events does to ours. Never on in play. |
| src/trace (dev) | the engine trace's probes | A developer tool, off in play. Its probes check the bytes they replace. |

## Other mods that may hook the same places

As far as can be told from the targets.

- F4SE. Its own hooks are the main loop, the task interface, Scaleform, Papyrus registration, input and the ObScript
  console command table. None of them is on a place above. The rig's logs show every hook going in with F4SE loaded.
- Buffout 4. Its fixes and patches are mostly on other places. Its exit fix is on the shutdown path, not on the
  inventory list destructor ExitInventory hooks. Its magic effect fix is near Puppets' AddTarget slot but not on it,
  and the slot chains anyway. A clash is unlikely, and either way now both run or ours stays out with a WARN.
- Berry Mentats probes. Its slot probe on Actor update 0xCF and Puppets' hook chain in either order. Its entry probes
  on functions whose calls we hook (ApplyMovementDelta, Update3dModel, the budget and task queue functions) don't touch
  the same bytes. Its call probes on Actor GetLevel's calls write generated code, which ItemRollHook won't call, so where
  both are on, ItemRollHook stays out with a WARN, as before.
- Addictol and other Address Library based mods. Their patch lists aren't known here. A mod that hooks one of these
  calls with CommonLibF4 or F4SE is now wrapped and both run. One that writes generated code at a call is left alone,
  as before.
