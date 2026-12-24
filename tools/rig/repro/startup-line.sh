#!/bin/bash
# startup-line.sh <regex it must have> <regex of a warning it must not have>: both games' whole plugin logs since their start, so a
# hook put in at plugin load (before any plan step's log window) can be checked; and each game shows the other player's stand-in
# with its 3D and an NPC of the place (Haylen unless a third argument names one).
# REPRO: NO   the line in both logs, no such warning, both stand-ins shown (exit 0).   YES  one of them not so (exit 1).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
WANT=$1; BAD=$2; NPC=${3:-0005DE4B};   # Scribe Haylen, at the Cambridge police station
REPRO_YES_EXIT=1
[ -n "$WANT" ] && [ -n "$BAD" ] || verdict VOID "usage: startup-line.sh <regex> <regex of a warning>"
run_cap 120
need_session
no=""
for g in host vm; do
	rlog "$g" > "$REPRO_OUT/$g.log"
	[ -s "$REPRO_OUT/$g.log" ] || verdict VOID "$g's log could not be read"
	l=$(grep -E "$WANT" "$REPRO_OUT/$g.log" | head -1); b=$(grep -E '\[[WE]\]' "$REPRO_OUT/$g.log" | grep -E "$BAD" | head -1)
	say "$g: ${l:-(no line)}"; [ -n "$l" ] || no="$no; $g has no such line"
	[ -z "$b" ] || { say "$g warned: ${b:0:300}"; no="$no; $g warned"; }
	p=$(dc "$g" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2)
	i=$([ -n "$p" ] && dc "$g" "refinfo $p"); say "$g sees the other player's stand-in ${p:-none}: $(grep -oE '3d=[a-z]+|disabled=[a-z]+|cell=[0-9A-F]+' <<<"$i" | paste -sd' ' -)"
	grep -q '3d=true' <<<"$i" || no="$no; $g does not show the other player"
	n=$(dc "$g" "refinfo $NPC"); say "$g: the NPC $NPC: $(grep -oE '3d=[a-z]+|hp=[0-9]+' <<<"$n" | paste -sd' ' -)"; grep -q '3d=true' <<<"$n" || no="$no; $g does not show the NPC $NPC"
done
[ -z "$no" ] || verdict YES "${no#; }"
verdict NO "the line is in both logs with no warning, and both players see each other"
