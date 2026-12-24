#!/bin/bash
# kill-camera.sh: does the menu's "Kill camera" row (bKillCamera) keep the game's kill camera away in a session (GitHub #674)?
#
# The host shoots raiders with real clicks, KILLS with the row on, then KILLS with it off, and the kill cameras the game started are
# counted from the mod's own line ("RealTime: the game started a kill cam"). The row is pressed in the mod's menu, as a player does.
# Set-up, said where it happens: the game's bVATSRangedSelective off (console setini), which takes its odds away, so a kill it can
# show is shown (the game's own setting: back on at the end); raiders made in front of the host (dev spawn) with 1 health (console setav).
# REPRO: NO   kill cameras with the row on, none with it off, and both of the game's settings back with it on again (exit 0).
#        YES  a kill camera with the row off, or a setting not held or not put back (exit 1).
#        VOID none came with the row on either: the "off" half then proves nothing (exit 2).
# Not covered: our own player's death (only that its setting is held), and VATS, which keeps its camera.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
KILLS=${KILLS:-4}; RAIDER=${RAIDER:-001AE38D}   # the raider vats-enter.sh uses
PISTOL=00004822; AMMO=0001F276
REPRO_YES_EXIT=1
run_cap 700
need_session
. "$RIG/assert.sh" >/dev/null 2>&1   # rig_input_ready, click_spot
CAM='RealTime: the game started a kill cam, by a hit'

labels() { dc host mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
press() {   # press <label regex>: that button of the page showing, within 8 s; its label in PRESSED
	local i l end=$((SECONDS + 8)) IFS
	while [ $SECONDS -lt $end ]; do
		i=0; IFS='|'
		for l in $(labels); do
			[[ $l =~ $1 ]] && { PRESSED=$l; unset IFS; dc host "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }
			i=$((i + 1))
		done
		unset IFS; sleep 0.5
	done
	return 1
}
row() { local l IFS='|'; for l in $(labels); do [[ $l =~ ^Kill\ camera ]] && { echo "$l"; return 0; }; done; return 1; }
set_row() {   # set_row On|Off
	local is
	dc host 'mpmenu close' >/dev/null; sleep 1; dc host focus >/dev/null; dc host 'mpmenu open' >/dev/null; sleep 1.5
	press '^Settings' && press '^Playing together' || verdict VOID "the menu's Playing together page was not reached (buttons: $(labels))"
	is=$(row) || verdict VOID "no Kill camera row on the page (buttons: $(labels))"
	[[ $is =~ $1 ]] || { press '^Kill camera'; is=$(row); }
	dc host 'mpmenu close' >/dev/null; sleep 1
	[[ $is =~ $1 ]] || verdict YES "the Kill camera row would not go $1 (it says '$is')"
	say "the menu's row: $is"
}
kills() {   # kills <tag>: KILLS raiders shot; CAMS: the kill cameras the game started meanwhile, DEAD: how many died
	local n r
	rmark host "$1"; DEAD=0
	for n in $(seq 1 "$KILLS"); do
		r=$(field "$(dc host "spawn $RAIDER 450")" ref); [ -n "$r" ] || verdict VOID "a raider could not be made"
		dc host "console $r.setav health 1" >/dev/null; sleep 1.2
		for _ in 1 2 3 4 5 6; do
			dc host "turnto $r 300 aim" >/dev/null; sleep 0.3; dc host 'click 120' >/dev/null; sleep 0.8
			[ "$(field "$(dc host "flags $r")" dead)" = true ] && { DEAD=$((DEAD + 1)); break; }
		done
		sleep 6   # a kill camera plays out
		dc host "remove $r" >/dev/null
	done
	CAMS=$(rsince host "$1" | grep -c "$CAM")
	say "$1: $DEAD of $KILLS raiders shot dead, $CAMS kill camera(s)"
}
restore() { dc host 'mpmenu close' >/dev/null; dc host 'console setini "bVATSRangedSelective:VATS" 1' >/dev/null; dc host 'draw off' >/dev/null; }

dc host 'god on' >/dev/null
say "set-up: the host armed by console (pistol, rounds), god mode on, the game's bVATSRangedSelective off (console setini)"
dc host "console player.additem $PISTOL 1" >/dev/null; dc host "console player.additem $AMMO 200" >/dev/null; dc host "console player.equipitem $PISTOL" >/dev/null
dc host 'console setini "bVATSRangedSelective:VATS" 0' >/dev/null
on_end restore
sleep 2; dc host 'draw on' >/dev/null; sleep 1
rig_input_ready host; click_spot host || verdict VOID "a click would not reach the host's game: $CLICK_SPOT"

set_row On; kills on; ON=$CAMS; ON_DEAD=$DEAD
rmark host held; set_row Off
rsince host held | grep -q "the game's kill camera is off .*bVATSDisable:VATS=true bVATSPlayerDeath:VATS=false" || verdict YES "the game's two settings were not held with the row off"
kills off; OFF=$CAMS; OFF_DEAD=$DEAD
rmark host back; set_row On
rsince host back | grep -q "the game's kill camera is as the game has it again .*bVATSDisable:VATS=false" || verdict YES "the game's settings were not put back with the row on again"
[ "$OFF" = 0 ] || verdict YES "$OFF kill camera(s) in $OFF_DEAD kills with the row off"
[ "$ON" -gt 0 ] || verdict VOID "no kill camera in $ON_DEAD kills with the row on: nothing to compare with"
[ "$OFF_DEAD" -gt 0 ] || verdict VOID "no raider died with the row off"
verdict NO "$ON kill camera(s) in $ON_DEAD kills with the row on, none in $OFF_DEAD with it off, and the game's settings back after"
