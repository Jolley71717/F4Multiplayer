#!/bin/bash
# travelto.sh <host|vm> <refHex> [radius] [timeoutS]
#
# That game's player walks to a reference by itself, a long way if need be, on the engine's own pathing around walls and
# water (the dev channel's travelto, src/game/TripPlan.h), fighting what fights it on the way. The reference must be in
# the same place: to go indoors or into another worldspace, travel to the load door, then use it. Waits for the end and prints
# it: "arrived ...", "stuck ...", "timed out ..." (exit 0 only for arrived). The plugin log has it as "Travel:" lines.
# Stuck (an open door's leaf holds it, say) is tried again from a few steps aside, walked with the pad, up to 4 times within
# the same time. Each side step is named, and one that moved the player less than 60 units (that side is blocked too) is followed
# by the next at once, not by another trip. An arrival the player didn't walk is no arrival: the engine now and then puts an actor
# at the end of its travel order at once, so a player that moved 500 units further than it walked is named and exits 1.
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
who=${1:?usage: travelto.sh <host|vm> <refHex> [radius] [timeoutS]}; shift
[ $# -ge 1 ] || { sed -n '2,11p' "$0"; exit 2; }
ref=$1 radius=${2:-200} end=$((SECONDS + ${3:-600}))
asides=("0 130" "0 -130" "130 0" "-130 0")
place() { dc "$who" pos | sed -nE 's/.* x=(-?[0-9]+)[^ ]* y=(-?[0-9]+).*/\1 \2/p'; }
jumped() {   # <x y before> <x y after> <the trip's end>: moved 500 further than walked
	local d w; w=$(sed -nE 's/.* ([0-9]+) walked.*/\1/p' <<<"$5"); d=$(awk -v a="$1" -v b="$2" -v c="$3" -v d="$4" 'BEGIN { printf "%d", sqrt((a-c)^2+(b-d)^2) }')
	[ -n "$w" ] && [ "$d" -gt $((w + 500)) ] && echo "moved $d, walked $w"
}
trip() {   # <seconds>: one trip; its end in $last. 0 arrived, 1 not, 2 refused
	local start s i; start=$(dc "$who" "travelto $ref $radius $1"); echo "$who: $start"
	case "$start" in error*|"") return 2 ;; esac
	for i in $(seq 1 $(($1 + 30))); do
		sleep 1
		s=$(dc "$who" travelto)
		case "$s" in
		"not travelling; last: "*) last=${s#not travelling; last: }; echo "$who: $last"; case "$last" in arrived*) return 0 ;; *) return 1 ;; esac ;;
		esac
	done
	last=""; echo "$who: no end to the trip in sight: $s"; dc "$who" "travelto stop" >/dev/null; return 1
}
n=0 left=$((end - SECONDS))
while :; do
	read -r fx fy <<<"$(place)"
	trip "$left"; rc=$?
	read -r x y <<<"$(place)"
	if [ -n "$fy" ] && [ -n "$y" ] && j=$(jumped "$fx" "$fy" "$x" "$y" "$last"); then echo "$who: put there by the engine, not walked: $j"; exit 1; fi
	left=$((end - SECONDS))
	[ $rc = 1 ] && [[ $last == stuck* ]] && [ $n -lt ${#asides[@]} ] && [ $left -ge 20 ] || exit $rc
	[ -n "$y" ] || exit 1
	while [ $n -lt ${#asides[@]} ]; do
		read -r ax ay <<<"${asides[$n]}"; n=$((n + 1))
		echo "$who: stuck at $x $y, side step $n: $(bash "$(dirname "${BASH_SOURCE[0]}")/walkto.sh" "$who" $((x + ax)) $((y + ay)) 0.8 40 5 2>&1 | tail -1)"
		read -r sx sy <<<"$(place)"
		[ -n "$sy" ] && [ $(((sx - x) * (sx - x) + (sy - y) * (sy - y))) -lt 3600 ] || break
	done
	left=$((end - SECONDS)); [ $left -ge 10 ] || exit 1
done
