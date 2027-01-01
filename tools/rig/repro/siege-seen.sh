#!/bin/bash
# siege-seen.sh: the attackers of the Castle's siege (MinDefendCastle, 000BDB04) stand in the friend's game too (issue 1571). The host's
# quest brings them out of a cell the friend's game has not loaded, so the friend's game has no reference of them and places copies.
#   1. Both games at the Castle, its workbench the player's, its mirelurks and eggs taken out, no enemy near. The siege started in both,
#      the host's first, and its fight begun on the host (stage 150, for the timer its 70 starts). All by console, both players in god mode.
#   2. Both are put near the first wave on its hill. Within $WAVE s the friend's game books such attackers (its log: "which our game has no reference of").
#   3. For $LOOK s: each of them is booked once, not again and again (dev `net status`: absent), and its copy stands there with its 3D for
#      the friend, while the host has it standing.
# REPRO: YES when a booked attacker has no standing copy or is booked anew all the time, NO when all hold. VOID when no attacker came
# from such a cell. It wins no siege, but both worlds have one on: throwaway saves only.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1
QUEST=000BDB04; BENCH=00066EB6; CELL=TheCastleExt; NEAR=14000; WAVE=${WAVE:-240}; LOOK=${LOOK:-40}
run_cap 1200
need_session
enemies() { dc "$1" "enemies $NEAR" | sed 's/; /\n/g' | grep -E '^[0-9A-F]{8} .* hostile=true '; }
booked() { dc vm "net status" | grep -oE " absent=[0-9]+" | cut -d= -f2; }
# theirs: the host's ids of the attackers the friend's game booked as it has no reference of them
theirs() { rsince vm siege | grep 'which our game has no reference of (a temporary' | grep -oE 'runs [0-9A-F]{8}' | cut -d' ' -f2 | sort -u; }
# copy_of <id>: the friend's last copy of it
copy_of() { rsince vm siege | grep -E "placed FF[0-9A-F]{6} .*as our copy of player [0-9]+'s $1" | tail -1 | grep -oE 'placed FF[0-9A-F]{6}' | cut -d' ' -f2; }
up() { local i; i=$(dc "$1" "refinfo $2"); [ "$(field "$i" 3d)" = true ] && [ "$(field "$i" dead)" != true ] && [ "$(field "$i" disabled)" != true ]; }

eval "$(sed -n '/^MIRELURKS="/p; /^EGGS="/,/"$/p' castle-siege.sh)"   # the lists are that script's
[ -n "$MIRELURKS" ] && [ -n "$EGGS" ] || verdict VOID "castle-siege.sh has no lists of the Castle's creatures"
for w in host vm; do
	dc "$w" stages $QUEST | grep -qE "done\([0-9]+\)=([0-9,]*,)?150(,|$| )" && verdict VOID "the $w's siege has begun already"
	dc "$w" "god on" >/dev/null; on_end dc "$w" 'god off'
	dc "$w" "console coc $CELL" >/dev/null; sleep 12; wait_ingame "$w" 90 || verdict VOID "the $w never got to the Castle"
	dc "$w" "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null
	for r in $MIRELURKS $EGGS; do dc "$w" "console $r.disable" >/dev/null; done
done
say "set-up: both at the Castle, it is theirs, its creatures are out (console)"
calm=0
for _ in $(seq 1 40); do
	n=0; for w in host vm; do for a in $(enemies $w | cut -c1-8); do n=1; dc $w "console $a.kill" >/dev/null; done; done
	[ $n = 0 ] && calm=$((calm + 1)) || calm=0
	[ $calm -ge 4 ] && break; sleep 1
done
[ $calm -ge 4 ] || verdict VOID "enemies are still at the Castle"
rmark host siege; rmark vm siege
for w in host vm; do dc $w "console startquest $QUEST" >/dev/null; sleep 3; dc $w "console setstage $QUEST 70" >/dev/null; sleep 3; done
B0=$(booked); is_int "$B0" || verdict VOID "the friend's count of such copies can't be read: $(dc vm "net status" | grep -oE "spawns: .{200}")"
dc host "console setstage $QUEST 150" >/dev/null; say "the fight begins (stage 150 on the host, by console)"
# The first wave gathers on the hill, some 9000 units off, too far for the friend's game to be told of it: both go there
wave() { enemies host | grep "^00" | head -1; }
gathered() { [ "$(enemies host | grep -c '^00')" -ge 3 ]; }
wait_for 120 gathered || verdict VOID "the host's attackers didn't gather: $(enemies host | wc -l) enemies, $(dc host "stages $QUEST" | cut -c1-160)"
at=$(wave)
for w in vm host; do
	dc "$w" "console player.setpos x $(field "$at" x)" >/dev/null; dc "$w" "console player.setpos y $(( $(field "$at" y) + 1400 ))" >/dev/null
	dc "$w" "console player.setpos z $(( $(field "$at" z) + 450 ))" >/dev/null
done
say "both put 1400 units from the host's attackers (console setpos): $(cut -c1-120 <<<"$at")"
came() { [ -n "$(theirs)" ]; }
wait_for "$WAVE" came || verdict VOID "no attacker from a cell the friend has not loaded in $WAVE s: host sees $(enemies host | wc -l) enemies, friend $(enemies vm | wc -l); $(dc host "stages $QUEST" | cut -c1-160)"
say "the first is booked; the friend's players' enemies now $(enemies vm | wc -l), the host's $(enemies host | wc -l)"
sleep 10; B1=$(booked); sleep "$LOOK"; B2=$(booked); IDS=$(theirs); N=$(wc -w <<<"$IDS")
say "booked: $B0 before the fight, $B1, and $LOOK s later $B2, of $N attackers"
BAD=""; STOOD=0; SEEN=0
for id in $IDS; do
	up host "$id" || { say "$id doesn't stand for the host now, left out"; continue; }
	SEEN=$((SEEN + 1)); c=$(copy_of "$id")
	if [ -n "$c" ] && up vm "$c"; then STOOD=$((STOOD + 1)); say "$id: the friend's copy $c stands"
	else BAD="$BAD $id(${c:-no copy})"; say "$id stands for the host, the friend has ${c:-no copy}: $([ -n "$c" ] && dc vm "refinfo $c" | cut -c1-200)"; fi
done
[ "$SEEN" -gt 0 ] || verdict VOID "none of them stands for the host any more"
[ $((B2 - B1)) -le 30 ] || BAD="$BAD; booked anew $((B2 - B1)) times in $LOOK s"
[ -z "$BAD" ] || verdict YES "$STOOD of $SEEN attackers stand for the friend:$BAD"
verdict NO "all $SEEN attackers stand for the friend too, each booked once"
