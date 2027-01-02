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
# pairs: for each of the host's attackers in $IDS that stands there, the friend's own copy of it: an enemy made in the friend's game
# within $CLOSE units of where the host has it, each copy given once. By the games' lists, not the log: the mod stops naming the copies
# it places after some twenty lines. A line each: <id> <copy|none> <distance>.
# Only those within $REACH units of the host, where both players stand: one farther off is not kept in step, and nobody sees it well.
CLOSE=${CLOSE:-800}; REACH=${REACH:-5000}
pairs() {
	local h v
	h=$(enemies host | awk -v r="$REACH" '{ for (i = 2; i <= NF; i++) if ($i ~ /^dist=/ && substr($i, 6) + 0 <= r) { print; next } }'); v=$(enemies vm | grep -E '^FF')
	{ sed 's/^/H /' <<<"$h"; sed 's/^/V /' <<<"$v"; } | awk -v ids=" $(tr '\n' ' ' <<<"$IDS") " -v close_="$CLOSE" '
		{ x = y = ""; for (i = 2; i <= NF; i++) { if ($i ~ /^x=/) x = substr($i, 3); if ($i ~ /^y=/) y = substr($i, 3) } }
		$1 == "H" && index(ids, " " $2 " ") { hn++; hid[hn] = $2; hx[hn] = x; hy[hn] = y }
		$1 == "V" && x != "" { vn++; vid[vn] = $2; vx[vn] = x; vy[vn] = y }
		END {
			for (;;) {
				best = -1
				for (a = 1; a <= hn; a++) if (!(a in got)) for (b = 1; b <= vn; b++) if (!(b in used)) {
					dist = sqrt((hx[a] - vx[b]) ^ 2 + (hy[a] - vy[b]) ^ 2)
					if (dist <= close_ && (best < 0 || dist < best)) { best = dist; ba = a; bb = b }
				}
				if (best < 0) break
				got[ba] = vid[bb]; gd[ba] = best; used[bb] = 1
			}
			for (a = 1; a <= hn; a++) print hid[a], (a in got ? got[a] : "none"), (a in got ? int(gd[a]) : "-")
		}'
}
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
# The attackers run from the hill to the Castle: both players wait for them there, as players do
for w in vm host; do dc "$w" "console player.moveto $BENCH" >/dev/null; done
say "both at the Castle's workbench (console moveto), where the attackers go"
near() { [ "$(pairs | grep -c .)" -ge 3 ]; }
wait_for 90 near || verdict VOID "fewer than 3 of the attackers came within $REACH units of the players: $(enemies host | grep -E '^00' | grep -oE ' dist=[0-9]+' | paste -sd' ' -)"
sleep 8
# They fight and move: up to five looks, 4 s apart, and the best counts. One that truly has no copy has none in any of them.
BAD=""; STOOD=-1; SEEN=0; LAST=""
for _ in 1 2 3 4 5; do
	P=$(pairs); n=$(grep -c . <<<"$P"); g=$(grep -cE ' FF' <<<"$P")
	if [ "$n" -gt 0 ] && { [ "$STOOD" -lt 0 ] || [ $((n - g)) -lt $((SEEN - STOOD)) ]; }; then SEEN=$n; STOOD=$g; LAST=$P; fi
	[ "$n" -gt 0 ] && [ "$n" = "$g" ] && break; sleep 4
done
while read -r id c dist; do
	[ -n "$id" ] || continue
	if [ "$c" != none ] && up vm "$c"; then say "$id: the friend's copy $c stands, $dist units from where the host has it"
	else BAD="$BAD $id($c)"; say "$id stands for the host, the friend has no standing copy near it ($c)"; fi
done <<<"$LAST"
[ "$SEEN" -gt 0 ] || verdict VOID "none of them stands for the host any more"
[ $((B2 - B1)) -le 30 ] || BAD="$BAD; booked anew $((B2 - B1)) times in $LOOK s"
[ -z "$BAD" ] || verdict YES "$STOOD of $SEEN attackers stand for the friend:$BAD"
verdict NO "all $SEEN attackers stand for the friend too, each booked once"
