#!/bin/bash
# terminal-elevators.sh <greenetech|surveillance|medtek|bravo>: a load elevator a terminal switches on in one game works in the other's.
# For plans/terminal-elevators.plan, one word a step.
#   greenetech    the host upstairs, the friend at the button on the ground floor, then at the one upstairs
#   surveillance  the friend at the panel below: the panel, the call button and the door on the street are there
#   medtek        the friend at the laboratory's button
#   bravo         the host switches it on while the friend is out of the session; the friend joins and finds it on
# By console: the moves between places, and the calls the terminal's own script makes in the host's game (the hack and the
# terminal's menu aren't played). The friend's button is pressed by console too, as their player.
# Exit 0: as said above. 1 (YES): the mod's fault. 2 (VOID): the scene could not be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
REPRO_YES_EXIT=1
run_cap 600
SCRIPT=LoadElevatorPanelScript

off() { field "$(dc "$1" "scriptvars $2 $SCRIPT bStartDeactivated")" bStartDeactivated; }
is_on() { [ "$(off "$1" "$2")" = false ]; }
is_off() { [ "$(off "$1" "$2")" = true ]; }
here() { dc "$1" "refinfo $2" | grep -q "disabled=false"; }
joined() { dc vm 'net status' | grep -q 'status=joined'; }
not_joined() { ! joined; }
global_is() { dc "$1" "global $2" | grep -qE " $3(\.0+)?$"; }
go() { dc "$1" "console player.moveto $2" >/dev/null; sleep 12; wait_ingame "$1" 60 || verdict VOID "$1 didn't come back from the move to $2"; sleep 4; }
# as_terminal <button...>: the call the terminal's script makes, in the host's game
as_terminal() {
	local b
	for b in "$@"; do
		dc host "console $b.cf \"$SCRIPT.MakeElevatorFunctional\"" >/dev/null
		wait_for 20 is_on host "$b" || verdict VOID "the host's own button $b didn't switch on: $(off host "$b")"
	done
}
# friend_gets <button>: it is loaded there, and works
friend_gets() { wait_for 30 is_on vm "$1" || verdict YES "the friend's button $1 is still off"; }
# opens <button> <door>: a press opens the elevator's door, which a button without power doesn't
opens() {
	local was; was=$(door "$2")
	dc vm "console $1.activate player" >/dev/null
	wait_for 15 eval "door $2 | grep -q \"^open\"" || verdict YES "the friend's press on $1 doesn't open its door $2 (it was $was)"
}
door() { field "$(dc vm "openstate $1")" open; }

for w in host vm; do dc $w 'god on' >/dev/null; done
case "$1" in
greenetech)
	go host 000B4644; go vm 000B4636
	is_off host 000B4644 && is_off vm 000B4636 || verdict VOID "a button works already (or can't be read): host $(off host 000B4644), friend $(off vm 000B4636)"
	as_terminal 000B4644 000B4636
	friend_gets 000B4636; opens 000B4636 000B463B
	global_is vm 000B4653 1 && verdict YES "the friend's terminal stopped offering the switch before both buttons work"
	go vm 000B4644; friend_gets 000B4644
	wait_for 10 global_is vm 000B4653 1 || verdict YES "the friend's terminal still offers the switch: $(dc vm 'global 000B4653')"
	verdict NO "both of the friend's buttons work, and the door opens" ;;
surveillance)
	go host 000E8253; go vm 000E8253
	is_off vm 000E8253 || verdict VOID "the friend's panel works already (or can't be read): $(off vm 000E8253)"
	here vm 000E8257 && verdict VOID "the friend's call button is there already"
	as_terminal 000E8253
	friend_gets 000E8253
	wait_for 10 here vm 000E8257 || verdict YES "the friend's call button isn't there"
	wait_for 10 here vm 000E825C || verdict YES "the friend's elevator door on the street isn't there"
	wait_for 10 global_is vm 0010195D 1 || verdict YES "the friend's terminal still offers the switch"
	opens 000E8257 000E8254
	verdict NO "the friend has the panel, the call button and the door on the street" ;;
medtek)
	go host 0010281D; go vm 0010281D
	is_off vm 0010281D || verdict VOID "the friend's button works already (or can't be read): $(off vm 0010281D)"
	as_terminal 0010281D
	friend_gets 0010281D; opens 0010281D 00102816
	verdict NO "the friend's button works, and the door opens" ;;
bravo)
	go host 000DCC2B; go vm 000DCC2B
	is_off vm 000DCC2B || verdict VOID "the friend's button works already (or can't be read): $(off vm 000DCC2B)"
	dc vm 'net leave' >/dev/null; wait_for 20 not_joined || verdict VOID "the friend did not leave"
	as_terminal 000DCC2B; sleep 5
	is_off vm 000DCC2B || verdict VOID "the friend's button came on while they were out of the session"
	ops_vm_join >/dev/null || verdict VOID "the friend did not join"
	wait_ingame vm 60
	friend_gets 000DCC2B; opens 000DCC2B 000DCC2E
	verdict NO "the friend who joined later finds the elevator working" ;;
*) sed -n '2,11p' "$0"; exit 2 ;;
esac
