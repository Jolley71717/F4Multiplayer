#!/bin/bash
# storage-gear-switch.sh <step>: the host's F1 menu switch for weapons and armor in shared storage (plans/storage-gear-switch.plan).
#   before  the switch off: a gun in each game's own copy of the box, and neither sees the other's
#   on      the host presses the row: both games' halves come on, and the friend's gun goes in as they open the box
#   mine    the host opens the box, and lets nobody else use it by the menu's page: the friend's gun goes back to them
#   all     everyone again by the same page: the friend's gun goes in as they look
#   off     the host presses it again: the row says Off, and everything goes on as it was
#   home    after the session was hosted again: the friend's gun is theirs, the host's stays and isn't shown to them
#   clean   the box emptied
# Real: the menu's rows (dev mpmenu press: the PC is locked) and every opening of the box. By the dev channel: the two guns.
# Each line begins "GEAR: <step>". Exit 0: as it should be, 1: not, 2: VOID (the scene was never reached).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 480
STEP=${1:-}; BOX=${BOX:-00086214}; BENCH=${BENCH:-000250FE}; GUN=${GUN:-00004822}; SETTLE=${SETTLE:-6}; ROW='^Weapons and armor too'
void() { say "GEAR: $STEP VOID: $*"; exit 2; }
bad() { say "GEAR: $STEP WRONG: $*"; exit 1; }
n_box() { dc "$1" "storage count $BOX $GUN" | grep -oE 'holds [0-9]+' | cut -d' ' -f2; }
n_has() { dc "$1" "storage count $BOX $GUN" | grep -oE 'player [0-9]+' | cut -d' ' -f2; }
_holds() { [ "$(n_box "$1")" = "$2" ]; }
_half() { dc "$1" 'storage gear' | grep -q "gear=$2"; }
opened() { local i; for i in 1 2 3; do rwalk "$1" "$BOX" 110 >/dev/null; dc "$1" "activate $BOX" >/dev/null; wait_for 5 menu_open "$1" ContainerMenu && { sleep "$SETTLE"; return 0; }; done; void "the $1 could not open the box: $(menus "$1")"; }
on_end dc host "pad unplug"; on_end dc vm "pad unplug"; on_end dc host "mpmenu close"
shut() { local i; for i in 1 2 3; do menu_open "$1" ContainerMenu || return 0; dc "$1" 'pad button b 100' >/dev/null; sleep 1.5; done; void "the $1's menu stayed open"; }
labels() { dc host mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
press() { local i=0 l; local IFS='|'; for l in $(labels); do [[ $l =~ $1 ]] && { dc host "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done; return 1; }
row() { labels | tr '|' '\n' | grep -E "$ROW"; }
switch_() {   # switch_ <On|Off>: the host's row in Session options
	local p; dc host "mpmenu close" >/dev/null; sleep 1; dc host "mpmenu panel" >/dev/null; sleep 1.5; press '^Settings$' && press '^Session options' || void "no Session options in the host's menu: $(labels)"
	for p in '[Ll]oot' '[Ss]ettlement'; do press "$p" && [ -n "$(row)" ] && break; done
	[ -n "$(row)" ] || void "the host's menu has no such row: $(labels)"
	[[ $(row) == *": $1"* ]] || press "$ROW"; say "GEAR: $STEP: the host's row: $(row)"; [[ $(row) == *": $1"* ]] || bad "the row does not say $1"; dc host "mpmenu close" >/dev/null; sleep 1
}
access() {   # access <choice>: the host's page of who may use the box they opened last
	dc host "mpmenu close" >/dev/null; sleep 1; dc host "mpmenu panel" >/dev/null; sleep 1.5; press '^Who can use' || void "no page for the box in the host's menu: $(labels)"
	press "$1" || void "no such choice: $(labels)"; sleep 1; say "GEAR: $STEP: the host's page: $(labels)"; dc host "mpmenu close" >/dev/null; sleep 1
}
state() { say "GEAR: $STEP: box $(n_box host)/$(n_box vm), host $(n_has host), friend $(n_has vm)"; }

case $STEP in
before)
	need_session; dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 6
	_half host off && _half vm off || void "weapons and armor are in shared storage already: $(dc host 'storage gear') $(dc vm 'storage gear')"
	for w in host vm; do for p in player "$BOX"; do dc $w "console $p.removeitem $GUN 9999" >/dev/null; done; dc $w "console $BOX.additem $GUN 1" >/dev/null; done; sleep 2
	opened vm; state; _holds vm 1 && _holds host 1 || bad "not one in each copy"; shut vm ;;
on)
	switch_ On; wait_for 15 eval '_half host on && _half vm on' || bad "a game's half did not come on: $(dc host 'storage gear') $(dc vm 'storage gear')"; sleep "$SETTLE"
	opened vm; state; _holds host 2 && _holds vm 2 || bad "the friend's gun is not in the host's box, or not shown"; shut vm; sleep 2; _holds host 2 && _holds vm 0 || bad "after the menu closed: box $(n_box host)/$(n_box vm)" ;;
mine)
	opened host; shut host; access '^Only me'; wait_for 15 eval "dc vm 'storage rule $BOX' | grep -q access=shut" || bad "the friend may still use it: $(dc vm "storage rule $BOX")"
	wait_for 40 _holds host 1 || { state; bad "the friend's gun did not leave the host's box"; }
	opened vm; state; _holds host 1 && _holds vm 1 || bad "the friend sees the host's gun, or theirs is gone"; shut vm ;;
all)
	opened host; shut host; access '^Everyone'; wait_for 15 eval "dc vm 'storage rule $BOX' | grep -qv access=shut" || bad "the friend still may not use it"
	opened vm; state; _holds host 2 && _holds vm 2 || bad "not both guns in the one box"; shut vm ;;
off)
	switch_ Off; sleep 5; _half host on && _half vm on || bad "it went off while the session runs"
	opened vm; state; _holds host 2 && _holds vm 2 || bad "something changed"; shut vm ;;
home)
	_half vm off || bad "the friend's half is on: $(dc vm 'storage gear')"
	wait_for 40 eval '_holds host 1 && _holds vm 1' || { state; bad "the friend's gun did not come home"; }
	opened vm; state; _holds vm 1 && _holds host 1 || bad "the host's gun is shown, or one is gone"; shut vm ;;
clean) for w in host vm; do dc $w "console $BOX.removeitem $GUN 9999" >/dev/null; done; sleep 2; state ;;
*) echo "usage: storage-gear-switch.sh before|on|mine|all|off|home|clean"; exit 2 ;;
esac
exit 0
