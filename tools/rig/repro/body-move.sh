#!/bin/bash
# body-move.sh [steps...]: a body moved in one game lies in the same place in the other (GitHub #661, a Nexus report on 0.23.2:
# "a pot moved by hand shows for the friend, a dead settler dragged with the grab key does not: each player sees the body where
# their own game left it"). Loose objects are shared by MovedObjects, which refuses actors; nothing after the death's fall moves a
# corpse in the other game today: a drag by hand, a grenade, a walk through it.
# Set-up (console, said where it happens): both games at BODY_CELL (CorvegaAssemblyPlant01 unless set; coc when not there), god mode
# on both players, the host armed with a pistol and rounds (additem). Two NPCs of the world (never a game-made FF reference) that the
# host's game runs and the VM's mirrors, nearest the host first (NPC_REFS="<ref> <ref>" names them), killed by the host's injected
# gunfire (turnto aim, real clicks; console kill, said, when 40 s of shots do not); 15 s for the fall and its rest; both games must
# then have each corpse within 96 units of the other's, else VOID. Everything after that is real input: walks with the pad, the
# grab with a real E held, a real grenade throw.
# Steps (default all, in this order; each says YES/NO/VOID, the run's verdict is YES if any step is YES):
#   host          the host walks to corpse A, holds E (grab), walks DRAG (300) units with the pad in 3 hops, lets go; 10 s on the
#                 VM's copy is compared with the host's corpse. Live: after each hop (E still held) the VM's copy's distance from the
#                 host's body: YES over 150, NO within 64.
#   vm            the same with the VM's player dragging and the host's copy compared.
#   both          both players hold E on corpse A at once and walk opposite ways: on main each game drags its own; the fix keeps
#                 the first grab (the second player lets go) and both games end with one place.
#   knock-grenade the host stands about 600 units from corpses A and B and throws a real frag grenade at them (equipped by console;
#                 an injected one, console placeatme of the frag's explosion at A, said, when no throw went off); 10 s on each
#                 corpse is compared.
#   knock-walk-host / knock-walk-vm  that player walks (the pad) straight through corpse A; 10 s on it is compared.
#   saveload      the host drags corpse A; the VM saves and loads that save in the session (console save and load, said); compared.
#   rejoin        the VM leaves the session (net leave); the host drags corpse A; the VM joins again (the Steam join link); 20 s on,
#                 compared.
#   settler       SETTLER_REF (a recruited settler the host's game made: a spawn, with another form id in the VM's game) killed and
#                 dragged as in `host`; skipped without SETTLER_REF.
#   re            with the dev `bodies` probes in both builds: the reverse engineering the fix needs (the RE list of the plan),
#                 run on corpse A in the host's game (it moves the corpse by dev commands: announced, never a verdict).
# A step's verdict: the mover's game moved the body MOVED units (a drag must reach 200, a knock 40, else VOID); GAP is the distance
# between the two games' bodies after it settled. NO when GAP <= 32; YES when GAP > min(150, 3/4 of MOVED), or when the other
# game's copy moved less than a quarter of MOVED (main today: it does not move at all); otherwise MID, counted as YES (the fix
# aims at 32). With the `bodies` probes present (PR builds), each body's place is its first bone body (`bodies probe`), the grab is
# dumped (`bodies grab`) and knocks are watched (`bodies watch`); without, the reference's place and 3D (`refinfo`).
cd "$(dirname "${BASH_SOURCE[0]}")" || exit 2
. ./lib.sh
run_cap 3600
STEPS=${*:-host vm both knock-grenade knock-walk-host knock-walk-vm saveload rejoin settler re}
BODY_CELL=${BODY_CELL:-CorvegaAssemblyPlant01}
DRAG=${DRAG:-300}; HOLD_MS=${HOLD_MS:-24000}
PISTOL=00004822; AMMO=0001F276; GRENADE_ITEM=000EEBED; FRAG_BLAST=000E574F; GRENADE_KEY=${GRENADE_KEY:-0x12}
SAVE=${SAVE:-f4mp_repro_body_move}
need_session
HOSTID=$(grep -oE 'joinlobby/377160/\$lobby/[0-9]+' "$STAGE/rig.sh" 2>/dev/null | grep -oE '[0-9]+$' | head -1)
say "body-move: steps $STEPS; out $REPRO_OUT"
RESULTS=""
result() { RESULTS="$RESULTS $1:$2"; say "RESULT $1: $2 - $3"; }

# ---- reading bodies ---------------------------------------------------------------------------------------------------------------
PROBES=0
dc host "bodies probe 00000014" | grep -q 'ref=00000014' && dc vm "bodies probe 00000014" | grep -q 'ref=00000014' && PROBES=1
say "set-up: the dev bodies probes are $([ $PROBES = 1 ] && echo "in both builds: places are the first bone body's" || echo "not in these builds: places are refinfo's")"
# corpse_at <who> <ref>: "x y z" of the body in that game, or empty
corpse_at() {
	local r a
	if [ $PROBES = 1 ]; then
		a=$(dc "$1" "bodies probe $2" | grep -oE ' at=\([-0-9.]+,[-0-9.]+,[-0-9.]+\)' | head -1 | grep -oE '[-0-9.]+,[-0-9.]+,[-0-9.]+' | tr ',' ' ')
		[ -n "$a" ] && { echo "$a"; return; }
	fi
	r=$(dc "$1" "refinfo $2")
	if [ -n "$(field "$r" 3dx)" ]; then echo "$(field "$r" 3dx) $(field "$r" 3dy) $(field "$r" 3dz)"; elif [ -n "$(field "$r" x)" ]; then echo "$(field "$r" x) $(field "$r" y) $(field "$r" z)"; fi
}
dist3() { awk -v a="$1" -v b="$2" 'BEGIN{n=split(a,p," "); m=split(b,q," "); if (n<3 || m<3) {print ""; exit} printf "%d", sqrt((q[1]-p[1])^2+(q[2]-p[2])^2+(q[3]-p[3])^2)}'; }
dead_in() { [ "$(field "$(dc "$1" "refinfo $2")" dead)" = true ]; }
held_by() { field "$(dc "$1" 'objects grab')" grabbed; }
# point_from <from "x y"> <through "x y"> <dist>: the point dist units beyond `through` on the line from `from`
point_from() { awk -v a="$1" -v b="$2" -v d="$3" 'BEGIN{split(a,p," "); split(b,q," "); dx=q[1]-p[1]; dy=q[2]-p[2]; l=sqrt(dx*dx+dy*dy); if (l<1) {dx=1; dy=0; l=1} printf "%d %d", q[1]+dx/l*d, q[2]+dy/l*d}'; }
# judge <label> <moved> <gap> <otherMoved> <minMoved>
judge() {
	local label=$1 moved=$2 gap=$3 om=$4 min=$5 thr
	{ is_int "$moved" && is_int "$gap" && is_int "$om"; } || { result "$label" VOID "a place could not be read (moved='$moved' gap='$gap' otherMoved='$om')"; return; }
	[ "$moved" -ge "$min" ] || { result "$label" VOID "the mover's game moved the body $moved units (under $min): nothing was moved"; return; }
	thr=$((moved * 3 / 4)); [ "$thr" -gt 150 ] && thr=150
	if [ "$gap" -le 32 ]; then result "$label" NO "the body lies $gap units apart in the two games (moved $moved; the other game's copy moved $om)"
	elif [ "$gap" -gt "$thr" ] || [ "$om" -lt $((moved / 4)) ]; then result "$label" YES "the body lies $gap units apart in the two games (moved $moved in the mover's game; the other game's copy moved $om)"
	else result "$label" MID "the body lies $gap units apart (moved $moved, the other game's copy moved $om): neither the bug's 150 nor the fix's 32"; fi
}
# settle_compare <label> <mover> <ref in mover's game> <ref in the other game> <mover's start "x y z"> <other's start> <minMoved>
settle_compare() {
	local label=$1 w=$2 rw=$3 ro=$4 sw=$5 so=$6 min=$7 o ew eo
	o=$(other_game "$w")
	sleep 10
	ew=$(corpse_at "$w" "$rw"); eo=$(corpse_at "$o" "$ro")
	say "$label: after 10 s: $w's body at '$ew' (from '$sw'), $o's copy at '$eo' (from '$so')"
	judge "$label" "$(dist3 "$sw" "$ew")" "$(dist3 "$ew" "$eo")" "$(dist3 "$so" "$eo")" "$min"
}

# ---- set-up: the scene, two corpses -------------------------------------------------------------------------------------------
for w in host vm; do
	case "$(dc $w status | grep -oE "location=[0-9A-F]+ '[^']*'")" in *"${BODY_PLACE:-Corvega}"*) ;; *) say "set-up: $w console coc $BODY_CELL"; dc $w focus >/dev/null; dc $w "console coc $BODY_CELL" >/dev/null;; esac
done
sleep 8; wait_ingame host 60 && wait_ingame vm 60 || verdict VOID "a game did not come back from coc $BODY_CELL"
wait_for 60 eval 'dc vm "net status" | grep -q status=joined' || verdict VOID "the VM left the session at the cell's load"
say "set-up: god mode on both players, the host armed (console additem and equipitem: pistol $PISTOL, rounds)"
dc host "god on" >/dev/null; dc vm "god on" >/dev/null
on_end dc host "god off"; on_end dc vm "god off"
[ $PROBES = 1 ] && for w in host vm; do on_end dc $w "bodies drive stop"; on_end dc $w "bodies watch stop"; done   # a run ended mid-probe leaves no drive or watch going
dc host "console player.additem $PISTOL 1" >/dev/null; dc host "console player.additem $AMMO 300" >/dev/null; dc host "console player.equipitem $PISTOL" >/dev/null; sleep 2; dc host "draw on" >/dev/null; sleep 1
owned_here() { [ "$(field "$(dc host "mirror $1")" owned)" = true ]; }
mirrored() { local m; m=$(dc vm "mirror $1"); [ "$(field "$m" mirror)" = true ] && [ "$(field "$m" loaded)" = true ]; }
candidates() {
	local p a r; p=$(pos_of host)
	dc host 'actors 3000' | tr ';' '\n' | grep 'dead=false' | grep -oE "[0-9A-F]{8} '" | cut -c1-8 | grep -v '^FF' | while read -r a; do
		r=$(dc host "refinfo $a"); echo "$(dist_xy "$p" "$(field "$r" x) $(field "$r" y)") $a"
	done | sort -n | awk '{print $2}'
}
# shoot_dead <ref>: the host turns to it and clicks until it is dead (40 s); then console kill, said. 0 = dead in the host's game
shoot_dead() {
	local end=$((SECONDS + 40)) shots=0
	while [ $SECONDS -lt $end ] && ! dead_in host "$1"; do
		dc host "turnto $1 250 aim" | grep -q 'inPick=false' && { rwalk host "$1" 500 0.8; }
		dc host focus >/dev/null; sleep 0.3; dc host 'click 80' >/dev/null; shots=$((shots + 1)); sleep 0.6
	done
	if dead_in host "$1"; then say "set-up: $1 killed by the host's injected gunfire ($shots clicks)"; return 0; fi
	say "set-up: $1 not dead after $shots clicks: console $1.kill"; dc host "console $1.kill" >/dev/null; sleep 2; dead_in host "$1"
}
CORPSES=""
for a in ${NPC_REFS:-$(candidates)}; do
	[ "$(wc -w <<<"$CORPSES")" -ge 2 ] && break
	owned_here "$a" && mirrored "$a" || { [ -n "$NPC_REFS" ] && say "set-up: $a is not run by the host and mirrored by the VM: skipped"; continue; }
	shoot_dead "$a" && CORPSES="$CORPSES $a"
done
read -r A B <<<"$CORPSES"
[ -n "$A" ] || verdict VOID "no NPC the host's game runs and the VM's mirrors near the host at $BODY_CELL (NPC_REFS=<refs> to name some)"
dead_both() { dead_in host "$1" && dead_in vm "$1"; }
for c in $A $B; do wait_for 30 dead_both "$c" || verdict VOID "$c is not dead in both games ($(dc vm "refinfo $c" | cut -c1-120))"; done
say "set-up: 15 s for the fall and its rest"; sleep 15
for c in $A $B; do
	g=$(dist3 "$(corpse_at host "$c")" "$(corpse_at vm "$c")")
	say "set-up: corpse $c: host '$(corpse_at host "$c")', VM '$(corpse_at vm "$c")': $g units apart"
	is_int "$g" && [ "$g" -le 96 ] || verdict VOID "corpse $c lies ${g:-?} units apart in the two games before anything moved it (the death's place, not this bug)"
	[ $PROBES = 1 ] && say "set-up: VM's copy of $c (killed by the session's console kill): $(dc vm "bodies probe $c" | cut -c1-600)"
done
say "set-up: corpse A=$A${B:+, corpse B=$B}"

# ---- drag: <who> <ref in that game> <ref in the other game> <label> [live] -----------------------------------------------------
drag() {
	local w=$1 rw=$2 ro=$3 label=$4 live=$5 o sw so t0 h i to here gap lmax=0 lsome=0 left
	o=$(other_game "$w")
	rwalk "$w" "$rw" 90 0.6 || say "$label: the walk to $rw ended short ($WALKED)"
	dc "$w" "turnto $rw 300 aim" >/dev/null; sleep 0.8
	sw=$(corpse_at "$w" "$rw"); so=$(corpse_at "$o" "$ro")
	say "$label: $w holds E (a real key, $HOLD_MS ms) on $rw"
	dc "$w" focus >/dev/null; sleep 0.3; t0=$SECONDS; dc "$w" "key 45 $HOLD_MS" >/dev/null
	sleep 1.5
	h=$(held_by "$w")
	if [ "$h" != "$rw" ]; then
		left=$((HOLD_MS / 1000 - (SECONDS - t0) + 1)); [ "$left" -gt 0 ] && sleep "$left"
		result "$label" VOID "$w's E did not grab $rw (objects grab: '$h')"; return 1
	fi
	[ $PROBES = 1 ] && say "$label: $w's grab: $(dc "$w" 'bodies grab' | cut -c1-900)"
	to=$(point_from "$(pos_of "$o")" "$(pos_of "$w")" "$DRAG")
	say "$label: $w walks (the pad) $DRAG units to $to holding the body, in 3 hops"
	for i in 1 2 3; do
		here=$(pos_of "$w")
		# shellcheck disable=SC2046
		rwalk "$w" $(awk -v a="$here" -v b="$to" -v i=$i 'BEGIN{split(a,p," "); split(b,q," "); f=1/(4-i); printf "%d %d", p[1]+(q[1]-p[1])*f, p[2]+(q[2]-p[2])*f}') 40 0.6
		if [ -n "$live" ]; then
			gap=$(dist3 "$(corpse_at "$w" "$rw")" "$(corpse_at "$o" "$ro")")
			say "$label: live, hop $i: $o's copy is ${gap:-?} units from $w's held body (held: $(held_by "$w"))"
			is_int "$gap" && { lsome=1; [ "$gap" -gt "$lmax" ] && lmax=$gap; }
		fi
	done
	left=$((HOLD_MS / 1000 - (SECONDS - t0) + 1))
	[ "$left" -gt 0 ] && { say "$label: $left s until E comes up"; sleep "$left"; } || say "$label: E came up before the walk ended (HOLD_MS=$HOLD_MS)"
	if [ -n "$live" ]; then
		if [ $lsome = 0 ]; then result "$label-live" VOID "no live distance read"
		elif [ "$lmax" -gt 150 ]; then result "$label-live" YES "while $w dragged it, $o's copy lagged up to $lmax units"
		elif [ "$lmax" -le 64 ]; then result "$label-live" NO "while $w dragged it, $o's copy followed within $lmax units"
		else result "$label-live" MID "while $w dragged it, $o's copy lagged up to $lmax units (between 64 and 150)"; fi
	fi
	settle_compare "$label" "$w" "$rw" "$ro" "$sw" "$so" 200
}

# ---- knocks -----------------------------------------------------------------------------------------------------------------------
watch_start() { [ $PROBES = 1 ] && for w in host vm; do say "$1: $w: $(dc $w "bodies watch 2500 ${2:-15}" | cut -c1-300)"; done; }
watch_said() { [ $PROBES = 1 ] && for w in host vm; do dc $w "bodies watch stop" >/dev/null; say "$1: $w's watch: $(rsince $w "$1" | grep 'BodyProbes: watch ended' | tail -1 | cut -c1-1500)"; done; }
knock_grenade() {
	local label=knock-grenade d sa sb sav sbv said c
	[ -n "$B" ] || { result $label VOID "only one corpse"; return; }
	d=$(dist_xy "$(pos_of host)" "$(corpse_at host "$A" | cut -d' ' -f1-2)")
	if ! is_int "$d" || [ "$d" -lt 500 ]; then step_aside host "$A" $((650 - ${d:-0})); else rwalk host "$A" 650 0.8; fi
	sa=$(corpse_at host "$A"); sb=$(corpse_at host "$B"); sav=$(corpse_at vm "$A"); sbv=$(corpse_at vm "$B")
	say "$label: set-up: a frag grenade in the host's hand (console additem and equipitem $GRENADE_ITEM)"
	dc host "console player.additem $GRENADE_ITEM 3" >/dev/null; dc host "console player.equipitem $GRENADE_ITEM" >/dev/null; sleep 3
	rmark host "$label"; rmark vm "$label"; watch_start "$label" 15
	dc host "turnto $A 300 aim 80" >/dev/null; sleep 0.6
	say "$label: the host throws (a real key $GRENADE_KEY) at $A and $B from $(dist_xy "$(pos_of host)" "$(cut -d' ' -f1-2 <<<"$sa")") units"
	rkey host "$GRENADE_KEY" 400; sleep 7
	said=$(rsince host "$label" | grep -cE "WeaponFire: our explosion [0-9A-F]+ \($FRAG_BLAST\)")
	if [ "${said:-0}" -eq 0 ]; then
		say "$label: no throw went off in the host's game: an injected one (console $A.placeatme $FRAG_BLAST)"
		dc host "console $A.placeatme $FRAG_BLAST" >/dev/null; sleep 4
	fi
	sleep 10; watch_said "$label"
	for c in A B; do
		local r=${!c} s0 s1; [ $c = A ] && { s0=$sa; s1=$sav; } || { s0=$sb; s1=$sbv; }
		local ew eo; ew=$(corpse_at host "$r"); eo=$(corpse_at vm "$r")
		say "$label: corpse $r: host '$s0' -> '$ew', VM '$s1' -> '$eo'"
		judge "$label-$r" "$(dist3 "$s0" "$ew")" "$(dist3 "$ew" "$eo")" "$(dist3 "$s1" "$eo")" 40
	done
}
knock_walk() {
	local w=$1 label=knock-walk-$1 o sw so cw start end
	o=$(other_game "$w")
	cw=$(corpse_at "$w" "$A" | cut -d' ' -f1-2)
	[ -n "$cw" ] || { result "$label" VOID "corpse $A not read in $w's game"; return; }
	start=$(point_from "$(pos_of "$w")" "$cw" -250)
	# shellcheck disable=SC2086
	rwalk "$w" $start 60 0.6
	start=$(pos_of "$w"); end=$(point_from "$start" "$cw" 250)
	sw=$(corpse_at "$w" "$A"); so=$(corpse_at "$o" "$A")
	rmark host "$label"; rmark vm "$label"; watch_start "$label" 12
	say "$label: $w walks (the pad) from $start through corpse $A to $end"
	# shellcheck disable=SC2086
	rwalk "$w" $end 40 0.8 || say "$label: the walk ended short ($WALKED)"
	watch_said "$label"
	settle_compare "$label" "$w" "$A" "$A" "$sw" "$so" 40
}

_rejoin_vm() {
	local lobby; lobby=$(field "$(dc host "net status")" lobby)
	[ -n "$HOSTID" ] && [ -n "$lobby" ] || return 1
	vmssh "& C:\F4MP\in-vm-run.ps1 -Name \"F4MP-Join-\$(Get-Date -Format HHmmss)\" -Exe 'C:\Program Files (x86)\Steam\steam.exe' -Arguments 'steam://joinlobby/377160/$lobby/$HOSTID'" >/dev/null
	wait_for 90 eval 'dc vm "net status" | grep -q status=joined'
}

# ---- the reverse engineering the fix needs (dev probes; host's game, corpse A) ----------------------------------------------------
re_steps() {
	local c=$A p x y z
	[ $PROBES = 1 ] || { result re VOID "the bodies probes are not in these builds"; return; }
	say "re: (dev probes, announced: they move corpse $c in the host's game by dev commands; no verdict)"
	say "re: item 4, a corpse that fell here: $(dc host "bodies probe $c Spine2" | cut -c1-2500)"
	say "re: item 5a, every bone body moved 40 up: $(dc host "bodies move $c 0 0 40 a")"; sleep 2
	say "re: 2 s on: $(dc host "bodies probe $c" | cut -c1-900); refinfo: $(dc host "refinfo $c" | cut -c1-200)"
	say "re: item 5a with a turn, 60 along x and a quarter turn: $(dc host "bodies move $c 60 0 10 a 90")"; sleep 2
	say "re: 2 s on: $(dc host "bodies probe $c" | cut -c1-900)"
	say "re: item 5b, console setpos 80 along y: $(dc host "bodies move $c 0 80 0 b")"; sleep 2
	say "re: 2 s on: $(dc host "bodies probe $c" | cut -c1-900); refinfo: $(dc host "refinfo $c" | cut -c1-200)"
	rmark host re
	say "re: PR 5's drive, a bone at a set velocity (300 up, 30 frames): $(dc host "bodies drive $c Spine2 vel 0 0 300 30" | cut -c1-1200)"; sleep 2
	say "re: its frames: $(rsince host re | grep -E 'BodyProbes: drive' | tail -4 | cut -c1-400 | paste -sd'|' -)"
	read -r x y z <<<"$(corpse_at host "$c")"
	rmark host re2
	if ! is_int "${x%.*}" || ! is_int "${y%.*}" || ! is_int "${z%.*}"; then say "re: the drive towards a point is left out: corpse $c's place was not read ('$x $y $z')"; else
	say "re: PR 5's drive towards a point 150 along x, 40 up (the receiver's steer, 120 frames): $(dc host "bodies drive $c Spine2 to ${x%.*}.0 $((${y%.*} + 150)).0 $((${z%.*} + 40)).0 120" | cut -c1-600)"; sleep 4
	say "re: its end: $(rsince host re2 | grep -E 'BodyProbes: drive .* ended' | tail -1 | cut -c1-600)"; fi
	say "re: item 1-3, the grab: the host holds E on $c, the spring dumped, then the engine's let-go"
	rwalk host "$c" 90 0.6; dc host "turnto $c 300 aim" >/dev/null; sleep 0.6; dc host focus >/dev/null; dc host "key 45 9000" >/dev/null; sleep 1.5
	say "re: objects grab: $(dc host 'objects grab'); bodies grab: $(dc host 'bodies grab' | cut -c1-2500)"
	sleep 1; say "re: bodies letgo: $(dc host 'bodies letgo')"; sleep 8
	say "re: item 6 (a living actor ragdolled or bleeding out) is not run here: see the rig steps file"
	result re INFO "probes read (see the run's log)"
}

for st in $STEPS; do
	need_session
	case "$st" in
	host) drag host "$A" "$A" host live ;;
	vm) drag vm "$A" "$A" vm live ;;
	both)
		sw=$(corpse_at host "$A"); so=$(corpse_at vm "$A")
		say "both: both players walk to $A and hold E at once"
		( rwalk host "$A" 90 0.6 ) & rwalk vm "$A" 90 0.6; wait
		for w in host vm; do dc $w "turnto $A 300 aim" >/dev/null; dc $w focus >/dev/null; done; sleep 0.8
		dc host "key 45 $((HOLD_MS / 2))" >/dev/null; dc vm "key 45 $((HOLD_MS / 2))" >/dev/null; t0=$SECONDS; sleep 1.5
		say "both: holds: host '$(held_by host)', VM '$(held_by vm)'"
		th=$(point_from "$(pos_of vm)" "$(pos_of host)" 250); tv=$(point_from "$(pos_of host)" "$(pos_of vm)" 250)
		# shellcheck disable=SC2086
		( rwalk host $th 40 0.6 ) & rwalk vm $tv 40 0.6; wait
		say "both: after the walks: host holds '$(held_by host)', VM '$(held_by vm)'"
		left=$((HOLD_MS / 2000 - (SECONDS - t0) + 1)); [ "$left" -gt 0 ] && sleep "$left"
		sleep 10; eh=$(corpse_at host "$A"); ev=$(corpse_at vm "$A"); g=$(dist3 "$eh" "$ev")
		say "both: host's body '$sw' -> '$eh', VM's '$so' -> '$ev': $g apart"
		if ! is_int "$g"; then result both VOID "a place could not be read"
		elif [ "$g" -le 32 ]; then result both NO "one place in both games ($g apart)"
		elif [ "$g" -gt 150 ]; then result both YES "each game kept its own drag ($g apart)"
		else result both MID "$g apart"; fi ;;
	knock-grenade) knock_grenade ;;
	knock-walk-host) knock_walk host ;;
	knock-walk-vm) knock_walk vm ;;
	saveload)
		drag host "$A" "$A" saveload-drag || continue
		say "saveload: the VM saves and loads that save in the session (console save $SAVE, console load $SAVE)"
		dc vm focus >/dev/null; dc vm "console save $SAVE" >/dev/null; sleep 8; wait_ingame vm 30
		dc vm "console load $SAVE" >/dev/null; sleep 20; wait_ingame vm 90 || { result saveload VOID "the VM did not come back from the load"; continue; }
		wait_for 90 eval 'dc vm "net status" | grep -q status=joined' || { result saveload VOID "the VM is not in the session after its load"; continue; }
		sleep 10; eh=$(corpse_at host "$A"); ev=$(corpse_at vm "$A"); g=$(dist3 "$eh" "$ev")
		[ $PROBES = 1 ] && say "saveload: item 4, the VM's copy loaded from its save: $(dc vm "bodies probe $A" | cut -c1-1500)"
		if [ $PROBES = 1 ] && dc vm "bodies probe $A" | grep -q 'ragdollData bones='; then
			say "saveload: item 5c on the VM's loaded copy (dev, announced): $(dc vm "bodies move $A 0 0 30 c")"; sleep 1
			say "saveload: $(dc vm "bodies enable $A")"; sleep 2; say "saveload: 2 s on: $(dc vm "bodies probe $A" | cut -c1-900)"
			ev=$(corpse_at vm "$A"); say "saveload: (the VM's copy was moved 30 up by the probe: the comparison below is from before it)"
		fi
		if ! is_int "$g"; then result saveload VOID "a place could not be read"
		elif [ "$g" -le 32 ]; then result saveload NO "after the VM's load the body lies $g apart"
		else result saveload YES "after the VM's load the body lies $g apart"; fi ;;
	rejoin)
		[ -n "$HOSTID" ] || { result rejoin VOID "the host's Steam id for the join link is not in \$STAGE/rig.sh"; continue; }
		so=$(corpse_at vm "$A")
		say "rejoin: the VM leaves the session (net leave)"; dc vm "net leave" >/dev/null; sleep 6
		rwalk host "$A" 90 0.6; dc host "turnto $A 300 aim" >/dev/null; sleep 0.8; sw=$(corpse_at host "$A")
		dc host focus >/dev/null; dc host "key 45 14000" >/dev/null; t0=$SECONDS; sleep 1.5
		[ "$(held_by host)" = "$A" ] || say "rejoin: the host's E did not grab $A"
		# shellcheck disable=SC2046
		rwalk host $(point_from "$(cut -d' ' -f1-2 <<<"$so")" "$(pos_of host)" "$DRAG") 40 0.6
		left=$((14 - (SECONDS - t0) + 1)); [ "$left" -gt 0 ] && sleep "$left"; sleep 5
		say "rejoin: the VM joins again (the Steam join link)"
		_rejoin_vm || { result rejoin VOID "the VM did not join again"; continue; }
		sleep 20; eh=$(corpse_at host "$A"); ev=$(corpse_at vm "$A")
		say "rejoin: host's body '$sw' -> '$eh'; VM's copy '$so' -> '$ev'"
		judge rejoin "$(dist3 "$sw" "$eh")" "$(dist3 "$eh" "$ev")" "$(dist3 "$so" "$ev")" 200 ;;
	settler)
		[ -n "$SETTLER_REF" ] || { result settler VOID "skipped: SETTLER_REF (a recruited settler at this scene) not given"; continue; }
		r=$(dc host "refinfo $SETTLER_REF"); sx=$(field "$r" x); sy=$(field "$r" y)
		cv=$(dc vm "enemies like any ${sx%.*} ${sy%.*} 300" | grep -oE '[0-9A-F]{8}' | head -1)
		[ -n "$cv" ] || { result settler VOID "the VM's copy of $SETTLER_REF was not found at ${sx%.*} ${sy%.*}"; continue; }
		say "settler: the host's $SETTLER_REF is $cv in the VM's game"
		shoot_dead "$SETTLER_REF" || { result settler VOID "$SETTLER_REF did not die"; continue; }
		wait_for 30 dead_in vm "$cv" || { result settler VOID "the VM's copy $cv did not die"; continue; }
		sleep 15
		drag host "$SETTLER_REF" "$cv" settler live ;;
	re) re_steps ;;
	*) say "unknown step '$st'" ;;
	esac
done

rkeep host body-move; rkeep vm body-move
say "results:$RESULTS"
grep -qE ':(YES|MID)( |$)' <<<"$RESULTS " && verdict YES "a body moved in one game lies elsewhere in the other:$(tr ' ' '\n' <<<"$RESULTS" | grep -E ':(YES|MID)$' | paste -sd' ' -)"
grep -qE ':NO( |$)' <<<"$RESULTS " && ! grep -qE ':VOID( |$)' <<<"$(tr ' ' '\n' <<<"$RESULTS" | grep -v '^re:')" && verdict NO "every step's body lies in one place in both games"
grep -qE ':NO( |$)' <<<"$RESULTS " && verdict NO "the steps that ran found one place in both games (some VOID:$(tr ' ' '\n' <<<"$RESULTS" | grep ':VOID$' | paste -sd' ' -))"
verdict VOID "no step could be run:$RESULTS"
