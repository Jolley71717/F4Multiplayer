#!/bin/bash
# radio-measure.sh <step> [who]: what the game's own radio does, measured in one game (default vm: the load step saves, and a
# plan never saves on the host). The dev channel's `radio` says for each station heard what plays and where in it the sound is.
#   setup     the Pip-Boy's radio on, on the station it was tuned to last, until a song plays
#   clock     a song's position against the PC's clock over 60 s
#   seek      30 s on in the running song with the engine's own copy moved: where it is a second later, and whether the other
#             radios' copies went along (a radio in hearing is needed: RADIO=<base form> puts one down); then all copies moved
#   stations  the table of what broadcasts on which station (objectives, songs by length, lines), for reading
#   hold      the station held HOLD s (300): its phase stays, no sound of its own; let go: how long until it is heard, and that it
#             goes on for ITEMS (3) items
#   line      a DJ's line heard before (or INFO, RESPONSE, VOICE) played on the held station from its start, then from 2 s in
#   play      on the held station a song (SONG=<sound>, else the one that ran) with 40 s left: where it begins, that nothing else
#             sounds there, and that nothing of ours is left after the release
#   heldsave  a save and a load while the station is held: the station goes on by itself
#   menus     the position across the pause menu, the Pip-Boy and a slowed game (the time multiplier VATS and Jet set)
#   unheard   the radio off for UNHEARD s (300): how often what each station plays changes with nobody listening
# Each reading is a line "RADIO: <step> <name>=<value>...". Exit 0: every reading was taken and none is out of bounds, 1: one is
# out of bounds, 2: VOID, something needed was not there. Console set-up: the radio put down, the time multiplier.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
STEP=${1:-}; WHO=${2:-vm}; UNHEARD=${UNHEARD:-300}; HOLD=${HOLD:-300}; ITEMS=${ITEMS:-3}
BAD=0
void() { say "RADIO: $STEP VOID: $*"; exit 2; }
read_out() { say "RADIO: $STEP $*"; }
judge() { [ "$1" = 1 ] || { BAD=1; say "RADIO: $STEP out of bounds: $2"; }; }
calc() { awk "BEGIN{printf \"%.2f\", $1}"; }
near() { awk -v a="$1" -v b="$2" -v t="$3" 'BEGIN{d = a - b; if (d < 0) d = -d; print (a != "" && b != "" && d <= t) ? 1 : 0}'; }
num() { [[ $1 =~ ^-?[0-9]+(\.[0-9]+)?$ ]]; }

# look: one reading. R: the station that plays a song (else the first one heard), CLOCK, and its fields
look() {
	local all; all=$(dc "$WHO" radio | tr -d '\r')
	CLOCK=$(field "$all" clock)
	R=$(sed 's/; station=/\nstation=/g' <<<"$all" | grep '^station=' | grep -m1 ' song=true ') || R=$(sed 's/; station=/\nstation=/g' <<<"$all" | grep -m1 '^station=')
	SONG_ON=$(field "$R" song); NOW=$(field "$R" now); POS=$(field "$R" position); LEN=$(field "$R" length); LEFT=$(field "$R" remaining); PAUSED=$(field "$R" paused)
	STATION=$(field "$R" station); COPIES=$(grep -oE ' copies=[^ ]*' <<<"$R" | cut -d= -f2)
}
has_song() { look; [ "$SONG_ON" = true ] && num "$POS" && num "$LEN"; }
# song_with <seconds>: a song with at least that much left
song_with() { has_song && [ "$(awk -v p="$POS" -v l="$LEN" -v n="$1" 'BEGIN{print (l - p >= n) ? 1 : 0}')" = 1 ]; }
need_song() { wait_for 420 song_with "$1" || void "no song with $1 s left was heard in 7 min: is a music station tuned in?"; }
# heard: a station's own item sounds, a song or a line. held_look: a reading of the held station
heard() { look; [ -n "$R" ] && [ "$(field "$R" held)" = false ] && num "$POS"; }
ours() { grep -oE ' ours=[^ ]*' <<<"$R" | cut -d= -f2; }
ours_at() { ours | cut -d, -f1 | sed -E 's/^[^@]*@([0-9.]*).*/\1/'; }
ours_len() { ours | cut -d, -f1 | sed -E 's/^[^@]*@[0-9.]*\/([0-9.]*).*/\1/'; }
stations_ready() { TABLE=$(dc "$WHO" 'radio stations' | tr -d '\r'); grep -q '^stations=' <<<"$TABLE"; }
# hold_try: R1 the answer to the hold; again while it is that nothing is heard there, as between two items
hold_try() { R1=$(dc "$WHO" "radio hold $STATION" | tr -d '\r'); ! grep -q '^error: no such station is heard here' <<<"$R1"; }
hold_it() {
	local r
	wait_for 180 stations_ready || void "the stations were not measured in 3 min"
	wait_for 30 hold_try; r=$R1; read_out "hold: $r"
	grep -q '^ok ' <<<"$r" || void "the station was not held"
	HELD=$STATION
	sleep 1; look
	judge "$([ "$(field "$R" held)" = true ] && echo 1 || echo 0)" "the station's action is not held"
}
# let_go: released, and heard again; GAP: after how long
let_go() {
	local c; look; c=$CLOCK
	read_out "release: $(dc "$WHO" "radio release $HELD" | tr -d '\r')"
	HELD=""
	if wait_for 30 heard; then GAP=$(calc "$CLOCK - $c"); read_out "heard again gap=$GAP $R"; else judge 0 "nothing was heard within 30 s of the release"; return 1; fi
}
# item: what identifies the item that plays
item() { echo "$NOW/$(field "$R" info)/$(field "$R" response)"; }
other_item() { heard && [ "$(item)" != "$1" ]; }
let_go_at_end() { [ -z "${HELD:-}" ] || dc "$WHO" "radio release $HELD" >/dev/null; }
# after_seek <name> <target>: a second later every copy is where it should be
after_seek() {
	local c p i=0 off=0
	sleep 1; look
	read_out "$1 target=$2 position=$POS copies=$COPIES"
	judge "$(near "$POS" "$2" 2)" "$1: the sound is not where it was moved to"
	for c in ${COPIES//,/ }; do
		p=${c#*@}; i=$((i + 1)); [ "$(near "$p" "$POS" 1)" = 1 ] || off=$((off + 1))
	done
	read_out "$1 receivers=$i apart=$off"
	APART=$off; RECEIVERS=$i
}

on_end let_go_at_end

case $STEP in
setup)
	read_out "$(dc "$WHO" 'radio on' | tr -d '\r')"
	need_song 30
	read_out "first $R"
	;;
clock)
	need_song 75
	c0=$CLOCK; p0=$POS; s0=$NOW
	for i in 1 2 3 4 5 6; do
		sleep 10; look
		[ "$NOW" = "$s0" ] || void "the song changed on the way"
		apart=$(calc "($POS - $p0) - ($CLOCK - $c0)"); left=$(calc "$LEN - $POS - ($LEFT)")
		read_out "at=$(calc "$CLOCK - $c0") position=$POS drift=$apart timer_off=$left"
	done
	judge "$(near "$apart" 0 0.5)" "the position does not keep to the clock"
	;;
seek)
	if [ -n "${RADIO:-}" ]; then dc "$WHO" "console player.placeatme $RADIO 1" >/dev/null; sleep 5; fi
	need_song 90
	r=$(dc "$WHO" "radio seek 30 $STATION" | tr -d '\r'); read_out "one: $r"
	grep -q '^ok ' <<<"$r" || void "the seek was refused"
	after_seek one "$(calc "$(field "$r" to) + 1")"
	[ "$RECEIVERS" -gt 1 ] || read_out "follow=unknown: only one radio hears the station"
	[ "$RECEIVERS" -gt 1 ] && read_out "follow=$([ "$APART" = 0 ] && echo yes || echo no)"
	r=$(dc "$WHO" "radio seekall 15 $STATION" | tr -d '\r'); read_out "all: $r"
	after_seek all "$(calc "$(field "$r" to) + 1")"
	judge "$([ "$APART" = 0 ] && echo 1 || echo 0)" "with every copy moved they are still apart"
	;;
stations)
	wait_for 180 stations_ready || void "the stations were not measured in 3 min"
	sed 's/; quest=/\nquest=/g' <<<"$TABLE" | while IFS= read -r l; do read_out "$l"; done
	judge "$(grep -q ' broadcast=true ' <<<"$TABLE" && echo 1 || echo 0)" "no station is a broadcast"
	;;
hold)
	wait_for 420 heard || void "nothing was heard in 7 min"
	hold_it; phase=$(field "$R" phase); scene=$(field "$R" scene); quest=$(field "$R" quest)
	stages=$(dc "$WHO" "stages $quest" | tr -d '\r')
	for ((t = 0; t < HOLD; t += 10)); do
		sleep 10; look
		[ "$(field "$R" scene)/$(field "$R" phase)/$COPIES" = "$scene/$phase/none" ] || { judge 0 "it did not keep still: $R"; break; }
	done
	[ "$(dc "$WHO" "stages $quest" | tr -d '\r')" = "$stages" ] || judge 0 "the quest's stages changed while it was held"
	read_out "held_for=$t scene=$scene phase=$phase"
	rmark "$WHO" hold
	if let_go; then
		for ((n = 1; n < ITEMS; n++)); do
			was=$(item)
			wait_for 420 other_item "$was" && read_out "item $((n + 1)): $R" || { judge 0 "the station did not go on after item $n"; break; }
		done
	fi
	rsince "$WHO" hold | tr -d '\r' | grep -oE 'RadioHold: .*' | while IFS= read -r l; do read_out "log $l"; done
	;;
line)
	if [ -z "${INFO:-}" ]; then
		has_line() { heard && [ "$(field "$R" line)" = true ] && [ -n "$(field "$R" voiceType)" ] && [ "$(field "$R" voiceType)" != 00000000 ] && [ "$(awk -v l="$LEN" 'BEGIN{print (l >= 5) ? 1 : 0}')" = 1 ]; }
		wait_for 600 has_line || void "no line of 5 s or more was heard in 10 min"
		INFO=$(field "$R" info); VOICE=$(field "$R" voiceType)
		RESPONSE=$(field "$R" response)
	else
		wait_for 420 heard || void "nothing was heard in 7 min"
	fi
	read_out "line info=$INFO response=$RESPONSE voiceType=$VOICE"
	hold_it
	for from in 0 2; do
		r=$(dc "$WHO" "radio line $INFO $RESPONSE $VOICE $from $STATION" | tr -d '\r'); read_out "from $from: $r"
		grep -q '^ok ' <<<"$r" || { judge 0 "the line was not played"; continue; }
		sleep 1.5; look
		read_out "from=$from position=$(ours_at) length=$(ours_len) ours=$(ours)"
		judge "$(near "$(ours_at)" "$((from + 1)).5" 1)" "the line is not where it should be"
	done
	let_go
	;;
play)
	need_song 45
	song=${SONG:-$NOW}
	hold_it
	r=$(dc "$WHO" "radio play $song 40 $STATION" | tr -d '\r'); read_out "$song: $r"
	grep -q '^ok ' <<<"$r" || void "the song was not played"
	sleep 1.5; look; at=$(ours_at); len=$(ours_len)
	read_out "position=$at length=$len ours=$(ours) own=$COPIES"
	judge "$(near "$at" "$(calc "${len:-0} - 38.5")" 2)" "it does not begin partway in"
	judge "$([ "$COPIES" = none ] && echo 1 || echo 0)" "the station's own item sounds as well"
	r=$(dc "$WHO" "radio seek 10 $STATION" | tr -d '\r'); read_out "seek: $r"
	sleep 1; look; read_out "after the seek ours=$(ours)"
	judge "$(near "$(ours_at)" "$(calc "$(field "$r" to) + 1")" 2)" "it is not where it was moved to"
	let_go
	judge "$([ "$(ours)" = none ] && echo 1 || echo 0)" "something of ours is left after the release"
	;;
menus)
	for m in PauseMenu PipboyMenu; do
		need_song 40
		c0=$CLOCK; p0=$POS
		dc "$WHO" "menu $m force" >/dev/null; sleep 2
		menu_open "$WHO" $m || { read_out "$m did not open"; BAD=2; continue; }
		sleep 8; look
		read_out "$m open=$(calc "$CLOCK - $c0") position_moved=$(calc "$POS - $p0") paused=$PAUSED"
		dc "$WHO" "menu $m hide" >/dev/null; sleep 2; look
		read_out "$m closed=$(calc "$CLOCK - $c0") position_moved=$(calc "$POS - $p0") timer_off=$(calc "$LEN - $POS - ($LEFT)")"
	done
	need_song 40
	c0=$CLOCK; p0=$POS
	dc "$WHO" "console sgtm 0.3" >/dev/null; sleep 10; look
	dc "$WHO" "console sgtm 1" >/dev/null
	read_out "slowed=$(calc "$CLOCK - $c0") position_moved=$(calc "$POS - $p0") timer_off=$(calc "$LEN - $POS - ($LEFT)")"
	[ $BAD = 2 ] && void "a menu did not open"
	;;
heldsave)
	[ "$WHO" = vm ] || void "it saves, so on the VM only"
	wait_for 420 heard || void "nothing was heard in 7 min"
	hold_it
	rquicksave "$WHO" || void "no save was written"
	look; read_out "saved: $R"
	rquickload "$WHO" || void "the load did not begin or end"
	HELD=""
	wait_for 90 heard && read_out "after the load: $R" || judge 0 "nothing was heard within 90 s of the load"
	;;
unheard)
	dc "$WHO" "radio off" >/dev/null; sleep 2
	r=$(dc "$WHO" "radio watch $UNHEARD" | tr -d '\r')
	[ "$r" = ok ] || void "no watch: $r"
	rmark "$WHO" unheard; sleep $((UNHEARD + 3))
	r=$(rsince "$WHO" unheard | tr -d '\r' | grep -oE 'Radio: watch done.*' | tail -1)
	[ -n "$r" ] || void "the watch did not end"
	read_out "$r"
	dc "$WHO" "radio on" >/dev/null
	;;
*)
	echo "usage: radio-measure.sh setup|stations|clock|seek|hold|line|play|menus|heldsave|unheard [host|vm]"; exit 2 ;;
esac
[ $BAD = 0 ] && say "RADIO: $STEP taken"
exit $BAD
