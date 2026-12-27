#!/bin/bash
# rack-menu.sh <menu path,...>: an armor rack built through workshop mode's own menu is told as a placed one is. The plan's racks
# are put there by the dev channel; this one the host builds with the keys (on a locked PC the pad stands in for them, dcfast.sh).
# The path is the menu's own names down to the racks, split by commas, with _ for a space, as the plan runner splits an argument
# at one (DECORATIONS,DISPLAY,ARMOR_RACKS); a wrong one ends VOID
# and says where the menu stood. BASE (030008AC) is the rack looked for there.
# Then the suit is put on it by console, said so, and the friend's copy must wear one like it within 20 s.
# REPRO: NO the friend's copy wears it (exit 0). YES it does not, with what the host's game says of the rack (exit 1). VOID exit 2.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 600; need_session
B=000250FE; BASE=${BASE:-030008AC}; ITEM=${ITEM:-0001EED7}; MENU=${1:-}; PUT=""
MENU=${MENU//\"/}; MENU=${MENU//_/ }
[ -n "$MENU" ] || verdict VOID "usage: rack-menu.sh <menu path,...>"
back() { ws_leave host; [ -z "$PUT" ] || dc host "wsscrap $PUT engine" >/dev/null; dc host "pad unplug" >/dev/null; }
on_end back
# a real E at the bench, else the pad's Back held, which enters workshop mode anywhere in the settlement
_ws_in host || ws_enter_real host $B || { dc host "pad button back 1800" >/dev/null; wait_for 8 _ws_in host; } || verdict VOID "neither the host's E ($ENTER_SAID) nor the pad's Back opened workshop mode"
rwalk host ${HOST_SPOT:--79750 89150} 60
ws_top host || verdict VOID "the menu did not go back to its top ($(ws_path host))"
IFS=, read -ra names <<<"$MENU"   # a name may hold a space
ws_nav host "${names[@]}" || verdict VOID "the menu path: $WS_NAV"
for _ in $(seq 1 25); do [ "$(field "$(ws_state host)" heldBase)" = "$BASE" ] && break; rkey host $VK_RIGHT; sleep 0.7; done
g=$(field "$(ws_state host)" held)
[ "$(field "$(ws_state host)" heldBase)" = "$BASE" ] || verdict VOID "no rack $BASE there (at '$(ws_path host)'; $(ws_state host | cut -c1-200))"
ws_green host || verdict VOID "the rack never turned green ($(ws_state host | grep -oE 'canPlace=[a-z]+ placeStatus=[0-9]+'))"
rkey host $VK_ENTER; sleep 1.5
[ "$(field "$(ws_state host)" held)" != "$g" ] && [ "$(field "$(dc host "refinfo $g")" deleted)" = false ] || verdict VOID "Enter put nothing down"
PUT=$g; ws_leave host; say "built from the menu: $g; $(dc host "wsracks $g")"
_has_copy() { COPY=$(ws_copy_of vm "$g"); [ -n "$COPY" ]; }
wait_for 20 _has_copy || verdict YES "the friend never got a copy of $g"
dc host "console $g.additem $ITEM 1" >/dev/null; sleep 1; dc host "console $g.equipitem $ITEM" >/dev/null
_worn() { dc vm "contents $COPY" | grep -q "$ITEM"x1; }
if wait_for 20 _worn; then say "$(dc host "wsracks $g")"; verdict NO "the friend's copy $COPY wears what the host's rack $g does"; fi
verdict YES "the friend's copy $COPY stayed bare; the host's: $(dc host "wsracks $g"); $(dc host net status | grep -oE 'armorRacks\([^)]*\)')"
