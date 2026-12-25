#!/bin/bash
# overboss-fight.sh targets|hurt|over: the rest of Overboss Colter's fight (gauntlet-fight.plan, issue 1257), read in whichever game runs him.
# CLAIM    targets: he goes for each of the two players. hurt: with the shield down each player's bullets hurt him. over: he dies in both games, and
#          once the way out is opened every gate is open in both.
# SCENE    Both players in the arena, the fight on, both with a Thirst Zapper. Set-up by the console, said so: in hurt the shield is put down in the
#          game that runs him by the quest script's own function (that the water does it is the plan's step shield), in over the last blow and Gage's opening.
# REPRO: NO all of that held (exit 0). YES something did not (exit 1). VOID nobody runs him (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 480; BAD=""; P=${P:-04}; B=${P}00A52F; G=${P}00A549; Q=${P}000801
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
	down; sleep 2; say "$(shields)"; dc $C "av $B ${P}00A469" | grep -qE "^(1|0\.[0-9]*[1-9])" || bad "the shield did not come down in the $C's game, which has only a copy"
	for w in host vm; do for c in "player.additem 00004822 1" "player.additem 0001F276 200" "player.equipitem 00004822"; do dc $w "console $c" >/dev/null; done; dc $w "draw on" >/dev/null; done; sleep 4
	for w in host vm; do d0=$(damage); d=$d0; n=0
		for i in $(seq 1 30); do [ $((i % 4)) = 1 ] && down
			shoot $w; n=$i; sleep 1; d=$(damage); awk -v a="$d0" -v b="$d" 'BEGIN { exit !(b + 0 < a - 1) }' && break; done
		awk -v a="$d0" -v b="$d" 'BEGIN { exit !(b + 0 < a - 1) }' && say "the $w's bullets hurt him after $n shot(s): $d0 -> $d ($(dc $R "combat $B" | grep -oE 'hp=[0-9]+'))" || bad "the $w's bullets did not hurt him: $d0 -> $d, $(shields)"
	done; ends "each player's bullets hurt him" ;;
over)
	down; dc $R "console $B.kill" >/dev/null
	for w in host vm; do waits 40 $w "combat $B" 'dead=true' && say "dead in the $w's game" || bad "not dead in the $w's game"; waits 40 $w "stages $G" 'done\([0-9]+\)=([0-9]+,)*2000(,| )' || bad "no stage 2000 in the $w's game"; done
	dc host "console setstage $Q 820" >/dev/null
	for w in host vm; do waits 60 $w "stages $G" 'done\([0-9]+\)=([0-9]+,)*2020(,| )' || bad "no stage 2020 in the $w's game"; waits 10 $w "refinfo ${P}00A54A" 'disabled=true' && say "nothing bars the gate in the $w's game" || bad "the gate is barred in the $w's game"; done
	for w in host vm; do [ "$(dc $w "count 00000014 ${P}007BC8")" = 1 ] || bad "the $w holds $(dc $w "count 00000014 ${P}007BC8") Thirst Zappers"; done
	ends "he is dead and every gate open in both games" ;;
*) verdict VOID "targets, hurt or over" ;;
esac
