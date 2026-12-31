#!/bin/bash
# island-weather.sh <action>: is Far Harbor's weather the same for both players, and does its fog give both the same radiation?
#   setup                     god mode off in both games, AI detection off and 5,000 more health (console), power armor and clothes said
#   go <spot> [apart]         both players at that spot (console): wild (National Park HQ), town (Far Harbor); apart: the friend one cell
#                             to the side and one up, some 5,800 units away
#                             swapped: the host there instead, and the friend where the host was
#   send host|vm <spot>       that player alone, there (console): wild, or indoors (the Last Plank)
#   weather <label> <name>    the host's game forces that weather (console fw): fog, mist, storm (the island's own), commonwealth (the
#                             Commonwealth's radiation storm, whose lightning gives rads outdoors), or none (the override let go)
#   rads <label> [seconds]    both players' radiation over that time (30), each step of it, their resistance and power armor, and how both
#                             games have the weather
#   table                     every reading's row
#   home                      both back in Sanctuary, detection on again
cd "$(dirname "$0")" || exit 2
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/island-weather}}
REPRO_NAME=island-weather
. ./lib.sh
TABLE=$REPRO_OUT/table.txt; ACTION=$1; shift; touch "$TABLE"
RADS=000002E1; RESIST=000002EA; PLAYER=00000014
_done() { _repro_finish; say "island-weather: $ACTION: $*"; say "REPRO: NO - done"; exit 0; }
row() { echo "$*" >> "$TABLE"; say "$*"; }
# _coast: DLCCoast's place in the load order, from the marker of National Park HQ (its place on the island, 13768 34790)
_coast() {
	[ -s "$REPRO_OUT/coast" ] && { cat "$REPRO_OUT/coast"; return; }
	local i r; for i in 03 01 02 04 05 06; do r=$(dc host "refinfo ${i}01046E"); grep -qE '1376[0-9]' <<<"$r" && grep -qE '3479[0-9]|3478[0-9]' <<<"$r" && { echo $i | tee "$REPRO_OUT/coast"; return; }; done
	echo 03
}
_sky() { local c; c=$(dc "$1" "net status" | tr '\n' ' ' | grep -oE 'clock: .*' ); for f in weather forced hostWeather region hostRegion gameRegion pickedRegion following; do printf '%s=%s ' "$f" "$(grep -oE "(^| )$f=[^ ]*" <<<"$c" | head -1 | sed 's/^ *[^=]*=//')"; done; }
_rads() { dc "$1" "av $PLAYER $RADS"; }
_body() { echo "resistance $(dc "$1" "av $PLAYER $RESIST"), at $(pos_of "$1") z=$(field "$(dc "$1" "refinfo $PLAYER")" z), armor $(dc "$1" pa | grep -oE 'engineSaysPA=[^ ]*'), cell $(cell_of "$1")"; }
# _steps <column> <file>: every change of that player's radiation, as seconds:from>to
_steps() { awk -v c="$1" 'match($c, /-?[0-9]+(\.[0-9]+)?$/) { v = substr($c, RSTART); if (seen && v != last) printf "%.0fs:%s>%s ", $1 / 1000, last, v; last = v; seen = 1 }' FS='\t' "$2"; }
need_session
C=$(_coast)
case "$ACTION" in
setup)
	for w in host vm; do
		dc $w "god off" >/dev/null; dc $w "console ToggleDetection" >/dev/null; dc $w "console player.modav health 5000" >/dev/null
		say "$w: worn $(dc $w "gear $PLAYER" | cut -c1-400)"; say "$w: rads $(_rads $w)"
	done
	_done "set-up (console): god mode off, AI detection off, more health; DLCCoast is $C" ;;
go)
	spot=$1; apart=$2
	for w in host vm; do
		if [ "$spot" = town ]; then dc $w "console player.moveto ${C}00A198" >/dev/null
		elif { [ $w = vm ] && [ "$apart" = apart ]; } || { [ $w = host ] && [ "$apart" = swapped ]; }; then dc $w "console cow DLC03FarHarbor 4 9" >/dev/null
		else dc $w "console cow DLC03FarHarbor 3 8" >/dev/null; fi
	done
	sleep 15; wait_ingame host 60 && wait_ingame vm 60 || verdict VOID "a game did not come back from its loading"
	sleep 10
	h=$(pos_of host); v=$(pos_of vm); say "set-up (console): host at $h ($(cell_of host)), friend at $v ($(cell_of vm)), $(dist_xy "$h" "$v") units apart"
	row "$spot${apart:+ apart} | arrived, no weather forced | host: $(_sky host)| friend: $(_sky vm)"
	_done "$spot" ;;
send)
	w=$1; case "$2" in wild) dc $w "console cow DLC03FarHarbor 3 8" >/dev/null ;; indoors) dc $w "console coc DLC03FarHarborLastPlank" >/dev/null ;; *) verdict VOID "no spot '$2'" ;; esac
	sleep 12; wait_ingame $w 60 || verdict VOID "$w did not come back from its loading"
	sleep 6; say "set-up (console): $w sent $2, now in $(cell_of $w)"
	_done "$w $2" ;;
weather)
	label=$1; case "$2" in fog) id=${C}007FBA ;; mist) id=${C}0074F5 ;; storm) id=${C}0074C6 ;; commonwealth) id=001C3D5E ;; none) id= ;; *) verdict VOID "no weather '$2'" ;; esac
	if [ -n "$id" ]; then dc host "console fw $id" >/dev/null; else dc host "console ReleaseWeatherOverride" >/dev/null; fi
	sleep 12
	h=$(_sky host); v=$(_sky vm)
	row "$label | host forced $2 ${id:-(let go)} | host: $h| friend: $v"
	[ -z "$id" ] && _done "let go"
	grep -qi "$id" <<<"$h" || verdict VOID "the host's game does not show $id"
	_done "the friend $(grep -qiE "(^| )weather=[^ ]*$id" <<<"$v" && echo has || echo 'does NOT have') the host's weather" ;;
rads)
	label=$1; span=${2:-30}; out=$REPRO_OUT/rads-$label.txt; s=$(date +%s%3N); : > "$out"
	bh=$(_body host); bv=$(_body vm)
	while :; do h=$(_rads host); v=$(_rads vm); t=$(( $(date +%s%3N) - s )); printf '%s\t%s\t%s\n' "$t" "$h" "$v" >> "$out"; [ $t -ge $((span * 1000)) ] && break; sleep 0.7; done
	row "$label | rads over $((t / 1000)) s | host $(head -1 "$out" | cut -f2) -> $h, steps: $(_steps 2 "$out")| friend $(head -1 "$out" | cut -f3) -> $v, steps: $(_steps 3 "$out")| host: $bh, $(_sky host)| friend: $bv, $(_sky vm)"
	_done "$label read" ;;
home)
	dc host "console ReleaseWeatherOverride" >/dev/null
	for w in host vm; do dc $w "console ToggleDetection" >/dev/null; dc $w "console coc SanctuaryExt" >/dev/null; done; sleep 12; wait_ingame host 60; wait_ingame vm 60; _done "back" ;;
table) say "every reading:"; cat "$TABLE" | tee -a "$REPRO_OUT/run.log"; _done "$(wc -l < "$TABLE") rows" ;;
*) verdict VOID "no such action '$ACTION'" ;;
esac
