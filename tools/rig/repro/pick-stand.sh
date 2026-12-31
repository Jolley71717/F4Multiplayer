#!/bin/bash
# pick-stand.sh <ref> [distance]: the host's player put where its crosshair names the piece (real walks): 70 units north of it, then
# south, east and west, up to four aims each. Exit 0 with the crosshair on it, 1 when no side did.
# For a wired piece of the workshop: a wire is solid to the game's pick (TESObjectREFR_RebuildBendableSpline, +512700, ID 2201119,
# gives each one bodies along its length) and cannot be activated, so from a side a wire leaves by the game shows nothing. Measured
# on 2026-12-21 (1014-sides.plan): a bare switch was picked from all four sides, a wired one only from the two without a wire, and
# the side of the light's wire came back as soon as that wire was gone. The game's own way, no doing of the mod's.
cd "$(dirname "$0")" || exit 1
. ../env.sh >/dev/null 2>&1
S=$1; D=${2:-70}
q=$(dc host "refinfo $S"); x=$(grep -oE ' x=-?[0-9]+' <<<"$q" | cut -d= -f2); y=$(grep -oE ' y=-?[0-9]+' <<<"$q" | head -1 | cut -d= -f2)
[ -n "$x" ] && [ -n "$y" ] || { echo "no position of $S: $q"; exit 1; }
for side in "north 0 1" "south 0 -1" "east 1 0" "west -1 0"; do set -- $side
	bash ../walkto.sh host $((x + $2 * 170)) $((y + $3 * 170)) 0.6 45 20 >/dev/null 2>&1   # around it, not over it
	bash ../walkto.sh host $((x + $2 * D)) $((y + $3 * D)) 0.4 14 15 >/dev/null 2>&1; dc host "pad stick l 0 0 300" >/dev/null; sleep 0.8
	for n in 0 1 2 3; do dc host "aimat $S 300 try $n" >/dev/null; sleep 0.9; c=$(dc host "crosshair $S")
		[[ $c == ok* ]] && { echo "the host stands $1 of $S, its crosshair on it (try $n): ${c:0:80}"; exit 0; }; done
	echo "$1 of $S: ${c:0:100}"
done
exit 1
