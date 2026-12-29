#!/bin/bash
# suits.sh: more power armor suits at the host's home than the 12 a friend used to be shown (PR 1236), in the running session. Set-up by console,
# said here: 20 suits are made round the host (placeatme, then moveto on a grid), and the raiders of the fight. The friend leaves and joins again.
#   first     all 20 stand in the friend's game with their pieces
#   again     the friend leaves and joins: all 20 again
#   fight     five raiders beside them: each is shared as before
#   The use of one suit is suit-loan.sh, with a real walk to it.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
RUNPLAN_LIB=1; . "$RIG/assert.sh" >/dev/null 2>&1; . "$RIG/state.sh"; . "$RIG/steps.sh"; . "$RIG/rigops.sh"
REPRO_YES_EXIT=1; run_cap 780
BASE=0004A9C1; N=20; BAD=""; RAIDER=001AE38D; FOES=""; SUITS=""
bad() { BAD="$BAD $1;"; say "BAD $1"; }
need_session; ops_say() { say "$*"; }
list() { dc "$1" "refs 42 $2" | tr ';' '\n' | grep "base=$BASE" | grep -oE 'FF[0-9A-F]{6}' | sort -u; }
pieces() { local r; r=$(dc "$1" "contents $2"); grep -qi 'no inventory' <<<"$r" && { return; }; grep -oE '[0-9A-F]{8}x[0-9]+' <<<"$r" | sort | tr '\n' ' '; }
clean() { local f; for f in $SUITS $FOES; do dc host "remove $f" >/dev/null; done; dc host 'god on' >/dev/null; dc vm 'god on' >/dev/null; }
on_end clean
state() { local g; for g in host vm; do say "$1 $g: $(dc $g 'net status' | grep -oE '(npcs|spawns|settlers|server): [^:]{0,420}|frames[A-Za-z]*=[0-9]+' | cut -c1-430 | tr '\n' ' ')"; done; }

rmark host suits; rmark vm suits
old=$(list host 4000); say "suits of that kind here before: $(wc -w <<<"$old")"
for i in $(seq 0 $((N - 1))); do dc host "console player.placeatme $BASE 1" >/dev/null; done; sleep 4
SUITS=$(comm -13 <(tr ' ' '\n' <<<"$old" | sort -u) <(list host 600)); n=$(wc -w <<<"$SUITS"); [ "$n" = $N ] || verdict VOID "$n suits were made, not $N"
i=0; for f in $SUITS; do dc host "console $f.moveto player $(((i % 5) * 170 - 340)) $(((i / 5) * 170 + 250)) 10" >/dev/null; i=$((i + 1)); done; sleep 3
empty=0; for f in $SUITS; do [ -n "$(pieces host "$f" | tr -d ' ')" ] || empty=$((empty + 1)); done; say "$N suits stand round the host ($empty with nothing on them)"; [ $empty = 0 ] || verdict VOID "$empty of the host's own suits have no pieces"
# full <mark>: how many of the host's suits the friend's game shows with pieces since then, by its own word
full() { local f c=0; local l; l=$(rsince vm "$1" | grep -oE "frame FF[0-9A-F]{6} shows its [1-9][0-9]* pieces now"); for f in $SUITS; do grep -q "frame $f shows" <<<"$l" && c=$((c + 1)); done; echo $c; }
look() {   # look <name> <mark>
	local c; all() { [ "$(full "$1")" = $N ]; }
	wait_for 60 all "$2"; c=$(full "$2"); say "$1: $c of $N suits stand in the friend's game with their pieces; within 4000 units it holds $(list vm 4000 | wc -l) frames of that kind"
	[ "$c" = $N ] || bad "$1: the friend is shown $c of $N suits"; state "$1"
}
look first suits
say "in the host's game: $(rsince host suits | grep -cE 'Spawns: sharing our frame') suits said to be shared; places run out: $(rsince host suits | grep -iE 'frames?.*(wait|places|full)' | head -2 | cut -c1-200)"

rmark vm again; dc vm 'net leave' >/dev/null; sleep 6; ops_vm_join >/dev/null || ops_vm_join || verdict VOID "the friend could not join again"; sleep 4
look again again

rmark host fight; rmark vm fight; r=$(dc host "spawnenemies $RAIDER 5 700"); FOES=$(grep -oE 'ids=[^ ]*' <<<"$r" | cut -d= -f2 | tr ',' ' '); [ "$(wc -w <<<"$FOES")" = 5 ] || verdict VOID "the raiders were not made ($r)"
seen() { local f c=0; for f in $FOES; do rsince vm fight | grep -qE "set our copy FF[0-9A-F]+ \(spawn $f\)|as our copy of player [0-9]+'s $f" && c=$((c + 1)); done; echo $c; }; five() { [ "$(seen)" = 5 ]; }
wait_for 25 five; say "fight: $(seen) of 5 raiders have their copy in the friend's game"; five || bad "the friend's game holds $(seen) of the 5 raiders"
sleep 8; say "fight: suits still standing in the friend's game: $(list vm 4000 | wc -l) frames"; for f in $FOES; do dc host "remove $f" >/dev/null; done; FOES=""; sleep 5

[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "all $N suits in the friend's game, again after a new join, and the fight shared"
