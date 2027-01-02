#!/bin/bash
# storage-look.sh <step>: what the host's shared container holds, seen and taken by a friend from the quick list, without its menu.
#   setup  the settlement made the host's (console), shared storage and its weapons on, the box emptied, two guns and ammo in it
#   look   the friend looks at it: both guns and the ammo are in their copy; looks away: nothing is; looks again: back
#   take   A on the list takes the first row once; then another A and away in the same moment: taken once too
#   own    a gun of the friend's own in their copy: three looks open no view, and it lies there untouched
#   shut   the box shut to them: a look says nothing and shows nothing, A has nothing to take, X (the menu) says it
#   save   the friend saves while the list shows the box, and loads that save alone: nothing of the host's is in it
#   cost   what the look costs each frame with no list up (read, not judged)
#   clean  the box, the guns and the rule as before
# Real: every look, X, B and A. By the dev channel: the stock, the rules and the friend's own gun.
# Each line begins "LOOK: <step>". Exit 0: as it should be, 1: not, 2: VOID (the scene was never reached).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 900
STEP=${1:-}; BOX=${BOX:-00086214}; BENCH=${BENCH:-000250FE}; GUN=${GUN:-00004822}; AMMO=${AMMO:-0001F276}; SETTLE=${SETTLE:-6}; SAVE=${SAVE:-F4MPRigLook}
void() { say "LOOK: $STEP VOID: $*"; exit 2; }
bad() { say "LOOK: $STEP WRONG: $*"; dc vm "storage rule $BOX"; dc vm storage | cut -c1-200; exit 1; }
on_end dc host "pad unplug"; on_end dc vm "pad unplug"
n_box() { dc "$1" "storage count $BOX ${2:-$GUN}" | grep -oE 'holds [0-9]+' | cut -d' ' -f2; }
n_has() { dc "$1" "storage count $BOX ${2:-$GUN}" | grep -oE 'player [0-9]+' | cut -d' ' -f2; }
plug() { dc "$1" 'pad stick l 0 0 300' >/dev/null; sleep 1.5; }   # the press a pad starts with is lost
awake() { local i; for i in 1 2 3; do dc "$1" controls | grep -q ' camera=1' || return 0; dc "$1" 'pad stick r 0.4 0 300' >/dev/null; sleep 1.5; done; }
_on_box() { dc "$1" crosshair | grep -q "$BOX"; }
look() {
	local a; _ropen_look "$1" "$BOX" aim; _ropen_near || rwalk "$1" "$BOX" 110
	plug "$1"; awake "$1"
	for a in aim "aim 15" "aim -15" aim; do _ropen_look "$1" "$BOX" "$a"; wait_for 3 _on_box "$1" && return 0; done
	void "the $1 never had the crosshair on the box: $(dc "$1" crosshair | cut -c1-80)"
}
opened() { local i; for i in 1 2 3; do look "$1"; dc "$1" 'pad button x 100' >/dev/null; wait_for 4 menu_open "$1" ContainerMenu && { sleep 2; return 0; }; done; void "the $1 could not open the box: $(menus "$1")"; }
shut() { local i; for i in 1 2 3; do menu_open "$1" ContainerMenu || return 0; dc "$1" 'pad button b 100' >/dev/null; sleep 1.2; done; void "the $1's menu stayed open"; }
none_of() { local i; for i in $GUN $AMMO; do dc "$1" "console player.removeitem $i 9999" >/dev/null; done; sleep 0.5; }
_access() { dc "$1" "storage rule $BOX" | grep -q " access=$2"; }
rule() {   # rule everyone|owner: the host, the box's owner, says it
	dc host "storage rule $BOX $1" | grep -q asked || void "the host could not ask for the rule"
	if [ "$1" = owner ]; then wait_for 10 _access vm shut || void "the box was not shut to the friend: $(dc vm "storage rule $BOX")"
	else wait_for 10 eval "! _access vm shut" || void "the box stayed shut to the friend"; fi
}
_holds() { [ "$(n_box "$1" "${3:-$GUN}")" = "$2" ]; }
empty() { local i; for i in host vm; do shut $i; done; opened host; for i in $GUN $AMMO; do dc host "storage take $BOX $i 9999" >/dev/null; done; sleep 2; shut host; none_of host; none_of vm
	_holds host 0 && _holds host 0 "$AMMO" || void "the box was not emptied: $(dc host "contents $BOX" | cut -c1-160)"; }
stock() {   # stock <guns> [ammo]: the host's own, through the menu
	dc host "console player.additem $GUN $1" >/dev/null; [ -z "${2:-}" ] || dc host "console player.additem $AMMO $2" >/dev/null; sleep 1
	opened host; dc host "storage put $BOX $GUN $1" >/dev/null; [ -z "${2:-}" ] || dc host "storage put $BOX $AMMO $2" >/dev/null; sleep 2; shut host
	_holds host "$1" || void "the box holds $(n_box host) guns, not $1"
}
away() { local i; for i in 1 2 3 4; do dc vm 'pad stick r 1 0 700' >/dev/null; sleep 1.2; _on_box vm || return 0; done; void "the friend could not look away"; }
_viewed() { dc vm storage | grep -qE "viewing=0*${BOX#"${BOX%%[!0]*}"}\\(quick list\\) "; }
_unviewed() { dc vm storage | grep -q 'viewing=- '; }
looks() { dc vm storage | grep -oE ' looks=[0-9]+' | cut -d= -f2; }
seen() { look vm; wait_for 4 _viewed || bad "the look opened no view"; wait_for 6 _holds vm "$1" || bad "the friend's copy shows $(n_box vm) guns, the host's box holds $(n_box host)"; }
_shot_there() { vmssh 'Test-Path C:\F4MP\shot.png' | grep -q True; }
shot() {
	vmssh 'Remove-Item C:\F4MP\shot.png -ErrorAction SilentlyContinue' >/dev/null
	vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-Shot -Exe 'C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe' -Arguments '-NoProfile -WindowStyle Hidden -File C:\\F4MP\\vmshot.ps1'" >/dev/null
	wait_for 20 _shot_there && sleep 0.5 && scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/shot.png" "$REPRO_OUT/$1.png" 2>/dev/null
	[ -s "$REPRO_OUT/$1.png" ] && say "picture: $REPRO_OUT/$1.png" || say "no picture $1"
}
case $STEP in
setup)
	need_session
	dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; dc host 'rules set sharedStorage on' >/dev/null; sleep 6
	dc vm rules | grep -q 'sharedStorage=true' || void "the rule did not reach the friend"
	dc host 'rules set storageGear on' >/dev/null; sleep 2
	for w in host vm; do dc $w 'storage gear' | grep -q 'gear=on' || void "the $w's game did not turn weapons and armor on: $(dc $w 'storage gear')"; done
	sleep 4; rule everyone; empty; dc vm "console $BOX.removeallitems" >/dev/null; stock 2 20; away; say "LOOK: setup ok" ;;
look)
	seen 2; _holds vm 20 "$AMMO" || bad "the friend's copy shows $(n_box vm "$AMMO") ammo"
	shot look
	away; wait_for 2 _unviewed || bad "the view is still open"; _holds vm 0 && _holds vm 0 "$AMMO" || bad "something of the host's stayed after the look"
	seen 2; away; say "LOOK: look: seen twice, gone after each; the host's box holds $(n_box host)" ;;
take)
	seen 2; dc vm 'pad button a 100' >/dev/null; sleep "$SETTLE"
	t=$(($(n_has vm) + $(n_box host))); a=$(($(n_has vm "$AMMO") + $(n_box host "$AMMO")))
	say "LOOK: take: the friend has $(n_has vm) guns and $(n_has vm "$AMMO") ammo, the host's box $(n_box host) and $(n_box host "$AMMO")"
	[ "$t $a" = "2 20" ] && [ "$(($(n_has vm) + $(n_has vm "$AMMO")))" -gt 0 ] || bad "not one row taken once"
	g=$(n_box host); seen "$g"; dc vm 'pad button a 60' >/dev/null; dc vm 'pad stick r 1 0 700' >/dev/null; sleep "$SETTLE"; away
	t=$(($(n_has vm) + $(n_box host))); a=$(($(n_has vm "$AMMO") + $(n_box host "$AMMO")))
	say "LOOK: take and away: the friend has $(n_has vm) and $(n_has vm "$AMMO"), the host's box $(n_box host) and $(n_box host "$AMMO")"
	[ "$t $a" = "2 20" ] && _holds vm 0 && _holds vm 0 "$AMMO" || bad "one too many or too few" ;;
own)
	empty; stock 1; away; l=$(looks); look vm; wait_for 4 _viewed && _holds vm 1 && [ "$(looks)" -gt "$l" ] || void "a look at the box without the friend's gun opened no view: nothing would be proven"
	away; wait_for 3 _unviewed || void "the view is still open"; dc vm "console $BOX.additem $GUN 1" >/dev/null; sleep 2; _holds vm 1 || void "the friend's copy holds $(n_box vm), not their one gun"; l=$(looks)
	for i in 1 2 3; do look vm; sleep 3; _viewed && bad "look $i opened a view"; _holds vm 1 || bad "look $i: the friend's copy holds $(n_box vm)"; away; done
	say "LOOK: own: three looks, $(($(looks) - l)) views; the friend's own gun lies there, the host's box holds $(n_box host)"
	[ "$(looks)" = "$l" ] && _holds host 1 && [ "$(n_has vm)" = 0 ] || bad "something moved"
	dc vm "console $BOX.removeallitems" >/dev/null; sleep 1 ;;
shut)
	empty; stock 1; rule owner; rmark vm shut; look vm; sleep 3; _viewed && bad "a view of a box shut to them"; _holds vm 0 || bad "their copy shows something"
	h=$(rhud vm | cut -c1-160); say "LOOK: shut: after the look the HUD says: $h"
	dc vm 'pad button a 100' >/dev/null; sleep 2; say "LOOK: shut: after A: $(rhud vm | cut -c1-160)"; _holds host 1 && [ "$(n_has vm)" = 0 ] || bad "something moved"
	sleep 6; dc vm 'pad button x 100' >/dev/null; sleep 2; say "LOOK: shut: after X: $(rhud vm | cut -c1-160)"; shot shut; shut vm; rule everyone ;;
save)
	empty; stock 2 20; seen 2; h=$(n_has vm); rmark vm save; dc vm "console save $SAVE" >/dev/null
	_saved() { rsince vm save | grep -qE "Save: .* written \\("; }; wait_for 25 _saved || void "no save was written"
	wait_for 6 _viewed || bad "the look did not come back after the save"
	rmark vm load; dc vm 'net leave' >/dev/null; sleep 4; dc vm "console load $SAVE" >/dev/null
	for i in 1 2 3 4 5 6 7 8; do sleep 2; rsince vm load | grep -q "Save: loading " && break; dc vm controls | grep -qE "stack=0,1,2|stack=[0-9,]*1,2" && { plug vm; dc vm "pad button a 120" >/dev/null; }; done
	rsince vm load | grep -q "Save: loading " || void "the load did not begin: $(menus vm)"
	sleep 10; wait_ingame vm 60; say "LOOK: save: loaded alone, the box holds $(n_box vm) guns and $(n_box vm "$AMMO") ammo, the friend $(n_has vm)"
	[ "$(n_box vm) $(n_box vm "$AMMO") $(n_has vm)" = "0 0 $h" ] || bad "the save holds something of the host's" ;;
cost) away; dc vm 'perf reset' >/dev/null; sleep 20; say "LOOK: cost with no list up: $(dc vm 'perf Storage looks' | cut -c1-200)" ;;
clean) rule everyone; empty
	vmssh "Remove-Item -LiteralPath '${VM_SAVES//\//\\}\\$SAVE.fos','${VM_SAVES//\//\\}\\$SAVE.f4se' -ErrorAction SilentlyContinue" >/dev/null
	say "LOOK: clean: $(dc host "storage rule $BOX")" ;;
*) echo "usage: storage-look.sh setup|look|take|own|shut|save|cost|clean"; exit 2 ;;
esac
exit 0
