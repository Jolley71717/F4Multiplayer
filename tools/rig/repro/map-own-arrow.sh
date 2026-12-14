#!/bin/bash
# map-own-arrow.sh: on the Pip-Boy's map a friend's mark and name covered our own arrow, so with a friend beside us we could not
# tell which way we faced (a player's report on 0.24.0). Since 0.25.0 friends' marks are the map's own markers' size times
# fFriendsOnMapScale (1; 1.6 before) and our own arrow is put back over them (FriendMap, FriendMapPlace::OwnArrow).
# For each way (the VM's player looking, then the host's): the friend walks (real walk, the pad) to stand beside the viewer, so
# their mark is drawn on our arrow; the viewer opens the Pip-Boy on its map (the game's map key, MAPKEY, a real key) and `friendmap`
# (dev) must say, for the world map and then the local map (LOCALKEY, a real key): the friend drawn (shown=1) within a few pixels
# of our spot (ownNearest), our arrow found among the page's markers at our spot (own=true), on top after the update (ownTop=true),
# and the friend's mark at the page's markers' size (markScale no more than markerScale times fFriendsOnMapScale). Read again
# after a few seconds: still on top. A screenshot of each open map is kept for a person to look at (nothing is steered by it).
# When the arrow is not found the map page's holder is dumped to the plugin log (dev `gfx`) and kept: where the page draws it.
# REPRO: YES when a map with the friend over our spot left our arrow under them or found none; NO when every map had it on top;
# VOID when no map came up or the friend was never drawn near us. Run from tools/rig/repro with both games joined (rig.sh join).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
MAPKEY=${MAPKEY:-0x4D}; LOCALKEY=${LOCALKEY:-0x52}; NEAR_PX=${NEAR_PX:-12}; SCALE=${SCALE:-1.0}   # SCALE: the viewer's fFriendsOnMapScale
YES=0; CHECKED=0; NOTES=""
bad() { YES=$((YES + 1)); NOTES="$NOTES; $*"; say "BAD: $*"; }
fm() { dc "$1" friendmap; }
pip_open() { menu_open "$1" PipboyMenu; }
pip_shut() { ! menu_open "$1" PipboyMenu; }
_on_map() { case "$(field "$(fm "$1")" map)" in world|local) pip_open "$1";; *) return 1;; esac; }
# open_map <who>: the Pip-Boy opened on its map by the game's own map key (QuickMap, M); a Pip-Boy on another page shut first (Tab)
open_map() {
	local who=$1 i
	for i in 1 2 3; do
		pip_open "$who" && _on_map "$who" && return 0
		pip_open "$who" && { rkey "$who" "$VK_TAB" 80; wait_for 8 pip_shut "$who"; sleep 1; }
		rkey "$who" "$MAPKEY" 80; wait_for 8 pip_open "$who" && wait_for 6 _on_map "$who" && { sleep 1; return 0; }
	done
	return 1
}
want_map() {
	local i
	for i in 1 2 3; do [ "$(field "$(fm "$1")" map)" = "$2" ] && return 0; rkey "$1" "$LOCALKEY" 80; sleep 2; done
	[ "$(field "$(fm "$1")" map)" = "$2" ]
}
close_map() { pip_open "$1" && { rkey "$1" "$VK_TAB" 80; wait_for 8 pip_shut "$1"; sleep 1; }; return 0; }
shot() {
	if [ "$1" = host ]; then powershell -NoProfile -File "$REPO/tools/screenshot.ps1" -OutFile "$(cygpath -w "$REPRO_OUT/$2.png")" -Width 1600 >/dev/null 2>&1; fi
	[ -f "$REPRO_OUT/$2.png" ] && say "screenshot: $REPRO_OUT/$2.png"
}
le() { awk -v a="$1" -v b="$2" 'BEGIN { exit !(a != "" && b != "" && a + 0 <= b + 0) }'; }
# check_map <viewer> <w|l> <label>: the arrow checks on the map that is up
check_map() {
	local v=$1 p=$2 label=$3 probe near setting
	probe=$(fm "$v"); say "$v $label: $probe"
	if [ "$(field "$probe" "${p}shown")" != 1 ]; then say "$v $label: the friend is not drawn (${p}shown=$(field "$probe" "${p}shown")): not checked"; return; fi
	near=$(field "$probe" "${p}ownNearest")
	if ! le "$near" "$NEAR_PX" || [ "$near" = "-1.0" ]; then say "$v $label: the friend's mark is ${near:-?} px from our spot, not over it: not checked"; return; fi
	CHECKED=$((CHECKED + 1))
	[ "$(field "$probe" "${p}ownLooked")" = true ] || { bad "$v $label: our arrow was not looked for (${p}ownLooked=$(field "$probe" "${p}ownLooked"))"; return; }
	if [ "$(field "$probe" "${p}own")" != true ]; then
		bad "$v $label: no marker of the page's at our spot ${p}ownAt=$(field "$probe" "${p}ownAt") (children $(field "$probe" "${p}ownIndex"))"
		dc "$v" "gfx PipboyMenu root.Menu_mc.CurrentPage 3" >/dev/null; rlog "$v" 600 | grep 'gfx: ' > "$REPRO_OUT/gfx-$v-$p.log"
		say "$v $label: the map page's display objects kept: $REPRO_OUT/gfx-$v-$p.log"
		return
	fi
	[ "$(field "$probe" "${p}ownTop")" = true ] || bad "$v $label: our arrow is under friends' marks (${p}ownIndex=$(field "$probe" "${p}ownIndex"))"
	setting=$SCALE
	awk -v m="$(field "$probe" "${p}markScale")" -v s="$(field "$probe" "${p}markerScale")" -v k="${setting:-1.0}" 'BEGIN { exit !(m != "" && s != "" && m + 0 <= (s > 0 ? s : 1) * k * 1.01) }' ||
		bad "$v $label: the friend's mark is drawn at ${p}markScale=$(field "$probe" "${p}markScale"), over the page's ${p}markerScale=$(field "$probe" "${p}markerScale") times ${setting:-1.0}"
	sleep 3; probe=$(fm "$v")
	[ "$(field "$probe" "${p}ownTop")" = true ] || bad "$v $label: 3 s on our arrow is no longer on top (${p}ownIndex=$(field "$probe" "${p}ownIndex"))"
	say "$v $label: arrow found, on top (${p}ownIndex=$(field "$probe" "${p}ownIndex")), friend ${near} px from it, mark scale $(field "$probe" "${p}markScale")"
}

need_session
on_end close_map host; on_end close_map vm
for viewer in vm host; do
	friend=$(other_game $viewer)
	close_map $viewer; close_map $friend
	read -r vx vy <<<"$(pos_of $viewer)"
	say "[$viewer looks] the $friend's player walks (the pad) to beside the $viewer's at $vx,$vy"
	rwalk "$friend" "$vx" "$vy" 60 || say "the walk ended short ($WALKED)"
	say "they are $(dist_xy "$(pos_of $viewer)" "$(pos_of $friend)") u apart"
	if ! open_map $viewer; then say "$viewer: no map page after the map key $MAPKEY ($(fm $viewer | cut -c1-120))"; close_map $viewer; continue; fi
	if want_map $viewer world; then sleep 1.5; check_map $viewer w "world map"; shot $viewer "$viewer-world"; fi
	if want_map $viewer local; then sleep 1.5; check_map $viewer l "local map"; shot $viewer "$viewer-local"; fi
	close_map $viewer
done
rkeep host map-own-arrow; rkeep vm map-own-arrow
say "maps checked with a friend over our spot: $CHECKED"
[ "$YES" -gt 0 ] && verdict YES "$YES of the checks failed${NOTES}"
[ "$CHECKED" -gt 0 ] || verdict VOID "no map came up with the friend drawn over our spot"
verdict NO "our own arrow was found and on top of the friend's mark on all $CHECKED maps, the mark at the page's markers' size"
