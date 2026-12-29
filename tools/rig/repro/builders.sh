#!/bin/bash
# builders.sh: the host says which friend may build at their settlements (PR #1234). The host picks "Friends I choose" in its menu first.
#
# CLAIM    A friend the host hasn't chosen can't open the host's workbench, by E or by the workshop key, is told so, and can once the host
#          chose them in the menu. Taken away while they hold a piece, they leave workshop mode and play on.
# SCENE    Both at Sanctuary, the host's (console SetOwnedByPlayer, as the rig's bench checks do), the friend's game doesn't own it. The
#          friend walks there and presses the real keys; the host presses its menu's own rows (dev mpmenu press: the PC is locked).
# HAPPENED `wsmode`'s refused= goes up at each try that must fail, and workshop mode's menu is open where it must open: no press counts
#          that did neither. The piece is one the friend placed and the host's game has.
# LAST     The friend's game made to own Sanctuary as well (console): still refused. Last, since nothing takes that back.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 780
B=000250FE; BAD=""
bad() { BAD="$BAD [$N] $1;"; say "[$N] FAIL $1"; }
door() { field "$(dc vm wsmode | grep -oE 'door: .*')" "$1"; }
owned() { [ "$(field "$(dc "$1" "scriptvars $B WorkshopScript OwnedByPlayer")" OwnedByPlayer)" = true ]; }
own() { dc "$1" "console $B.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3; }
_labels() { dc host mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
_press() { local i=0 l; local IFS='|'; for l in $(_labels); do [[ $l =~ $1 ]] && { dc host "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done; return 1; }
builders_page() { dc host "mpmenu close" >/dev/null; sleep 1; dc host "mpmenu panel" >/dev/null; sleep 1.5; _press '^Host controls$' && _press '^Who can build'; }
may() { [ "$(door mayBuild)" = "$1" ]; }
closed() { ! _ws_in vm; }
refused_more() { local n; n=$(door refused); is_int "$n" && [ "$n" -gt "$R0" ]; }
try_e() { rwalk_bench vm $B || verdict VOID "[$N] the friend did not reach the workbench ($BENCH_DIST units off)"; R0=$(door refused); rpress_e vm $B; }
try_key() { rwalk_bench vm $B || verdict VOID "[$N] the friend did not reach the workbench"; R0=$(door refused); rkey vm 0x56 1600; }   # V, held
shut_out() {   # shut_out <E|key>: refused, said, nothing open
	local said i; for i in 1 2; do
		if [ "$1" = E ]; then try_e; else try_key; fi
		wait_for 4 refused_more && break
		_ws_in vm && { bad "$1 opened workshop mode"; ws_leave vm; return; }
	done
	said=$(rhud vm); refused_more || verdict VOID "[$N] $1 was neither refused nor let in: $(dc vm wsmode | grep -oE 'door: .*'), crosshair '$ROLLOVER'"
	sleep 1; _ws_in vm && bad "$1 was refused and workshop mode is open"
	grep -q "hasn't let you build" <<<"$said" || said=$(rhud vm); grep -q "hasn't let you build" <<<"$said" || bad "$1: the HUD doesn't say why: '$said'"
	say "[$N] $1: refused, workshop mode shut, the HUD: $(tr '\n' ' ' <<<"$said" | cut -c1-120)"
}
let_in() {   # let_in <E|key>
	local i; for i in 1 2; do if [ "$1" = E ]; then try_e; else try_key; fi; wait_for 6 _ws_in vm && { say "[$N] $1 opens workshop mode"; sleep 1.5; [ -n "$(rmsgbox vm)" ] && { rkey vm $VK_ENTER; sleep 1; }; return 0; }; refused_more && break; done
	bad "$1 does not open workshop mode for a chosen friend: $(dc vm wsmode | grep -oE 'door: .*')"; return 1
}
ghost() { ws_top vm && ws_nav vm STRUCTURES WOOD FLOORS || return 1; G=$(field "$(ws_state vm)" held); [ -n "$G" ] && [ "$G" != 00000000 ]; }
host_has() {   # the friend's piece is the host's by now, or the host's game holds a copy of it
	local a; a=$(dc vm "wspower copies" | grep -oE "(^|[ :,])$G(\s\(not loaded\))?=[0-9]+:[0-9A-F]{8}" | grep -oE '[0-9A-F]{8}$' | head -1)
	[ -n "$a" ] && [ "$(field "$(dc host "refinfo $a")" deleted)" = false ] && { FATE="the host's $a"; return 0; }
	a=$(ws_copy_of host "$G"); [ -n "$a" ] && FATE="the friend's own, the host's copy $a"
}
cleanup() { dc host "mpmenu close" >/dev/null; _ws_in vm && dc vm "workshop exit" >/dev/null; dc vm 'pad unplug' >/dev/null; }

need_session; on_end cleanup
N=setup
[ "$(field "$(dc host rules)" sharedWorkshop)" = true ] || verdict VOID "the host's bSharedWorkshop is off"
[ "$(door hooks)" = 2 ] || verdict YES "the friend's game hooked $(door hooks) of the 2 ways into workshop mode: $(dc vm wsmode | grep -oE 'door: .*')"
if may true; then builders_page && _press "Friends I choose" || verdict VOID "the host's menu has no 'Friends I choose': $(_labels)"; dc host "mpmenu close" >/dev/null; fi
wait_for 6 may false || verdict VOID "the friend may still build with nobody chosen: $(dc vm wsmode | grep -oE 'door: .*')"
owned vm && verdict VOID "the friend's game already owns Sanctuary"
owned host || own host; owned host || verdict VOID "the host's game does not own Sanctuary"
rwalk host -79000 89950 100; sleep 3
say "$(dc vm wsmode | grep -oE 'door: .*')"

if [ "${1:-}" = owned ]; then   # the last case by itself, from where a fresh session stands: nobody chosen, and the friend's game owns the place too
	N=owned-too; own vm; owned vm || verdict VOID "[$N] the friend's game would not own it"; shut_out E; shut_out key
	[ -z "$BAD" ] || verdict YES "$BAD"
	verdict NO "a friend whose own game owns Sanctuary too is refused like any other who isn't chosen"
fi

N=not-chosen; shut_out E; shut_out key

N=chosen
builders_page || verdict VOID "[$N] the host's menu has no 'Who can build': $(_labels)"
say "[$N] the page: $(_labels)"; _press "can't build\$" || verdict VOID "[$N] no friend to choose on it"
wait_for 6 may true || verdict YES "[$N] the friend was chosen and still may not build: $(dc vm wsmode | grep -oE 'door: .*'); the page: $(_labels)"
dc host "mpmenu close" >/dev/null
let_in key || verdict YES "$BAD"
ws_leave vm; sleep 1; _ws_in vm && verdict VOID "[$N] workshop mode would not close between the two ways in"
PARTS=0
if let_in E; then
	rwalk vm -78900 89950 60
	M0=$(menus vm | sed -E "s#:[0-9.]+##g"); W0=$(ws_state vm | cut -c1-200); PATH0=$(ws_path vm); rmark vm f8; rkey vm 0x77 90; sleep 1.5   # the ping key in workshop mode: a ping, and nothing of the game's own
	say "[$N] F8 in workshop mode: ping: $(rsince vm f8 | grep 'Party: ' | tail -1 | cut -c1-140); menus $M0 -> $(menus vm); the menu '$PATH0' -> '$(ws_path vm)'"; say "[$N] state before: $W0"; say "[$N] state after: $(ws_state vm | cut -c1-200)"
	[ "$(menus vm | sed -E "s#:[0-9.]+##g")" = "$M0" ] && [ "$(ws_path vm)" = "$PATH0" ] || bad "F8 in workshop mode did something of the game's own"
	if ghost && ws_green vm && rkey vm $VK_ENTER && sleep 1.5 && [ "$(field "$(ws_state vm)" held)" != "$G" ]; then
		wait_for 20 host_has && say "[$N] the piece $G they built is there for the host: $FATE" || bad "the piece $G never reached the host's game"
	else verdict VOID "[$N] no piece was put down ($WS_NAV; $(ws_state vm | cut -c1-200))"; fi

	N=taken-away; ghost || verdict VOID "[$N] no piece in hand ($WS_NAV)"
	say "[$N] the friend holds $G"; L0=$(door left); rmark vm $N
	builders_page && _press ': can build$' || verdict VOID "[$N] the friend could not be unticked: $(_labels)"
	wait_for 8 closed && say "[$N] workshop mode closed by itself: $(dc vm wsmode | grep -oE 'door: .*')" || bad "workshop mode stays open: $(dc vm wsmode | grep -oE 'door: .*')"
	dc host "mpmenu close" >/dev/null; [ "$(door left)" = $((L0 + 1)) ] || bad "left= went from $L0 to $(door left), not up by one"
	sleep 2; dc vm status | grep -q 'ingame=true' || verdict YES "[$N] the friend's game does not answer in the world"
	a=$(pos_of vm); dc vm 'pad stick l 0 1 1500' >/dev/null; sleep 2.5; m=$(dist_xy "$a" "$(pos_of vm)"); is_int "$m" && [ "$m" -ge 60 ] || { dc vm 'pad stick l 0 -1 1500' >/dev/null; sleep 2.5; m=$(dist_xy "$a" "$(pos_of vm)"); }
	is_int "$m" && [ "$m" -ge 60 ] || bad "the friend does not walk afterwards ($m units)"
	dc vm 'pad unplug' >/dev/null; say "[$N] walked $m units; $(dc vm controls | cut -c1-260)"
	N=again; shut_out E
	N=owned-too; own vm; owned vm || verdict VOID "[$N] the friend's game would not own it"; shut_out E; shut_out key; PARTS=1
fi
say "at the end: vm $(dc vm wsmode | grep -oE 'door: .*'); host $(dc host 'net status' | grep -oE 'status=[a-z]+' | head -1)"
[ -z "$BAD" ] || verdict YES "$BAD"
[ "$PARTS" = 1 ] || verdict VOID "the building part was not played to its end"
verdict NO "shut for a friend who isn't chosen, by E and by the key, open once chosen, and closed when taken away with a piece in hand"
