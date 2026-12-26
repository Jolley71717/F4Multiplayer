#!/bin/bash
# suit-loan.sh: the friend uses the host's suit of power armor by a real walk and a real E, and gives it back by climbing out.
#
# CLAIM    The suit is lent, not copied: while the friend is out of it again there is one suit in each game, the host's own, with every
#          piece and the core it had.
# SCENE    The host's suit made beside them (placeatme, moveto). The friend WALKS to it. Never put a player at a frame with the console's
#          moveto to the frame itself: that alone seated the friend in it on 2026-12-24, past the loan, and left two suits.
# HAPPENED Both logs say the loan: asked, lent, given back. The friend wasn't in armor before the E.
# REPRO: NO as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
RUNPLAN_LIB=1; . "$RIG/assert.sh" >/dev/null 2>&1; . "$RIG/state.sh"; . "$RIG/steps.sh"; . "$RIG/rigops.sh"
REPRO_YES_EXIT=1; run_cap 300
BASE=0004A9C1; BAD=""; P=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
ops_say() { say "$*"; }
list() { dc "$1" "refs 42 $2" | tr ';' '\n' | grep "base=$BASE" | grep -oE 'FF[0-9A-F]{6}' | sort -u; }
pieces() { local r; r=$(dc "$1" "contents $2"); grep -qi 'no inventory' <<<"$r" && return; grep -oE '[0-9A-F]{8}x[0-9]+' <<<"$r" | sort | tr '\n' ' '; }
lines() { local g; for g in vm host; do rsince $g loan | grep 'FrameLoans: ' | grep -v ' core ' | cut -c1-240 | while read -r l; do say "$g: $l"; done; done; }
clean() { [ -n "$P" ] && dc host "remove $P" >/dev/null; dc vm 'pad unplug' >/dev/null; }
need_session; on_end clean
pa_in vm && verdict VOID "the friend is in power armor already"
rmark host loan; rmark vm loan; h=$(list host 3000); v=$(list vm 3000)
dc host "console player.placeatme $BASE 1" >/dev/null; sleep 3
P=$(comm -13 <(tr ' ' '\n' <<<"$h" | sort -u) <(list host 600) | head -1); [ -n "$P" ] || verdict VOID "no suit was made"
dc host "console $P.moveto player 0 260 5" >/dev/null
copied() { C=$(comm -13 <(tr ' ' '\n' <<<"$v" | sort -u) <(list vm 3000) | head -1); [ -n "$C" ]; }
wait_for 30 copied || verdict VOID "the friend's game has no copy of $P"; sleep 5
h0=$(pieces host "$P"); say "the host's suit $P holds '$h0', the friend's copy $C '$(pieces vm "$C")'"; [ -n "$h0" ] || verdict VOID "the host's suit is empty"
f=$(dc vm "refinfo $C"); rwalk vm "$(field "$f" x | cut -d. -f1)" "$(field "$f" y | cut -d. -f1)" 110; say "walked: $WALKED"
pa_in vm && verdict YES "the friend is in the suit with no E pressed"
for t in 1 2 3 4; do rpress_e vm "$C"; say "E $t: crosshair '$ROLLOVER', $PRESS_DIST units; HUD: $(rhud vm | tr '\n' ' ' | cut -c1-120)"; wait_for 9 pa_in vm && break
	[ $t = 2 ] && { dc vm 'pad stick l 1 0 500' >/dev/null; sleep 1; dc vm 'pad unplug' >/dev/null; }; done
pa_in vm || { lines; verdict VOID "the friend did not get in after 4 presses"; }
rsince vm loan | grep -q 'FrameLoans: player [0-9]* lent us frame' || bad "the friend is in it and no loan took place"
sleep 6; a=$(pos_of vm); dc vm 'pad stick l 0 1 2500' >/dev/null; sleep 3.5; dc vm 'pad unplug' >/dev/null; m=$(dist_xy "$a" "$(pos_of vm)"); say "walked $m units in it"; is_int "$m" && [ "$m" -ge 40 ] || bad "no walking in the suit ($m units)"
pa_climb_out vm 3 || { lines; verdict YES "the friend doesn't get out: $PA_DIAG;$BAD"; }
back() { rsince host loan | grep -qE "FrameLoans: player [0-9]+ gave our frame $P back"; }
wait_for 20 back || bad "the host's log doesn't say the suit came back"; sleep 5
hl=$(comm -13 <(tr ' ' '\n' <<<"$h" | sort -u) <(list host 3000) | tr '\n' ' '); vl=$(comm -13 <(tr ' ' '\n' <<<"$v" | sort -u) <(list vm 3000) | tr '\n' ' '); h1=$(pieces host "$P")
lines; say "afterwards: the host has the suits $hl, the friend $vl; $P holds '$h1'"
[ "$h1" = "$h0" ] || bad "the host's suit held '$h0' and holds '$h1'"
[ "$(wc -w <<<"$hl")" = 1 ] || bad "$(wc -w <<<"$hl") suits in the host's game, not 1"
[ "$(wc -w <<<"$vl")" = 1 ] || bad "$(wc -w <<<"$vl") suits in the friend's game, not 1"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "lent by a real E, walked in, given back: one suit in each game, whole, with its core"
