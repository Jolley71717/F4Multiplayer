#!/bin/bash
# gifts-home.sh <step>: a gun the friend puts in a container, looked for alone, and taken home with the session menu's button.
#   setup  the container emptied, none of the gun on either player, the friend's gun given
#   alone  the friend leaves the session and looks at the container: the notice says one lies there, and the container holds none
#   home   the friend is in the session again and presses "Take home what you gave": theirs, and it lies there no more
#   both   another gun: the friend presses the button as the host presses A on the quick list: one in all
#   clean  none left
# The gun is given with the dev channel's own moves (gifts view, put, close: the menu's transfer), the button is pressed by the menu's
# own row. The looks and the host's A are real.
# Each line begins "HOME: <step>". Exit 0: as it should be, 1: not, 2: VOID (the scene was never reached).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
STEP=${1:-}; BOX=${BOX:-00086214}; ITEM=${ITEM:-00004822}
void() { say "HOME: $STEP VOID: $*"; exit 2; }
bad() { say "HOME: $STEP WRONG: $*"; dc host gifts; dc vm gifts; exit 1; }
n_box() { dc "$1" "gifts count $BOX $ITEM" | grep -oE 'holds [0-9]+' | cut -d' ' -f2; }
n_has() { dc "$1" "gifts count $BOX $ITEM" | grep -oE 'player [0-9]+' | cut -d' ' -f2; }
lying() { dc "$1" gifts | grep -oE ' lying=[0-9]+' | cut -d= -f2; }
_lies() { [ "$(lying "$1")" = "$2" ]; }
_on_box() { dc "$1" crosshair | grep -q "$BOX"; }
_listed() { dc "$1" gifts | grep -qE "viewing=0*${BOX#"${BOX%%[!0]*}"}\(quick list\) copies=1 "; }
_out() { ! dc vm 'net status' | grep -q 'status=joined'; }
shown() { dc vm 'net status' | grep -oE 'hud: [a-z=]*shown=[0-9]+' | grep -oE '[0-9]+$'; }
plug() { dc "$1" 'pad stick l 0 0 300' >/dev/null; sleep 1.5; }   # the press a pad starts with is lost
none_of() { dc "$1" "console player.removeitem $ITEM 99" >/dev/null; sleep 0.5; }
look() {
	local a; _ropen_look "$1" "$BOX" aim; _ropen_near || rwalk "$1" "$BOX" 110
	plug "$1"
	for a in aim "aim 15" "aim -15" aim; do _ropen_look "$1" "$BOX" "$a"; wait_for 3 _on_box "$1" && return 0; done
	void "$1 never had the crosshair on it: $(dc "$1" crosshair | cut -c1-80)"
}
give() {   # the friend's gun into the container
	dc vm "console player.additem $ITEM 1" >/dev/null; sleep 1
	dc vm "gifts view $BOX" >/dev/null; dc vm "gifts put $BOX $ITEM 1" >/dev/null; sleep 2; dc vm 'gifts close' >/dev/null
	wait_for 10 _lies host 1 || void "the friend's gun was not given: $(dc vm gifts)"
}
labels() { dc vm mpmenu | grep -oE "buttons='[^']*'" | cut -d"'" -f2 | tr '|' '\n'; }
button() {   # the row's number, the session menu open on it
	dc vm 'mpmenu close' >/dev/null; sleep 1; dc vm 'mpmenu panel' >/dev/null; sleep 1.5
	labels | grep -n '^Take home what you gave (1)' | cut -d: -f1
}
judge() {
	local h v l; h=$(n_has host); v=$(n_has vm); l=$(lying host)
	say "HOME: $STEP $1: host $h, friend $v, lying $l; $(dc vm gifts | grep -oE '(taken|received|takenFirst|givenBack|giveFailed|copyMissing|dupRisk|ownRefused)=[0-9]+' | paste -sd' ' -)"
	[ "$h $v $l" = "$2" ] || bad "want $2"
	[ "$(n_box vm) $(n_box host)" = "0 0" ] || bad "one is still in the container"
}
case $STEP in
setup)
	dc host gifts | grep -q 'gifts=on' || void "the host's rule is off"
	for w in host vm; do dc $w "console $BOX.removeallitems" >/dev/null; none_of $w; done; sleep 2
	[ "$(lying host)" = 0 ] || void "gifts from before: $(dc host 'gifts list' | head -3)"
	give; sleep 6; [ "$(n_has vm)" = 0 ] || bad "the friend still has it"
	say "HOME: setup ok" ;;   # (6 s: what lies where is noted every 5 s)
alone)
	look vm; dc vm 'pad stick r 1 0 900' >/dev/null; sleep 1.5   # beside it, and looking away
	dc vm 'net leave' >/dev/null; wait_for 15 _out || void "the friend did not leave"
	sleep 8; n0=$(shown); [ -n "$n0" ] || void "the notices can't be counted: $(dc vm 'net status' | grep -oE 'hud: .{0,80}')"
	look vm; heard=""
	for i in 1 2 3 4 5 6 7 8 9 10 11 12; do heard="$heard|$(rhud vm)"; sleep 0.4; done
	say "HOME: alone: notices $n0 before, $(shown) after; read: $(grep -oE 'Weapons and armor of your session[^|"]*' <<<"$heard" | head -1)"
	grep -qF 'lie in here (1)' <<<"$heard" || bad "no notice said that one lies in there: ${heard:0:400}"
	[ "$(n_box vm) $(n_has vm)" = "0 0" ] || bad "alone, the container holds $(n_box vm) and the friend $(n_has vm)" ;;
home)
	wait_for 20 _lies vm 1 || bad "the gift is not told to the friend who came back"
	n=$(button); [ -n "$n" ] || bad "no such button: $(labels | paste -sd'|' -)"
	dc vm "mpmenu press $((n - 1))" >/dev/null; sleep 5; dc vm 'mpmenu close' >/dev/null; sleep 1
	judge "the button pressed" "0 1 0"
	[ -z "$(button)" ] || bad "the button is still there with nothing given"; dc vm 'mpmenu close' >/dev/null ;;
both)
	none_of vm; none_of host; give; look host; plug host; wait_for 4 _listed host || void "the host's list doesn't show it"
	n=$(button); [ -n "$n" ] || bad "no such button: $(labels | paste -sd'|' -)"
	bash "$RIG/dcfast.sh" race 0 'pad button a 100' "mpmenu press $((n - 1))" >/dev/null; sleep 7; dc vm 'mpmenu close' >/dev/null
	h=$(n_has host); v=$(n_has vm); [ $((h + v)) = 1 ] || bad "host $h, friend $v"
	judge "both at once" "$h $v 0" ;;
clean) none_of host; none_of vm; say "HOME: clean: $(dc host gifts | cut -c1-120)" ;;
*) echo "usage: gifts-home.sh setup|alone|home|both|clean"; exit 2 ;;
esac
exit 0
