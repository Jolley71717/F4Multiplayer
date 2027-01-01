#!/bin/bash
# arcjet-power.sh <begin|live|ride|power|stuck|mend>: ArcJet's power (DN017's 85), on in one player's game, comes on in the other's.
# For plans/arcjet-power.plan (begin, live, ride, power) and plans/arcjet-stuck.plan (stuck, mend), one word a step.
#   begin   Call to Arms at its way to ArcJet in both games; the host in the generator room, the friend at the elevator outside
#   live    the host starts the generators and walks out: the power is on there, and the friend's elevator outside works
#   ride    the friend goes in by that elevator
#   power   inside, the friend's elevators work, the control room's door is open, the lights are on, and no second attack began
#   stuck   the friend, out of the session, has the power; the host's Call to Arms is past the generators without it
#   mend    the friend joins: the host's game gets the power
# By console: both quests' stages (the terminal's hack isn't played), the moves between places, the press on the elevator.
# Exit 0: as said above. 1 (YES): the mod's fault. 2 (VOID): the scene could not be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
REPRO_YES_EXIT=1
run_cap 900
CALL=0006F5C1 ARCJET=00080834 TERMINAL=000F9CCE TRIGGER=0011E271 PANEL=0011D81A CAR=0011D817 DOOR=001463ED LIFT=000DB4F1 LIGHTS=0011EA6E DARK=0011EA6F

done_in() { dc "$1" "stages $2" | grep -oE 'done\([0-9]+\)=[0-9,]+' | cut -d= -f2 | tr ',' '\n' | grep -qx "$3"; }
joined() { dc vm 'net status' | grep -q 'status=joined'; }
not_joined() { ! joined; }
var() { field "$(dc "$1" "scriptvars $2 $3 $4")" "$4"; }
off() { dc "$1" "refinfo $2" | grep -q "disabled=true"; }
panel_on() { [ "$(var "$1" $PANEL LoadElevatorPanelScript bStartDeactivated)" = false ]; }
go() { dc "$1" "console player.moveto $2" >/dev/null; sleep 12; wait_ingame "$1" 60 || verdict VOID "$1 didn't come back from the move to $2"; sleep 4; }
stage() { dc "$1" "console setstage $2 $3" >/dev/null; wait_for 30 done_in "$1" "$2" "$3" || verdict VOID "$1: $2 never came to $3: $(dc "$1" "stages $2" | cut -c1-200)"; }
door_open() { [ "$(var "$1" $DOOR Default2StateActivator isOpen)" = true ]; }
# powered <who>: everything the power switches on, in that game
powered() {
	wait_for 60 done_in "$1" $ARCJET 85 || { say "look: $(dc "$1" "stages $ARCJET" | cut -c1-250)"; verdict YES "$1: the power never came on (stage 85)"; }
	wait_for 30 door_open "$1" || verdict YES "$1: the control room's door is shut"
	panel_on "$1" || verdict YES "$1: the elevator outside doesn't work"
	wait_for 20 eval "[ \"\$(var $1 $LIFT ElevatorMasterScript bStartDeactivated)\" = false ]" || verdict YES "$1: the elevator inside doesn't work"
	off "$1" $LIGHTS && verdict YES "$1: the generator room's lights are off"
	off "$1" $DARK || verdict YES "$1: what stands for the dark is still there"
	done_in "$1" $ARCJET 80 && verdict YES "$1: the generators' own step ran here too, which starts the attack"
	return 0
}

case "$1" in
begin)
	for w in host vm; do dc $w 'god on' >/dev/null; done
	stage host $CALL 10; stage host $CALL 20
	wait_for 40 done_in vm $ARCJET 20 || verdict VOID "the friend's ArcJet isn't at its 20: $(dc vm "stages $CALL" | cut -c1-200)"
	go host $TERMINAL; go vm $PANEL
	panel_on vm && verdict VOID "the friend's elevator outside works already"
	verdict NO "the host at the generators, the friend outside at an elevator without power" ;;
live)
	rmark host live; rmark vm live
	say "the generators by command (80)"; stage host $ARCJET 80
	wait_for 30 done_in vm $CALL 260 || verdict VOID "the friend's Call to Arms isn't at 260: $(dc vm "stages $CALL" | cut -c1-250)"
	go host $TRIGGER
	wait_for 30 done_in host $ARCJET 85 || { say "the trigger didn't take the move: 85 by command"; stage host $ARCJET 85; }
	wait_for 20 eval "rsince host live | grep -q \"ArcJet's main power is on here\"" || verdict YES "the host's game tells nobody of the power"
	wait_for 30 panel_on vm || verdict YES "the friend's elevator outside still has no power"
	done_in vm $ARCJET 85 && verdict YES "the friend's stage was set from outside, where its timer waits for what isn't loaded"
	verdict NO "the power is on for the host, and the friend can come in" ;;
ride)
	# The button opens both doors. The next press shuts them, and the ride starts as they close on a player standing inside
	# (+469410, +46B270): first into the game's elevator cell (0009BFFF), then out at the other end.
	say "$(bash "$RIG/walkto.sh" vm -67870 23330 0.6 30 20 2>&1 | tail -1)"
	dc vm "console $PANEL.activate player" >/dev/null; sleep 4
	say "$(bash "$RIG/walkto.sh" vm -67851 23620 0.6 20 15 2>&1 | tail -1)"
	dc vm "console $CAR.activate player" >/dev/null
	wait_for 40 eval "dc vm status | grep -qE 'cell=(0009BFFF|00080465)'" || verdict YES "the elevator doesn't take the friend in: $(dc vm status | cut -c1-200)"
	wait_for 60 eval "dc vm status | grep -q cell=00080465" || say "still in the elevator: $(dc vm status | cut -c1-200)"
	wait_ingame vm 60; verdict NO "the elevator took the friend in" ;;
power)
	done_in vm $ARCJET 85 || go vm $DOOR
	powered vm; verdict NO "the friend has the power" ;;
stuck)
	for w in host vm; do dc $w 'god on' >/dev/null; done
	dc vm 'net leave' >/dev/null; wait_for 20 not_joined || verdict VOID "the friend did not leave"
	stage vm $CALL 10; stage vm $CALL 20; stage vm $ARCJET 20; stage vm $ARCJET 80; stage vm $ARCJET 85
	stage host $CALL 10; stage host $CALL 20; stage host $CALL 260
	done_in host $ARCJET 80 || done_in host $ARCJET 85 && verdict VOID "the host's ArcJet has power"
	verdict NO "the friend has the power, the host is stuck without it" ;;
mend)
	rmark vm mend; ops_vm_join >/dev/null || verdict VOID "the friend did not join"
	wait_ingame vm 60
	wait_for 30 eval "rsince vm mend | grep -q \"ArcJet's main power is on here\"" || verdict YES "the friend's game doesn't tell of its power"
	go host $PANEL; wait_for 20 panel_on host || verdict YES "the host's elevator outside still has no power"
	go host $DOOR; powered host; verdict NO "the host's game is mended" ;;
*) sed -n '2,14p' "$0"; exit 2 ;;
esac
