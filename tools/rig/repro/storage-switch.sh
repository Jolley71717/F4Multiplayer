#!/bin/bash
# storage-switch.sh: the host turns shared storage on and off in its menu while two play, and the friend opens the toolbox with a real key.
#
# CLAIM    On, the friend's things go into the host's toolbox as they open it. Off, the open menu closes, both are told, and each has
#          their own back. A save from before a put, loaded with the switch off, gives nothing twice. On again, it all goes in once.
# SCENE    Sanctuary the host's and the friend by a toolbox there (both by console): 7 Buffout the friend's, 5 Psycho the host's, 3 Buffout in the friend's pack.
# HAPPENED Both games' own counts of the toolbox and the friend's pack, after each turn.
# CHECK    The Buffout of the friend's pack, their toolbox and the host's toolbox add up to 10 every time, the Psycho to 5.
# BACK     The switch off, what was put in taken out. The save is a throwaway.
# REPRO: NO all as said. YES something else, named. VOID the scene was not reached.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 600; need_session
BOX=000670B0; BUFF=00033778; PSY=0003377D; BAD=""; SAVE=F4MPRigSwitch
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
labels() { dc host mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
press() { local i=0 l; local IFS='|'; for l in $(labels); do [[ $l =~ $1 ]] && { dc host "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done; return 1; }
turn() {   # turn <On|Off>: the host's menu row, as a player presses it
	dc host "mpmenu close" >/dev/null; sleep 1; dc host "mpmenu panel" >/dev/null; sleep 1.5
	press '^Settings$' && press '^Session options' && press '^Loot and settlements' || verdict VOID "the menu page was not reached ($(labels | cut -c1-200))"
	labels | tr '|' '\n' | grep -qE "^Shared storage: $1" || press '^Shared storage: ' || verdict VOID "no Shared storage row ($(labels | cut -c1-200))"
	labels | tr '|' '\n' | grep -qE "^Shared storage: $1" || bad "the row did not turn $1"
	dc host "mpmenu close" >/dev/null; sleep 1
}
held() { dc "$1" "storage count $BOX $2" | grep -oE 'holds [0-9]+' | grep -oE '[0-9]+'; }
pack() { local n; n=$(dc vm "contents 00000014" | grep -oE "$1 ?x[0-9]+" | head -1 | sed 's/.*x//'); echo "${n:-0}"; }
holds() { [ "$(held "$1" "$2")" = "$3" ]; }
watch() { : > "$REPRO_OUT/hud.txt"; ( for _ in $(seq 1 45); do rhud vm >> "$REPRO_OUT/hud.txt"; sleep 0.3; done ) & WATCH=$!; }   # the friend's screen, read from before the turn on
told() { wait "$WATCH"; grep -qi "$1" "$REPRO_OUT/hud.txt" && return 0; say "the friend's screen: $(tr '|' '\n' < "$REPRO_OUT/hud.txt" | sort -u | paste -sd/ - | cut -c1-200)"; return 1; }
expects() {   # expects <when> <host's Buffout> <friend's own Buffout> <pack>: with no menu open; the host's Psycho always 5
	wait_for 15 holds host $BUFF "$2"; wait_for 10 holds vm $BUFF "$3"
	local h v p y; h=$(held host $BUFF); v=$(held vm $BUFF); p=$(pack $BUFF); y=$(held host $PSY)
	say "$1: Buffout host $h, friend's own $v, pack $p; Psycho host $y"
	[ "$h" = "$2" ] && [ "$v" = "$3" ] && [ "$p" = "$4" ] && [ "$y" = 5 ] || bad "$1: wanted Buffout $2, $3, $4 and Psycho 5, have $h, $v, $p and $y"
}
load_save() {   # with mods in, a load from the console asks in a message box: Enter
	local i; rmark vm load; dc vm focus >/dev/null; dc vm "console load $SAVE" >/dev/null
	for i in 1 2 3 4 5 6 7 8; do sleep 2; rsince vm load | grep -q "Save: loading " && break; menu_open vm MessageBoxMenu && rkey vm "$VK_ENTER" 60; done
	rsince vm load | grep -q "Save: loading " || verdict VOID "the friend's load did not begin"
	sleep 10; wait_for 60 eval "dc vm status | grep -q ingame=true" || verdict VOID "the friend's game did not load its save"
}
shut() { rkey vm "$VK_TAB" 100; wait_for 6 eval '! menu_open vm ContainerMenu' || bad "the container menu did not close"; sleep 1; }
clean() { local w; for w in vm host; do dc $w "storage take $BOX $BUFF 999" >/dev/null; dc $w "storage take $BOX $PSY 999" >/dev/null; dc $w "console player.removeitem $BUFF 999" >/dev/null; dc $w "console player.removeitem $PSY 999" >/dev/null; done; }
back() { dc host "mpmenu close" >/dev/null; dc host 'rules set sharedStorage off' >/dev/null; sleep 4; clean; }
on_end back

# ---- the scene, with the switch off
dc host 'god on' >/dev/null; dc vm 'god on' >/dev/null; dc host "console 000250FE.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 5
# On and off once first: until a session has shared any, what one puts in goes into both copies, and neither would hold its own alone.
turn On; wait_for 40 eval "dc vm 'storage keeper $BOX' | grep -qE 'owner [0-9]'" || verdict VOID "the host's game never named the toolbox: $(dc vm "storage keeper $BOX")"
turn Off; sleep 4; clean; dc vm 'storage related off' >/dev/null
dc vm "console player.additem $BUFF 10" >/dev/null; dc host "console player.additem $PSY 5" >/dev/null; sleep 1
dc vm "storage put $BOX $BUFF 7" >/dev/null; dc host "storage put $BOX $PSY 5" >/dev/null; sleep 2
[ "$(held vm $BUFF)" = 7 ] && [ "$(held host $PSY)" = 5 ] && [ "$(held host $BUFF)" = 0 ] && [ "$(pack $BUFF)" = 3 ] || verdict VOID "the toolboxes: friend $(held vm $BUFF), host $(held host $PSY) and $(held host $BUFF), pack $(pack $BUFF)"

dc vm "console player.moveto $BOX" >/dev/null; sleep 5   # placed by the toolbox by console; it is opened with a real key

# ---- on: opened with a real key, it holds both players' things
watch; turn On; told 'shared storage is on' || bad "the friend was not told it is on"
wait_for 40 eval "dc vm 'storage keeper $BOX' | grep -qE 'owner [0-9]'" || verdict VOID "the host's game never named the toolbox: $(dc vm "storage keeper $BOX")"
ropen vm $BOX || verdict VOID "the friend could not open the toolbox: $OPEN_WHY"
say "opened by $OPENED_BY"
wait_for 15 holds host $BUFF 7 || bad "the friend's 7 did not go in: the host has $(held host $BUFF)"
wait_for 10 holds vm $PSY 5 || bad "the friend's menu does not show the host's 5: $(held vm $PSY)"
shut; expects "on" 7 0 3

# ---- a save, then a put, then off with the menu open
rmark vm save; dc vm "console save $SAVE" >/dev/null; wait_for 25 eval 'rsince vm save | grep -qE "Save: .* written \\("' || verdict VOID "the friend's game wrote no save"; sleep 1
ropen vm $BOX || verdict VOID "the friend could not open the toolbox again: $OPEN_WHY"
dc vm "storage put $BOX $BUFF 3" >/dev/null; wait_for 10 holds host $BUFF 10 || bad "the put did not reach the host: $(held host $BUFF)"
watch; turn Off; told 'shared storage is off' || bad "the friend was not told it is off"
wait_for 8 eval '! menu_open vm ContainerMenu' || bad "the friend's menu stayed open"
expects "off" 0 10 0

# ---- the save from before the put, with the switch off: the 3 are in the pack again, and nowhere else
load_save
wait_for 60 eval "dc vm 'net status' | grep -q 'status=joined'" || verdict VOID "the friend did not come back after the load"
sleep 6; expects "loaded with it off" 0 7 3

# ---- on again: it all goes in once
turn On; sleep 4; wait_for 30 eval "dc vm 'storage keeper $BOX' | grep -qE 'owner [0-9]'"
ropen vm $BOX || verdict VOID "the friend could not open the toolbox after the load: $OPEN_WHY"
sleep 2; shut; expects "on again" 7 0 3
turn Off; expects "off again" 0 7 3
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "turned on, off, on and off in the menu, with a load between: every item was there once each time"
