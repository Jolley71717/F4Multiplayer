#!/bin/bash
# weapon-rack.sh <rack base> <menu path,...>: the host builds a Contraptions weapon rack through workshop mode's own menu and puts a 10mm
# pistol on it with the controller; the friend must see it there (GitHub issue 1330).
# The path is the menu's own names down to the racks, split by commas (DECORATIONS,DISPLAY,WEAPON RACKS); a wrong one ends VOID and
# says where the menu stood. The base (030008A9, WeaponRack01) is the rack looked for there; WHO (host) builds and gives.
# Set-up by console, said so: a pistol in the giver's pockets. The rest is the player's: the bench's E, the menu's keys, Enter, the
# rack opened by a key (the pad's A when none reaches it), the pistol's row and A, and B.
# Looks, each said: the friend's copy of the rack; the pistol out of the rack's container and linked to it (the giver's
# RackDisplays line); the friend's copy placed, and held. Then both games' RackDisplays lines, which name what stopped it.
# REPRO: NO the friend's copy is placed and held (exit 0). YES it is not (exit 1). VOID exit 2.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 600; need_session
B=000250FE; BASE=${1:-}; GUN=${GUN:-00004822}; ROW=${ROW:-.*10mm.*}; WHO=${WHO:-host}; MENU=${2:-}; PUT=""
[[ "$BASE" =~ ^[0-9A-F]{8}$ ]] && [ -n "$MENU" ] || verdict VOID "usage: weapon-rack.sh <rack base> <menu path,...>"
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
ws_top "$WHO" || verdict VOID "the menu did not go back to its top ($(ws_path "$WHO"))"
IFS=, read -ra names <<<"$MENU"   # a name may hold a space
ws_nav "$WHO" "${names[@]}" || verdict VOID "the menu path: $WS_NAV"
for _ in $(seq 1 25); do [ "$(field "$(ws_state "$WHO")" heldBase)" = "$BASE" ] && break; rkey "$WHO" "$VK_RIGHT"; sleep 0.7; done
g=$(field "$(ws_state "$WHO")" held)
[ "$(field "$(ws_state "$WHO")" heldBase)" = "$BASE" ] || verdict VOID "no rack $BASE there (at '$(ws_path "$WHO")'; $(ws_state "$WHO" | cut -c1-200))"
ws_green "$WHO" || verdict VOID "the rack never turned green ($(ws_state "$WHO" | grep -oE 'canPlace=[a-z]+ placeStatus=[0-9]+'))"
rkey "$WHO" "$VK_ENTER"; sleep 1.5
[ "$(field "$(ws_state "$WHO")" held)" != "$g" ] && [ "$(field "$(dc "$WHO" "refinfo $g")" deleted)" = false ] || verdict VOID "Enter put nothing down"
PUT=$g; ws_leave "$WHO"; say "built from the menu: $g, base $BASE (left workshop mode $WS_LEFT)"
_has_copy() { COPY=$(ws_copy_of "$TO" "$g"); [ -n "$COPY" ]; }
if wait_for 20 _has_copy; then say "look rack: $TO's copy of it is $COPY: $(_ws_stand "$TO" "$COPY"); $WHO's: $(_ws_stand "$WHO" "$g")"
else say "look rack: FAIL: $TO has no copy of $g after 20 s"; fi

if ! ropen "$WHO" "$g"; then   # no real key reaches a locked PC: the pad's own A, at the rack
	why=$OPEN_WHY; _ropen_look "$WHO" "$g" aim; pad "button a 120"
	wait_for 5 menu_open "$WHO" ContainerMenu || verdict VOID "the rack did not open: $why; nor did the pad's A"
	OPENED_BY="the pad's A"
fi
say "opened by $OPENED_BY"
pad "trigger l 1 150"; to_row || verdict VOID "no row '$ROW' on the player's side (at '$(row_now)')"
say "put in: $(row_now)"; pad "button a 120"
wait_for 5 eval 'dc "$WHO" "contents $g" | grep -q "${GUN}x1"' || verdict VOID "A did not put the pistol in the rack: $(dc "$WHO" "contents $g" | cut -c1-200)"
pad "button b 120"; wait_for 5 eval '! menu_open "$WHO" ContainerMenu' || verdict VOID "the rack's menu did not close"
_out() { ! dc "$WHO" "contents $g" | grep -q "${GUN}x1"; }
wait_for 10 _out || { lines; verdict VOID "the rack's own script never took the pistol out of its container: $(dc "$WHO" "contents $g" | cut -c1-200)"; }
_told() { rsince "$WHO" rack | grep -qE 'RackDisplays: our racks show [1-9]'; }
wait_for 15 _told || fail "$WHO's game never told the pistol on its rack $g"
_placed() { rsince "$TO" rack | grep -qE "RackDisplays: placed copy [0-9A-F]{8} of player [0-9]+'s rack weapon $GUN"; }
wait_for 30 _placed || fail "$TO's game was told and placed no pistol (its copy of the rack: ${COPY:-none})"
_held() { dc "$TO" 'net status' | grep -oE 'racks=.*' | grep -qE ' held=[1-9]'; }
wait_for 15 _held || fail "$TO's pistol was placed and never held"
lines; verdict NO "$TO sees the pistol on $WHO's rack $g"
