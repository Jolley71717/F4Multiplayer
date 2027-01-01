#!/bin/bash
# meet.sh <host|vm> <refHex of a person> [tries]
#
# That game's player goes to a person who may be walking about. Whoever speaks to the player on the way is looked at until
# they are done: a talk nobody looks at holds the player. Exit 0 within 450 units of the person, or when the talk is theirs.
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
set +eu
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
who=$1; ref=$2; tries=${3:-16}
[[ $who =~ ^(host|vm)$ && $ref =~ ^[0-9A-Fa-f]{8}$ && $tries =~ ^[0-9]+$ ]] || { sed -n '2,5p' "$0"; exit 2; }
place() { dc "$who" "$1" | grep -oE ' [xy]=[-0-9.]+' | head -2 | cut -d= -f2 | paste -sd' '; }
field() { dc "$who" dialogue | grep -oE " $1=[0-9A-F]+" | head -1 | cut -d= -f2; }
for ((t = 0; t < tries; t++)); do
	scene=$(field playerScene)
	if [ -n "$scene" ] && [ "$scene" != 00000000 ]; then
		speaker=$(field speaker); [ "${speaker^^}" = "${ref^^}" ] && { echo "$who: $ref speaks to the player"; exit 0; }
		echo "$who: $speaker speaks (scene $scene): looking at them"
		for ((i = 0; i < 20; i++)); do dc "$who" "turnto $speaker 300 aim" >/dev/null; sleep 2; [ "$(field playerScene)" = 00000000 ] && break; done
		continue
	fi
	d=$(awk -v a="$(place pos)" -v b="$(place "describe $ref")" 'BEGIN { if (split(a, p, " ") < 2 || split(b, q, " ") < 2) print 999999; else printf "%.0f", sqrt((p[1] - q[1]) ^ 2 + (p[2] - q[2]) ^ 2) }')
	[ "$d" -le 450 ] && { echo "$who: at $ref, $d away"; exit 0; }
	timeout 60 bash "$here/travelto.sh" "$who" "$ref" 200 20 | tail -1
done
echo "$who: never got to $ref ($d away)"; exit 1
