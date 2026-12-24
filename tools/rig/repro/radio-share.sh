#!/bin/bash
# radio-share.sh <step>: do both players hear the same on one station? Both Pip-Boys were tuned to the same music station last.
#   together  both radios on: the same item within APART s (2) at each look, for SONGS (3) songs and the DJ's lines between them
#   pause     the pause menu for 10 s, in the VM and then in the host's game, in the middle of a song: together again after it
#   late      the VM's radio off for 20 s and on again in the middle of a song: it hears that song from where it is
#   leave     the leader's radio off in the middle of a song: the other one leads, the song goes on and the next items follow
#   load      the VM saves, loads and hears the same as the host again
# Each reading is a line "RADIO: <step> ...". Exit 0: as it should be, 1: not, 2: VOID, something needed was not there.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
STEP=${1:-}; SONGS=${SONGS:-3}; APART=${APART:-2}
BAD=0
void() { say "RADIO: $STEP VOID: $*"; exit 2; }
read_out() { say "RADIO: $STEP $*"; }
judge() { [ "$1" = 1 ] || { BAD=1; say "RADIO: $STEP out of bounds: $2"; }; }

# one <who> <prefix>: that game's shared station (the first it listens to): <prefix>_ROLE, _FORM and _AT, what is heard there
one() {
	local r s; r=$(dc "$1" 'radio shared' | tr -d '\r')
	r=$(sed 's/; station=/\nstation=/g' <<<"$r" | grep '^station=' | grep -m1 ' listens=true ')
	s=$(field "$r" sounds)
	printf -v "$2_ROLE" '%s' "$(field "$r" role)"; printf -v "$2_LEADER" '%s' "$(field "$r" leader)"
	printf -v "$2_STATION" '%s' "$(field "$r" station)"; printf -v "$2_FORM" '%s' "${s%@*}"; printf -v "$2_AT" '%s' "${s#*@}"
}
# both: a look at both games; the second look at the host takes the time the dev channel takes out of the comparison
both() {
	local a
	one host H; a=$H_AT; one vm V; one host H2
	SAME=$(awk -v f="$H_FORM" -v g="$V_FORM" -v h="$H2_FORM" -v a="$a" -v b="$H2_AT" -v v="$V_AT" -v t="$APART" 'BEGIN {
		if (f == "" || f == "00000000" || g == "" || g == "00000000" || f != h) { print "?"; exit }
		if (f != g) { print 0; exit }
		print (v >= a - t && v <= b + t) ? 1 : 0 }')
	LINE="host=$H_ROLE:$H_FORM@$H_AT vm=$V_ROLE:$V_FORM@$V_AT same=$SAME"
}
is_same() { both; [ "$SAME" = 1 ]; }
# in_song <who>: an item 25 to 80 s in: a song, as no line is that long
in_song() { one "$1" S; [ -n "$S_FORM" ] && [ "$S_FORM" != 00000000 ] && awk -v p="$S_AT" 'BEGIN{exit !(p >= 25 && p <= 80)}'; }
on() { dc "$1" 'radio on' >/dev/null; }

case $STEP in
together)
	on host; on vm
	wait_for 240 is_same || void "the two never heard the same item in 4 min: $LINE"
	[ "$H_STATION" = "$V_STATION" ] || void "the two are on different stations"
	# cost <when>: what the radio costs a frame, p50/p99/max in ms; before: with the first measuring of the songs in it
	cost() { local w; for w in host vm; do read_out "cost $1 $w: $(dc $w perf | tr -d '\r' | tr '|' '\n' | grep -E 'frames=|Radio' | tr '\n' ' ')"; done; }
	quests() { dc vm "stages $QUEST" | tr -d '\r'; }
	QUEST=$(field "$(dc vm 'radio' | tr -d '\r')" quest); [ -n "$QUEST" ] || QUEST=0001FA58
	stages=$(quests); cost before; for w in host vm; do dc $w 'perf reset' >/dev/null; done
	looks=0; apart=0; unknown=0; items=0; last=""; long=0; lastlong=""
	end=$((SECONDS + 1200))
	while [ $SECONDS -lt $end ] && [ $long -lt "$SONGS" ]; do
		sleep 4; both; looks=$((looks + 1))
		case $SAME in 0) apart=$((apart + 1)); read_out "apart: $LINE" ;; '?') unknown=$((unknown + 1)) ;; esac
		[ "$V_FORM" != 00000000 ] && [ "$V_FORM" != "$last" ] && { last=$V_FORM; items=$((items + 1)); read_out "item $items: $LINE"; }
		awk -v p="${V_AT:-0}" 'BEGIN{exit !(p >= 45)}' && [ "$V_FORM" != "$lastlong" ] && { lastlong=$V_FORM; long=$((long + 1)); }
	done
	cost playing
	[ "$V_ROLE" != follows ] || judge "$([ "$(quests)" = "$stages" ] && echo 1 || echo 0)" "the follower's stages of the station's quest $QUEST changed"
	read_out "looks=$looks apart=$apart silent=$unknown items=$items songs=$long"
	[ $long -ge "$SONGS" ] || void "only $long songs in 20 min"
	# a look may fall on the change of an item, so one apart for every four items is let be
	judge "$([ $((apart * 4)) -le $items ] && echo 1 || echo 0)" "they heard different things in $apart of $looks looks"
	judge "$([ $((unknown * 4)) -le $looks ] && echo 1 || echo 0)" "one of them heard nothing in $unknown of $looks looks"
	;;
pause)
	# the pause menu stops the radio in that game only: ten seconds of it, then both at one place again
	on host; on vm; n=0
	for w in vm host; do
		wait_for 600 in_song host || void "no song was in its middle in 10 min"
		wait_for 15 is_same || void "they were not on the same item: $LINE"
		read_out "$w before: $LINE"; song=$H_FORM
		dc $w focus >/dev/null; rkey $w 0x1B 80; wait_for 5 menu_open $w PauseMenu || void "the pause menu did not open ($w)"; sleep 9; both; read_out "$w paused: $LINE"
		dc $w focus >/dev/null; rkey $w 0x1B 80; sleep 1; menu_open $w PauseMenu && rkey $w 0x1B 80; menu_open $w PauseMenu && void "the pause menu did not close ($w)"
		sleep 3; both; ok=$SAME; read_out "$w after 3 s: $LINE"
		[ "$H_FORM" = "$song" ] || read_out "$w the song had changed: a line is not moved, so this look counts for nothing"
		[ "$H_FORM" != "$song" ] || judge "$([ "$ok" = 1 ] && echo 1 || echo 0)" "after the pause ($w) they are apart"
		sleep 8
	done
	;;
late)
	on host; on vm
	dc vm 'radio off' >/dev/null
	wait_for 600 in_song host || void "no song was in its middle in 10 min"
	sleep 20; on vm; c=$SECONDS
	wait_for 15 is_same; ok=$?
	read_out "after=$((SECONDS - c)) $LINE"
	judge "$([ $ok = 0 ] && echo 1 || echo 0)" "whoever tuned in late did not hear the song from where it is"
	;;
leave)
	on host; on vm
	wait_for 600 in_song host || void "no song was in its middle in 10 min"
	wait_for 15 is_same || void "they were not on the same item: $LINE"
	if [ "$H_ROLE" = leads ]; then first=host; other=vm; else first=vm; other=host; fi
	song=$H_FORM
	dc $first 'radio off' >/dev/null; sleep 5; one $other O
	read_out "off=$first left=$other:$O_ROLE:$O_FORM@$O_AT was=$song"
	judge "$([ "$O_ROLE" = leads ] && echo 1 || echo 0)" "the one who still listens does not lead"
	judge "$([ "$O_FORM" = "$song" ] && echo 1 || echo 0)" "the song did not go on"
	other_item() { one $other O; [ "$O_FORM" != 00000000 ] && [ "$O_FORM" != "$song" ]; }
	c=$SECONDS
	wait_for 420 other_item && read_out "next after=$((SECONDS - c)) $O_FORM@$O_AT" || judge 0 "nothing came after the song"
	on $first
	wait_for 30 is_same; ok=$?; read_out "on again $LINE"
	judge "$([ $ok = 0 ] && echo 1 || echo 0)" "back on, they do not hear the same"
	;;
load)
	on host; on vm
	wait_for 240 is_same || void "they were not on the same item: $LINE"
	rquicksave vm || void "no save was written"
	rquickload vm || void "the load did not begin or end"
	on vm; c=$SECONDS
	wait_for 120 is_same; ok=$?; read_out "after=$((SECONDS - c)) $LINE"
	judge "$([ $ok = 0 ] && echo 1 || echo 0)" "after the load they do not hear the same"
	;;
leaderload)
	# the one who leads loads a save made 8 s before: their song goes back to that place, and the other goes there too
	on host; on vm
	wait_for 240 is_same || void "they were not on the same item: $LINE"
	one vm V; if [ "$V_ROLE" != leads ]; then dc host 'radio off' >/dev/null; sleep 5; on host; fi
	wait_for 600 in_song host || void "no song was in its middle in 10 min"
	wait_for 15 is_same || void "they were not on the same item: $LINE"
	one vm V; [ "$V_ROLE" = leads ] || void "the VM does not lead: $LINE"
	rquicksave vm || void "no save was written"
	sleep 8
	rquickload vm || void "the load did not begin or end"
	on vm; c=$SECONDS; sleep 1; one host H; one vm V; read_out "leaderload at first host=$H_ROLE:$H_FORM@$H_AT vm=$V_ROLE:$V_FORM@$V_AT"
	wait_for 30 is_same; ok=$?; read_out "leaderload after=$((SECONDS - c)) $LINE"
	judge "$([ $ok = 0 ] && echo 1 || echo 0)" "30 s after the leader's load they do not hear the same"
	;;
*)
	echo "usage: radio-share.sh together|pause|late|leave|load|leaderload"; exit 2 ;;
esac
[ $BAD = 0 ] && say "RADIO: $STEP as it should be"
exit $BAD
