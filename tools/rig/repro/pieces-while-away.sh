#!/bin/bash
# pieces-while-away.sh: a settlement both players own, with what both built there, while both are far from it
# (tools/rig/plans/pieces-while-away.plan, which says what is set up and what is real).
#
# Exit 0 when every piece stood in both games each time (REPRO: NO), 1 when one did not (REPRO: YES), 2 when the scene was not reached (VOID).
cd "$(dirname "$0")" || exit 2
REPRO_NAME=pieces-while-away
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/pieces-while-away}}
. ./lib.sh
REPRO_YES_EXIT=1
run_cap "${REPRO_CAP:-2100}"
BENCH=000250FE; ARMOR=001A0CAD     # Sanctuary's workbench, and an armor workbench of its own
FAR=${FAR:-0009B1B1}; FAR_NAME=${FAR_NAME:-Tenpines}
KINDS=(00118F57 0009F42A)          # a bed and a box
TRIPS=${TRIPS:-3}
ROUND=12                           # s: each game looks at what its player owns every 5 s

BAD=""
bad() { BAD="$BAD [$1]"; say "FAIL: $1"; }
ok() { say "ok: $1"; }
owned() { [ "$(field "$(dc "$1" "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)" = true ]; }
told() { rlog "$1" | grep -oE 'our player owns, told to the server: [0-9]+' | tail -1 | grep -oE '[0-9]+$'; }
tells_some() { [ "$(told "$1")" -ge 1 ] 2>/dev/null; }
own_it() { owned "$1" || dc "$1" "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; wait_for 15 owned "$1" || verdict VOID "Sanctuary is not $1's own"; wait_for 20 tells_some "$1" || verdict VOID "$1's game did not tell of its settlement"; }
unloaded() { [ "$(field "$(dc "$1" "refinfo $BENCH")" cell)" = 00000000 ]; }
server() { rlog host | grep -E 'server: .*(runs the settlement of workbench|settlements are run by|are out of the session)' | sed 's/^.*server: /server: /'; }
near_mark() {   # near_mark <who> <marker>: that player stands by it (the spot beside a big place can be 5500 from its marker)
	awk -v a="$(dc "$1" pos)" -v b="$(dc "$1" "refinfo $2")" 'function at(s, k) { return match(s, " " k "=[-0-9.]+") ? substr(s, RSTART + 3, RLENGTH - 3) : 1e9 }
		BEGIN { a = " " a; exit !(sqrt((at(a, "x") - at(b, "x")) ^ 2 + (at(a, "y") - at(b, "y")) ^ 2) <= 8000) }'
}
travel() {   # travel <who> <marker> <name>
	dc "$1" "console cgf \"Game.FastTravel\" $2" >/dev/null; sleep 4; wait_ingame "$1" 60 || verdict VOID "$1 is not in play after the travel to $3"
	wait_for 30 near_mark "$1" "$2" || verdict VOID "$1 did not come to $3 ($(dc "$1" pos | cut -c1-120))"; say "$1 is at $3"
}

# ---- the controller ----
# Workshop mode is worked by the controller alone, in both games: each key and mouse move that lib.sh's helpers send goes out as the pad's.
eval "$(declare -f dc | sed '1s/^dc /_plain_dc /')"
PAD=""
dc() {
	local who=$1 k ms b="" x=0 y=0 dx dy; shift
	if [ -n "$PAD" ] && [[ $* == "key "* ]]; then
		read -r _ k ms <<<"$*"
		case $k in "$VK_E" | "$VK_ENTER") b=a ;; "$VK_R") b=x ;; "$VK_TAB") b=b ;; "$VK_UP") b=up ;; "$VK_DOWN") b=down ;; "$VK_LEFT") b=left ;; "$VK_RIGHT") b=right ;; esac
		[ -n "$b" ] || { echo "error: no pad button for key $k"; return 1; }
		_plain_dc "$who" "pad button $b ${ms:-80}"; return
	fi
	if [ -n "$PAD" ] && [[ $* == "mouse "* ]]; then
		read -r _ dx dy <<<"$*"; ms=250
		[ "$dx" -eq 0 ] || { [ "$dx" -gt 0 ] && x=0.5 || x=-0.5; }
		[ "$dy" -eq 0 ] || { [ "$dy" -gt 0 ] && y=-0.4 || y=0.4; ms=130; [ "${dy#-}" -lt 1000 ] || ms=1500; }
		_plain_dc "$who" "pad stick r $x $y $ms"; sleep 0.3; return
	fi
	_plain_dc "$who" "$@"
}
# menu_build <who> <x y> <menu path,...>: that player puts one piece down from the build menu. PUT
menu_build() {
	local who=$1 g; PAD=1; dc "$who" focus >/dev/null; dc "$who" 'pad stick l 0 0 200' >/dev/null; sleep 1   # (a pad's first press only wakes it)
	_ws_in "$who" || ws_enter_real "$who" $BENCH || verdict VOID "$who's E opened no workshop mode ($ENTER_SAID)"
	# shellcheck disable=SC2086
	rwalk "$who" $2 60; ws_top "$who" || verdict VOID "$who's build menu did not come to its top ($(ws_path "$who"))"
	# shellcheck disable=SC2046
	ws_nav "$who" $(tr ',' ' ' <<<"$3") || verdict VOID "$who's build menu: $WS_NAV"
	g=$(field "$(ws_state "$who")" held); [ -n "$g" ] && [ "$g" != 00000000 ] || verdict VOID "$who's build menu gave no piece ($WS_NAV)"
	ws_green "$who" || verdict VOID "$who's piece $g never could be put down"
	rkey "$who" $VK_ENTER; sleep 1.5
	[ "$(field "$(ws_state "$who")" held)" != "$g" ] && [ "$(field "$(dc "$who" "refinfo $g")" deleted)" = false ] || verdict VOID "$who's piece $g was not put down"
	PUT=$g; ws_leave "$who" || verdict VOID "$who did not get out of workshop mode"; say "$who put $PUT down from the build menu with the controller ($3; left $WS_LEFT)"; PAD=""; sleep 2
}
declare -A KIND   # how each of the host's pieces was made, by its ref

# ---- the pieces ----
_has3d() { [ "$(field "$(dc "$1" "refinfo $2")" 3d)" = true ]; }
_finish() { dc "$1" "wsfinish $2 $BENCH" | grep -q '^finished'; }
build() {   # build <who> <n> <x> <y> <z>: PUT, one piece of theirs, finished
	PUT=$(dc "$1" "wsreport place ${KINDS[$(($2 % ${#KINDS[@]}))]} $BENCH quiet" | grep -oE 'placed [0-9A-F]{8}' | cut -d' ' -f2); [ -n "$PUT" ] || verdict VOID "$1's piece $2 was not made"
	dc "$1" "setpos $PUT $3 $4 $5" >/dev/null; wait_for 15 _has3d "$1" "$PUT"
	wait_for 15 _finish "$1" "$PUT" || verdict VOID "$1's piece $PUT was not finished"
}
stands() { [[ $(dc "$1" "refinfo $2") == *"3d=true deleted=false disabled=false"* ]]; }
copy_of() { dc vm 'wspower copies' | tr ';' '\n' | grep -E "=[0-9]+:$1( |$)" | grep -oE '[0-9A-F]{8}' | head -1; }   # the friend's copy of that piece of the host's
host_piece() { dc vm 'wspower copies' | tr ';' '\n' | grep -E "^ *$1( |=)" | grep -oE '[0-9A-F]{8} *$' | head -1; }      # the host's piece that the friend's own became
friend_has() { local c; c=$(copy_of "$1"); [ -n "$c" ] && stands vm "$c"; }
each() {   # each <when>: every piece in both games
	local p h="" v=""
	for p in $ALL; do wait_for 30 stands host "$p" || h="$h $p"; wait_for 30 friend_has "$p" || v="$v $p"; done
	[ -z "$h$v" ] && { ok "$1: all $(wc -w <<<"$ALL") pieces stand in both games"; return; }
	kinds() { local q; for q in "$@"; do printf '%s (%s) ' "$q" "${KIND[$q]}"; done; }
	for p in $h; do say "  the host's game, $p: $(dc host "refinfo $p" | cut -c1-200)"; done
	dc vm 'wspower copies' > "$REPRO_OUT/copies-vm.txt"; dc host 'wspower copies' > "$REPRO_OUT/copies-host.txt"
	bad "$1: of $(wc -w <<<"$ALL") pieces, $(wc -w <<<"$h") gone in the host's game: $(kinds $h)- and $(wc -w <<<"$v") in the friend's: $(kinds $v)"
}

need_session
for w in host vm; do dc $w 'god on' >/dev/null; done
HOME_MARK=$(dc host 'markers Sanctuary' | grep -oE "[0-9A-F]{8} 'Sanctuary[^']*'" | head -1 | cut -c1-8); [ -n "$HOME_MARK" ] || verdict VOID "Sanctuary's map marker was not found"
for w in host vm; do for m in $FAR "$HOME_MARK"; do dc $w "console $m.cf \"ObjectReference.AddToMap\" 1" >/dev/null; done; done

say "before: the host owns Sanctuary: $(owned host && echo yes || echo no), the friend: $(owned vm && echo yes || echo no)"
say "set-up (console): Sanctuary made the host's own"; own_it host
if ! owned vm; then
	say "look: the friend uses Sanctuary's armor workbench (console activate): do they come to own it?"
	dc vm "console $ARMOR.activate player" >/dev/null
	if wait_for 12 owned vm; then say "look: YES, the friend's own game owns Sanctuary now, by the bench alone"; else say "look: no, not by that ($(dc vm "scriptvars $BENCH WorkshopScript OwnedByPlayer EnableAutomaticPlayerOwnership" | cut -c1-200))"; fi
	dc vm 'menu ExamineMenu hide' >/dev/null; sleep 3
fi
own_it vm; say "both own Sanctuary; told: host $(told host), friend $(told vm)"

p=$(dc host pos); x=$(field "$p" x); y=$(field "$p" y); z=$(field "$p" z); x=${x%.*}; y=${y%.*}; z=${z%.*}
ALL=""; for i in 0 1 2; do build host $i $((x + 250 + i * 170)) $((y + 250)) "$z"; ALL="$ALL $PUT"; KIND[$PUT]="the host's, by dev command"; done
menu_build host "${HOST_SPOT:--79500 90100}" STRUCTURES,WOOD,FLOORS; ALL="$ALL $PUT"; KIND[$PUT]="the host's, from the build menu"
menu_build vm "${FRIEND_SPOT:--78900 89950}" FURNITURE,BEDS; MINE=$PUT
became() { HP=$(host_piece "$MINE"); [ -n "$HP" ]; }
if wait_for 40 became; then say "the friend's piece $MINE is the host's $HP"; ALL="$ALL $HP"; KIND[$HP]="the friend's, from the build menu"; else verdict VOID "the friend's piece $MINE never became one of the host's ($(rlog vm | grep 'WorkshopSync: ' | tail -2 | cut -c20-220 | tr '\n' '/'))"; fi
say "built:$ALL"
each "before anybody left"; [ -z "$BAD" ] || verdict VOID "the pieces were not in both games to begin with:$BAD"

for t in $(seq 1 "$TRIPS"); do
	travel host $FAR "$FAR_NAME"; sleep $ROUND; say "trip $t, the host away: told host $(told host), friend $(told vm)"
	travel vm $FAR "$FAR_NAME"; sleep $((ROUND * 2))
	for w in host vm; do unloaded $w || verdict VOID "Sanctuary is still loaded in $w's game"; done
	say "trip $t, both away: told host $(told host), friend $(told vm); $(server | tail -4 | paste -sd/ -)"
	travel vm "$HOME_MARK" Sanctuary; sleep $ROUND; travel host "$HOME_MARK" Sanctuary; sleep $ROUND
	each "trip $t, both back"
	[ -z "$BAD" ] || break
done
say "the server on who runs it: $(server | paste -sd/ -)"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "after $TRIPS times away and back every piece stands in both games"
