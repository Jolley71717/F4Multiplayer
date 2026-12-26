#!/bin/bash
# earlier-builds-switch.sh: the host lets friends' earlier building in while the session runs (PR #1260).
#
# CLAIM    A friend's turret built before joining stands once in both games, before and after the host turns "Friends' earlier building" on, and
#          the friend's other earlier piece appears at the host without the friend leaving.
# SETTING  The shared workshop is off: with it on, a friend keeps their own pieces out of the host's settlement whatever this setting says.
# SCENE    Sanctuary, the setting off (hostini). The friend leaves, builds a turret and a generator alone (dev wsreport place and wsfinish: linked to the bench
#          as a built piece is), joins again. A raider put near makes the turret fight (set-up).
# HAPPENED The turret shows at the host as an NPC (a spawn's copy) while the setting is off; `rules`/the menu's row says On after the switch.
# CHECK    Turrets counted in each game by `actors`; the generator's and the turret's copy as a piece (`wspower copies`) at the host.
# BACK     The setting off, the raider dead, both pieces scrapped in the friend's game. Nothing is saved.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
REPRO_YES_EXIT=1; run_cap 480; need_session; BENCH=000250FE; TURRET=000B3036; GEN=${GEN:-00030386}; RAIDER=${RAIDER:-001AE38D}; BAD=""; T=""; G=""; FOE=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
labels() { dc host mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
press() { local i=0 l; local IFS='|'; for l in $(labels); do [[ $l =~ $1 ]] && { dc host "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done; return 1; }
row() { labels | tr '|' '\n' | grep "^Friends' earlier building"; }
switch_() {   # switch_ <On|Off>: the host's row, on the page of the session options that has it
	local p; dc host "mpmenu close" >/dev/null; sleep 1; dc host "mpmenu panel" >/dev/null; sleep 1.5; press '^Settings$' && press '^Session options' || return 1
	for p in '[Ll]oot' '[Ss]ettlement'; do press "$p" && [ -n "$(row)" ] && break; done
	[[ $(row) == *": $1"* ]] || press "^Friends' earlier building"; say "the host's row: $(row)"; [[ $(row) == *": $1"* ]]; local ok=$?; dc host "mpmenu close" >/dev/null; sleep 1; return $ok
}
turrets() { dc "$1" 'actors 6000' | tr ';' '\n' | grep -i turret | grep -vE 'dead=true|off=true'; }   # a switched-off copy stands nowhere
count() { turrets "$1" | grep -c .; }
piece() { dc host 'wspower copies' | grep -qE "[0-9A-F]{8}( \(not loaded\))?=[0-9]+:$1"; }
back() { local f; for f in $FOE; do dc host "console $f.kill" >/dev/null; done; switch_ Off >/dev/null; for r in $T $G; do dc vm "console $r.disable" >/dev/null; dc vm "console $r.markfordelete" >/dev/null; done; }
on_end back
t0h=$(count host); t0v=$(count vm); say "turrets here before: host $t0h, friend $t0v"
dc vm 'net leave' >/dev/null; sleep 6; [ "$(field "$(dc vm 'net status')" status)" != joined ] || verdict VOID "the friend did not leave"
T=$(dc vm "wsreport place $TURRET $BENCH" | grep -oE '[0-9A-F]{8}' | head -1); G=$(dc vm "wsreport place $GEN $BENCH" | grep -oE '[0-9A-F]{8}' | head -1)
[ -n "$T" ] && [ -n "$G" ] || verdict VOID "the friend could not build alone (turret '$T', generator '$G')"
sleep 2; for r in $T $G; do dc vm "wsfinish $r $BENCH" >/dev/null; sleep 1.5; done   # the engine's own placing steps: only now is it linked to the bench, as a built piece is
say "alone, the friend built a turret $T and a generator $G"; rmark host sw; rmark vm sw; ops_vm_join >/dev/null || verdict VOID "the friend did not join again"
sleep 12; piece "$G" && bad "with the setting off the generator is at the host already"; piece "$T" && bad "with the setting off the turret is a piece at the host already"
one_h() { [ "$(count host)" = $((t0h + 1)) ]; }; both_one() { one_h && [ "$(count vm)" = $((t0v + 1)) ]; }
# a raider can blow itself up before the turret fires (2026-12-25): up to three, one after the other, until the host has seen the turret
FOE=""; for try in 1 2 3; do one_h && break; f=$(dc host "spawnenemies $RAIDER 1 600" | grep -oE 'ids=[0-9A-F]+' | cut -d= -f2); FOE="$FOE $f"; say "a raider near (set-up): $f"; wait_for 30 one_h; done
one_h && say "off: the host sees the friend's turret as an NPC: $(turrets host | tail -1 | cut -c1-120)" || say "off: the turret did not show at the host with three raiders (turrets there: $(count host)): did it fight? friend: $(turrets vm | tail -1 | cut -c1-140)"
[ "$(count host)" -le $((t0h + 1)) ] || bad "off: $(count host) turrets at the host"
SEEN=$(one_h && echo yes || echo no); switch_ On || bad "the host's switch did not turn on"
got() { piece "$G" && piece "$T"; }; wait_for 40 got && say "on: both earlier pieces are at the host, the friend never left" || bad "40 s after the switch the host lacks a piece (generator $(piece "$G" && echo there || echo missing), turret $(piece "$T" && echo there || echo missing))"
sleep 6; for i in 1 2 3; do h=$(count host); v=$(count vm); say "on, look $i: turrets host $h, friend $v; the host's list: $(dc host 'actors 6000' | tr ';' '\n' | grep -i turret | paste -sd, -)"; [ "$h" = $((t0h + 1)) ] && [ "$v" = $((t0v + 1)) ] || bad "on, look $i: host $h, friend $v, wanted one more than before in each"; sleep 5; done
switch_ Off || bad "the switch did not turn off"; sleep 8; piece "$G" && piece "$T" || bad "off again: a shared piece went away"
for w in host vm; do rsince $w sw | grep -E '\[[WE]\]' | grep -v DevCommands | head -4 | cut -c1-200 | while read -r l; do say "$w: $l"; done; done
[ -z "$BAD" ] || verdict YES "$BAD"
[ $SEEN = yes ] || verdict VOID "the turret never showed as an NPC while the setting was off, so the case that could stand twice was not made"
verdict NO "one turret in each game before and after, and the earlier pieces came without a leave"
