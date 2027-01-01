#!/bin/bash
# mapaway.sh <host|vm> <markerRefHex> <regex on the marker's name>
#
# maptravel.sh where enemies may be near: the game refuses to travel then. When it does, the player goes a stretch towards the
# marker on foot, on the engine's own paths (a straight walk ends at the next wall, or among more of them), and the map is tried
# again, up to four times. travelto fights an enemy for 60 s at most before it leaves them, one it cannot see too: a stretch is
# longer than that. Exit as maptravel.sh's. For an `until` of a plan, after a soft `fight`.
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
set +eu
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
who=$1
for stretch in 100 130 160 0; do
	bash "$here/maptravel.sh" "$@"; e=$?
	[ $e = 1 ] && [ $stretch -gt 0 ] || exit $e
	timeout $((stretch + 30)) bash "$here/travelto.sh" "$who" "$2" 300 $stretch | tail -1
done
