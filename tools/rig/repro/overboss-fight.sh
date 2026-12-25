#!/bin/bash
# overboss-fight.sh targets|water|hurt|over: the rest of Overboss Colter's fight (gauntlet-fight.plan, issue 1257), read in whichever game runs him.
# CLAIM    targets: he goes for each of the two players. water: each player's water alone brings the shield down in both games. hurt: with the shield down each player's bullets hurt him. over: he dies in both games, and
#          once the way out is opened every gate is open in both.
# SCENE    Both players in the arena, the fight on, both with a Thirst Zapper. Set-up by the console, said so: in hurt the shield is put down in the
#          game that runs him by the quest script's own function (that the water does it is the plan's step shield), in over the last blow and Gage's opening.
# REPRO: NO all of that held (exit 0). YES something did not (exit 1). VOID nobody runs him (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 700; BAD=""; P=${P:-04}; B=${P}00A52F; G=${P}00A549; Q=${P}000801
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
back() { local w; for w in host vm; do dc $w "pad unplug" >/dev/null; done; }; on_end back
id_of() { dc $1 'net status' | grep -oE ' id=[0-9]+' | head -1 | cut -d= -f2; }
O=$(field "$(dc host "refinfo $B")" owner); [ -n "$O" ] || O=$(field "$(dc vm "refinfo $B")" owner)
if [ "$O" = "$(id_of host)" ]; then R=host; C=vm; elif [ "$O" = "$(id_of vm)" ]; then R=vm; C=host; else verdict VOID "who runs him is not told: owner=$O"; fi
S=$(dc $R 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); say "he is run by the $R's game; there the $C's player is $S"
fights() { dc $R "combat $B" | grep -oE 'target=[0-9A-F]+' | cut -d= -f2; }
damage() { dc $R "refinfo $B" | grep -oE 'modDamage=-?[0-9.]+' | cut -d= -f2; }
shoot() { dc $1 "turnto $B 150 aim" >/dev/null; sleep 0.2; dc $1 "pad trigger r 1 150" >/dev/null; }
# the shield put down in the game that runs him alone: the other has to follow
down() { dc $R "console cqf DLC04MQ01Gauntlet \"DLC04:DLC04MQ01GauntletQuestScript.SetRaiderOverbossResistanceMult\" 1" >/dev/null; }
shields() { echo "shield: host $(dc host "av $B ${P}00A469"), friend $(dc vm "av $B ${P}00A469")"; }
ends() { [ -z "$BAD" ] || verdict YES "$BAD"; verdict NO "$1"; }
# the player set down 220 units from him on the side of the arena's middle, by the console: from the gate the cars stand in the way
near() {
	local r x y z; r=$(dc $1 "refinfo $B"); x=$(grep -oE ' x=[-0-9.]+' <<<"$r" | cut -d= -f2); y=$(grep -oE ' y=[-0-9.]+' <<<"$r" | cut -d= -f2); z=$(grep -oE ' z=[-0-9.]+' <<<"$r" | head -1 | cut -d= -f2)
	dc $1 "setpos 00000014 $(awk -v x="$x" -v y="$y" -v z="$z" 'BEGIN { dx = -1450 - x; dy = -y; d = sqrt(dx * dx + dy * dy); if (d < 1) { dx = 1; dy = 0; d = 1 } printf "%.0f %.0f %.0f 0 0", x + 220 * dx / d, y + 220 * dy / d, z + 10 }')" >/dev/null; sleep 0.7
}
hits() { dc $1 'net status' | grep -oE 'copyAllyHits=[0-9]+' | cut -d= -f2; }
# the water: each player's shots alone bring the shield down in the game that runs him, and the other game's follows within 4 s, down and up
isdown() { dc $1 "av $B ${P}00A469" | grep -qE '^(1|0\.[0-9]*[1-9])'; }
water() {
	local w i k; for w in host vm; do dc $w "console player.equipitem ${P}007BC8" >/dev/null; dc $w "draw on" >/dev/null; done; sleep 3
	for w in vm host; do
		for i in $(seq 1 90); do isdown $R || break; sleep 1; done; isdown $R && { bad "the shield never came up again in the $R's game"; return; }
		for i in $(seq 1 8); do isdown $C || break; sleep 0.5; done; isdown $C && bad "it is up in the $R's game and down in the $C's"
		for k in $(seq 1 60); do dc $w "turnto $B 200 aim" >/dev/null; sleep 0.2; dc $w "pad trigger r 1 150" >/dev/null; sleep 1; isdown $R && break; done
		isdown $R || { bad "the $w's water did not bring it down in 60 shots"; continue; }
		for i in $(seq 1 8); do isdown $C && break; sleep 0.5; done; isdown $C && say "the $w's water brought it down after $k shot(s), in both games: $(shields)" || bad "the $w's water brought it down in the $R's game alone: $(shields)"
	done; say "$(for w in host vm; do echo "$w $(dc $w 'net status' | grep -oE 'waterHits=[0-9]+|shieldCalls=[0-9]+' | tr '\n' ' ')"; done | tr '\n' ' ')"
}
waits() { local i; for i in $(seq 1 "$1"); do grep -qE "$4" <<<"$(dc $2 "$3")" && return 0; sleep 1; done; say "  $2: $3: $(dc $2 "$3" | cut -c1-200)"; return 1; }
case $1 in
targets)
	for i in $(seq 1 12); do a=$(dc $R "aim $B" | cut -c1-260); r=$(dc $R "refinfo $B" | grep -oE " (x|y|rz)=[-0-9.]+" | tr -d "\n"); say "aim $i: $a | body$r"; sleep 1.5; done   # how far his aim turns from his body
	own=0; other=0; for i in $(seq 1 90); do t=$(fights); [ "$t" = 00000014 ] && own=$((own + 1)); [ "$t" = "$S" ] && other=$((other + 1)); [ $own -gt 2 ] && [ $other -gt 2 ] && break; sleep 1; done
	say "left alone he fought the $R's player in $own looks and the $C's in $other"
	if [ $own = 0 ] || [ $other = 0 ]; then w=$([ $own = 0 ] && echo $R || echo $C); t=$([ $own = 0 ] && echo 00000014 || echo "$S"); say "the $w's player shoots at him"; hit=0
		for i in $(seq 1 40); do shoot $w; sleep 1; [ "$(fights)" = "$t" ] && { hit=1; break; }; done; [ $hit = 1 ] && say "he goes for the $w's player after $i shots" || bad "he never went for the $w's player"; fi
	ends "he went for both players" ;;
hurt)
	down; for i in 1 2 3 4 5 6 7 8 9 10; do sleep 0.3; isdown $C && break; done; say "$(shields)"; isdown $C || bad "the shield did not come down in the $C's game, which has only a copy"
	for w in host vm; do for c in "player.additem 00004822 1" "player.additem 0001F276 200" "player.equipitem 00004822"; do dc $w "console $c" >/dev/null; done; dc $w "draw on" >/dev/null; done; sleep 4
	for w in host vm; do d0=$(damage); d=$d0; n=0; h0=$(hits $w); open=0
		for i in $(seq 1 14); do down; for k in 1 2 3 4 5 6 7 8; do isdown $w && break; sleep 0.3; done; isdown $w && open=$((open + 1)); near $w
			for k in 1 2; do shoot $w; n=$((n + 1)); sleep 0.6; done; sleep 1; d=$(damage); awk -v a="$d0" -v b="$d" 'BEGIN { exit !(b + 0 < a - 1) }' && break; done
		say "the $w: $n shots, the shield down there in $open of $i goes, hits of ours on the copy $h0 -> $(hits $w)"
		awk -v a="$d0" -v b="$d" 'BEGIN { exit !(b + 0 < a - 1) }' && say "the $w's bullets hurt him: $d0 -> $d ($(dc $R "combat $B" | grep -oE 'hp=[0-9]+'))" || bad "the $w's bullets did not hurt him: $d0 -> $d, $(shields)"
	done; ends "each player's bullets hurt him" ;;
water)
	water; ends "each player's water brings the shield down in both games" ;;
over)
	down; dc $R "console $B.kill" >/dev/null
	for w in host vm; do waits 40 $w "combat $B" 'dead=true' && say "dead in the $w's game" || bad "not dead in the $w's game"; waits 40 $w "stages $G" 'done\([0-9]+\)=([0-9]+,)*2000(,| )' || bad "no stage 2000 in the $w's game"; done
	dc host "console setstage $Q 820" >/dev/null
	for w in host vm; do waits 60 $w "stages $G" 'done\([0-9]+\)=([0-9]+,)*2020(,| )' || bad "no stage 2020 in the $w's game"; waits 10 $w "refinfo ${P}00A54A" 'disabled=true' && say "nothing bars the gate in the $w's game" || bad "the gate is barred in the $w's game"; done
	for w in host vm; do [ "$(dc $w "count 00000014 ${P}007BC8")" = 1 ] || bad "the $w holds $(dc $w "count 00000014 ${P}007BC8") Thirst Zappers"; done
	ends "he is dead and every gate open in both games" ;;
*) verdict VOID "targets, water, hurt or over" ;;
esac
