#!/bin/bash
# calming-perks.sh: who gets the pacify option of Intimidation and Animal Friend, and what the press does (tools/rig/plans/calming-perks.plan).
#
# The option is a perk's extra activate choice: the game's ActivateChoiceListener (+82A470, ID 2214827) asks the perk entry point Activate
# for the thing under the crosshair, past TESNPC::GetActivateText and Activate. Its conditions (Intimidation01 001D02B5): the target's level below
# the player's, aimed at down the sights, within holdupDistanceGlobal (1600), HoldupAV and HoldupImmuneAV 0.
# So each look is made twice on one and the same NPC: with the friend's level below the NPC's, then above it. The host's look is the control.
#
# Exit 0 when, above the NPC's level, the friend is offered what the host is (REPRO: NO), 1 when not (YES), 2 when the host is offered nothing (VOID).
cd "$(dirname "$0")" || exit 2
REPRO_NAME=calming-perks
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/calming-perks}}
. ./lib.sh
REPRO_YES_EXIT=1
run_cap "${REPRO_CAP:-1500}"
INTIMIDATION=001D02B5; ANIMALS=0001E67F; PISTOL=00004822; AMMO=0001F276; HOLDUP_AV=000E7726; IMMUNE_AV=002049B5
RAIDER=${RAIDER:-0002898B}; ANIMAL=${ANIMAL:-001324D8}; LOW=${LOW:-5}; HIGH=${HIGH:-60}; PLACE=${PLACE:-HardwareTown01}

con() { dc "$1" "console $2" >/dev/null; sleep 0.3; }
level() { con "$1" "player.setlevel $2"; }
av() { dc "$1" "av $2 $3" | tr -d '[:space:]'; }
held() { echo "HoldupAV $(av "$1" "$2" $HOLDUP_AV), tried $(av "$1" "$2" $IMMUNE_AV)"; }
copy_of() { rlog vm | grep -E "placed FF[0-9A-F]{6} .*as our copy of player [0-9]+'s $1" | tail -1 | grep -oE 'placed FF[0-9A-F]{6}' | cut -d' ' -f2; }
up() { local i; i=$(dc "$1" "refinfo $2"); [ "$(field "$i" 3d)" = true ] && [ "$(field "$i" dead)" != true ] && [ "$(field "$i" disabled)" != true ]; }
prompt() {   # every visible text of the rollover and of the choices' own menu
	{ rgfx_text "$1" HUDMenu root.CenterGroup_mc.RolloverWidget_mc 5 . ; menu_open "$1" MultiActivateMenu && rgfx_text "$1" MultiActivateMenu root.Menu_mc 5 .; } | awk '$1 == "true" { $1 = ""; print substr($0, 2) }' | grep '[^ ]' | sort -u | paste -sd'|' -
}
at() {   # at <who> <ref> <degrees>: set-up (console): that player 140 units from it, on the first side from which the crosshair gets it
	local who=$1 ref=$2 a i x y z
	for a in $3 $(($3 + 60)) $(($3 + 300)) $(($3 + 180)) $(($3 + 120)) $(($3 + 240)); do
		i=$(dc "$who" "refinfo $ref"); read -r x y z <<<"$(awk -v x="$(field "$i" x)" -v y="$(field "$i" y)" -v z="$(field "$i" z)" -v a="$a" 'BEGIN { t = a * 3.14159265 / 180; printf "%.1f %.1f %.1f", x + 140 * sin(t), y + 140 * cos(t), z + 4 }')"
		con "$who" "player.setpos x $x"; con "$who" "player.setpos y $y"; con "$who" "player.setpos z $z"; sleep 1
		dc "$who" "turnto $ref 300 aim" >/dev/null; sleep 0.8
		dc "$who" controls | grep -qi "pick=$ref" && return 0
	done
	return 1
}
holds() { dc "$1" 'net status' | grep -oE 'effectHolds=[^ |]+'; }
OFFER=""; RAISED=""
look() {   # look <who> <ref> <words>: down the sights at it; OFFER: what the HUD offers then
	local who=$1 ref=$2 c i t; OFFER=""
	dc "$who" "turnto $ref 300 aim" >/dev/null; sleep 0.5; dc "$who" 'pad trigger l 1 9000' >/dev/null; sleep 1.5
	for i in 1 2 3; do dc "$who" "turnto $ref 300 aim" >/dev/null; sleep 0.6; t=$(prompt "$who"); OFFER=$t; grep -qi pacify <<<"$t" && break; done
	c=$(dc "$who" controls)
	say "$who, $3: '$OFFER' ($(grep -oE 'pick=[^ |]+' <<<"$c" | head -1) $(grep -oE 'camera=[^ |]+' <<<"$c" | head -1); base text '$(dc "$who" "activatetext $ref" | tr '\n' '/' | cut -c1-90)'; $(held "$who" "$ref"))"
	[ "$4" = keep ] || { dc "$who" 'pad trigger l 0' >/dev/null; sleep 0.6; }
	grep -qi pacify <<<"$OFFER"
}
case_of() {   # case_of <name> <host's ref> <friend's ref>
	local n=$1 h=$2 v=$3 low=no high=no own=no
	at host "$h" 0 || say "$n: the host's crosshair does not get it"; at vm "$v" 180 || say "$n: the friend's crosshair does not get it"
	say "$n: host $h: $(dc host "rolls show $h" | cut -c1-170)"; say "$n: friend $v: $(dc vm "rolls show $v" | cut -c1-170)"
	look host "$h" "$n, level $HIGH" && own=yes
	[ -z "$RAISED" ] && { look vm "$v" "$n, level $LOW" && low=yes; }; [ -n "$RAISED" ] && low=-; RAISED=1
	level vm $HIGH; sleep 1; look vm "$v" "$n, level $HIGH" && high=yes
	say "$n: offered: host $own; friend at level $LOW $low, at level $HIGH $high"; echo "$n $own $low $high" >> "$REPRO_OUT/offers.txt"
	OWN=$own; HI=$high
}
press() {   # press <name> <who> <its ref> <the other game's ref>: that player takes the option; PRESSED: the highest HoldupAV in its own and in the other game
	local n=$1 w=$2 r=$3 o=$4 x i a b ma=0 mb=0 t got=""; x=$(other_game "$w"); PRESSED=""
	for i in 1 2 3 4; do look "$w" "$r" "$n, before the press ($i)" keep && { got=1; break; }; dc "$w" 'pad trigger l 0' >/dev/null; at "$w" "$r" 0; done
	[ -n "$got" ] || { dc "$w" 'pad trigger l 0' >/dev/null; say "$n: $w has no option to press"; return 1; }
	say "$n: runner before: $w says $(field "$(dc "$w" "refinfo $r")" owner), $x says $(field "$(dc "$x" "refinfo $o")" owner)"
	rmark "$w" press; rmark "$x" press; say "$n: $w's counts before: $(holds "$w")"
	for i in 1 2 3 4 5 6 7 8; do   # the press lands only while the crosshair has it: aimed anew until the perk's script has marked it as tried
		dc "$w" "turnto $r 300 aim" >/dev/null; sleep 0.3; dc "$w" 'pad button a' >/dev/null; t=$(date +%s%3N); sleep 0.4
		awk -v a="$(av "$w" "$r" $IMMUNE_AV)" 'BEGIN { exit !(a + 0 == 1) }' && break
		[ "$i" = 8 ] && { dc "$w" 'pad trigger l 0' >/dev/null; say "$n: no press of $w's landed"; return 1; }
		dc "$w" 'pad trigger l 0' >/dev/null; sleep 0.3; dc "$w" 'pad trigger l 1 9000' >/dev/null; sleep 1.2
	done
	say "$n: $w's press $i landed (the perk's script marked it)"
	for i in $(seq 1 24); do
		a=$(av "$w" "$r" $HOLDUP_AV); b=$(av "$x" "$o" $HOLDUP_AV)
		echo "$(($(date +%s%3N) - t)) $w:$a/$(av "$w" "$r" $IMMUNE_AV) $x:$b/$(av "$x" "$o" $IMMUNE_AV)" >> "$REPRO_OUT/press-$n-$w.txt"
		ma=$(awk -v p="$ma" -v q="${a:-0}" 'BEGIN { print (q + 0 > p + 0) ? q + 0 : p }'); mb=$(awk -v p="$mb" -v q="${b:-0}" 'BEGIN { print (q + 0 > p + 0) ? q + 0 : p }')
		[ $((i % 8)) = 0 ] && { dc "$w" "turnto $r 300 aim" >/dev/null; say "$n: $(($(date +%s%3N) - t)) ms: $w HoldupAV $a, $x HoldupAV $b; runner $(field "$(dc "$w" "refinfo $r")" owner)/$(field "$(dc "$x" "refinfo $o")" owner); in $x's game it fights '$(field "$(dc "$x" "combat $o")" target)'; $w's messages '$(rhud "$w")'"; }
		sleep 0.3
	done
	say "$n: $w's counts after: $(holds "$w")"; dc "$w" 'pad trigger l 0' >/dev/null; PRESSED="$ma $mb"; say "$n: pressed by $w: highest HoldupAV $ma in $w's game, $mb in $x's"; echo "$n $w $ma $mb" >> "$REPRO_OUT/presses.txt"
}

# sampler <file> <who> <ref>: till <file>.stop is there, every 0.2 s: the NPC's fight and health, HoldupAV, HoldupImmuneAV, its aggression, its runner, and that player's gun
sampler() { bash ../dcfast.sh "$2" watch "$1.stop" "combat $3" "av $3 $HOLDUP_AV" "av $3 $IMMUNE_AV" "av $3 000002BC" "refinfo $3" equipped > "$1" 2>/dev/null; }
presses() { dc "$1" 'net status' | grep -oE 'calmPresses=[0-9]+' | cut -d= -f2; }
why() {   # why <name> <who> <its ref> <the other game's ref or ->: the press with both games sampled from before it until 12 s after
	local n=$1 w=$2 r=$3 o=$4 x i f t="" got=""; x=$(other_game "$w"); f="$REPRO_OUT/why-$n"; rm -f "$f"*
	for i in 1 2 3 4; do at "$w" "$r" 0 && look "$w" "$r" "$n, before the press ($i)" keep && { got=1; break; }; dc "$w" 'pad trigger l 0' >/dev/null; done
	[ -n "$got" ] || { dc "$w" 'pad trigger l 0' >/dev/null; say "$n: $w has no option to press"; return 1; }
	local pids; sampler "$f-$w" "$w" "$r" & pids=$!   # waited for by name: a plain wait waits for the run's own time cap too
	[ "$o" = - ] || { sampler "$f-$x" "$x" "$o" & pids="$pids $!"; }
	dc "$w" 'pad trigger l 1 20000' >/dev/null; sleep 1.5; local c0; c0=$(presses "$w")
	for i in 1 2 3 4 5 6 7 8; do   # landed: the perk's script marked it, or (a failed roll takes the mark off at once) the mod counted it
		dc "$w" "turnto $r 300 aim" >/dev/null; sleep 0.3; t=$(date +%s%3N); dc "$w" 'pad button a' >/dev/null; sleep 0.5
		awk -v a="$(av "$w" "$r" $IMMUNE_AV)" 'BEGIN { exit !(a + 0 == 1) }' && break; [ "$(presses "$w")" != "$c0" ] && break
		t=""; dc "$w" 'pad trigger l 0' >/dev/null; sleep 0.3; dc "$w" 'pad trigger l 1 15000' >/dev/null; sleep 1.2
	done
	[ -n "$t" ] && sleep 12; for i in "$f-$w" "$f-$x"; do : > "$i.stop"; done; wait $pids; rm -f "$f"*.stop; dc "$w" 'pad trigger l 0' >/dev/null
	[ -n "$t" ] || { say "$n: no press of $w's landed"; return 1; }
	for i in "$f-$w" "$f-$x"; do [ -s "$i" ] && mv "$i" "$i.txt"; done; echo "$t" > "$f.press"
	rkeep host "why-$n"; rkeep vm "why-$n"
	say "$n: $w's press $i landed at $(date -d "@$((t / 1000))" +%T).$((t % 1000)); calm at the end: HoldupAV $(av "$w" "$r" $HOLDUP_AV)"
	echo "$n $(av "$w" "$r" $HOLDUP_AV)" >> "$REPRO_OUT/why.txt"
}
raiders() { dc "$1" 'actors 6000' | tr ';' '\n' | grep -i raider | grep 'dead=false off=false' | grep -oE '[0-9A-F]{8}' | grep -v '^FF'; }

need_session
: > "$REPRO_OUT/offers.txt"
for w in host vm; do on_end dc $w "pad unplug"; on_end dc $w "console set holdupPacifyChanceGlobal to 40"; done
for w in host vm; do
	dc $w focus >/dev/null; dc $w 'console coc CTEST' >/dev/null
done
sleep 5; for w in host vm; do wait_ingame $w 60 || verdict VOID "$w: the test room did not load"; done; sleep 4
for w in host vm; do
	dc $w 'god on' >/dev/null
	for c in "player.addperk $INTIMIDATION" "player.addperk $ANIMALS" "player.setav charisma 10" "player.additem $PISTOL 1" "player.additem $AMMO 100" "player.equipitem $PISTOL" "set holdupPacifyChanceGlobal to 1000"; do con $w "$c"; done
	dc $w 'draw on' >/dev/null; dc $w 'pad stick r 0.2 0 100' >/dev/null
done
[ "$1" = press ] || [ "$1" = why ] && LOW=$HIGH; level host $HIGH; level vm $LOW; sleep 4   # setlevel does not lower a level: the looks from below are the raider's alone
say "set-up (console): the test room, both perks, charisma 10, a drawn pistol, god mode, the pacify roll made certain; host level $HIGH, friend level $LOW"
say "the session's level: $(dc host 'net status' | grep -oE 'npcLevel[A-Za-z]*=[^ |]+' | paste -sd' ')"

BAD=""; ANY=""
if [ "$1" = why ]; then   # what ends the calm: the friend's press on an NPC their own game runs (the control), on one the host runs, and on one the host's game made
	: > "$REPRO_OUT/why.txt"
	dc vm "console coc $PLACE" >/dev/null; sleep 6; wait_ingame vm 60; sleep 6   # the host is in the test room still: these raiders are the friend's to run
	set -- $(raiders vm); say "$PLACE, the friend alone: $*"; [ -n "$2" ] || verdict VOID "fewer than two raiders in $PLACE"
	A=$1; B=$2; for id in "${@:2}"; do con vm "$id.disable"; done
	why own vm "$A" -; con vm "$A.disable"
	dc vm 'console coc CTEST' >/dev/null; sleep 5; wait_ingame vm 60
	dc host "console coc $PLACE" >/dev/null; sleep 6; wait_ingame host 60; sleep 4
	for id in $(raiders host); do [ "$id" = "$B" ] || con host "$id.disable"; done; con host "$B.enable"; sleep 2
	dc vm "console coc $PLACE" >/dev/null; sleep 6; wait_ingame vm 60; sleep 4; con vm "$B.enable"; sleep 2
	say "placed: runner: the host's game says $(field "$(dc host "refinfo $B")" owner), the friend's $(field "$(dc vm "refinfo $B")" owner)"
	why placed vm "$B" "$B"; con host "$B.disable"; con vm "$B.disable"
	id=$(dc host "spawnenemies $RAIDER 1 300" | grep -oE 'ids=[0-9A-F]+' | cut -d= -f2); _copied() { C=$(copy_of "$id"); [ -n "$C" ] && up vm "$C"; }
	wait_for 30 _copied && why made vm "$C" "$id"
	# the roll made to fail: nothing calmed, and the NPC is left in its fight
	dc host "remove $id" >/dev/null; sleep 2; con vm "set holdupPacifyChanceGlobal to -1000"
	id=$(dc host "spawnenemies $RAIDER 1 300" | grep -oE 'ids=[0-9A-F]+' | cut -d= -f2); wait_for 30 _copied && { why fails vm "$C" "$id"; say "fails: the friend's copy after it: $(dc vm "combat $C")"; }
	con vm "set holdupPacifyChanceGlobal to 1000"
	say "the friend's counts: $(dc vm 'net status' | grep -oE '(calmGuard|calmPresses|combatWordsKept|saidLater)=[^ |]+' | paste -sd' ')"
	rlog vm | grep -a 'CalmPress:' | sed 's/^/  /' | tail -20 | while read -r line; do say "$line"; done
	say "calm 12 s after the press (1 yes): $(paste -sd';' "$REPRO_OUT/why.txt")"
	grep -q '^fails [1-9]' "$REPRO_OUT/why.txt" && verdict YES "a press whose roll failed calmed the NPC"
	grep -q '^own 1' "$REPRO_OUT/why.txt" || verdict VOID "the control: the friend's press on an NPC of their own game did not hold either"
	grep -qE '^(placed|made) 0' "$REPRO_OUT/why.txt" && verdict YES "the friend's press holds on an NPC their game runs, and not on the host's"; verdict NO "the friend's press held"
fi
if [ "$1" = press ]; then   # the presses alone: raiders the game placed, then an animal made at runtime
	for w in host vm; do dc $w "console coc $PLACE" >/dev/null; done
	sleep 6; for w in host vm; do wait_ingame $w 60; done; sleep 6
	set -- $(dc host 'actors 6000' | tr ';' '\n' | grep -i raider | grep 'dead=false off=false' | grep -oE '[0-9A-F]{8}' | grep -v '^FF'); say "$PLACE: $*"
	[ -n "$2" ] || verdict VOID "fewer than two raiders in $PLACE"
	con host "$2.disable"; con vm "$2.disable"; at vm "$1" 0; press placed vm "$1" "$1"; rkeep host placed; rkeep vm placed
	con host "$1.disable"; con vm "$1.disable"; con host "$2.enable"; con vm "$2.enable"; sleep 3
	up host "$2" && { at host "$2" 0; press placed host "$2" "$2"; }
	rkeep host end; rkeep vm end; say "presses: $(paste -sd';' "$REPRO_OUT/presses.txt" 2>/dev/null)"
	grep -q '^placed host [1-9]' "$REPRO_OUT/presses.txt" || verdict VOID "the host's own press calmed nothing either"
	grep -q '^placed vm ' "$REPRO_OUT/presses.txt" || verdict VOID "the friend's press never landed"
	grep -q '^placed vm [1-9]' "$REPRO_OUT/presses.txt" && verdict NO "the friend's press calmed it"; verdict YES "the friend's press calmed nothing, the host's did"
fi
for k in "raider $RAIDER" "animal $ANIMAL"; do
	set -- $k; n=$1
	id=$(dc host "spawnenemies $2 1 300" | grep -oE 'ids=[0-9A-F]+' | cut -d= -f2)
	[ -n "$id" ] || { say "$n: not placed"; continue; }
	_copied() { C=$(copy_of "$id"); [ -n "$C" ] && up vm "$C"; }
	wait_for 30 _copied || { say "$n: the friend has no copy of $id"; continue; }
	con host "$id.tai"; sleep 2; say "$n: the host's $id, the friend's copy $C; its AI off for the looks (console tai)"
	case_of "$n" "$id" "$C"
	[ $OWN = yes ] && ANY=1; [ $OWN = yes ] && [ $HI = no ] && BAD="$BAD $n"
	con host "$id.tai"; press "$n" vm "$C" "$id"
	dc host "remove $id" >/dev/null; sleep 2
	id=$(dc host "spawnenemies $2 1 300" | grep -oE 'ids=[0-9A-F]+' | cut -d= -f2); wait_for 30 _copied && { at host "$id" 0; press "$n" host "$id" "$C"; }   # the control: the host's press on its own
	rkeep host "$n"; rkeep vm "$n"; dc host "remove $id" >/dev/null; sleep 3
done

# an NPC of the game's own: both games have it, one runs it
for w in host vm; do dc $w "console coc $PLACE" >/dev/null; done
sleep 6; for w in host vm; do wait_ingame $w 60; done; sleep 6
ids=$(dc host 'actors 6000' | tr ';' '\n' | grep -i "raider" | grep 'dead=false off=false' | grep -oE '[0-9A-F]{8}' | grep -v '^FF')
say "$PLACE: raiders of the game's own: $(echo $ids)"
T=""; for id in $ids; do up host "$id" && up vm "$id" && { T=$id; break; }; done
if [ -n "$T" ]; then
	for id in $ids; do [ "$id" = "$T" ] || { con host "$id.disable"; con vm "$id.disable"; }; done
	con host "$T.tai"; con vm "$T.tai"; case_of placed "$T" "$T"
	[ $OWN = yes ] && ANY=1; [ $OWN = yes ] && [ $HI = no ] && BAD="$BAD placed"
	con host "$T.tai"; con vm "$T.tai"; at vm "$T" 180; press placed vm "$T" "$T"
else say "$PLACE: no raider both games have loaded"; fi
rkeep host end; rkeep vm end
say "presses (name, who, highest HoldupAV there, in the other game): $(paste -sd';' "$REPRO_OUT/presses.txt" 2>/dev/null)"
say "offers (name, host, friend below, friend above): $(paste -sd';' "$REPRO_OUT/offers.txt")"
[ -n "$ANY" ] || verdict VOID "the host was offered nothing for its own NPC"
[ -z "$BAD" ] || verdict YES "above its level the host is offered to pacify it and the friend is not:$BAD"
verdict NO "above its level the friend is offered what the host is"
