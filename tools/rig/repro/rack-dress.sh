#!/bin/bash
# rack-dress.sh <rack> on|off: the host dresses their own armor rack, or bares it, as a player does: the rack opened with a real
# key, and the suit put on it or taken off in its menu with the controller. No console, no direct activate.
#   on   the left trigger (the player's side), the suit's row, A: put on the rack; the right trigger (the rack's side), its row,
#        Y: worn by the rack
#   off  the right trigger, the suit's row, A: back in the player's pockets
# The host holds the suit (on), or the rack does (off). Exit 0: done. 2 (VOID): not done, and why; what the friend sees is the plan's.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
RACK=$1; WHAT=$2; ITEM=${ITEM:-0001EED7}; ROW=${ROW:-.*Vault 111.*}
THEIRS=root.FilterHolder_mc.Menu_mc.ContainerList_mc                    # the rack's side
MINE=root.FilterHolder_mc.Menu_mc.PlayerInventory_mc.PlayerList_mc     # the player's side
run_cap 300
need_session
on_end eval 'dc host "pad unplug"'
[[ "$RACK" =~ ^FF[0-9A-F]{6}$ ]] && [[ "$WHAT" = on || "$WHAT" = off ]] || verdict VOID "usage: rack-dress.sh <rack> on|off"
pad() { dc host "pad $1" >/dev/null; sleep 1.2; }
on_rack() { dc host "contents $RACK" | grep -q "$ITEM"x1; }
off_rack() { ! on_rack; }
row_now() { rrows host ContainerMenu "$1" | sed -n 's/^000000 //p' | head -1; }
to_row() {   # to_row <list>: the suit's row on that side selected, found by its name
	local n key
	for key in down up; do for n in $(seq 1 40); do
		row_now "$1" | grep -qxE "$ROW" && return 0; pad "button $key 120"
	done; done
	return 1
}

_ropen_look host "$RACK" aim; on=$(dc host "crosshair $RACK")   # two racks have one name, so the game's rollover can't tell them apart
if [[ "$on" = *"aimed at FF"* ]]; then verdict VOID "another one is in the way: $on"; fi
if ! ropen host "$RACK"; then   # no real key reaches a locked PC, nor an aim whose crosshair is hidden: the pad's own A, at the rack
	why=$OPEN_WHY
	_ropen_look host "$RACK" aim; pad "button a 120"
	wait_for 5 menu_open host ContainerMenu || verdict VOID "the host did not open the rack: $why; nor did the pad's A"
	OPENED_BY="the pad's A"
fi
say "opened by $OPENED_BY"
if [ "$WHAT" = on ]; then
	pad "trigger l 1 150"; to_row "$MINE" || verdict VOID "no row '$ROW' on the player's side (at '$(row_now "$MINE")')"
	pad "button a 120"; wait_for 5 on_rack || verdict VOID "A did not put the suit on the rack: $(dc host "contents $RACK" | cut -c1-200)"
	pad "trigger r 1 150"; to_row "$THEIRS" || verdict VOID "no row '$ROW' on the rack's side (at '$(row_now "$THEIRS")')"
	dc host "gear $RACK" | grep -qE " worn=[0-9A-F,]*$ITEM" || pad "button y 120"
	say "the rack: $(dc host "gear $RACK" | cut -c1-200)"
else
	pad "trigger r 1 150"; to_row "$THEIRS" || verdict VOID "no row '$ROW' on the rack's side (at '$(row_now "$THEIRS")')"
	pad "button a 120"; wait_for 5 off_rack || verdict VOID "A did not take the suit off the rack: $(dc host "contents $RACK" | cut -c1-200)"
fi
pad "button b 120"; wait_for 5 eval '! menu_open host ContainerMenu' || verdict VOID "the rack's menu did not close"
verdict NO "the host's own rack was dressed ($WHAT) by hand"
