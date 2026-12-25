#!/bin/bash
# npc-shots.sh <ref> [seconds]: where an NPC's shots go in the game that has only a copy of it (PR #1267). A reading, no judgement: the launches of the
# copy (launchlog) with the players' places and the aim in the game that runs it, into launches.log and places.tsv.
# REPRO: NO its shots were launched there and written down (exit 0). VOID it never shot (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 240; need_session; B=$1; N=${2:-60}
id_of() { dc $1 'net status' | grep -oE ' id=[0-9]+' | head -1 | cut -d= -f2; }
O=$(field "$(dc host "refinfo $B")" owner); [ "$O" = "$(id_of host)" ] && { R=host; C=vm; } || { R=vm; C=host; }; say "run by the $R's game; read in the $C's"
count() { dc $C "net status" | grep -oE " (replayed|unseen|sounded)=[0-9/]+" | paste -sd" " -; }
at() { dc $1 "refinfo $2" | grep -oE ' (x|y|z)=[-0-9.]+' | head -3 | cut -d= -f2 | paste -sd' ' -; }
rmark $C shots; say "$(dc $C "launchlog 200") | $(count)"; end=$((SECONDS + N)); say "$(dc $C "refinfo 00000014" | cut -c1-20)"
while [ $SECONDS -lt $end ]; do printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$(date +%T)" "$(at $C $B)" "$(at $C 00000014)" "$(at $R 00000014)" "$(dc $R "combat $B" | grep -oE 'target=[0-9A-F]+')" "$(dc $R "aim $B" | grep -oE '(aimHeading|angleZ)=[-0-9.]+' | paste -sd' ' -) $(dc $C "aim $B" | grep -oE 'ownerTurn=[-0-9.]+')" >> "$REPRO_OUT/places.tsv"; done
say "$(dc $C "launchlog 0") | $(count)"; rsince $C shots | grep -aE 'launchlog|InertShots|shot replayed' > "$REPRO_OUT/launches.log"; n=$(grep -cE 'launchlog #[0-9]+: origin' "$REPRO_OUT/launches.log"); say "$n launches written down, $(grep -c "$B" "$REPRO_OUT/launches.log") lines name it"
[ "$(grep -c "$B" "$REPRO_OUT/launches.log")" -gt 0 ] && verdict NO "its shots are in launches.log"; verdict VOID "it never shot there"
