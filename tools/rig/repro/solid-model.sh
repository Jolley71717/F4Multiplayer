#!/bin/bash
# solid-model.sh [form | plugin:form] [person's base] [host | vm] (or SOLID_FORM, SOLID_PERSON and WHO; vm if not said): a TEST of the engine, never of a release. The dev command `solid` hangs a bare
# model with a collision body of its own and no reference behind it, parks it and moves it on a set path (SolidModel).
#
# QUESTION Can such a body stand in the world, be walked into, stood on, shot, struck and blown up, push people, and be taken off by a
#          save, a load and its cell going, without a crash, without harm to the player and without anybody left under the ground?
# SCENE    One game, one player, open and even ground: the player stands at the start and looks along 4000 free units, with 3000
#          free to the right. A save that isn't kept. No session is needed.
# INPUT    Walking, jumping, shooting, striking and throwing are the pad's. Set-up by console, said: the player's place on the roof and in the
#          way, the weapon and grenades, the person in the way.
# RESULT   Each scene's own numbers in one line, and "REPRO: NO" when none was bad (exit 0), "YES" with what was (exit 1), "VOID" (exit 2) when a
#          scene could not be made. That game's log has a line for every frame ("SolidModel: t=").
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 1500
BASE=${1:-${SOLID_FORM:-}}; PERSON=${2:-${SOLID_PERSON:-}}; W=${3:-${WHO:-vm}}; BAD=""
case $W in host|vm) ;; *) verdict VOID "the game is host or vm, not $W" ;; esac
[ -n "$BASE" ] || verdict VOID "usage: solid-model.sh <form | plugin:form> [person's base]"
bad() { BAD="$BAD $1;"; say "BAD $1"; }
so() { dc $W "solid $*"; }
sf() { field "$(so)" "$1"; }
calc() { awk "BEGIN { printf \"%.0f\", $1 }"; }
less() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a != "" && b != "" && a + 0 < b + 0) }'; }
alive() { dc $W status | grep -q 'ingame=true'; }
put_player() { local a; for a in "x $1" "y $2" "z $3"; do dc $W "console player.setpos $a" >/dev/null; done; }
steady() { [ "$(sf ready)" = true ] && [ "$(sf inWorld)" = true ]; }
# scene <name>: its numbers, and what is bad in any scene
scene() {
	local s z g; alive || { rkeep $W dead; verdict YES "$BAD the game was gone after: $1"; }
	s=$(so); say "$1: $(grep -oE '(inWorld|added|lost|onIt|bumped|hpFirst|hpLow|playerFast|gapMost|v)=[^ ]*' <<<"$s" | paste -sd' ' -)"
	less "$(field "$s" hpLow)" "$(awk -v a="$(field "$s" hpFirst)" 'BEGIN { print a - 0.5 }')" && bad "$1: the player lost health ($(field "$s" hpFirst) to $(field "$s" hpLow))"
	z=$(field "$(dc $W pos)" z); g=$(field "$s" z); less "$z" "$(calc "$g - 300")" && bad "$1: the player is under the ground ($z, the model at $g)"
	so reset >/dev/null
}
again() { wait_for 20 steady || verdict VOID "$BAD the model is not in the physics ($(so))"; }

alive || verdict VOID "the game on $W is not in the world"
on_end dc $W "solid off"; on_end dc $W "pad unplug"
P=$(dc $W pos); X=$(field "$P" x); Y=$(field "$P" y); Z=$(field "$P" z); say "start at $X $Y $Z"
back() { dc $W "pad unplug" >/dev/null; put_player "$X" "$Y" "$(calc "$Z + 10")"; sleep 1; }
R=$(so put "$BASE" 700); say "$R"; grep -q '^solid: ' <<<"$R" || verdict VOID "no model: $R"
again; H=$(sf heading); MX=$(sf x); MY=$(sf y); MZ=$(sf z); TOP=$(sf boundTop)
ahead() { calc "$MX + sin($H) * $1"; }; aheady() { calc "$MY + cos($H) * $1"; }

# a. parked
dc $W "pad stick l 0 1 4000" >/dev/null; sleep 5
s=$(so); [ "$(field "$s" bumped)" != 0 ] || say "note: the engine never named it as what the player bumped"
D=$(dist_xy "$(pos_of $W)" "$MX $MY"); say "walked at it for 4 s: $D from its middle"
F=$(dist_xy "$(pos_of $W)" "$X $Y"); less 1000 "$F" && bad "the player walked through it ($F from the start)"
scene "parked, walked into"
back; dc $W "console player.additem 00004822 1" >/dev/null; dc $W "console player.additem 0001F276 60" >/dev/null; dc $W "console player.equipitem 00004822" >/dev/null; sleep 3
for _ in 1 2 3 4 5; do dc $W "pad trigger r 1 150" >/dev/null; sleep 0.7; done; scene "parked, shot at five times"
dc $W "pad stick l 0 1 3000" >/dev/null; sleep 4
for _ in 1 2 3; do dc $W "pad button rb 150" >/dev/null; sleep 1.5; done; scene "parked, struck three times with the gun's butt"
back; dc $W "console player.additem 000EEBED 3" >/dev/null; dc $W "console player.equipitem 000EEBED" >/dev/null; sleep 2
dc $W "pad button rb 1000" >/dev/null; sleep 7; scene "parked, a grenade thrown at it"
put_player "$MX" "$MY" "$(calc "$TOP + 20")"; sleep 4; s=$(so); T=$(field "$(dc $W pos)" z)
if [ "$(field "$s" onIt)" != 0 ]; then say "stands on it at $T (its ground is $MZ)"; else say "note: the engine never named it as what the player stands on (at $T)"; fi
less "$T" "$(calc "$MZ + 40")" && bad "the player fell off or through the parked model"
dc $W "pad button y 150" >/dev/null; sleep 3; scene "parked, stood on, a jump on it"

# b. moving: on its roof, on the straight and round, then in its way
ride() {   # <what> <km/h> <size>
	back; so stop >/dev/null; sleep 1; again; put_player "$(sf x)" "$(sf y)" "$(calc "$(sf boundTop) + 20")"; sleep 3; so reset >/dev/null
	say "$(so "$1" "$2" "$3")"; sleep 14; local s; s=$(so)
	local off; off=$(dist_xy "$(pos_of $W)" "$(field "$s" x) $(field "$s" y)")
	say "on its roof, $1 at $2 km/h, after 14 s: $off from its middle, on it for $(field "$s" onIt) of $(field "$s" frames) frames"
	scene "on its roof, $1 at $2 km/h"
}
so stop >/dev/null; sleep 1
for v in 10 60 100; do ride line $v 3000; so stop >/dev/null; sleep 1; again; ride circle $v 1200; done

for v in 10 60 100; do
	so stop >/dev/null; sleep 1; so off >/dev/null; back; so put "$BASE" 700 >/dev/null; again; H=$(sf heading); MX=$(sf x); MY=$(sf y); MZ=$(sf z)
	put_player "$(ahead 1500)" "$(aheady 1500)" "$(calc "$MZ + 20")"; sleep 1; so reset >/dev/null; so line $v 3000 >/dev/null
	A=$(pos_of $W); sleep $([ $v = 10 ] && echo 20 || echo 9); say "in its way at $v km/h: pushed $(dist_xy "$A" "$(pos_of $W)")"; scene "in its way at $v km/h"
done

# c. a person in its way
if [ -n "$PERSON" ]; then
	so off >/dev/null; back; so put "$BASE" 700 >/dev/null; again; H=$(sf heading); MX=$(sf x); MY=$(sf y); MZ=$(sf z)
	N=$(field "$(dc $W "spawn $PERSON 300")" ref); [ -n "$N" ] || verdict VOID "$BAD no person could be made"
	on_end dc $W "console $N.disable"
	dc $W "console $N.setav aggression 0" >/dev/null; dc $W "console $N.stopcombat" >/dev/null   # its shots would count as harm by the model
	dc $W "console $N.setrestrained 1" >/dev/null; for a in "x $(ahead 1500)" "y $(aheady 1500)" "z $(calc "$MZ + 20")"; do dc $W "console $N.setpos $a" >/dev/null; done; sleep 2
	n0=$(dc $W "refinfo $N"); so line 60 3000 >/dev/null; sleep 9; n1=$(dc $W "refinfo $N")
	say "a person in its way at 60 km/h: from $(field "$n0" x) $(field "$n0" y) $(field "$n0" z) hp=$(field "$n0" hp) to $(field "$n1" x) $(field "$n1" y) $(field "$n1" z) hp=$(field "$n1" hp)"
	scene "a person in its way"
fi

# d. a save and a load with it there, standing on it (never on the host's PC: its saves are the user's own); then its cell goes
so off >/dev/null; back; so put "$BASE" 700 >/dev/null; again; put_player "$(sf x)" "$(sf y)" "$(calc "$(sf boundTop) + 20")"; sleep 3
if [ $W = host ]; then say "left out: the save and the load, which are never made on the host's PC"
else
so reset >/dev/null
if rquicksave $W; then sleep 3; s=$(so); steady && [ "$(field "$s" added)$(field "$s" lost)$(field "$s" hangs)" = 000 ] || bad "it did not stay in the physics through a save ($s)"; scene "a save, stood on it"; else verdict VOID "$BAD the quick save was not written"; fi
so circle 60 1200 >/dev/null; sleep 5
if rquickload $W; then so | grep -q 'solid: none' || bad "still there after a load ($(so))"; alive || verdict YES "$BAD the game was gone after the load"; say "a load while it moved: gone, the game goes on"; else bad "the quick load did not run"; fi
rsince $W quickload | grep 'SolidModel: before a load' | tail -1 | while IFS= read -r l; do say "$l"; done
fi
back; so put "$BASE" 700 >/dev/null; again; say "its cell goes: by console into the Memory Den"
dc $W "console coc GoodneighborTheMemoryDen" >/dev/null; sleep 8; wait_ingame $W 60 || verdict YES "$BAD the game did not come back from the way out of its cell"
[ "$(sf inWorld)" = false ] && [ "$(sf hung)" = false ] || bad "still in the physics from another place ($(so))"
sleep 5; alive || verdict YES "$BAD the game was gone after its cell went"
rkeep $W solid; say "every frame: $REPRO_OUT/solid-$W.log ($(grep -c 'SolidModel: t=' "$REPRO_OUT/solid-$W.log") lines)"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "no crash, no harm, nobody under the ground; the lines above say how it rides and pushes"
