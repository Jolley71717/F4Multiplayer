#!/bin/bash
# ghoul-pack-marker.sh [vm|host]: a ghoul pack that a trigger wakes through its enable marker, woken by one player's walk, must
# come on in the other player's game too. The marker is off in Fallout4.esm; a trigger switches it on in the game of the player
# who walks through it (dungeon quests and their triggers are each game's own), and only its own reset script
# (DefaultDisableRefOnLoadOrReset) turns it off again. The other game switches its copy of the marker on when the friend's
# ghouls run (NpcSync::SwitchOn, EnableChain.h). Up to 0.29.6 it refused when another plugin changed the marker or a ghoul (the
# Unofficial Patch), when a script of the game turns the marker off (its reset script counted), with sStory = own, and after
# three tries: one player fought ghouls the other could not see (GitHub issue 862).
#   1. Both players are moved to START by console (player.moveto, said; the marker by default, which puts them in the store's
#      entrance room), god mode on. The marker must be off in both games, with live ghouls under it (dev enablechain lists what
#      it switches; a build without it, 0.29.6, reads the ghouls the records give, KIDS below, with refinfo); the plan each game
#      would make for the first ghoul is logged when enablechain is there.
#   2. Both must stand away from the triggers (south of TRIG_Y), and the marker must still be off in both: the arrival woke
#      nothing.
#   3. The waker (the VM's player by default, as in the report: the host never saw the ghouls) walks (the pad) the route through
#      the trigger chain the marker's records set (ROUTES below), until the marker is on in the waker's game. The other player
#      stands still in the entrance room, so their own game's trigger never fires (the triggers take the player only).
#   4. For SEE_S seconds the other game is read: every live ghoul under the marker must be on there.
# The trigger chain (Fallout4.esm, cell 000320A2 Super Duper Mart): each trigger is a DefaultEnableDisableTrigger (0004946F,
# DefaultEnableDisableTrigScript: OnTriggerEnter by the player only, PlayerTriggerOnly's default, enables its linked ref).
#   DN068_FrontTriggerEnabler 000EF10D at (365, 71), half 582 x 230, on: enables the trigger 000EF10A (off in its plugin)
#   000EF10A at (444, 474), half 499 x 128: enables DN068_GhoulFrontEnabler 000EF108 (ghouls 000EF111-3, in the front room)
#   DN068_BackTriggerEnabler 000EF10C at (452, 519), half 499 x 157, on: enables the trigger 000EF10B (off in its plugin)
#   000EF10B at (449, 230), half 526 x 88: enables DN068_GhoulBackEnabler 000EF109 (ghouls 000EF115-7, at the back)
# So walking in from the front through 000EF10D into 000EF10A wakes the front pack behind the player, and walking on north
# through 000EF10C and back south through 000EF10B wakes the back pack. A walk to the ghouls' own spots never crosses them (the
# 2026-12-07 VOIDs). The pad steers in a straight line: ROUTES are straight legs that stay on the cell's navmesh (NAVM 000EE60B)
# with 30 u to spare on each side, from the entrance room up the widest aisle (x = 780; the one at x = 540 is too tight for the
# pad's turns).
# REPRO: YES when a live ghoul the waker's game runs stays off in the other game for SEE_S s (the log's "is off here but its
# owner's copy is running; result: ..." says why). NO when every one comes on. VOID when the scene could not be made: the marker
# already on or the ghouls dead in a save (a fresh coc character), the arrival woke it, or the waker's walk woke nothing in
# WAKE_S s.
# MARKER: 000EF108 (default) or 000EF109; other trigger-woken packs (DisabledParents::RESETS) have no route here. Up to 0.29.6 the
# other game refused when another plugin changed the marker or a ghoul (the Unofficial Patch): the rig has no Unofficial Patch,
# so this tests the vanilla path only. The woken ghouls stay in both games' state until the cell resets: a fresh coc character
# per run.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
WAKER=${1:-vm}
case "$WAKER" in vm|host) ;; *) echo "usage: ghoul-pack-marker.sh [vm|host]"; exit 2 ;; esac
OTHER=$(other_game "$WAKER")
MARKER=${MARKER:-000EF108}  # DN068_GhoulFrontEnabler: off in its plugin, three ghouls, only its reset script turns it off
START=${START:-$MARKER}
WAKE_S=${WAKE_S:-180}       # the waker's walks, at most
SEE_S=${SEE_S:-45}          # the other game's three tries come 5 s apart from the first state: 45 s is the first round and more
TRIG_Y=${TRIG_Y:--400}      # south of every trigger of the chain (000EF10D starts at y = -159)
# the ghouls the records put under each marker (their XESP), for a build without dev enablechain
declare -A KIDS=([000EF108]="000EF111 000EF112 000EF113" [000EF109]="000EF115 000EF116 000EF117")
# the walk from the entrance room through the chain, by the navmesh (x,y waypoints): the front pack through 000EF10D into
# 000EF10A; the back pack on through 000EF10C, then back south through 000EF10B (turned in the open floor north of it: the pad
# turns in an arc)
IN="1561,-1563 1159,-1324 780,-1270 780,-100 536,28 394,164 70,293 59,419"
declare -A ROUTES=([000EF108]="$IN 444,500" [000EF109]="$IN 100,480 70,293 64,159 64,-40")
[ -n "${ROUTES[$MARKER]}" ] || { echo "ghoul-pack-marker.sh: no route through the trigger chain of $MARKER (000EF108 or 000EF109)"; exit 2; }
run_cap 1500
need_session

HAS_CHAIN=1
chain() { dc "$1" "enablechain $2"; }
refinfo() { dc "$1" "refinfo $2"; }
marker_off() { [ "$(field "$(refinfo "$1" "$MARKER")" disabled)" = true ]; }
marker_on() { [ "$(field "$(refinfo "$1" "$MARKER")" disabled)" = false ]; }
# ghouls <who>: the live actors the marker switches in that game (dev enablechain's kids, those marked :npc and not :dead; without
# it the records' KIDS that refinfo reads as alive there)
ghouls() {
	if [ "$HAS_CHAIN" = 1 ]; then field "$(chain "$1" "$MARKER")" kids | tr '+' '\n' | grep -E ':npc' | grep -v ':dead' | cut -d: -f1; return; fi
	local g i; for g in ${KIDS[$MARKER]}; do i=$(refinfo "$1" "$g"); [ "$(field "$i" deleted)" != true ] && [ "$(field "$i" dead)" != true ] && [ -n "$(field "$i" disabled)" ] && echo "$g"; done
}
xy_of() { local i; i=$(refinfo "$1" "$2"); echo "$(field "$i" x) $(field "$i" y)"; }
off_in() { [ "$(field "$(refinfo "$1" "$2")" disabled)" = true ]; }
# still_off <who>: the ghouls of GHOULS still off in that game (none: all came on)
still_off() { local g; for g in $GHOULS; do off_in "$1" "$g" && echo "$g"; done; }
_all_on() { [ -z "$(still_off "$OTHER")" ]; }
_woken() { marker_on "$WAKER"; }
y_of() { local y; y=$(field "$(dc "$1" pos)" y); echo "${y%.*}"; }

# 1. both players at START, god mode on
for w in host vm; do dc "$w" 'god on' >/dev/null; done
on_end dc host 'god on'
on_end dc vm 'god on'
for w in $OTHER $WAKER; do
	say "set-up: $w goes to $START (console player.moveto $START)"
	dc "$w" focus >/dev/null; dc "$w" "console player.moveto $START" >/dev/null; sleep 12
	wait_ingame "$w" 90 || verdict VOID "$w is not in the game after the move"
done
sleep 5
case "$(chain host "$MARKER")" in *"unknown command"*) HAS_CHAIN=0; say "set-up: this build has no dev enablechain: the ghouls are the records' (${KIDS[$MARKER]}), read with refinfo";; esac
for w in host vm; do
	[ "$HAS_CHAIN" = 1 ] && say "set-up: the $w's marker: $(chain "$w" "$MARKER" | cut -c1-400)"
	say "set-up: the $w's marker by refinfo: $(refinfo "$w" "$MARKER" | grep -oE '(disabled|deleted)=[^ ]*' | paste -sd' ' -)"
	say "set-up: the $w is at $(dc "$w" status | grep -oE "cell=[0-9A-F]+|location=[0-9A-F]+ '[^']*'" | paste -sd' ' -) ($(pos_of "$w"))"
done
for w in host vm; do
	[ "$(field "$(dc "$w" status)" cell)" = 000320A2 ] || verdict VOID "the $w is not in Super Duper Mart's cell 000320A2 after the move ($(dc "$w" status | grep -oE 'cell=[0-9A-F]+'))"
	marker_off "$w" || verdict VOID "the marker $MARKER is on in the $w's game already (woken in its save, or by the arrival at $START): a fresh coc character"
done
GHOULS=$(ghouls "$WAKER"); THEIRS=$(ghouls "$OTHER")
[ -n "$GHOULS" ] || verdict VOID "no live actor under the marker $MARKER in the $WAKER's game (dead in its save, or its cell not loaded)"
[ -n "$THEIRS" ] || verdict VOID "no live actor under the marker $MARKER in the $OTHER's game (dead in its save, or its cell not loaded)"
FIRST=$(head -1 <<<"$GHOULS")
if [ "$HAS_CHAIN" = 1 ]; then
	for w in host vm; do say "set-up: what the $w's game would do to switch $FIRST on (nothing switched): $(chain "$w" "$FIRST" | grep -oE 'verdict=.*' | cut -c1-300)"; done
fi
say "set-up: the ghouls under $MARKER in the $WAKER's game: $(echo $GHOULS); in the $OTHER's: $(echo $THEIRS)"

# 2. both away from the triggers, the marker still off
for w in host vm; do
	y=$(y_of "$w"); is_int "$y" || verdict VOID "the $w's position can't be read"
	[ "$y" -lt "$TRIG_Y" ] || verdict VOID "the $w stands at y = $y, inside or past the trigger chain (south of $TRIG_Y wanted): another START"
	marker_off "$w" || verdict VOID "the arrival woke the marker $MARKER in the $w's game: another START"
done
say "set-up: both stand south of the triggers (the $OTHER at $(pos_of "$OTHER"), the $WAKER at $(pos_of "$WAKER")); the marker is off in both"
rmark host wake; rmark vm wake

# 3. the waker walks the route through the trigger chain; the other stands still
t0=$SECONDS; n=0
for wp in ${ROUTES[$MARKER]}; do
	marker_on "$WAKER" && break
	[ $((SECONDS - t0)) -ge "$WAKE_S" ] && break
	n=$((n + 1))
	rwalk "$WAKER" ${wp%,*} ${wp#*,} 40 || say "the walk to waypoint $n ($wp) ended short ($WALKED)"
	say "the $WAKER walked (the pad) to waypoint $n ($wp): at $(pos_of "$WAKER"); the marker in its game: $(field "$(refinfo "$WAKER" "$MARKER")" disabled | sed 's/true/off/; s/false/on/')"
done
scene_live "the $WAKER's walk woke the ghoul pack (the marker $MARKER is on in its game)" 15 _woken
say "the marker is on in the $WAKER's game after $((SECONDS - t0)) s; the $OTHER's game: marker $(field "$(refinfo "$OTHER" "$MARKER")" disabled | sed 's/true/off/; s/false/on/'), the $OTHER at $(pos_of "$OTHER") (stood still)"

# 4. the other game must have them on too
t1=$SECONDS
if wait_for "$SEE_S" _all_on; then OK=1; else OK=0; fi
took=$((SECONDS - t1))
for g in $GHOULS; do
	say "  $g: the $WAKER's $(dc "$WAKER" "refinfo $g" | grep -oE '(disabled|owner|dead)=[^ ]*' | paste -sd' ' -); the $OTHER's $(dc "$OTHER" "refinfo $g" | grep -oE '(disabled|owner|dead)=[^ ]*' | paste -sd' ' -)"
done
rsince "$OTHER" wake | grep -aE "NpcSync: .*(is off here|last try of|still off here|leaving .* off)|WorldSync: .* is off here" | tail -12 | sed "s/^/  $OTHER| /" | tee -a "$REPRO_OUT/run.log"
rsince "$OTHER" wake | grep -aq "a plugin outside the game's own files changes a link" && say "the $OTHER's game names a plugin that changes a link of the chain (the Unofficial Patch, say)"
say "net status, the $OTHER: $(dc "$OTHER" 'net status' | grep -oE '(switchedOn|gaveUp|keptOffStory)=[^ ]*' | paste -sd' ' -)"
rkeep host ghoul-pack-marker; rkeep vm ghoul-pack-marker
if [ "$OK" = 1 ]; then
	verdict NO "every live ghoul under $MARKER that the $WAKER's walk woke came on in the $OTHER's game too, within $took s"
fi
verdict YES "ghouls woken in the $WAKER's game stayed off in the $OTHER's for $SEE_S s: $(still_off "$OTHER" | paste -sd' ' -) (the $OTHER's log above says why)"
