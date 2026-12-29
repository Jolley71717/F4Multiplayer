#!/bin/bash
# drawaway.sh <stand-in's id in the friend's game> [rounds]: the host's player draws and puts away its gun by `draw on|off` (the
# engine's own draw), and both games are read side by side, each read with this PC's time in ms. Two rows per round, draw and away:
#   lag  = when the stand-in left the state it was in, after the host's own player had left it
#   mid  = the host's reads with the gun on its way to the holster (weaponState 4 or 5), and how many of them said drawn=false
# Exit 0: every put-away was seen on its way, each such read drawn=false, and the stand-in began to put it away within MAX ms.
# Exit 1: a check failed. Exit 2: the games could not be read, or no read fell on the way (no answer).
. "$(dirname "$0")/../env.sh"; set +eu
P=$1; N=${2:-3}; MAX=${MAX:-700}; O=${PLAN_OUT:-.}/drawaway; mkdir -p "$O"; bad=0; none=0
now() { date +%s%3N; }
poll() { local e=$((SECONDS + 5)) t r; while [ $SECONDS -lt $e ]; do t=$(now); r=$(dc "$1" "equipped $2"); echo "$t $(now) $(grep -oE 'drawn=[a-z]+' <<<"$r") $(grep -oE 'weaponState=[0-9]+' <<<"$r")"; done > "$3"; }
for i in $(seq 1 $N); do for w in on off; do
	h=$O/$i-$w-host.txt; v=$O/$i-$w-friend.txt
	poll host 00000014 "$h" & a=$!; poll vm $P "$v" & b=$!; sleep 1; dc host "draw $w" >/dev/null; wait $a $b
	from=3; [ $w = on ] && from=0
	left() { awk -v f="weaponState=$from" '$4 == f { seen = 1; next } seen && $4 != "" { print $2; exit }' "$1"; }
	x=$(left "$h"); y=$(left "$v"); end=$(tail -1 "$v" | cut -d' ' -f3,4)
	[ -n "$x" ] && [ -n "$y" ] || { echo "round $i $w: no change read (host '${x}', stand-in '${y}')"; none=1; continue; }
	mid=$(grep -cE 'weaponState=[45]$' "$h"); off=$(grep -cE 'drawn=false weaponState=[45]$' "$h")
	echo "round $i draw $w: lag=$((y - x)) ms, reads on the way to the holster=$mid (drawn=false: $off), host $(awk '{print $4}' "$h" | uniq | cut -d= -f2 | paste -sd' '), stand-in $(awk '{print $4}' "$v" | uniq | cut -d= -f2 | paste -sd' '), at the end $end"
	if [ $w = off ]; then [ $mid -gt 0 ] || none=1; [ $off = $mid ] || bad=1; [ $((y - x)) -le $MAX ] || bad=1; [ "$end" = "drawn=false weaponState=0" ] || bad=1
	else [ "$end" = "drawn=true weaponState=3" ] || bad=1; fi
done; done
[ $bad = 0 ] || { echo "drawaway: FAIL"; exit 1; }; [ $none = 0 ] || { echo "drawaway: no answer"; exit 2; }; echo "drawaway: PASS"
