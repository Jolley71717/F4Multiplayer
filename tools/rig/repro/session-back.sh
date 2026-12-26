#!/bin/bash
# session-back.sh play | load | check | again: the host loads an earlier save, hosts, and takes the shared session back to it
# (common/SessionBack.h, docs/DESIGN.md "Going back to an earlier save"). Nothing may be lost or doubled, and the host may not be stuck.
# A phase each, as the friend has to join again in between (the plan's `need ... rejoin`):
#   play   Set-up by console, said so: one Stimpak and one RadAway in BOX in both games, one Rad-X for the host, one Purified Water
#          and one Jet for the friend, and a workshop box of the host's (wsreport place, wsfinish) made after the first save.
#          The host saves (S1). By the pad's own buttons the host then takes the Stimpak and puts the Rad-X in, the friend takes the RadAway
#          and puts the Water in BOX and the Jet in the host's new box. The host saves again (S2), stops hosting, loads S1 and hosts:
#          the question must come up with nothing hosted behind it, and its second button (Down, Enter: real keys) goes back.
#   load   Play's second half alone (stop, load S1, host, go back), for a play that stopped after both saves.
#   check  With the friend in again: every item is in exactly one place in each game, and the Jet is back in the friend's pockets.
#   again  The host stops, loads S1 once more and hosts: no question now, and the counts are the same. (Only what a player sees since
#          the going back would bring one: an NPC killed or a door opened in between. The scene has none.)
# The saves are console saves under names of their own (S1, S2), so none of the host player's is written over. They stay in the host's
# Saves folder and are named at the end, for its owner to remove (backup.sh check says them as new).
# REPRO: YES when an item is lost or doubled, or hosting did not start; NO when all is right; VOID when the scene couldn't be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1
BOX=${BOX:-000A8826}; BOX_NAME=${BOX_NAME-Mailbox}; BENCH=000250FE; WSBOX=${WSBOX:-0009F42A}
STIM=00023736; RADAWAY=00023742; RADX=00024057; WATER=000366C0; JET=000366C5
S1=f4mpback1; S2=f4mpback2; STATE=$CHECKS/session-back.state
LIST=root.FilterHolder_mc.Menu_mc.ContainerList_mc
MINE=root.FilterHolder_mc.Menu_mc.PlayerInventory_mc.PlayerList_mc
run_cap 1200
on_end eval 'dc host "pad unplug"; dc vm "pad unplug"'
pad() { dc "$1" "pad $2" >/dev/null; sleep 1.2; }
in_box() { dc "$1" "count ${3:-$BOX} $2" | grep -oE '^[0-9]+' | head -1; }
mine() { dc "$1" "count 00000014 $2" | grep -oE '^[0-9]+' | head -1; }
to_row() {   # to_row <who> <the row's name> <list>
	local n key
	for key in down up; do for n in $(seq 1 40); do
		rrows "$1" ContainerMenu "$3" | sed -n 's/^000000 //p' | head -1 | grep -qE "^$2" && return 0; pad "$1" "button $key 120"
	done; done
	return 1
}
# move <who> take|put <item> <its name> [box ref] [its name]: that player opens the box with a real key and moves one with A
move() {
	local w=$1 how=$2 i=$3 list=$LIST side=r ref=${5:-$BOX} was
	[ "$how" = put ] && { list=$MINE; side=l; }
	ropen "$w" "$ref" "${6-$BOX_NAME}" || { MOVE_WHY="$w did not open $ref: $OPEN_WHY"; return 1; }
	pad "$w" "trigger $side 1 150"; was=$(mine "$w" "$i")
	to_row "$w" "$4" "$list" || { MOVE_WHY="no row '$4' to $how for $w"; pad "$w" "button b 120"; return 1; }
	pad "$w" "button a 120"
	quantity_up "$w" && pad "$w" "button a 120"   # (a stack of the player's own: one is what it offers first)
	pad "$w" "button b 120"; wait_for 5 eval "! menu_open $w ContainerMenu"; dc "$w" "pad unplug" >/dev/null
	MOVED=$(($(mine "$w" "$i") - was))
	[ "$MOVED" != 0 ] || { MOVE_WHY="$w's A moved no $4"; return 1; }
	say "$w: $how $4 ($MOVED in the pockets)"
}
quantity_up() {
	rmark "$1" quantity; dc "$1" "gfx ContainerMenu root.FilterHolder_mc.Menu_mc 1" >/dev/null
	rsince "$1" quantity | grep -F "Menu_mc.QuantityMenu_mc " | grep -q "visible=true" && ! rsince "$1" quantity | grep -F "Menu_mc.QuantityMenu_mc " | grep -q "alpha=0.00"
}
host_saves() {   # host_saves <name>: a console save, and the session's copy with it
	rmark host "$1"; dc host "console save $1" >/dev/null
	wait_for 25 eval "rsince host $1 | grep -q 'a copy of the session is kept with the save'" || return 1
	say "the host saved $1: $(rsince host "$1" | grep -oE 'a copy of the session is kept.*' | tail -1)"; wait_ingame host 30
}
asking() { [ "$(field "$(dc host 'net back')" shown)" = true ]; }
hosts() { dc host "net status" | grep -q 'hosting=true'; }
# stops_hosting: by the menu's own button. (net stophost alone leaves bHost on: with it the game hosts again at once.)
labels() { dc "$1" mpmenu | grep -oE "buttons='[^']*'" | cut -d"'" -f2 | tr '|' '\n'; }
not_hosting() { ! hosts; }
stops_hosting() {
	local n; hosts || return 0
	dc host "mpmenu close" >/dev/null; sleep 1; dc host "mpmenu panel" >/dev/null; sleep 1.5
	n=$(labels host | grep -nx 'Stop hosting' | cut -d: -f1); [ -n "$n" ] || return 1
	dc host "mpmenu press $((n - 1))" >/dev/null; wait_for 8 not_hosting; dc host "mpmenu close" >/dev/null; sleep 5; not_hosting
}
# host_loads <name>: hosting stopped, the save loaded. The engine's own box ("Creations are currently loaded ... continue loading this
# save?") comes before the load and is answered with Enter while ours is not up.
host_loads() {
	local k; stops_hosting || verdict VOID "the host's Stop hosting did not stop it: $(dc host 'net status' | cut -c1-120)"
	rmark host load; dc host focus >/dev/null; dc host "console load $1" >/dev/null
	for k in $(seq 1 60); do
		sleep 2; asking && return 0
		if menu_open host MessageBoxMenu; then asking || rkey host $VK_ENTER; continue; fi
		rsince host load | grep -q 'Save: loading ' && dc host status | grep -q 'ingame=true' && return 0
	done
	return 1
}
FAILED=""
is() {   # is <what> <got> <wanted>
	if [ "$2" = "$3" ]; then say "ok: $1: $2"; else FAILED="$FAILED [$1: $2, not $3]"; say "FAIL: $1: $2, not $3"; fi
}
counts() {
	. "$STATE"; local w
	for w in host vm; do
		is "$w's box, the Stimpak the host's undone take gives back" "$(in_box $w $STIM)" 1
		is "$w's box, the RadAway the friend took" "$(in_box $w $RADAWAY)" 0
		is "$w's box, the Rad-X the host's undone put takes out" "$(in_box $w $RADX)" 0
		is "$w's box, the Water the friend put in" "$(in_box $w $WATER)" 1
	done
	is "the host's Stimpaks" "$(mine host $STIM)" "$H_STIM"; is "the host's Rad-X" "$(mine host $RADX)" "$H_RADX"
	is "the friend's RadAway" "$(mine vm $RADAWAY)" $((V_RADAWAY + 1)); is "the friend's Water" "$(mine vm $WATER)" $((V_WATER - 1))
	[ -n "$PUT_JET" ] && is "the friend's Jet, given back" "$(mine vm $JET)" "$V_JET"
}
finish() {
	rkeep host "session-back-$1"; rkeep vm "session-back-$1"
	[ -z "$FAILED" ] || verdict YES "$FAILED"
	verdict NO "$2"
}

goes_back() {   # goes_back <phase>: hosting stopped, S1 loaded, hosted, the question answered with its second button
	rmark host back; host_loads $S1 || verdict YES "the host's load of $S1 did not come back"
	asking || dc host "net host" >/dev/null
	wait_for 40 asking || verdict YES "no question came: $(dc host 'net back')"
	hosts && verdict YES "the session is shared behind the question"
	say "the question: $(rmsgbox host | cut -c1-300)"
	rkey host $VK_DOWN; sleep 0.5; rkey host $VK_ENTER
	wait_for 30 hosts || verdict YES "the host is stuck: $(dc host 'net back'), $(dc host 'net status' | cut -c1-200)"
	rsince host back | grep -E "Session: .*(earlier|set aside|is back at|carries on)" | cut -c1-300 | while read -r l; do say "  host: $l"; done
	rsince host back | grep -q "the session is back at the save's copy" || verdict YES "hosting started without going back"
	finish "$1" "asked, gone back, hosting"
}

case "$1" in
play)
	need_session; rm -f "$STATE"
	for i in $STIM $RADAWAY $RADX $WATER; do for w in host vm; do n=$(in_box $w $i); [ "${n:-0}" = 0 ] || dc $w "console $BOX.removeitem $i $n" >/dev/null; done; done
	say "set-up by console: BOX $BOX stocked in both games, an item or two for each player"
	for w in host vm; do for i in $STIM $RADAWAY; do dc $w "console $BOX.additem $i 1" >/dev/null; done; done
	dc host "console player.additem $RADX 1" >/dev/null; dc vm "console player.additem $WATER 1" >/dev/null; dc vm "console player.additem $JET 1" >/dev/null; sleep 2
	for w in host vm; do for i in $STIM $RADAWAY; do [ "$(in_box $w $i)" = 1 ] || verdict VOID "$w's box holds $(in_box $w $i) of $i, not 1"; done; done
	H_STIM=$(mine host $STIM); H_RADX=$(mine host $RADX); V_RADAWAY=$(mine vm $RADAWAY); V_WATER=$(mine vm $WATER); V_JET=$(mine vm $JET)
	host_saves $S1 || verdict VOID "no copy of the session came with the host's save"

	move host take $STIM Stimpak || verdict VOID "$MOVE_WHY"
	move host put $RADX 'Rad-X' || verdict VOID "$MOVE_WHY"
	move vm take $RADAWAY RadAway || verdict VOID "$MOVE_WHY"
	move vm put $WATER 'Purified Water' || verdict VOID "$MOVE_WHY"
	PUT_JET=""
	piece=$(dc host "wsreport place $WSBOX $BENCH" | grep -o "[0-9A-F]\{8\}" | head -1); sleep 2; dc host "wsfinish $piece $BENCH" >/dev/null
	copy_there() { COPY=$(ws_copy_of vm "$piece"); [ -n "$COPY" ]; }
	if [ -n "$piece" ] && wait_for 20 copy_there && move vm put $JET Jet "$COPY" ""; then PUT_JET=1; else say "NOT PLAYED: the Jet in the host's new box (${MOVE_WHY:-no copy of $piece})"; fi
	sleep 3; is "the Stimpak left the friend's box" "$(in_box vm $STIM)" 0; is "the Water came to the host's box" "$(in_box host $WATER)" 1
	[ -z "$FAILED" ] || verdict VOID "the moves were not shared: $FAILED"
	host_saves $S2 || verdict VOID "no copy of the session came with the host's second save"
	declare -p H_STIM H_RADX V_RADAWAY V_WATER V_JET PUT_JET | sed 's/^declare -- //' > "$STATE"

	goes_back play ;;
load)
	[ -s "$STATE" ] || verdict VOID "play did not get through"
	goes_back load ;;
check)
	need_session; [ -s "$STATE" ] || verdict VOID "play did not get through"
	. "$STATE"; back() { [ "$(in_box vm $STIM)" = 1 ] && [ "$(in_box host $WATER)" = 1 ] && { [ -z "$PUT_JET" ] || [ "$(mine vm $JET)" = "$V_JET" ]; }; }
	wait_for 40 back; sleep 5   # (and no more after that)
	counts; finish check "every item is in one place in both games" ;;
again)
	[ -s "$STATE" ] || verdict VOID "play did not get through"
	host_loads $S1 || verdict YES "the host's second load did not come back"
	hosts || dc host "net host" >/dev/null
	wait_for 40 hosts || verdict YES "the save went back to is asked about again, or hosting is stuck: $(dc host 'net back')"
	sleep 10; . "$STATE"
	is "the host's Stimpaks after a second load" "$(mine host $STIM)" "$H_STIM"; is "the host's box, Stimpak" "$(in_box host $STIM)" 1
	is "the host's box, Water" "$(in_box host $WATER)" 1; is "the host's box, RadAway" "$(in_box host $RADAWAY)" 0
	say "left in the host's Saves folder, for its owner to remove: $S1 and $S2 (.fos and .f4se)"
	finish again "no question for the save now played on, and the same counts" ;;
*) echo "session-back.sh play | load | check | again"; exit 2 ;;
esac
