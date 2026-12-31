#!/bin/bash
# pick-sides.sh <tag> <ref>: can the host's crosshair pick the piece from its west, east, north and south, 60 units off, at the
# same aims? Report only: always exit 0. With pick-check.sh's finding (#1014) it tells a wire's doing from the side stood on.
cd "$(dirname "$0")" || exit 0
. ../env.sh >/dev/null 2>&1
TAG=$1; S=$2; D=${3:-60}
say() { echo "$(date +%T) $*"; }
q=$(dc host "refinfo $S"); x=$(grep -oE ' x=-?[0-9]+' <<<"$q" | cut -d= -f2); y=$(grep -oE ' y=-?[0-9]+' <<<"$q" | head -1 | cut -d= -f2)
[ -n "$x" ] && [ -n "$y" ] || { say "PICK $TAG: no position of $S: $q"; exit 0; }
say "== $TAG: $S at $x $y; $(dc host "wsinfo $S" | grep -oE 'powered=.*')"
for side in "west -1 0" "north 0 1" "east 1 0" "south 0 -1"; do set -- $side
	bash ../walkto.sh host $((x + $2 * 170)) $((y + $3 * 170)) 0.6 45 20 >/dev/null 2>&1   # around it, not over it
	bash ../walkto.sh host $((x + $2 * D)) $((y + $3 * D)) 0.4 14 15 2>&1 | tail -1 | cut -c1-120; dc host "pad stick l 0 0 300" >/dev/null; sleep 0.8
	r=NO; for n in 0 1 2 3; do a=$(dc host "aimat $S 300 try $n"); sleep 0.9; c=$(dc host "crosshair $S"); [[ $c == ok* ]] && { r="yes (try $n)"; break; }; done
	say "PICK $TAG $1: $r | $(grep -oE 'pitch [0-9.-]+|dist=[0-9]+' <<<"$a" | tr '\n' ' ')| at $(dc host pos | grep -oE ' [xy]=-?[0-9.]+' | tr -d '\n') | ${c:0:90}"
done
exit 0
