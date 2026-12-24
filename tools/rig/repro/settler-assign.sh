#!/bin/bash
# settler-assign.sh <applied|refused>: smoke.sh's sharedws-assign step (steps.sh: a friend gives the host's settler Codsworth a
# piece with the real Command and Assign keys in workshop mode), for a rig plan (tools/rig/plans/988.plan).
#   applied  the workshop's sleeping bag (the step as smoke.sh runs it): the host's game assigns, answered applied.
#   refused  a store's NoEdit counter (00020D61), whose WorkshopObjectScript has bAllowPlayerAssignment off, as the game's own
#            command reads it: the host's game answers "the piece takes no settler" and assigns nothing.
# Either clears the host's engine trace right before the Assign key, so a plan's trace counts the request and what follows, not
# the set-up's own assignments. Console set-up and a throwaway save on the VM, as the step says. The exit code is smoke.sh's: the
# number of failed checks (0: every check passed).
cd "$(dirname "$0")/.." || exit 2
case "$1" in
applied) export SWS_ASSIGN_WANT=applied ;;
refused) export SWS_ASSIGN_WANT=refused SWS_BED=${SWS_REFUSED_PIECE:-00020D61} ;;
*) echo "usage: settler-assign.sh applied|refused"; exit 2 ;;
esac
export SWS_ASSIGN_TRACE_CLEAR=1
exec bash ./smoke.sh --only sharedws-assign
