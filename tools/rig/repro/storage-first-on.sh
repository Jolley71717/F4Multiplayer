#!/bin/bash
# storage-first-on.sh: things put in a toolbox while sharing was never on yet, then the host turns it on for the first time.
#
# CLAIM    A put before that goes into both games' copies. Once sharing is on the host's toolbox holds every item once, and nothing is taken away.
# SCENE    Sanctuary the host's and the friend by a toolbox there (both by console). The host puts in 5 Psycho, the friend 7 Buffout.
# HAPPENED Both games' own counts, before the turn, with the toolbox opened by a real key, and after the switch is off again.
# CHECK    On: 5 Psycho and 7 Buffout in the host's toolbox. Off: 5 Psycho there, the friend's 7 Buffout back in their own copy.
# BACK     The switch off, what was put in taken out.
# REPRO: NO all as said. YES something else, named. VOID the scene was not reached.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 420; need_session
BOX=000670B0; BUFF=00033778; PSY=0003377D; BAD=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
held() { dc "$1" "storage count $BOX $2" | grep -oE 'holds [0-9]+' | grep -oE '[0-9]+'; }
holds() { [ "$(held "$1" "$2")" = "$3" ]; }
kept() { dc vm "storage keeper $BOX" | grep -qE 'owner [0-9]'; }
expects() {   # expects <when> <host's Buffout> <host's Psycho> <friend's Buffout> <friend's Psycho>
	wait_for 15 holds host $BUFF "$2"; wait_for 10 holds host $PSY "$3"; wait_for 10 holds vm $BUFF "$4"; wait_for 10 holds vm $PSY "$5"
	local got; got="$(held host $BUFF) $(held host $PSY) $(held vm $BUFF) $(held vm $PSY)"
	say "$1: Buffout and Psycho, the host's then the friend's: $got"
	[ "$got" = "$2 $3 $4 $5" ] || bad "$1: wanted $2 $3 $4 $5, have $got"
}
clean() { local w; for w in vm host; do dc $w "storage take $BOX $BUFF 999" >/dev/null; dc $w "storage take $BOX $PSY 999" >/dev/null; sleep 1; dc $w "console player.removeitem $BUFF 999" >/dev/null; dc $w "console player.removeitem $PSY 999" >/dev/null; done; }
back() { dc host 'rules set sharedStorage off' >/dev/null; sleep 4; clean; }
on_end back

# ---- the scene: sharing never on in this session
kept && verdict VOID "the toolbox is kept already: sharing was on in this session before"
dc host 'god on' >/dev/null; dc vm 'god on' >/dev/null; dc host "console 000250FE.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 5
dc vm "console player.moveto $BOX" >/dev/null; sleep 5
clean; dc vm 'storage related off' >/dev/null
dc vm "console player.additem $BUFF 7" >/dev/null; dc host "console player.additem $PSY 5" >/dev/null; sleep 1
dc vm "storage put $BOX $BUFF 7" >/dev/null; dc host "storage put $BOX $PSY 5" >/dev/null
wait_for 15 holds host $BUFF 7; wait_for 15 holds vm $PSY 5
[ "$(held host $BUFF) $(held host $PSY) $(held vm $BUFF) $(held vm $PSY)" = "7 5 7 5" ] || verdict VOID "the puts are not in both copies: host $(held host $BUFF) $(held host $PSY), friend $(held vm $BUFF) $(held vm $PSY)"

# ---- on for the first time, and opened with a real key
dc host 'rules set sharedStorage on' >/dev/null
wait_for 40 kept || verdict VOID "the host's game never named the toolbox: $(dc vm "storage keeper $BOX")"
ropen vm $BOX || verdict VOID "the friend could not open the toolbox: $OPEN_WHY"
say "opened by $OPENED_BY"
expects "on, opened" 7 5 7 5
rkey vm "$VK_TAB" 100; wait_for 6 eval '! menu_open vm ContainerMenu' || bad "the container menu did not close"
expects "on, closed" 7 5 0 5   # the host's 5 stay set aside in the friend's own copy, as they were before

dc host 'rules set sharedStorage off' >/dev/null
expects "off" 0 5 7 5
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "turned on for the first time, the toolbox held every item once, and each copy was as before with it off again"
