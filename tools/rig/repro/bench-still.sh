#!/bin/bash
# bench-still.sh <workbench> <more than> <still s> <timeout s>: waits until the host's workbench has more linked pieces than that and
# their number has stood still for so long, as a mod's scripts build a settlement. The count, the worst frame and the report queue go
# to the run folder every 5 s. A message box of the mod's holds the game: its first button is pressed. Exit 0 still, 1 it never came to rest or never passed the number.
cd "$(dirname "$0")/../../.." || exit 3
. tools/rig/env.sh; set +eu
bench=${1:?workbench}; over=${2:?number}; still=${3:-30}; t0=$SECONDS; end=$((SECONDS + ${4:-600})); last=-1; since=$SECONDS
while [ $SECONDS -lt $end ]; do
	n=$(dc host "wsinfo $bench" | grep -oE 'children=[0-9]+' | cut -d= -f2); s=$(dc host net status)
	echo "$(date +%T) +$((SECONDS - t0))s pieces=${n:-?} $(grep -oE 'scriptBuilt\([^)]*\)' <<<"$s") $(grep -oE 'unsent=[0-9]+' <<<"$s" | head -1) host[$(dc host perf | head -c 160)] vm[$(dc vm perf | head -c 160)]"
	[[ $(dc host menus | sed "s/longest.*//") == *MessageBoxMenu:* ]] && { echo "a box of the mod's is answered (pad A)"; dc host "pad button a 100" >/dev/null; }
	[ -n "$n" ] && [ "$n" != "$last" ] && { last=$n; since=$SECONDS; }
	[ "$last" -gt "$over" ] && [ $((SECONDS - since)) -ge "$still" ] && { echo "bench-still: $last pieces, still for ${still}s"; exit 0; }
	sleep 5
done
echo "bench-still: $last pieces at the end, wanted more than $over and ${still}s of rest"; exit 1
