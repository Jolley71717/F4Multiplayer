#!/bin/bash
# replayed-effects.sh: what a replayed hit puts on somebody lands once (src/game/StandInEffects.h). Each game replays the attacks
# of the other's player and of the other's NPCs, and those hits are real there but for their damage. An effect that takes health
# (a burn, a bleed, a shock) is refused on an NPC, as its own game reports that health. With friendly fire off, which is the
# default and what this needs, a friend's hit puts nothing on our player. An NPC's shock on our player stays, as nobody reports it.
# Set-up by console and dev channel, said where it happens: both games in Sanctuary, the NPCs placed by dev spawnenemies and shared
# as any are. The attackers are feral ghouls: every blow of theirs radiates by their race's own weapon ($CLAWS), so nothing has to be
# equipped. (Rig 2026-12-22: a raider given the synths' baton 0023F492 never held it and fought with bare fists, 000C2C27, which put
# nothing on anybody: no count could rise in any game.) The player's swing is a Wounding super sledge, whose bleed takes health.
# Steps (STEPS picks some of them), one line each:
#   npc     the host's ghouls attack a raider of the VM's game that is held still, bare-handed and tough. The VM's game has our copies
#           of a friend's NPCs (the ghouls) hitting an NPC of its own: at least one radiation refused there, and none landed on it.
#   us      a ghoul of the host's fights the VM's player. Its copy's radiation lands on them (at least one landed, none refused).
#   swing   the VM's player swings the sledge at the host's player (dev click: real attacks). At least one swing reaches them in the
#           host's game, no effect follows it (the engine's hit event of an effect names no weapon) and they lose no health.
#   freeze  the VM's player sprays a raider of the host's with a Cryolator. The freeze counts up on the raider in the host's game,
#           which is where it has to happen, and what the VM's player did to its health is the same in both games after 8 s.
# REPRO: YES when a step's check fails, NO when all hold. VOID when a scene was not reached: nobody hit anybody, the blows were
# not of a weapon with an effect, or the build has no replayedEffects counts (it is older than the fix).
# The counts are of effects asked for at the target: "landed" is let through, and the game may still say no to it (a resistance).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1                     # a plan reads the verdict as the exit code: 0 NO, 1 YES, 2 VOID
STEPS=${STEPS:-npc us swing freeze}
RAIDER=001AE38D                      # a plain raider
GHOUL=0022B62D                       # LvlFeralGhoulNoLegendary: a feral ghoul attacks raiders and players by itself
CLAWS=000C2C2C                       # UnarmedFeralGhoul, their race's: its enchantment 000DB3B2 always puts 001CD034 on (Rads, 5 s)
GHOULS=${GHOULS:-3}
SLEDGE=000FF964; WOUNDING=001E7C20   # Super Sledge and the legendary mod whose bleed takes health
CODSWORTH=0001CA7D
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
# spawn <who> <base> <radius> [tough]: SPAWNED, that game's own reference, and SID, the session's id for it once it is shared
# tough: 3000 more health at once, in that game only
spawn() {
	local out; rmark "$1" spawn; out=$(dc "$1" "spawnenemies $2 1 $3"); SPAWNED=$(grep -oE 'ids=[0-9A-F]{8}' <<<"$out" | cut -d= -f2); SID=""
	[ -n "$SPAWNED" ] || verdict VOID "the $1's game placed no $2: $(cut -c1-160 <<<"$out")"
	on_end dc "$1" "console $SPAWNED.disable"
	[ "${4:-}" != tough ] || dc "$1" "console $SPAWNED.modav health 3000" >/dev/null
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
# shut_inspection <who> <what>: the game shows a special weapon just got in its inspection (ExamineMenu), which keeps every click
# until it is shut (rig, 2026-12-22: 0 attacks in 12 clicks)
shut_inspection() {
	local w=$1
	_shut() { ! dc "$w" menus | grep -oE "open=[^ ]*" | grep -q "ExamineMenu" || { dc "$w" "menu ExamineMenu hide" >/dev/null; return 1; }; }
	sleep 2; wait_for 15 _shut || verdict VOID "the $w's inspection of $2 stays open: $(dc "$w" menus | cut -c1-200)"
}
# sledge <who>: a Wounding super sledge in that player's hand, and its mod on the one their stand-in holds in the other's game
sledge() {
	local w=$1 o p; o=$(other_game "$1"); p=$2
	_lies() { SLEDGE_REF=$(dc "$w" 'refs 43 400 Super Sledge' | grep -oE 'FF[0-9A-F]{6}' | head -1); [ -n "$SLEDGE_REF" ]; }
	_has() { dc "$w" "itemmods $SLEDGE" | grep -q "$WOUNDING"; }
	_held() { dc "$o" "equipped $p" | grep -qE "mods\[$SLEDGE\]=[0-9A-F,]*$WOUNDING"; }
	dc "$w" "console player.removeitem $SLEDGE 99" >/dev/null; dc "$w" "console player.placeatme $SLEDGE 1" >/dev/null
	wait_for 10 _lies || verdict VOID "no super sledge beside the $w's player after placeatme: $(dc "$w" 'refs 43 400' | cut -c1-200)"
	dc "$w" "console $SLEDGE_REF.attachmod $WOUNDING" >/dev/null; sleep 1; dc "$w" "activate $SLEDGE_REF" >/dev/null
	wait_for 10 _has || verdict VOID "the $w's sledge has no Wounding mod: $(dc "$w" "itemmods $SLEDGE" | cut -c1-200)"
	shut_inspection "$w" "the sledge"
	dc "$w" "console player.equipitem $SLEDGE" >/dev/null
	wait_for 20 _held || verdict VOID "the $w's stand-in $p does not hold the Wounding sledge in the $o's game: $(dc "$o" "equipped $p" | cut -c1-300)"
}
gone() { local w=$1 r; shift; for r in "$@"; do dc "$w" "console $r.disable" >/dev/null; done; sleep 4; }
effects() { rsince "$1" step | grep -E "Puppets: (stand-in|mirrored NPC) .*(refused|landed)" | head -4 | sed "s/.*Puppets: /  $1| /" | cut -c1-200; }
wants() { [[ " $STEPS " == *" $1 "* ]]; }

for w in host vm; do dc $w focus >/dev/null; dc $w 'god on' >/dev/null; on_end dc $w 'god off'; done
place host -80560 89240 7790 45; place vm -80240 89560 7790 225; sleep 8
HOST_IN_VM=$(standin vm); VM_IN_HOST=$(standin host)
[ -n "$HOST_IN_VM" ] && [ -n "$VM_IN_HOST" ] || verdict VOID "no stand-in: the host has '$VM_IN_HOST', the VM '$HOST_IN_VM'"
say "set-up: both players in Sanctuary in god mode (console setpos, dev god), the host's stand-in in the VM's game $HOST_IN_VM, the VM's in the host's $VM_IN_HOST"

# Codsworth fights every hostile here, in both games: he would kill them, or draw them off
dc host "console $CODSWORTH.disable" >/dev/null; on_end dc host "console $CODSWORTH.enable"
dc vm "console $CODSWORTH.disable" >/dev/null; on_end dc vm "console $CODSWORTH.enable"

GH=(); GV=()   # the host's ghouls, and our copies of them in the VM's game
if wants npc || wants us; then
	for i in $(seq 1 "$GHOULS"); do
		spawn host $GHOUL 600 tough; GH+=("$SPAWNED"); copy vm "$SID"; GV+=("$COPY"); tough host "$SPAWNED" "$COPY"
	done
	say "set-up: the host's ghouls ${GH[*]}, 3000 more health each (console), in the VM's game ${GV[*]}"
fi
copies=$(IFS='|'; echo "${GV[*]}"); own=$(IFS='|'; echo "${GH[*]}")

if wants npc; then
	spawn vm $RAIDER 600 tough; T=$SPAWNED; copy host "$SID"; T_IN_HOST=$COPY; tough vm "$T" "$T_IN_HOST"
	dc vm "console $T.removeallitems" >/dev/null; dc vm "console $T.setrestrained 1" >/dev/null; dc host "console $T_IN_HOST.setrestrained 1" >/dev/null
	[ "$(field "$(dc vm "ghosts $T")" dead)" != true ] || verdict VOID "the VM's raider $T died before the scene"
	rmark vm step; rmark host step; R0=$(refused vm); L0=$(landed vm); HR0=$(refused host)
	for g in "${GH[@]}"; do dc host "console $g.stopcombat" >/dev/null; dc host "console $g.moveto $T_IN_HOST" >/dev/null; done; sleep 1
	for g in "${GH[@]}"; do dc host "console $g.startcombat $T_IN_HOST" >/dev/null; done
	say "npc: the ghouls moved to the host's copy $T_IN_HOST of the VM's raider $T, who is held still and bare-handed (console), and told to fight it (moveto, startcombat)"
	# first that the scene is one: the host's ghouls land blows, and with the weapon that radiates
	_claws() { rsince host step | grep -qE "hit on our copy $T_IN_HOST .* by ($own) .*weapon $CLAWS"; }
	scene_live "a ghoul of the host's hits the raider with its claws" 30 _claws
	_blow() { [ $(( $(refused vm) + $(landed vm) )) -gt $((R0 + L0)) ]; }
	scene_live "a ghoul's copy in the VM's game asks for its radiation on somebody" "$FIGHT" _blow
	sleep 10; r=$(($(refused vm) - R0)); l=$(($(landed vm) - L0)); hr=$(($(refused host) - HR0))
	say "npc: the VM's game refused $r effect(s) of the ghouls and let $l through (on its player, if any); the raider run by player $(field "$(dc vm "ghosts $T")" owner). The host's game refused $hr"
	effects vm; effects host
	[ "$r" -gt 0 ] || bad "npc: none of the ghouls' radiation was refused on the VM's raider"
	rsince vm step | grep -qE "mirrored NPC ($copies)'s effect .* on $T .*landed" && bad "npc: an effect of a ghoul's copy landed on an NPC of the VM's game"
	gone vm "$T"
fi

if wants us; then
	G=${GH[0]}; [ ${#GH[@]} -lt 2 ] || gone host "${GH[@]:1}"
	dc vm 'console player.modav health 3000' >/dev/null; on_end dc vm 'console player.modav health -3000'
	dc vm 'console player.restoreav health 10000' >/dev/null; dc vm 'god off' >/dev/null
	h0=$(hp_of vm 00000014)
	place host -79180 89600 7800 270; sleep 3   # a thousand units off, out of its reach: only the VM's player is there to hit
	dc host "console $G.stopcombat" >/dev/null; dc host "console $G.moveto $VM_IN_HOST" >/dev/null
	# counted from when nothing is refused any more: until here the ghoul fought the host's player, whose stand-in rightly takes none (rig, 2026-12-22)
	_quiet() { local q; q=$(refused vm); sleep 3; [ "$(refused vm)" = "$q" ]; }
	wait_for 30 _quiet || verdict VOID "the ghoul $G still fights somebody else: the VM's game goes on refusing its effects"
	rmark vm step; R0=$(refused vm); L0=$(landed vm); T0=$(n_of vm taken)
	dc host "console $G.startcombat $VM_IN_HOST" >/dev/null
	say "us: the ghoul $G moved to the VM's stand-in in the host's game and told to fight it; the VM's player out of god mode with 3000 more health (console)"
	_landed() { [ "$(landed vm)" -gt "$L0" ]; }
	wait_for "$FIGHT" _landed; sleep 6
	r=$(($(refused vm) - R0)); l=$(($(landed vm) - L0)); hits=$(($(n_of vm taken) - T0))
	say "us: $l of the ghoul's effects landed on the VM's player and $r were refused; $hits blow(s) of it reported to them; health $h0 to $(hp_of vm 00000014)"
	effects vm; dc vm 'god on' >/dev/null
	[ "$l" -gt 0 ] || [ "$r" -gt 0 ] || [ "$hits" -gt 0 ] || verdict VOID "the ghoul never hit the VM's player in $FIGHT s"
	{ [ "$l" -gt 0 ] && [ "$r" = 0 ]; } || bad "us: a ghoul of the host's no longer irradiates the VM's player ($l landed, $r refused)"
	gone host "$G"
	place host -80560 89240 7790 45; sleep 3
elif [ ${#GH[@]} -gt 0 ]; then gone host "${GH[@]}"; fi

if wants swing; then
	sledge vm "$VM_IN_HOST"; dc vm 'draw on' >/dev/null; on_end dc vm 'draw off'
	place vm -80490 89310 7790 225; sleep 4   # 99 units off, face to face
	# can the VM's player swing at all? net status shots= counts its attacks (its animation graph's): none counted is the rig's input, not a miss
	sw() { say "swing: $1: the VM: shots=$(n_of vm shots) | $(dc vm focus | cut -c1-220) | $(dc vm menus | cut -c1-160) | $(dc vm crosshair | cut -c1-120) | $(dc vm pos | cut -c1-200)"; }
	dc vm focus >/dev/null; sleep 1; sw before; shots0=$(n_of vm shots)
	dc host 'god off' >/dev/null; sleep 1; h0=$(hp_of host 00000014); rmark host step; R0=$(refused host); L0=$(landed host)
	say "swing: the VM's player beside the host's with a Wounding super sledge (console placeatme, attachmod, setpos), the host's out of god mode; real clicks"
	_swings() { rsince host step | grep -cE "our player was hit by puppet [0-9A-F]+ \(weapon $SLEDGE,"; }
	_reached() { [ "$(_swings)" -gt 0 ]; }
	# Too few clicks of 80 ms become a swing (why isn't known; between two frames of the VM's game, perhaps): on 2026-12-22 and 23 the 12 clicks made 0, 1 and 2 attacks, and
	# two of the three runs never reached the host. So clicks of 80 and 250 ms in turn (a held one is a power attack), up to 24, until two
	# swings have reached the host's player; from the 13th on 25 units closer.
	clicks=0; for i in $(seq 1 24); do
		[ "$i" != 13 ] || { sw "after 12 clicks"; place vm -80508 89292 7790 225; sleep 2; }
		dc vm "turnto $HOST_IN_VM 300 aim" >/dev/null; sleep 0.4; dc vm focus >/dev/null; dc vm "click $((i % 2 ? 80 : 250))" >/dev/null; clicks=$i; sleep 1.6
		[ "$(_swings)" -lt 2 ] || break
	done
	sw "after $clicks clicks"; [ "$(n_of vm shots)" -gt "$shots0" ] || verdict VOID "the VM's player never attacked in $clicks clicks: $(dc vm menus | cut -c1-200)"; say "swing: $(( $(n_of vm shots) - shots0 )) attack(s) of the VM's player counted for $clicks clicks; the stand-in in the host's game: $(dc host "anim $VM_IN_HOST" | cut -c1-240)"
	sleep 4; h1=$(hp_of host 00000014); dc host 'god on' >/dev/null
	_reached || verdict VOID "no swing of $clicks clicks reached the host's player: $(rsince host step | grep -E 'our player was hit' | tail -2 | cut -c1-160)"
	s=$(rsince host step | grep -cE "our player was hit by puppet [0-9A-F]+ \(weapon $SLEDGE,"); e=$(rsince host step | grep -cE "our player was hit by puppet [0-9A-F]+ \(weapon 00000000,")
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
	shut_inspection vm "the Cryolator"; dc vm "console player.equipitem $CRYO" >/dev/null; sleep 3; dc vm 'draw on' >/dev/null; sleep 2; on_end dc vm 'draw off'
	dc vm focus >/dev/null; shots0=$(n_of vm shots); rmark host step; L0=$(landed host); most=0
	say "freeze: a raider of the host's, $F, held still (setrestrained), the VM's player 200 units off with a Cryolator (console additem, setpos); real clicks held 1.5 s"
	for i in 1 2 3 4 5 6; do
		dc vm "turnto $F_IN_VM 300 aim" >/dev/null; sleep 0.4; dc vm 'click 1500' >/dev/null; sleep 1.8
		v=$(dc host "av $F $FREEZE_AV" | grep -oE -- '-?[0-9]+' | tail -1); is_int "$v" && [ "$v" -gt "$most" ] && most=$v
	done
	shots=$(($(n_of vm shots) - shots0)); say "freeze: $shots attack(s) of the VM's player counted for 6 clicks; its hands: $(dc vm "equipped 14" | cut -c1-200); $(dc vm menus | cut -c1-140); $(dc vm crosshair | cut -c1-100)"
	hits=$(rsince host step | grep -cE "puppet [0-9A-F]+ hit actor $F "); l=$(($(landed host) - L0)); lost=$(rsince host step | grep -cE "effect 0018C354 .* on $F .*refused")
	sleep 8
	# the settlement shoots at the raider meanwhile, and a report of that is up to a second old: the two agree at some moment when nothing is lost
	_same() { hh=$(hp_of host "$F"); hv=$(hp_of vm "$F_IN_VM"); awk -v a="$hh" -v b="$hv" 'BEGIN { d = a - b; if (d < 0) d = -d; exit !(a != "" && b != "" && d <= 1) }'; }
	wait_for 15 _same; same=$?
	say "freeze: the raider's freeze value reached $most in the host's game, $l effect(s) landed there; its health is $hh in the host's game and $hv in the VM's"
	effects host
	[ "$l" -gt 0 ] || [ "$most" -gt 0 ] || [ "$hits" -gt 0 ] || verdict VOID "the VM's spray never reached the raider in the host's game"
	{ [ "$most" -gt 0 ] && [ "$lost" = 0 ]; } || bad "freeze: a friend's Cryolator no longer freezes a raider of the host's (value $most, $lost refused)"
	[ "$same" = 0 ] || bad "freeze: the raider's health differs between the games ($hh and $hv)"
	gone host "$F"
fi

rkeep host replayed-effects; rkeep vm replayed-effects
[ -n "$BAD" ] && verdict YES "a replayed hit's effect is not once:$BAD"
verdict NO "each step held ($STEPS)"
