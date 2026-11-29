#!/bin/bash
# body-move.sh [steps...]: a body moved in one game lies in the same place in the other (GitHub #661, a Nexus report on 0.23.2:
# "a pot moved by hand shows for the friend, a dead settler dragged with the grab key does not: each player sees the body where
# their own game left it"). Loose objects are shared by MovedObjects, which refuses actors; nothing after the death's fall moves a
# corpse in the other game today: a drag by hand, a grenade, a walk through it.
# Set-up (console, said where it happens): the host's game goes to BODY_CELL (CorvegaAssemblyPlant01 unless set; coc when not
# there) before the VM's, so the host's game loads the cell's NPCs first and runs them; when the VM's game runs them anyway (it got
# there first), the VM leaves the session (net leave), the host's game takes them, and the VM joins again (the Steam join link), or
# VOID. God mode on both players, the host armed with a pistol and rounds (additem). Two humanoid NPCs of the world (the human
# skeleton with physics bodies on its bones: raiders, never a turret, a robot or a creature; never a game-made FF reference) that
# the host's game runs and the VM's mirrors: corpse A the nearest the host, corpse B the nearest A (so both fall near each other;
# NPC_REFS="<ref> <ref>" names them: 0007BD0B 0007BD0E at Corvega worked on 2026-11-28), killed by the host's injected gunfire
# (turnto aim, real clicks; console kill, said, when 40 s of shots do not); 15 s for the fall and its rest; both games must then
# have each corpse within 96 units of the other's, else VOID. Then the host walks to the bodies and the VM, when it is further
# than 600 units from them, comes to the host by the mod's own teleport key (a real F7 hold; scene placement, said: on 2026-11-28 a
# walk from the cell's door ended at a wall 1331 units off). Everything after that is real input: walks with the pad, the grab with
# a real E held, a real grenade throw.
# Steps (default all, in this order; each says YES/NO/VOID, the run's verdict is YES if any step is YES):
#   host          the host walks to corpse A, holds E (grab), walks DRAG (300) units with the pad in 3 hops, lets go; 10 s on the
#                 VM's copy is compared with the host's corpse. Live: after each hop (E still held) the VM's copy's distance from the
#                 host's body: YES over 150, NO within 64.
#   vm            the same with the VM's player dragging and the host's copy compared.
#   both          both players hold E on corpse A at once and walk opposite ways: on main each game drags its own; the fix keeps
#                 the first grab (the second player lets go) and both games end with one place.
#   knock-grenade the host throws a real frag grenade (equipped by console) at corpses A and B: one between them, thrown from
#                 THROW_FROM (600) units across the line between the bodies, when they lie within PAIR_ONE (300) of each other,
#                 else one at each (an injected one, console placeatme of the frag's explosion at the corpse, said, when no throw
#                 went off); 10 s on each corpse is compared.
#   knock-walk-host / knock-walk-vm  that player walks (the pad, at a run) straight through corpse A, from KW_RUN (250) units on
#                 one side to as far on the other; sides are tried until a walk starts at its spot and gets past the corpse's
#                 middle (VOID when none does); 10 s on it is compared.
#   saveload      the host drags corpse A; the VM saves and loads that save in the session (console save and load, said); compared.
#   rejoin        the VM leaves the session (net leave); the host drags corpse A; the VM joins again (the Steam join link); 20 s on,
#                 compared.
#   settler       SETTLER_REF (a recruited settler the host's game made: a spawn, with another form id in the VM's game) killed and
#                 dragged as in `host`; skipped without SETTLER_REF.
#   re            with the dev `bodies` probes in both builds: the reverse engineering the fix needs (the RE list of the plan),
#                 run on corpse A in the host's game (it moves the corpse by dev commands: announced, never a verdict).
# The grab (every step that drags): Fallout 4 grabs a corpse when E is held with the crosshair on it from within the activate
# pick's reach (fActivatePickLength: 180 units from the eye in 1.11.240); a tap would open its loot instead. So the player walks
# to the body's own place (its 3D, not the reference's, which stays where it died: the run of 11-28 walked to a corpse by a desk
# and stopped 201 units off), then to spots STAND (70) units round it, nearest first, until the crosshair names it (turnto aim
# at its 3D's middle, a little off it, then its spine and pelvis bones; standing, then crouched by dev `sneak`, as the rig's sneak
# steps); then E goes down (dev `key 45 <ms>`: a real key held in the game's window, as the power armor exit's held E) and the
# player must hold the corpse within 3 s (`objects grab`). Each failure is a VOID that says why: the walks' nearest approach, what
# the crosshair named and from how far, the key not sent, the loot opened, something else grabbed, the grab lost on a hop.
# A step's verdict: the mover's game moved the body MOVED units (a drag must reach 200, a knock 40, else VOID); GAP is the distance
# between the two games' bodies after it settled. NO when GAP <= 32; YES when GAP > min(150, 3/4 of MOVED), or when the other
# game's copy moved less than a quarter of MOVED (main today: it does not move at all); otherwise MID, counted as YES (the fix
# aims at 32). With the `bodies` probes present (PR builds), each body's place is its first bone body (`bodies probe`), the grab is
# dumped (`bodies grab`) and knocks are watched (`bodies watch`); without, the reference's 3D (`refinfo`).
cd "$(dirname "${BASH_SOURCE[0]}")" || exit 2
. ./lib.sh
run_cap 3600
STEPS=${*:-host vm both knock-grenade knock-walk-host knock-walk-vm saveload rejoin settler re}
BODY_CELL=${BODY_CELL:-CorvegaAssemblyPlant01}
DRAG=${DRAG:-300}; HOLD_MS=${HOLD_MS:-24000}
REACH=${REACH:-170}            # the eye's distance to an aim point the activate pick reaches (fActivatePickLength 180, 1.11.240)
STAND=${STAND:-70}             # how far from a corpse the approach's spots are
PAIR_ONE=${PAIR_ONE:-300}      # corpses this near each other take one grenade between them; further apart, one each
THROW_FROM=${THROW_FROM:-600}  # how far from its aim the host throws (11-28: from 579 units the blast went off 160 from the aim)
KW_RUN=${KW_RUN:-250}          # a walk through a corpse starts and ends this far from it
PISTOL=00004822; AMMO=0001F276; GRENADE_ITEM=000EEBED; FRAG_BLAST=000E574F; GRENADE_KEY=${GRENADE_KEY:-0x12}; VK_F7=0x76
SAVE=${SAVE:-f4mp_repro_body_move}
need_session
HOSTID=$(grep -oE 'joinlobby/377160/\$lobby/[0-9]+' "$STAGE/rig.sh" 2>/dev/null | grep -oE '[0-9]+$' | head -1)
say "body-move: steps $STEPS; out $REPRO_OUT"
RESULTS=""; JUDGE_WHY=""; GRAB_T0=""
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
xy() { cut -d' ' -f1-2 <<<"$1"; }
dist3() { awk -v a="$1" -v b="$2" 'BEGIN{n=split(a,p," "); m=split(b,q," "); if (n<3 || m<3) {print ""; exit} printf "%d", sqrt((q[1]-p[1])^2+(q[2]-p[2])^2+(q[3]-p[3])^2)}'; }
dead_in() { [ "$(field "$(dc "$1" "refinfo $2")" dead)" = true ]; }
held_by() { field "$(dc "$1" 'objects grab')" grabbed; }
holds() { [ "$(held_by "$1")" = "$2" ]; }
# point_from <from "x y"> <through "x y"> <dist>: the point dist units beyond `through` on the line from `from`
point_from() { awk -v a="$1" -v b="$2" -v d="$3" 'BEGIN{split(a,p," "); split(b,q," "); dx=q[1]-p[1]; dy=q[2]-p[2]; l=sqrt(dx*dx+dy*dy); if (l<1) {dx=1; dy=0; l=1} printf "%d %d", q[1]+dx/l*d, q[2]+dy/l*d}'; }
# toward <from "x y"> <to "x y"> <dist>: the point dist units from `from` towards `to` (past it when dist is longer)
toward() { awk -v a="$1" -v b="$2" -v d="$3" 'BEGIN{split(a,p," "); split(b,q," "); dx=q[1]-p[1]; dy=q[2]-p[2]; l=sqrt(dx*dx+dy*dy); if (l<1) {dx=1; dy=0; l=1} printf "%d %d", p[1]+dx/l*d, p[2]+dy/l*d}'; }
# around <centre "x y"> <dist> <from "x y">: 8 points dist units round the centre (every 45 degrees), the nearest `from` first, one a line
around() { awk -v c="$1" -v d="$2" -v f="$3" 'BEGIN{split(c,p," "); split(f,q," "); for (i=0;i<8;i++) {a=i*3.14159265/4; x=p[1]+cos(a)*d; y=p[2]+sin(a)*d; printf "%d %d %d\n", (x-q[1])^2+(y-q[2])^2, x, y}}' | sort -n | awk '{print $2" "$3}'; }
# past <start "x y"> <corpse "x y"> <now "x y">: how far the walk from start towards the corpse got beyond the corpse's middle
# (negative: short of it), along that line
past() { awk -v s="$1" -v c="$2" -v p="$3" 'BEGIN{split(s,a," "); split(c,b," "); split(p,q," "); dx=b[1]-a[1]; dy=b[2]-a[2]; l=sqrt(dx*dx+dy*dy); if (l<1) l=1; printf "%d", ((q[1]-a[1])*dx+(q[2]-a[2])*dy)/l - l}'; }
# side_for <eye "x y"> <aimed "x y"> <wanted "x y">: turnto's side (units to the right of the eye's line to the aimed point) that
# moves the aim point across to the wanted one
side_for() { awk -v e="$1" -v a="$2" -v w="$3" 'BEGIN{split(e,p," "); split(a,q," "); split(w,r," "); fx=q[1]-p[1]; fy=q[2]-p[2]; l=sqrt(fx*fx+fy*fy); if (l<1) l=1; printf "%d", ((r[1]-q[1])*fy-(r[2]-q[2])*fx)/l}'; }
# name_of <who> <ref>: the actor's name as that game's `actors` lists it ('' when it is not listed)
name_of() { dc "$1" 'actors 3000' | tr ';' '\n' | grep -oE "$2 '[^']*'" | head -1 | sed -E "s/^[0-9A-F]{8} '//; s/'\$//"; }
# humanoid <ref>: in the host's game its 3D has the human skeleton (Pelvis, SPINE2 and Head bones) and physics bodies on it, and its
# name is no machine's: a raider or a settler that falls as a ragdoll (on 2026-11-28 the default pick took a turret)
humanoid() {
	local n; n=$(dc host "nodes $1")
	grep -qiE "'[^']*pelvis'" <<<"$n" && grep -qiE "'[^']*spine2'" <<<"$n" && grep -qiE "'[^']*head'" <<<"$n" && grep -qE ' body b[0-9]+' <<<"$n" &&
		! grep -qiE 'turret|robot|protectron|eyebot|assaultron|sentry|handy|gutsy|mister|codsworth' <<<"$(name_of host "$1")"
}
# judge <label> <moved> <gap> <otherMoved> <minMoved>
judge() {
	local label=$1 moved=$2 gap=$3 om=$4 min=$5 thr
	{ is_int "$moved" && is_int "$gap" && is_int "$om"; } || { result "$label" VOID "a place could not be read (moved='$moved' gap='$gap' otherMoved='$om')"; return; }
	[ "$moved" -ge "$min" ] || { result "$label" VOID "the mover's game moved the body $moved units (under $min): nothing was moved${JUDGE_WHY:+ ($JUDGE_WHY)}"; return; }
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

_rejoin_vm() {
	local lobby; lobby=$(field "$(dc host "net status")" lobby)
	[ -n "$HOSTID" ] && [ -n "$lobby" ] || return 1
	vmssh "& C:\F4MP\in-vm-run.ps1 -Name \"F4MP-Join-\$(Get-Date -Format HHmmss)\" -Exe 'C:\Program Files (x86)\Steam\steam.exe' -Arguments 'steam://joinlobby/377160/$lobby/$HOSTID'" >/dev/null
	wait_for 90 eval 'dc vm "net status" | grep -q status=joined'
}

# ---- set-up: the scene, run by the host's game -----------------------------------------------------------------------------------
# The first game to load a cell runs its NPCs. On 2026-11-28 both games coc'd at once and the VM's loaded first, so the VM's game
# ran every raider: the host's game goes first and has 10 s with the cell before the VM's comes.
in_place() { case "$(dc "$1" status | grep -oE "location=[0-9A-F]+ '[^']*'")" in *"${BODY_PLACE:-Corvega}"*) return 0 ;; esac; return 1; }
for w in host vm; do
	in_place $w && continue
	say "set-up: $w console coc $BODY_CELL"; dc $w focus >/dev/null; dc $w "console coc $BODY_CELL" >/dev/null
	sleep 8; wait_ingame $w 60 || verdict VOID "$w's game did not come back from coc $BODY_CELL"
	[ $w = host ] && sleep 10
done
wait_for 60 eval 'dc vm "net status" | grep -q status=joined' || verdict VOID "the VM left the session at the cell's load"
owned_here() { [ "$(field "$(dc host "mirror $1")" owned)" = true ]; }
vm_runs() { [ "$(field "$(dc vm "mirror $1")" owned)" = true ]; }
mirrored() { local m; m=$(dc vm "mirror $1"); [ "$(field "$m" mirror)" = true ] && [ "$(field "$m" loaded)" = true ]; }
count_of() { local f=$1 a n=0; shift; for a in "$@"; do "$f" "$a" && n=$((n + 1)); done; echo $n; }
# candidates: the living humanoid NPCs of the world near the host, nearest first
candidates() {
	local p a r; p=$(pos_of host)
	dc host 'actors 3000' | tr ';' '\n' | grep 'dead=false' | grep -oE "[0-9A-F]{8} '" | cut -c1-8 | grep -v '^FF' | while read -r a; do
		humanoid "$a" </dev/null || continue
		r=$(dc host "refinfo $a" </dev/null); echo "$(dist_xy "$p" "$(field "$r" x) $(field "$r" y)") $a"
	done | sort -n | awk '{print $2}'
}
if [ -n "$NPC_REFS" ]; then
	LIST=""; for a in $NPC_REFS; do if humanoid "$a"; then LIST="$LIST $a"; else say "set-up: $a (NPC_REFS) is no humanoid NPC with a ragdoll here (nodes: no Pelvis, SPINE2 and Head with bodies, or a machine's name): skipped"; fi; done
else LIST=$(candidates); fi
# shellcheck disable=SC2086
set -- $LIST
[ $# -gt 0 ] || verdict VOID "no living humanoid NPC (the human skeleton with its bone bodies: a raider) near the host at $BODY_CELL (NPC_REFS=<refs> names some)"
NH=$(count_of owned_here "$@"); NV=$(count_of vm_runs "$@")
say "set-up: $# humanoid NPCs here ($(echo $LIST | cut -c1-120)): the host's game runs $NH, the VM's $NV"
if [ "$NH" -lt 2 ] && [ "$NV" -gt 0 ]; then
	[ -n "$HOSTID" ] || verdict VOID "the VM's game runs $NV of the NPCs here, and the host's Steam id for the join link is not in \$STAGE/rig.sh to hand them over"
	say "set-up: the VM's game runs them (it loaded the cell first): the VM leaves the session (net leave), so the host's game takes them, and joins again (the Steam join link)"
	dc vm "net leave" >/dev/null
	_host_took() { [ "$(count_of owned_here "$@")" -ge 2 ]; }
	wait_for 30 _host_took "$@" || say "set-up: 30 s after the VM left, the host's game runs $(count_of owned_here "$@") of them"
	_rejoin_vm || verdict VOID "the VM did not join again after it handed the NPCs over (net leave)"
	sleep 10
	NH=$(count_of owned_here "$@"); NV=$(count_of vm_runs "$@")
	say "set-up: after the VM's rejoin the host's game runs $NH, the VM's $NV"
	[ "$NH" -ge 1 ] || verdict VOID "the VM's game still runs the NPCs here after it left and joined again (host $NH, VM $NV)"
fi
say "set-up: god mode on both players, the host armed (console additem and equipitem: pistol $PISTOL, rounds)"
dc host "god on" >/dev/null; dc vm "god on" >/dev/null
on_end dc host "god off"; on_end dc vm "god off"; on_end dc host "sneak off"; on_end dc vm "sneak off"
[ $PROBES = 1 ] && for w in host vm; do on_end dc $w "bodies drive stop"; on_end dc $w "bodies watch stop"; done   # a run ended mid-probe leaves no drive or watch going
dc host "console player.additem $PISTOL 1" >/dev/null; dc host "console player.additem $AMMO 300" >/dev/null; dc host "console player.equipitem $PISTOL" >/dev/null; sleep 2; dc host "draw on" >/dev/null; sleep 1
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
eligible() {
	owned_here "$1" && mirrored "$1" && ! dead_in host "$1" && return 0
	[ -n "$NPC_REFS" ] && say "set-up: $1 is not run by the host and mirrored by the VM (or dead): skipped"
	return 1
}
A=""; for a in "$@"; do eligible "$a" && { A=$a; break; }; done
[ -n "$A" ] || verdict VOID "no humanoid NPC the host's game runs and the VM's mirrors near the host at $BODY_CELL (NPC_REFS=<refs> to name some)"
# B: the one nearest A, so the two bodies fall near each other (one grenade between them)
PA=$(dc host "refinfo $A"); PA="$(field "$PA" x) $(field "$PA" y)"
B=$(for a in "$@"; do [ "$a" = "$A" ] && continue; r=$(dc host "refinfo $a"); echo "$(dist_xy "$PA" "$(field "$r" x) $(field "$r" y)") $a"; done | sort -n | awk '{print $2}' |
	while read -r a; do eligible "$a" </dev/null >&2 && { echo "$a"; break; }; done)
say "set-up: corpse A will be $A (nearest the host)${B:+, B $B ($(dist_xy "$PA" "$(field "$(dc host "refinfo $B")" x) $(field "$(dc host "refinfo $B")" y)") units from A)}"
shoot_dead "$A" || verdict VOID "$A did not die"
[ -n "$B" ] && { shoot_dead "$B" || { say "set-up: $B did not die: one corpse"; B=""; }; }
dead_both() { dead_in host "$1" && dead_in vm "$1"; }
for c in $A $B; do wait_for 30 dead_both "$c" || verdict VOID "$c is not dead in both games ($(dc vm "refinfo $c" | cut -c1-120))"; done
say "set-up: 15 s for the fall and its rest"; sleep 15
for c in $A $B; do
	g=$(dist3 "$(corpse_at host "$c")" "$(corpse_at vm "$c")")
	say "set-up: corpse $c: host '$(corpse_at host "$c")', VM '$(corpse_at vm "$c")': $g units apart"
	is_int "$g" && [ "$g" -le 96 ] || verdict VOID "corpse $c lies ${g:-?} units apart in the two games before anything moved it (the death's place, not this bug)"
	[ $PROBES = 1 ] && say "set-up: VM's copy of $c (killed by the session's console kill): $(dc vm "bodies probe $c" | cut -c1-600)"
done
say "set-up: corpse A=$A${B:+, corpse B=$B ($(dist_xy "$(xy "$(corpse_at host "$A")")" "$(xy "$(corpse_at host "$B")")") units apart)}"
# Both players by the bodies: the host walks there; the VM, when further than 600 units, comes by the mod's teleport key
# shellcheck disable=SC2046
rwalk host $(xy "$(corpse_at host "$A")") 250 0.8 || say "set-up: the host's walk to the bodies ended short ($WALKED)"
d=$(dist_xy "$(pos_of vm)" "$(xy "$(corpse_at vm "$A")")")
if ! is_int "$d" || [ "$d" -gt 600 ]; then
	say "set-up: the VM is ${d:-?} units from corpse $A: it comes to the host by the mod's teleport key (a real F7 hold; scene placement, not a tested move)"
	rmark vm tp; rkey vm $VK_F7 1500; sleep 10; wait_ingame vm 60; sleep 2
	d=$(dist_xy "$(pos_of vm)" "$(xy "$(corpse_at vm "$A")")")
	say "set-up: the VM is now ${d:-?} units from corpse $A ($(rsince vm tp | grep -oE 'Party: .*teleport.*' | tail -1 | cut -c1-160))"
	# it landed by the host, on the line the host's drag goes back along: 200 units aside of it (at right angles to the bodies)
	aside=$(awk -v a="$(pos_of vm)" -v c="$(xy "$(corpse_at vm "$A")")" 'BEGIN{split(a,p," "); split(c,q," "); dx=q[1]-p[1]; dy=q[2]-p[2]; l=sqrt(dx*dx+dy*dy); if (l<1) {dx=1; l=1} printf "%d %d", p[1]-dy/l*200, p[2]+dx/l*200}')
	# shellcheck disable=SC2086
	rwalk vm $aside 60 0.6 || say "set-up: the VM's step aside ended short ($WALKED)"
fi

# ---- the grab -------------------------------------------------------------------------------------------------------------------
# aim_corpse <who> <ref> <name>: that player turns to the corpse until the crosshair names it (turnto aim: its 3D's middle, then a
# little off it, then its spine and pelvis bones). 0 when it does. AIMED: what the crosshair named last; AIM_DIST: the eye's distance
# to that aim point (nothing past the pick's reach is read)
aim_corpse() {
	local who=$1 ref=$2 name=$3 a r i aims=(aim "aim -15" "aim 15" "aim 0 20" "aim 0 -20")
	for i in $(dc "$who" "nodes $ref" | grep -oiE "#[0-9]+ node '[^']*(spine2|spine1|pelvis)'" | grep -oE '^#[0-9]+' | tr -d '#' | head -3); do aims+=("aim node $i"); done
	AIMED=""; AIM_DIST=""; AIM=""
	for a in "${aims[@]}"; do
		r=$(dc "$who" "turnto $ref 300 $a"); sleep 0.8
		AIM_DIST=$(field "$r" dist)
		# the whole body's middle further than the reach and some: no aim of it reaches (nothing read: the next spot)
		[ "$a" = aim ] && is_int "$AIM_DIST" && [ "$AIM_DIST" -gt $((REACH + 80)) ] && return 1
		is_int "$AIM_DIST" && [ "$AIM_DIST" -gt $((REACH + 40)) ] && continue
		AIMED=$(rrollover "$who")
		[ -n "$AIMED" ] || continue
		if [ -z "$name" ] || grep -qiF -- "$name" <<<"$AIMED" || grep -qiF -- "$AIMED" <<<"$name"; then AIM=$a; return 0; fi
	done
	return 1
}
# reach_corpse <who> <ref>: that player walks (the pad) to the corpse's body and aims at it until the crosshair names it: first the
# walk straight at its 3D, then spots STAND units round it, nearest first (4 at most); at each the aims, standing, then crouched
# (dev sneak; the player stays crouched for the grab). 0 when the crosshair names it (REACH_HOW says from where); else REACH_WHY.
# REACH_FROM: where the player stood before (the drag goes back that way: a line walked is free of desks and walls)
reach_corpse() {
	local who=$1 ref=$2 c name spots=() i d best="" seen=""
	name=$(name_of "$who" "$ref"); REACH_WHY=""; REACH_HOW=""; GRAB_T0=""
	c=$(xy "$(corpse_at "$who" "$ref")")
	[ -n "$c" ] || { REACH_WHY="corpse $ref not read in $who's game"; return 1; }
	REACH_FROM=$(pos_of "$who")
	mapfile -t spots < <(around "$c" "$STAND" "$REACH_FROM")
	for i in -1 0 1 2 3; do
		# shellcheck disable=SC2086
		if [ "$i" -lt 0 ]; then rwalk "$who" $c 60 0.6; else dc "$who" "sneak off" >/dev/null; rwalk "$who" ${spots[$i]} 20 0.5; fi
		d=$(dist_xy "$(pos_of "$who")" "$c")
		is_int "$d" && { [ -z "$best" ] || [ "$d" -lt "$best" ]; } && best=$d
		if aim_corpse "$who" "$ref" "$name"; then REACH_HOW="from $d units of its body, $AIM at $AIM_DIST from the eye, standing"; return 0; fi
		[ -n "$AIMED" ] && seen="$seen '$AIMED' at $AIM_DIST;"
		if is_int "$AIM_DIST" && [ "$AIM_DIST" -le $((REACH + 80)) ]; then
			dc "$who" "sneak on" >/dev/null; sleep 1
			if aim_corpse "$who" "$ref" "$name"; then REACH_HOW="from $d units of its body, $AIM at $AIM_DIST from the eye, crouched (dev sneak)"; return 0; fi
			[ -n "$AIMED" ] && seen="$seen '$AIMED' at $AIM_DIST crouched;"
		fi
		say "reach: $who at $d units of $ref's body: the crosshair does not name '${name:-it}' (last aim at ${AIM_DIST:-?} from the eye)"
	done
	dc "$who" "sneak off" >/dev/null
	REACH_WHY="$who's walks came within ${best:-?} units of its body at best (the pick reaches $REACH from the eye); the crosshair named ${seen:-nothing in reach}"
	return 1
}
# grab_corpse <who> <ref> <ms>: E held (a real key, ms) with the crosshair on the corpse; 0 when the player holds it within 3 s,
# else GRAB_WHY. GRAB_T0, GRAB_MS: when the key went down and for how long (release_wait waits for it to come up)
grab_corpse() {
	local who=$1 ref=$2 r h
	dc "$who" focus >/dev/null; sleep 0.3
	r=$(dc "$who" "key 45 $3"); GRAB_T0=$SECONDS; GRAB_MS=$3
	case "$r" in pressing*) ;; *) GRAB_WHY="the key was not taken ('$r')"; return 1 ;; esac
	wait_for 3 holds "$who" "$ref" && return 0
	h=$(held_by "$who")
	if menu_open "$who" ContainerMenu; then GRAB_WHY="E opened the corpse's loot (ContainerMenu), as a tap does ($r; the crosshair named '$AIMED')"
	elif [ -n "$h" ] && [ "$h" != 00000000 ]; then GRAB_WHY="E grabbed $h, not the corpse"
	else GRAB_WHY="E held ($r) with the crosshair on '$AIMED' at $AIM_DIST from the eye, but objects grab says '${h:-?}' after 3 s ($(dc "$who" menus | grep -oE 'open=[^ ]*' | cut -c1-80))"; fi
	return 1
}
# release_wait <who>: until the held E comes up (and the loot closed when it opened; crouch ended)
release_wait() {
	local left
	if [ -n "$GRAB_T0" ]; then left=$((GRAB_MS / 1000 - (SECONDS - GRAB_T0) + 1)); [ "$left" -gt 0 ] && sleep "$left"; fi
	menu_open "$1" ContainerMenu && { rkey "$1" "$VK_TAB" 100; sleep 1; }
	dc "$1" "sneak off" >/dev/null
}

# ---- drag: <who> <ref in that game> <ref in the other game> <label> [live] -----------------------------------------------------
drag() {
	local w=$1 rw=$2 ro=$3 label=$4 live=$5 o sw so i to here gap lmax=0 lsome=0 left lost=""
	o=$(other_game "$w")
	if ! reach_corpse "$w" "$rw"; then result "$label" VOID "$w could not get the crosshair on $rw: $REACH_WHY"; return 1; fi
	say "$label: $w's crosshair names '$AIMED' ($REACH_HOW)"
	sw=$(corpse_at "$w" "$rw"); so=$(corpse_at "$o" "$ro")
	say "$label: $w holds E (a real key, $HOLD_MS ms) on $rw"
	if ! grab_corpse "$w" "$rw" "$HOLD_MS"; then release_wait "$w"; result "$label" VOID "$w's E did not grab $rw: $GRAB_WHY"; return 1; fi
	[ $PROBES = 1 ] && say "$label: $w's grab: $(dc "$w" 'bodies grab' | cut -c1-900)"
	here=$(pos_of "$w")
	if [ "$(dist_xy "$here" "$REACH_FROM")" -ge 150 ]; then to=$(toward "$here" "$REACH_FROM" "$DRAG"); else to=$(point_from "$(pos_of "$o")" "$here" "$DRAG"); fi
	say "$label: $w walks (the pad) $DRAG units to $to holding the body (back the way it came), in 3 hops"
	for i in 1 2 3; do
		here=$(pos_of "$w")
		# shellcheck disable=SC2046
		rwalk "$w" $(awk -v a="$here" -v b="$to" -v i=$i 'BEGIN{split(a,p," "); split(b,q," "); f=1/(4-i); printf "%d %d", p[1]+(q[1]-p[1])*f, p[2]+(q[2]-p[2])*f}') 40 0.6
		holds "$w" "$rw" || { [ -z "$lost" ] && lost=$i; }
		if [ -n "$live" ]; then
			gap=$(dist3 "$(corpse_at "$w" "$rw")" "$(corpse_at "$o" "$ro")")
			say "$label: live, hop $i: $o's copy is ${gap:-?} units from $w's held body (held: $(held_by "$w"))"
			is_int "$gap" && { lsome=1; [ "$gap" -gt "$lmax" ] && lmax=$gap; }
		fi
	done
	left=$((HOLD_MS / 1000 - (SECONDS - GRAB_T0) + 1))
	[ "$left" -gt 0 ] && { say "$label: $left s until E comes up"; sleep "$left"; } || say "$label: E came up before the walk ended (HOLD_MS=$HOLD_MS)"
	dc "$w" "sneak off" >/dev/null
	[ -n "$lost" ] && say "$label: $w no longer held $rw after hop $lost"
	if [ -n "$live" ]; then
		if [ $lsome = 0 ]; then result "$label-live" VOID "no live distance read"
		elif [ "$lmax" -gt 150 ]; then result "$label-live" YES "while $w dragged it, $o's copy lagged up to $lmax units"
		elif [ "$lmax" -le 64 ]; then result "$label-live" NO "while $w dragged it, $o's copy followed within $lmax units"
		else result "$label-live" MID "while $w dragged it, $o's copy lagged up to $lmax units (between 64 and 150)"; fi
	fi
	JUDGE_WHY=${lost:+the grab was lost after hop $lost of the walk}
	settle_compare "$label" "$w" "$rw" "$ro" "$sw" "$so" 200
	JUDGE_WHY=""
}

# ---- knocks -----------------------------------------------------------------------------------------------------------------------
watch_start() { [ $PROBES = 1 ] && for w in host vm; do say "$1: $w: $(dc $w "bodies watch 2500 ${2:-15}" | cut -c1-300)"; done; }
watch_said() { [ $PROBES = 1 ] && for w in host vm; do dc $w "bodies watch stop" >/dev/null; say "$1: $w's watch: $(rsince $w "$1" | grep 'BodyProbes: watch ended' | tail -1 | cut -c1-1500)"; done; }
# throw_from <label> <spot "x y"> [other spot "x y"]: the host walks (the pad) to the spot, else the other; 0 when it stands within
# 200 of one
throw_from() {
	local s
	for s in "$2" "$3"; do
		[ -n "$s" ] || continue
		# shellcheck disable=SC2086
		rwalk host $s 60 0.8
		[ "$(dist_xy "$(pos_of host)" "$s")" -le 200 ] && return 0
		say "$1: the host's walk to $s ended $(dist_xy "$(pos_of host)" "$s") units from it ($WALKED)"
	done
	return 1
}
# throw_at <label> <ref> <side> <what>: the host turns to the corpse (its 3D's middle, 80 up for the arc, side units to its right)
# and throws the frag grenade in its hand (a real key); an injected blast at the corpse (console placeatme, said) when no throw
# went off. BLAST: where it went off
throw_at() {
	local label=$1 ref=$2 side=$3 n c
	rmark host "$label-throw"
	dc host "turnto $ref 300 aim 80 $side" >/dev/null; sleep 0.6
	say "$label: the host throws (a real key $GRENADE_KEY) at $4 from $(dist_xy "$(pos_of host)" "$(xy "$(corpse_at host "$ref")")") units of $ref${side:+ (aimed $side units to its right)}"
	rkey host "$GRENADE_KEY" 400; sleep 7
	BLAST=$(rsince host "$label-throw" | grep -oE "WeaponFire: our explosion [0-9A-F]+ \($FRAG_BLAST\) at \([-0-9.]+,[-0-9.]+,[-0-9.]+\)" | tail -1 | grep -oE '\([-0-9.,]+\)$' | tr -d '()' | tr ',' ' ')
	if [ -z "$BLAST" ]; then
		say "$label: no throw went off in the host's game: an injected one (console $ref.placeatme $FRAG_BLAST)"
		dc host "console $ref.placeatme $FRAG_BLAST" >/dev/null; sleep 4; BLAST="$(corpse_at host "$ref") (injected)"
	fi
	n=""; for c in $A $B; do n="$n $c $(dist_xy "$(xy "$BLAST")" "$(xy "$(corpse_at host "$c")")") units off;"; done
	say "$label: the blast went off at $BLAST:$n"
}
knock_grenade() {
	local label=knock-grenade d sa sb sav sbv m m2 s1 s2 nx ny c r s0 s1v ew eo
	[ -n "$B" ] || { result $label VOID "only one corpse"; return; }
	sa=$(corpse_at host "$A"); sb=$(corpse_at host "$B"); sav=$(corpse_at vm "$A"); sbv=$(corpse_at vm "$B")
	d=$(dist_xy "$(xy "$sa")" "$(xy "$sb")")
	say "$label: set-up: frag grenades in the host's hand (console additem and equipitem $GRENADE_ITEM); the corpses lie ${d:-?} units apart"
	dc host "console player.additem $GRENADE_ITEM 3" >/dev/null; dc host "console player.equipitem $GRENADE_ITEM" >/dev/null; sleep 3
	rmark host "$label"; rmark vm "$label"; watch_start "$label" 40
	if is_int "$d" && [ "$d" -le "$PAIR_ONE" ]; then
		# one grenade between them, thrown from across the line between the bodies (both lie side by side as the host sees them)
		m=$(toward "$(xy "$sa")" "$(xy "$sb")" $((d / 2)))
		read -r nx ny <<<"$(awk -v a="$(xy "$sa")" -v b="$(xy "$sb")" 'BEGIN{split(a,p," "); split(b,q," "); dx=q[1]-p[1]; dy=q[2]-p[2]; l=sqrt(dx*dx+dy*dy); if (l<1) {dx=1; l=1} printf "%.4f %.4f", -dy/l, dx/l}')"
		s1=$(awk -v m="$m" -v x="$nx" -v y="$ny" -v d="$THROW_FROM" 'BEGIN{split(m,p," "); printf "%d %d", p[1]+x*d, p[2]+y*d}')
		s2=$(awk -v m="$m" -v x="$nx" -v y="$ny" -v d="$THROW_FROM" 'BEGIN{split(m,p," "); printf "%d %d", p[1]-x*d, p[2]-y*d}')
		if [ "$(dist_xy "$(pos_of host)" "$s2")" -lt "$(dist_xy "$(pos_of host)" "$s1")" ]; then m2=$s1; s1=$s2; s2=$m2; fi
		throw_from "$label" "$s1" "$s2" || say "$label: the host throws from where it stands, $(dist_xy "$(pos_of host)" "$m") units from the bodies' middle"
		throw_at "$label" "$A" "$(side_for "$(pos_of host)" "$(xy "$sa")" "$m")" "the middle of $A and $B"
	else
		# too far apart for one blast: one at each, each from THROW_FROM back towards the host
		for c in $A $B; do
			throw_from "$label" "$(toward "$(xy "$(corpse_at host "$c")")" "$(pos_of host)" "$THROW_FROM")" || say "$label: the host throws from where it stands"
			throw_at "$label" "$c" "" "$c"; sleep 3
		done
	fi
	sleep 10; watch_said "$label"
	for c in A B; do
		r=${!c}; [ $c = A ] && { s0=$sa; s1v=$sav; } || { s0=$sb; s1v=$sbv; }
		ew=$(corpse_at host "$r"); eo=$(corpse_at vm "$r")
		say "$label: corpse $r: host '$s0' -> '$ew', VM '$s1v' -> '$eo'"
		JUDGE_WHY="the last blast went off $(dist_xy "$(xy "$BLAST")" "$(xy "$s0")") units from where it lay"
		judge "$label-$r" "$(dist3 "$s0" "$ew")" "$(dist3 "$ew" "$eo")" "$(dist3 "$s1v" "$eo")" 40
	done
	JUDGE_WHY=""
}
# knock_walk <who>: that player walks (the pad, at a run) straight through corpse A: to a spot KW_RUN units from it, then as far past
# it on the line through its body; the 8 sides round it nearest first, 4 at most, until a walk starts at its spot and gets past the
# body's middle (or moves the body)
knock_walk() {
	local w=$1 label=knock-walk-$1 o sw so c st en i d p t moved="" passed="" tried="" spots=()
	o=$(other_game "$w")
	c=$(xy "$(corpse_at "$w" "$A")")
	[ -n "$c" ] || { result "$label" VOID "corpse $A not read in $w's game"; return; }
	mapfile -t spots < <(around "$c" "$KW_RUN" "$(pos_of "$w")")
	for i in 0 1 2 3; do
		# shellcheck disable=SC2086
		rwalk "$w" ${spots[$i]} 40 0.6
		d=$(dist_xy "$(pos_of "$w")" "${spots[$i]}")
		if ! is_int "$d" || [ "$d" -gt 80 ]; then tried="$tried start ${spots[$i]} not reached (${d:-?} off);"; say "$label: $w's walk to the start ${spots[$i]} ended ${d:-?} units from it: the next side"; continue; fi
		sw=$(corpse_at "$w" "$A"); so=$(corpse_at "$o" "$A"); c=$(xy "$sw"); st=$(pos_of "$w"); en=$(point_from "$st" "$c" "$KW_RUN")
		rmark host "$label"; rmark vm "$label"; watch_start "$label" 12
		say "$label: $w walks (the pad, at a run) from $st through corpse $A (its body at $c) to $en"
		# shellcheck disable=SC2086
		rwalk "$w" $en 40 1.0 || say "$label: the walk ended short ($WALKED)"
		watch_said "$label"
		p=$(pos_of "$w"); t=$(past "$st" "$c" "$p"); moved=$(dist3 "$sw" "$(corpse_at "$w" "$A")")
		if { is_int "$t" && [ "$t" -ge 40 ]; } || { is_int "$moved" && [ "$moved" -ge 40 ]; }; then passed=1; break; fi
		tried="$tried from $st the walk stopped ${t#-} units short of its middle (moved it ${moved:-?});"
		say "$label: the walk stopped ${t#-} units short of the body's middle and moved it ${moved:-?} units: the next side"
	done
	[ -n "$passed" ] || { result "$label" VOID "no walk of $w's went through corpse $A:$tried"; return; }
	say "$label: the walk went $t units past the body's middle"
	JUDGE_WHY="the walk went through it: $t units past its middle"
	settle_compare "$label" "$w" "$A" "$A" "$sw" "$so" 40
	JUDGE_WHY=""
}

# ---- the reverse engineering the fix needs (dev probes; host's game, corpse A) ----------------------------------------------------
re_steps() {
	local c=$A x y z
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
	if reach_corpse host "$c" && grab_corpse host "$c" 9000; then
		say "re: objects grab: $(dc host 'objects grab'); bodies grab: $(dc host 'bodies grab' | cut -c1-2500)"
		sleep 1; say "re: bodies letgo: $(dc host 'bodies letgo')"
	else say "re: no grab: ${GRAB_WHY:-$REACH_WHY}"; fi
	release_wait host
	say "re: item 6 (a living actor ragdolled or bleeding out) is not run here: see the rig steps file"
	result re INFO "probes read (see the run's log)"
}

for st in $STEPS; do
	need_session
	GRAB_WHY=""
	case "$st" in
	host) drag host "$A" "$A" host live ;;
	vm) drag vm "$A" "$A" vm live ;;
	both)
		say "both: both players walk to $A and aim at it, then hold E at once"
		reach_corpse host "$A" || { result both VOID "the host could not get the crosshair on $A: $REACH_WHY"; continue; }
		reach_corpse vm "$A" || { dc host "sneak off" >/dev/null; result both VOID "the VM could not get the crosshair on $A: $REACH_WHY"; continue; }
		dc host focus >/dev/null; dc vm focus >/dev/null; sleep 0.5   # both still aim as their approach left them
		sw=$(corpse_at host "$A"); so=$(corpse_at vm "$A")
		dc host "key 45 $((HOLD_MS / 2))" >/dev/null; dc vm "key 45 $((HOLD_MS / 2))" >/dev/null; GRAB_T0=$SECONDS; GRAB_MS=$((HOLD_MS / 2)); sleep 2
		say "both: holds: host '$(held_by host)', VM '$(held_by vm)'"
		if ! holds host "$A" && ! holds vm "$A"; then release_wait host; release_wait vm; result both VOID "neither E grabbed $A (host '$(held_by host)', VM '$(held_by vm)')"; continue; fi
		th=$(point_from "$(pos_of vm)" "$(pos_of host)" 250); tv=$(point_from "$(pos_of host)" "$(pos_of vm)" 250)
		# shellcheck disable=SC2086
		( rwalk host $th 40 0.6 ) & rwalk vm $tv 40 0.6; wait
		say "both: after the walks: host holds '$(held_by host)', VM '$(held_by vm)'"
		release_wait host; release_wait vm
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
		so=$(corpse_at vm "$A"); sw=""
		say "rejoin: the VM leaves the session (net leave)"; dc vm "net leave" >/dev/null; sleep 6
		if ! reach_corpse host "$A"; then say "rejoin: the host could not get the crosshair on $A: $REACH_WHY"
		else
			sw=$(corpse_at host "$A")
			grab_corpse host "$A" 14000 || say "rejoin: the host's E did not grab $A: $GRAB_WHY"
			# shellcheck disable=SC2046
			holds host "$A" && rwalk host $(toward "$(pos_of host)" "$REACH_FROM" "$DRAG") 40 0.6
			release_wait host; sleep 5
		fi
		say "rejoin: the VM joins again (the Steam join link)"
		_rejoin_vm || { result rejoin VOID "the VM did not join again"; continue; }
		[ -n "$sw" ] || { result rejoin VOID "the host did not grab $A (the VM joined again)"; continue; }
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
