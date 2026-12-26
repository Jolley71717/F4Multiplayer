#!/bin/bash
# robot-greeting.sh: a robot the host just made and recruited doesn't hold the friend in its greeting (PR #1262).
# CLAIM    When the friend's copy of a new robot of the host's greets the friend, the scene is stopped within 3 s and the friend can walk.
# SCENE    Both in SanctuaryExt, side by side. The host's robots are placed and recruited by console (set-up), at most 6, one after another.
# HAPPENED The friend's log says "stopping scene 010014F0" at least once: the greeting came to the friend (it did in one run of two).
# CHECK    No "ended a conversation that held our player" in the friend's log, and the friend walks after each robot.
# BACK     The robots are dismissed from the world (disable, markfordelete).
# REPRO: NO as said (exit 0). YES the friend was held (exit 1). VOID the greeting never came to the friend (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 400; need_session; BOTS=""; BAD=""; SEEN=0
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
back() { dc vm "pad unplug" >/dev/null; for r in $BOTS; do dc host "console $r.disable" >/dev/null; dc host "console $r.markfordelete" >/dev/null; done; }; on_end back
for i in 1 2 3 4 5 6; do
	rmark host g$i; rmark vm g$i
	dc host "console player.placeatme 01001EED 1" >/dev/null; r=""; for k in $(seq 1 30); do r=$(rsince host g$i | grep -oE 'Spawns: sharing FF[0-9A-F]{6}' | tail -1 | grep -oE 'FF[0-9A-F]{6}'); [ -n "$r" ] && break; sleep 0.5; done
	[ -n "$r" ] || { say "robot $i was not shared"; continue; }
	BOTS="$BOTS $r"; dc host "console cqf Followers \"FollowersScript.SetCompanion\" $r 1 1 1" >/dev/null; sleep 6
	p=$(pos_of vm); dc vm "pad stick l 0 1 900" >/dev/null; sleep 1.4; d=$(dist_xy "$p" "$(pos_of vm)"); dc vm "pad stick l 0 -1 900" >/dev/null; sleep 1.4; dc vm "pad unplug" >/dev/null
	s=$(rsince vm g$i | grep -E 'stopping scene 010014F0|talking to|held our player' | sed -E 's/^(.{14}).*(stopping scene 010014F0|talking to FF[0-9A-F]+|held our player).*/\1 \2/' | tr '\n' ';')
	say "robot $i ($r): the friend walked ${d:-?} units 6 s on; its log: ${s:-nothing}"
	grep -q 'stopping scene 010014F0' <<<"$s" && SEEN=$((SEEN + 1)); grep -q 'held our player' <<<"$s" && bad "robot $i held the friend until the stall guard"
	is_int "$d" && [ "$d" -ge 60 ] || bad "the friend could not walk after robot $i (${d:-?} units)"
	[ $SEEN -ge 2 ] && break
	dc host "console cqf Followers \"FollowersScript.DismissCompanion\" $r" >/dev/null; sleep 2
done
[ -z "$BAD" ] || verdict YES "$BAD"
[ $SEEN -ge 1 ] || verdict VOID "the greeting never came to the friend in 6 robots, so nothing was stopped"
verdict NO "the greeting came $SEEN time(s), was stopped, and the friend walked each time"
