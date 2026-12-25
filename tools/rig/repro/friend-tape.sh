#!/bin/bash
# friend-tape.sh <step> [<tape>]: is the audio holotape the host plays heard in the VM's game from the host's stand-in? Both players stand
# near each other, no tape plays yet. <tape>: the holotape's form ID; without one, the tape with the most lines.
#   heard   the VM plays the same line at the same place, then the next line as well
#   pause   paused, nothing of it sounds in the VM's game; going on, it is heard again
#   load    the VM saves and loads: heard again after it, from where the tape is by then
# Each reading is a line "TAPE: <step> ...". Exit 0: as it should be, 1: not, 2: VOID, something needed was not there.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
STEP=${1:-}; TAPE=${2:-}; APART=${APART:-1}
void() { say "TAPE: $STEP VOID: $*"; exit 2; }
fail() { say "TAPE: $STEP out of bounds: $*"; exit 1; }
own() { dc host 'radio tape' | tr -d '\r' | grep -oE 'own=[0-9A-F]{8}[_0-9]*@[0-9.]+' | cut -d= -f2; }
heard() { R=$(dc vm 'radio tape' | tr -d '\r'); grep -oE 'heard=[0-9]+:[0-9A-F]{8}[_0-9]*@[0-9.]+' <<<"$R" | cut -d: -f2; }
same() {
	local a b v; a=$(own); v=$(heard); b=$(own); LINE="host=$a..$b vm=$v"
	[ -n "$a" ] && [ "${a%@*}" = "${v%@*}" ] && [ "${b%@*}" = "${v%@*}" ] &&
		awk -v a="${a#*@}" -v b="${b#*@}" -v v="${v#*@}" -v t="$APART" 'BEGIN{exit !(v >= a - t && v <= b + t)}'
}
next() { same && [ "${LINE%%@*}" != "$FIRST" ]; }
silent() { [ -z "$(heard)" ]; }

case $STEP in
heard)
	[ -n "$TAPE" ] || TAPE=$(dc host 'radio tape list' | grep -oE '[0-9A-F]{8}:[0-9]+' | head -1 | cut -d: -f1)
	[ -n "$TAPE" ] || void "no tape found"
	r=$(dc host "radio tape $TAPE"); case $r in error*) void "$r" ;; esac
	wait_for 30 same || fail "never the same as the host hears: $LINE; $R"
	say "TAPE: heard $LINE"
	FIRST=${LINE%%@*}
	wait_for 120 next || fail "the next line is not the same: $LINE; $R"
	say "TAPE: next $LINE"
	;;
pause)
	wait_for 20 same || void "the tape is not heard: $LINE"
	dc host 'radio tape pause' >/dev/null
	wait_for 5 silent || fail "it still sounds: $R"
	sleep 5
	dc host 'radio tape pause' >/dev/null
	wait_for 20 same || fail "not heard again: $LINE; $R"
	say "TAPE: resumed $LINE"
	;;
load)
	wait_for 20 same || void "the tape is not heard: $LINE"
	rquicksave vm || void "no save was written"
	rquickload vm || void "the load did not begin or end"
	wait_for 90 same || fail "not heard after the load: $LINE; $R"
	say "TAPE: loaded $LINE"
	;;
*)
	echo "usage: friend-tape.sh heard|pause|load [<holotape's hex>]"; exit 2 ;;
esac
say "TAPE: $STEP as it should be"
