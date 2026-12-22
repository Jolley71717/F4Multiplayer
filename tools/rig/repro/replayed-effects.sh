#!/bin/bash
# replayed-effects.sh: what a replayed hit puts on somebody lands once (src/game/StandInEffects.h). Each game replays the attacks
# of the other's player and of the other's NPCs, and those hits are real there but for their damage. An effect that takes health
# (a burn, a bleed, a shock) is refused on an NPC, as its own game reports that health. With friendly fire off, which is the
# default and what this needs, a friend's hit puts nothing on our player. An NPC's shock on our player stays, as nobody reports it.
# Set-up by console and dev channel, said where it happens: both games in Sanctuary, the NPCs placed by dev spawnenemies and shared
# as any are. The raider's weapon is the synths' baton ($BATON), whose shock takes health for 3 s after every blow.
# Steps (STEPS picks some of them), one line each:
#   npc     the host's raider and a feral ghoul of the VM's game fight each other. The VM's game has our copy of a friend's NPC (the
#           raider) hitting an NPC of its own: at least one shock refused there, and none landed.
#   us      the host's raider fights the VM's player. Its copy's shock lands on them (at least one landed, none refused).
#   swing   the VM's player swings the baton at the host's player (dev click: real attacks). At least one swing reaches them in the
#           host's game, no effect follows it (the engine's hit event of an effect names no weapon) and they lose no health.
#   freeze  the VM's player sprays a raider of the host's with a Cryolator. The freeze counts up on the raider in the host's game,
#           which is where it has to happen, and what the VM's player did to its health is the same in both games after 8 s.
# REPRO: YES when a step's check fails, NO when all hold. VOID when a scene was not reached: nobody hit anybody, or the build has
# no replayedEffects counts (it is older than the fix).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1                     # a plan reads the verdict as the exit code: 0 NO, 1 YES, 2 VOID
STEPS=${STEPS:-npc us swing freeze}
RAIDER=001AE38D                      # a plain raider
GHOUL=0022B62D                       # LvlFeralGhoulNoLegendary: a feral ghoul attacks raiders and players by itself
BATON=0023F492                       # SynthMelee: its enchantment 000856FF puts the shock 000856FC (Health, 3 s) on whoever it hits
CRYO=00171B2B; CRYO_AMMO=0018ABE2; FREEZE_AV=0018C355
FIGHT=${FIGHT:-60}                   # s, for a fight's first blow to land
run_cap 900
need_session
BAD=""; bad() { say "FAIL $*"; BAD="$BAD $1;"; }

n_of() { field "$(dc "$1" 'net status')" "$2"; }
refused() { n_of "$1" replayedEffectsRefused; }
landed() { n_of "$1" replayedEffectsLanded; }
is_int "$(refused host)" && is_int "$(refused vm)" || verdict VOID "a build with no replayedEffects counts: host '$(refused host)', vm '$(refused vm)'"
standin() { dc "$1" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2; }
hp_of() { field "$(dc "$1" "flags $2")" health; }
# spawn <who> <base> <radius>: SPAWNED, that game's own reference, and SID, the session's id for it once it is shared
spawn() {
	local out; rmark "$1" spawn; out=$(dc "$1" "spawnenemies $2 1 $3"); SPAWNED=$(grep -oE 'ids=[0-9A-F]{8}' <<<"$out" | cut -d= -f2); SID=""
	[ -n "$SPAWNED" ] || verdict VOID "the $1's game placed no $2: $(cut -c1-160 <<<"$out")"
	on_end dc "$1" "console $SPAWNED.disable"
	_sid() { SID=$(rsince "$1" spawn | sed -nE "s/.*Spawns: sharing $SPAWNED \(base [0-9A-F]+\) as ([0-9A-F]{8}).*/\1/p" | tail -1); [ -n "$SID" ]; }
	wait_for 30 _sid "$1" || verdict VOID "the $1's $SPAWNED was not shared: $(dc "$1" "sharewhy $SPAWNED" | cut -c1-300)"
}
# copy <who> <session id>: COPY, that game's copy of a friend's NPC, once it stands there with its 3D
copy() {
	_copy() { local d; d=$(dc "$1" "describe $2"); COPY=$(field "$d" ref); [ -n "$COPY" ] && [ "$(field "$d" 3d)" = true ]; }
	wait_for 30 _copy "$1" "$2" || verdict VOID "the $1's game has no copy of $2: $(dc "$1" "describe $2" | cut -c1-160)"
}
# more health for an NPC, in both games as its reports are shares of the maximum: tough <who runs it> <its ref> <ref of the copy>
tough() { dc "$1" "console $2.modav health 3000" >/dev/null; dc "$(other_game "$1")" "console $3.modav health 3000" >/dev/null; dc "$1" "console $2.restoreav health 10000" >/dev/null; }
# baton <who> <ref|player>: the synths' baton in that one's hand
baton() { dc "$1" "console $2.additem $BATON 1" >/dev/null; sleep 1; dc "$1" "console $2.equipitem $BATON" >/dev/null; }
gone() { local w=$1 r; shift; for r in "$@"; do dc "$w" "console $r.disable" >/dev/null; done; sleep 4; }
effects() { rsince "$1" step | grep -E "Puppets: (stand-in|mirrored NPC) .*(refused|landed)" | head -4 | sed "s/.*Puppets: /  $1| /" | cut -c1-200; }
wants() { [[ " $STEPS " == *" $1 "* ]]; }

for w in host vm; do dc $w focus >/dev/null; dc $w 'god on' >/dev/null; on_end dc $w 'god off'; done
place host -80560 89240 7790 45; place vm -80240 89560 7790 225; sleep 8
HOST_IN_VM=$(standin vm); VM_IN_HOST=$(standin host)
[ -n "$HOST_IN_VM" ] && [ -n "$VM_IN_HOST" ] || verdict VOID "no stand-in: the host has '$VM_IN_HOST', the VM '$HOST_IN_VM'"
say "set-up: both players in Sanctuary in god mode (console setpos, dev god), the host's stand-in in the VM's game $HOST_IN_VM, the VM's in the host's $VM_IN_HOST"

if wants npc || wants us; then
	spawn host $RAIDER 600; R=$SPAWNED; R_SID=$SID; baton host "$R"
	for a in 'confidence 4' 'aggression 2'; do dc host "console $R.setav $a" >/dev/null; done
	say "set-up: the host's raider $R (session $R_SID), 3000 more health and the synths' baton (console)"
	copy vm "$R_SID"; R_IN_VM=$COPY; tough host "$R" "$R_IN_VM"
fi

if wants npc; then
	spawn vm $GHOUL 600; G=$SPAWNED; copy host "$SID"; G_IN_HOST=$COPY; tough vm "$G" "$G_IN_HOST"
	rmark vm step; rmark host step; R0=$(refused vm); L0=$(landed vm); HR0=$(refused host)
	dc host "console $R.stopcombat" >/dev/null; dc host "console $R.moveto $G_IN_HOST" >/dev/null; sleep 1; dc host "console $R.startcombat $G_IN_HOST" >/dev/null
	say "npc: the raider moved to the host's copy $G_IN_HOST of the VM's ghoul $G and told to fight it (moveto, startcombat)"
	_blow() { [ $(( $(refused vm) + $(landed vm) )) -gt $((R0 + L0)) ]; }
	scene_live "the raider's copy $R_IN_VM puts an effect on somebody in the VM's game" "$FIGHT" _blow
	owner=$(field "$(dc vm "ghosts $G")" owner)
	sleep 10; r=$(($(refused vm) - R0)); l=$(($(landed vm) - L0)); hr=$(($(refused host) - HR0))
	on=$(rsince vm step | grep -cE "mirrored NPC $R_IN_VM's effect 000856FC .* on $G ")
	say "npc: the VM's game refused $r effect(s) and let $l land; the raider's shock on the ghoul was judged in $on logged line(s); the ghoul run by player ${owner:-?}. The host's game refused $hr"
	effects vm; effects host
	[ "$r" -gt 0 ] || bad "npc: none of the raider's shocks was refused on the VM's ghoul"
	rsince vm step | grep -qE "mirrored NPC .*'s effect 000856FC .* landed" && bad "npc: a shock of the raider's copy landed on an NPC of the VM's game"
	gone vm "$G"
fi

if wants us; then
	rmark vm step; R0=$(refused vm); L0=$(landed vm); T0=$(n_of vm taken)
	dc vm 'console player.modav health 3000' >/dev/null; on_end dc vm 'console player.modav health -3000'
	dc vm 'console player.restoreav health 10000' >/dev/null; dc vm 'god off' >/dev/null
	h0=$(hp_of vm 00000014)
	dc host "console $R.stopcombat" >/dev/null; dc host "console $R.moveto $VM_IN_HOST" >/dev/null; sleep 1; dc host "console $R.startcombat $VM_IN_HOST" >/dev/null
	say "us: the raider moved to the VM's stand-in in the host's game and told to fight it; the VM's player out of god mode with 3000 more health (console)"
	_landed() { [ "$(landed vm)" -gt "$L0" ]; }
	wait_for "$FIGHT" _landed; sleep 6
	r=$(($(refused vm) - R0)); l=$(($(landed vm) - L0)); hits=$(($(n_of vm taken) - T0))
	say "us: $l of the raider's effects landed on the VM's player and $r were refused; $hits blow(s) of the raider reported to them; health $h0 to $(hp_of vm 00000014)"
	effects vm; dc vm 'god on' >/dev/null
	[ "$l" -gt 0 ] || [ "$r" -gt 0 ] || [ "$hits" -gt 0 ] || verdict VOID "the raider never hit the VM's player in $FIGHT s"
	{ [ "$l" -gt 0 ] && [ "$r" = 0 ]; } || bad "us: a raider of the host's no longer shocks the VM's player ($l landed, $r refused)"
fi
[ -n "$R" ] && gone host "$R"

if wants swing; then
	baton vm player; sleep 3; dc vm 'draw on' >/dev/null; on_end dc vm 'draw off'
	place vm -80490 89310 7790 225; sleep 4   # 99 units off, face to face
	dc host 'god off' >/dev/null; sleep 1; h0=$(hp_of host 00000014); rmark host step; R0=$(refused host); L0=$(landed host)
	say "swing: the VM's player beside the host's with the synths' baton (console additem, setpos), the host's out of god mode; real clicks"
	_reached() { [ "$(rsince host step | grep -cE "our player was hit by puppet [0-9A-F]+ \(weapon $BATON,")" -gt 0 ]; }
	for i in $(seq 1 12); do dc vm "turnto $HOST_IN_VM 300 aim" >/dev/null; sleep 0.4; dc vm 'click 80' >/dev/null; sleep 1.2; done
	sleep 4; h1=$(hp_of host 00000014); dc host 'god on' >/dev/null
	_reached || verdict VOID "none of 12 swings reached the host's player: $(rsince host step | grep -E 'our player was hit' | tail -2 | cut -c1-160)"
	s=$(rsince host step | grep -cE "our player was hit by puppet [0-9A-F]+ \(weapon $BATON,"); e=$(rsince host step | grep -cE "our player was hit by puppet [0-9A-F]+ \(weapon 00000000,")
	l=$(($(landed host) - L0))
	say "swing: $s logged swing(s) reached the host's player, $e effect(s) were logged after them, $l landed, $(($(refused host) - R0)) refused; health $h0 to $h1"
	effects host
	{ [ "$e" = 0 ] && [ "$l" = 0 ]; } || bad "swing: a friend's swing put an effect on the host's player with friendly fire off"
	awk -v a="$h0" -v b="$h1" 'BEGIN { exit !(b >= a - 0.1) }' || bad "swing: the host's player lost health to a friend's swing ($h0 to $h1)"
fi

if wants freeze; then
	place vm -80240 89560 7790 225; sleep 3
	spawn host $RAIDER 300; F=$SPAWNED; F_SID=$SID; dc host "console $F.setrestrained 1" >/dev/null; copy vm "$F_SID"; F_IN_VM=$COPY; tough host "$F" "$F_IN_VM"
	dc vm "console $F_IN_VM.setrestrained 1" >/dev/null
	set -- $(xyz=$(dc vm "describe $F_SID"); echo "$(field "$xyz" x) $(field "$xyz" y) $(field "$xyz" z)")
	[ $# = 3 ] || verdict VOID "no place for the raider's copy $F_IN_VM in the VM's game"
	place vm "$(awk -v v="$1" 'BEGIN { print v - 200 }')" "$2" "$(awk -v v="$3" 'BEGIN { print v + 10 }')" 90; sleep 3
	dc vm "console player.additem $CRYO 1" >/dev/null; dc vm "console player.additem $CRYO_AMMO 300" >/dev/null; sleep 1
	dc vm "console player.equipitem $CRYO" >/dev/null; sleep 3; dc vm 'draw on' >/dev/null; sleep 2; on_end dc vm 'draw off'
	rmark host step; L0=$(landed host); most=0
	say "freeze: a raider of the host's, $F, held still (setrestrained), the VM's player 200 units off with a Cryolator (console additem, setpos); real clicks held 1.5 s"
	for i in 1 2 3 4 5 6; do
		dc vm "turnto $F_IN_VM 300 aim" >/dev/null; sleep 0.4; dc vm 'click 1500' >/dev/null; sleep 1.8
		v=$(dc host "av $F $FREEZE_AV" | grep -oE -- '-?[0-9]+' | tail -1); is_int "$v" && [ "$v" -gt "$most" ] && most=$v
	done
	hits=$(rsince host step | grep -cE "puppet [0-9A-F]+ hit actor $F "); l=$(($(landed host) - L0)); lost=$(rsince host step | grep -cE "effect 0018C354 .* on $F .*refused")
	sleep 8; hh=$(hp_of host "$F"); hv=$(hp_of vm "$F_IN_VM")
	say "freeze: the raider's freeze value reached $most in the host's game, $l effect(s) landed there; its health is $hh in the host's game and $hv in the VM's"
	effects host
	[ "$l" -gt 0 ] || [ "$most" -gt 0 ] || [ "$hits" -gt 0 ] || verdict VOID "the VM's spray never reached the raider in the host's game"
	{ [ "$most" -gt 0 ] && [ "$lost" = 0 ]; } || bad "freeze: a friend's Cryolator no longer freezes a raider of the host's (value $most, $lost refused)"
	awk -v a="$hh" -v b="$hv" 'BEGIN { d = a - b; if (d < 0) d = -d; exit !(a != "" && b != "" && d <= 35) }' || bad "freeze: the raider's health differs between the games ($hh and $hv)"
	gone host "$F"
fi

rkeep host replayed-effects; rkeep vm replayed-effects
[ -n "$BAD" ] && verdict YES "a replayed hit's effect is not once:$BAD"
verdict NO "each step held ($STEPS)"
