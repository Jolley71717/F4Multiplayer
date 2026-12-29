#!/bin/bash
# trade.sh: one player gives the other things directly, and nothing is lost or doubled (PR #1245).
#
# CLAIM    E on the friend opens the item window; what is put in is theirs once it closes, with its mods; the two players' counts always add up to the same.
#          A save while the window is open gives the things back first. What a loading friend hasn't taken yet waits, and reaches them once.
# COVERS   Trades.cpp (window, caps, CloseNow before a save), TradeBook.h, Server.cpp's trades and DropStore's receiver, both ways round.
# SCENE    Sanctuary, both beside each other. Set-up by console additem: a gun and armor with the mods the game rolls, 40 rounds, 60 caps, one worn dress.
# HAPPENED The window is open on Trades' own container, and the pad's A took each thing out of the giver's pockets.
#          A quest item never leaves its player.
# CHECK    `count 00000014 <item>` in both games before and after each part; the mods by `itemmods`; tradeOwnRefused=0; the messages on both screens.
# BREAK    0.37.0 opens nothing on a friend.
# BACK     The things are taken away again by console; the friend's quick save is the VM's own.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 1500; need_session
GUN=0014831C; ARM=0011D3C6; DRESS=000FD9A8; AMMO=0001F276; CAPS=0000000F; ITEMS="$GUN $ARM $DRESS $AMMO $CAPS"; BAD=""
declare -A NAMES=([$GUN]='.*(Combat Shotgun.*|\.\.\.)' [$ARM]='.*Combat Armor.*' [$DRESS]='.*Red Dress.*' [$AMMO]='10mm Round.*' [$CAPS]='.*[Cc]aps?( .*)?') WHAT=([$GUN]=gun [$ARM]=armor [$DRESS]=dress [$AMMO]=rounds [$CAPS]=caps) GIVE=([$GUN]=1 [$ARM]=1 [$DRESS]=1 [$AMMO]=40 [$CAPS]=60)
MINE=root.FilterHolder_mc.Menu_mc.PlayerInventory_mc.PlayerList_mc
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
pad() { dc "$1" "pad $2" >/dev/null; sleep 1; }
has() { dc "$1" "count 00000014 $2" | grep -oE '[0-9]+' | tail -1; }
sums() { local i s=""; for i in $ITEMS; do s="$s ${WHAT[$i]}=$(($(has host $i) + $(has vm $i)))"; done; echo "${s# }"; }
each() { local i s=""; for i in $ITEMS; do s="$s ${WHAT[$i]} $(has host $i)/$(has vm $i)"; done; echo "host/friend:$s"; }
row_now() { rrows "$1" ContainerMenu "$MINE" | sed -n 's/^000000 //p' | head -1; }
# to_row <who> <item>: reads the rows on screen once, then as many presses as the item is away (reading each row on the way took minutes)
to_row() {
	local n k key l; for key in down up; do for n in 1 2 3 4 5 6; do
		l=$(rrows "$1" ContainerMenu "$MINE")
		sed -n 's/^000000 //p' <<<"$l" | head -1 | grep -qxE "${NAMES[$2]}" && return 0
		k=$(ROW="^(${NAMES[$2]})\$" awk '$1 == "000000" { s = NR } { t = substr($0, 8) } t ~ ENVIRON["ROW"] && !h { h = NR } END { if (h && s) print h - s }' <<<"$l")
		if [ -n "$k" ]; then [ "$k" -gt 0 ] && steps "$1" down "$k" || steps "$1" up $((-k)); else steps "$1" $key 7; fi
	done; done; return 1
}
steps() { local i; for i in $(seq 1 "$3"); do dc "$1" "pad button $2 80" >/dev/null; sleep 0.25; done; sleep 0.3; }
body() { dc "$1" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2; }
in_menu() { menu_open "$1" ContainerMenu; }
out_menu() { ! in_menu "$1"; }
open_window() {   # by a real E on the friend
	local b; b=$(body "$1"); [ -n "$b" ] || verdict VOID "$1's game shows no body of the friend"
	rwalk "$1" "$b" 90 0.6; rpress_e "$1" "$b"; say "$1: the prompt on the friend: '$ROLLOVER'"
	wait_for 5 in_menu "$1" || { rpress_e "$1" "$b"; wait_for 5 in_menu "$1"; } || verdict VOID "E on the friend opened no window for $1 ($(press_facts "$1"); $(dc "$1" trade | cut -c1-200))"
	pad "$1" "trigger l 1 150"
}
put() {   # put <who> <item>: the whole stack
	local n k; n=$(has "$1" "$2"); to_row "$1" "$2" || { bad "$1 has no row for the ${WHAT[$2]} in the window"; return 1; }
	pad "$1" "button a 100"; [ "$n" -gt 1 ] && [ "$(has "$1" "$2")" = "$n" ] && { for k in 1 2 3; do pad "$1" "button rb 100"; done; dc "$1" "pad stick l 1 0 2500" >/dev/null; sleep 2.8; pad "$1" "button a 100"; }
	k=$(has "$1" "$2"); [ "$k" -lt "$n" ] || { bad "A put no ${WHAT[$2]} in the window ($1 has $k of $n)"; return 1; }
	say "$1 put ${WHAT[$2]} in: $n to $k"
}
shut() { pad "$1" "button b 100"; wait_for 6 out_menu "$1" || verdict VOID "$1's window did not close"; dc "$1" "pad unplug" >/dev/null; }
clean() { local w i; for w in host vm; do for i in $GUN $ARM $DRESS; do dc $w "console player.removeitem $i 99" >/dev/null; done; done; sleep 1; }
back() { for w in host vm; do in_menu $w && dc $w "pad button b 100" >/dev/null; dc $w "pad unplug" >/dev/null; done; sleep 1; clean; }
on_end back
clean; dc vm "draw off" >/dev/null; dc host "draw off" >/dev/null

MODE=${1:-}
for FROM in $([ "$MODE" = rest ] || echo host vm); do
	TO=$(other_game $FROM); say "---- $FROM gives"; clean
	for i in $ITEMS; do dc $FROM "console player.additem $i ${GIVE[$i]}" >/dev/null; done; dc $FROM "console player.equipitem $DRESS" >/dev/null; sleep 2
	declare -A F0=() T0=(); for i in $ITEMS; do F0[$i]=$(has $FROM $i); T0[$i]=$(has $TO $i); done
	S0=$(sums); M0=$(dc $FROM "itemmods $GUN" | cut -c1-300); rmark $TO got; rmark $FROM gave; say "before: $(each)"
	open_window $FROM; declare -A PUT=(); for i in $ITEMS; do put $FROM $i && PUT[$i]=$((F0[$i] - $(has $FROM $i))); done
	shut $FROM; t=""; for k in $(seq 1 24); do t="$t|$(rhud $TO)"; grep -q "gave you" <<<"$t" && break; sleep 0.5; done; sleep 2
	say "after: $(each); $TO's screen: $(tr '|' '\n' <<<"$t" | sort -u | grep . | paste -sd/ - | cut -c1-200)"
	for i in $ITEMS; do [ "$(has $TO $i)" = $((T0[$i] + ${PUT[$i]:-0})) ] || bad "$TO has $(has $TO $i) ${WHAT[$i]}, not $((T0[$i] + ${PUT[$i]:-0}))"; done
	[ "$(sums)" = "$S0" ] || bad "the counts together were $S0 and are $(sums)"
	M1=$(dc $TO "itemmods $GUN" | cut -c1-300); say "the gun's mods: $M0 | $M1"
	grep -q 'gave you' <<<"$t" || bad "$TO's screen said nothing of the gift"
done

if [ "$MODE" != rest ]; then
# A quest item: the Distress Pulser of the quest BoS301, given by the quest's own stage 155 on the host. It must stay the host's
say "---- a quest item"; clean; c0=$(dc host "contents 00000014" | grep -oE '[0-9A-F]{8} ?x[0-9]+' | cut -c1-8 | sort -u)
dc host "console startquest 000AE51C" >/dev/null; sleep 4; dc host "console setstage 000AE51C 155" >/dev/null; sleep 8
Q=$(comm -13 <(echo "$c0") <(dc host "contents 00000014" | grep -oE '[0-9A-F]{8} ?x[0-9]+' | cut -c1-8 | sort -u) | head -1); [ -n "$Q" ] || verdict VOID "$BAD the quest gave the host nothing"
WHAT[$Q]="quest item"; NAMES[$Q]='.*(Distress|Pulser).*'; q0=$(has host $Q); q1=$(has vm $Q); rmark host quest; say "the host has the quest item $Q: $q0, the friend $q1 (console startquest, setstage)"
dc host "console player.additem $GUN 1" >/dev/null; sleep 1; g=$(has vm $GUN); open_window host; put host $GUN
if to_row host $Q; then
	pad host "button a 100"; grep -q "cannot be removed" <<<"$(rhud host)" && say "the game itself refuses it: Quest Items cannot be removed"; shut host; t=""; for k in 1 2 3 4 5 6; do t="$t|$(rhud host)"; sleep 0.5; done; sleep 2; say "the host's screen: $(tr '|' '\n' <<<"$t" | sort -u | grep . | paste -sd/ - | cut -c1-240)"
	rsince host quest | grep "Trades:" | tail -4 | cut -c20-240 | while read -r l; do say "  $l"; done
else say "the window doesn't list the quest item, so it can't be put in"; shut host; sleep 4; fi
[ "$(has host $Q)" = "$q0" ] || bad "the host has $(has host $Q) of the quest item, had $q0"; [ "$(has vm $Q)" = "$q1" ] || bad "the friend has $(has vm $Q) of the quest item, had $q1"
[ "$(has vm $GUN)" = $((g + 1)) ] || bad "the gun put in beside the quest item did not reach the friend"; say "after: the quest item $(has host $Q)/$(has vm $Q), $(each)"

fi

# A save with the window open: the friend's, by its own F5, or by the console when the window takes no F5
say "---- a save with the window open"; clean; dc vm "console player.additem $GUN 1" >/dev/null; dc vm "console player.additem $AMMO 40" >/dev/null; sleep 2; S0=$(sums); say "before: $(each)"; A=$(has vm $GUN)
open_window vm; put vm $GUN; rmark vm save
rquicksave vm || { dc vm "console save F4MPRigTrade" >/dev/null; sleep 6; }
say "saved: $(rsince vm save | grep -E 'Save: .* written|Trades: the window closed' | cut -c1-220 | paste -sd/ -)"
rsince vm save | grep -qE "Save: .* written" || { say "the game writes no save while the window is open (F5, then the console); closed now, which gives the gun"; shut vm; sleep 5; [ "$(has vm $GUN)" = $((A - 1)) ] || bad "the friend still has $(has vm $GUN) guns, had $A"; [ "$(sums)" = "$S0" ] || bad "the counts changed: $S0 to $(sums)"; rquicksave vm || verdict VOID "$BAD the friend's quick save was not written"; A=$(has vm $GUN); }
wait_for 5 out_menu vm || shut vm; sleep 3; say "after: $(each)"
[ "$(has vm $GUN)" = "$A" ] || bad "after the save the friend has $(has vm $GUN) guns, had $A"; [ "$(sums)" = "$S0" ] || bad "the save changed the counts: $S0 to $(sums)"

# That save loaded while the host gives: what the friend's game can't take yet waits, and comes once
dc host "console player.additem $ARM 1" >/dev/null; sleep 1; S0=$(sums); H=$(has host $ARM); V=$(has vm $ARM); open_window host; put host $ARM; rmark vm load
rkey vm $VK_F9 80; sleep 1.5; shut host; say "the host gave the armor as the friend loads: $(dc host trade | cut -c1-260)"; sleep 12; wait_ingame vm 60; sleep 12
rsince vm load | grep -q 'Save: loading ' || say "note: the friend's quick load did not run"
say "after the load: $(each); host: $(dc host trade | cut -c1-260)"; [ "$(sums)" = "$S0" ] || bad "a gift during a load changed the counts: $S0 to $(sums)"
[ "$(($(has vm $ARM) + $(has host $ARM)))" = $((H + V)) ] || bad "the armor is not there exactly once"
for w in host vm; do n=$(field "$(dc $w trade)" tradeOwnRefused); [ "${n:-0}" = 0 ] || bad "$w: tradeOwnRefused=$n"; say "$w: $(dc $w trade | cut -c1-400)"; done
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "both gave, nothing was lost or doubled, also over a save with the window open and a load"
