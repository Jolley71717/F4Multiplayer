#!/bin/bash
# travelto.sh <host|vm> <refHex> [radius] [timeoutS]
#
# That game's player walks to a reference by itself, a long way if need be, on the engine's own pathing around walls and
# water (the dev channel's travelto, src/game/TripPlan.h), fighting what fights it on the way. The reference must be in
# the same place: to go indoors or into another worldspace, travel to the load door, then use it. Waits for the end and prints
# it: "arrived ...", "stuck ...", "timed out ..." (exit 0 only for arrived). The plugin log has it as "Travel:" lines.
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
who=${1:?usage: travelto.sh <host|vm> <refHex> [radius] [timeoutS]}; shift
[ $# -ge 1 ] || { sed -n '2,7p' "$0"; exit 2; }
start=$(dc "$who" "travelto $*")
echo "$who: $start"
case "$start" in error*|"") exit 2 ;; esac
for i in $(seq 1 $((${3:-600} + 30))); do
	sleep 1
	s=$(dc "$who" travelto)
	case "$s" in
	"not travelling; last: "*) last=${s#not travelling; last: }; echo "$who: $last"; case "$last" in arrived*) exit 0 ;; *) exit 1 ;; esac ;;
	esac
done
echo "$who: no end to the trip in sight: $s"; dc "$who" "travelto stop" >/dev/null; exit 1
