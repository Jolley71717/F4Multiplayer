#!/bin/bash
# guard.sh: refuse to drive the games unless the caller holds the rig (AGENTS.md: one user at a time, rig.lock).
#   rig_guard   returns 0 when $STAGE/rig.lock exists and its owner is $F4MP_RIG_OWNER; otherwise says why and returns 1.
#               F4MP_SKIP_LOCK_CHECK=1 skips it (for a person at the keyboard who knows).
#   rig_start   rig_guard, then the VM's tunnel and the game's own autosaves off in both games (below): how a run starts.
# The owner is never read from the lock itself: anyone could read it, so it would let a caller that never took the rig drive
# the games. A caller that forgot to export it is told who holds the rig, never a ready-made line with that name in it (an
# agent that never took the rig would run the line it was given).
rig_guard() {
	[ "$F4MP_SKIP_LOCK_CHECK" = 1 ] && return 0
	local owner; owner=$(head -1 "$STAGE/rig.lock/owner" 2>/dev/null | cut -d' ' -f1)
	if [ -z "$owner" ]; then echo "refusing to run: nobody holds the rig. Take it: bash $STAGE/rigq.sh take <name>; then run with F4MP_RIG_OWNER=<name> (exported, or on the same line)"; return 1; fi
	if [ -z "$F4MP_RIG_OWNER" ]; then echo "refusing to run: F4MP_RIG_OWNER is not set, and the rig is held by '$owner'. If you took it, set F4MP_RIG_OWNER to the name you took it with and run again; if you did not, wait for it: bash $STAGE/rigq.sh take <name>"; return 1; fi
	if [ "$owner" != "$F4MP_RIG_OWNER" ]; then echo "refusing to run: the rig is held by '$owner', not by F4MP_RIG_OWNER='$F4MP_RIG_OWNER'"; return 1; fi
	return 0
}
# rig_start: what every run that drives the games does first (smoke.sh, hits.sh, trace.sh run, cleanup.sh run): rig_guard, the
# VM's tunnel, and the game's own autosaves off in both games (env.sh rig_autosave_off), before the run opens any menu. 1 (said)
# when the rig is not the caller's or a game's dev channel refused a setting: a run with the autosaves on can write over a save.
rig_start() {
	rig_guard || return 1
	tunnel || echo "the VM's tunnel on 7792 could not be made (each VM call tries to make it again)"
	rig_autosave_off both || { echo "refusing to run: the game's own autosaves could not be turned off in both games (above); a run with them on can write over a save"; return 1; }
}
