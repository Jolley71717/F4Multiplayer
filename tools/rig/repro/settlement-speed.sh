#!/bin/bash
# settlement-speed.sh: what our settlement code costs, in both games, with powered and wired pieces standing at a shared settlement.
# A measurement, no fault: play it on two builds and lay the "look:" lines side by side.
#
# SCENE    Both at Sanctuary, the host's (console SetOwnedByPlayer). The host builds PAIRS generators, each wired to a light (the dev
#          channel's own build and wire), and the friend's game shows a copy of every one of them as powered.
# LOOKS    Three times a minute, standing still: the frames and our own work in them (dev frames, dev perf), and the longest single rounds of
#          the power and the placing (wspower, workshop).
# REPRO: NO the scene stood and was measured (exit 0). VOID it was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 900
B=000250FE; GEN=00030386; LIGHT=000560DF; PAIRS=${PAIRS:-12}; FRAMES=${FRAMES:-60}
owned() { [ "$(field "$(dc host "scriptvars $B WorkshopScript OwnedByPlayer")" OwnedByPlayer)" = true ]; }
finished() { dc host "wsfinish $1 $B" | grep -q '^finished'; }
powered() { [ "$(field "$(dc host "wsuse $1")" powered)" = true ]; }
copies() { dc vm 'wspower copies' | grep -oE '=1:[0-9A-F]{8}' | sort -u | grep -c .; }
all_copies() { [ "$(copies)" -ge $((PAIRS * 2)) ]; }
build() {   # build <base> <x> <y> <z>: its reference in MADE
	MADE=$(dc host "wsreport place $1 $B quiet" | grep -oE 'placed [0-9A-F]{8}' | cut -d' ' -f2)
	[ -n "$MADE" ] || verdict VOID "a piece of $1 was not made"
	dc host "setpos $MADE $2 $3 $4" >/dev/null; wait_for 15 finished "$MADE" || verdict VOID "the piece $MADE was not finished"
}
measure() {
	local w r; for w in host vm; do dc $w 'perf reset' >/dev/null; dc $w frames >/dev/null; done; sleep "$FRAMES"
	for w in host vm; do
		r=$(dc $w frames); say "look: $1, $w frames: $(grep -oE '(frames|mean|worst|hitches)=[^ ]*' <<<"$r" | paste -sd' ' -)"
		say "look: $1, $w our work: $(dc $w perf | cut -c1-600)"
		say "look: $1, $w longest: $(dc $w wspower | grep -oE '(hushLast|hushMsMax|pollMsMax|audits|tracked|mirrored|shown)=[^ ]*' | paste -sd' ' -) $(dc $w workshop | grep -oE '(copies|applyMsMax)=[^ ]*' | paste -sd' ' -)"
	done
}

dc host 'god on' >/dev/null; dc vm 'god on' >/dev/null
owned || { dc host "console $B.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; wait_for 15 owned || verdict VOID "Sanctuary is not the host's own"; }
dc host "workshop enter $B" >/dev/null; wait_for 25 _ws_in host || verdict VOID "the host is not in workshop mode"
sleep 3; [ -n "$(rmsgbox host)" ] && rkey host "$VK_ENTER"; dc host 'workshop exit' >/dev/null; wait_for 15 _ws_in_not host || verdict VOID "the host is still in workshop mode"
measure "nothing built"
p=$(dc host pos); x=$(field "$p" x); y=$(field "$p" y); z=$(field "$p" z); x=${x%.*}; y=${y%.*}; z=${z%.*}
is_int "$x" && is_int "$y" && is_int "$z" || verdict VOID "the host's place is not known ($p)"
for ((i = 0; i < PAIRS; i++)); do
	build $GEN $((x + 200 + (i % 4) * 300)) $((y + 200 + (i / 4) * 300)) "$z"; g=$MADE
	build $LIGHT $((x + 300 + (i % 4) * 300)) $((y + 200 + (i / 4) * 300)) "$z"; l=$MADE
	dc host "wswire $g $l" | grep -q '^wire' || verdict VOID "generator $g and light $l are not wired"
done
wait_for 15 powered "$l" || verdict VOID "the last light has no power"
wait_for 60 all_copies || verdict VOID "the friend's game shows $(copies) of the host's $((PAIRS * 2)) pieces"
sleep 10; measure "$PAIRS generators and lights, first minute"; measure "$PAIRS generators and lights, second minute"
verdict NO "measured with $PAIRS wired pairs, $(copies) copies in the friend's game"
