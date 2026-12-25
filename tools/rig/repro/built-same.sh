#!/bin/bash
# built-same.sh <workbench> <radius> [min] [bases left out, as a|b]: the pieces linked to a workbench in the host's game, against the friend's copies, both ways.
# Around the host's player, for the form types a settlement's pieces have (refs shows 40 of a type at most; said when it was full):
# - every run-time piece of the host's that is linked to the workbench has one copy in the friend's game (wsuse copy)
# - every copy in the friend's game stands for a piece the host's game still has, linked and neither off nor deleted
# A person has no copy here (Spawns shares them): said, not judged. At least [min] pieces (default 1) must be there, or nothing was compared. Exit 0 the same, 1 not, 3 nothing to compare.
cd "$(dirname "$0")/../../.." || exit 3
. tools/rig/env.sh; set +eu
bench=${1:?workbench}; radius=${2:-2000}; min=${3:-1}; skip=${4:-none}; n=0; missing=""; stale=""; full=""; back=0; bases=""
for t in 27 31 32 34 36 37 38 41 42 45; do
	h=$(dc host "refs $t $radius"); v=$(dc vm "refs $t $radius")
	[ "$(grep -o 'base=' <<<"$h" | wc -l)" -ge 40 ] && full="$full host:$t"; [ "$(grep -o 'base=' <<<"$v" | wc -l)" -ge 40 ] && full="$full vm:$t"
	for r in $(grep -oE 'FF[0-9A-F]{6} base' <<<"$h" | cut -c1-8); do
		i=$(dc host "wsinfo $r"); [[ $i == *"00054BA6=$bench"* ]] || continue
		b=$(grep -oE 'base=[0-9A-F]{8}' <<<"$i" | head -1); [[ ${b#base=} =~ ^($skip)$ ]] && { echo "left out: $r $b"; continue; }
		n=$((n + 1)); [[ $b == base=FF* ]] || bases="$bases ${b#base=}"; c=$(dc vm "wsuse copy $r")
		[[ $c == copy=* ]] && echo "piece $r $b $c" || { [ $t = 45 ] && [[ $b == base=FF* ]] && echo "a person or turret with no piece copy: $r $b"; } || { missing="$missing $r"; echo "NO COPY: $r $b"; }
	done
	for r in $(grep -oE 'FF[0-9A-F]{6} base' <<<"$v" | cut -c1-8); do
		i=$(dc vm "wsinfo $r"); th=$(grep -oE 'theirRef=[0-9A-F]{8}' <<<"$i" | cut -c10-); [ -n "$th" ] || continue
		back=$((back + 1)); o=$(dc host "wsinfo $th"); [[ $o == *" deleted=false"* && $o == *" disabled=false"* ]] || { stale="$stale $r"; echo "STALE COPY: $r of $th: ${o:0:120}"; }
	done
done
echo "built-same: pieces=$n copies=$back missing=$(wc -w <<<"$missing") stale=$(wc -w <<<"$stale") listsFull=[${full# }]"
printf "%s\n" $bases | sort -u > "${TMPDIR:-/tmp}/built-same-$bench.bases"  # for built-left.sh
[ "$n" -ge "$min" ] || exit 3
[ -z "$missing$stale" ]
