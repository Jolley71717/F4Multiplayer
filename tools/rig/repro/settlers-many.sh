#!/bin/bash
# settlers-many.sh: a settlement with many recruited settlers (WANT, 93): a friend sees and can command every one, and what
# they cost the friend. 0.31.0 shares 32 of them (YES there); later builds share up to 128.
#   0. Both games joined, a fresh host game (autosaves off, nothing saved).
#   1. Set-up, by console and said so: both players put at BENCH, the settlement made the host's (WorkshopScript.SetOwnedByPlayer).
#      The cost is measured with no settler made (MEASURE s: each game's frames, our part of them, the VM's network adapter).
#   2. WANT settlers made by the game's own WorkshopParentScript.CreateActor (what a recruitment beacon calls). The looks:
#        shared  the host shares every one (net status settlersOurs = WANT, none held)
#        placed  the friend's game has a copy of every one
#        command the friend's workshop mode offers Command on every one (wsmode offered=)
#      and the cost again, with all of them standing there.
#   3. rejoin  the friend leaves and joins again: every one in its game once more, with how long that took and its worst frame
#      travel  the host goes away (coc AWAY) and back: every one shared and placed again within TRAVEL s
#      fight   FIGHT raiders placed beside the host (dev spawnenemies): all granted, none refused for the settlers' sake
# REPRO: YES when a look fails (each one said), NO when all pass, VOID when the scene couldn't be made. The cost is said, not judged.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. ../rigops.sh
BENCH=${BENCH:-000250FE}; WANT=${WANT:-93}; MEASURE=${MEASURE:-60}; AWAY=${AWAY:-CorvegaAssemblyPlant01}; HOME_CELL=${HOME_CELL:-SanctuaryExt}
TRAVEL=${TRAVEL:-120}; RAIDER=${RAIDER:-001AE38D}; FIGHT=${FIGHT:-8}; RADIUS=${RADIUS:-600}
run_cap 2400
need_session
FAILED=""
bad() { FAILED="$FAILED $1"; say "look $1: FAIL: $2"; }
ns() { dc "$1" 'net status'; }
spawns_of() { field "$(grep -oE 'spawns: ours=.* unrun' <<<"$(ns "$1")" | head -1)" "$2"; }   # a field of the spawns' own segment
# a field of the spawns' settlers segment (the radiants line has a settlersHeld= of its own)
settlers_of() { field "$(ns "$1" | grep -oE 'settlers: settlersOurs=.* piecesKept=[0-9]+' | head -1)" "$2"; }
shared() { settlers_of host settlersOurs; }
held() { settlers_of host settlersHeld; }
theirs() { settlers_of vm settlersTheirs; }
all_shared() { [ "$(shared)" -ge "$WANT" ] 2>/dev/null; }
all_there() { [ "$(theirs)" -ge "$WANT" ] 2>/dev/null && [ "$(spawns_of vm copies)" -ge "$WANT" ] 2>/dev/null; }
at_bench() { dc "$1" "console player.moveto $BENCH" >/dev/null; sleep 4; dc "$1" "god on" >/dev/null; }
nic() { vmssh "\$s = Get-NetAdapterStatistics; '{0} {1}' -f (\$s | Measure-Object ReceivedBytes -Sum).Sum, (\$s | Measure-Object SentBytes -Sum).Sum" | tr -d '\r' | tail -1; }
# cost <name>: MEASURE s of both games with nothing asked of them in between
cost() {
	local a b w t0 t1
	for w in host vm; do dc $w focus >/dev/null; dc $w "perf reset" >/dev/null; dc $w frames >/dev/null; done
	a=$(nic); t0=$(date +%s%N); sleep "$MEASURE"; b=$(nic); t1=$(date +%s%N)
	for w in host vm; do say "cost $1, $w: $(dc $w frames | cut -c1-120) | $(dc $w perf | cut -d'|' -f1)"; done
	say "cost $1, the VM's adapter: $(awk -v a="$a" -v b="$b" -v n="$((t1 - t0))" 'BEGIN { split(a, p, " "); split(b, q, " "); s = n / 1e9; printf "in %.1f KB/s, out %.1f KB/s over %.0f s", (q[1] - p[1]) / 1024 / s, (q[2] - p[2]) / 1024 / s, s }')"
}

[ "$(shared)" = 0 ] || verdict VOID "the host shares $(shared) settlers already: start from a fresh game"
say "set-up by console: both players at the workbench $BENCH, the settlement the host's"
at_bench host; at_bench vm
dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 5
rmark host all; rmark vm all
cost "with no settler made"

say "making $WANT settlers (WorkshopParentScript.CreateActor)"
for i in $(seq 1 $((WANT + 40))); do
	dc host "console cqf WorkshopParent \"WorkshopParentScript.CreateActor\" $BENCH" >/dev/null; sleep 1.5
	S=$(shared); H=$(held); is_int "$S" && is_int "$H" || verdict VOID "the host's net status has no settlersOurs= or settlersHeld="
	MADE=$((S + H))
	[ $((i % 15)) = 0 ] && say "$i asked, $MADE there: shared $S, held $H; friend has $(theirs)"
	[ "$MADE" -ge "$WANT" ] && break
done
[ "${MADE:-0}" -ge "$WANT" ] || verdict VOID "only $MADE settlers came of $i asked"
wait_for 45 all_shared; wait_for 45 all_there
S=$(shared); H=$(held); T=$(theirs); C=$(spawns_of vm copies)
if [ "$S" -ge "$WANT" ] && [ "$H" = 0 ]; then say "look shared: the host shares $S, none held"; else bad shared "the host shares $S of $MADE, $H held"; fi
if [ "$C" -ge "$WANT" ]; then say "look placed: the friend's game heard of $T and has $C copies"; else bad placed "the friend's game heard of $T and has $C copies, of $MADE"; fi
dc vm "workshop enter" >/dev/null; sleep 5
M=$(dc vm wsmode); O=$(field "$M" offered); R=$(field "$M" rosterHere)
if [ "${O:-0}" -ge "$WANT" ]; then say "look command: the friend's workshop mode offers Command on $O (the host names $R)"; else bad command "the friend's workshop mode offers Command on ${O:-none} (the host names ${R:-none}), of $MADE"; fi
dc vm "workshop exit" >/dev/null; sleep 5
cost "with $MADE settlers, $C of them copies at the friend"

dc vm "net leave" >/dev/null; sleep 6; say "the friend left (its copies: $(spawns_of vm copies))"; dc vm frames >/dev/null; rmark host rejoin
if ops_vm_join >/dev/null; then
	T0=$SECONDS
	if wait_for 60 all_there; then say "look rejoin: the friend's game has $(spawns_of vm copies) copies again, $((SECONDS - T0)) s after the join was seen; since it left: $(dc vm frames | cut -c1-120)"
	else bad rejoin "60 s after it joined the friend's game heard of $(theirs) and has $(spawns_of vm copies) copies; $(dc vm frames | cut -c1-120)"; fi
else bad rejoin "the friend did not join again: $(ns vm | cut -c1-100)"; fi

rmark host travel
dc host "console coc $AWAY" >/dev/null; sleep 5; wait_ingame host 60; sleep 15; say "the host is away in $(cell_of host): it shares $(shared), the friend has $(spawns_of vm copies) copies"
dc host "console coc $HOME_CELL" >/dev/null; sleep 5; wait_ingame host 60; at_bench host; T0=$SECONDS
if wait_for "$TRAVEL" eval 'all_shared && all_there'; then say "look travel: $((SECONDS - T0)) s after the host was back it shares $(shared) and the friend has $(spawns_of vm copies) copies"
else bad travel "$TRAVEL s after the host was back it shares $(shared), and the friend has $(spawns_of vm copies) copies"; fi
rsince host travel | grep -E "server: spawn .* refused" | cut -c1-200 | tail -3 | while read -r l; do say "  $l"; done

G=$(spawns_of host granted); F=$(spawns_of host refused); say "$(dc host "spawnenemies $RAIDER $FIGHT $RADIUS" | cut -c1-120)"
if wait_for 20 eval "[ \"\$(spawns_of host granted)\" -ge $((G + FIGHT)) ]" && [ "$(spawns_of host refused)" = "$F" ]; then say "look fight: all $FIGHT raiders are shared beside the settlers"
else bad fight "of $FIGHT raiders $(( $(spawns_of host granted) - G )) were granted, $(( $(spawns_of host refused) - F )) refused"; fi

for w in host vm; do say "$w warnings: $(rsince $w all | grep -cE '\[(W|E)\]')"; rsince $w all | grep -E '\[(W|E)\]' | sed -E 's/^\[[^]]*\] \[[^]]*\] //; s/[0-9A-F]{8}/ID/g' | cut -c1-150 | sort | uniq -c | sort -rn | head -5 | while read -r l; do say "  $l"; done; done
rkeep host settlers-many; rkeep vm settlers-many
[ -n "$FAILED" ] && verdict YES "looks that failed:$FAILED"
verdict NO "every one of $MADE settlers was shared, placed and offered to the friend, after a rejoin and a trip away too"
