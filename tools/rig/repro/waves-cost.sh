#!/bin/bash
# waves-cost.sh: a wave of enemies a script places at once in the host's game (WaveOrder.h): the friend's game gets a copy of
# every one, and what 0, 32 and 80 of them cost each game's frame.
#   0. Both games joined, a fresh host game (nothing saved). Set-up by the dev channel and said so: god mode in both games, so the
#      wave does not end the run, the raiders placed round the host (dev spawnenemies, made at runtime as a mod's script makes
#      them), and 100000 health for each: Sanctuary's own killed 19 of 32 in a minute (2026-12-31). A corpse still has a copy,
#      so the living are counted: the copies less the deaths the friend's game heard. A few more than named are placed (SPARE).
#   1. The cost with no copy, over MEASURE s (60: what `perf` keeps at 60 frames a second).
#   2. 32 (and SPARE) placed: each shared and with a copy at the friend within PLACE s, then the cost.
#   3. 48 more, 80 in all: the same.
# Beside each count, for each game: the whole of our work in a frame (ours), the NPCs' part (NpcSync), the friends' spawns in it
# (Spawns), the once-a-second look for a twin of each (SpawnPairs), the game's own frames, and the VM's network traffic.
# REPRO: YES when a wave is not shared or placed whole, or 80 cost either game over LIMIT ms (1.0) more a frame at the median than
# 32. NO when neither. VOID when the wave thinned out while it was measured: a cost of fewer than the count named is no answer.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=${REPRO_YES_EXIT:-1}  # a plan reads the exit code
RAIDER=${RAIDER:-001AE38D}; MEASURE=${MEASURE:-60}; PLACE=${PLACE:-30}; LIMIT=${LIMIT:-1.0}; SPARE=${SPARE:-4}
run_cap 1200
need_session
FAILED=""
bad() { FAILED="$FAILED $1"; say "look $1: FAIL: $2"; }
spawns_of() { field "$(dc "$1" 'net status' | grep -oE 'spawns: ours=.* unrun' | head -1)" "$2"; }
waiting() { dc host 'net status' | grep -oE ' waiting=[0-9]+ unplaced=' | head -1 | grep -oE '[0-9]+'; }
copies() { spawns_of vm copies; }
died() { rsince vm all | grep -cE 'spawn [0-9A-F]{8} died in another player'; }
living() { local n; n=$(copies); is_int "$n" && echo $((n - $(died))); }
have() { local n; n=$(copies); is_int "$n" && [ "$n" -ge "$1" ]; }
nic() { vmssh "\$s = Get-NetAdapterStatistics; '{0} {1}' -f (\$s | Measure-Object ReceivedBytes -Sum).Sum, (\$s | Measure-Object SentBytes -Sum).Sum" | tr -d '\r' | tail -1; }
declare -A OURS
# cost <count>: MEASURE s of both games with nothing asked of them in between; the whole wave there before and after
cost() {
	local a b w t0 t1 p part n
	for w in host vm; do dc $w focus >/dev/null; dc $w "perf reset" >/dev/null; dc $w frames >/dev/null; done
	a=$(nic); t0=$(date +%s%N); sleep "$MEASURE"; b=$(nic); t1=$(date +%s%N)
	for w in host vm; do
		p=$(dc $w perf | cut -d'|' -f1); OURS[$w-$1]=$(field "$p" p50); say "cost $1, $w: $p"
		for part in NpcSync Spawns SpawnPairs; do say "cost $1, $w: $(dc $w "perf $part" | cut -c1-120)"; done
		say "cost $1, $w: the game's frames: $(dc $w frames | cut -c1-140)"
	done
	say "cost $1, the VM's adapter: $(awk -v a="$a" -v b="$b" -v n="$((t1 - t0))" 'BEGIN { split(a, p, " "); split(b, q, " "); s = n / 1e9; printf "in %.1f KB/s, out %.1f KB/s over %.0f s", (q[1] - p[1]) / 1024 / s, (q[2] - p[2]) / 1024 / s, s }')"
	n=$(living); is_int "$n" || verdict VOID "the friend's net status has no copies="
	say "cost $1: $n living copies at the friend when the $MEASURE s ended"
	[ "$n" -ge "$1" ] || verdict VOID "only $n of $1 copies were alive when the $MEASURE s ended"
	[[ ${OURS[host-$1]} =~ ^[0-9.]+$ && ${OURS[vm-$1]} =~ ^[0-9.]+$ ]] || verdict VOID "no median in perf's answer"
}
# wave <count in all> <number:radius...>: that many more at each radius, all of them with a copy within PLACE s
wave() {
	local want=$1 r a id ids='' t=$SECONDS; shift
	for r in "$@"; do
		a=$(dc host "spawnenemies $RAIDER ${r%:*} ${r#*:}"); say "$(cut -c1-70 <<<"$a")"
		ids="$ids $(grep -oE ' ids=[0-9A-F,]+' <<<"$a" | cut -d= -f2 | tr ',' ' ')"
	done
	for id in $ids; do dc host "console $id.modav health 100000" >/dev/null; done
	if wait_for "$PLACE" have "$want"; then say "look wave$want: the friend has $(copies) copies $((SECONDS - t)) s after the first was asked for; waiting for a place: $(waiting)"
	else bad "wave$want" "the friend has $(copies) copies of $want after $PLACE s; the host shares $(spawns_of host ours), $(waiting) wait for a place"; rkeep host waves-cost; rkeep vm waves-cost; verdict YES "looks that failed:$FAILED"; fi
	sleep 5
}

[ "$(copies)" = 0 ] || verdict VOID "the friend has $(copies) copies already: start from a fresh game"
[ "$(waiting)" = 0 ] || verdict VOID "the host's net status has no waiting=0: not a build with this change"
say "set-up by the dev channel: god mode in both games"
for w in host vm; do dc $w "god on" >/dev/null; on_end dc $w "god off"; done
rmark host all; rmark vm all
cost 0
wave $((32 + SPARE)) 16:900 16:1200 $SPARE:1050
cost 32
wave $((80 + SPARE)) 16:1500 16:1800 16:2100
cost 80
for w in host vm; do
	d=$(awk -v a="${OURS[$w-32]}" -v b="${OURS[$w-80]}" 'BEGIN { printf "%.2f", b - a }')
	if awk -v d="$d" -v l="$LIMIT" 'BEGIN { exit !(d <= l) }'; then say "look cost, $w: 80 cost $d ms a frame more than 32 at the median (limit $LIMIT): ${OURS[$w-0]} / ${OURS[$w-32]} / ${OURS[$w-80]} ms"
	else bad "cost-$w" "80 cost $d ms a frame more than 32 at the median (limit $LIMIT): ${OURS[$w-0]} / ${OURS[$w-32]} / ${OURS[$w-80]} ms"; fi
	say "$w warnings: $(rsince $w all | grep -cE '\[(W|E)\]')"
done
rkeep host waves-cost; rkeep vm waves-cost
[ -n "$FAILED" ] && verdict YES "looks that failed:$FAILED"
verdict NO "32 and 80 enemies placed at once each had a copy at the friend, within the cost"
