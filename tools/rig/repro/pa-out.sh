#!/bin/bash
# pa-out.sh <host|vm>: that player out of power armor, for a rig plan whose next steps aren't about the armor (set-up, no verdict
# on the mod). As a player leaves it, by state.sh's pa_climb_out: a real hold of E, the pad's A when no E reached the window. The
# console's way out is asked only after those, and said. The game lets nobody out where the frame has no room (+989690, ID
# 2219439, asked by both ways), and SwitchToPowerArmor doesn't say so: a player who has just been moved beside another one can
# stay in. So stand them in the open first (`coc`). The frame left behind is taken away.
# Exit code: 0 out, 1 still in, 2 VOID.
cd "$(dirname "$0")" || exit 2
W=${1:-}; [ "$W" = host ] || [ "$W" = vm ] || { echo "usage: pa-out.sh <host|vm>"; exit 2; }
. ./lib.sh
run_cap 180
need_session
. "$RIG/assert.sh" >/dev/null 2>&1
. "$RIG/state.sh"
. "$RIG/steps.sh"
if pa_climb_out "$W" 3; then say "$W is out of the armor: $PA_HOW"
elif pa_force_out "$W"; then say "$W is out of the armor by the console, no press did it:$PA_DIAG"
else say "$W is still in the armor:$PA_DIAG"; _repro_finish; exit 1
fi
_pa_frames_off "$W"
_repro_finish
exit 0
