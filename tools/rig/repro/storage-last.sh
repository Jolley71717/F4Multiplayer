#!/bin/bash
# storage-last.sh <step>: the last item of a kind in a chest of the host's settlement, with shared storage on, taken by both players at
# the same moment. However it goes, one item is left in all: with the host, with the friend or in the chest.
#   setup    Sanctuary made the host's (console), the rule on (dev rules set), and one of the item, which nobody has, put in the chest
#   pads     both have the chest's menu open and press X (Take all) at the same moment, as players do
#   back     both take it and the friend puts it back at once
#   backshut the same, and the friend's menu closes right after
#   drop     both take it and the friend's link drops; looked at after the rejoin
#   oldsave  the friend saves, both take it, the friend loads that save; the friend has one of the item of their own, which stays
#   midsave  the friend saves right after the take and loads that save
#   hostback the host takes it and puts it back while the friend takes it: the friend's menu then shows what the chest holds
#   clean    the item out of the chest and off both players
# The takes and puts of the timed steps are the menu's own transfer by the dev channel (storage take, storage put), since no hand and no
# pad is quick enough: both go out on open connections, the host's LAG ms after the friend's. A step repeats its take with another LAG
# until the server's own line says the friend's take found the chest short (TRIES at most; every round is judged, and a step that never
# met it says so and exits 2). Each round's line begins "LAST: <step>". Exit 0: one in all each time, 1: not, 2: VOID.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
STEP=${1:-}; BOX=${BOX:-00086214}; ITEM=${ITEM:-0018ABE2}; BENCH=${BENCH:-000250FE}; LAGS=${LAGS:-20 40 0 60 30 50 10 80}; SETTLE=${SETTLE:-7}
SHORT='held less \(change|was found short of it'
void() { say "LAST: $STEP VOID: $*"; exit 2; }
n_box() { dc "$1" "storage count $BOX $ITEM" | grep -oE 'holds [0-9]+' | cut -d' ' -f2; }
n_has() { dc "$1" "storage count $BOX $ITEM" | grep -oE 'player [0-9]+' | cut -d' ' -f2; }
totals() { HB=$(n_box host); HP=$(n_has host); VB=$(n_box vm); VP=$(n_has vm); }
plug() { dc "$1" 'pad stick l 0 0 300' >/dev/null; sleep 1.5; }   # the press a pad starts with is lost
# awake <who>: the idle camera, which looks at nothing, ended by a small turn of the view, as a player ends it
awake() { local i; for i in 1 2 3; do dc "$1" controls | grep -q ' camera=1' || return 0; dc "$1" 'pad stick r 0.4 0 300' >/dev/null; sleep 1.5; done; }
_on_box() { dc "$1" crosshair | grep -q "$BOX"; }
# opened <who>: the chest's menu, by the pad's X (Transfer) on its quick view, with the keeper's contents in it
opened() {
	local i f a
	if ! menu_open "$1" ContainerMenu; then
		_ropen_look "$1" "$BOX" aim; _ropen_near || rwalk "$1" "$BOX" 110
		plug "$1"; awake "$1"
		for a in aim "aim 15" "aim -15" aim; do
			_ropen_look "$1" "$BOX" "$a"; wait_for 3 _on_box "$1" || continue
			dc "$1" 'pad button x 100' >/dev/null; wait_for 4 menu_open "$1" ContainerMenu && break
		done
		menu_open "$1" ContainerMenu || void "$1 could not open the chest with the pad: ${LOOK_DIST:-?} from it, $(dc "$1" crosshair | cut -c1-80), menus $(menus "$1")"
	fi
	for i in $(seq 1 30); do
		[[ $(dc "$1" "storage keeper $BOX") == *"a friend's"* ]] || { [ "$1" = host ] && return 0; sleep 0.5; continue; }
		f=$(field "$(dc "$1" "storage keeper $BOX")" viewFrom); is_int "$f" && [ "$f" != 4294967295 ] && return 0; sleep 0.5
	done
	void "the chest's contents never came to the friend's menu: $(dc "$1" "storage keeper $BOX")"
}
shut() { local i; plug "$1"; for i in 1 2 3; do menu_open "$1" ContainerMenu || return 0; dc "$1" 'pad button b 100' >/dev/null; sleep 1.2; done; ! menu_open "$1" ContainerMenu; }
give() { dc "$1" "console player.additem $ITEM $2" >/dev/null; sleep 0.5; }
none_of() { dc "$1" "console player.removeitem $ITEM 99" >/dev/null; sleep 0.5; }
# one_in: the chest holds one and the players OWN (the friend's own, 0 unless said) of it; mended through the host's open menu
one_in() {
	local own=${1:-0}
	none_of host; none_of vm; opened host; totals
	[ "$HB" = 0 ] || { dc host "storage take $BOX $ITEM $HB" >/dev/null; sleep 1; none_of host; }
	give host 1; dc host "storage put $BOX $ITEM 1" >/dev/null; [ "$own" = 0 ] || give vm "$own"; sleep 1
	opened vm; sleep 1; totals; [ "$HB $HP $VB $VP" = "1 0 1 $own" ] || void "set-up: the chest holds $HB (friend's menu $VB), the host $HP, the friend $VP"
}
race() { bash "$RIG/dcfast.sh" race "$1" "$2" "$3" | paste -sd' ' -; }
met() { rsince host last | grep -qE "$SHORT"; }
judge() {   # judge <what> <the friend's own>
	local want=$((1 + ${2:-0})) sum; totals; sum=$((HB + HP + VP))
	say "LAST: $STEP $1: chest $HB, host $HP, friend $VP (friend's view $VB): $sum in all, want $want; $(met && echo 'the friend was found short' || echo 'no shortfall'); $(dc vm storage | grep -oE '(refusedTakes|shortTakes|takenBack|usedUp|outAgain|copyShorts)=[0-9]+' | paste -sd' ' -)"
	[ "$sum" = "$want" ] || BAD=1
}
rounds() {   # rounds <the friend's own> <function>: with each LAG until the friend's take was found short
	local lag; BAD=0
	for lag in $LAGS; do
		one_in "$1"; plug host; plug vm; rmark host last; "$2" "$lag"
		[ $BAD = 1 ] && { rsince host last | grep -E 'storage' | tail -8; say "LAST: $STEP out of bounds"; exit 1; }
		met && return 0
	done
	void "the friend's take was never found short in $(wc -w <<<"$LAGS") rounds (each ended with the right count)"
}
SAVE=${SAVE:-F4MPRigLast}   # the friend's throwaway save
_view_in() { [ "$(n_box vm)" = 1 ]; }
saved() { wait_for 25 _saved || void "no save was written"; sleep 1; }
_saved() { rsince vm save | grep -qE "Save: .* written \\("; }
loaded() {   # the friend loads it; the question a console load asks is answered with A
	local i; rmark vm load; dc vm "console load $SAVE" >/dev/null
	for i in 1 2 3 4 5 6 7 8; do sleep 2; rsince vm load | grep -q "Save: loading " && break; dc vm controls | grep -qE "stack=0,1,2|stack=[0-9,]*1,2" && { plug vm; dc vm "pad button a 120" >/dev/null; }; done
	rsince vm load | grep -q "Save: loading " || void "the load did not begin: $(menus vm)"
	sleep 10; wait_ingame vm 60; friend_back
}
friend_back() { wait_for 90 _joined || void "the friend did not come back"; sleep 12; }
_joined() { dc vm 'net status' | grep -q 'status=joined'; }

r_back() { race "$1" "storage take $BOX $ITEM 1" "storage take $BOX $ITEM 1;storage put $BOX $ITEM 1"; sleep "$SETTLE"; judge "lag $1"; }
r_backshut() { race "$1" "storage take $BOX $ITEM 1" "storage take $BOX $ITEM 1;storage put $BOX $ITEM 1;pad button b 100"; sleep "$SETTLE"; menu_open vm ContainerMenu && void "the friend's menu stayed open"; judge "lag $1"; }
# the link goes <ms> after the takes: later than the take is numbered, before the word of the shortfall is back
# the host's game stands still for a second after its take, so it finds the shortfall only once the friend's link is gone
# (<lag>:<ms>, the host first when the lag is below 0. The pause is a command of its own, sent after the take: a friend's take that arrives before it is found short too early.)
r_drop() { RACE_LATE="${1#*:}:net drop" race "${1%:*}" "storage take $BOX $ITEM 1;stall 1" "storage take $BOX $ITEM 1"; shut vm; friend_back; rsince host last | grep -E "server: .*storage" | cut -c1-220 | tail -4; judge "lag ${1%:*}, the link gone after ${1#*:} ms"; }
r_oldsave() { race "$1" "storage take $BOX $ITEM 1" "storage take $BOX $ITEM 1"; sleep 1; shut vm; loaded; judge "lag $1" 1; }
# no save is made while a container menu is open: the friend looks into the chest without one here (storage view)
r_midsave() { shut vm; dc vm "storage view $BOX" >/dev/null; wait_for 10 _view_in || void "the contents never came to the view"; rmark vm save; race "$1" "storage take $BOX $ITEM 1" "storage take $BOX $ITEM 1;console save $SAVE"; saved; shut vm; loaded; judge "lag $1"; }
r_hostback() {
	race "$1" "storage take $BOX $ITEM 1;storage put $BOX $ITEM 1" "storage take $BOX $ITEM 1"; sleep 5; judge "lag $1"
	[ "$VB" = "$HB" ] || { say "LAST: $STEP the friend's menu shows $VB, the chest holds $HB"; BAD=1; }
}

case $STEP in
setup)
	dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; dc host 'rules set sharedStorage on' >/dev/null; sleep 6
	dc vm rules | grep -q 'sharedStorage=true' || void "the rule did not reach the friend"
	one_in 0; say "LAST: setup ok: $(dc host "storage keeper $BOX") | $(dc vm "storage keeper $BOX")" ;;
pads)
	BAD=0; one_in 0; plug host; plug vm; rmark host last; race 0 'pad button x 100' 'pad button x 100'; sleep "$SETTLE"; judge "both pressed X"
	[ "$HB" = 0 ] || void "nobody's X took it"; [ $BAD = 0 ] || exit 1 ;;
back | backshut | hostback) rounds 0 "r_$STEP" ;;
drop) SHORT="they are away"; LAGS=${DROPS:--10:300 0:300 -25:300 10:300 -40:300 0:200}; rounds 0 r_drop ;;   # met: found short while the friend was away
oldsave)
	one() { one_in 1; shut vm; rmark vm save; dc vm "console save $SAVE" >/dev/null; saved; opened vm; rmark host last; }
	BAD=0; for lag in $LAGS; do one; r_oldsave "$lag"; [ $BAD = 1 ] && { say "LAST: $STEP out of bounds"; exit 1; }; met && exit 0; done; void "never found short" ;;
midsave) rounds 0 r_midsave ;;
clean) opened host; totals; [ "$HB" = 0 ] || dc host "storage take $BOX $ITEM $HB" >/dev/null; sleep 1; none_of host; none_of vm; shut host; shut vm; totals; say "LAST: clean chest $HB host $HP friend $VP" ;;
*) echo "usage: storage-last.sh setup|pads|back|backshut|drop|oldsave|midsave|hostback|clean"; exit 2 ;;
esac
exit 0
