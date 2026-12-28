#!/bin/bash
# weapon-rack.sh <rack base> <menu path,...> [gun] [row regex]: the host builds a Contraptions weapon rack through workshop mode's own menu
# and puts a weapon on it (a 10mm pistol unless told) with the controller; the friend must see it there (GitHub issue 1330).
# The path is the menu's own names down to the racks, split by commas (DECORATIONS,DISPLAY,WEAPON RACKS); a wrong one ends VOID and
# says where the menu stood. The base (030008A9, WeaponRack01) is the rack looked for there; WHO (host) builds and gives.
# Each rack takes its own kind of weapon and gives any other straight back: 03000BC5 pistols, 03000BC6 rifles, 0300099B heavy weapons.
# 03000997 found no spot in the street (placeStatus=10), nor did 030008A9 on 2026-12-27 (3); the other three did, on the house by SPOT.
# Set-up by console, said so: the weapon in the giver's pockets. The rest is the player's: the bench's E, the menu's keys, Enter, the
# rack opened by a key (the pad's X when none reaches it), the weapon's row and A, and B.
# Looks, each said: the friend's copy of the rack; the weapon out of the rack's container and linked to it (the giver's
# RackDisplays line); the friend's copy placed, and held. Then both games' RackDisplays lines, which name what stopped it.
# REPRO: NO the friend's copy is placed and held (exit 0). YES it is not (exit 1). VOID exit 2.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 900; need_session
B=000250FE; BASE=${1:-}; GUN=${3:-00004822}; ROW=${4:-.*10mm.*}; WHO=${WHO:-host}; MENU=${2:-}; PUT=""
[[ "$BASE" =~ ^[0-9A-F]{8}$ ]] && [ -n "$MENU" ] || verdict VOID "usage: weapon-rack.sh <rack base> <menu path,...> [gun] [row regex]"
TO=$(other_game "$WHO")
MINE=root.FilterHolder_mc.Menu_mc.PlayerInventory_mc.PlayerList_mc   # the player's side of the container menu
back() { ws_leave "$WHO"; [ -z "$PUT" ] || [ -n "$KEEP" ] || dc "$WHO" "wsscrap $PUT engine" >/dev/null; dc "$WHO" "pad unplug" >/dev/null; }
on_end back
pad() { dc "$WHO" "pad $1" >/dev/null; sleep 1.2; }
row_now() { rrows "$WHO" ContainerMenu "$MINE" | sed -n 's/^000000 //p' | head -1; }
to_row() {
	local n key
	for key in down up; do for n in $(seq 1 60); do row_now | grep -qxE "$ROW" && return 0; pad "button $key 120"; done; done
	return 1
}
lines() { local w; for w in "$WHO" "$TO"; do say "$w's log:"; rsince "$w" rack | grep -F 'RackDisplays:' | tail -12 | while read -r l; do say "  $l"; done; say "  $(dc "$w" 'net status' | grep -oE 'racks=.*refused=[0-9]+' | head -1)"; done; }
fail() { lines; verdict YES "$1"; }

dc "$WHO" "console player.additem $GUN 1" >/dev/null   # set-up
rmark "$WHO" rack; rmark "$TO" rack
_ws_in "$WHO" || ws_enter_real "$WHO" $B || { dc "$WHO" "pad button back 1800" >/dev/null; wait_for 8 _ws_in "$WHO"; } || verdict VOID "neither the E ($ENTER_SAID) nor the pad's Back opened workshop mode"
# shellcheck disable=SC2086
rwalk "$WHO" ${SPOT:--79750 89150} 60
IFS=, read -ra names <<<"$MENU"   # a name may hold a space
held_base() { field "$(ws_state "$WHO")" heldBase; }
# find_base [key]: from the menu's top down the path, then Right from recipe to recipe until BASE is held. With a key, each
# recipe's variants too (WeaponRack01 and PistolRack01 come from lists of them), by that key until the first one is back or
# nothing is held (then the key is no variant key: it left the level). SEEN: every base held on the way
find_base() {
	local key=${1:-} b first="" own
	ws_top "$WHO" || verdict VOID "the menu did not go back to its top ($(ws_path "$WHO"))"
	ws_nav "$WHO" "${names[@]}" || verdict VOID "the menu path: $WS_NAV"
	for _ in $(seq 1 25); do
		own=$(held_base); b=$own; SEEN="$SEEN $b"
		[ "$b" = "$BASE" ] && return 0
		[ "$own" = "$first" ] && return 1   # round once
		first=${first:-$own}
		if [ -n "$key" ]; then
			for _ in $(seq 1 12); do
				rkey "$WHO" "$key"; sleep 0.7; b=$(held_base)
				[ "$b" = "$BASE" ] && { SEEN="$SEEN $b"; return 0; }
				[ "$b" = 00000000 ] && return 1
				[ "$b" = "$own" ] && break
				SEEN="$SEEN $b"
			done
		fi
		rkey "$WHO" "$VK_RIGHT"; sleep 0.7
	done
	return 1
}
SEEN=""; find_base || find_base "$VK_UP" || find_base "$VK_DOWN" || verdict VOID "no rack $BASE there by Right, nor among the variants by Up or Down (held on the way: $(tr ' ' '\n' <<<"$SEEN" | sort -u | paste -sd' ' -))"
g=$(field "$(ws_state "$WHO")" held)
[ "$(field "$(ws_state "$WHO")" heldBase)" = "$BASE" ] || verdict VOID "no rack $BASE there (at '$(ws_path "$WHO")'; $(ws_state "$WHO" | cut -c1-200))"
ws_green "$WHO" || verdict VOID "the rack never turned green ($(ws_state "$WHO" | grep -oE 'canPlace=[a-z]+ placeStatus=[0-9]+'))"
rkey "$WHO" "$VK_ENTER"; sleep 1.5
[ "$(field "$(ws_state "$WHO")" held)" != "$g" ] || pad "button a 80"   # turned by the stick, the menu reads the controller
[ "$(field "$(ws_state "$WHO")" held)" != "$g" ] && [ "$(field "$(dc "$WHO" "refinfo $g")" deleted)" = false ] || verdict VOID "neither Enter nor the pad's A put it down"
PUT=$g; ws_leave "$WHO"; say "built from the menu: $g, base $BASE (left workshop mode $WS_LEFT)"
_has_copy() { COPY=$(ws_copy_of "$TO" "$g"); [ -n "$COPY" ]; }
if wait_for 20 _has_copy; then say "look rack: $TO's copy of it is $COPY: $(_ws_stand "$TO" "$COPY"); $WHO's: $(_ws_stand "$WHO" "$g")"
else say "look rack: FAIL: $TO has no copy of $g after 20 s"; fi

if ! ropen "$WHO" "$g"; then   # no real key reaches a locked PC: the pad's own A, at the rack
	why=$OPEN_WHY; _ropen_look "$WHO" "$g" aim; pad "button x 120"   # an empty rack: X is Transfer, A takes
	wait_for 5 menu_open "$WHO" ContainerMenu || verdict VOID "the rack did not open: $why; nor did the pad's X"
	OPENED_BY="the pad's X"
fi
say "opened by $OPENED_BY"
pad "trigger l 1 150"; to_row || verdict VOID "no row '$ROW' on the player's side (at '$(row_now)')"
say "put in: $(row_now)"; pad "button a 120"
wait_for 5 eval 'dc "$WHO" "contents $g" | grep -q "${GUN}x1"' || verdict VOID "A did not put the weapon in the rack (a rack gives back what is not its kind): $(dc "$WHO" "contents $g" | cut -c1-200)"
pad "button b 120"; wait_for 5 eval '! menu_open "$WHO" ContainerMenu' || verdict VOID "the rack's menu did not close"
_out() { ! dc "$WHO" "contents $g" | grep -q "${GUN}x1"; }
wait_for 10 _out || { lines; verdict VOID "the rack's own script never took the weapon out of its container: $(dc "$WHO" "contents $g" | cut -c1-200)"; }
_told() { rsince "$WHO" rack | grep -qE 'RackDisplays: our racks show [1-9]'; }
wait_for 15 _told || fail "$WHO's game never told the weapon on its rack $g"
_placed() { rsince "$TO" rack | grep -qE "RackDisplays: placed copy [0-9A-F]{8} of player [0-9]+'s rack weapon $GUN"; }
wait_for 30 _placed || fail "$TO's game was told and placed no weapon (its copy of the rack: ${COPY:-none})"
_held() { dc "$TO" 'net status' | grep -oE 'racks=.*' | grep -qE ' held=[1-9]'; }
wait_for 15 _held || fail "$TO's weapon was placed and never held"
lines; verdict NO "$TO sees the weapon on $WHO's rack $g"
