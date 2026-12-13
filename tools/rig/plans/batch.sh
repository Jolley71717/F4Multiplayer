#!/bin/bash
# batch.sh <command>: the checks of the rig batch (plans/batch-a.plan) that need more than one plan line. The host is at
# Sanctuary, the VM joined. Real keys (E, Tab, F5) and real movement; console placement and console set-up only to reach a
# scene, said in the output.
#   menuscrap  the host builds a crate by its workbench (console placement of the build, wsreport); the VM walks to its copy
#              and opens it with a real E; the host scraps it. Exit 0: the VM's container menu closed within 3 s; 1: still
#              open (then closed with a real Tab); 2: the scene could not be made
#   rejoin     the VM leaves the session (net leave) and joins again over Steam. Exit 0: the same player number; 1: another;
#              2: no rejoin
#   free       after a forced or seated exit, the VM's controls are back: no SwitchFromPowerArmor layer in `controls`, a real
#              Space lifts the player (jump), a real Tab opens the Pip-Boy (and closes it). Exit 0: all three; 1: not
#   deadsave   the VM's player killed outright: god mode off (the dev channel's), the plugin's essential flag taken off by
#              console (setessential 7 0, said), then console player.kill; 1 s later the console's save (SaveGame, the
#              path a pause-menu save takes) and a real F5. Exit 0; the plan's expects read the save gate's lines. Run it
#              last: the death loads the VM's newest save
#   deadtravel the travel autosave of a dead player: the game's travel autosave turned on in memory (console setini
#              bSaveOnTravel, both sections), the VM's player made mortal and killed as in deadsave, and 1 s later a coc
#              (console placement, said) before the death's reload: the travel's own autosave goes straight to SaveGame, the
#              one save path the frame's take-back doesn't cover. Exit 0; the plan's expects read the gate's lines. Last, too
#   home       both players back to the start spot by the workbench (console setpos, said): the scene a step's own walks
#              set out from, whatever the step before left them at (a walk back that stuck by the bridge)
#   outpa      the VM's player out of power armor if in it (a real hold of E), so a step that stopped early leaves no suit on
# Batch B (plans/batch-b.plan). Values one call finds for a later one (a mine, a jump's numbers) are kept in
# batch.state in the run folder ($PLAN_OUT; $CHECKS outside a plan).
#   perks <who> on|off [perk...]   console set-up (said): that player's player.addperk of Sneak 1-3 (or the perks given), or
#              player.removeperk of every perk a stand-in may carry (StandInTraits::PERKS). Exit 0 once the other game's
#              stand-in of them shows it in net status within 20 s (traits=perks:<n> with n the perks given; off: no perks), 1 not
#   limb <who> cripple|heal        that player's left leg crippled (god off, console player.damageav LeftMobilityCondition,
#              said) or healed (console restoreav, god on again). Exit 0 once the other game's stand-in of them has its own
#              LeftMobilityCondition at 0 (cripple) or above 0 (heal) within 20 s (dev av); 1 not; 2 the player's own leg did
#              not change (set-up); 4 the actor value's form was not found (only the plan's log checks say then)
#   detect none|sneak              one detection trial: the VM's player with no Sneak perk, or with Sneak 1-4 (console
#              addperk/removeperk, said), crouched by a real Ctrl at the start spot (console setpos, said); the host's player
#              put in the raiders' faction (console addtofaction, said) so a raider placed by the host's console (placeatme
#              EncRaider02, then setpos 900 u north of the VM, said) has only the stand-in to find. How long until it fights the
#              stand-in in the host's game (dev combat, up to 45 s) is kept; the raider is disabled and deleted by console after
#   detectcmp  exit 0 when the raider found the Sneak 1-4 stand-in later than the plain one (or never), 1 when as soon or
#              sooner, 3 when it never found the plain one either (the trial shows nothing). One trial each: noisy
#   veil       the VM's player uses a Stealth Boy (console additem and equipitem, said) and crouches with a real Ctrl: exit 0
#              when the host's stand-in of them shows hidden:true within 10 s, and hidden no more within 10 s of a real Ctrl
#              that stands them up again; 1 not. The stand-in's Invisibility actor value is printed (dev av)
#   mine pick|walk                 at PoseidonEnergy01 (the plan's coc lines): pick keeps a world mine armed in both games,
#              with no other mine within 400 u, and walks the host to 600 u of it and the VM to a start spot 450 u from it.
#              walk: the VM walks from the start spot onto the mine (real movement), stands 6 s and walks back. Exit 0: the
#              mine is still armed in both games; 1: gone in both; 3: gone in the host's game only (its stand-in set it off);
#              4: gone in the VM's only; 2: no scene
#   jumps <mover> engine|ours <tag>  the watcher's `puppetdrive height` set to engine (the controller's height, before PR 911)
#              or ours; both players at the jump course by the start spot (console setpos, said); both games trace (`trace
#              start 240 probe`); the mover jumps 3 times standing and 3 times running (real Space and W); jitter.awk on the
#              watcher's stand-in with the mover's trace. Its Z line (the controller's step ends) and V line are printed and kept
#   rim engine|ours <tag>          the same at Vault 111's elevator platform (the plan's coc lines): the platform found by its
#              elevator (dev refs, activators named Elevator; RIM_AT="x y z" names it instead), the VM put on it (console
#              setpos, said), the host 500 u off
#              watching; the VM walks off its edge 900 u out and back to its middle (real movement), traced. Exit 2: no
#              platform found
#   heightcmp <engine tag> <ours tag>  exit 0 when the ours run's "the write dropped it" rows are at most a fifth of the
#              engine run's (and at most 1 when that had under 5); 3 when the engine run dropped it on under 4 rows (the
#              before shows nothing to fix); 1 otherwise
#   takeover [tries]               PR 908's reported case, roles turned so the host's input is the one injected: the VM's game
#              runs Corvega's raiders (the plan cocs the VM in first). Each try: a raider the VM's game runs, held still in both
#              games (console setrestrained, setpos 450 u in front of the host, said); the host throws a frag grenade at it
#              (a real Alt hold) and fires a burst at it (real clicks) around the moment it goes off (the fuse measured on the
#              first try, then fired from 300 ms before it to 200 ms after), so its hit takes the raider over from the VM's
#              game while the blast's health is on its way. 2.5 s later both games' health of the raider (dev combat). Exit 0:
#              in every try the two games agree (within 1, or both dead) and in at least one the old runner's word came (the
#              server's "sent to player N alone" and the host's "until our hit took it over"); 1: a try disagreed; 3: no try
#              brought the word (the timing never fell in the window); 2: no raider
#   loadsave <save>                the VM leaves the session (net leave); each game loads the save (console load, said; Enter on
#              a message box); the VM joins the host's lobby again; god mode on both. Exit 0 joined; 2 not
#   bosboard   Shadow of Steel's flight (rig-bos201-30: BoS201 at 30): both players to the police station roof (console
#              player.moveto 00149E7F, said), each game's own quest bird (alias 7) found, the host's real E on it and the
#              VM's 1.5 s later. Exit 0 when both are seated (sitState=3) within 40 s; 1 not; 2 no bird or not at stage 30
#   ridewatch <seconds>            in flight: every 3 s, in each game, how far the stand-in of the other player is from this
#              game's own quest bird (dev refinfo of both, drawn positions when they have 3D), until Shadow of Steel's stage
#              90 (docked) is done in the host's game or the time is up. Exit 0 when every read in both games had it within
#              400 u of the bird and the bird flew (moved over 3000 u); 1 a read farther (dropped, left behind); 3 the bird
#              never flew; 2 no bird or no stand-in
#   unboard    each player off its seat with a real E. Exit 0 when both are off (sitState=0)
#   nukajob <faction>              Nuka-World's Steal a Cache (rig-nukaraider: the raiders' path in both games): the host's
#              running cache jobs stopped (console stopquest, said), the RQ manager's next enemy forced (console cqf
#              DLC04_RQ_Manager SetDebugForcedEnemyFaction, said), the job started as Mags' story event would (dev
#              radiantstart, said) and taken (console setstage 10, said). Exit 0 when the VM's game runs it within 60 s; 1 not;
#              2 when the host's job did not start
#   nukastop   the host's job stopped (console stopquest, said): its shutdown stage runs there. Exit 0 when the VM's copy
#              stops by itself within 40 s; 1 not
#   nukawalk   both players walk in to the job's CenterMarker (real movement; put 5000 u out first by console, said, when
#              farther than 7000 u). Exit 0 when stage 11 is done in both games within 150 s; 1 not
# Batch C (plans/batch-c.plan). Every console placement and set-up is said in the output, as above.
#   etrace on <probe,...> [players|all] [<ring probe,...>|none]   both games' engine trace (dev enginetrace): recording off,
#              the ring cleared, only the ring probes kept in the ring (default: the probes; none: counts only), the actor
#              filter set (default all), and recording on for the probes. Exit 0; 1 when a game answered with an error
#   etrace off <tag>               both games' recording off, their status kept (etrace-<tag>-<who>.status: dropped= lost=)
#              and dumped (the per-probe EngineTrace lines into the log); each game's F4Multiplayer_enginetrace.csv copied to
#              etrace-<tag>-host.csv and -vm.csv in the run folder. Exit 0
#   etrace heldcheck <tag> [host|vm|both]   917's held 3D roots in that trace (tools/rig/held3d.awk): every
#              f4mp_drop3d_hold let go by an f4mp_drop3d_release of the same root (tag), and no Actor_Reset3D, Actor_Reset3DRun,
#              AIProcess_Update3dModel (or *Set3D*) row of a held root's reference (the hold's extra) inside a JobList_MainStep
#              span while it is held. Exit 0 PASS; 1 FAIL; 3 EMPTY (no hold or no job-list step); 4 UNPROVEN (the ring dropped
#              or lost rows); 2 no trace kept. The trace needs those probes in its ring and the filter all
#   etrace selftest                held3d.awk on fixtures (pass, a drop inside the drain, unpaired, empty): touches no game
#   wholelog <host|vm> has|none <regex>   that game's whole plugin log from its start (lines before the plan's run mark too:
#              load-time lines): exit 0 when a line matches (has) or none does (none), 1 not, 2 when the log could not be read
#   wholelog <host|vm> only <regex> <allowed>   exit 0 when every line matching regex also matches allowed, 1 not
#   gearshadow <host|vm>           every "GearClass: ... differs" line of that game's whole plugin log names one of the two FX
#              armors the class differs on by design (FXVault111ExitIdleLookUpInElevatorArmor, FX1stPersonGroggyWakeArmor),
#              their form IDs found by editor ID at run time: the game's dev forms 29, else their ARMO records in the host's
#              Fallout4.esm (read only; load index 00 in both games). Exit 0; 1 another form's line or the 200-line cap; 2 no
#              form or no log
#   lvlroll    leveled items rolled in the host's game: three raiders placed by the host's console (placeatme EncRaider02 3,
#              said; their gear comes from leveled lists), then disabled and deleted by console. The item-roll counters of
#              both games (itemPickLevels, itemUseAllLevels) are printed before and after. Exit 0 once placed; 2 none placed
#   weaponswap on|bare|off         the host's `weapontail on|bare|off` (off: 0.29.10's path, the tail not run); the VM's
#              player given a 10mm pistol and a laser pistol with ammo (console additem, said), the 10mm equipped and drawn (dev equipstack, draw on); then for the laser
#              and back to the 10mm: equipped with the weapon out (no holster), the host's stand-in's hands read (dev equipped),
#              and five real clicks fired facing away. Exit 0 when the stand-in held each new weapon within 10 s and its graph
#              took an attack with it (WeaponFire replayed= played part rose); 1 not; 2 no scene. weapontail on again after
#   jitter off|on                  the host's `puppetdrive move off|on`, then repro/standin-jitter.sh vm (the VM moves, the
#              host watches; real keys and walks) into <run folder>/jitter-<mode>; the report's stand-in lines and the host's
#              puppetdrive counters after are kept (jitter-<mode>-report.txt, -counts.txt). Exit 0: REPRO NO (every flat leg
#              drawn within the bars); 1: REPRO YES; 2: VOID
#   jittercheck mode|along|stalls  on the two jitter runs: mode, the off run's stand-in was moved by the engine on no frame
#              and the on run's on some (jitter.awk's drive line, mode 3); along, every on-run leg's engine-moved line has
#              the body's step on the ask a frame before along 0.8-1.2 and across within 0.2; stalls, when the on run's
#              fromLoop > 0 every flat leg's D stalls are at most the off run's plus 1 point. Exit 0, 1 not, 3 nothing to read
#   stairs off|on                  the host's `puppetdrive move off|on`; the VM walks up the stairs at STAIRS_AT ("x1 y1 x2
#              y2", from x1 y1 to x2 y2 and back: real movement), both games traced (`trace start 240 probe`). Exit 0 when the
#              host's stand-in meets jitter.awk's V bars and, with move on, placedAir rose by at most a twentieth of moved; 1
#              not; 3 skipped: the untraced walk up first rose under 40 u (no stairs there, a "skipped:" line); 2 no scene
#   swim off|on                    the host's `puppetdrive move off|on`; the VM walks into the river at SWIM_AT ("wx wy sx
#              sy": the water, then the bank), swims, walks back out and jumps (real W and Space). Exit 0 when the host's
#              stand-in's character controller state is 0 (on the ground) 4 s after (dev ccflags); 1 not; 3 the VM's player
#              never swam (skipped: no water there, a "skipped:" line); 2 no scene
#   heirmove   a friend's stash in the host's crate, the crate moved over a cell edge: the host's crate built 450 u south of
#              the edge y=90112 (setpos of both players and wsreport place, said); the VM walks to its copy and puts stimpaks
#              and RadAway in (console additem, dev storage put); the host moves its crate 300 u past the edge (dev wsmove:
#              the host's own move, no grab, said). Exit 0 when the VM's new copy holds the stash, the VM's pockets and the
#              host's crate are as before; 1 not; 2 no scene. The host scraps its crate after (what it held to the VM: taken
#              back out by console)
#   realgrab   933's rig plan with a real grab: the host's crate built 450 u south of the edge y=90112 (setpos of both players
#              and wsreport place, said); the VM puts a 10mm pistol, a laser rifle and 5 Stimpaks in its copy (console additem,
#              dev storage put, said); the host, in workshop mode (dev workshop enter, said), looks at the crate (turnto) and
#              has it highlighted (dev workshop select, said), picks it up with a real E, walks it 300 u past the edge (the pad)
#              and drops it with a real E; then the same back south of the edge; then scraps it (dev wsscrap: the game's own
#              scrap, said). Exit 0 when after each move the VM's new copy holds the stash, its pockets are as before, and after
#              the scrap the pockets hold the stash exactly once (pockets plus the VM's copy, per item, never change); 1 not;
#              2 no scene (no copy, or the grab didn't move the crate over the edge). What the scrap brought is taken back out
#   freshwire  a friend's scrap of a wire's end right as the host strings the wire: the host builds a generator and a
#              construction light at Sanctuary (setpos and wsreport place, said); with the host's `wsmode hold` the VM asks a
#              wire between their copies (dev wswire) and the light's scrap (dev wsscrap); `wsmode serve` makes both. Exit 0
#              when the host's wiresOffUncounted or wiresCountedAtRemoval rose and Sanctuary's triangle and draw budget is
#              back to what it was before the light; 1 the budget drifted; 3 the wire was made outside the 500 ms window or
#              not at all (nothing tested); 2 no scene. The host scraps what is left
#   scrapall   the VM's console ScrapAll in the session: the host builds a generator (setpos and wsreport place, said), the VM
#              has its copy, the VM's dev console runs ScrapAll. Exit 0 when the VM's scrapAllRefused rose and the host's
#              generator and the VM's copy both still stand; 1 not; 2 no scene. The host scraps its generator after
# Live session (plans/live-957.plan): the maintainer joins from their own PC as a third player.
#   livefollow the newest player who joined the host other than the VM (2): both games turn the engine's move on
#              (puppetdrive move on) and follow them (follow N: walking only, never the mod's travel). Exit 0; 2 nobody
#   livehold [s] holds the session up to s seconds (default 2700) or until $STAGE/live.stop exists, printing both bots'
#              follow status every 5 min; then follow off and puppetdrive move off on both. Exit 0
# An unknown command prints this header and touches no game (lib.sh, sourced below, turns the games' autosaves off)
case "$1" in liveload|livefollow|livehold|menuscrap|rejoin|free|deadsave|deadtravel|home|outpa|perks|limb|detect|detectcmp|veil|mine|jumps|rim|heightcmp|takeover|loadsave|bosboard|ridewatch|unboard|nukajob|nukastop|nukawalk|etrace|wholelog|lvlroll|weaponswap|jitter|jittercheck|stairs|swim|heirmove|realgrab|freshwire|scrapall|gearshadow) ;; *) awk 'NR > 1 && !/^#/ { exit } NR > 1' "${BASH_SOURCE[0]}"; exit 2 ;; esac
# etrace selftest: held3d.awk on fixtures, before lib.sh (it touches no game). Exit 0 when each fixture gets its verdict.
if [ "$1 $2" = "etrace selftest" ]; then
	HA="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/held3d.awk"; T=$(mktemp -d); bad=0
	H="seq,frame,probe,thread,main,tag,extra"
	# a hold and its release; a held stand-in's Reset3DRun after the drain, another actor's inside it; a restart; Face at once
	printf '%s\n' "$H" "1,10,JobList_MainStep,1,1,00000000,0" "2,10,Actor_Reset3DRun,1,1,0001A2B3,0" "3,10,JobList_MainStep,1,1,00000000,1" \
		"4,10,f4mp_drop3d_hold,1,1,8A2C1F40,4278194943" "5,10,f4mp_reset3d_queued,1,1,FF0012FF,1" "6,11,JobList_MainStep,1,1,00000000,0" \
		"7,11,Actor_Reset3DRun,1,1,0001A2B3,0" "8,11,JobList_MainStep,1,1,00000000,1" "9,11,f4mp_drop3d_hold,1,1,8A2C1F40,4278194943" \
		"10,11,Actor_Reset3DRun,1,1,FF0012FF,0" "11,13,f4mp_drop3d_release,1,1,8A2C1F40,0" "12,14,JobList_MainStep,1,1,00000000,0" \
		"13,14,Actor_Reset3D,1,1,FF0012FF,0" "14,14,JobList_MainStep,1,1,00000000,1" > "$T/pass.csv"
	# the held stand-in's (FF0012FF = 4278194943) reset inside the drain while held
	printf '%s\n' "$H" "1,10,f4mp_drop3d_hold,1,1,8A2C1F40,4278194943" "2,11,JobList_MainStep,1,1,00000000,0" "3,11,Actor_Reset3DRun,7,0,FF0012FF,0" \
		"4,11,JobList_MainStep,1,1,00000000,1" "5,12,f4mp_drop3d_release,1,1,8A2C1F40,0" > "$T/inside.csv"
	# a hold never let go, and a release of another root with no hold, both far from the trace's ends
	printf '%s\n' "$H" "1,10,JobList_MainStep,1,1,00000000,0" "2,10,JobList_MainStep,1,1,00000000,1" "3,20,f4mp_drop3d_hold,1,1,8A2C1F40,4278194943" \
		"4,30,f4mp_drop3d_release,1,1,11111111,0" "5,40,JobList_MainStep,1,1,00000000,0" "6,40,JobList_MainStep,1,1,00000000,1" > "$T/unpaired.csv"
	# drain spans but no hold at all
	printf '%s\n' "$H" "1,10,JobList_MainStep,1,1,00000000,0" "2,10,JobList_MainStep,1,1,00000000,1" > "$T/empty.csv"
	for c in pass:0 inside:1 unpaired:1 empty:3; do
		awk -f "$HA" "$T/${c%%:*}.csv" > "$T/out.txt"; rc=$?
		if [ "$rc" = "${c##*:}" ]; then echo "ok   ${c%%:*}: $(tail -1 "$T/out.txt")"; else echo "BAD  ${c%%:*}: exit $rc, want ${c##*:}"; sed 's/^/     /' "$T/out.txt"; bad=1; fi
	done
	grep -q 'heldDropsInDrain=0 .*faceAtOnce=1 queued=0' < <(awk -f "$HA" "$T/pass.csv" | tail -1) || { echo "BAD  pass: the counts"; bad=1; }
	grep -q 'restarts=1 ' < <(awk -f "$HA" "$T/pass.csv" | tail -1) || { echo "BAD  pass: the restart not counted"; bad=1; }
	rm -rf "$T"; echo "etrace selftest: $([ $bad = 0 ] && echo ok || echo BAD)"; exit $bad
fi
cd "$(dirname "${BASH_SOURCE[0]}")/../repro" || exit 2
REPRO_NAME=batch-$1
. ./lib.sh
BENCH=000250FE; CRATE=002381BA
# host_ws_open: the host's Sanctuary workshop opened once and left (dev workshop enter / exit, set-up, said). A host that never
# opened a workbench's workshop in this launch answers a friend's request "the host hasn't opened that workshop yet" and its own
# builds make no copy for friends (the engine makes the workshop's data as it is first opened): batch 02911's first 953 run.
host_ws_open() {
	echo "set-up: the host's workshop at $BENCH opened once and left (dev workshop enter / exit)"
	dc host "workshop enter $BENCH" >/dev/null; sleep 5
	local i; for i in 1 2 3 4 5 6; do
		menu_open host MessageBoxMenu && { dc host focus >/dev/null; sleep 0.3; dc host "key 0x0D 80" >/dev/null; sleep 1.5; }
		dc host "workshop exit" >/dev/null; sleep 3
		[ "$(field "$(dc host workshop)" menu)" = true ] || break
	done
}
HX=-80500; HY=89300; HZ=7784
ST=${PLAN_OUT:-$CHECKS}/batch.state; touch "$ST"; OUTD=${PLAN_OUT:-$REPRO_OUT}
get() { sed -n "s/^$1=//p" "$ST" | tail -1; }
put() { grep -v "^$1=" "$ST" > "$ST.t"; echo "$1=$2" >> "$ST.t"; mv -f "$ST.t" "$ST"; }
pid_of() { field "$(dc "$1" 'net status')" id; }                                                 # that game's own player number
standin() { dc "$1" 'net status' | grep -oE 'puppet=FF[0-9A-F]{6}' | head -1 | cut -d= -f2; }     # its stand-in of the other player
traits_of() { dc "$1" 'net status' | grep -oE 'traits=[^] ]*' | head -1 | cut -d= -f2; }         # what that stand-in carries
pos4() { local p; p=$(dc "$1" pos); echo "$(field "$p" x) $(field "$p" y) $(field "$p" z) $(field "$p" rz)"; }
ms() { echo $(( ${EPOCHREALTIME/./} / 1000 )); }
avif() { dc "$1" "forms 98 $2" | grep -oE "[0-9A-F]{8}:$2:" | head -1 | cut -c1-8; }               # an actor value's form (AVIF, type 98)
hostlines() { dc host "log flush" >/dev/null; wc -l < "$HOST_F4SE/F4Multiplayer.log"; }
hostsince() { dc host "log flush" >/dev/null; tail -n +"$1" "$HOST_F4SE/F4Multiplayer.log" | tr -d '\r'; }
SNEAK="0004C935 000B9882 000B9883"; SNEAK4="$SNEAK 000B9884"
TRAIT_PERKS="0004C935 000B9882 000B9883 000B9884 00061686 0008E3A4 002496A0 0004D873"   # StandInTraits::PERKS
RAIDERS=0001CBED; RAIDER02=000758AF; GUN=00004822; AMMO=0001F276; GRENADE=000EEBED
VK_CTRL=0x11; VK_ALT=0x12; VK_W=0x57
# qbird <who>: that game's own bird of Shadow of Steel (BoS201 0002BF21, alias 7)
qbird() { dc "$1" 'aliases 0002BF21' | grep -oE '\| [A-Za-z]+ 7 [^|]*' | grep -oE 'here=[0-9A-F]{8}' | head -1 | cut -d= -f2; }
# qid <who> <editorId>: that quest's form id in that game; running <who> <editorId>: true or false
qid() { dc "$1" "quests edid:$2" | tr ';' '\n' | grep -oE "[0-9A-F]{8} $2 " | head -1 | cut -c1-8; }
running() { dc "$1" "quests edid:$2" | tr ';' '\n' | grep -E "[0-9A-F]{8} $2 " | grep -oE 'running=[a-z]+' | head -1 | cut -d= -f2; }
# crouch <who> on|off: a real Ctrl until that player's sneaking is as wanted (two tries)
crouch() { local i; for i in 1 2; do [ "$(field "$(dc "$1" pos)" sneaking)" = "$([ "$2" = on ] && echo true || echo false)" ] && return 0; rkey "$1" $VK_CTRL 80; sleep 1.2; done; [ "$(field "$(dc "$1" pos)" sneaking)" = "$([ "$2" = on ] && echo true || echo false)" ]; }
# armed_mines <who>: the world's mines that game watches and has armed, "ref x y z" a line (as mine-warning.sh)
armed_mines() { dc "$1" traps | sed 's/ | traps=.*//' | tr ';' '\n' | sed -nE 's/^ *([0-9A-F]{8}) mine armed at \(([-0-9.]+),([-0-9.]+),([-0-9.]+)\).*/\1 \2 \3 \4/p'; }
armed() { armed_mines "$1" | grep -q "^$2 "; }
# trace_pair <name>: both games' traces stopped and fetched to <run folder>/<name>-host.csv and -vm.csv
trace_pair() {
	dc host "trace stop" >/dev/null; dc vm "trace stop" >/dev/null; sleep 1
	cp -f "$HOST_F4SE/F4Multiplayer_trace.csv" "$OUTD/$1-host.csv"
	scp -q -i "$VM_KEY" "$VM_SSH:$VM_F4SE/F4Multiplayer_trace.csv" "$OUTD/$1-vm.csv"
}
# zline <watcher trace> <stand-in's player id> [mover trace]: jitter.awk's Z and V lines for that stand-in; ZROWS, ZDROP (rows
# the step end's write dropped it over 0.5 u), ZWOULD (rows a step would have)
zline() {
	local out; out=$(awk -f "$RIG/jitter.awk" -v who="ep$2" -v label="stand-in of player $2" "$1" ${3:+"$3"} 2>&1)
	echo "$out" | grep -E '^  (Z|V) ' | cut -c1-400
	ZROWS=$(grep -oE 'Z controller step ends: [0-9]+ over [0-9]+ rows' <<<"$out" | grep -oE '[0-9]+ rows' | grep -oE '[0-9]+')
	ZDROP=$(grep -oE 'the write dropped it over 0.5 u on [0-9]+ rows' <<<"$out" | grep -oE '[0-9]+ rows' | grep -oE '[0-9]+')
	ZWOULD=$(grep -oE 'a step would drop it over 0.5 u on [0-9]+ rows' <<<"$out" | grep -oE '[0-9]+ rows' | grep -oE '[0-9]+')
}

case "$1" in
liveload)
	# liveload <save>: the host goes on from a kept save of an earlier live session (its session file first, as kept with it);
	# the VM joins again if the load dropped it. The rig's own session files are put back byte for byte at the end.
	save=${2:?liveload <save>}; K="$STAGE/kept/$save"
	[ -f "$HOST_SAVES/$save.fos" ] || { echo "no $save.fos in the host's Saves"; exit 2; }
	for f in "$K"/F4Multiplayer.dev.*.session*; do [ -f "$f" ] && cp -f "$f" "$HOST_F4SE/" && echo "session file back: $(basename "$f")"; done
	c0=$(field "$(dc host status)" cell); echo "host: console load $save"; dc host focus >/dev/null; dc host "console load $save" >/dev/null; sleep 6; t0=$SECONDS
	while [ $((SECONDS - t0)) -lt 180 ]; do   # the game asks first (unsaved progress): a real Enter, as loadsave does
		if menu_open host MessageBoxMenu; then echo "host: a message box on the load, answered with a real Enter"; rkey host $VK_ENTER 200; sleep 2; continue; fi
		s=$(dc host status); grep -q 'ingame=true' <<<"$s" && ! menu_open host LoadingMenu && { [ "$(field "$s" cell)" != "$c0" ] || [ $((SECONDS - t0)) -ge 30 ]; } && break
		sleep 3
	done
	wait_ingame host 60 || { echo "the host is not in the game after the load"; exit 2; }
	sleep 8; dc host "god on" >/dev/null
	echo "host: $(dc host pos | cut -c1-140)"
	if ! dc vm 'net status' | grep -q 'status=joined'; then echo "the VM was dropped by the load: it joins again"; (. "$RIG/rigops.sh"; ops_vm_join) || { echo "the VM did not join again"; exit 2; }; fi
	echo "vm: $(dc vm 'net status' | cut -c1-140)"
	echo "lobby=$(field "$(dc host 'net status')" lobby)"
	exit 0 ;;
livefollow)
	# livefollow [travel]: both bots follow the newest player who joined other than 2, with the engine's move on
	N=$(hostsince 1 | grep -oE 'Session: player [0-9]+ joined' | grep -oE '[0-9]+' | grep -vx 2 | tail -1)
	[ -n "$N" ] || { echo "no third player joined the host"; exit 2; }
	echo "player $N joined: both bots follow them${2:+ (travel on)}, with the engine's move on"
	for w in host vm; do
		echo "$w: puppetdrive move on: $(dc $w 'puppetdrive move on' | cut -c1-160)"
		echo "$w: follow $N ${2:-}: $(dc $w "follow $N ${2:-}" | cut -c1-220)"
		[ -n "${2:-}" ] && echo "$w: assist on: $(dc $w 'assist on' | cut -c1-120)"
	done
	echo "$N" > "$STAGE/live.player"
	exit 0 ;;
livehold)
	# livehold [s] [savebase]: holds until s seconds or $STAGE/live.stop. With a savebase, a hard save on each machine every
	# 15 min and at the end (savebase-2, -3, ...; the VM's savebase-N-vm), each copied with the session files into
	# $STAGE/kept/<name>; speedmult back to 100 first. Then follow off and the engine's move off.
	live_save() {  # live_save <name>
		local nm=$1 K="$STAGE/kept/$1" w i f
		mkdir -p "$K"
		for w in host vm; do dc $w "console player.setav speedmult 100" >/dev/null; done
		dc host "console save $nm" >/dev/null
		for i in $(seq 1 30); do sleep 2; [ -f "$HOST_SAVES/$nm.fos" ] && [ -f "$HOST_SAVES/$nm.f4se" ] && break; done
		sleep 3
		for f in "$HOST_SAVES/$nm.fos" "$HOST_SAVES/$nm.f4se" "$HOST_F4SE"/F4Multiplayer.dev.*.session*; do [ -f "$f" ] && cp -f "$f" "$K/"; done
		dc vm "console save $nm-vm" >/dev/null; sleep 8
		mkdir -p "$K/vm"
		for f in "$nm-vm.fos" "$nm-vm.f4se"; do scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:$VM_SAVES/$f" "$K/vm/" 2>/dev/null; done
		scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:$VM_F4SE/F4Multiplayer.dev.*.session*" "$K/vm/" 2>/dev/null
		printf 'Kept %s at the maintainer'"'"'s request (relayed): a hard save of the live session on the AMD PC'"'"'s local build e02bff4a83 (host: %s; VM: vm/%s-vm). speedmult was put to 100 on both first. To come back: load %s on the host, with this folder'"'"'s session file copied into the F4SE folder first.\n' "$(date '+%F %H:%M')" "$nm" "$nm" "$nm" > "$K/README.txt"
		echo "$(date +%H:%M:%S) saved $nm: host $(ls "$K"/*.fos 2>/dev/null | wc -l) save, $(ls "$K"/*.session* 2>/dev/null | wc -l) session file(s); vm $(ls "$K"/vm/*.fos 2>/dev/null | wc -l) save"
	}
	stop="${STAGE:?}/live.stop"; rm -f "$stop"; end=$((SECONDS + ${2:-2700})); last=$SECONDS; base=${3:-}; n=2; saved=$SECONDS
	while [ $SECONDS -lt $end ] && [ ! -f "$stop" ]; do
		sleep 15
		if [ $((SECONDS - last)) -ge 300 ]; then last=$SECONDS; for w in host vm; do echo "$(date +%H:%M:%S) $w: $(dc $w follow | cut -c1-220)"; done; fi
		if [ -n "$base" ] && [ $((SECONDS - saved)) -ge 900 ]; then live_save "$base-$n"; n=$((n + 1)); saved=$SECONDS; fi
	done
	[ -f "$stop" ] && echo "stopped by $stop" || echo "held the full time"
	rm -f "$stop"
	[ -n "$base" ] && live_save "$base-$n"
	for w in host vm; do echo "$w: $(dc $w 'follow off' | cut -c1-120); $(dc $w 'puppetdrive move off' | cut -c1-120)"; done
	exit 0 ;;
menuscrap)
	owned=$(field "$(dc host "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)
	[ "$owned" = true ] || { echo "set-up: the host's Sanctuary made the host's (console SetOwnedByPlayer)"; dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3; }
	echo "set-up: both players to the workbench (console setpos)"
	place host $HX $HY $HZ 45; place vm $((HX + 150)) $((HY + 100)) $HZ 45; sleep 4
	out=$(dc host "wsreport place $CRATE $BENCH"); H=$(grep -o "[0-9A-F]\{8\}" <<<"$out" | head -1)
	[ -n "$H" ] || { echo "the host's crate was not placed: $out"; exit 2; }
	sleep 2; dc host "wsfinish $H $BENCH" >/dev/null; sleep 3
	wait_for 60 eval '[ -n "$(ws_copy_of vm "$H")" ]' || { echo "the VM made no copy of the host's crate $H in 60 s"; dc host "wsscrap $H" >/dev/null; exit 2; }
	V=$(ws_copy_of vm "$H"); echo "the host's crate $H, the VM's copy $V"
	ropen vm "$V" || { echo "the VM's real E opened no menu on $V ($OPEN_WHY)"; dc host "wsscrap $H" >/dev/null; exit 2; }
	menu_open vm ContainerMenu || { echo "no container menu after the E"; dc host "wsscrap $H" >/dev/null; exit 2; }
	echo "the VM's container menu is open on $V ($OPENED_BY); the host scraps $H"
	dc host "wsscrap $H"; t=0
	while menu_open vm ContainerMenu && [ $t -lt 6 ]; do sleep 0.5; t=$((t + 1)); done
	if menu_open vm ContainerMenu; then
		echo "the VM's container menu is still open 3 s after the scrap; closed with a real Tab"; rkey vm "$VK_TAB"; exit 1
	fi
	echo "the VM's container menu closed within $((t * 5 / 10)).$((t * 5 % 10)) s of the scrap; the VM's $V: $(dc vm "refinfo $V" | cut -c1-120)"
	exit 0 ;;
rejoin)
	before=$(field "$(dc vm 'net status')" id); echo "the VM is player $before; it leaves (net leave)"
	dc vm "net leave" >/dev/null
	for t in $(seq 1 10); do dc vm 'net status' | grep -q 'status=joined' || break; sleep 1; done
	sleep 5
	(. "$RIG/rigops.sh"; ops_vm_join) || { echo "the VM did not join again"; exit 2; }
	sleep 5; after=$(field "$(dc vm 'net status')" id)
	echo "after the rejoin the VM is player $after"
	[ -n "$before" ] && [ "$before" = "$after" ] && exit 0; exit 1 ;;
free)
	bad=0; c=$(dc vm controls); echo "controls: $(cut -c1-200 <<<"$c")"
	grep -q SwitchFromPowerArmor <<<"$c" && { echo "a SwitchFromPowerArmor layer is still held"; bad=1; }
	z0=$(field "$(dc vm pos)" z); dc vm focus >/dev/null; dc vm "key $VK_SPACE 80" >/dev/null; sleep 0.35; z1=$(field "$(dc vm pos)" z)
	up=$(awk -v a="$z0" -v b="$z1" 'BEGIN{ if (a=="" || b=="") print "?"; else printf "%d", b-a }'); echo "a real Space: z $z0 -> $z1 ($up)"
	[[ $up =~ ^[0-9]+$ ]] && [ "$up" -ge 10 ] || { echo "the jump did not lift the player"; bad=1; }
	sleep 2; rkey vm "$VK_TAB"; t=0; while ! menu_open vm PipboyMenu && [ $t -lt 8 ]; do sleep 0.5; t=$((t + 1)); done
	if menu_open vm PipboyMenu; then echo "a real Tab opened the Pip-Boy"; sleep 1.5; rkey vm "$VK_TAB"; sleep 2
	else echo "a real Tab opened no Pip-Boy ($(menus vm))"; bad=1; fi
	exit $bad ;;
deadsave)
	dc vm focus >/dev/null
	echo "set-up: the VM's player made mortal (dev god off; console setessential 7 0) and killed (console player.kill)"
	dc vm "god off" >/dev/null; dc vm "console setessential 7 0" >/dev/null; sleep 1; dc vm "console player.kill" >/dev/null; sleep 1
	echo "dead: $(dc vm status | grep -oE '(dead|ingame)=[^ ]*' | tr '\n' ' '); the console's save (the game's SaveGame, as a pause-menu save): $(dc vm 'console save f4mpdeadgate' | cut -c1-120)"
	rkey vm "$VK_F5" 80; echo "a real F5 while dead: $KEY_SAID"
	sleep 8; echo "the VM's player now: $(dc vm status | grep -oE '(dead|ingame)=[^ ]*' | tr '\n' ' ')"
	exit 0 ;;
deadtravel)
	dc vm focus >/dev/null
	echo "set-up: the travel autosave on in the VM's memory (console setini bSaveOnTravel:SaveGame 1, bSaveOnTravel:MAIN 1)"
	dc vm 'console setini "bSaveOnTravel:SaveGame" 1' >/dev/null; dc vm 'console setini "bSaveOnTravel:MAIN" 1' >/dev/null; sleep 1
	echo "set-up: the VM's player made mortal (dev god off; console setessential 7 0) and killed (console player.kill)"
	dc vm "god off" >/dev/null; dc vm "console setessential 7 0" >/dev/null; sleep 1; dc vm "console player.kill" >/dev/null; sleep 1
	echo "dead; a travel before the reload (console coc SanctuaryExt): $(dc vm 'console coc SanctuaryExt' | cut -c1-100)"
	sleep 12; echo "the VM's player now: $(dc vm status | grep -oE '(ingame|location)=[^ ]*' | tr '\n' ' ')"
	exit 0 ;;
home)
	echo "set-up: both players back to the start spot (console setpos): host ($HX, $HY), the VM beside it"
	place host $HX $HY $HZ 45; place vm $((HX + 150)) $((HY + 100)) $HZ 45; sleep 6
	echo "host at $(pos_of host), VM at $(pos_of vm)"; exit 0 ;;
outpa)
	if [ "$(dc vm pa | grep -oE 'engineSaysPA=[a-z]+')" = engineSaysPA=true ]; then
		echo "the VM's player is in power armor: out with a real hold of E"; bash "$RIG/plans/frameloan.sh" out; exit $?
	fi
	echo "the VM's player is not in power armor"; exit 0 ;;
perks)
	who=$2; want=$3; other=$(other_game "$who"); shift 3
	case "$want" in on) list=${*:-$SNEAK}; verb=addperk ;; off) list=$TRAIT_PERKS; verb=removeperk ;; *) echo "perks <who> on|off [perk...]"; exit 2 ;; esac
	echo "console set-up: $who's player.$verb $list"
	for p in $list; do dc "$who" "console player.$verb $p" >/dev/null; done
	n=$(wc -w <<<"$list"); t=""; ok=1
	for i in $(seq 1 20); do
		t=$(traits_of "$other")
		if [ "$want" = on ]; then [[ $t == perks:$n,* ]] && { ok=0; break; }
		elif [ -z "$t" ] || [[ $t == perks:0,* ]]; then ok=0; break; fi
		sleep 1
	done
	echo "$other's stand-in of $who after $i s: traits=${t:-none}"
	exit $ok ;;
limb)
	who=$2; other=$(other_game "$who"); AV=$(avif "$who" LeftMobilityCondition)
	isnum() { awk -v v="$1" 'BEGIN { exit !(v ~ /^-?[0-9.]+$/) }'; }
	down() { isnum "$1" && awk -v v="$1" 'BEGIN { exit !(v + 0 <= 0) }'; }
	up() { isnum "$1" && awk -v v="$1" 'BEGIN { exit !(v + 0 > 0) }'; }
	case "$3" in
	cripple) echo "console set-up: $who's god mode off (dev god off), then player.damageav LeftMobilityCondition 10000"
		dc "$who" "god off" >/dev/null; sleep 0.5; dc "$who" "console player.damageav LeftMobilityCondition 10000" >/dev/null; want=down ;;
	heal) echo "console set-up: $who's player.restoreav LeftMobilityCondition 10000, then god mode on again (dev god on)"
		dc "$who" "console player.restoreav LeftMobilityCondition 10000" >/dev/null; want=up ;;
	*) echo "limb <who> cripple|heal"; exit 2 ;;
	esac
	sleep 2
	[ "$3" = heal ] && dc "$who" "god on" >/dev/null
	if [ -z "$AV" ]; then echo "no LeftMobilityCondition form found ($who: dev forms 98); $other's stand-in: traits=$(traits_of "$other")"; exit 4; fi
	own=$(dc "$who" "av 00000014 $AV"); echo "$who's own LeftMobilityCondition ($AV): $own"
	$want "$own" || { echo "$who's own leg did not change ($own): set-up"; exit 2; }
	S=$(standin "$other"); [ -n "$S" ] || { echo "no stand-in of $who in $other's game"; exit 1; }
	v=""; for i in $(seq 1 20); do v=$(dc "$other" "av $S $AV"); $want "$v" && break; sleep 1; done
	echo "$other's stand-in $S of $who: LeftMobilityCondition $v after $i s; traits=$(traits_of "$other")"
	$want "$v" ;;
detect)
	case "$2" in none) verb=removeperk; list=$TRAIT_PERKS ;; sneak) verb=addperk; list=$SNEAK4 ;; *) echo "detect none|sneak"; exit 2 ;; esac
	echo "console set-up: the VM's player.$verb $list"
	for p in $list; do dc vm "console player.$verb $p" >/dev/null; done
	echo "console placement: both players back to the start spot (setpos); console set-up: the host's player.addtofaction $RAIDERS 1 (the raiders' faction)"
	place host $HX $HY $HZ 45; place vm $((HX + 150)) $((HY + 100)) $HZ 0; sleep 4
	dc host "console player.addtofaction $RAIDERS 1" >/dev/null
	S=$(standin host); [ -n "$S" ] || { echo "no stand-in of the VM's player in the host's game"; dc host "console player.removefromfaction $RAIDERS" >/dev/null; exit 2; }
	crouch vm on || echo "the VM's player is not crouched after two real Ctrl presses ($(dc vm pos | grep -oE 'sneaking=[a-z]+'))"
	sleep 4
	read -r vx vy vz vr <<<"$(pos4 vm)"
	b0=$(dc host actors | grep -oE 'FF[0-9A-F]{6}' | sort -u)
	dc host "console player.placeatme $RAIDER02 1" >/dev/null; sleep 3
	R=$(comm -13 <(echo "$b0") <(dc host actors | grep -oE 'FF[0-9A-F]{6}' | sort -u) | grep -v "^$S$" | head -1)
	if [ -z "$R" ]; then echo "the placed raider was not found"; dc host "console player.removefromfaction $RAIDERS" >/dev/null; crouch vm off; exit 2; fi
	dc host "setpos $R ${vx%.*} $(( ${vy%.*} + 900 )) ${vz%.*} 180" >/dev/null
	echo "console placement: the raider $R (the host's placeatme $RAIDER02) set 900 u north of the VM, facing it; the VM $(dc vm pos | grep -oE 'sneaking=[a-z]+')"
	t0=$SECONDS; found=never
	while [ $((SECONDS - t0)) -lt 45 ]; do
		[ "$(field "$(dc host "combat $R")" target)" = "$S" ] && { found=$((SECONDS - t0)); break; }
		sleep 1
	done
	echo "detect $2: the host's raider $R fought the stand-in $S after $found s ($(dc host "combat $R")); the VM's player $(dc vm pos | grep -oE 'sneaking=[a-z]+'), the stand-in traits=$(traits_of host)"
	put "DETECT_$2" "$found"
	echo "console clean-up: the raider $R disabled and deleted; the host's player out of the raiders' faction"
	dc host "console $R.disable" >/dev/null; dc host "console $R.markfordelete" >/dev/null; dc host "console player.removefromfaction $RAIDERS" >/dev/null
	crouch vm off >/dev/null; exit 0 ;;
detectcmp)
	a=$(get DETECT_none); b=$(get DETECT_sneak)
	echo "the raider found the plain stand-in after ${a:-?} s, the one with Sneak 1-4 after ${b:-?} s (one trial each)"
	[ -n "$a" ] && [ -n "$b" ] || exit 2
	[ "$a" = never ] && exit 3
	[ "$b" = never ] && exit 0
	[ "$b" -gt "$a" ] && exit 0; exit 1 ;;
veil)
	SB=$(dc vm "named 48 Stealth" | tr ';' '\n' | grep -F "'Stealth Boy'" | grep -oE '[0-9A-F]{8}' | head -1)
	[ -n "$SB" ] || { echo "no Stealth Boy form found (dev named 48 Stealth)"; exit 2; }
	S=$(standin host); IV=$(avif host Invisibility)
	crouch vm off >/dev/null
	echo "console set-up: the VM's player.additem $SB 1, player.equipitem $SB (a Stealth Boy used)"
	dc vm "console player.additem $SB 1" >/dev/null; dc vm "console player.equipitem $SB" >/dev/null; sleep 2
	crouch vm on || echo "the VM's player is not crouched after two real Ctrl presses"
	hid=""; for i in $(seq 1 10); do t=$(traits_of host); [[ $t == *hidden:true* ]] && { hid=$i; break; }; sleep 1; done
	echo "crouched with the Stealth Boy on: the host's stand-in $S traits=${t:-none}${hid:+ after $hid s}; its Invisibility: ${IV:+$(dc host "av $S $IV")}"
	crouch vm off || echo "the VM's player is still crouched after two real Ctrl presses"
	seen=""; for i in $(seq 1 10); do t=$(traits_of host); [[ $t != *hidden:true* ]] && { seen=$i; break; }; sleep 1; done
	echo "stood up: traits=${t:-none}${seen:+ after $seen s}; its Invisibility: ${IV:+$(dc host "av $S $IV")}"
	[ -n "$hid" ] && [ -n "$seen" ] ;;
mine)
	case "$2" in
	pick)
		wait_for 20 eval '[ -n "$(armed_mines vm)" ] && [ -n "$(armed_mines host)" ]'
		A=$(armed_mines vm); W=$(armed_mines host); AP=$(pos_of vm)
		PICK=$(awk -v w="$W" -v at="$AP" 'BEGIN { n = split(w, l, "\n"); for (i = 1; i <= n; i++) { split(l[i], f, " "); both[f[1]] = 1 }; split(at, p, " ") }
			{ id[NR] = $1; x[NR] = $2; y[NR] = $3 }
			END { best = 0
				for (i = 1; i <= NR; i++) { if (!(id[i] in both)) continue
					lone = 1; for (j = 1; j <= NR; j++) if (j != i && sqrt((x[i]-x[j])^2 + (y[i]-y[j])^2) < 400) lone = 0
					if (!lone) continue
					d = sqrt((x[i]-p[1])^2 + (y[i]-p[2])^2); if (d < 4000 && (!best || d < bd)) { best = i; bd = d } }
				if (best) printf "%s %d %d %d", id[best], x[best], y[best], bd }' <<<"$A")
		[ -n "$PICK" ] || { echo "no mine armed in both games stands alone within 4000 u (the VM's armed: $(paste -sd';' - <<<"$A"))"; exit 2; }
		read -r M MX MY MD <<<"$PICK"
		read -r SX SY <<<"$(awk -v m="$MX $MY" -v a="$AP" 'BEGIN { split(m, q, " "); split(a, p, " "); dx = p[1] - q[1]; dy = p[2] - q[2]; l = sqrt(dx*dx + dy*dy); if (l < 1) { dx = 1; dy = 0; l = 1 } printf "%d %d", q[1] + dx / l * 450, q[2] + dy / l * 450 }')"
		put MINE "$M $MX $MY $SX $SY"
		echo "the mine $M at ($MX, $MY), $MD u from the VM; the host walks to 600 u of it, the VM to its start spot ($SX, $SY), 450 u off"
		rwalk host "$MX" "$MY" 600 0.6; echo "host: $WALKED"
		rwalk vm "$SX" "$SY" 60 0.6; echo "vm: $WALKED"
		d=$(dist_xy "$(pos_of vm)" "$MX $MY"); echo "the VM stands $d u from it, the host $(dist_xy "$(pos_of host)" "$MX $MY") u"
		is_int "$d" && [ "$d" -ge 200 ] ;;
	walk)
		read -r M MX MY SX SY <<<"$(get MINE)"; [ -n "$SY" ] || { echo "no mine kept: mine pick first"; exit 2; }
		if ! armed vm "$M" || ! armed host "$M"; then echo "the mine $M is not armed in both games before the walk"; exit 2; fi
		rwalk vm "$SX" "$SY" 60 0.6
		echo "the VM walks onto the mine $M (the host's stand-in of it: traits=$(traits_of host))"
		rwalk vm "$MX" "$MY" 25 0.5; echo "vm: $WALKED, now $(dist_xy "$(pos_of vm)" "$MX $MY") u from it"
		sleep 6
		av=$(armed vm "$M" && echo armed || echo gone); ah=$(armed host "$M" && echo armed || echo gone)
		echo "6 s on: the mine is $av in the VM's game, $ah in the host's"
		rwalk vm "$SX" "$SY" 60 0.6
		case "$av/$ah" in armed/armed) exit 0 ;; gone/gone) exit 1 ;; armed/gone) exit 3 ;; *) exit 4 ;; esac ;;
	*) echo "mine pick|walk"; exit 2 ;;
	esac ;;
jumps)
	M=$2; mode=$3; tag=$4; W=$(other_game "$M"); ID=$(pid_of "$M")
	case "$mode" in engine | ours) ;; *) echo "jumps <mover> engine|ours <tag>"; exit 2 ;; esac
	[ -n "$tag" ] && [ -n "$ID" ] || exit 2
	echo "set-up: the watcher's ($W) puppetdrive height $mode: $(dc "$W" "puppetdrive height $mode" | grep -oE 'height=.*')"
	AX=-80577; AY=89374   # 300 u before the jump course's segment (plans/jit jumps.sh): clear ground ahead at heading 45
	echo "console placement: the mover ($M) at the course's start ($AX, $AY) facing 45; the watcher ($W) at (-80612, 90399) facing 135"
	place "$M" $AX $AY 7800 45; place "$W" -80612 90399 7838 135; sleep 4
	dc "$M" "draw off" >/dev/null; dc "$M" "pad unplug" >/dev/null
	dc host "trace start 240 probe" >/dev/null; dc vm "trace start 240 probe" >/dev/null; sleep 1
	dc "$M" focus >/dev/null; sleep 0.5
	for k in 1 2 3; do dc "$M" "key 0x20 120" >/dev/null; sleep 1.6; done
	dc "$M" "key $VK_W 4100" >/dev/null; sleep 0.4
	for k in 1 2 3; do dc "$M" "key 0x20 120" >/dev/null; sleep 1.0; done
	sleep 2.5
	trace_pair "jumps-$tag"
	echo "jumps $tag: the $M's player jumped 3 times standing and 3 running; the $W watched with height $mode"
	zline "$OUTD/jumps-$tag-$W.csv" "$ID" "$OUTD/jumps-$tag-$M.csv"
	put "Z_$tag" "${ZROWS:-0} ${ZDROP:-x} ${ZWOULD:-x}"
	dc "$W" "puppetdrive height ours" >/dev/null
	[ -n "$ZROWS" ] ;;
rim)
	mode=$2; tag=$3
	case "$mode" in engine | ours) ;; *) echo "rim engine|ours <tag>"; exit 2 ;; esac
	if [ -n "$RIM_AT" ]; then read -r CX CY CZ <<<"$RIM_AT"; E="RIM_AT ($RIM_AT)"; else
		L=$(dc vm "refs 27 8000 Elevator" | tr ';' '\n')
		E=$( { grep -i 'platform' <<<"$L"; grep -iv 'button\|panel\|switch' <<<"$L"; } | grep ' at ' | head -1)
		read -r CX CY CZ <<<"$(grep -oE ' at -?[0-9]+ -?[0-9]+ -?[0-9]+$' <<<"$E" | cut -d' ' -f3-)"
	fi
	[ -n "$CZ" ] || { echo "no elevator activator within 8000 u of the VM (dev refs 27 8000 Elevator: '$(paste -sd';' - <<<"$L" | cut -c1-300)'): no platform; RIM_AT='x y z' names it"; exit 2; }
	echo "the platform's elevator: $E"
	echo "set-up: the host's puppetdrive height $mode: $(dc host "puppetdrive height $mode" | grep -oE 'height=.*')"
	echo "console placement: the VM on the platform at its elevator ($CX, $CY), the host 500 u south of it facing north"
	place vm "$CX" "$CY" $((CZ + 30)) 0; place host "$CX" $((CY - 500)) $((CZ + 30)) 0; sleep 6
	echo "the VM at $(pos4 vm), the host at $(pos4 host)"
	dc host "trace start 240 probe" >/dev/null; dc vm "trace start 240 probe" >/dev/null; sleep 1
	echo "the VM walks 900 u north, off the platform's edge: $(bash "$RIG/walkto.sh" vm "$CX" $((CY + 900)) 0.6 80 30 2>&1 | tail -1)"
	dc vm "pad unplug" >/dev/null; sleep 1
	echo "and back onto it, to its middle: $(bash "$RIG/walkto.sh" vm "$CX" "$CY" 0.6 80 30 2>&1 | tail -1)"
	dc vm "pad unplug" >/dev/null; sleep 2
	trace_pair "rim-$tag"
	zline "$OUTD/rim-$tag-host.csv" "$(pid_of vm)" "$OUTD/rim-$tag-vm.csv"
	put "Z_$tag" "${ZROWS:-0} ${ZDROP:-x} ${ZWOULD:-x}"
	dc host "puppetdrive height ours" >/dev/null
	[ -n "$ZROWS" ] ;;
heightcmp)
	read -r er ed ew <<<"$(get "Z_$2")"; read -r or od ow <<<"$(get "Z_$3")"
	echo "$2 (engine): the step end's write dropped the stand-in on ${ed:-?} of ${er:-?} rows (a step would have on ${ew:-?}); $3 (ours): on ${od:-?} of ${or:-?} rows (a step would have on ${ow:-?})"
	is_int "$ed" && is_int "$od" || exit 2
	[ "$ed" -lt 4 ] && exit 3
	lim=$((ed / 5)); [ $lim -ge 1 ] || lim=1
	[ "$od" -le $lim ] && exit 0; exit 1 ;;
takeover)
	tries=${2:-8}; H=$(pid_of host); V=$(pid_of vm)
	[ -n "$H" ] && [ -n "$V" ] || { echo "the player numbers were not read (host '$H', vm '$V')"; exit 2; }
	echo "console set-up: the host's 10mm, 300 rounds and 10 frag grenades (player.additem and equipitem); god mode on both (dev god on)"
	dc host "console player.additem $GUN 1" >/dev/null; dc host "console player.additem $AMMO 300" >/dev/null; dc host "console player.equipitem $GUN" >/dev/null; sleep 2
	dc host "console player.additem $GRENADE 10" >/dev/null; dc host "console player.equipitem $GRENADE" >/dev/null; sleep 2
	dc host "god on" >/dev/null; dc vm "god on" >/dev/null; dc host "draw on" >/dev/null; sleep 1.5
	used=" "; worded=0; bad=0; ran=0; fuse=""; OFFS=(-300 -150 0 100 200)
	for try in $(seq 1 "$tries"); do
		R=$(dc vm "enemies 6000" | tr ';' '\n' | awk -v v="$V" -v used="$used" '$0 ~ (" owner=" v " here=true") && $0 !~ /Legendary/ && index(used, " " $1 " ") == 0 { print $1; exit }')
		[ -n "$R" ] || { echo "try $try: no raider the VM's game runs is left within 6000 u"; break; }
		used="$used$R "
		ho=$(field "$(dc host "refinfo $R")" owner)
		[ "$ho" = "$V" ] || { echo "try $try: $R: the host's game says owner=${ho:-?}, not the VM's player $V: skipped"; continue; }
		read -r hx hy hz hr <<<"$(pos4 host)"
		read -r tx ty <<<"$(awk -v x="$hx" -v y="$hy" -v r="$hr" 'BEGIN { a = r * 3.14159265 / 180; printf "%d %d", x + 450 * sin(a), y + 450 * cos(a) }')"
		echo "console placement: the raider $R held still in both games (setrestrained 1) and set 450 u in front of the host ($tx, $ty)"
		for g in vm host; do dc $g "console $R.setrestrained 1" >/dev/null; dc $g "setpos $R $tx $ty ${hz%.*}" >/dev/null; done; sleep 2.5
		[ "$(field "$(dc vm "combat $R")" dead)" = true ] && { echo "try $try: $R is dead already"; continue; }
		dc host "turnto $R 300 aim" >/dev/null; sleep 0.8
		n0=$(hostlines); dc host focus >/dev/null; sleep 0.3
		t0=$(ms); dc host "key $VK_ALT 600" >/dev/null
		if [ -z "$fuse" ]; then
			tb=""; while [ $(( $(ms) - t0 )) -lt 7000 ]; do hostsince "$n0" | grep -q 'WeaponFire: our explosion' && { tb=$(ms); break; }; sleep 0.1; done
			for k in 1 2 3 4 5; do dc host "click 40" >/dev/null; sleep 0.12; done
			if [ -n "$tb" ]; then fuse=$((tb - t0)); at="the blast seen $fuse ms after the throw key, fired then"; else fuse=2600; at="no blast line seen in 7 s (fired late); later tries take a 2600 ms fuse"; fi
		else
			off=${OFFS[$((try % ${#OFFS[@]}))]}; w=$((fuse + off - ($(ms) - t0)))
			[ $w -gt 0 ] && sleep "$(awk -v m=$w 'BEGIN { printf "%.3f", m / 1000 }')"
			for k in 1 2 3 4 5; do dc host "click 40" >/dev/null; sleep 0.12; done
			at="fired from $off ms off the fuse ($fuse ms)"
		fi
		sleep 2.5
		L=$(hostsince "$n0")
		fw=$(grep -cE "server: health of $R from player $V, who ran it until it was taken over, sent to player $H alone" <<<"$L")
		tk=$(grep -E "player $V's game, which ran $R until our hit took it over, has it at" <<<"$L" | tail -1 | sed 's/^.*WorldSync: //' | cut -c1-200)
		ch=$(dc host "combat $R"); cv=$(dc vm "combat $R"); ow=$(field "$(dc host "refinfo $R")" owner)
		hh=$(field "$ch" hp); hv=$(field "$cv" hp); dh=$(field "$ch" dead); dv=$(field "$cv" dead)
		agree=$(awk -v a="$hh" -v b="$hv" -v da="$dh" -v db="$dv" 'BEGIN { if (da == "true" && db == "true") print 1; else if (a ~ /^-?[0-9.]+$/ && b ~ /^-?[0-9.]+$/ && a - b <= 1 && b - a <= 1) print 1; else print 0 }')
		echo "try $try: $R, $at; run now by player ${ow:-?}; host hp=$hh dead=$dh, vm hp=$hv dead=$dv ($([ "$agree" = 1 ] && echo agree || echo DISAGREE)); the server's forward lines: $fw; ${tk:-the host took no word from the old runner}"
		ran=$((ran + 1)); [ "$agree" = 1 ] || bad=$((bad + 1)); [ -n "$tk" ] && worded=$((worded + 1))
	done
	dc host "draw off" >/dev/null
	echo "takeover: $ran tries, $worded with the old runner's word taken, $bad where the two games disagreed"
	[ $ran -gt 0 ] || exit 2; [ $bad = 0 ] || exit 1; [ $worded -gt 0 ] || exit 3; exit 0 ;;
loadsave)
	S=$2; [ -n "$S" ] || { echo "loadsave <save>"; exit 2; }
	echo "set-up: the VM leaves the session (net leave); both games load $S (console load), the host first; the VM joins the host's lobby again"
	dc vm "net leave" >/dev/null
	for t in $(seq 1 10); do dc vm 'net status' | grep -q 'status=joined' || break; sleep 1; done
	for w in host vm; do
		c0=$(cell_of "$w"); dc "$w" focus >/dev/null; dc "$w" "console load $S" >/dev/null; sleep 6; t0=$SECONDS
		while [ $((SECONDS - t0)) -lt 150 ]; do
			if menu_open "$w" MessageBoxMenu; then echo "$w: a message box on the load, answered with a real Enter"; rkey "$w" $VK_ENTER 200; sleep 2; continue; fi
			s=$(dc "$w" status)
			grep -q 'ingame=true' <<<"$s" && { [ "$(field "$s" cell)" != "$c0" ] || [ $((SECONDS - t0)) -ge 30 ]; } && break
			sleep 3
		done
		echo "$w after the load: $(dc "$w" status | cut -c1-140)"
	done
	sleep 8
	(. "$RIG/rigops.sh"; ops_vm_join) || { echo "the VM did not join again"; exit 2; }
	sleep 6; dc host "god on" >/dev/null; dc vm "god on" >/dev/null
	echo "host $(dc host 'net status' | grep -oE 'status=[a-z]+'), vm $(dc vm 'net status' | grep -oE 'status=[a-z]+')"; exit 0 ;;
bosboard)
	seat() { dc "$1" paframes | grep -oE 'sitState=[0-9]+' | head -1; }
	echo "console placement: both players player.moveto 00149E7F (the police station roof, beside Shadow of Steel's bird)"
	for w in host vm; do dc "$w" "console player.moveto 00149E7F" >/dev/null; done; sleep 5
	for w in host vm; do st=$(field "$(dc "$w" 'stages 0002BF21')" stage); echo "$w: Shadow of Steel at stage $st"; [ "$st" = 30 ] || { echo "$w's Shadow of Steel is not at 30"; exit 2; }; done
	BH=$(qbird host); BV=$(qbird vm)
	if [ -z "$BH" ] || [ "$BH" = 00000000 ] || [ -z "$BV" ] || [ "$BV" = 00000000 ]; then echo "the quest's bird (alias 7) not found: host '$BH' vm '$BV'"; exit 2; fi
	echo "the quest's bird: the host's $BH, the VM's $BV"
	dc host "turnto $BH 300 aim" >/dev/null; dc vm "turnto $BV 300 aim" >/dev/null; sleep 1
	rkey host $VK_E 80; echo "host: a real E on $BH ($KEY_SAID)"; sleep 1.5
	rkey vm $VK_E 80; echo "vm: a real E on $BV ($KEY_SAID)"
	for t in $(seq 1 40); do sh=$(seat host); sv=$(seat vm); [ "$sh" = sitState=3 ] && [ "$sv" = sitState=3 ] && break; sleep 1; done
	for w in host vm; do   # one more E for a player still standing (never during the boarding animation: it would cancel it)
		[ "$(seat $w)" = sitState=0 ] || continue
		B=$([ $w = host ] && echo "$BH" || echo "$BV"); dc $w "turnto $B 300 aim" >/dev/null; sleep 0.8; rkey $w $VK_E 80; echo "$w: a second real E on $B"
	done
	for t in $(seq 1 20); do sh=$(seat host); sv=$(seat vm); [ "$sh" = sitState=3 ] && [ "$sv" = sitState=3 ] && break; sleep 1; done
	echo "host $sh, vm $sv"
	[ "$sh" = sitState=3 ] && [ "$sv" = sitState=3 ] ;;
ridewatch)
	lim=${2:-240}; rc=0; far=0; n=0; flew=""
	S_host=$(standin host); S_vm=$(standin vm); B_host=$(qbird host); B_vm=$(qbird vm)
	for w in host vm; do eval "s=\$S_$w b=\$B_$w"; [ -n "$s" ] && [ -n "$b" ] && [ "$b" != 00000000 ] || { echo "$w: stand-in '$s', bird '$b'"; exit 2; }; done
	echo "the host's stand-in $S_host and bird $B_host; the VM's stand-in $S_vm and bird $B_vm"
	xyz() { local r; r=$(dc "$1" "refinfo $2"); if [ -n "$(field "$r" 3dx)" ]; then echo "$(field "$r" 3dx) $(field "$r" 3dy) $(field "$r" 3dz)"; else echo "$(field "$r" x) $(field "$r" y) $(field "$r" z)"; fi; }
	d3() { awk -v a="$1" -v b="$2" 'BEGIN { split(a, p, " "); split(b, q, " "); if (p[3] == "" || q[3] == "") { print ""; exit } printf "%d", sqrt((p[1]-q[1])^2 + (p[2]-q[2])^2 + (p[3]-q[3])^2) }'; }
	b0=$(xyz host "$B_host"); t0=$SECONDS; worst_host=0; worst_vm=0
	while [ $((SECONDS - t0)) -lt "$lim" ]; do
		for w in host vm; do
			eval "s=\$S_$w b=\$B_$w"; bp=$(xyz $w "$b"); d=$(d3 "$(xyz $w "$s")" "$bp"); n=$((n + 1))
			if ! is_int "$d"; then echo "$((SECONDS - t0)) s $w: no position (stand-in or bird gone?)"; far=$((far + 1)); continue; fi
			eval "[ $d -gt \$worst_$w ] && worst_$w=$d"
			[ "$d" -gt 400 ] && { far=$((far + 1)); echo "$((SECONDS - t0)) s $w: the stand-in $s is $d u from the bird $b (at $bp)"; }
		done
		moved=$(d3 "$b0" "$(xyz host "$B_host")"); is_int "$moved" && [ "$moved" -gt 3000 ] && flew=$moved
		dc host 'stages 0002BF21' | grep -qE 'done\([0-9]+\)=([0-9]+,)*90(,| |$)' && { echo "stage 90 done in the host's game after $((SECONDS - t0)) s"; break; }
		sleep 3
	done
	echo "ridewatch: $n reads; the stand-in at most $worst_host u from the bird in the host's game, $worst_vm u in the VM's; $far reads farther than 400 u or unread; the host's bird moved ${flew:-under 3000} u"
	[ $far = 0 ] || exit 1; [ -n "$flew" ] || exit 3; exit 0 ;;
unboard)
	for w in host vm; do s=$(dc $w paframes | grep -oE 'sitState=[0-9]+' | head -1); [ "$s" = sitState=0 ] || { rkey $w $VK_E 80; echo "$w: a real E off its seat ($s)"; }; done
	sleep 6
	sh=$(dc host paframes | grep -oE 'sitState=[0-9]+' | head -1); sv=$(dc vm paframes | grep -oE 'sitState=[0-9]+' | head -1)
	echo "host $sh, vm $sv"; [ "$sh" = sitState=0 ] && [ "$sv" = sitState=0 ] ;;
nukajob)
	F=$2; [ -n "$F" ] || { echo "nukajob <factionHex>"; exit 2; }
	Q=$(qid host DLC04_RQ_StealCache); QV=$(qid vm DLC04_RQ_StealCache)
	[ -n "$Q" ] && [ -n "$QV" ] || { echo "no DLC04_RQ_StealCache (host '$Q', vm '$QV')"; exit 2; }
	GIVER=${Q:0:2}018045
	for q in DLC04_RQ_StealCache DLC04_RQ_DefendCache; do   # a job left from before: stopped in the host's game, then the VM's if its own stop didn't follow
		[ "$(running host $q)" = true ] && { id=$(qid host $q); echo "console set-up: the host's running $q ($id) stopped (stopquest)"; dc host "console stopquest $id" >/dev/null; sleep 10; }
		[ "$(running vm $q)" = true ] && { id=$(qid vm $q); echo "console set-up: the VM's running $q ($id) stopped (stopquest)"; dc vm "console stopquest $id" >/dev/null; }
	done
	sleep 8
	echo "console set-up: the host's cqf DLC04_RQ_Manager SetDebugForcedEnemyFaction $F; dev radiantstart $Q $GIVER (Steal a Cache by its story event, Mags its giver)"
	dc host "console cqf DLC04_RQ_Manager SetDebugForcedEnemyFaction $F" >/dev/null; sleep 2
	echo "radiantstart: $(dc host "radiantstart $Q $GIVER" | cut -c1-200)"
	for t in $(seq 1 20); do [ "$(running host DLC04_RQ_StealCache)" = true ] && break; sleep 1; done
	[ "$(running host DLC04_RQ_StealCache)" = true ] || { echo "the host's job did not start"; exit 2; }
	sleep 3; echo "the host's job: $(dc host "scriptvars $Q DLC04:DLC04_RQ_QuestScript EnemyCrimeFaction" | cut -c1-160)"
	echo "console set-up: the host takes the job (setstage $Q 10)"; dc host "console setstage $Q 10" >/dev/null
	for t in $(seq 1 30); do [ "$(running vm DLC04_RQ_StealCache)" = true ] && break; sleep 2; done
	sleep 6
	echo "the VM's job: running=$(running vm DLC04_RQ_StealCache); $(dc vm "scriptvars $QV DLC04:DLC04_RQ_QuestScript EnemyCrimeFaction" | cut -c1-160)"
	put NUKAQ "$Q"; put NUKAQV "$QV"
	[ "$(running vm DLC04_RQ_StealCache)" = true ] ;;
nukastop)
	Q=$(get NUKAQ); [ -n "$Q" ] || { echo "no job kept: nukajob first"; exit 2; }
	echo "console set-up: the host's job $Q stopped (stopquest, as a player's job ends when it is stopped)"
	dc host "console stopquest $Q" >/dev/null
	for t in $(seq 1 20); do [ "$(running vm DLC04_RQ_StealCache)" = false ] && break; sleep 2; done
	echo "after $((t * 2)) s: host running=$(running host DLC04_RQ_StealCache), vm running=$(running vm DLC04_RQ_StealCache)"
	[ "$(running vm DLC04_RQ_StealCache)" = false ] ;;
nukawalk)
	Q=$(get NUKAQ); QV=$(get NUKAQV); [ -n "$Q" ] && [ -n "$QV" ] || { echo "no job kept: nukajob first"; exit 2; }
	done11() { dc "$1" "stages $2" | grep -qE 'done\([0-9]+\)=([0-9]+,)*11(,| |$)'; }
	C=$(dc host "aliases $Q" | tr '|' '\n' | grep -E 'CenterMarker' | grep -oE 'here=[0-9A-F]{8}' | head -1 | cut -d= -f2)
	r=$(dc host "refinfo $C"); cx=$(field "$r" x); cy=$(field "$r" y); cz=$(field "$r" z)
	[ -n "$cx" ] && [ -n "$cz" ] || { echo "the job's CenterMarker was not found ('$C': $(cut -c1-120 <<<"$r"))"; exit 2; }
	cx=${cx%.*}; cy=${cy%.*}; cz=${cz%.*}
	d=$(dist_xy "$(pos_of host)" "$cx $cy"); echo "the job's CenterMarker $C at ($cx, $cy, $cz); the host ${d:-?} u from it"
	if ! is_int "$d" || [ "$d" -gt 7000 ]; then
		read -r px py <<<"$(awk -v c="$cx $cy" -v h="$(pos_of host)" -v d="${d:-0}" 'BEGIN { split(c, q, " "); split(h, p, " "); dx = p[1] - q[1]; dy = p[2] - q[2]; l = sqrt(dx*dx + dy*dy); if (d == 0 || l < 1) { dx = 1; dy = 0; l = 1 } printf "%d %d", q[1] + dx / l * 5000, q[2] + dy / l * 5000 }')"
		echo "console placement: both players 5000 u from the CenterMarker, at ($px, $py), z $((cz + 400)) (they drop to the ground, god mode on)"
		place host "$px" "$py" $((cz + 400)) 0; place vm $((px + 150)) "$py" $((cz + 400)) 0; sleep 8
	fi
	echo "both players walk in to the CenterMarker (real movement)"
	timeout 300 bash "$RIG/walkto.sh" vm "$cx" "$cy" 1.0 300 150 > "$OUTD/nukawalk-vm.txt" 2>&1 &   # (a walk that never ends took the 1 h cap once)
	echo "host: $(timeout 300 bash "$RIG/walkto.sh" host "$cx" "$cy" 1.0 300 150 2>&1 | tail -1)"
	wait; dc host "pad unplug" >/dev/null; dc vm "pad unplug" >/dev/null; echo "vm: $(tail -1 "$OUTD/nukawalk-vm.txt")"
	for t in $(seq 1 20); do done11 host "$Q" && done11 vm "$QV" && break; sleep 3; done
	echo "stage 11: host $(done11 host "$Q" && echo done || echo 'not done'), vm $(done11 vm "$QV" && echo done || echo 'not done')"
	done11 host "$Q" && done11 vm "$QV" ;;
etrace)
	case "$2" in
	on)
		list=$3; filt=${4:-all}; ring=${5:-$3}
		[ -n "$list" ] || { echo "etrace on <probe,...> [players|all] [<ring probe,...>|none]"; exit 2; }
		bad=0
		for w in host vm; do
			dc $w "enginetrace off" >/dev/null; dc $w "enginetrace clear" >/dev/null; dc $w "enginetrace ring none" >/dev/null
			r1=$(dc $w "enginetrace only $filt"); r2=""; [ "$ring" = none ] || r2=$(dc $w "enginetrace ring $ring"); r3=$(dc $w "enginetrace on $list")
			echo "$w: enginetrace on $list (filter $filt): ${r3:0:260}"
			case "$r1 $r2 $r3" in *error*) echo "$w: an error: only '${r1:0:120}' ring '${r2:0:120}' on '${r3:0:120}'"; bad=1 ;; esac
		done
		exit $bad ;;
	off)
		tag=${3:-step}
		for w in host vm; do dc $w "enginetrace off" >/dev/null; dc $w "enginetrace status" > "$OUTD/etrace-$tag-$w.status"; echo "$w: $(cut -c1-160 "$OUTD/etrace-$tag-$w.status") | $(dc $w "enginetrace dump" | cut -c1-160)"; done
		sleep 1
		cp -f "$HOST_F4SE/F4Multiplayer_enginetrace.csv" "$OUTD/etrace-$tag-host.csv" 2>/dev/null || echo "host: no F4Multiplayer_enginetrace.csv"
		scp -q -i "$VM_KEY" "$VM_SSH:$VM_F4SE/F4Multiplayer_enginetrace.csv" "$OUTD/etrace-$tag-vm.csv" || echo "vm: no F4Multiplayer_enginetrace.csv"
		echo "kept: $OUTD/etrace-$tag-host.csv, $OUTD/etrace-$tag-vm.csv"
		exit 0 ;;
	heldcheck)
		tag=$3; ws=${4:-host}; [ "$ws" = both ] && ws="host vm"
		[ -n "$tag" ] || { echo "etrace heldcheck <tag> [host|vm|both]"; exit 2; }
		rc=0
		for w in $ws; do
			csv=$OUTD/etrace-$tag-$w.csv; st=$OUTD/etrace-$tag-$w.status
			[ -s "$csv" ] || { echo "$w: no $csv (etrace off $tag first)"; rc=2; continue; }
			dr=$(field "$(cat "$st" 2>/dev/null)" dropped); lo=$(field "$(cat "$st" 2>/dev/null)" lost)
			{ head -1 "$csv"; tail -n +2 "$csv" | sort -t, -k1,1n; } | tr -d '\r' > "$csv.sorted"
			out=$(awk -f "$RIG/held3d.awk" "$csv.sorted"); r=$?
			echo "$out" | sed "s/^/$w: /"
			if [ "${dr:-0}" != 0 ] || [ "${lo:-0}" != 0 ]; then echo "$w: UNPROVEN: the ring dropped ${dr:-?} and lost ${lo:-?} rows (a hold, a release or a drop may be missing)"; r=4
			elif [ -z "$dr" ]; then echo "$w: UNPROVEN: no trace status kept ($st): dropped rows unknown"; r=4; fi
			[ $r = 3 ] && echo "$w: EMPTY: no hold or no job-list step in the trace: nothing judged"
			[ $r -gt $rc ] && rc=$r
		done
		exit $rc ;;
	*) echo "etrace on <probe,...> [players|all] [<ring probe,...>|none] | etrace off <tag> | etrace heldcheck <tag> [host|vm|both] | etrace selftest"; exit 2 ;;
	esac ;;
wholelog)
	who=$2; how=$3; re=$4; allow=$5
	case "$who/$how" in host/has|host/none|host/only|vm/has|vm/none|vm/only) ;; *) echo "wholelog <host|vm> has|none|only <regex> [allowed]"; exit 2 ;; esac
	[ -n "$re" ] || { echo "wholelog wants a regex"; exit 2; }
	L=$(rlog "$who" | tr -d '\r')
	[ -n "$L" ] || { echo "$who: the plugin log could not be read"; exit 2; }
	hits=$(grep -E -- "$re" <<<"$L"); n=0; [ -n "$hits" ] && n=$(wc -l <<<"$hits")
	echo "$who: $n lines /$re/ in the whole plugin log ($(wc -l <<<"$L") lines, from the game's start)"
	[ -n "$hits" ] && head -3 <<<"$hits" | cut -c1-260
	case "$how" in
	has) [ "$n" -gt 0 ] ;;
	none) [ "$n" = 0 ] ;;
	only)
		[ -n "$allow" ] || { echo "wholelog only wants the allowed regex"; exit 2; }
		bad=$(grep -vE -- "$allow" <<<"$hits" | grep .)
		[ -z "$bad" ] && exit 0
		echo "$(wc -l <<<"$bad") of them not /$allow/:"; head -5 <<<"$bad" | cut -c1-260; exit 1 ;;
	esac ;;
lvlroll)
	rolls() { local s; s=$(dc "$1" 'net status'); echo "itemRolls=$(field "$s" itemRolls) itemPickLevels=$(field "$s" itemPickLevels) itemUseAllLevels=$(field "$s" itemUseAllLevels) itemDraws=$(field "$s" itemDraws)"; }
	echo "before: host $(rolls host) | vm $(rolls vm)"
	S=$(standin host)
	b0=$(dc host actors | grep -oE 'FF[0-9A-F]{6}' | sort -u)
	echo "console set-up: the host places three raiders (player.placeatme $RAIDER02 3: their gear rolled from leveled lists)"
	dc host "console player.placeatme $RAIDER02 3" >/dev/null; sleep 6
	new=$(comm -13 <(echo "$b0") <(dc host actors | grep -oE 'FF[0-9A-F]{6}' | sort -u) | grep -v "^${S:-none}$")
	echo "placed: $(echo $new)"
	sleep 4; echo "after: host $(rolls host) | vm $(rolls vm)"
	for r in $new; do dc host "console $r.disable" >/dev/null; dc host "console $r.markfordelete" >/dev/null; done
	echo "console clean-up: the raiders disabled and marked for deletion"
	[ -n "$new" ] || exit 2
	exit 0 ;;
weaponswap)
	mode=$2; case "$mode" in on|bare|off) ;; *) echo "weaponswap on|bare|off"; exit 2 ;; esac
	LASER=0009983B; CELLS=000C1897
	t=$(dc host "weapontail $mode"); echo "the host's weapontail $mode: $t"
	case "$t" in weapontail=*) ;; *) echo "no weapontail on the host's build"; exit 2 ;; esac
	S=$(standin host); [ -n "$S" ] || { echo "no stand-in of the VM's player in the host's game"; dc host "weapontail on" >/dev/null; exit 2; }
	holds() { dc host "equipped $S" | grep -q " $1 '"; }
	played() { dc host 'net status' | grep -oE '(^| )replayed=[0-9]+/' | grep -oE '[0-9]+' | head -1; }
	echo "console set-up: the VM's player is given a 10mm pistol, a laser pistol and their ammo (player.additem)"
	for it in "$GUN 1" "$AMMO 200" "$LASER 1" "$CELLS 200"; do dc vm "console player.additem $it" >/dev/null; done; sleep 2
	dc vm "draw off" >/dev/null; sleep 1.5; dc vm "equipstack $GUN 1" >/dev/null; sleep 2; dc vm "draw on" >/dev/null; sleep 3
	holds $GUN || { echo "set-up: the stand-in $S does not hold the 10mm drawn: $(dc host "equipped $S" | cut -c1-200)"; dc vm "draw off" >/dev/null; dc host "weapontail on" >/dev/null; exit 2; }
	ok=0
	for w in $LASER $GUN; do
		p0=$(played); t0=$(dc host weapontail)
		echo "the VM equips $w with its weapon out (equipstack: no holster first)"; dc vm "equipstack $w 1" >/dev/null
		i=0; while ! holds $w && [ $i -lt 20 ]; do sleep 0.5; i=$((i + 1)); done
		if holds $w; then echo "the host's stand-in $S holds $w after $((i / 2)) s"
		else echo "the host's stand-in $S does not hold $w after 10 s: $(dc host "equipped $S" | cut -c1-200)"; ok=1; fi
		dc vm focus >/dev/null; for k in 1 2 3 4 5; do dc vm "click 40" >/dev/null; sleep 0.5; done; sleep 2
		p1=$(played); t1=$(dc host weapontail)
		echo "five real clicks: the stand-in's graph took $(( ${p1:-0} - ${p0:-0} )) attacks (played ${p0:-?} -> ${p1:-?}); weapontail $t0 -> $t1"
		[ "${p1:-0}" -gt "${p0:-0}" ] || { echo "the stand-in fired nothing with $w"; ok=1; }
	done
	dc vm "draw off" >/dev/null; dc host "weapontail on" >/dev/null
	exit $ok ;;
jitter)
	mode=$2; case "$mode" in on|off) ;; *) echo "jitter off|on"; exit 2 ;; esac
	r=$(dc host "puppetdrive move $mode"); case "$r" in error*|"") echo "puppetdrive move $mode: $r"; exit 2 ;; esac
	echo "the host's puppetdrive move $mode: $(sed 's/.* move=/move=/' <<<"$r" | cut -c1-200)"
	out=$OUTD/jitter-$mode; mkdir -p "$out"
	echo "repro/standin-jitter.sh vm (the VM's player runs the course, the host watches) into $out"
	REPRO_OUT=$out bash "$RIG/repro/standin-jitter.sh" vm > "$out/stdout.txt" 2>&1
	cp -f "$out/report.txt" "$OUTD/jitter-$mode-report.txt" 2>/dev/null
	dc host puppetdrive | sed 's/.* move=/move=/' > "$OUTD/jitter-$mode-counts.txt"
	v=$(grep -oE 'REPRO: [A-Z]+ - .*' "$out/run.log" 2>/dev/null | tail -1); echo "$v"
	grep -E '^== |^stand-in as |^  (D drawn path|V drawn vertical against|drive:|engine-moved:)' "$out/report.txt" 2>/dev/null | cut -c1-300
	echo "the host's puppetdrive after: $(cut -c1-300 "$OUTD/jitter-$mode-counts.txt")"
	case "$v" in "REPRO: NO"*) exit 0 ;; "REPRO: YES"*) exit 1 ;; *) exit 2 ;; esac ;;
jittercheck)
	# standin_lines <report> <regex>: the stand-in's own lines (jitter.awk's block labelled "stand-in as ..."), "<leg>|<line>"
	standin_lines() { awk -v re="$2" '/^== / { leg = $0; sub(/^.* watches: /, "", leg); sub(/ .*$/, "", leg); cur = 0; next } /^stand-in as / { cur = 1; next } /^[^ ]/ { cur = 0 } cur && $0 ~ re { print leg "|" $0 }' "$1"; }
	OFFR=$OUTD/jitter-off-report.txt; ONR=$OUTD/jitter-on-report.txt
	[ -s "$OFFR" ] && [ -s "$ONR" ] || { echo "no jitter-off and jitter-on reports in $OUTD (run jitter off and jitter on first)"; exit 3; }
	case "$2" in
	mode)
		offm=$(standin_lines "$OFFR" '^  drive:' | grep -oE 'moved by the engine [0-9]+' | grep -oE '[0-9]+$' | awk '{ s += $1 } END { print s + 0 }')
		onm=$(standin_lines "$ONR" '^  drive:' | grep -oE 'moved by the engine [0-9]+' | grep -oE '[0-9]+$' | awk '{ s += $1 } END { print s + 0 }')
		offe=$(standin_lines "$OFFR" '^  engine-moved:' | wc -l); one=$(standin_lines "$ONR" '^  engine-moved:' | wc -l)
		echo "frames moved by the engine: move off $offm (engine-moved lines $offe), move on $onm (engine-moved lines $one)"
		[ "$offm" = 0 ] && [ "$offe" = 0 ] && [ "$onm" -gt 0 ] && [ "$one" -gt 0 ] ;;
	along)
		lines=$(standin_lines "$ONR" '^  engine-moved:')
		[ -n "$lines" ] || { echo "the on run has no engine-moved line (no frame moved by the engine)"; exit 3; }
		bad=0
		while IFS= read -r l; do
			read -r a c <<<"$(grep -oE 'a frame before: along -?[0-9.]+ across -?[0-9.]+' <<<"$l" | grep -oE -- '-?[0-9.]+' | tr '\n' ' ')"
			echo "${l%%|*}: the body's step on the ask a frame before: along $a across $c"
			awk -v a="$a" -v c="$c" 'BEGIN { if (c < 0) c = -c; exit !(a != "" && a >= 0.8 && a <= 1.2 && c <= 0.2) }' || bad=1
		done <<<"$lines"
		exit $bad ;;
	stalls)
		fl=$(field "$(cat "$OUTD/jitter-on-counts.txt")" fromLoop)
		echo "the on run's fromLoop=$fl (moves from the high actors' loop, no Actor::Update after)"
		is_int "$fl" || { echo "no fromLoop= in the on run's puppetdrive counts"; exit 3; }
		[ "$fl" = 0 ] && { echo "no move came from the loop: nothing to compare"; exit 0; }
		bad=0
		while IFS='|' read -r leg l; do
			on=$(grep -oE 'stalls [0-9.]+%' <<<"$l" | grep -oE '[0-9.]+')
			off=$(standin_lines "$OFFR" '^  D drawn path .what' | grep "^$leg|" | head -1 | grep -oE 'stalls [0-9.]+%' | grep -oE '[0-9.]+')
			echo "$leg: D stalls move on ${on:-?}%, move off ${off:-?}%"
			awk -v a="$on" -v b="$off" 'BEGIN { exit !(a != "" && b != "" && a <= b + 1) }' || bad=1
		done <<<"$(standin_lines "$ONR" '^  D drawn path .what')"
		exit $bad ;;
	*) echo "jittercheck mode|along|stalls"; exit 2 ;;
	esac ;;
stairs)
	mode=$2; case "$mode" in on|off) ;; *) echo "stairs off|on"; exit 2 ;; esac
	read -r x1 y1 x2 y2 <<<"${STAIRS_AT:--80230 89870 -80230 90260}"
	r=$(dc host "puppetdrive move $mode"); case "$r" in error*|"") echo "puppetdrive move $mode: $r"; exit 2 ;; esac
	ID=$(pid_of vm); [ -n "$ID" ] || { echo "the VM's player number not read"; exit 2; }
	cnt() { dc host puppetdrive | sed 's/.* move=/move=/'; }
	# the spot first, untraced: the ground's height at the foot and at the top, read from the VM's pos as it stands there
	echo "the VM walks to the foot of the stairs ($x1, $y1) and up to ($x2, $y2), untraced: the spot read first (real movement)"
	rwalk vm "$x1" "$y1" 60 0.8 || echo "the walk there ended: $WALKED"
	z1=$(field "$(dc vm pos)" z); p1=$(pos_of vm)
	rwalk vm "$x2" "$y2" 60 0.8 || echo "the walk up ended: $WALKED"
	z2=$(field "$(dc vm pos)" z); p2=$(pos_of vm)
	rise=$(awk -v a="$z1" -v b="$z2" 'BEGIN { if (a == "" || b == "") print ""; else printf "%d", b - a }')
	echo "the spot: foot ($p1) z $z1, top ($p2) z $z2: ${rise:-?} u"
	if ! is_int "$rise" || [ "${rise#-}" -lt 40 ]; then
		rwalk vm "$x1" "$y1" 60 0.8 >/dev/null
		echo "skipped: no stairs here: the walk from ($x1, $y1) to ($x2, $y2) rose ${rise:-?} u, under 40 (STAIRS_AT names another spot)"; exit 3
	fi
	rwalk vm "$x1" "$y1" 60 0.8 || echo "the walk back down ended: $WALKED"
	c0=$(cnt)
	echo "traced: up and down again (trace start 240 probe in both games)"
	dc host "trace start 240 probe" >/dev/null; dc vm "trace start 240 probe" >/dev/null
	rwalk vm "$x2" "$y2" 60 0.8 || echo "the walk up ended: $WALKED"
	rwalk vm "$x1" "$y1" 60 0.8 || echo "the walk down ended: $WALKED"
	trace_pair stairs-$mode; c1=$(cnt)
	ji=$(awk -f "$RIG/jitter.awk" -v who="ep$ID" -v label="stand-in as the host draws it (stairs, move $mode)" "$OUTD/stairs-$mode-host.csv" "$OUTD/stairs-$mode-vm.csv" 2>&1)
	echo "$ji" | grep -E '^  (V|drive|engine-moved)' | cut -c1-300
	m0=$(field "$c0" moved); m1=$(field "$c1" moved); a0=$(field "$c0" placedAir); a1=$(field "$c1" placedAir)
	is_int "$m0" && is_int "$m1" && is_int "$a0" && is_int "$a1" || { echo "no moved= and placedAir= in the host's puppetdrive (a build without the engine move?): $(cut -c1-200 <<<"$c1")"; exit 2; }
	dm=$((m1 - m0)); da=$((a1 - a0))
	echo "the host's puppetdrive on the stairs: moved +$dm, placedAir +$da (after: $(grep -oE 'moved=[0-9]+ .*placedStill=[0-9]+' <<<"$c1" | head -1))"
	bad=0
	grep -qF '  V drawn vertical against' <<<"$ji" || { echo "no V line (too few frames moving up or down)"; bad=1; }
	grep -F '  V drawn vertical against' <<<"$ji" | grep -q ' FAIL (bars' && { echo "the drawn height misses the V bars"; bad=1; }
	if [ "$mode" = on ]; then
		[ "$dm" -gt 0 ] || { echo "the engine moved the stand-in on no frame"; bad=1; }
		[ $(( da * 20 )) -le "$dm" ] || { echo "placedAir +$da is more than a twentieth of moved +$dm"; bad=1; }
	fi
	exit $bad ;;
swim)
	mode=$2; case "$mode" in on|off) ;; *) echo "swim off|on"; exit 2 ;; esac
	read -r wx wy sx sy <<<"${SWIM_AT:--78200 87100 -78500 88400}"
	r=$(dc host "puppetdrive move $mode"); case "$r" in error*|"") echo "puppetdrive move $mode: $r"; exit 2 ;; esac
	S=$(standin host); [ -n "$S" ] || { echo "no stand-in of the VM's player in the host's game"; exit 2; }
	swims() { local m; m=$(field "$(dc vm pos)" moveMode); [ -n "$m" ] && (( (16#$m & 0x400) != 0 )); }
	state() { field "$(dc host "ccflags $S")" state; }
	echo "the VM walks into the river at ($wx, $wy) (real movement)"
	timeout 150 bash "$RIG/walkto.sh" vm "$wx" "$wy" 1.0 80 90 2>&1 | tail -1; dc vm "pad unplug" >/dev/null
	i=0; while ! swims && [ $i -lt 8 ]; do sleep 1; i=$((i + 1)); done
	if ! swims; then
		p=$(dc vm pos)
		timeout 150 bash "$RIG/walkto.sh" vm "$sx" "$sy" 1.0 80 90 >/dev/null 2>&1; dc vm "pad unplug" >/dev/null
		echo "skipped: no water here: the VM's player at ($(field "$p" x), $(field "$p" y), z $(field "$p" z)) is not swimming (moveMode $(field "$p" moveMode), no swim bit 0400; SWIM_AT names another spot)"; exit 3
	fi
	sleep 6; echo "swimming: the host's stand-in $S controller state=$(state); $(dc host puppetdrive | grep -oE 'swimStarts=[0-9/]+ swimStops=[0-9/]+' | head -1)"
	echo "the VM swims back to the bank at ($sx, $sy) and jumps (real movement and Space)"
	timeout 150 bash "$RIG/walkto.sh" vm "$sx" "$sy" 1.0 80 90 2>&1 | tail -1; dc vm "pad unplug" >/dev/null
	dc vm focus >/dev/null; dc vm "key $VK_SPACE 80" >/dev/null; sleep 1.5; dc vm "key $VK_SPACE 80" >/dev/null; sleep 4
	st=$(state)
	echo "out of the water: the VM swims=$(swims && echo yes || echo no); the stand-in's controller state=$st (0 on the ground, 2 in the air, 5 swimming); $(dc host puppetdrive | grep -oE 'swimStarts=[0-9/]+ swimStops=[0-9/]+' | head -1)"
	[ "$st" = 0 ] ;;
heirmove)
	host_ws_open
	ITEMS="00023736:5 00023742:4"; EDGE_Y=90112
	owned=$(field "$(dc host "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)
	[ "$owned" = true ] || { echo "set-up: the host's Sanctuary made the host's (console SetOwnedByPlayer)"; dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3; }
	echo "set-up: both players 450 u south of the cell edge y=$EDGE_Y, facing north (console setpos)"
	place host $HX $((EDGE_Y - 450)) $HZ 0; place vm $((HX + 250)) $((EDGE_Y - 500)) $HZ 0; sleep 4
	out=$(dc host "wsreport place $CRATE $BENCH"); H=$(grep -o "[0-9A-F]\{8\}" <<<"$out" | head -1)
	[ -n "$H" ] || { echo "the host's crate was not placed: $out"; exit 2; }
	sleep 2; dc host "wsfinish $H $BENCH" >/dev/null; sleep 3
	wait_for 60 eval '[ -n "$(ws_copy_of vm "$H")" ]' || { echo "the VM made no copy of the host's crate $H in 60 s"; dc host "wsscrap $H" >/dev/null; exit 2; }
	V=$(ws_copy_of vm "$H"); ri=$(dc host "refinfo $H")
	hx=$(field "$ri" x); hy=$(field "$ri" y); hz=$(field "$ri" z); rz=$(field "$ri" rz)
	echo "the host's crate $H at ($hx, $hy, $hz) cell $(field "$ri" cell); the VM's copy $V cell $(field "$(dc vm "refinfo $V")" cell)"
	rwalk vm "${hx%.*}" "${hy%.*}" 120 0.8 || true; echo "the VM walks to it: $WALKED"
	echo "console set-up: the VM's player given the stash (player.additem); put in with the menu's transfer (dev storage put)"
	for it in $ITEMS; do dc vm "console player.additem ${it%%:*} ${it##*:}" >/dev/null; done; sleep 2
	for it in $ITEMS; do echo "  put ${it%%:*}: $(dc vm "storage put $V ${it%%:*} ${it##*:}" | cut -c1-120)"; sleep 1; done
	sleep 8
	cnt() { local id=${1%%:*}; echo "$id pockets=$(dc vm "count 00000014 $id" | grep -oE '[0-9]+$') vmbox=$(dc vm "count $2 $id" | grep -oE '[0-9]+$') hostbox=$(dc host "count $H $id" | grep -oE '[0-9]+$')"; }
	before=""; for it in $ITEMS; do before+="$(cnt "$it" "$V")"$'\n'; done; echo "before the move:"; echo -n "$before"
	ny=$((EDGE_Y + 300))
	echo "the host moves its crate over the edge to (${hx%.*}, $ny) (dev wsmove: the host's own move, no grab)"
	echo "  $(dc host "wsmove $H ${hx%.*} $ny $hz ${rz:-0}" | cut -c1-200)"
	V2=""; for t in $(seq 1 30); do V2=$(ws_copy_of vm "$H"); [ -n "$V2" ] && [ "$V2" != "$V" ] && break; sleep 1; done
	ri=$(dc host "refinfo $H"); echo "the host's crate now at ($(field "$ri" x), $(field "$ri" y)) cell $(field "$ri" cell); the VM's copy now ${V2:-none} ($(dc vm "refinfo ${V2:-0}" | grep -oE 'cell=[0-9A-F]+|deleted=[a-z]+' | tr '\n' ' ')); the old copy $V: $(dc vm "refinfo $V" | grep -oE 'deleted=[a-z]+|disabled=[a-z]+' | tr '\n' ' ')"
	sleep 6
	bad=0
	if [ -z "$V2" ] || [ "$V2" = "$V" ]; then echo "the VM's copy was not made again past the edge (still $V): the heir path not reached"; bad=2; fi
	after=""; for it in $ITEMS; do after+="$(cnt "$it" "${V2:-$V}")"$'\n'; done; echo "after the move:"; echo -n "$after"
	if [ "$bad" = 0 ]; then
		while read -r id p vb hb; do
			read -r _ p2 vb2 hb2 <<<"$(grep "^$id " <<<"$after")"
			[ "$p" = "$p2" ] || { echo "$id: the VM's pockets changed (${p#*=} -> ${p2#*=})"; bad=1; }
			[ "$vb" = "$vb2" ] || { echo "$id: the VM's copy holds ${vb2#*=}, the old one held ${vb#*=}"; bad=1; }
			[ "$hb" = "$hb2" ] || { echo "$id: the host's crate holds ${hb2#*=}, before ${hb#*=}"; bad=1; }
		done <<<"$(grep . <<<"$before")"
	fi
	echo "clean-up: the host scraps its crate; what it held comes to the VM's pockets and is taken out by console (removeitem)"
	dc host "wsscrap $H" >/dev/null; sleep 6
	for it in $ITEMS; do c=$(dc vm "count 00000014 ${it%%:*}" | grep -oE '[0-9]+$'); [ "${c:-0}" -gt 0 ] && dc vm "console player.removeitem ${it%%:*} $c" >/dev/null; done
	exit $bad ;;
realgrab)
	host_ws_open
	ITEMS="00004822:1 0009983B:1 00023736:5"; EDGE_Y=90112; bad=0
	owned=$(field "$(dc host "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)
	[ "$owned" = true ] || { echo "set-up: the host's Sanctuary made the host's (console SetOwnedByPlayer)"; dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3; }
	echo "set-up: both players 450 u south of the cell edge y=$EDGE_Y, facing north (console setpos); the host's crate placed ahead of it (wsreport place, wsfinish)"
	place host $HX $((EDGE_Y - 450)) $HZ 0; place vm $((HX + 250)) $((EDGE_Y - 500)) $HZ 0; sleep 4
	out=$(dc host "wsreport place $CRATE $BENCH"); H=$(grep -o "[0-9A-F]\{8\}" <<<"$out" | head -1)
	[ -n "$H" ] || { echo "the host's crate was not placed: $out"; exit 2; }
	sleep 2; dc host "wsfinish $H $BENCH" >/dev/null; sleep 3
	wait_for 60 eval '[ -n "$(ws_copy_of vm "$H")" ]' || { echo "the VM made no copy of the host's crate $H in 60 s"; dc host "wsscrap $H" >/dev/null; exit 2; }
	V=$(ws_copy_of vm "$H"); ri=$(dc host "refinfo $H"); hx=$(field "$ri" x); hy=$(field "$ri" y)
	echo "the host's crate $H at ($hx, $hy) cell $(field "$ri" cell); the VM's copy $V cell $(field "$(dc vm "refinfo $V")" cell)"
	rwalk vm "${hx%.*}" "${hy%.*}" 120 0.8 || true; echo "the VM walks to it: $WALKED"
	declare -A P0=(); for it in $ITEMS; do P0[${it%%:*}]=$(dc vm "count 00000014 ${it%%:*}" | grep -oE '[0-9]+$'); done
	echo "console set-up: the VM's player given $ITEMS (player.additem); put in with the menu's transfer (dev storage put)"
	for it in $ITEMS; do dc vm "console player.additem ${it%%:*} ${it##*:}" >/dev/null; done; sleep 2
	for it in $ITEMS; do echo "  put ${it%%:*}: $(dc vm "storage put $V ${it%%:*} ${it##*:}" | cut -c1-120)"; sleep 1; done
	sleep 8
	# sums <copy>: per item, the VM's pockets, its copy, and the two together
	sums() { local it id p c; for it in $ITEMS; do id=${it%%:*}; p=$(dc vm "count 00000014 $id" | grep -oE '[0-9]+$'); c=$(dc vm "count $1 $id" | grep -oE '[0-9]+$'); echo "$id ${p:-0} ${c:-0} $(( ${p:-0} + ${c:-0} ))"; done; }
	S0=$(sums "$V"); echo "before (item pockets copy sum):"; sed 's/^/  /' <<<"$S0"
	# The host's crate holds the stacks shared with it (shared contents): those are the host's piece's, never the VM's, so the
	# scrap brings the VM only what the host's crate does not hold (the design: the share stays with the host's crate or bench).
	declare -A SH=(); for it in $ITEMS; do SH[${it%%:*}]=$(dc host "count $H ${it%%:*}" | grep -oE '[0-9]+$'); done
	echo "the host's crate's share:$(for it in $ITEMS; do printf ' %s=%s' "${it%%:*}" "${SH[${it%%:*}]:-0}"; done)"
	grab_to() {   # grab_to <y>: the host picks its crate up in workshop mode with a real E, walks it to y, drops it with a real E
		GY0=$(field "$(dc host "refinfo $H")" y)
		dc host "workshop enter $BENCH" >/dev/null; sleep 4
		menu_open host MessageBoxMenu && { dc host focus >/dev/null; sleep 0.3; dc host "key 0x0D 80" >/dev/null; sleep 1.5; }
		dc host "turnto $H 300 aim" >/dev/null; sleep 1
		dc host "workshop select $H" >/dev/null; sleep 0.5
		dc host focus >/dev/null; rkey host "$VK_E" 100; sleep 1.5
		rwalk host $HX "$1" 60 0.5 || true; echo "  the host walks to y=$1 holding it: $WALKED"
		local k w held; for k in 1 2 3 4; do
			w=$(dc host workshop); held=$(field "$w" held)
			[ "$k" = 1 ] && echo "  holding: held=$held canPlace=$(field "$w" canPlace) placeStatus=$(field "$w" placeStatus)"
			[ -n "$held" ] && [ "$held" != 00000000 ] || { [ "$k" = 1 ] && echo "  the host holds nothing: the pick-up E did not take"; break; }
			[ "$(field "$w" canPlace)" = true ] || { echo "  can't place here (placeStatus=$(field "$w" placeStatus)): 40 u further"; rwalk host $HX $(( $1 + 40 * k * ( $1 > ${GY0%.*} ? 1 : -1 ) )) 30 0.4 || true; }
			sleep 0.5; dc host focus >/dev/null; rkey host "$VK_E" 150; sleep 2
			w=$(dc host workshop); echo "  the drop's real E #$k: held=$(field "$w" held) canPlace=$(field "$w" canPlace)"
			[ "$(field "$w" held)" = 00000000 ] && break
		done
		dc host "workshop exit" >/dev/null; sleep 3
		menu_open host MessageBoxMenu && { dc host focus >/dev/null; sleep 0.3; dc host "key 0x0D 80" >/dev/null; sleep 1.5; dc host "workshop exit" >/dev/null; sleep 3; }
		ri=$(dc host "refinfo $H"); GY=$(field "$ri" y); echo "  the host's crate now at ($(field "$ri" x), $GY) cell $(field "$ri" cell)"
	}
	# moved <old copy> <label>: the VM's copy made again, holding the stash; pockets as before; sums the same
	moved() {
		local n="" t S1 id p c s p0 c0 s0
		for t in $(seq 1 30); do n=$(ws_copy_of vm "$H"); [ -n "$n" ] && [ "$n" != "$1" ] && break; sleep 1; done
		sleep 6; n=$(ws_copy_of vm "$H")
		echo "$2: the VM's copy now ${n:-none} (was $1)"
		if [ -z "$n" ] || [ "$n" = "$1" ]; then echo "$2: the VM's copy was not made again: the heir path not reached"; return 2; fi
		S1=$(sums "$n"); sed 's/^/  /' <<<"$S1"
		while read -r id p0 c0 s0; do read -r _ p c s <<<"$(grep "^$id " <<<"$S1")"
			[ "$p" = "$p0" ] || { echo "$2: $id in the VM's pockets $p0 -> $p (the stash went to the pockets)"; bad=1; }
			[ "$c" = "$c0" ] || { echo "$2: $id in the VM's copy $c0 -> $c"; bad=1; }
		done <<<"$S0"
		NEWCOPY=$n
	}
	h0=$(field "$(dc vm 'net status')" handedOn); r0=$(field "$(dc vm 'net status')" rescued)
	echo "1. the host carries its crate 300 u over the edge (set-up: dev workshop enter and workshop select; the pick-up, walk and drop real)"
	grab_to $((EDGE_Y + 40))
	[ "${GY%.*}" -gt "$EDGE_Y" ] 2>/dev/null || { echo "the crate did not cross the edge (y=$GY): the grab or the walk failed, nothing tested"; dc host "wsscrap $H" >/dev/null; exit 2; }
	moved "$V" "over the edge"; rc=$?; [ $rc = 2 ] && { dc host "wsscrap $H" >/dev/null; exit 2; }
	V2=$NEWCOPY
	echo "2. the host carries it back south of the edge"
	grab_to $((EDGE_Y - 260))
	if [ "${GY%.*}" -lt "$EDGE_Y" ] 2>/dev/null; then moved "$V2" "back over the edge"; V3=${NEWCOPY:-$V2}; else echo "the crate did not come back over the edge (y=$GY): step 2 not tested"; V3=$V2; fi
	h1=$(field "$(dc vm 'net status')" handedOn); r1=$(field "$(dc vm 'net status')" rescued)
	echo "the VM's handedOn $h0 -> $h1, rescued $r0 -> $r1"
	[ "${h1:-0}" -gt "${h0:-0}" ] || { echo "handedOn did not grow"; bad=1; }
	[ "${r1:-0}" = "${r0:-0}" ] || { echo "rescued grew: a stash went to the pockets"; bad=1; }
	echo "3. the host scraps its crate (dev wsscrap: the game's own scrap); the VM's own stash comes to its pockets exactly once, the share never"
	dc host "wsscrap $H" >/dev/null; sleep 8
	for it in $ITEMS; do id=${it%%:*}; c=$(dc vm "count 00000014 $id" | grep -oE '[0-9]+$'); own=$(( ${it##*:} - ${SH[$id]:-0} )); [ $own -lt 0 ] && own=0; want=$(( ${P0[$id]:-0} + own ))
		echo "  $id: pockets $c, want $want (put ${it##*:}, the host's share ${SH[$id]:-0})"; [ "${c:-0}" = "$want" ] || { bad=1; [ "${c:-0}" -gt "$want" ] && echo "  $id: $(( ${c:-0} - want )) more than the VM's own: the share reached the pockets, or a stack doubled"; }
		[ "${c:-0}" -gt "${P0[$id]:-0}" ] && dc vm "console player.removeitem $id $(( c - ${P0[$id]:-0} ))" >/dev/null; done
	echo "clean-up: what the scrap brought taken back out of the VM's pockets (console removeitem)"
	exit $bad ;;
freshwire)
	host_ws_open
	GEN=00030386; WLIGHT=000D38D4
	bud() { dc host "wsres av $BENCH" | grep -oE "(^|; )$1\[[^]]*\]=[^;]*" | head -1 | sed 's/^[^=]*=//' | grep -oE '[0-9]+' | head -1; }
	wires() { local s a b; s=$(dc host wsmode); a=$(field "$s" wiresOffUncounted); b=$(field "$s" wiresCountedAtRemoval); echo "$(field "$s" wiresMade) $(( ${a:-0} + ${b:-0} ))"; }
	owned=$(field "$(dc host "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)
	[ "$owned" = true ] || { echo "set-up: the host's Sanctuary made the host's (console SetOwnedByPlayer)"; dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3; }
	dc vm "wsmode host" >/dev/null
	echo "set-up: the host to the start spot, the VM 250 u behind it (console setpos); the host builds a generator ahead (wsreport place, wsfinish)"
	place host $HX $HY $HZ 45; place vm $((HX - 200)) $((HY - 150)) $HZ 45; sleep 4
	out=$(dc host "wsreport place $GEN $BENCH"); G=$(grep -o "[0-9A-F]\{8\}" <<<"$out" | head -1)
	[ -n "$G" ] || { echo "the generator was not placed: $out"; exit 2; }
	sleep 2; dc host "wsfinish $G $BENCH" >/dev/null; sleep 4
	t0=$(bud triangles); d0=$(bud draws)
	echo "set-up: the host turns (console setangle z 135) and builds a construction light (wsreport place, wsfinish)"
	dc host "console player.setangle z 135" >/dev/null; sleep 1
	out=$(dc host "wsreport place $WLIGHT $BENCH"); L=$(grep -o "[0-9A-F]\{8\}" <<<"$out" | head -1)
	[ -n "$L" ] || { echo "the light was not placed: $out"; dc host "wsscrap $G" >/dev/null; exit 2; }
	sleep 2; dc host "wsfinish $L $BENCH" >/dev/null; sleep 3
	wait_for 30 eval '[ -n "$(ws_copy_of vm "$G")" ] && [ -n "$(ws_copy_of vm "$L")" ]' || { echo "the VM has no copies of $G and $L"; dc host "wsscrap $L" >/dev/null; dc host "wsscrap $G" >/dev/null; exit 2; }
	VG=$(ws_copy_of vm "$G"); VL=$(ws_copy_of vm "$L")
	echo "the host's generator $G and light $L; the VM's copies $VG and $VL; budget before the light: triangles=$t0 draws=$d0, with it: triangles=$(bud triangles) draws=$(bud draws)"
	read -r m0 n0 <<<"$(wires)"
	echo "the host holds its friends' requests (wsmode hold); the VM asks the wire and the light's scrap"
	dc host "wsmode hold" >/dev/null
	echo "  wire: $(dc vm "wswire $VG $VL" | cut -c1-160)"; sleep 2
	echo "  scrap: $(dc vm "wsscrap $VL" | cut -c1-160)"; sleep 2
	echo "the host serves both (wsmode serve)"; dc host "wsmode serve" >/dev/null; sleep 15
	read -r m1 n1 <<<"$(wires)"; t1=$(bud triangles); d1=$(bud draws)
	echo "wiresMade $m0 -> $m1; wiresOffUncounted+wiresCountedAtRemoval $n0 -> $n1; budget triangles $t0 -> $t1, draws $d0 -> $d1"
	echo "the light $L in the host's game: $(dc host "refinfo $L" | grep -oE 'deleted=[a-z]+|disabled=[a-z]+' | tr '\n' ' ')"
	echo "clean-up: the host scraps what is left (wsscrap)"
	[ "$(field "$(dc host "refinfo $L")" deleted)" = false ] && dc host "wsscrap $L" >/dev/null
	dc host "wsscrap $G" >/dev/null; sleep 3
	[ "$t1" = "$t0" ] && [ "$d1" = "$d0" ] || { echo "the budget drifted"; exit 1; }
	[ "${m1:-0}" -gt "${m0:-0}" ] && [ "${n1:-0}" -gt "${n0:-0}" ] && exit 0
	echo "the wire was not taken off before it was counted (made: $((${m1:-0} - ${m0:-0}))): the window was missed, nothing tested"; exit 3 ;;
scrapall)
	host_ws_open
	GEN=00030386
	alive() { local ri; ri=$(dc "$1" "refinfo $2"); [ "$(field "$ri" deleted)" = false ] && [ "$(field "$ri" disabled)" = false ]; }
	owned=$(field "$(dc host "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)
	[ "$owned" = true ] || { echo "set-up: the host's Sanctuary made the host's (console SetOwnedByPlayer)"; dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3; }
	echo "set-up: the host to the start spot, the VM 250 u behind it (console setpos); the host builds a generator ahead (wsreport place, wsfinish)"
	place host $HX $HY $HZ 45; place vm $((HX - 200)) $((HY - 150)) $HZ 45; sleep 4
	out=$(dc host "wsreport place $GEN $BENCH"); G=$(grep -o "[0-9A-F]\{8\}" <<<"$out" | head -1)
	[ -n "$G" ] || { echo "the generator was not placed: $out"; exit 2; }
	sleep 2; dc host "wsfinish $G $BENCH" >/dev/null; sleep 3
	wait_for 30 eval '[ -n "$(ws_copy_of vm "$G")" ]' || { echo "the VM has no copy of $G"; dc host "wsscrap $G" >/dev/null; exit 2; }
	VG=$(ws_copy_of vm "$G"); r0=$(field "$(dc vm wsmode)" scrapAllRefused)
	echo "the host's generator $G, the VM's copy $VG; the VM's scrapAllRefused=$r0; the VM's console runs ScrapAll"
	echo "  console: $(dc vm 'console ScrapAll' | cut -c1-160)"; sleep 6
	r1=$(field "$(dc vm wsmode)" scrapAllRefused)
	bad=0
	[ "${r1:-0}" -gt "${r0:-0}" ] || { echo "the VM's scrapAllRefused did not rise ($r0 -> $r1)"; bad=1; }
	alive host "$G" && echo "the host's generator stands" || { echo "the host's generator $G is gone: $(dc host "refinfo $G" | cut -c1-160)"; bad=1; }
	alive vm "$VG" && echo "the VM's copy stands" || { echo "the VM's copy $VG is gone: $(dc vm "refinfo $VG" | cut -c1-160)"; bad=1; }
	echo "clean-up: the host scraps its generator (wsscrap)"; dc host "wsscrap $G" >/dev/null; sleep 3
	exit $bad ;;
gearshadow)
	who=$2; case "$who" in host|vm) ;; *) echo "gearshadow <host|vm>"; exit 2 ;; esac
	FX="FXVault111ExitIdleLookUpInElevatorArmor FX1stPersonGroggyWakeArmor"   # the two FX armors the class differs on by design
	# esm_id <editorId>: the ARMO record's form ID in the host's Fallout4.esm (read only): its EDID subrecord's offset, the record
	# header 24 bytes before it (type at +0, form ID at +12, little-endian). Fallout4.esm is load index 00 in every game
	esm_id() {
		local f="$HOST_GAME/Data/Fallout4.esm" p
		p=$(LC_ALL=C grep -obUaP "EDID.\\x00$1\\x00" "$f" 2>/dev/null | head -1 | cut -d: -f1); is_int "$p" || return 1
		[ "$(dd if="$f" bs=1 skip=$((p - 24)) count=4 2>/dev/null)" = ARMO ] || return 1
		od -An -tx4 -j $((p - 12)) -N4 "$f" | tr -d ' \n' | tr a-f A-F
	}
	ids=""
	for e in $FX; do
		id=$(get "FX_$e")
		if [ -z "$id" ]; then
			id=$(dc "$who" "forms 29 $e" | grep -oE "[0-9A-F]{8}:$e:" | head -1 | cut -c1-8); how="$who's dev forms 29"
			[ -n "$id" ] || { id=$(esm_id "$e"); how="Fallout4.esm on the host's disk (the game keeps no editor ID for it)"; }
			[ -n "$id" ] || { echo "$e: no form found (dev forms 29, Fallout4.esm)"; exit 2; }
			put "FX_$e" "$id"
		else how="kept from an earlier read"; fi
		echo "$e = $id ($how)"; ids="$ids|$id"
	done
	L=$(rlog "$who" | tr -d '\r'); [ -n "$L" ] || { echo "$who: the plugin log could not be read"; exit 2; }
	hits=$(grep -E 'GearClass: [a-z ]+ differs: ' <<<"$L"); n=0; [ -n "$hits" ] && n=$(wc -l <<<"$hits")
	bad=$(grep -vE "the class (${ids#|}) " <<<"$hits" | grep .)
	echo "$who: $n GearClass disagreement lines in the whole plugin log; $( [ -n "$bad" ] && wc -l <<<"$bad" || echo 0) of other forms"
	[ -n "$hits" ] && head -4 <<<"$hits" | cut -c1-240
	rc=0
	[ -n "$bad" ] && { echo "not the FX armors:"; head -5 <<<"$bad" | cut -c1-240; rc=1; }
	grep -q 'GearClass: 200 disagreements logged this session' <<<"$L" && { echo "the 200-line cap was reached"; rc=1; }
	exit $rc ;;
*) exit 2 ;;
esac
