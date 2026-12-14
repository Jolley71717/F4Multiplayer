#!/bin/bash
# loot-rolls.sh: the same chest and the same body start with the same leveled loot in both games (GitHub #718, a player report:
# "same mods and load order, different items in the same bodies and containers"). Each game rolled a holder's leveled items (LVLI)
# with its own dice at its own player's level; from 0.27.0 a plugin's holder is rolled with the session's (ItemRollHook).
# Set-up: both games joined in one place (rig.sh join [cell]). For each plugin container within RADIUS of the host (up to CHESTS) and
# each plugin NPC there (up to BODIES), BOTH games make the holder's roll again with the console's `<ref>.resetinventory`, said so:
# it stands in for a respawn (it runs the engine's own reset, the path a cell's respawn takes), so the two games roll the same holder
# within seconds of each other. Then each game's copy is read (`count`, which makes the inventory as opening it would, then
# `contents`) and the two are compared, stack for stack. With KILL=1 each body is then killed in the host's game (console kill, said
# so; the death reaches the VM's game as any kill does) and its death items compared too.
# Per-player loot is played as the host's rules have it (`rules set perPlayerLoot on|off` on the host first to try the other).
# REPRO: YES when any holder's two copies differ; NO when every holder judged (one that holds something in either game) is the same.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 1800
RADIUS=${RADIUS:-2500}; CHESTS=${CHESTS:-8}; BODIES=${BODIES:-3}; KILL=${KILL:-0}   # BODY_LIST="<ref> ...": those NPCs, not the nearest
need_session
declare -A LOC
for w in host vm; do LOC[$w]=$(dc $w status | grep -oE "location=[0-9A-F]+ '[^']*'"); done
[ "${LOC[host]}" = "${LOC[vm]}" ] || verdict VOID "the games are not in one place (host ${LOC[host]}, vm ${LOC[vm]})"
hs=$(dc host 'net status'); vs=$(dc vm 'net status')
say "loot-rolls: at ${LOC[host]}; perPlayerLoot=$(field "$(dc host rules)" perPlayerLoot); host itemRolls=$(field "$hs" itemRolls) epoch=$(field "$hs" itemEpoch) | vm itemRolls=$(field "$vs" itemRolls) epoch=$(field "$vs" itemEpoch); out $REPRO_OUT"
say "lootSent before: host $(field "$hs" lootSent) vm $(field "$vs" lootSent)"
rmark host; rmark vm

# _items <who> <ref>: that game's copy's stacks, sorted, one line ("" when it holds nothing; "?" when it can't be read)
_items() {
	local r; dc "$1" "count $2 0000000F" >/dev/null; r=$(dc "$1" "contents $2")
	case "$r" in *error*|*"no inventory"*|"") echo "?"; return ;; esac
	sed -E 's/^[0-9A-F]{8}://; s/\([0-9]+ stacks\)//; s/ empty$//' <<<"$r" | tr ' ' '\n' | grep -E '^[0-9A-F]{8}x' | sort | paste -sd' ' -
}
SAME=0; DIFFER=0; EMPTY=0; UNREAD=0; RESULTS=""
# _judge <kind> <ref> <name>: both games' copies read and compared
_judge() {
	local h v
	h=$(_items host "$2"); v=$(_items vm "$2")
	if [ "$h" = "?" ] || [ "$v" = "?" ]; then UNREAD=$((UNREAD + 1)); say "$1 $2 '$3': not read (host '$h' vm '$v')"; RESULTS="$RESULTS $2:unread"; return; fi
	if [ -z "$h" ] && [ -z "$v" ]; then EMPTY=$((EMPTY + 1)); say "$1 $2 '$3': empty in both (no leveled items: not judged)"; RESULTS="$RESULTS $2:empty"; return; fi
	if [ "$h" = "$v" ]; then SAME=$((SAME + 1)); say "$1 $2 '$3': SAME in both: $h"; RESULTS="$RESULTS $2:same"
	else DIFFER=$((DIFFER + 1)); say "$1 $2 '$3': DIFFER: host [$h] | vm [$v]"; RESULTS="$RESULTS $2:DIFFER"; fi
}
_reset() {  # both games roll the holder again (console resetinventory, said above), the host's first, then the VM's
	dc host "console $1.resetinventory" >/dev/null; dc vm "console $1.resetinventory" >/dev/null; sleep 1.5
}
_plugin_ref() { [[ $1 =~ ^[0-9A-F]{8}$ ]] && [ "${1:0:2}" != FF ] && [ "$1" != 00000014 ]; }

n=0
while IFS='|' read -r c name; do
	[ -n "$c" ] || continue; [ $n -ge "$CHESTS" ] && break
	_plugin_ref "$c" || continue
	case "$name" in *Workshop*|*Rack*|*Display*|*Mannequin*) continue ;; esac
	[ "$(field "$(dc vm "refinfo $c")" deleted)" = false ] || { say "chest $c '$name': not in the VM's game: left out"; continue; }
	n=$((n + 1)); _reset "$c"; _judge chest "$c" "$name"
done < <(dc host "refs 31 $RADIUS" | tr ';' '\n' | grep -oE "[0-9A-F]{8} base=[0-9A-F]+ '[^']*'" | sed -E "s/ base=[0-9A-F]+ '/|/; s/'$//")

n=0; BODY_REFS=""
while IFS='|' read -r a name; do
	[ -n "$a" ] || continue; [ $n -ge "$BODIES" ] && break
	_plugin_ref "$a" || continue
	[ "$(field "$(dc vm "refinfo $a")" deleted)" = false ] || continue
	n=$((n + 1)); BODY_REFS="$BODY_REFS $a"; _reset "$a"; _judge body "$a" "$name"
done < <(if [ -n "${BODY_LIST:-}" ]; then for a in $BODY_LIST; do echo "$a|"; done; else dc host "refs 45 $RADIUS" | tr ';' '\n' | grep -oE "[0-9A-F]{8} base=[0-9A-F]+ '[^']*'" | sed -E "s/ base=[0-9A-F]+ '/|/; s/'$//"; fi)
[ -n "$BODY_REFS" ] || say "no plugin NPC within $RADIUS of the host: no body judged"

# _added <before> <after>: the stacks the death added (each item's count after less before, where it rose), sorted
_added() { join -a2 -e0 -o 2.1,1.2,2.2 <(tr ' ' '\n' <<<"$1" | grep x | sed 's/x/ /' | sort) <(tr ' ' '\n' <<<"$2" | grep x | sed 's/x/ /' | sort) | awk '$3 > $2 { print $1 "x" ($3 - $2) }' | paste -sd' ' -; }
# _gone <before> <after>: what left the body as it died (a weapon dropped to the ground in that game), sorted
_gone() { _added "$2" "$1"; }
if [ "$KILL" = 1 ]; then
	# Judged: the death items (the stacks the death added in each game). What left the body as it died (its weapon, dropped to
	# the ground in the killing game) is said, not judged: that is the death's sync, not its roll.
	for a in $BODY_REFS; do
		hb=$(_items host "$a"); vb=$(_items vm "$a")
		say "killing $a in the host's game (console kill, said so)"; dc host "console $a.kill" >/dev/null; sleep 6
		ha=$(_items host "$a"); va=$(_items vm "$a")
		hd=$(_added "$hb" "$ha"); vd=$(_added "$vb" "$va")
		say "dead body $a: left the body as it died: host [$(_gone "$hb" "$ha")] vm [$(_gone "$vb" "$va")]"
		if [ "$ha" = "?" ] || [ "$va" = "?" ]; then UNREAD=$((UNREAD + 1)); say "dead body $a: not read"; RESULTS="$RESULTS $a(dead):unread"
		elif [ -z "$hd" ] && [ -z "$vd" ]; then EMPTY=$((EMPTY + 1)); say "dead body $a: no death items in either game (not judged)"; RESULTS="$RESULTS $a(dead):none"
		elif [ "$hd" = "$vd" ]; then SAME=$((SAME + 1)); say "dead body $a: death items SAME in both: $hd"; RESULTS="$RESULTS $a(dead):same"
		else DIFFER=$((DIFFER + 1)); say "dead body $a: death items DIFFER: host [$hd] | vm [$vd]"; RESULTS="$RESULTS $a(dead):DIFFER"; fi
	done
fi

hs=$(dc host 'net status'); vs=$(dc vm 'net status')
say "lootSent after: host $(field "$hs" lootSent) vm $(field "$vs" lootSent); host $(grep -oE 'itemRollsSeeded=[0-9]+ itemDraws=[0-9]+ itemLists=[0-9]+ itemLevels=[0-9]+' <<<"$hs") | vm $(grep -oE 'itemRollsSeeded=[0-9]+ itemDraws=[0-9]+ itemLists=[0-9]+ itemLevels=[0-9]+' <<<"$vs")"
for w in host vm; do rsince $w | grep -E 'ItemRollHook' | tail -6 | while read -r l; do say "$w's log: ${l:0:220}"; done; done
rkeep host loot-rolls; rkeep vm loot-rolls
say "holders:$RESULTS"
JUDGED=$((SAME + DIFFER))
[ $JUDGED -gt 0 ] || verdict VOID "no holder held anything in either game ($EMPTY empty, $UNREAD unread)"
[ $DIFFER -gt 0 ] && verdict YES "$DIFFER of $JUDGED holders started with different loot in the two games ($SAME the same)"
verdict NO "all $JUDGED holders started with the same loot in both games ($EMPTY empty, $UNREAD unread)"
