#!/bin/bash
# builds-while-away.sh [parts]: a friend builds at the host's settlement while the host is somewhere else (PR #1242).
# CLAIM    What the friend builds while the host is away waits, stays standing, and is made once in the host's game after they come back;
#          the host is told in one line. A new start of the friend's game changes nothing of it. A wire to a waiting piece is taken off.
# SCENE    Sanctuary, the host's (console SetOwnedByPlayer); the host goes to Abernathy Farm and back by console coc.
#          away     floor, generator and light through the real build menu; a wire between the two last (dev wswire, reported as built) is
#                   taken off with its text; the host comes back; then the same wire is asked again and strung.
#          restart  a table through the real menu and a lantern stood on it (dev wsreport and wsstack: the rig cannot aim a stacked piece);
#                   a real F5; the friend's game is started anew, loads that save and joins, all before the host is back.
# HAPPENED Every piece's own "waits" line, and the host's game has none of them, before the host comes back.
# REPRO: YES a check failed, NO all held, VOID the scene could not be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/rigops.sh"
REPRO_YES_EXIT=1
B=000250FE; AWAY=${AWAY:-AbernathyFarmExt}; LANTERN=0022D2CD
run_cap 1800; need_session
BAD=""; bad() { say "FAIL $*"; BAD="$BAD $1;"; }
_pick() {  # _pick <menu path,...> [base]: the ghost from the friend's build menu. GHOST, or PICK_WHY
	local i g
	ws_top vm || { PICK_WHY="menu top ($(ws_path vm))"; return 1; }
	# shellcheck disable=SC2046
	ws_nav vm $(tr ',' ' ' <<<"$1") || { PICK_WHY="menu ($WS_NAV)"; return 1; }
	if [ -n "$2" ]; then for i in $(seq 1 12); do [ "$(field "$(ws_state vm)" heldBase)" = "$2" ] && break; rkey vm $VK_RIGHT; sleep 0.7; done; fi
	g=$(field "$(ws_state vm)" held); [ -n "$g" ] && [ "$g" != 00000000 ] || { PICK_WHY="no ghost ($WS_NAV)"; return 1; }
	GHOST=$g
}
_build() {  # _build <what> <menu path,...> [base]: put down by the friend with real keys and mouse. PUT
	PUT=""; _pick "$2" "$3" || verdict VOID "$1: $PICK_WHY"
	ws_green vm || verdict VOID "$1: the ghost never turned green"
	rkey vm $VK_ENTER; sleep 1.5
	[ "$(field "$(ws_state vm)" held)" != "$GHOST" ] && [ "$(field "$(dc vm "refinfo $GHOST")" deleted)" = false ] || verdict VOID "$1: Enter put nothing down"
	PUT=$GHOST
}
_request() { rsince vm "$2" | sed -nE "s/.*WorkshopSync: our $1 \(base [0-9A-F]+\) at workbench $B asked of the host as request ([0-9]+).*/\1/p" | tail -1; }
_waiting() { local s; s=$(_request "$1" "$2"); [ -n "$s" ] && rsince vm "$2" | grep -q "request $s (build) at workbench $B waits"; }
waits() { if wait_for 25 _waiting "$2" "$3"; then say "$1 $2 waits (request $(_request "$2" "$3"))"; else verdict VOID "$1 $2 was not told to wait: $(rsince vm "$3" | grep 'WorkshopSync: ' | tail -2 | cut -c20-220 | tr '\n' '/')"; fi; }
host_ref() { dc vm "wspower copies" | grep -oE "(^|[ :,])$1(\s\(not loaded\))?=[0-9]+:[0-9A-F]{8}" | grep -oE '[0-9A-F]{8}$' | head -1; }
_made() { [ -n "$(host_ref "$1")" ]; }
at() { local i; i=$(dc "$1" "refinfo $2"); echo "$(field "$i" x) $(field "$i" y) $(field "$i" z)"; }
became() {  # became <what> <friend's piece>: the host's piece now, at the same spot, of the same object
	local h a b; wait_for 60 _made "$2" || { bad "$1 $2 never became the host's: $(rsince vm back | grep 'which waited for the host' | tail -2 | cut -c20-220 | tr '\n' '/')"; return; }
	h=$(host_ref "$2"); a=$(at vm "$2"); b=$(at host "$h")
	[ "$(field "$(dc host "refinfo $h")" deleted)" = false ] || bad "$1: the host's $h does not stand"
	awk -v a="$a" -v b="$b" 'BEGIN { split(a, p, " "); split(b, q, " "); if (p[1] == "" || q[1] == "") exit 1; for (i = 1; i <= 3; i++) if ((p[i] - q[i])^2 > 4) exit 1 }' || bad "$1 stands elsewhere: friend's $2 at $a, host's $h at $b"
	say "$1 $2 is the host's $h, at $b"; HOSTREF=$h
}
go() { say "the host goes to $1 (console coc)"; dc host "console coc $1" >/dev/null; sleep 5; wait_ingame host 90 || verdict VOID "the host never arrived at $1"; sleep 5; }
none_yet() { local p; for p in "$@"; do [ "$(field "$(dc vm "refinfo $p")" deleted)" = false ] || bad "$p does not stand in the friend's game while it waits"; [ -z "$(host_ref "$p")" ] || verdict VOID "$p is the host's already"; done; }
back() {  # back <pieces>: the host comes back; its notice is looked for from its return on
	local i t="" hud all n=$1; rmark host back; rmark vm back; go SanctuaryExt
	# (Without input for 120 s the game takes the HUD away: the idle camera. A nudge of the stick brings it back.)
	for i in $(seq 1 60); do [ $((i % 20)) = 1 ] && dc host "pad stick r 0.2 0 100" >/dev/null; hud=$(rhud host); all="$all|$hud"; grep -q 'while you were away' <<<"$hud" && { t=$hud; break; }; sleep 1; done; dc host "pad unplug" >/dev/null
	if [ -n "$t" ]; then say "the host reads: $t"; grep -qE "Pieces: $n([^0-9]|\$)" <<<"$t" || bad "the host was told another number than $n"; else bad "the host was never told on screen"; say "the host's screen said: $(tr '|' '\n' <<<"$all" | sort -u | paste -sd/ - | cut -c1-300)"; fi
}
once() {  # once <pieces>: that many builds made, one line about them
	local n t; n=$(rsince host back | grep -cE "WorkshopSync: player [0-9]+'s request [0-9]+ \(build\) at workbench $B: applied"); t=$(rsince host back | grep -c 'pieces here while we were away')
	say "the host's game made $n builds and told of them $t times"; [ "$n" = "$1" ] || bad "$n builds made for $1 pieces"; [ "$t" = 1 ] || bad "told $t times"
}

for w in host vm; do case "$(dc $w status)" in *Sanctuary*) ;; *) say "set-up: $w to Sanctuary (console coc)"; dc $w "console coc SanctuaryExt" >/dev/null; sleep 5; wait_ingame $w 60;; esac; done
_owned() { dc host "scriptvars $B WorkshopScript OwnedByPlayer" | grep -q 'OwnedByPlayer=true'; }
dc host "console $B.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; wait_for 20 _owned || verdict VOID "Sanctuary did not become the host's"
if ! _ws_in host; then ws_enter_real host $B || verdict VOID "the host's real E opened no workshop mode ($ENTER_SAID)"; fi
ws_leave host; sleep 3
PARTS=${*:-away restart}
in_ws() { _ws_in vm || ws_enter_real vm $B || verdict VOID "the friend's real E opened no workshop mode ($ENTER_SAID)"; rwalk vm ${1:--78900 89950} 60; }

for part in $PARTS; do case $part in
away)
	go "$AWAY"; in_ws; rmark vm away
	_build floor STRUCTURES,WOOD,FLOORS; FLOOR=$PUT; waits floor "$FLOOR" away
	HUD=""; for i in 1 2 3 4 5 6; do HUD="$HUD|$(rhud vm)"; sleep 0.5; done
	_build generator POWER,GENERATORS; GEN=$PUT; waits generator "$GEN" away
	_build light POWER,LIGHTS 000D38D4; LIGHT=$PUT; waits light "$LIGHT" away
	HUD="$HUD|$(rhud vm)"; say "the friend reads: $(tr '|' '\n' <<<"$HUD" | sort -u | grep . | paste -sd/ - | cut -c1-300)"
	grep -q "The host isn't here: it becomes" <<<"$HUD" || say "note: the friend's message about waiting was not read on screen"
	rmark vm wire; W=$(dc vm "wswire $GEN $LIGHT"); WIRE=$(grep -oE '^wire [0-9A-F]{8}' <<<"$W" | cut -d' ' -f2); [ -n "$WIRE" ] || verdict VOID "no wire was made: $W"
	dc vm "wsreport $WIRE $B" >/dev/null; HUD=""; for i in 1 2 3 4 5 6 7 8; do HUD="$HUD|$(rhud vm)"; sleep 0.4; done
	_off() { rsince vm wire | grep -q "wire $WIRE .* taken off: an end still waits"; }
	if wait_for 10 _off; then say "the wire $WIRE is taken off"; else bad "the wire was not taken off: $(rsince vm wire | grep WorkshopSync | tail -2 | cut -c20-220 | tr '\n' '/')"; fi
	grep -q 'can be wired once the host' <<<"$HUD" || bad "the wire's text was not on the friend's screen ($(tr '|' '\n' <<<"$HUD" | sort -u | grep . | paste -sd/ - | cut -c1-200))"
	sleep 15; none_yet "$FLOOR" "$GEN" "$LIGHT"; ws_leave vm
	back 3; became floor "$FLOOR"; became generator "$GEN"; became light "$LIGHT"; once 3
	rmark vm wire2; W=$(dc vm "wswire $GEN $LIGHT"); say "the same wire again: $W"
	_strung() { rsince vm wire2 | grep -qE "request [0-9]+ \(wire\) at workbench $B: applied"; }
	wait_for 20 _strung && say "the wire is strung now" || bad "the wire was not strung after the host came back: $(rsince vm wire2 | grep WorkshopSync | tail -2 | cut -c20-220 | tr '\n' '/')" ;;
restart)
	go "$AWAY"; in_ws "-79500 90100"; rmark vm two
	_build table FURNITURE,TABLES; TABLE=$PUT; waits table "$TABLE" two; ws_leave vm
	LAMP=$(dc vm "wsreport place $LANTERN $B quiet" | grep -oE '[0-9A-F]{8}' | head -1); [ -n "$LAMP" ] || verdict VOID "no lantern was made"
	read -r x y z <<<"$(at vm "$TABLE")"; for a in "x $x" "y $y" "z $(awk -v z="$z" 'BEGIN { print z + 45 }')"; do dc vm "console $LAMP.setpos $a" >/dev/null; done; sleep 1
	say "set-up: the lantern $LAMP on the table: $(dc vm "wsstack $LAMP $TABLE" | cut -c1-160)"; dc vm "wsfinish $LAMP $B" >/dev/null; waits lantern "$LAMP" two
	none_yet "$TABLE" "$LAMP"
	rquicksave vm || verdict VOID "the friend's F5 made no save"
	SAVE=$(vmssh 'Get-ChildItem "$env:USERPROFILE\Documents\My Games\Fallout4\Saves" -Filter "Quicksave*.fos" | Sort LastWriteTime | Select -Last 1 | % BaseName' | tr -d '\r\n'); [ -n "$SAVE" ] || verdict VOID "the friend's quick save was not found"
	say "the friend's game starts anew"; _restart_one vm || verdict VOID "the friend's game did not answer after the restart"
	_front vm; dc vm "console load $SAVE" >/dev/null; sleep 5; _wait_front_ingame vm || verdict VOID "the friend's game did not load its save"
	rmark vm again; ops_vm_join || verdict VOID "the friend did not join again"
	_named() { rsince vm again | grep -q 'the server names 2 pieces of ours'; }
	wait_for 40 _named || bad "after the new start the server did not name 2 pieces: $(rsince vm again | grep 'the server names' | tail -1 | cut -c20-200)"
	sleep 15; none_yet "$TABLE" "$LAMP"
	back 2; became table "$TABLE"; T=$HOSTREF; became lantern "$LAMP"; L=$HOSTREF; once 2
	say "in the host's game: table at $(at host "$T"), lantern at $(at host "$L")" ;;
esac; done
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "what was built while the host was away waited, was made once, and the host was told ($PARTS)"
