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
OFFER=""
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
	level vm $LOW; sleep 1; look vm "$v" "$n, level $LOW" && low=yes
	level vm $HIGH; sleep 1; look vm "$v" "$n, level $HIGH" && high=yes
	say "$n: offered: host $own; friend at level $LOW $low, at level $HIGH $high"; echo "$n $own $low $high" >> "$REPRO_OUT/offers.txt"
	OWN=$own; HI=$high
}
press() {   # press <name> <host's ref> <friend's ref>: the friend takes the option on its copy
	local i
	look vm "$3" "$1, before the press" keep || { dc vm 'pad trigger l 0' >/dev/null; say "$1: no option to press"; return 1; }
	say "$1: owner before: host says $(field "$(dc host "refinfo $2")" owner), friend says $(field "$(dc vm "refinfo $3")" owner)"
	dc vm 'pad button a' >/dev/null
	for i in 1 2 4 6 10; do sleep 2; say "$1: after the press: friend's $(held vm "$3"), owner $(field "$(dc vm "refinfo $3")" owner) | host's $(held host "$2"), owner $(field "$(dc host "refinfo $2")" owner), $(dc host "combat $2" | grep -oE 'target=[^ ]+')"; done
	dc vm 'pad trigger l 0' >/dev/null
}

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
level host $HIGH; level vm $LOW; sleep 4
say "set-up (console): the test room, both perks, charisma 10, a drawn pistol, god mode, the pacify roll made certain; host level $HIGH, friend level $LOW"
say "the session's level: $(dc host 'net status' | grep -oE 'npcLevel[A-Za-z]*=[^ |]+' | paste -sd' ')"

BAD=""; ANY=""
for k in "raider $RAIDER" "animal $ANIMAL"; do
	set -- $k; n=$1
	id=$(dc host "spawnenemies $2 1 300" | grep -oE 'ids=[0-9A-F]+' | cut -d= -f2)
	[ -n "$id" ] || { say "$n: not placed"; continue; }
	_copied() { C=$(copy_of "$id"); [ -n "$C" ] && up vm "$C"; }
	wait_for 30 _copied || { say "$n: the friend has no copy of $id"; continue; }
	con host "$id.tai"; sleep 2; say "$n: the host's $id, the friend's copy $C; its AI off for the looks (console tai)"
	level vm $LOW; case_of "$n" "$id" "$C"
	[ $OWN = yes ] && ANY=1; [ $OWN = yes ] && [ $HI = no ] && BAD="$BAD $n"
	con host "$id.tai"; press "$n" "$id" "$C"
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
	con host "$T.tai"; con vm "$T.tai"; level vm $LOW; case_of placed "$T" "$T"
	[ $OWN = yes ] && ANY=1; [ $OWN = yes ] && [ $HI = no ] && BAD="$BAD placed"
	con host "$T.tai"; con vm "$T.tai"; press placed "$T" "$T"
else say "$PLACE: no raider both games have loaded"; fi
rkeep host end; rkeep vm end
say "offers (name, host, friend below, friend above): $(paste -sd';' "$REPRO_OUT/offers.txt")"
[ -n "$ANY" ] || verdict VOID "the host was offered nothing for its own NPC"
[ -z "$BAD" ] || verdict YES "above its level the host is offered to pacify it and the friend is not:$BAD"
verdict NO "above its level the friend is offered what the host is"
