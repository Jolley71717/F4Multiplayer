#!/bin/bash
# greet.sh <host|vm> <refHex of a person> [seconds]
#
# Starts the talk with a person who should speak first. That game's player goes up to them and waits that long (40 s) for them to
# speak. Some never do: they sit, or don't notice who stands there. Then the player does what a person would, and walks right up
# and presses the pad's A. Exit 0 when their talk is open; the last line says who spoke first.
. "$(dirname "${BASH_SOURCE[0]}")/env.sh"
set +eu
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
who=$1; ref=$2; s=${3:-40}
[[ $who =~ ^(host|vm)$ && $ref =~ ^[0-9A-Fa-f]{8}$ && $s =~ ^[0-9]+$ ]] || { sed -n '2,6p' "$0"; exit 2; }
ref=${ref^^}
# open: a talk with them is up. Somebody else's talk is named and is not theirs.
open() {
	local got sp; got=$(dc "$who" dialogue); [[ $got == *dialogueMenu=true* ]] || return 1
	sp=$(sed -nE 's/.* speaker=([0-9A-Fa-f]{8}).*/\1/p' <<<"$got"); [ "${sp^^}" = "$ref" ] && return 0
	echo "$who: $sp talks to the player, not $ref"; exit 1
}
open || bash "$here/travelto.sh" "$who" "$ref" 200 60 | tail -1
t=$((SECONDS + s))
while [ $SECONDS -lt $t ]; do open && { echo "$who: $ref spoke first"; exit 0; }; sleep 1; done
echo "$who: $ref said nothing for $s s: $(dc "$who" "mirror $ref" | grep -oE 'ai: level=[^ ]+ package=[^ ]+|sitState=[^ ]+' | paste -sd' '), $(dc "$who" "combat $ref 00000014" | grep -oE 'detects=[-0-9]+' | head -1)"
for try in 1 2 3; do
	open && { echo "$who: $ref spoke first after all"; exit 0; }
	bash "$here/travelto.sh" "$who" "$ref" 90 30 | tail -1
	bash "$here/walkto.sh" "$who" "$ref" 0.8 100 8 | tail -1
	open && { echo "$who: $ref spoke first after all"; exit 0; }
	dc "$who" "pad stick l 0 0 300" >/dev/null; sleep 1.5   # the press a pad starts with is lost
	dc "$who" "turnto $ref 300 aim" >/dev/null; sleep 1
	look=$(dc "$who" crosshair); [[ ${look^^} == CROSSHAIR=$ref* ]] || { echo "$who: try $try: looks at ${look:0:80}"; continue; }
	open && { echo "$who: $ref spoke first after all"; exit 0; }
	dc "$who" "pad button a 250" >/dev/null
	for i in 1 2 3 4 5 6; do sleep 1; open && { echo "$who: the player spoke first, with a press"; exit 0; }; done
done
echo "$who: no talk with $ref"; exit 1
