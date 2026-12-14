#!/bin/bash
# death-drop.sh: a killed NPC's weapon is in the same place in both games, and in only one (GitHub #720, found by loot-rolls.sh:
# a Diamond City guard killed with the console's kill dropped its weapon out of the body in the killing game, while the other
# game's body still held it; each player could take one).
# Set-up: both games joined in one place (rig.sh join [cell]). For each plugin NPC within RADIUS of the host (up to BODIES, or
# BODY_LIST="<ref> ..."), alive in both games: each game's copy is read (`count` then `contents`) with the weapons lying within
# NEAR of it, then it is killed with the console's `<ref>.kill` (said so) in the game KILLER names:
#   runner  the game that runs it (`mirror`: owned=true), the way a real kill lands (a friend's hits go to the runner's game)
#   host | vm  that game, whoever runs it (a kill in a game that doesn't run it is the loot-rolls case: the session drops it)
# With COMBAT=1 it is first put in combat with the killing game's player (console `startcombat player`, said so), so its weapon is
# out as it dies. 7 s later both copies are read again: what left each body, the weapons newly on the ground near each, and
# whether each game has it dead.
# REPRO: YES when, for any NPC, a weapon left its body in one game but not the other, or lies newly on the ground in one game
# only, or the two bodies hold different things after the death; NO when every NPC killed ends the same in both.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 1800
RADIUS=${RADIUS:-3000}; BODIES=${BODIES:-4}; KILLER=${KILLER:-runner}; COMBAT=${COMBAT:-0}; NEAR=${NEAR:-700}; NAME=${NAME:-}; RESET=${RESET:-1}
need_session
declare -A LOC
for w in host vm; do LOC[$w]=$(dc $w status | grep -oE "location=[0-9A-F]+ '[^']*'"); done
[ "${LOC[host]}" = "${LOC[vm]}" ] || verdict VOID "the games are not in one place (host ${LOC[host]}, vm ${LOC[vm]})"
hs=$(dc host 'net status'); vs=$(dc vm 'net status')
say "death-drop: at ${LOC[host]}; killer=$KILLER combat=$COMBAT reset=$RESET (each NPC rolled again in both games first: console resetinventory, said so); host deathDrops=$(field "$hs" deathDrops) vm deathDrops=$(field "$vs" deathDrops); out $REPRO_OUT"
rmark host; rmark vm

# _items <who> <ref>: that game's copy's stacks, sorted, one line ("" when it holds nothing; "?" when it can't be read)
_items() {
	local r; dc "$1" "count $2 0000000F" >/dev/null; r=$(dc "$1" "contents $2")
	case "$r" in *error*|*"no inventory"*|"") echo "?"; return ;; esac
	sed -E 's/^[0-9A-F]{8}://; s/\([0-9]+ stacks\)//; s/ empty$//' <<<"$r" | tr ' ' '\n' | grep -E '^[0-9A-F]{8}x' | sort | paste -sd' ' -
}
# _added <before> <after>: the stacks that rose (each item's count after less before), sorted; _gone: those that fell
_added() { join -a2 -e0 -o 2.1,1.2,2.2 <(tr ' ' '\n' <<<"$1" | grep x | sed 's/x/ /' | sort) <(tr ' ' '\n' <<<"$2" | grep x | sed 's/x/ /' | sort) | awk '$3 > $2 { print $1 "x" ($3 - $2) }' | paste -sd' ' -; }
_gone() { _added "$2" "$1"; }
declare -A ITYPE
_type() { [ -n "${ITYPE[$1]}" ] || ITYPE[$1]=$(field "$(dc vm "edid $1")" type); echo "${ITYPE[$1]}"; }
# _weapons <stacks>: the weapons (form type 43) among them
_weapons() { local s; for s in $1; do [ "$(_type "${s%x*}")" = 43 ] && echo -n "$s "; done; }
# _ground <who> <x> <y>: the weapon references lying within NEAR of (x, y) in that game, "<ref>:<base>" sorted
_ground() {
	dc "$1" "refs 43 8000" | tr ';' '\n' | grep -oE "[0-9A-F]{8} base=[0-9A-F]{8} .* at [-0-9]+ [-0-9]+" \
		| awk -v x="$2" -v y="$3" -v r="$NEAR" '{ n = split($0, f, " "); dx = f[n-1] - x; dy = f[n] - y; if (dx*dx + dy*dy <= r*r) { sub("base=", "", f[2]); print f[1] ":" f[2] } }' | sort | paste -sd' ' -
}
_new() { comm -13 <(tr ' ' '\n' <<<"$1" | grep . | sort) <(tr ' ' '\n' <<<"$2" | grep . | sort) | paste -sd' ' -; }
# _px <refinfo> <x|y>: where its 3D is drawn (a corpse falls away from its reference's place), else its place
_px() { local v; v=$(field "$1" "3d$2"); [ -n "$v" ] && echo "${v%.*}" || { v=$(field "$1" "$2"); echo "${v%.*}"; }; }
_plugin_ref() { [[ $1 =~ ^[0-9A-F]{8}$ ]] && [ "${1:0:2}" != FF ] && [ "$1" != 00000014 ]; }
_runner() { [ "$(field "$(dc host "mirror $1")" owned)" = true ] && { echo host; return; }; [ "$(field "$(dc vm "mirror $1")" owned)" = true ] && { echo vm; return; }; echo none; }

SAME=0; DIFFER=0; UNREAD=0; SKIPPED=0; RESULTS=""; n=0
while IFS='|' read -r a name; do
	[ -n "$a" ] || continue; [ $n -ge "$BODIES" ] && break
	_plugin_ref "$a" || continue
	hi=$(dc host "refinfo $a"); vi=$(dc vm "refinfo $a")
	[ "$(field "$vi" deleted)" = false ] || { say "$a '$name': not in the VM's game: left out"; continue; }
	[ "$(field "$hi" dead)" = false ] && [ "$(field "$vi" dead)" = false ] || { say "$a '$name': dead in a game already (host $(field "$hi" dead), vm $(field "$vi" dead)): left out"; continue; }
	runner=$(_runner "$a")
	case "$KILLER" in runner) killer=$runner ;; *) killer=$KILLER ;; esac
	[ "$killer" = none ] && { SKIPPED=$((SKIPPED + 1)); say "$a '$name': no game runs it: left out"; continue; }
	n=$((n + 1))
	if [ "$COMBAT" = 1 ]; then say "$a: put in combat with the $killer's player (console startcombat, said so)"; dc $killer "console $a.startcombat player" >/dev/null; sleep 5; fi
	if [ "$RESET" = 1 ]; then dc host "console $a.resetinventory" >/dev/null; dc vm "console $a.resetinventory" >/dev/null; sleep 1.5; fi   # both roll it again (said: loot-rolls.sh), so the two start the same
	hb=$(_items host "$a"); vb=$(_items vm "$a")
	hx=$(_px "$hi" x); hy=$(_px "$hi" y); vx=$(_px "$vi" x); vy=$(_px "$vi" y)
	hg0=$(_ground host "$hx" "$hy"); vg0=$(_ground vm "$vx" "$vy")
	say "$a '$name': runner=$runner; killing it in the $killer's game (console kill, said so)"
	dc $killer "console $a.kill" >/dev/null; sleep 7
	hi=$(dc host "refinfo $a"); vi=$(dc vm "refinfo $a")
	ha=$(_items host "$a"); va=$(_items vm "$a")
	hg1=$(_ground host "$(_px "$hi" x)" "$(_px "$hi" y)"); vg1=$(_ground vm "$(_px "$vi" x)" "$(_px "$vi" y)")
	hgone=$(_gone "$hb" "$ha"); vgone=$(_gone "$vb" "$va"); hnew=$(_new "$hg0" "$hg1"); vnew=$(_new "$vg0" "$vg1")
	say "$a: dead: host $(field "$hi" dead) vm $(field "$vi" dead); left the body: host [$hgone] vm [$vgone]; weapons new on the ground near it: host [$hnew] vm [$vnew]"
	if [ "$ha" = "?" ] || [ "$va" = "?" ]; then UNREAD=$((UNREAD + 1)); RESULTS="$RESULTS $a:unread"; continue; fi
	hw=$(_weapons "$hgone"); vw=$(_weapons "$vgone"); why=""
	[ "$hw" != "$vw" ] && why="$why a weapon left the body in one game only (host [$hw] vm [$vw]);"
	[ -n "$hnew" ] && [ -z "$vnew" ] && why="$why a weapon lies on the ground in the host's game only;"
	[ -z "$hnew" ] && [ -n "$vnew" ] && why="$why a weapon lies on the ground in the VM's game only;"
	[ "$hb" = "$vb" ] && [ "$ha" != "$va" ] && why="$why the bodies held the same before and differ after: host [$ha] | vm [$va];"
	[ "$hb" != "$vb" ] && say "$a: the two copies held different things before the death (each game's own roll): not compared whole"
	if [ -n "$why" ]; then DIFFER=$((DIFFER + 1)); say "$a: DIFFER:$why"; RESULTS="$RESULTS $a($killer):DIFFER"
	else SAME=$((SAME + 1)); say "$a: SAME in both: [$ha]${hnew:+; on the ground in both}"; RESULTS="$RESULTS $a($killer):same"; fi
done < <(if [ -n "${BODY_LIST:-}" ]; then for a in $BODY_LIST; do echo "$a|"; done; else dc host "refs 45 $RADIUS $NAME" | tr ';' '\n' | grep -oE "[0-9A-F]{8} base=[0-9A-F]+ '[^']*'" | sed -E "s/ base=[0-9A-F]+ '/|/; s/'$//"; fi)

hs=$(dc host 'net status'); vs=$(dc vm 'net status')
say "after: host deathDrops=$(field "$hs" deathDrops) vm deathDrops=$(field "$vs" deathDrops)"
for w in host vm; do rsince $w | grep -E 'DeathDrop|WorldSync: (killed|.* lives after all)|death of .* dropped' | tail -12 | while read -r l; do say "$w's log: ${l:0:240}"; done; done
rkeep host death-drop; rkeep vm death-drop
say "bodies:$RESULTS"
JUDGED=$((SAME + DIFFER))
[ $JUDGED -gt 0 ] || verdict VOID "no NPC was killed and read in both games ($UNREAD unread, $SKIPPED run by nobody)"
[ $DIFFER -gt 0 ] && verdict YES "$DIFFER of $JUDGED killed NPCs ended differently in the two games ($SAME the same)"
verdict NO "all $JUDGED killed NPCs ended the same in both games ($UNREAD unread)"
