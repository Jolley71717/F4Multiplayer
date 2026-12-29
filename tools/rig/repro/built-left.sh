#!/bin/bash
# built-left.sh <workbench> <radius>: whether run-time things of the kinds built-same.sh last found linked to this workbench stand around
# the friend. By their base form and not by name: a mod's pieces have none. Exit 1 some stand, 0 none, 3 no list or no answer.
cd "$(dirname "$0")/../../.." || exit 3
. tools/rig/env.sh; set +eu
f="${TMPDIR:-/tmp}/built-same-${1:?workbench}.bases"; [ -s "$f" ] || { echo "no list: run built-same.sh $1 first"; exit 3; }
n=0; full=""
for t in 27 31 32 34 36 37 38 41 42 45; do
	v=$(dc vm "refs $t ${2:-4000}"); [ -n "$v" ] && [[ $v != error* ]] || { echo "no answer for type $t: $v"; exit 3; }
	[ "$(grep -o 'base=' <<<"$v" | wc -l)" -ge 40 ] && full="$full $t"
	for x in $(grep -oE 'FF[0-9A-F]{6} base=[0-9A-F]{8}' <<<"$v" | sed 's/ base=/:/'); do
		grep -qx "${x#*:}" "$f" && { n=$((n + 1)); echo "stands: ${x%:*} base=${x#*:}"; }
	done
done
echo "built-left: $n of $(wc -l < "$f") kinds' things; listsFull=[${full# }]"
[ "$n" = 0 ]
