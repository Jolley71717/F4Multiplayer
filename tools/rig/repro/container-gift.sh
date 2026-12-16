#!/bin/bash
# container-gift.sh: with the host's container gifts on, a weapon or armor put in a container never shows in the friend's game (a
# Nexus report on 0.31.0, 2026-12-15).
#   0. bContainerGifts = true in the HOST's ini before its game starts (it is read as a session is hosted); both games joined.
#   1. GIVER's player gets a gun and a dress (console additem, set-up), opens BOX with a real key and puts both in by the pad's own
#      buttons in the container menu (the left trigger: the player's side; A: put), then closes it.
#   2. The other player opens the same box with a real key. The looks:
#        told   their game knows both gifts lie in the box (dev `gifts list`)
#        open   both are in the list the menu draws as it opens, within OPEN_SEE s, nothing pressed
#        switch when they are not: in the list after another category and back on the box's side (the right trigger, then the pad's
#               right and left), which says they are only drawn late
#        tabs   after another category and back each is in the list once, not twice
#        take   A on each row takes it: in the taker's pockets, and no longer in the giver's box
#        box    the looker's quantity box is up (A on a stack of 20 shells, put in their own box by console) while the giver puts both
#               in: the confirm moves shells and nothing else, and both gifts are in the list after it
#        all    Take All (X) takes both, and they no longer lie in the giver's box
#   3. The same the other way round (GIVERS, in this order).
# REPRO: YES when a look fails (each one said), NO when all pass, VOID when the scene couldn't be made.
# BOX: a container of the game's own world, in no settlement's building (PR 827 is about built ones). The items taken stay with the
# taker's player; nothing is saved.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
BOX=${BOX:-000A8826}; BOX_NAME=${BOX_NAME-Mailbox}; CELL=${CELL:-SanctuaryExt}
GUN=0014831C; DRESS=000FD9A8; SHELLS=0001F673; ITEMS="$GUN $DRESS"; OPEN_SEE=${OPEN_SEE:-5}; GIVERS=${GIVERS:-host vm}
declare -A NAMES=([$GUN]='.*(Combat Shotgun.*|\.\.\.)' [$DRESS]='.*Red Dress.*' [$SHELLS]='Shotgun Shell.*')   # the game rolls mods on an added item, which go in its name; a long one is cut off with ...
LIST=root.FilterHolder_mc.Menu_mc.ContainerList_mc                        # the box's side
MINE=root.FilterHolder_mc.Menu_mc.PlayerInventory_mc.PlayerList_mc       # the player's side
run_cap 1800
need_session
FAILED=""
bad() { FAILED="$FAILED $1"; say "look $1: FAIL: $2"; say "  their game: $(dc "$TO" gifts | cut -c1-400)"; }
pad() { dc "$1" "pad $2" >/dev/null; sleep 1.2; }
count() { dc "$1" "gifts count $BOX $2"; }                            # "<box> holds N of <item>; our player M"
in_box() { count "$1" "$2" | grep -oE 'holds [0-9]+' | cut -d' ' -f2; }
in_pockets() { count "$1" "$2" | grep -oE 'our player [0-9]+' | cut -d' ' -f3; }
# drawn <who>: the rows the box's list draws now, one a line. Only the log's lines since this read was asked for: an earlier read's
# rows among them once passed for a list that showed both. "Item": a row of the movie not in use.
drawn() {
	rmark "$1" drawn; dc "$1" "gfx ContainerMenu $LIST 4" >/dev/null
	rsince "$1" drawn | grep -F "gfx: $LIST." | grep -E "textField .*visible=true .*text='" | sed -E "s/.*text='(.*)' color=.*/\1/" | grep -vx Item
}
# row_now <who> [list]: the selected row's name on that side (the box's by default)
row_now() {
	rmark "$1" row; dc "$1" "gfx ContainerMenu ${2:-$LIST} 4" >/dev/null
	rsince "$1" row | grep -F "gfx: ${2:-$LIST}." | grep -E "textField .*text='.*' color=000000" | tail -1 | sed -E "s/.*text='(.*)' color=000000.*/\1/"
}
shows_all() { local i d; d=$(drawn "$1"); for i in $ITEMS; do grep -qxE "${NAMES[$i]}" <<<"$d" || return 1; done; }
to_row() {   # to_row <who> <item> [list]: the item's row on that side selected, found by its name
	local n key
	for key in down up; do for n in $(seq 1 25); do
		row_now "$1" "$3" | grep -qxE "${NAMES[$2]}" && return 0; pad "$1" "button $key 120"
	done; done
	return 1
}
open_box() { ropen "$1" "$BOX" "$BOX_NAME" || verdict VOID "$1 did not open the box: $OPEN_WHY"; say "$1 opened it by $OPENED_BY"; }
close_box() { pad "$1" "button b 120"; wait_for 5 eval "! menu_open $1 ContainerMenu" || verdict VOID "$1's container menu did not close"; dc "$1" "pad unplug" >/dev/null; }
# quantity_up <who>: the menu's quantity box is up (the movie never hides it: it is faded out to alpha 0)
quantity_up() {
	rmark "$1" quantity; dc "$1" "gfx ContainerMenu root.FilterHolder_mc.Menu_mc 1" >/dev/null
	rsince "$1" quantity | grep -F "Menu_mc.QuantityMenu_mc " | grep -q "visible=true" && ! rsince "$1" quantity | grep -F "Menu_mc.QuantityMenu_mc " | grep -q "alpha=0.00"
}
gear_up() { local i; for i in $ITEMS; do dc "$1" "console player.removeitem $i 99" >/dev/null; dc "$1" "console player.additem $i 1" >/dev/null; done; sleep 1; }   # set-up
# put_in <who>: the box opened by a real key, both items put in by the pad, the menu closed
put_in() {
	local i n
	open_box "$1"; pad "$1" "trigger l 1 150"
	for i in $ITEMS; do
		n=$(in_pockets "$1" "$i"); to_row "$1" "$i" "$MINE" || verdict VOID "no row '${NAMES[$i]}' on $1's side (at '$(row_now "$1" "$MINE")')"
		pad "$1" "button a 120"; wait_for 5 eval "[ \"\$(in_pockets $1 $i)\" -lt $n ]" || verdict VOID "A did not put $i in the box ($(count "$1" "$i"))"
	done
	close_box "$1"; say "put in by the pad: $ITEMS; $1: $(dc "$1" gifts | cut -c1-300)"
}
told() { local l i; l=$(dc "$TO" "gifts list"); for i in $ITEMS; do grep -qE "base=$i .* in $BOX " <<<"$l" || return 1; done; }
on_end eval 'dc host "pad unplug"; dc vm "pad unplug"'

for w in host vm; do say "$w: $(dc $w gifts | cut -c1-120)"; done
for w in host vm; do dc $w gifts | grep -q "gifts=on" || verdict VOID "container gifts are not on in $w's game: bContainerGifts = true in the host's ini, then host again"; done
for w in host vm; do for i in $ITEMS; do [ "$(in_box $w $i)" = 0 ] || verdict VOID "$w's box holds $i already: $(count $w $i)"; done; done

for FROM in $GIVERS; do
	TO=$(other_game "$FROM"); say "---- $FROM gives, $TO looks"
	gear_up "$FROM"; declare -A HAD=(); for i in $ITEMS; do HAD[$i]=$(in_pockets "$TO" "$i"); done
	rmark host "$FROM"; rmark vm "$FROM"
	put_in "$FROM"
	if wait_for 15 told; then say "look told: $TO's game knows both gifts lie there"; else bad "told($FROM)" "after 15 s $TO's game lists $(dc "$TO" "gifts list" | cut -c1-300)"; fi
	open_box "$TO"
	if wait_for "$OPEN_SEE" shows_all "$TO"; then say "look open: both are drawn as the menu opens: $(drawn "$TO" | paste -sd, -)"
	else
		bad "open($FROM)" "$OPEN_SEE s after it opened the menu draws '$(drawn "$TO" | paste -sd, -)'; the box holds $(for i in $ITEMS; do in_box "$TO" "$i"; done | paste -sd,)"
	fi
	pad "$TO" "trigger r 1 150"   # the box's side
	if ! shows_all "$TO"; then
		pad "$TO" "button right 120"; say "the next category draws '$(drawn "$TO" | paste -sd, -)'"; pad "$TO" "button left 120"
		if shows_all "$TO"; then say "look switch: both are drawn once another category was picked and the first one again, so they were only drawn late"
		else bad "switch($FROM)" "after another category and back it still draws '$(drawn "$TO" | paste -sd, -)'"; fi
	else
		pad "$TO" "button right 120"; pad "$TO" "button left 120"; D=$(drawn "$TO")
		if shows_all "$TO" && [ -z "$(sort <<<"$D" | uniq -d)" ]; then say "look tabs: each once after another category and back: $(paste -sd, - <<<"$D")"
		else bad "tabs($FROM)" "after another category and back it draws '$(paste -sd, - <<<"$D")'"; fi
	fi
	for i in $ITEMS; do
		if ! to_row "$TO" "$i"; then bad "take($FROM)" "no row to take $i from"; continue; fi
		pad "$TO" "button a 120"
		wait_for 10 eval "[ \"\$(in_pockets $TO $i)\" -gt ${HAD[$i]:-0} ]" || bad "take($FROM)" "$i did not reach $TO's pockets ($(count "$TO" "$i"))"
	done
	close_box "$TO"; sleep 2
	for i in $ITEMS; do [ "$(in_box "$FROM" "$i")" = 0 ] || bad "take($FROM)" "$i still lies in $FROM's box ($(count "$FROM" "$i"))"; done

	gear_up "$FROM"; for i in $ITEMS; do HAD[$i]=$(in_pockets "$TO" "$i"); done
	dc "$TO" "console $BOX.additem $SHELLS 20" >/dev/null; sleep 1; HAD[$SHELLS]=$(in_pockets "$TO" "$SHELLS")
	open_box "$TO"; pad "$TO" "trigger r 1 150"; to_row "$TO" "$SHELLS" || verdict VOID "no row of shells on the box's side for $TO"
	pad "$TO" "button a 120"; wait_for 4 quantity_up "$TO" || verdict VOID "no quantity box came up for $TO's 20 shells"
	put_in "$FROM"; wait_for 15 told || bad "box($FROM)" "$TO's game does not know both gifts"
	sleep 2; say "behind the quantity box $TO's menu draws '$(drawn "$TO" | paste -sd, -)'"; quantity_up "$TO" || bad "box($FROM)" "the quantity box went as the gifts came"
	pad "$TO" "button a 120"; sleep 2
	say "after the confirm: shells $(count "$TO" "$SHELLS"); gun $(count "$TO" "$GUN"); dress $(count "$TO" "$DRESS")"
	[ "$(in_pockets "$TO" "$SHELLS")" -gt "${HAD[$SHELLS]}" ] || bad "box($FROM)" "the confirm moved no shells"
	for i in $ITEMS; do [ "$(in_pockets "$TO" "$i")" = "${HAD[$i]}" ] || bad "box($FROM)" "the confirm moved $i, not only shells"; done
	if wait_for 5 shows_all "$TO"; then say "look box: shells moved, and both gifts are drawn after it: $(drawn "$TO" | paste -sd, -)"; else bad "box($FROM)" "after the quantity box the menu draws '$(drawn "$TO" | paste -sd, -)'"; fi
	pad "$TO" "button x 120"; sleep 4; F=$FAILED
	for i in $ITEMS; do
		[ "$(in_pockets "$TO" "$i")" -gt "${HAD[$i]}" ] || bad "all($FROM)" "Take All did not bring $i ($(count "$TO" "$i"))"
		[ "$(in_box "$FROM" "$i")" = 0 ] || bad "all($FROM)" "$i still lies in $FROM's box ($(count "$FROM" "$i"))"
	done
	[ "$F" = "$FAILED" ] && say "look all: Take All brought both"
	! menu_open "$TO" ContainerMenu || close_box "$TO"; dc "$TO" "pad unplug" >/dev/null
done
say "host: $(dc host gifts | cut -c1-500)"; say "vm: $(dc vm gifts | cut -c1-500)"
rkeep host container-gift; rkeep vm container-gift
[ -n "$FAILED" ] && verdict YES "looks that failed:$FAILED"
verdict NO "the gifts showed as the box opened and were taken, both ways round: $GIVERS"
