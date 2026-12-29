#!/bin/bash
# friend-radio.sh <step>: is the radio on the host's Pip-Boy heard in the VM's game from the host's stand-in? Both players stand near
# each other and nobody else plays a radio there. Both Pip-Boys were tuned to the same music station last.
#   heard   the host's radio on, the VM's off: the stand-in plays it, the same item at the same place as the host hears
#   own     the VM's own radio on: the stand-in's is taken away, and is back once it is off
#   midsong the VM's own radio off in the middle of a song both hear: 3 s later the stand-in is heard in that song
#   off     the host's radio off: nothing of it is left in the VM's game
#   load    heard, then the VM saves and loads: heard again after it, and no radio was lost on the way
# Each reading is a line "FRIEND: <step> ...". Exit 0: as it should be, 1: not, 2: VOID, something needed was not there.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
STEP=${1:-}; APART=${APART:-2}
void() { say "FRIEND: $STEP VOID: $*"; exit 2; }
fail() { say "FRIEND: $STEP out of bounds: $*"; exit 1; }
look() { R=$(dc vm 'radio shared' | tr -d '\r'); PLAYING=$(field "$R" playing); LOST=$(field "$R" lost); }
plays() { look; [ "$PLAYING" = "$1" ]; }
sounds() { dc "$1" 'radio shared' | tr -d '\r' | sed 's/; station=/\nstation=/g' | grep '^station=' | grep -oE 'sounds=[0-9A-F]{8}@[0-9.]+' | grep -v '=00000000@' | head -1 | cut -d= -f2; }
same() {
	local a b v; a=$(sounds host); a_host=$a; v=$(sounds vm); b=$(sounds host); LINE="host=$a..$b vm=$v"
	[ -n "$a" ] && [ "${a%@*}" = "${v%@*}" ] && [ "${b%@*}" = "${v%@*}" ] &&
		awk -v a="${a#*@}" -v b="${b#*@}" -v v="${v#*@}" -v t="$APART" 'BEGIN{exit !(v >= a - t && v <= b + t)}'
}
start() { dc vm 'radio off' >/dev/null; dc host 'radio on' >/dev/null; wait_for 20 plays 1 || void "no stand-in plays a radio: $R"; }

case $STEP in
heard)
	start
	wait_for 240 same || fail "never the same as the host hears: $LINE"
	say "FRIEND: heard $LINE"
	;;
own)
	start
	dc vm 'radio on' >/dev/null
	wait_for 10 plays 0 || fail "it still plays beside our own: $R"
	dc vm 'radio off' >/dev/null
	wait_for 10 plays 1 || fail "it did not come back: $R"
	;;
midsong)
	# in the middle of a song both hear on their own Pip-Boys, the VM's goes off: 3 s later the host's is heard from the stand-in, in the same song
	dc host 'radio on' >/dev/null; dc vm 'radio on' >/dev/null
	middle() { same && awk -v p="${a_host#*@}" 'BEGIN{exit !(p >= 20 && p <= 90)}'; }
	wait_for 420 middle || void "no song that both heard was in its middle in 7 min: $LINE"
	song=${a_host%@*}; say "FRIEND: midsong before $LINE"
	dc vm 'radio off' >/dev/null; sleep 3; same; ok=$?; look; r=$(dc vm radio | tr -d '\r'); say "FRIEND: midsong after 3 s $LINE playing=$PLAYING heard=$(field "$r" heard)"
	[ "${a_host%@*}" = "$song" ] || void "the song changed meanwhile"
	[ "$PLAYING" = 1 ] || fail "the stand-in plays no radio: $R"
	[ $ok = 0 ] || fail "the friend's radio is not heard in the song: $LINE"
	;;
off)
	start
	dc host 'radio off' >/dev/null
	wait_for 10 plays 0 || fail "it still plays: $R"
	sleep 3; r=$(dc vm radio | tr -d '\r'); grep -q 'heard=true' <<<"$r" && fail "a station is still heard: ${r:0:300}"
	;;
load)
	start
	rquicksave vm || void "no save was written"
	rquickload vm || void "the load did not begin or end"
	wait_for 90 plays 1 || fail "not heard after the load: $R"
	;;
*)
	echo "usage: friend-radio.sh heard|own|midsong|off|load"; exit 2 ;;
esac
look; [ "$LOST" = 0 ] || fail "lost=$LOST: a stand-in was gone before its radio was taken away"
say "FRIEND: $STEP as it should be"
