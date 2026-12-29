#!/bin/bash
# real-hits.sh [victim]: an enemy the friend's game runs hits the victim (host, the default, or vm). npc-hit-on-player.sh makes the
# scene and says whether the victim's armor and limbs count; this reads, after it, what the mod says of each hit:
#   - hits were made real in the victim's game (realHits=), and none failed (realHitsFailed=0);
#   - none took more than its bound: ten times what the friend's game said its stand-in took, at least 20, and 1000 at most
#     (src/net/PlayerHitRules.h, RealHitBound). Read from each hit the log names ("health <n> (stand-in took <n>)").
# REPRO: YES when a check fails, NO when all held, VOID when the scene was not the one meant.
cd "$(dirname "$0")" || exit 2
WHO=${1:-host}
REPRO_YES_EXIT=1 bash ./npc-hit-on-player.sh "$WHO"; rc=$?
. ./lib.sh
REPRO_YES_EXIT=1
run_cap 120
[ $rc = 2 ] && verdict VOID "the scene could not be made (npc-hit-on-player.sh, above)"
BAD=""; bad() { say "FAIL $*"; BAD="$BAD $1;"; }
[ $rc = 0 ] || bad "scene: $WHO's armor or limbs did not count (npc-hit-on-player.sh, above)"
s=$(dc "$WHO" 'net status'); made=$(field "$s" realHits); failed=$(field "$s" realHitsFailed)
say "$WHO: realHits=$made realHitsFailed=$failed realHitsBounded=$(field "$s" realHitsBounded)"
is_int "$made" && [ "$made" -gt 0 ] || bad "made: no hit was made real"
[ "$failed" = 0 ] || bad "failed: ${failed:-?} hits could not be made real"
# over <log lines>: how many hits were named, how many went over their bound, and the hardest one
over() {
	sed -nE 's/.*RealHits: a hit on our stand-in made real.* health ([0-9.]+) \(stand-in took ([0-9.]+)\).*/\1 \2/p' <<<"$1" |
		awk '{ b = $2 * 10; if (b < 20) b = 20; if (b > 1000) b = 1000; n++; if ($1 > b + 0.6) o++; if ($1 > m) m = $1 } END { print n + 0, o + 0, m + 0 }'   # 0.6: both numbers are rounded to a tenth
}
read -r n o m <<<"$(over "$(rlog "$WHO")")"
say "hits the log names: $n, over their bound: $o, the hardest took $m health"
[ "$n" -gt 0 ] || bad "bound: the log names no hit"
[ "$o" = 0 ] || bad "bound: $o hits took more than their bound"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "$made hits by an enemy the friend's game runs were made real, armor counts, none over its bound"
