#!/bin/bash
# travel-load.sh [traveller] [rounds]: a player fast travels by the Pip-Boy's map in a session, saves and loads at once (GitHub #829).
# A joiner on 0.29.0 crashed on the load's own thread at Fallout4.exe+109A8F4 (reading 0xFFFFFFFFFFFFFFFF): the load's Papyrus VM
# looked an item's container up by id (GameScript::HandlePolicy, GetHandleScriptsMovedFrom) and called into a freed stand-in still
# in the forms' map. The friend's stand-in had been kept through a fast travel's autosave (on the save's own thread, its end never
# told), let go of by its cell under the temporary flag, and freed with its entry left (#810); the next save's sweep found it
# ("the forms' map holds ... freed memory") and left it; the load 94 s later crashed. 0.29.2 takes such a stand-in out of the map
# as its flag comes off (TakeOutLetGo, "let go of by the engine meanwhile"); PR 843 also takes any freed entry the sweep or the walk
# before a load finds out of it ("taken out of it", brokenTakenOut).
# Each round: both players to Sanctuary (console coc SanctuaryExt, said so: set-up); the friend (the other game) stands OFFSET away
# (console setpos, set-up), in the traveller's loaded area, so the traveller's game has the friend's stand-in there; the traveller
# travels by the Pip-Boy's map (the pad only: map_travel, from kept-copy-travel.sh) to Red Rocket Truck Stop: its autosave, then
# the loading screen; WAIT s after, a quicksave (F5) and at once a quickload (F9, the newest quick save), real keys, still joined.
# REPRO: YES when the traveller's game dies at the travel, the save or the load, or a sweep finds the forms' map holding freed
# memory and the build leaves it there; NO when every round travelled, saved and loaded with the game alive; VOID when no round's
# travel kept the friend's stand-in through its save.
# A save that is not written in SAVE_WAIT s is reported as a hang (the review's one residual risk: the sweep's write lock).
# Saves made: the travel's autosave and a quick save per round, in the traveller's own saves.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
T=${1:-vm}; ROUNDS=${2:-10}; F=$(other_game "$T")
WAIT=${WAIT:-10}; SAVE_WAIT=${SAVE_WAIT:-30}
OFFSET=${OFFSET:-"-83900 91500 8600"}   # where the friend is put (x y z), ~4000 units north-west of SanctuaryExt
PAN=${PAN:-"0.6 -0.2 400"}              # the left stick push that puts the map's cursor on Red Rocket from SanctuaryExt
VK_F5=0x74; VK_F9=0x78
run_cap $((ROUNDS * 240 + 300))
need_session
say "travel-load: $ROUNDS round(s), $T travels by the Pip-Boy's map with $F's stand-in near, then saves (F5) and loads (F9)"
alive() {
	if [ "$1" = host ]; then tasklist //FI "IMAGENAME eq Fallout4.exe" 2>/dev/null | grep -qi fallout4
	else vmssh 'if (Get-Process Fallout4 -ErrorAction SilentlyContinue) { "up" }' | grep -q up; fi
}
counters() { local s; s=$(dc "$T" saveguard); echo "brokenForms=$(field "$s" brokenForms) brokenTakenOut=$(field "$s" brokenTakenOut) letGoWhileKept=$(field "$s" letGoWhileKept) flagsTakenOffLate=$(field "$s" flagsTakenOffLate)"; }
died() { rkeep "$T" travel-load; rkeep "$F" travel-load; verdict YES "round $1: $T's game died $2"; }
# map_travel: as kept-copy-travel.sh's, for the traveller's game
map_travel() {
	local i cell0
	cell0=$(field "$(dc "$T" status)" cell)
	dc "$T" focus >/dev/null
	dc "$T" "pad button b 120" >/dev/null
	wait_for 6 menu_open "$T" PipboyMenu || { say "  map: no PipboyMenu after the pad's B ($(menus "$T"))"; dc "$T" "pad unplug" >/dev/null; return 1; }
	sleep 2
	for i in 1 2 3 4; do dc "$T" "pad trigger l 1 150" >/dev/null; sleep 1; done
	for i in 1 2 3; do dc "$T" "pad trigger r 1 150" >/dev/null; sleep 1.2; done
	sleep 1.5
	dc "$T" "pad stick l $PAN" >/dev/null; sleep 1.5
	dc "$T" "pad button a 120" >/dev/null; sleep 1.5
	dc "$T" "pad button a 120" >/dev/null
	_travelled() { menu_open "$T" LoadingMenu || [ "$(field "$(dc "$T" status)" cell)" != "$cell0" ]; }
	if wait_for 15 _travelled; then dc "$T" "pad unplug" >/dev/null; return 0; fi
	say "  map: no loading screen after A, A ($(menus "$T"))"
	for i in 1 2 3; do menu_open "$T" PipboyMenu || break; dc "$T" "pad button b 120" >/dev/null; sleep 1.5; done
	dc "$T" "pad unplug" >/dev/null
	return 1
}
on_end dc "$T" "pad unplug"
KEPT=0; TRAVELS=0; LOADS=0; BROKEN=0; OUT=0; LETGO=0; HANGS=0
say "$T before: $(counters)"
for round in $(seq 1 "$ROUNDS"); do
	need_session
	say "round $round: both players to Sanctuary (console coc SanctuaryExt, set-up); $F put $OFFSET (console setpos, set-up)"
	for w in host vm; do dc "$w" focus >/dev/null; dc "$w" "console coc SanctuaryExt" >/dev/null; done
	wait_ingame host 90; wait_ingame vm 90; sleep 4
	read -r ox oy oz <<<"$OFFSET"; for c in "x $ox" "y $oy" "z $oz"; do dc "$F" "console player.setpos $c" >/dev/null; done
	sleep 10
	rmark "$T" tr$round
	map_travel || { say "round $round: the map's travel could not be driven"; continue; }
	TRAVELS=$((TRAVELS + 1))
	for s in $(seq 1 $((WAIT + 60))); do alive "$T" || break; dc "$T" status | grep -q 'ingame=true' && [ "$s" -ge "$WAIT" ] && break; sleep 1; done
	alive "$T" || died "$round" "after the map travel's autosave ($s s)"
	t=$(rsince "$T" tr$round)
	k=$(grep -cE 'SaveGuard: .*stays in the world through the save, kept out of it' <<<"$t")
	ne=$(grep -cE 'with no end of the save told' <<<"$t")
	lg=$(grep -cE 'was let go of by the engine meanwhile' <<<"$t")
	say "round $round: through the travel, $k reference(s) kept through its save, $ne flag-off(s) with no end told, $lg let go of while kept"
	grep -E 'SaveGuard: .*(no end of the save told|let go of by the engine|freed memory|taken out of it)|Frame: the main thread' <<<"$t" | cut -c1-220 | head -8 | while read -r l; do say "  $T: $l"; done
	[ "$k" -ge 1 ] && KEPT=$((KEPT + 1)); LETGO=$((LETGO + lg))
	rmark "$T" sv$round
	rkey "$T" $VK_F5 80
	_written() { rsince "$T" sv$round | grep -qE 'Save: a save .* written'; }
	if ! wait_for "$SAVE_WAIT" _written; then
		alive "$T" || died "$round" "at the quick save after the travel"
		HANGS=$((HANGS + 1)); say "round $round: the quick save was not written in $SAVE_WAIT s (a hang?): $(menus "$T")"
		rsince "$T" sv$round | tail -8 | cut -c1-220 | while read -r l; do say "  $T: $l"; done
		rkeep "$T" travel-load; verdict YES "round $round: $T's quick save after the travel did not finish in $SAVE_WAIT s"
	fi
	sleep 3
	rmark "$T" ld$round
	rkey "$T" $VK_F9 80
	for s in $(seq 1 90); do alive "$T" || break; rsince "$T" ld$round | grep -q 'Save: loading' && dc "$T" status | grep -q 'ingame=true' && [ "$s" -ge 8 ] && break; sleep 1; done
	alive "$T" || died "$round" "loading the quick save, $s s after F9"
	l=$(rsince "$T" ld$round)
	grep -q 'Save: loading' <<<"$l" && LOADS=$((LOADS + 1)) || say "round $round: F9 loaded nothing"
	u=$(rsince "$T" sv$round)
	bk=$(grep -cE "the forms' map holds [0-9A-F]{8} at [0-9A-F]+, freed memory" <<<"$u")
	to=$(grep -cE 'freed memory in the forms. map, taken out of it' <<<"$u")
	BROKEN=$((BROKEN + bk)); OUT=$((OUT + to))
	grep -E "freed memory" <<<"$u" | cut -c1-260 | head -4 | while read -r l; do say "  $T: $l"; done
	say "round $round: saved and loaded alive ($s s); freed entries found $bk, taken out $to; $(counters)"
	wait_ingame "$F" 30 >/dev/null
	sleep 3
done
rkeep "$T" travel-load; rkeep "$F" travel-load
say "$T after: $(counters); map travels $TRAVELS, rounds whose travel kept the stand-in through its save $KEPT, let go of while kept $LETGO, loads $LOADS"
[ "$BROKEN" -gt "$OUT" ] && verdict YES "the forms' map held $BROKEN freed entr(ies), $OUT taken out: the rest stayed for the next look-up by id"
[ "$KEPT" -gt 0 ] || verdict VOID "no round's travel kept $F's stand-in through its save ($TRAVELS map travel(s))"
verdict NO "$TRAVELS travel(s), $LOADS load(s), no crash or hang; freed entries found $BROKEN, taken out $OUT, let go of while kept $LETGO"
