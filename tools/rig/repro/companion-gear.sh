#!/bin/bash
# companion-gear.sh: armor and a gun a player puts on their companion don't show on the companion in a friend's game (a Nexus
# report on a recent build, 2026-12-15). The host's player has Piper as their companion and gives her gear in the trade window.
#   1. Both games joined, side by side (rig.sh join). Piper enabled, brought to the host's player (console moveto) and made their
#      companion (console SetCompanion); the host's player given the gear (console additem). All set-up, said.
#   2. The trade: her trade window opened (console Actor.OpenInventory, the window her "Let's trade" opens), each item handed over
#      and put on her by the pad's own buttons there (the left trigger: the player's side; A: give; the right one: hers; Y: equip).
#   3. The looks (LOOKS, in this order), each comparing what the two games' Pipers wear (dev `gear`), up to WAIT s, then at LATE s
#      when they differ (late, or never):
#        equip    after the trade
#        shared   Road Leathers, which both games' Pipers carry, put on her by the host (the trade window again)
#        settle   SETTLE s later, nothing done: the engine hasn't put her own gun or coat back on the copy
#        save     the friend's real F5: the copy gives its loan back first, and wears the gear again after
#        cell     the friend's game leaves her cell and comes back (console coc)
#        load     the friend's real F9 of that quick save, and in the session again
#        off      a piece taken off her by the host (console unequipitem) comes off in the friend's game, and is not left on the copy
#        farm     the lent gun taken from the copy (console removeitem, standing in for a pickpocket), then a real F5: not lent again
#                 (the copy then shows her own gun, by design)
#        dismiss  the host dismisses her (console DismissCompanion): the copy holds none of the gear and wears its own again
# REPRO: YES when any look fails (each one is said, with both games' lists). NO when all pass. VOID when the scene couldn't be made.
# The quick save stays on the VM, as the game keeps its quick saves. Piper stays dismissed, with the gear, in the host's world.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
PIPER=00002F1F; CELL=${CELL:-SanctuaryExt}; AWAY=${AWAY:-SunshineTidingsExt}
# AWAY: far enough that her cell unloads (an interior keeps the cells outside it). Not Diamond City: her scene at its gate starts in
# the friend's game, the session keeps that quest's stages, and from the next join on her copy there is in that scene and never comes
WAIT=${WAIT:-20}; LATE=${LATE:-60}; SETTLE=${SETTLE:-45}
LOOKS=${LOOKS:-equip shared settle save cell load off farm dismiss}
DRESS=000FD9A8; HELMET=0011E2C8; ARM=0011D3C6; GUN=0014831C; LEATHERS=000AF0E2  # Red Dress, Combat Armor Helmet and Right Arm, Combat Shotgun; Road Leathers: hers
GEAR="$DRESS $HELMET $ARM $GUN"
run_cap 1800
need_session
FAILED=""
worn() { dc "$1" "gear $PIPER" | grep -oE '(^| )worn=[^ ]*' | head -1 | sed 's/.*worn=//' | tr ',' '\n' | grep -E '^[0-9A-F]{8}$' | sort | paste -sd, -; }
same() { HOST_WORN=$(worn host); VM_WORN=$(worn vm); [ -n "$HOST_WORN" ] && [ "$HOST_WORN" = "$VM_WORN" ]; }
holds() { dc "$1" "contents $PIPER" | grep -qE " $2x[0-9]+"; }
wears() { worn "$1" | tr ',' '\n' | grep -qx "$2"; }
bad() { FAILED="$FAILED $1"; say "look $1: FAIL: $2"; say "  the friend's game: $(dc vm "gear $PIPER" | grep -oE '(match=.*|unrolled=[^ ]*)' | paste -sd' ' | cut -c1-260)"; }
# look <name>: the two Pipers wear the same
look() {
	local t=$SECONDS
	if wait_for "$WAIT" same; then say "look $1: the same in both games after $((SECONDS - t)) s: $HOST_WORN"; return 0; fi
	wait_for $((LATE - WAIT)) same && { say "look $1: LATE, the same only after $((SECONDS - t)) s"; FAILED="$FAILED $1(late)"; return 1; }
	bad "$1" "at $LATE s the host's Piper wears $HOST_WORN, the friend's copy $VM_WORN"; return 1
}
pad() { dc host "pad $1" >/dev/null; sleep 1.2; }
trade_open() { dc host "console $PIPER.cf \"Actor.OpenInventory\" 1" >/dev/null; wait_for 10 menu_open host ContainerMenu || verdict VOID "Piper's trade window did not open"; sleep 2; }
trade_close() { pad "button b 120"; wait_for 5 eval '! menu_open host ContainerMenu' || verdict VOID "the trade window did not close"; dc host "pad unplug" >/dev/null; }
# row_now: the name on the row the window has selected (drawn in black, the others in white)
row_now() {
	rmark host row; dc host "gfx ContainerMenu root.FilterHolder_mc.Menu_mc.ContainerList_mc 4" >/dev/null
	rsince host row | grep -E "ContainerList_mc\.[^ ]*textField .*text='.*' color=000000" | tail -1 | sed -E "s/.*text='(.*)' color=000000.*/\1/"
}
# The game rolls mods on an added item, which go in its name (Heavy Combat Armor Right Arm); the list cuts a long one off ("Tactical Hardened Piercing Automatic Co...": the gun's)
declare -A NAMES=([$DRESS]='.*Red Dress.*' [$HELMET]='.*Combat Armor.* Helmet.*' [$ARM]='.*Combat Armor.* Right Arm.*' [$GUN]='.*(Combat Shotgun.*|\.\.\.)' [$LEATHERS]='.*Road Leathers.*')
# equip_in_window <item...>: on her side of the window, each item's row found by its name, then Y on it
equip_in_window() {
	local want n key; pad "trigger r 1 150"
	for want in "$@"; do
		wears host "$want" && continue
		for key in down up; do for n in $(seq 1 12); do
			row_now | grep -qxE "${NAMES[$want]}" && break 2; pad "button $key 120"
		done; done
		row_now | grep -qxE "${NAMES[$want]}" || { say "no row '${NAMES[$want]}' in her list (at '$(row_now)')"; return 1; }
		pad "button y 120"; wait_for 4 wears host "$want" || { say "Y on '${NAMES[$want]}' did not put it on (worn $(worn host))"; return 1; }
	done
	for want in "$@"; do wears host "$want" || return 1; done
}
on_end dc host "pad unplug"

say "companion-gear: looks: $LOOKS"
dc host "console $PIPER.enable" >/dev/null; dc host "console $PIPER.moveto player" >/dev/null; sleep 4
dc host "console cqf Followers \"FollowersScript.SetCompanion\" $PIPER 1 1 1" >/dev/null
ours() { [ "$(field "$(dc host companions)" ours)" = true ]; }
mirrored() { dc vm "mirror $PIPER" | grep -q 'mirror=true loaded=true'; }
wait_for 20 ours || verdict VOID "Piper is not the host's companion ($(dc host companions | cut -c1-160))"
wait_for 40 mirrored || verdict VOID "the friend's game does not mirror Piper ($(dc vm "mirror $PIPER" | cut -c1-160))"
wait_for 20 same || verdict VOID "the two Pipers differ before any trade (host $HOST_WORN, friend $VM_WORN)"
OWN=$VM_WORN; say "set-up: Piper is the host's companion and mirrored (console); both wear $OWN"
for i in $GEAR; do holds vm "$i" && verdict VOID "the friend's Piper carries $i already"; dc host "console player.additem $i 1" >/dev/null; done; sleep 1

rmark host run; rmark vm run
trade_open; pad "trigger l 1 150"
for n in $(seq 1 14); do
	left=""; for i in $GEAR; do holds host "$i" || left="$left $i"; done
	[ -z "$left" ] && break; pad "button a 120"
done
[ -z "$left" ] || verdict VOID "the pad did not hand over$left ($(dc host "contents $PIPER"))"
# shellcheck disable=SC2086 # a list of items
equip_in_window $GEAR || verdict VOID "the pad did not put all of $GEAR on her (worn $(worn host))"
trade_close; say "the trade, by the pad: the host's Piper wears $(worn host)"

for l in $LOOKS; do
	case $l in
	equip | settle) [ $l = settle ] && sleep "$SETTLE"; look $l ;;
	shared)
		trade_open; equip_in_window $LEATHERS || verdict VOID "the pad did not put the Road Leathers on her"; trade_close; look shared ;;
	save)
		rmark vm save; rquicksave vm || verdict VOID "the friend's quick save (a real F5) was not written"; wait_ingame vm 30
		GAVE=$(rsince vm save | grep -E "Equipment: $PIPER.* gave back [0-9]+ of [0-9]+ lent" | tail -1)
		N=$(grep -oE 'gave back [0-9]+ of [0-9]+' <<<"$GAVE"); read -r _ _ A _ B <<<"$N"
		if [ -z "$N" ] || [ "$A" != "$B" ] || [ "$A" = 0 ]; then bad save "the save did not give the loan back ('${N:-no line}')"; else say "save: $N lent items before it was written"; fi
		look save ;;
	farm)
		holds vm $GUN || { bad farm "the copy holds no gun to take"; continue; }
		dc vm "console $PIPER.removeitem $GUN 1" >/dev/null; sleep 3
		rquicksave vm || verdict VOID "the friend's second quick save was not written"; wait_ingame vm 30; sleep "$WAIT"
		if holds vm $GUN; then bad farm "the gun taken from the copy was lent again after a save"; else say "look farm: the gun taken from the copy is not lent again after a save"; fi
		;;
	cell)
		rmark vm cell; dc vm "console coc $AWAY" >/dev/null; sleep 8; wait_ingame vm 60
		wait_for 40 eval '! mirrored' || verdict VOID "Piper stayed loaded in the friend's game with its player at $AWAY"
		dc vm "console coc $CELL" >/dev/null; sleep 8; wait_ingame vm 60
		wait_for 60 mirrored || verdict VOID "the friend's game does not mirror Piper after coming back"; look cell ;;
	load)
		rquickload vm || verdict VOID "the friend's game did not come back from its quick load (a real F9)"
		joined() { dc vm 'net status' | grep -q 'status=joined'; }
		wait_for 60 joined || verdict VOID "the friend's game is not in the session again after the load"
		wait_for 60 mirrored || verdict VOID "the friend's game does not mirror Piper after the load"; look load ;;
	off)
		wears host $ARM || { bad off "the host's Piper wears no arm piece to take off"; continue; }
		dc host "console $PIPER.unequipitem $ARM" >/dev/null; sleep 2
		wears host $ARM && verdict VOID "the arm piece did not come off the host's Piper"
		look off; holds vm $ARM && bad off "the arm piece is still in the copy's pockets" ;;
	dismiss)
		dc host "console cqf Followers \"FollowersScript.DismissCompanion\" $PIPER 0 1" >/dev/null
		wait_for 15 eval '! ours' || verdict VOID "Piper was not dismissed"
		sleep "$WAIT"; left=""; for i in $GEAR; do holds vm "$i" && left="$left $i"; done
		if ! mirrored; then say "look dismiss: the friend's game no longer mirrors her"; fi
		if [ -n "$left" ]; then bad dismiss "$WAIT s after it the copy still holds$left"
		elif [ "$(worn vm)" != "$OWN" ]; then bad dismiss "the copy wears $(worn vm), not its own $OWN"
		else say "look dismiss: the gear is given back and she wears her own again"; fi ;;
	*) verdict VOID "no look '$l'" ;;
	esac
done
say "the friend's log: $(rsince vm run | grep -E "Equipment: $PIPER.*companion" | cut -d']' -f4- | cut -c1-160 | tail -6 | paste -sd'|' -)"
say "counters: $(dc vm 'net status' | grep -oE 'companionGear=[^ ]*')"
rkeep host companion-gear; rkeep vm companion-gear
[ -z "$FAILED" ] && verdict NO "the friend's Piper matched the host's at every look ($LOOKS)"
verdict YES "looks that failed:$FAILED"
