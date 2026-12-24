#!/bin/bash
# standin-pa-climb-joined.sh [rounds] [drivers]: a friend climbs into power armor and out of it; does their stand-in climb with them in the
# other game, rather than change at once (src/game/StandInClimb.h)? Judged from both sides: the VM's player drives while the host
# watches, then the host's drives while the VM watches.
# drivers: "vm host" (the default, or $DRIVERS), or one of them alone.
# Both games joined first (rig.sh join). Each round, for each driver:
#   1. Both to Sanctuary (console coc) and to step_pa's clear spot, the watcher about 450 units off and facing the driver (console
#      placement to reach the scene, said). God mode is left as it is.
#   2. new: a frame placed by the driver's console (placeatme 0004A9C1), into it by a real E (steps.sh pa_get_in).
#   3. A short real walk in the suit (W), after which the stand-in must have followed.
#   4. out: the real E held (state.sh pa_climb_out). In even rounds the watcher is first put to the driver's right (console placement):
#      from the front the suit hides the one who climbed out of it, and whether they have their gun in hand.
#      The driver has the plain 10mm in hand before each climb in. Once they are out, the stand-in must hold it or have it away as
#      they do in their own game, then again once the driver has drawn it (the dev channel draws it, said).
#   5. again: the driver gets into the same frame, by a real E, and out again. This is the frame they left parked, with the pieces they wore.
# What the watcher's own plugin log says decides each climb, with how long it took. The watcher's window is left in front during the
# climbs only when the driver is the VM (the host's screen is the film's then); film each watcher's game from outside this script.
# REPRO: NO when every climb in and out was played by the stand-in to its end, with the stand-in in step with its friend after it
# and no crash; YES when any was switched at once, was stopped, never ended or ended away from its friend (each said);
# VOID when no driver got into a frame by a real E.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/crashlib.sh"
ROUNDS=${1:-1}; DRIVERS=${2:-${DRIVERS:-vm host}}; NEAR=${NEAR:-120}; WALK_MS=${WALK_MS:-1500}
run_cap 2400; REPRO_YES_EXIT=1   # a plan's `expect exit 0` fails on a YES
need_session
. "$RIG/assert.sh" >/dev/null 2>&1   # keys_seen, rig_input_ready, healed
. "$RIG/state.sh"                    # pa_in, pa_climb_out
. "$RIG/steps.sh"                    # pa_get_in, _pa_frames_off
CH0=$(crash_list_host); CV0=$(crash_list_vm)
DRIVER=""
tidy() { [ -n "$DRIVER" ] || return 0; pa_in "$DRIVER" && pa_force_out "$DRIVER"; _pa_frames_off "$DRIVER"; }
on_end tidy

FAILED=""; DONE=0; GOTIN=0
fail() { FAILED="$FAILED $DRIVER/$round/$1"; say "$DRIVER drives, round $round: FAIL $1: $2"; }
standin_of() { dc "$1" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2; }
# apart: how far the watcher's stand-in is from where the driver stands in their own game
apart() {
	local a b; a=$(dc "$DRIVER" pos); b=$(dc "$W" "refinfo $(standin_of "$W")")
	awk -v x="$(field "$a" x)" -v y="$(field "$a" y)" -v p="$(field "$b" x)" -v q="$(field "$b" y)" 'BEGIN{ if (x == "" || p == "") { print 99999; exit } printf "%d", sqrt((x-p)^2+(y-q)^2) }'
}
apart_ok() { [ "$(apart)" -le "$NEAR" ]; }
# climb_lines <tag>: what the watcher's log says of the climb since the mark
climb_lines() { rsince "$W" "$1" | grep -E "RemotePlayers: player .*(climb|stopped climbing|switched at once)|Equipment: climb"; }
ended() { climb_lines "$1" | grep -qE "$2|switched at once|was stopped climbing"; }
# judge <tag> <in|out>: the climb marked <tag> waited for and judged
judge() {
	local tag=$1 way=$2 want began l f="$REPRO_OUT/$DRIVER-$round-$1.log"
	if [ "$way" = in ]; then want="climbed into its frame"; began="climbs into a copy of it"; else want="climbed out of its frame"; began="climbs out of its frame"; fi
	wait_for 25 ended "$tag" "$want"; climb_lines "$tag" > "$f"
	l=$(grep -E "$began" "$f" | head -1); [ -n "$l" ] && say "  began: ${l:0:240}"
	l=$(grep -E "$want" "$f" | head -1); [ -n "$l" ] && say "  ended: ${l:0:240}"
	if grep -qE "switched at once|was stopped climbing" "$f"; then fail "$tag" "$(grep -E 'switched at once|was stopped climbing' "$f" | head -1 | cut -c1-300)"
	elif ! grep -qE "$want" "$f"; then fail "$tag" "the stand-in's climb $way never ended ($(wc -l < "$f") lines, $(basename "$f")); $(dc "$W" 'net status' | grep -oE 'pa=[a-z/]*[^|]{0,120}' | head -1)"
	else
		DONE=$((DONE + 1))
		wait_for 6 apart_ok || fail "$tag-place" "$(apart) units from its friend 6 s after the climb $way"
	fi
	grep -oE "the way in broke off.*|stopped at once.*" "$f" | head -2 | while read -r l; do say "  ${l:0:300}"; done
	crashed
}
# gun_of <who> <ref>: that actor's drawn state there, and whether the 10mm is what they have on: "true 10mm"
gun_of() { local e; e=$(dc "$1" "equipped $2"); echo "$(field "$e" drawn) $(grep -q " $TRAIL_PISTOL " <<<"$e" && echo 10mm || echo other)"; }
gun_same() { GUN_D=$(gun_of "$DRIVER" 00000014); GUN_S=$(gun_of "$W" "$(standin_of "$W")"); [ "${GUN_D%% *}" != "" ] && [ "$GUN_D" = "$GUN_S" ]; }
# gun_check <tag> <when>: the stand-in's gun as its friend's, within 6 s
gun_check() {
	if wait_for 6 gun_same; then say "  gun $2: drawn=$GUN_D in both games"
	else fail "$1-gun" "$2 the driver has drawn=$GUN_D, the stand-in drawn=$GUN_S"; fi
}
crashed() {
	local nh nv w c
	nh=$(crash_new "$CH0" "$(crash_list_host)"); nv=$(crash_new "$CV0" "$(crash_list_vm)"); c="${nh:+host crash log $nh; }${nv:+vm crash log $nv; }"
	[ -n "$c" ] && { rkeep host climb; rkeep vm climb; verdict YES "$DRIVER drives, round $round: a game crashed: $c"; }
	return 0
}
# pa_state: the watcher's stand-in as its net status tells it (in the suit, and on its skeleton)
pa_state() { dc "$W" 'net status' | grep -oE 'pa=[a-z]+/[a-z]+' | head -1; }
# side_view: the watcher about 450 units to the driver's right, facing them (their gun hand's side)
side_view() {
	local p; p=$(dc "$DRIVER" pos)
	place "$W" "$(awk -v v="$(field "$p" x)" 'BEGIN{printf "%d", v-320}')" "$(awk -v v="$(field "$p" y)" 'BEGIN{printf "%d", v+320}')" "$(awk -v v="$(field "$p" z)" 'BEGIN{printf "%d", v+40}')" 135
	say "$W is put to $DRIVER's side (console)"; sleep 3
}
climb_out() {   # <tag>
	[ $((round % 2)) -eq 0 ] && side_view
	rmark "$W" "$1"; say "$DRIVER climbs out ($1, the real E held)"
	if ! pa_climb_out "$DRIVER" 3; then say "  not out by a player's key:$PA_DIAG"; pa_force_out "$DRIVER"; say "  taken out by the console: this climb is not judged"; return 1; fi
	say "  out by $PA_HOW"; judge "$1" out
	[ "$(pa_state)" = "pa=false/false" ] || fail "$1-suit" "the stand-in is still in the suit: $(pa_state)"
	gun_check "$1" "after the climb out"
	dc "$DRIVER" "draw on" >/dev/null; sleep 2; gun_check "$1-drawn" "once drawn"; sleep 2
}

for round in $(seq 1 "$ROUNDS"); do
	for DRIVER in $DRIVERS; do
		W=$(other_game "$DRIVER")
		say "round $round: $DRIVER drives, $W watches. Set-up: both to Sanctuary and to their spots (console)"
		enter_both SanctuaryExt 16
		if [ "$DRIVER" = vm ]; then place host -80560 89240 7790 45; place vm -80240 89560 7790 225
		else place vm -80560 89240 7790 45; place host -80240 89560 7790 225; fi   # the same spots: a bush hides the legs elsewhere
		sleep 4
		[ -n "$(standin_of "$W")" ] || { say "no stand-in of $DRIVER in $W's game"; continue; }
		_plain_10mm "$DRIVER" climb 50 || say "  the plain 10mm did not get into $DRIVER's hand"
		dc "$DRIVER" "draw on" >/dev/null; sleep 2
		rmark "$W" new-in
		say "$DRIVER gets into a new frame (placed by the console, a real E)"
		if ! pa_get_in "$DRIVER"; then say "  no E got them in:$PA_WHY"; _pa_frames_off "$DRIVER"; continue; fi
		GOTIN=$((GOTIN + 1)); FRAME=$PA_FRAME
		judge new-in in
		[ "$(pa_state)" = "pa=true/true" ] || fail new-in-suit "the stand-in is not in the suit: $(pa_state)"
		say "  worn: $(dc "$W" 'net status' | grep -oE 'pieces=[0-9]+/[0-9]+' | head -1)"
		# a walk in the suit: the stand-in must be let go of, and follow
		from=$(dc "$DRIVER" pos); dc "$DRIVER" focus >/dev/null; sleep 0.5; dc "$DRIVER" "key 0x53 $WALK_MS" >/dev/null; sleep 3
		wait_for 5 apart_ok || fail walk "$(apart) units from its friend after a walk in the suit"
		say "  after a walk in the suit (from ${from:0:60}): $(apart) units from its friend"
		climb_out new-out || { _pa_frames_off "$DRIVER"; continue; }
		# the same frame again, as they left it
		sleep 5
		rmark "$W" again-in; again=""
		say "$DRIVER gets into the same frame again ($FRAME, a real E)"
		for t in 1 2 3; do
			dc "$DRIVER" focus >/dev/null; dc "$DRIVER" "turnto $FRAME 300 aim" >/dev/null; sleep 1.5
			dc "$DRIVER" "key $VK_E 120" >/dev/null; wait_for 10 pa_in "$DRIVER" && { again=1; break; }
			dc "$DRIVER" "key 0x53 250" >/dev/null; sleep 1.2
		done
		if [ -n "$again" ]; then judge again-in in; sleep 3; climb_out again-out
		else say "  no E got them into it again: not judged"; fi
		_pa_frames_off "$DRIVER"; sleep 3
	done
done
DRIVER=""
rkeep host climb; rkeep vm climb
[ "$GOTIN" -gt 0 ] || verdict VOID "no driver got into a frame"
[ -n "$FAILED" ] && verdict YES "failed:$FAILED ($DONE climbs played to their end)"
[ "$DONE" -gt 0 ] || verdict VOID "no climb was judged"
verdict NO "every climb was played by the stand-in to its end ($DONE)"
