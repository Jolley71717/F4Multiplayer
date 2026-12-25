#!/bin/bash
# radio-lines.sh [<lines>]: does a DJ's line start over in the other game once it has played? Both players' Pip-Boys are tuned to the
# same station. Followed until the follower's game has started that many lines (2; Diamond City Radio brings about one in three minutes), 7 min at most.
# A line started from its beginning right after the same line, with nothing else between, is the fault.
# Exit 0: none did, 1: one did, 2: VOID, too few lines came. At the end both radios are off.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
WANT=${1:-2}
starts() { rsince "$1" rlines | grep -oE "RadioTogether: station [0-9A-F]{8}: player [0-9]+'s (line|song) [0-9A-F_]+ from [0-9.]+ s"; }
count() { starts "$1" | grep -c "'s line "; }
enough() { [ "$(count host)" -ge "$WANT" ] || [ "$(count vm)" -ge "$WANT" ]; }
rmark host rlines; rmark vm rlines
dc host 'radio on' >/dev/null; dc vm 'radio on' >/dev/null
wait_for 420 enough; ok=$?; BAD=0
for w in host vm; do
	say "LINES: $w started $(count $w) lines, $(starts $w | grep -c "'s song ") songs"
	r=$(starts $w | awk '{ id = $6 $7 } id == was && $6 == "line" && $9 + 0 < 0.5 { print id } { was = id }')
	[ -z "$r" ] || { say "LINES: $w started over: $(tr '\n' ' ' <<<"$r")"; BAD=1; }
done
dc host 'radio off' >/dev/null; dc vm 'radio off' >/dev/null
[ $BAD = 0 ] || exit 1
[ $ok = 0 ] || { say "LINES: VOID: fewer than $WANT lines in 7 min"; exit 2; }
say "LINES: as it should be"
