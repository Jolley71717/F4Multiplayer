#!/bin/bash
# automatron-caravan.sh: Automatron's caravan (Mechanical Menace, DLC01MQ01) must be at its campsite when the player gets there: Ada
# and her caravan's robots (Porter and Hurtz alive, Turing dead) beside the dead caravan hands. A Nexus report on 0.29.6: Ada and the
# caravan's robots were gone, the dead humans and the Mechanist's robots there, and the questline could not go on (0.28.1 was fine).
#
# How the game puts them there (DLCRobot.esm): DLC01MQ01's stage 2100 (the distress signal heard), with the campsite's marker not
# loaded, sets DLC01MQ01Caravan's 10, whose fragment enables Ada's placed reference (alias Ada, TryToEnable), the clutter, the fire
# and the actors' enable marker (DLC01Caravan_ActorsEnableMarker, the enable parent of Porter, Hurtz, Turing and the four dead hands).
# With MODE=solo|vm|host (who sets the stage; solo = the host's game out of any session):
#   1. Both games (one for solo) freshly loaded by rig.sh join (or `coc` from the main menu for solo) with DLC01MQ01 short of 2100
#      and Ada's reference disabled; else VOID.
#   2. The trigger's game sets DLC01MQ01 10 then 2100 by console (said: it stands for the radio's distress signal heard far from the
#      campsite, which the fresh characters of the rig never heard). In a session the friend's game must take 2100 (DLC01MQ01 is a
#      shared side quest) within 60 s; else VOID.
#   3. Each player is placed three cells west of the campsite by console (cow Commonwealth -4 5, said: outside the loaded grid, so
#      the campsite is loaded by the walk) and walks there with the virtual pad (real movement) by WAYPOINTS, around the ruins in the
#      way; both players walk together in a session (WALKERS=host or vm: that player alone, the other staying at Sanctuary).
#      SAVELOAD=<who...>: those games save (real F5) and load it (real F9) before the walk, as a game that saved on the way.
#   4. After SETTLE seconds at the campsite, in each game whose player is there: Ada (0100FF12), Porter (0100FF83), Hurtz (0100FF0F)
#      and Turing (0100FF0B, a placed reference loaded with its cell) must exist, be enabled and not deleted, have 3D, and stand within
#      NEAR units of the campsite's marker (5000: Hurtz chased a Mechanist bot 3400 units off in one run); the dead hand 0100FF09 is
#      the control (the report has the dead humans there). Any of the four missing in either game: REPRO: YES. All there: NO.
#   5. The plugin logs since the stage are searched for every line naming the four references (kept as touched-<who>.log).
# Fresh characters need fresh session files too: a game hosting with the session file of an earlier run catches up on its stages.
# The ids assume DLCRobot.esm at load index 01 (the rig's: ROBOT overrides). Changes both games' state: run on the fresh characters
# of rig.sh join (or a throwaway save), never on a player's own save.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
MODE=${MODE:-vm}
ROBOT=${ROBOT:-01}
SETTLE=${SETTLE:-20}
SAVELOAD=${SAVELOAD:-}
NEAR=${NEAR:-5000}
START_CELL=${START_CELL:-"-4 5"}
WAYPOINTS=${WAYPOINTS:-"-5611,22560 -5611,24500 -4400,24300 -3000,23500"}   # north of the rocks at (-4900,23550), where the old route (-4500,23300) stuck
run_cap 1200
MQ01=${ROBOT}000806; CARAVAN=${ROBOT}00FF87; MARKER=${ROBOT}00FF89
ADA=${ROBOT}00FF12; PORTER=${ROBOT}00FF83; HURTZ=${ROBOT}00FF0F; TURING=${ROBOT}00FF0B; HAND=${ROBOT}00FF09
WANT="$ADA:Ada $PORTER:Porter $HURTZ:Hurtz $TURING:Turing"
case "$MODE" in
	solo) GAMES="host"; TRIGGER=host ;;
	vm) GAMES="host vm"; TRIGGER=vm ;;
	host) GAMES="host vm"; TRIGGER=host ;;
	*) verdict VOID "MODE must be solo, vm or host" ;;
esac
WALKERS=${WALKERS:-$GAMES}   # the players who go to the campsite (the others stay where they are)
say "mode=$MODE: $TRIGGER's game sets the stage; games: $GAMES; to the campsite: $WALKERS"

stages_done() { dc "$1" "stages $2" | grep -oE 'done\([0-9]+\)=[0-9,]*' | cut -d= -f2; }
has_stage() { tr ',' '\n' <<<"$(stages_done "$1" "$2")" | grep -qx "$3"; }
ref_line() { dc "$1" "refinfo $2"; }

# 1. preflight
for w in $GAMES; do
	wait_ingame "$w" 5 || verdict VOID "$w is not in the game"
done
if [ "$MODE" = solo ]; then
	grep -q "status=joined" <<<"$(dc vm "net status")" && verdict VOID "solo: the VM is in the host's session (its game at the menu, or net leave, first)"
	say "solo: the host's game alone ($(dc host "net status" | grep -oE "status=[a-z]+ id=[0-9]+ hosting=[a-z]+"); no friend joined)"
else
	need_session
fi
for w in $GAMES; do
	has_stage "$w" "$MQ01" 2100 && verdict VOID "$w has DLC01MQ01 2100 done already: load fresh characters (rig.sh join)"
	[ "$(field "$(ref_line "$w" "$ADA")" disabled)" = true ] || verdict VOID "$w's Ada ($ADA) is not a disabled reference here: $(ref_line "$w" "$ADA" | cut -c1-120)"
	rmark "$w" run
done
on_end dc host "pad unplug"
[ "$MODE" = solo ] || on_end dc vm "pad unplug"

# 2. the distress signal (console, said)
say "set-up: $TRIGGER sets DLC01MQ01 ($MQ01) 10 and 2100 by console: the distress signal heard far from the campsite"
dc "$TRIGGER" "console setstage $MQ01 10" >/dev/null; sleep 2
dc "$TRIGGER" "console setstage $MQ01 2100" >/dev/null; sleep 3
scene_live "$TRIGGER set DLC01MQ01 2100 and its fragment started the caravan (DLC01MQ01Caravan 10)" 20 has_stage "$TRIGGER" "$CARAVAN" 10
for w in $GAMES; do
	[ "$w" = "$TRIGGER" ] && continue
	scene_live "$w took the friend's DLC01MQ01 2100" 60 has_stage "$w" "$MQ01" 2100
	say "$w: DLC01MQ01 done $(stages_done "$w" "$MQ01"), DLC01MQ01Caravan done $(stages_done "$w" "$CARAVAN"), Ada: $(ref_line "$w" "$ADA" | grep -oE 'disabled=[a-z]+')"
done

# 3. placed three cells west (console, said), then a real walk
for w in $WALKERS; do
	say "set-up: $w placed at Commonwealth $START_CELL by console (cow): outside the campsite's loaded grid"
	dc "$w" "console cow Commonwealth $START_CELL" >/dev/null
done
sleep 4
for w in $WALKERS; do wait_ingame "$w" 60 || verdict VOID "$w did not come out of the cow's load"; done
sleep 3
# SAVELOAD=<who...>: those games save and load there first (real F5, then F9: the quick save just made), as a player whose game
# saved on the way (an autosave at a cell change, a quicksave) and came back to it
for w in $SAVELOAD; do
	say "$w saves (real F5) and loads it (real F9) before the walk"
	rquicksave "$w" || verdict VOID "$w's quick save was not written"
	say "$w: $QUICK_SAVED"
	rquickload "$w" || verdict VOID "$w's quick load did not come back in the game"
	say "$w: $QUICK_LOADED"
	sleep 5
done
[ -n "$SAVELOAD" ] && [ "$MODE" != solo ] && need_session
for w in $WALKERS; do
	l=$(ref_line "$w" "$ADA"); say "$w before the walk: Ada 3d=$(field "$l" 3d) disabled=$(field "$l" disabled) at $(field "$l" x),$(field "$l" y)"
done
# walk_leg <who> <target...>: one leg of the route, tried again from a step aside (back, then left) when it ends stuck (a friend's
# stand-in walking the same route, a rock)
walk_leg() {
	local w=$1 r t; shift
	for t in 1 2 3; do
		r=$(bash "$RIG/walkto.sh" "$w" "$@" 2>&1 | tail -1); echo "$r"
		grep -q ': arrived ' <<<"$r" && return 0
		dc "$w" "key 0x53 700" >/dev/null; dc "$w" "key 0x41 900" >/dev/null; sleep 0.5
	done
	return 1
}
walk_route() {
	local w=$1 p
	[ "$w" = vm ] && sleep "${STAGGER:-6}"   # the two players a few seconds apart on the one route: never into each other
	for p in $WAYPOINTS; do walk_leg "$w" "${p%,*}" "${p#*,}" 1 250 90; done
	walk_leg "$w" "$MARKER" 1 400 90
	dc "$w" "pad unplug" >/dev/null
}
WALKS=""
for w in $WALKERS; do walk_route "$w" > "$REPRO_OUT/walk-$w.txt" & WALKS="$WALKS $!"; done
for p in $WALKS; do wait "$p"; done   # the walks alone: a bare wait would wait for the watchers too
for w in $WALKERS; do say "$w walk: $(tail -1 "$REPRO_OUT/walk-$w.txt")"; done
_there() { local d; d=$(dist_xy "$(pos_of "$1")" "$(dc "$1" "refinfo $MARKER" | grep -oE 'x=[-0-9.]+ y=[-0-9.]+' | sed 's/[xy]=//g')"); is_int "$d" && [ "$d" -le 1200 ]; }
for w in $WALKERS; do scene_live "$w's player walked to the campsite" 10 _there "$w"; done
sleep "$SETTLE"

# 4. who is at the campsite, in each game
MISSING=""
mpos=""
for w in $WALKERS; do
	mpos=$(dc "$w" "refinfo $MARKER" | grep -oE 'x=[-0-9.]+ y=[-0-9.]+' | sed 's/[xy]=//g')
	h=$(ref_line "$w" "$HAND")
	say "$w control: dead hand $HAND disabled=$(field "$h" disabled) 3d=$(field "$h" 3d) dead=$(field "$h" dead)"
	for e in $WANT; do
		id=${e%%:*}; name=${e#*:}
		l=$(ref_line "$w" "$id")
		if grep -q 'no such reference' <<<"$l" || [ -z "$(field "$l" ref)" ]; then
			MISSING="$MISSING $w:$name(no reference)"; say "$w: $name ($id) MISSING: no such reference"; continue
		fi
		d=$(dist_xy "$(field "$l" x) $(field "$l" y)" "$mpos")
		bad=""
		[ "$(field "$l" disabled)" = false ] || bad="$bad disabled"
		[ "$(field "$l" deleted)" = false ] || bad="$bad deleted"
		[ "$(field "$l" 3d)" = true ] || bad="$bad no-3d"
		{ is_int "$d" && [ "$d" -le "$NEAR" ]; } || bad="$bad ${d:-?}u-away"
		say "$w: $name ($id) disabled=$(field "$l" disabled) deleted=$(field "$l" deleted) 3d=$(field "$l" 3d) dead=$(field "$l" dead) ${d}u from the marker${bad:+ ->$bad}"
		[ -n "$bad" ] && MISSING="$MISSING $w:$name($(echo $bad | tr ' ' ','))"
	done
done

# 5. what touched them
for w in $GAMES; do
	rsince "$w" run | grep -E "${ADA}|${PORTER}|${HURTZ}|${TURING}|${ADA#??}|${PORTER#??}|${HURTZ#??}|${TURING#??}" > "$REPRO_OUT/touched-$w.log"
	say "$w: $(wc -l < "$REPRO_OUT/touched-$w.log") log line(s) name them; the first:"
	head -8 "$REPRO_OUT/touched-$w.log" | cut -c1-260 | while read -r x; do say "  $x"; done
	rsince "$w" run > "$REPRO_OUT/plugin-$w.log"
done
[ -n "$MISSING" ] && verdict YES "missing at the campsite:$MISSING"
verdict NO "Ada, Porter, Hurtz and Turing are at the campsite in $WALKERS"
