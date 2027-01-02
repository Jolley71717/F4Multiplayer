#!/bin/bash
# settlement-while-away.sh: a settlement both players own, with the host's recruits, while both are far from it
# (tools/rig/plans/settlement-while-away.plan).
#
# Before, each game left a settlement out of the list it tells the server once its area unloaded (the log's "told to the server"
# fell). The server could then name the friend as the one who runs it, and the host's recruits were put away as the host came back.
#
# Set-up, by console, said so: both own Sanctuary; RECRUITS settlers there by WorkshopParentScript.CreateActor in the host's game; Tenpines
# Bluff and Sanctuary found on both maps; Abernathy Farm made the host's from afar. Real: the travels, by each player's own Pip-Boy map
# (by console Game.FastTravel where the pad can't work the map, said so).
# Nothing is saved.
#
# Exit 0 when all held (REPRO: NO), 1 when something did not (REPRO: YES, each one named), 2 when the scene was not reached (VOID).
cd "$(dirname "$0")" || exit 2
REPRO_NAME=settlement-while-away
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/settlement-while-away}}
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
REPRO_YES_EXIT=1
run_cap "${REPRO_CAP:-1500}"
BENCH=000250FE; FARM=0006F5C5      # Sanctuary's workbench, Abernathy Farm's
FAR=${FAR:-0009B1B1}; FAR_NAME=${FAR_NAME:-Tenpines}
RECRUITS=${RECRUITS:-3}
ROUND=12                           # s: each game looks at what its player owns every 5 s

BAD=""
bad() { BAD="$BAD [$1]"; say "FAIL: $1"; }
ok() { say "ok: $1"; }
owned() { [ "$(field "$(dc "$1" "scriptvars $2 WorkshopScript OwnedByPlayer")" OwnedByPlayer)" = true ]; }
told() { rlog "$1" | grep -oE 'our player owns, told to the server: [0-9]+' | tail -1 | grep -oE '[0-9]+$'; }   # the last count that game told
tells() { [ "$(told "$1")" = "$2" ]; }
own_it() {   # own_it <who> <bench>
	owned "$1" "$2" && return
	dc "$1" "console $2.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null
	wait_for 15 owned "$1" "$2" || verdict VOID "$2 is not $1's own"
}
runners() { field "$(dc host wsputaway)" runners; }
host_runs() {   # host_runs <when>
	[ "$(runners)" = 0 ] && { ok "$1: no friend runs a settlement"; return; }
	bad "$1: a friend runs the host's settlement (runners=$(runners))"
}
# the host's own recruits at the workbench, one a line; mine <regex>: those whose line has it
rows() { dc host "wsres people $BENCH" | tr ';' '\n' | sed 's/^ //' | grep -E '^FF' | grep 'copy=false .*deleted=false .*dead=false'; }
mine() { rows | grep -cE "${1:-.}"; }
at_least() { [ "$("${@:2}")" -ge "$1" ] 2>/dev/null; }
# the settlers that stand around the friend in their own game: all are copies, the friend has made none
theirs() { dc vm 'actors 12000' | tr ';' '\n' | sed 's/^ //' | grep -E "^FF[0-9A-F]{6} '[^']*Settler" | grep -c 'dead=false off=false'; }
unloaded() { [ "$(field "$(dc "$1" "refinfo $2")" cell)" = 00000000 ]; }
near_mark() {   # near_mark <who> <marker>: that player stands by it (the spot beside a big place can be 5500 from its marker)
	awk -v a="$(dc "$1" pos)" -v b="$(dc "$1" "refinfo $2")" 'function at(s, k) { return match(s, " " k "=[-0-9.]+") ? substr(s, RSTART + 3, RLENGTH - 3) : 1e9 }
		BEGIN { a = " " a; exit !(sqrt((at(a, "x") - at(b, "x")) ^ 2 + (at(a, "y") - at(b, "y")) ^ 2) <= 8000) }'
}
# travel <who> <marker> <name>: that player's own map takes them there. Where the pad can't work the map, this and the later travels are the
# same travel asked for by console (Game.FastTravel), said so.
MAP=1
travel() {
	dc "$1" focus >/dev/null
	if [ $MAP = 1 ]; then
		bash "$RIG/maptravel.sh" "$1" "$2" "$3" >> "$REPRO_OUT/travel.log" 2>&1 || { MAP=0; say "the map could not be worked by the pad here ($(tail -1 "$REPRO_OUT/travel.log")): this and the later travels by console (Game.FastTravel, the same travel without the map)"; }
	fi
	if [ $MAP = 0 ]; then dc "$1" "console cgf \"Game.FastTravel\" $2" >/dev/null; sleep 4; fi
	wait_ingame "$1" 60 || verdict VOID "$1 is not in play after the travel to $3"
	wait_for 30 near_mark "$1" "$2" || verdict VOID "$1 did not come to $3 ($(dc "$1" pos | cut -c1-120))"
	say "$1 is at $3"
}

need_session
for w in host vm; do dc $w 'god on' >/dev/null; done
HOME_MARK=$(dc host 'markers Sanctuary' | grep -oE "[0-9A-F]{8} 'Sanctuary[^']*'" | head -1 | cut -c1-8)
[ -n "$HOME_MARK" ] || verdict VOID "Sanctuary's map marker was not found"
say "set-up (console): Tenpines Bluff $FAR and Sanctuary $HOME_MARK found on both maps"
for w in host vm; do for m in $FAR "$HOME_MARK"; do dc $w "console $m.cf \"ObjectReference.AddToMap\" 1" >/dev/null; done; done

say "set-up (console): Sanctuary made the host's own, then the friend's"
own_it host $BENCH; wait_for 20 at_least 1 told host || verdict VOID "the host's game did not tell of its settlement"
own_it vm $BENCH; wait_for 20 at_least 1 told vm || verdict VOID "the friend's game did not tell of its settlement"
H=$(told host); V=$(told vm)
[ "$(runners)" = 0 ] || verdict VOID "a friend runs a settlement already"

unloaded host $FARM || verdict VOID "Abernathy Farm is loaded, so it is not far"
say "set-up (console): Abernathy Farm, far off and never loaded in this game, made the host's own"
own_it host $FARM; H=$((H + 1))
if wait_for 20 tells host $H; then ok "a settlement won from afar is told: $H"; else bad "a settlement won from afar: the host's game tells $(told host), not $H"; fi
H=$(told host)

say "set-up (console): $RECRUITS recruits come to the host's Sanctuary"
n=$(mine)
for i in $(seq 1 "$RECRUITS"); do dc host "console cqf WorkshopParent \"WorkshopParentScript.CreateActor\" $BENCH" >/dev/null; sleep 3; done
wait_for 30 at_least $((n + RECRUITS)) mine || verdict VOID "the host's game has $(mine) recruits, not $((n + RECRUITS))"
N=$(mine 'disabled=false'); rows > "$REPRO_OUT/recruits-before.txt"
wait_for 60 at_least "$RECRUITS" theirs || verdict VOID "the friend sees $(theirs) settlers, not $RECRUITS, before anybody left"
say "before: $N of the host's recruits stand in the host's game, the friend sees $(theirs)"

travel host $FAR "$FAR_NAME"
sleep $ROUND
travel vm $FAR "$FAR_NAME"
sleep $ROUND
for w in host vm; do unloaded $w $BENCH || verdict VOID "Sanctuary is still loaded in $w's game ($(dc $w "refinfo $BENCH" | cut -c1-120))"; done
if tells host "$H"; then ok "away, the host's game still tells $H"; else bad "away, the host's game tells $(told host) settlements, not $H"; fi
if tells vm "$V"; then ok "away, the friend's game still tells $V"; else bad "away, the friend's game tells $(told vm) settlements, not $V"; fi
host_runs "both away"

travel vm "$HOME_MARK" Sanctuary
sleep $ROUND
host_runs "the friend back first"
travel host "$HOME_MARK" Sanctuary
sleep $ROUND
host_runs "both back"
rows > "$REPRO_OUT/recruits-after.txt"
if wait_for 30 at_least "$N" mine 'disabled=false'; then ok "all $N recruits stand in the host's game"; else bad "$(mine 'disabled=false') of the host's $N recruits stand in the host's game, $(mine 'disabled=true') are put away"; fi
if wait_for 60 at_least "$RECRUITS" theirs; then ok "the friend sees $(theirs) settlers"; else bad "the friend sees $(theirs) settlers, not $RECRUITS"; fi
if tells host "$H" && tells vm "$V"; then ok "back, both tell what they told before"; else bad "back, the host's game tells $(told host) ($H before), the friend's $(told vm) ($V before)"; fi

[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "the settlement stayed the host's while both were away, and its $N recruits stand in both games"
