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
# An unknown command prints this header and touches no game (lib.sh, sourced below, turns the games' autosaves off)
case "$1" in menuscrap|rejoin|free|deadsave|deadtravel|home|outpa|perks|limb|detect|detectcmp|veil|mine|jumps|rim|heightcmp|takeover|loadsave|bosboard|ridewatch|unboard|nukajob|nukastop|nukawalk) ;; *) awk 'NR > 1 && !/^#/ { exit } NR > 1' "${BASH_SOURCE[0]}"; exit 2 ;; esac
cd "$(dirname "${BASH_SOURCE[0]}")/../repro" || exit 2
REPRO_NAME=batch-$1
. ./lib.sh
BENCH=000250FE; CRATE=002381BA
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
	bash "$RIG/walkto.sh" vm "$cx" "$cy" 1.0 300 150 > "$OUTD/nukawalk-vm.txt" 2>&1 &
	echo "host: $(bash "$RIG/walkto.sh" host "$cx" "$cy" 1.0 300 150 2>&1 | tail -1)"
	wait; dc host "pad unplug" >/dev/null; dc vm "pad unplug" >/dev/null; echo "vm: $(tail -1 "$OUTD/nukawalk-vm.txt")"
	for t in $(seq 1 20); do done11 host "$Q" && done11 vm "$QV" && break; sleep 3; done
	echo "stage 11: host $(done11 host "$Q" && echo done || echo 'not done'), vm $(done11 vm "$QV" && echo done || echo 'not done')"
	done11 host "$Q" && done11 vm "$QV" ;;
*) exit 2 ;;
esac
