#!/bin/bash
# meet.sh <host|vm> <refHex of a person> [tries]
#
# That game's player goes to a person who may be walking about. Whoever speaks to the player on the way is looked at, and when
# they ask something they get the pad's A (the friendly answer), until they are done: such a talk holds the player. Exit 0 within
# 450 units of the person, or when the talk is theirs.
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
set +eu
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
who=$1; ref=$2; tries=${3:-16}
[[ $who =~ ^(host|vm)$ && $ref =~ ^[0-9A-Fa-f]{8}$ && $tries =~ ^[0-9]+$ ]] || { sed -n '2,5p' "$0"; exit 2; }
place() { dc "$who" "$1" | grep -oE ' [xy]=[-0-9.]+' | head -2 | cut -d= -f2 | paste -sd' '; }
field() { dc "$who" dialogue | grep -oE " $1=[0-9A-F]+" | head -1 | cut -d= -f2; }
pad() { dc "$who" "pad $*" >/dev/null; }
for ((t = 0; t < tries; t++)); do
	scene=$(field playerScene)
	if [ -n "$scene" ] && [ "$scene" != 00000000 ]; then
		speaker=$(field speaker); [ "${speaker^^}" = "${ref^^}" ] && { echo "$who: $ref speaks to the player"; exit 0; }
		echo "$who: $speaker speaks (scene $scene): looking at them, and answering"
		pad stick l 0 0 300; sleep 1.2   # the press a pad starts with is lost
		for ((i = 0; i < 30; i++)); do
			got=$(dc "$who" dialogue); [[ $got == *playerScene=00000000* ]] && break
			if [[ $got == *allowInput=true* ]]; then pad button a 120
			else dc "$who" controls | grep -q 'camera=1$' && pad stick r 0.6 0 150; dc "$who" "turnto $speaker 250 3" >/dev/null; fi
			sleep 1.5
		done
		continue
	fi
	d=$(awk -v a="$(place pos)" -v b="$(place "describe $ref")" 'BEGIN { if (split(a, p, " ") < 2 || split(b, q, " ") < 2) print 999999; else printf "%.0f", sqrt((p[1] - q[1]) ^ 2 + (p[2] - q[2]) ^ 2) }')
	[ "$d" -le 450 ] && { echo "$who: at $ref, $d away"; exit 0; }
	# they walk as fast as travelto does: run at them where the way is open, else take a stretch of the engine's own path
	if [ "$d" -le 4000 ] && [ "$d" -lt "${was:-999999}" ]; then was=$d; bash "$here/walkto.sh" "$who" "$ref" 1 300 15 | tail -1
	else was=""; timeout 60 bash "$here/travelto.sh" "$who" "$ref" 200 20 | tail -1; fi
done
echo "$who: never got to $ref ($d away)"; exit 1
