#!/bin/bash
# water-job-save.sh: the save the friend made in the middle of the water job (water-job.sh) held the friend's own percent. Run after that
# save is loaded: ownPercent is what the loaded game's global held before the session's percent was put on it.
# REPRO: NO it is the one from before the save (exit 0). YES it is another (exit 1). VOID exit 2.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 180
WANT=$(cat "$CHECKS/own-percent.txt" 2>/dev/null); [ -n "$WANT" ] || verdict VOID "water-job.sh noted no percent"
g=""; _goal() { g=$(dc vm goals | tr ';' '\n' | grep -E '^ ?00161D1D ' | head -2 | tr '\n' '|'); [ -n "$g" ]; }
wait_for 60 _goal || verdict VOID "the loaded game has no water job: $(dc vm goals | cut -c1-200)"
say "after the load:$g"
own=$(field "$g" ownPercent)
[ "$own" = "$WANT" ] && verdict NO "the save held the friend's own $own%"
verdict YES "the save held $own%, the friend's own was $WANT%"
