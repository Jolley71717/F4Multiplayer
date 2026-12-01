#!/bin/bash
# body-move.sh [steps...]: a body moved in one game lies in the same place in the other (GitHub #661, a Nexus report on 0.23.2:
# "a pot moved by hand shows for the friend, a dead settler dragged with the grab key does not: each player sees the body where
# their own game left it"). Loose objects are shared by MovedObjects, which refuses actors; nothing after the death's fall moves a
# corpse in the other game today: a drag by hand, a grenade, a walk through it.
# Scene (set-up, said where it happens): Sanctuary's road, open flat ground the rig's own walks use (tools/rig/steps.sh's
# MARKER_SPOT and PARK_SPOT). Both games coc to BODY_CELL (SanctuaryExt), the host's first; the VM's player walks to SCENE_TO (on
# along the road), the host's to the coc marker and 150 units on towards SCENE_TO, so it faces along the road. Fresh raiders each
# run: the host's game makes two (dev spawnenemies RAIDER 1 SPAWN_AT, the second after a turn of PAIR_SIDE units to the side, so
# they stand about 120 apart on the road, SPAWN_AT ahead of the host, between the two players), held where they stand (console
# setrestrained); they are spawns, so the VM's game has its own copies (another form id, found with `enemies like`). On 2026-11-28
# Corvega's interior failed three ways: its desks and walls stopped the walks 201 and 1331 units from a body, a corpse on an upper
# floor left the host 458 units off, and named NPCs that an earlier run had killed stayed dead in the session (nobody runs them).
# NPC_REFS="<ref> <ref>" takes two plugin NPCs at BODY_CELL instead (BODY_PLACE: a word of that location's name), which the host's
# game must run and the VM's mirror; one nobody runs is skipped (the session most likely has it dead from an earlier run).
# God mode on both players, the host armed with a pistol and rounds (additem). Each raider is brought to 5 health (console
# damageav) and killed by the host's injected gunfire (turnto aim, real clicks; console kill, said, when 40 s of shots do not); 15 s
# for the fall and its rest. Then, before any step, each player a step needs walks (the pad) to corpse A's body for REACH_GATE
# (30) s and must get its eye within the grab's reach of it, else the run is VOID at once, saying how near the walk got.
# Everything after the set-up is real input: walks with the pad, the grab with a real E held, a real grenade throw.
# The two games' bodies need not lie together after the death (GitHub #661 is about moves after it; the gap at the death is its
# own bug): every step judges the move from where each game's body lay before it (the `death` step reports that gap).
# Steps (default all, in this order; each says YES/NO/VOID, the run's verdict is YES if any move step is YES):
#   death         the gap between the two games' bodies after the death's fall and rest, before anything moved them: YES over 32
#                 units, NO within. Its own bug (the death's place), so said and never the run's verdict. Both games' counters of
#                 the body rests (`net status` bodyRests=sent/heard, bodyPosed=laid/already/failed, corpses=moved) before the
#                 deaths and after are in the line. With body rests (the death's rest laid by a rigid move of the whole ragdoll),
#                 NO is the fix.
#   host          the host walks to corpse A, holds E (grab), walks DRAG (300) units with the pad in 3 hops, lets go; 10 s on the
#                 VM's copy is compared with the host's corpse. Live: after each hop (E still held) how far the VM's copy is off
#                 the held body's move: YES over 150, NO within 64.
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
# A move step's verdict, from each game's body before (the mover's S, the other's T) and after (E, F): the mover's game moved the
# body MOVED = |E-S| units (a drag must reach 200, a knock 40, else VOID); MISS = |(E-S) - (F-T)| is how far the other game's copy
# missed that move. NO when the bodies lie within 32 after it (|E-F|, the fix that puts the copy where the mover's lies) or MISS is
# within 32 (the copy made the same move); YES when MISS > min(150, 3/4 of MOVED), or when the other game's copy moved less than a
# quarter of MOVED (main today: it does not move at all); otherwise MID, counted as YES (the fix aims at 32). Bodies more than
# DEATH_FAR (600) apart before a step are not one body: VOID. With the `bodies` probes present (PR builds), each body's place is
# its first bone body (`bodies probe`), the grab is dumped (`bodies grab`) and knocks are watched (`bodies watch`); without, the
# reference's 3D (`refinfo`: the same point on a corpse that lies still, the probe showed on 2026-11-28).
cd "$(dirname "${BASH_SOURCE[0]}")" || exit 2
. ./lib.sh
run_cap 3600
STEPS=${*:-death host vm both knock-grenade knock-walk-host knock-walk-vm saveload rejoin settler re}
BODY_CELL=${BODY_CELL:-SanctuaryExt}; BODY_PLACE=${BODY_PLACE:-Sanctuary}
NPC_SOURCE=spawn; [ -n "$NPC_REFS" ] && NPC_SOURCE=world
RAIDER=${RAIDER:-001AE38D}     # the raider base the rig's spawn scripts use (infinite-health.sh, vats-enter.sh, friendbot.sh)
SCENE_FROM=${SCENE_FROM:-"-80300 89550"}   # just past Sanctuary's coc marker, on the road (steps.sh MARKER_SPOT)
SCENE_TO=${SCENE_TO:-"-79600 88900"}       # on along the road (steps.sh PARK_SPOT): where the VM's player waits
SPAWN_AT=${SPAWN_AT:-300}      # how far ahead of the host the raiders are made (an outdoor spawnenemies radius must be 256 or more)
RAISED=${RAISED:-96}           # a raider made farther than this above or below the host is not on the road: made again
PAIR_SIDE=${PAIR_SIDE:-120}    # the host turns this many units to the side of raider A before the second: they stand ~120 apart
REACH_GATE=${REACH_GATE:-30}   # seconds a mover's walk has, at set-up, to get within the grab's reach of corpse A
DEATH_FAR=${DEATH_FAR:-600}    # bodies further apart than this before a step are not one body
SAME=32                        # within this the two games' bodies are one place (the fix's aim)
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
say "body-move: steps $STEPS; NPCs: $([ $NPC_SOURCE = spawn ] && echo "fresh raiders the host's game makes at $BODY_CELL" || echo "NPC_REFS ($NPC_REFS) at $BODY_CELL"); out $REPRO_OUT"
RESULTS=""; JUDGE_WHY=""; GRAB_T0=""
result() { RESULTS="$RESULTS $1:$2"; say "RESULT $1: $2 - $3"; }
# both games' whole plugin logs are kept however the run ends (a VOID at set-up too: on 2026-11-28 two set-up VOIDs kept none);
# given first, so they run last of the end steps
on_end rkeep host body-move; on_end rkeep vm body-move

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
# The two games' ids of a corpse: the host's game's (A, B) and the VM's (AV, BV: a spawn's copy has another form id there)
copy_of() { case "$1" in "$A") echo "$AV" ;; "$B") echo "${BV:-$B}" ;; *) echo "$1" ;; esac; }
id_in() { if [ "$1" = vm ]; then copy_of "$2"; else echo "$2"; fi; }   # id_in <who> <host's id>: that game's id of the corpse
xy() { cut -d' ' -f1-2 <<<"$1"; }
dist3() { awk -v a="$1" -v b="$2" 'BEGIN{n=split(a,p," "); m=split(b,q," "); if (n<3 || m<3) {print ""; exit} printf "%d", sqrt((q[1]-p[1])^2+(q[2]-p[2])^2+(q[3]-p[3])^2)}'; }
# miss <S> <E> <T> <F>: how far the other game's move (T to F) missed the mover's (S to E): |(E-S) - (F-T)|
miss() { awk -v s="$1" -v e="$2" -v t="$3" -v f="$4" 'BEGIN{if (split(s,a," ")<3 || split(e,b," ")<3 || split(t,c," ")<3 || split(f,d," ")<3) {print ""; exit} printf "%d", sqrt(((b[1]-a[1])-(d[1]-c[1]))^2+((b[2]-a[2])-(d[2]-c[2]))^2+((b[3]-a[3])-(d[3]-c[3]))^2)}'; }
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
# name is no machine's: a raider or a settler that falls as a ragdoll (on 2026-11-28 a pick took a turret)
humanoid() {
	local n; n=$(dc host "nodes $1")
	grep -qiE "'[^']*pelvis'" <<<"$n" && grep -qiE "'[^']*spine2'" <<<"$n" && grep -qiE "'[^']*head'" <<<"$n" && grep -qE ' body b[0-9]+' <<<"$n" &&
		! grep -qiE 'turret|robot|protectron|eyebot|assaultron|sentry|handy|gutsy|mister|codsworth' <<<"$(name_of host "$1")"
}
# judge <label> <S: mover's body before> <E: after> <T: the other game's before> <F: after> <minMoved> (see the header)
judge() {
	local label=$1 s=$2 e=$3 t=$4 f=$5 min=$6 moved om g0 g1 m thr said
	moved=$(dist3 "$s" "$e"); om=$(dist3 "$t" "$f"); g0=$(dist3 "$s" "$t"); g1=$(dist3 "$e" "$f"); m=$(miss "$s" "$e" "$t" "$f")
	{ is_int "$moved" && is_int "$om" && is_int "$g0" && is_int "$g1" && is_int "$m"; } || { result "$label" VOID "a place could not be read (mover '$s' -> '$e', other '$t' -> '$f')"; return; }
	[ "$g0" -le "$DEATH_FAR" ] || { result "$label" VOID "the two games' bodies lay $g0 units apart before it (over $DEATH_FAR): not one body"; return; }
	[ "$moved" -ge "$min" ] || { result "$label" VOID "the mover's game moved the body $moved units (under $min): nothing was moved${JUDGE_WHY:+ ($JUDGE_WHY)}"; return; }
	thr=$((moved * 3 / 4)); [ "$thr" -gt 150 ] && thr=150
	said="moved $moved in the mover's game, the other game's copy $om; the bodies lay $g0 apart before it and $g1 after; the copy missed the move by $m"
	if [ "$g1" -le $SAME ]; then result "$label" NO "one place in both games: $said"
	elif [ "$m" -le $SAME ]; then result "$label" NO "the other game's copy made the same move: $said"
	elif [ "$m" -gt "$thr" ] || [ "$om" -lt $((moved / 4)) ]; then result "$label" YES "the other game's copy did not follow: $said"
	else result "$label" MID "$said: neither the bug's 150 nor the fix's $SAME"; fi
}
# settle_compare <label> <mover> <ref in mover's game> <ref in the other game> <mover's start "x y z"> <other's start> <minMoved>
settle_compare() {
	local label=$1 w=$2 rw=$3 ro=$4 sw=$5 so=$6 min=$7 o ew eo
	o=$(other_game "$w")
	sleep 10
	ew=$(corpse_at "$w" "$rw"); eo=$(corpse_at "$o" "$ro")
	say "$label: after 10 s: $w's body at '$ew' (from '$sw'), $o's copy at '$eo' (from '$so')"
	judge "$label" "$sw" "$ew" "$so" "$eo" "$min"
}

_rejoin_vm() {
	local lobby; lobby=$(field "$(dc host "net status")" lobby)
	[ -n "$HOSTID" ] && [ -n "$lobby" ] || return 1
	vmssh "& C:\F4MP\in-vm-run.ps1 -Name \"F4MP-Join-\$(Get-Date -Format HHmmss)\" -Exe 'C:\Program Files (x86)\Steam\steam.exe' -Arguments 'steam://joinlobby/377160/$lobby/$HOSTID'" >/dev/null
	wait_for 90 eval 'dc vm "net status" | grep -q status=joined'
}
# rests <who>: that game's counters of the body rests and corpse placements (net status: bodyRests=sent/heard,
# bodyPosed=laid/already/failed, bodyWaiting; corpses=moved by the pre-kill place, kept)
rests() { local s; s=$(dc "$1" 'net status'); echo "bodyRests=$(field "$s" bodyRests) bodyPosed=$(field "$s" bodyPosed) bodyWaiting=$(field "$s" bodyWaiting) bodyKnocks=$(field "$s" bodyKnocks) corpses=$(field "$s" corpses)"; }

# ---- set-up: the scene ------------------------------------------------------------------------------------------------------------
in_place() { case "$(dc "$1" status | grep -oE "location=[0-9A-F]+ '[^']*'")" in *"$BODY_PLACE"*) return 0 ;; esac; return 1; }
owned_here() { [ "$(field "$(dc host "mirror $1")" owned)" = true ]; }
vm_runs() { [ "$(field "$(dc vm "mirror $1")" owned)" = true ]; }
mirrored() { local m; m=$(dc vm "mirror $1"); [ "$(field "$m" mirror)" = true ] && [ "$(field "$m" loaded)" = true ]; }
count_of() { local f=$1 a n=0; shift; for a in "$@"; do "$f" "$a" && n=$((n + 1)); done; echo $n; }
arm_host() {
	say "set-up: god mode on both players, the host armed (console additem and equipitem: pistol $PISTOL, rounds)"
	dc host "god on" >/dev/null; dc vm "god on" >/dev/null
	dc host "console player.additem $PISTOL 1" >/dev/null; dc host "console player.additem $AMMO 300" >/dev/null; dc host "console player.equipitem $PISTOL" >/dev/null; sleep 2; dc host "draw on" >/dev/null; sleep 1
}
on_end dc host "god off"; on_end dc vm "god off"; on_end dc host "sneak off"; on_end dc vm "sneak off"
[ $PROBES = 1 ] && for w in host vm; do on_end dc $w "bodies drive stop"; on_end dc $w "bodies watch stop"; done   # a run ended mid-probe leaves no drive or watch going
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
# low <ref>: brought to 5 health (console damageav, said), so a few shots kill it where it stands
low() {
	local hp; hp=$(field "$(dc host "refinfo $1")" hp); hp=${hp%.*}
	is_int "$hp" && [ "$hp" -gt 5 ] && { dc host "console $1.damageav health $((hp - 5))" >/dev/null; say "set-up: $1 brought from $hp to 5 health (console damageav)"; }
	return 0
}

if [ $NPC_SOURCE = spawn ]; then
	# Sanctuary's road: the host's game first (coc), the VM's 10 s on; each player is placed by the coc, then walks
	for w in host vm; do
		say "set-up: $w console coc $BODY_CELL (the scene: Sanctuary's road)"; dc $w focus >/dev/null; dc $w "console coc $BODY_CELL" >/dev/null
		sleep 8; wait_ingame $w 60 || verdict VOID "$w's game did not come back from coc $BODY_CELL"
		in_place $w || verdict VOID "$w's coc $BODY_CELL did not land at $BODY_PLACE ($(dc $w status | grep -oE "location=[0-9A-F]+ '[^']*'"))"
		[ $w = host ] && sleep 10
	done
	wait_for 60 eval 'dc vm "net status" | grep -q status=joined' || verdict VOID "the VM left the session at the cell's load"
	# The VM's player first, on along the road (the host stands behind it at the marker), then the host to its spot
	# shellcheck disable=SC2086
	rwalk vm $SCENE_TO 60 0.8
	d=$(dist_xy "$(pos_of vm)" "$SCENE_TO"); { is_int "$d" && [ "$d" -le 150 ]; } || verdict VOID "set-up: the VM's walk to $SCENE_TO on Sanctuary's road ended ${d:-?} units from it ($WALKED)"
	HOST_SPOT=$(toward "$SCENE_FROM" "$SCENE_TO" 150)
	# shellcheck disable=SC2086
	rwalk host $SCENE_FROM 40 0.6; rwalk host $HOST_SPOT 30 0.5
	d=$(dist_xy "$(pos_of host)" "$HOST_SPOT"); { is_int "$d" && [ "$d" -le 100 ]; } || verdict VOID "set-up: the host's walk to $HOST_SPOT on Sanctuary's road ended ${d:-?} units from it ($WALKED)"
	say "set-up: the VM's player waits at $(pos_of vm), the host's stands at $(pos_of host) facing along the road"
	arm_host
	# make_raider: one raider SPAWN_AT ahead of the host (dev spawnenemies), held where it stands (console setrestrained); its id
	# on the host's ground: spawnenemies sets it on the first thing its ray down hits, and along Sanctuary's road that is
	# something over it (trees or a house), ~310 units up (2026-11-28 and 12-01, at 300, 450 and 600 ahead: the corpse lay asleep up there, out
	# of the host's reach, the VM's copy on the road). One more than RAISED above or below the host is put down at the host's
	# height (console setpos z, said) before it is held; one that does not come down is removed (dev remove), and made again
	# farther on, up to three distances.
	make_raider() {
		local r at hz rz radius
		_off() { hz=$(field "$(dc host pos)" z); rz=$(field "$(dc host "refinfo $r")" z)
			at=$(awk -v a="$hz" -v b="$rz" 'BEGIN { if (a == "" || b == "") print ""; else printf "%d", (b > a ? b - a : a - b) }'); }
		for radius in $SPAWN_AT $((SPAWN_AT + 150)) $((SPAWN_AT + 300)); do
			r=$(dc host "spawnenemies $RAIDER 1 $radius" | grep -oE 'ids=[0-9A-F]{8}' | cut -d= -f2)
			[ -n "$r" ] || continue
			_off
			if ! { is_int "$at" && [ "$at" -le "$RAISED" ]; }; then
				say "set-up: raider $r was made ${at:-?} units off the host's height at $radius ahead (z=$rz, the host's $hz: on something over the road): put down at the host's height (console setpos z)" >&2
				dc host "console $r.setpos z $hz" >/dev/null; sleep 1.5; _off
			fi
			if is_int "$at" && [ "$at" -le "$RAISED" ]; then
				dc host "console $r.setrestrained 1" >/dev/null; echo "$r"; return 0
			fi
			say "set-up: raider $r stays ${at:-?} units off the host's height (z=$rz): removed (dev remove), made again farther on" >&2
			dc host "remove $r" >/dev/null; sleep 0.5
		done
		return 1
	}
	A=$(make_raider) || verdict VOID "the host's game made no raider (dev spawnenemies $RAIDER 1 $SPAWN_AT)"
	sleep 1; dc host "turnto $A 300 aim 0 $PAIR_SIDE" >/dev/null; sleep 1
	B=$(make_raider) || { say "set-up: the host's game made no second raider: one corpse"; B=""; }
	say "set-up: the host's game made raiders $A${B:+ and $B} (dev spawnenemies $RAIDER, $SPAWN_AT ahead), held where they stand (console setrestrained)"
	# copy <host's ref> [not]: the VM's copy of it, alive, made at runtime (another form id), within 300 units of where it stands
	# (the copy is placed where the host's raider was made and can stand off from it; a 60-unit search found none on 2026-11-28)
	# the nearest such copy to the host's raider (two raiders stand ~120 apart, so the first listed may be the other's copy)
	_copy() {
		local i x y; i=$(dc host "refinfo $1"); x=$(field "$i" x | cut -d. -f1); y=$(field "$i" y | cut -d. -f1)
		COPY=$(dc vm "enemies like any $x $y 300" | grep 'made=true' | grep -v "^${2:-none} " |
			awk -v X="$x" -v Y="$y" '{ id=$1; for (k = 1; k <= NF; k++) { if ($k ~ /^x=/) cx = substr($k, 3); if ($k ~ /^y=/) cy = substr($k, 3) }
				d = (cx - X) ^ 2 + (cy - Y) ^ 2; if (best == "" || d < bd) { best = id; bd = d } } END { print best }')
		[ -n "$COPY" ]
	}
	if ! wait_for 10 _copy "$A"; then
		say "set-up: the VM's game shows no copy yet (the raiders are not hostile on their own): made to fight the host's player by console startcombat"
		for r in $A $B; do dc host "console $r.startcombat 14" >/dev/null; done
		wait_for 20 _copy "$A" || verdict VOID "the VM's game got no copy of the host's raider $A ($(dc host "refinfo $A" | cut -c1-160))"
	fi
	AV=$COPY; BV=""
	if [ -n "$B" ]; then if wait_for 20 _copy "$B" "$AV"; then BV=$COPY; else say "set-up: the VM's game got no copy of $B: one corpse"; B=""; fi; fi
	say "set-up: the VM's copies: $A is $AV there${B:+, $B is $BV}"
	for r in $A $B; do low "$r"; done
else
	# NPC_REFS at BODY_CELL. The first game to load a cell runs its NPCs: the host's game goes first and has 10 s with the cell
	# before the VM's comes (on 2026-11-28 both coc'd at once and the VM's game ran every raider)
	for w in host vm; do
		in_place $w && continue
		say "set-up: $w console coc $BODY_CELL"; dc $w focus >/dev/null; dc $w "console coc $BODY_CELL" >/dev/null
		sleep 8; wait_ingame $w 60 || verdict VOID "$w's game did not come back from coc $BODY_CELL"
		[ $w = host ] && sleep 10
	done
	wait_for 60 eval 'dc vm "net status" | grep -q status=joined' || verdict VOID "the VM left the session at the cell's load"
	LIST=""; for a in $NPC_REFS; do if humanoid "$a"; then LIST="$LIST $a"; else say "set-up: $a (NPC_REFS) is no humanoid NPC with a ragdoll here (nodes: no Pelvis, SPINE2 and Head with bodies, or a machine's name): skipped"; fi; done
	# shellcheck disable=SC2086
	set -- $LIST
	[ $# -gt 0 ] || verdict VOID "no NPC of NPC_REFS ($NPC_REFS) is a humanoid NPC with a ragdoll here (leave NPC_REFS out for fresh raiders)"
	NH=$(count_of owned_here "$@"); NV=$(count_of vm_runs "$@")
	say "set-up: NPC_REFS $LIST: the host's game runs $NH, the VM's $NV"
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
	arm_host
	# A dead NPC has no runner: one that reads alive in a game but that nobody runs is most likely dead in the session already (a
	# death stays in the session file, and the session drops a second death of it: the 2026-11-28 runs after the first)
	eligible() {
		dead_in host "$1" && { say "set-up: $1 is dead in the host's game already: skipped"; return 1; }
		owned_here "$1" && mirrored "$1" && return 0
		say "set-up: $1 is not run by the host's game and mirrored by the VM's (runner '$(field "$(dc host "mirror $1")" owner)'; nobody: the session most likely has it dead from an earlier run): skipped"
		return 1
	}
	A=""; for a in "$@"; do eligible "$a" && { A=$a; break; }; done
	[ -n "$A" ] || verdict VOID "no NPC of NPC_REFS ($NPC_REFS) is alive, run by the host's game and mirrored by the VM's (leave NPC_REFS out for fresh raiders)"
	B=""; for a in "$@"; do [ "$a" = "$A" ] && continue; eligible "$a" && { B=$a; break; }; done
	AV=$A; BV=$B
	say "set-up: corpse A will be $A${B:+, B $B}"
fi
R0H=$(rests host); R0V=$(rests vm)
shoot_dead "$A" || verdict VOID "$A did not die"
[ -n "$B" ] && { shoot_dead "$B" || { say "set-up: $B did not die: one corpse"; B=""; BV=""; }; }
_dead_both() { dead_in host "$1" && dead_in vm "$(copy_of "$1")"; }
for c in $A $B; do wait_for 30 _dead_both "$c" || verdict VOID "$c is not dead in both games (the VM's $(copy_of "$c"): $(dc vm "refinfo $(copy_of "$c")" | cut -c1-120))"; done
say "set-up: 15 s for the fall and its rest"; sleep 15
# The gap at the death (the `death` step): kept, never a VOID unless it is no one body
declare -A DGAP DSAID
R1H=$(rests host); R1V=$(rests vm)
for c in $A $B; do
	ph=$(corpse_at host "$c"); pv=$(corpse_at vm "$(copy_of "$c")"); g=$(dist3 "$ph" "$pv")
	DGAP[$c]=$g; DSAID[$c]="host '$ph', VM's $(copy_of "$c") '$pv'"
	say "set-up: corpse $c after the death: ${DSAID[$c]}: ${g:-?} units apart"
	is_int "$g" || verdict VOID "corpse $c's place was not read in both games (${DSAID[$c]})"
	[ "$g" -le "$DEATH_FAR" ] || verdict VOID "corpse $c lies $g units apart in the two games after its death (over $DEATH_FAR): not one body"
	[ $PROBES = 1 ] && say "set-up: VM's copy of $c (killed for the session's death): $(dc vm "bodies probe $(copy_of "$c")" | cut -c1-600)"
done
say "set-up: the death's rests before the deaths and now: host $R0H -> $R1H, VM $R0V -> $R1V"
say "set-up: corpse A=$A${B:+, corpse B=$B ($(dist_xy "$(xy "$(corpse_at host "$A")")" "$(xy "$(corpse_at host "$B")")") units apart)}"
if [ $NPC_SOURCE = world ]; then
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
fi
# The reach gate: each player a step of this run moves a body with walks (the pad) to corpse A's body for REACH_GATE s and must get
# its eye within the grab's reach of the body's middle, else VOID now (2026-11-28: a host 458 units off a corpse on an upper floor
# tried five aims for a minute, then the step VOIDed). It walks back to where it stood after.
reach_gate() {
	local who=$1 ref=$2 c from d e r
	c=$(xy "$(corpse_at "$who" "$ref")"); [ -n "$c" ] || verdict VOID "set-up: corpse $ref is not read in $who's game"
	from=$(pos_of "$who")
	# shellcheck disable=SC2086
	RWALK_TIMEOUT=$REACH_GATE rwalk "$who" $c 60 0.6
	d=$(dist_xy "$(pos_of "$who")" "$c"); r=$(dc "$who" "turnto $ref 300 aim"); sleep 0.5; e=$(field "$r" dist)
	if ! is_int "$e" || [ "$e" -gt $((REACH + 40)) ]; then
		verdict VOID "set-up: $who cannot get within the grab's reach of corpse $ref: after a ${REACH_GATE} s walk at it, $who stands ${d:-?} units from its body on the ground and its eye is ${e:-?} from the body's middle (the pick reaches $REACH; the body at '$(corpse_at "$who" "$ref")', the player at $(dc "$who" pos | grep -oE 'z=[-0-9.]+'); $WALKED)"
	fi
	say "set-up: $who can reach corpse $ref: $d units from its body, its eye $e from the body's middle (the pick reaches $REACH)"
	# shellcheck disable=SC2086
	rwalk "$who" $from 40 0.6 || say "set-up: $who's walk back to $from ended short ($WALKED)"
}
case " $STEPS " in *" host "*|*" both "*|*" saveload "*|*" rejoin "*|*" re "*|*" knock-walk-host "*) reach_gate host "$A" ;; esac
case " $STEPS " in *" vm "*|*" both "*|*" knock-walk-vm "*) reach_gate vm "$AV" ;; esac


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
# DRAG_SW, DRAG_SO: the mover's body and the other game's copy before the grab (saveload and rejoin judge from them). 1 when no grab
drag() {
	local w=$1 rw=$2 ro=$3 label=$4 live=$5 o sw so i to here hb hc gap abs m lmax=0 lsome=0 left lost=""
	o=$(other_game "$w")
	if ! reach_corpse "$w" "$rw"; then result "$label" VOID "$w could not get the crosshair on $rw: $REACH_WHY"; return 1; fi
	say "$label: $w's crosshair names '$AIMED' ($REACH_HOW)"
	sw=$(corpse_at "$w" "$rw"); so=$(corpse_at "$o" "$ro"); DRAG_SW=$sw; DRAG_SO=$so
	say "$label: before the grab $w's body lies at '$sw', $o's copy at '$so': $(dist3 "$sw" "$so") apart"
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
			# how far the other copy is off the held body: the nearer of the distance itself and its miss of the move so far
			# (the two bodies need not lie together after the death)
			hb=$(corpse_at "$w" "$rw"); hc=$(corpse_at "$o" "$ro"); abs=$(dist3 "$hb" "$hc"); m=$(miss "$sw" "$hb" "$so" "$hc")
			gap=$abs; is_int "$m" && is_int "$gap" && [ "$m" -lt "$gap" ] && gap=$m
			say "$label: live, hop $i: $o's copy is ${abs:-?} units from $w's held body and missed its move by ${m:-?} (held: $(held_by "$w"))"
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
	sa=$(corpse_at host "$A"); sb=$(corpse_at host "$B"); sav=$(corpse_at vm "$AV"); sbv=$(corpse_at vm "$BV")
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
		ew=$(corpse_at host "$r"); eo=$(corpse_at vm "$(copy_of "$r")")
		say "$label: corpse $r: host '$s0' -> '$ew', VM '$s1v' -> '$eo'"
		JUDGE_WHY="the last blast went off $(dist_xy "$(xy "$BLAST")" "$(xy "$s0")") units from where it lay"
		judge "$label-$r" "$s0" "$ew" "$s1v" "$eo" 40
	done
	JUDGE_WHY=""
}
# knock_walk <who>: that player walks (the pad, at a run) straight through corpse A: to a spot KW_RUN units from it, then as far past
# it on the line through its body; the 8 sides round it nearest first, 4 at most, until a walk starts at its spot and gets past the
# body's middle (or moves the body)
knock_walk() {
	local w=$1 label=knock-walk-$1 o rw ro sw so c st en i d p t moved="" passed="" tried="" spots=()
	o=$(other_game "$w"); rw=$(id_in "$w" "$A"); ro=$(id_in "$o" "$A")
	c=$(xy "$(corpse_at "$w" "$rw")")
	[ -n "$c" ] || { result "$label" VOID "corpse $rw not read in $w's game"; return; }
	mapfile -t spots < <(around "$c" "$KW_RUN" "$(pos_of "$w")")
	for i in 0 1 2 3; do
		# shellcheck disable=SC2086
		rwalk "$w" ${spots[$i]} 40 0.6
		d=$(dist_xy "$(pos_of "$w")" "${spots[$i]}")
		if ! is_int "$d" || [ "$d" -gt 80 ]; then tried="$tried start ${spots[$i]} not reached (${d:-?} off);"; say "$label: $w's walk to the start ${spots[$i]} ended ${d:-?} units from it: the next side"; continue; fi
		sw=$(corpse_at "$w" "$rw"); so=$(corpse_at "$o" "$ro"); c=$(xy "$sw"); st=$(pos_of "$w"); en=$(point_from "$st" "$c" "$KW_RUN")
		rmark host "$label"; rmark vm "$label"; watch_start "$label" 12
		say "$label: $w walks (the pad, at a run) from $st through corpse $rw (its body at $c) to $en"
		# shellcheck disable=SC2086
		rwalk "$w" $en 40 1.0 || say "$label: the walk ended short ($WALKED)"
		watch_said "$label"
		p=$(pos_of "$w"); t=$(past "$st" "$c" "$p"); moved=$(dist3 "$sw" "$(corpse_at "$w" "$rw")")
		if { is_int "$t" && [ "$t" -ge 40 ]; } || { is_int "$moved" && [ "$moved" -ge 40 ]; }; then passed=1; break; fi
		tried="$tried from $st the walk stopped ${t#-} units short of its middle (moved it ${moved:-?});"
		say "$label: the walk stopped ${t#-} units short of the body's middle and moved it ${moved:-?} units: the next side"
	done
	[ -n "$passed" ] || { result "$label" VOID "no walk of $w's went through corpse $rw:$tried"; return; }
	say "$label: the walk went $t units past the body's middle"
	JUDGE_WHY="the walk went through it: $t units past its middle"
	settle_compare "$label" "$w" "$rw" "$ro" "$sw" "$so" 40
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
	death)
		# the gap at the death, read at set-up before anything moved the bodies
		for c in $A $B; do
			g=${DGAP[$c]}
			if [ "$g" -gt $SAME ]; then result "death-$c" YES "after the death's fall and rest the two games' bodies lie $g units apart (${DSAID[$c]}; the death's rests: host $R0H -> $R1H, VM $R0V -> $R1V)"
			else result "death-$c" NO "after the death's fall and rest the two games' bodies lie $g units apart (${DSAID[$c]})"; fi
		done ;;
	host) drag host "$A" "$AV" host live ;;
	vm) drag vm "$AV" "$A" vm live ;;
	both)
		say "both: both players walk to $A and aim at it, then hold E at once"
		reach_corpse host "$A" || { result both VOID "the host could not get the crosshair on $A: $REACH_WHY"; continue; }
		reach_corpse vm "$AV" || { dc host "sneak off" >/dev/null; result both VOID "the VM could not get the crosshair on $AV: $REACH_WHY"; continue; }
		dc host focus >/dev/null; dc vm focus >/dev/null; sleep 0.5   # both still aim as their approach left them
		sw=$(corpse_at host "$A"); so=$(corpse_at vm "$AV"); g0=$(dist3 "$sw" "$so")
		dc host "key 45 $((HOLD_MS / 2))" >/dev/null; dc vm "key 45 $((HOLD_MS / 2))" >/dev/null; GRAB_T0=$SECONDS; GRAB_MS=$((HOLD_MS / 2)); sleep 2
		say "both: holds: host '$(held_by host)', VM '$(held_by vm)'"
		if ! holds host "$A" && ! holds vm "$AV"; then release_wait host; release_wait vm; result both VOID "neither E grabbed $A (host '$(held_by host)', VM '$(held_by vm)')"; continue; fi
		th=$(point_from "$(pos_of vm)" "$(pos_of host)" 250); tv=$(point_from "$(pos_of host)" "$(pos_of vm)" 250)
		# shellcheck disable=SC2086
		( rwalk host $th 40 0.6 ) & rwalk vm $tv 40 0.6; wait
		say "both: after the walks: host holds '$(held_by host)', VM '$(held_by vm)'"
		release_wait host; release_wait vm
		sleep 10; eh=$(corpse_at host "$A"); ev=$(corpse_at vm "$AV"); g=$(dist3 "$eh" "$ev")
		say "both: host's body '$sw' -> '$eh', VM's '$so' -> '$ev': $g apart (${g0:-?} before the grabs)"
		if ! is_int "$g" || ! is_int "$g0"; then result both VOID "a place could not be read"
		elif [ "$g" -le $SAME ]; then result both NO "one place in both games ($g apart; $g0 before the grabs)"
		elif [ "$g" -gt $((g0 + 150)) ]; then result both YES "each game kept its own drag ($g apart; $g0 before the grabs)"
		else result both MID "$g apart ($g0 before the grabs)"; fi ;;
	knock-grenade) knock_grenade ;;
	knock-walk-host) knock_walk host ;;
	knock-walk-vm) knock_walk vm ;;
	saveload)
		drag host "$A" "$AV" saveload-drag || continue
		say "saveload: the VM saves and loads that save in the session (console save $SAVE, console load $SAVE)"
		dc vm focus >/dev/null; dc vm "console save $SAVE" >/dev/null; sleep 8; wait_ingame vm 30
		dc vm "console load $SAVE" >/dev/null; sleep 20; wait_ingame vm 90 || { result saveload VOID "the VM did not come back from the load"; continue; }
		wait_for 90 eval 'dc vm "net status" | grep -q status=joined' || { result saveload VOID "the VM is not in the session after its load"; continue; }
		sleep 10; eh=$(corpse_at host "$A"); ev=$(corpse_at vm "$AV")
		[ $PROBES = 1 ] && say "saveload: item 4, the VM's copy loaded from its save: $(dc vm "bodies probe $AV" | cut -c1-1500)"
		say "saveload: host's body '$DRAG_SW' -> '$eh'; the VM's copy '$DRAG_SO' -> '$ev' (after its load)"
		judge saveload "$DRAG_SW" "$eh" "$DRAG_SO" "$ev" 200
		if [ $PROBES = 1 ] && dc vm "bodies probe $AV" | grep -q 'ragdollData bones='; then
			say "saveload: item 5c on the VM's loaded copy (dev, announced; after the verdict above): $(dc vm "bodies move $AV 0 0 30 c")"; sleep 1
			say "saveload: $(dc vm "bodies enable $AV")"; sleep 2; say "saveload: 2 s on: $(dc vm "bodies probe $AV" | cut -c1-900)"
		fi ;;
	rejoin)
		[ -n "$HOSTID" ] || { result rejoin VOID "the host's Steam id for the join link is not in \$STAGE/rig.sh"; continue; }
		so=$(corpse_at vm "$AV"); sw=""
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
		sleep 20; eh=$(corpse_at host "$A"); ev=$(corpse_at vm "$AV")
		say "rejoin: host's body '$sw' -> '$eh'; VM's copy '$so' -> '$ev'"
		judge rejoin "$sw" "$eh" "$so" "$ev" 200 ;;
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

say "results:$RESULTS"
# The run's verdict is the move steps' (the death's gap is its own bug, and `re` reads probes): both are said above, never counted
MOVES=" $(tr ' ' '\n' <<<"$RESULTS" | grep -vE '^(death-[^:]*|re):' | grep . | paste -sd' ' -) "
grep -qE ':(YES|MID) ' <<<"$MOVES" && verdict YES "a body moved in one game lies elsewhere in the other:$(tr ' ' '\n' <<<"$MOVES" | grep -E ':(YES|MID)$' | paste -sd' ' -)"
grep -qE ':NO ' <<<"$MOVES" && ! grep -qE ':VOID ' <<<"$MOVES" && verdict NO "every step's body lies in one place in both games"
grep -qE ':NO ' <<<"$MOVES" && verdict NO "the steps that ran found one place in both games (some VOID:$(tr ' ' '\n' <<<"$MOVES" | grep ':VOID$' | paste -sd' ' -))"
verdict VOID "no move step could be run:$RESULTS"
