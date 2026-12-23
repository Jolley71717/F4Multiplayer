#!/bin/bash
# radio-measure.sh <step> [who]: what the game's own radio does, measured in one game (default vm: the load step saves, and a
# plan never saves on the host). The dev channel's `radio` says for each station heard what plays and where in it the sound is.
#   setup     the Pip-Boy's radio on, on the station it was tuned to last, until a song plays
#   clock     a song's position against the PC's clock over 60 s
#   seek      30 s on in the running song with the engine's own copy moved: where it is a second later, and whether the other
#             radios' copies went along (a radio in hearing is needed: RADIO=<base form> puts one down); then all copies moved
#   play      the same song again with 40 s left, then another one (SONG=<sound>, else one the log has shown): where each begins,
#             and that the station goes on by itself after its end
#   menus     the position across the pause menu, the Pip-Boy and a slowed game (the time multiplier VATS and Jet set)
#   load      a save and a load during a song put in with `radio play`: what plays after, and that the station goes on
#   unheard   the radio off for UNHEARD s (300): how often what each station plays changes with nobody listening
# Each reading is a line "RADIO: <step> <name>=<value>...". Exit 0: every reading was taken and none is out of bounds, 1: one is
# out of bounds, 2: VOID, something needed was not there. Console set-up: the radio put down, the time multiplier.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
STEP=${1:-}; WHO=${2:-vm}; UNHEARD=${UNHEARD:-300}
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
goes_on() { look; [ -n "$R" ] && [ "$NOW" != "$1" ]; }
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
play)
	need_song 60
	same=$NOW
	other=${SONG:-$(rlog "$WHO" | tr -d '\r' | grep 'Radio: watch ' | grep -oE ' sound=[0-9A-F]{8} ' | cut -d= -f2 | grep -vE "^(00000000|$same) " | tail -1 | tr -d ' ')}
	for s in $same $other; do
		need_song 10
		r=$(dc "$WHO" "radio play $s 40 $STATION" | tr -d '\r'); read_out "$s: $r"
		grep -q '^ok ' <<<"$r" || { judge 0 "$s was not played"; continue; }
		sleep 1.5; look
		read_out "$s position=$POS length=$LEN copies=$COPIES now=$NOW"
		judge "$(near "$POS" "$(calc "${LEN:-0} - 38.5")" 2)" "$s does not begin partway in"
		wait_for 60 goes_on "$s" && read_out "$s after: $R" || judge 0 "$s: the station did not go on within a minute"
	done
	[ -n "$other" ] || read_out "other=none: no second song known (SONG=<sound>, or run after a watch)"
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
load)
	[ "$WHO" = vm ] || void "it saves, so on the VM only"
	need_song 60
	r=$(dc "$WHO" "radio play $NOW 60 $STATION" | tr -d '\r'); read_out "put in: $r"
	grep -q '^ok ' <<<"$r" || void "the song was not put in"
	dc "$WHO" "radio watch 120" >/dev/null
	rquicksave "$WHO" || void "no save was written"
	look; read_out "saved: $R"
	rquickload "$WHO" || void "the load did not begin or end"
	look; read_out "loaded: ${R:-nothing heard}"
	wait_for 90 has_song && read_out "after: $R" || judge 0 "no song within 90 s of the load"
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
	echo "usage: radio-measure.sh setup|clock|seek|play|menus|load|unheard [host|vm]"; exit 2 ;;
esac
[ $BAD = 0 ] && say "RADIO: $STEP taken"
exit $BAD
