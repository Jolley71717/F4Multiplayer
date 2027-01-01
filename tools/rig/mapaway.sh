#!/bin/bash
# mapaway.sh <host|vm> <markerRefHex> <regex on the marker's name>
#
# maptravel.sh where enemies may be near: the game refuses to travel then. When it does, the player walks away from the nearest
# enemy, on foot with the stick, and the map is tried once more. The walk is a straight line, so where something stands in the way
# it is tried to either side too, until the player is 1500 units further. Exit as maptravel.sh's. For an `until` of a plan, after a
# soft `fight`: each round fights what is in sight and gets further from what isn't.
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
set +eu
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
who=$1
bash "$here/maptravel.sh" "$@"; e=$?
[ $e = 1 ] || exit $e
place() { dc "$who" "$1" | tr ';' '\n' | head -1 | grep -oE ' [xy]=[-0-9.]+' | head -2 | cut -d= -f2 | paste -sd' '; }
from=$(place pos); enemy=$(place "enemies 5000")
[[ $from == *" "* && $enemy == *" "* ]] || exit 1
for turn in 0 50 -50 100 -100; do
	at=$(place pos)
	read -r tx ty <<<"$(awk -v p="$at" -v e="$enemy" -v t="$turn" 'BEGIN { split(p, a, " "); split(e, b, " "); w = atan2(a[2] - b[2], a[1] - b[1]) + t * 3.14159 / 180; printf "%.0f %.0f", a[1] + 2500 * cos(w), a[2] + 2500 * sin(w) }')"
	bash "$here/walkto.sh" "$who" "$tx" "$ty" 1 250 20 | tail -1
	awk -v p="$(place pos)" -v e="$from" 'BEGIN { split(p, a, " "); split(e, b, " "); exit !(sqrt((a[1] - b[1]) ^ 2 + (a[2] - b[2]) ^ 2) > 1500) }' && break
done
bash "$here/maptravel.sh" "$@"
