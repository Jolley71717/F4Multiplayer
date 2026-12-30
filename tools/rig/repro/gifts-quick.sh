#!/bin/bash
# gifts-quick.sh <step>: a gun the host puts in a container, seen and taken by the friend from the quick list, without its menu.
#   setup  the container emptied, none of the gun on either player, the host's gun given, the friend beside the container
#   look   the friend looks at it: the gun is in the list; looks away: it is gone; looks again: it is back
#   save   the friend saves while the list shows it and loads that save: no copy is in the save
#   menu   X on the list opens the menu with the gun in it, B goes back to the list, which has it too
#   travel the friend is sent far away while the list shows it, and comes back: no copy stayed
#   take   A on the list takes it: one in all, with the friend
#   both   another gun, and both press A at the same moment: one in all
#   npc    another gun, and somebody else in the friend's game takes it while the list shows it: theirs, and it lies there no more
#   clean  none left
# The gun is given with the dev channel's own moves (gifts view, put, close: the menu's transfer). The looks and the presses are real.
# Each line begins "QUICK: <step>". Exit 0: as it should be, 1: not, 2: VOID (the scene was never reached).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
STEP=${1:-}; BOX=${BOX:-00086214}; ITEM=${ITEM:-00004822}; SAVE=${SAVE:-F4MPRigQuick}
NPC=${NPC:-0001CA7D}   # Codsworth, in Sanctuary
void() { say "QUICK: $STEP VOID: $*"; exit 2; }
bad() { say "QUICK: $STEP WRONG: $*"; dc host gifts; dc vm gifts; exit 1; }
n_box() { dc "$1" "gifts count $BOX $ITEM" | grep -oE 'holds [0-9]+' | cut -d' ' -f2; }
n_has() { dc "$1" "gifts count $BOX $ITEM" | grep -oE 'player [0-9]+' | cut -d' ' -f2; }
lying() { dc "$1" gifts | grep -oE ' lying=[0-9]+' | cut -d= -f2; }
plug() { dc "$1" 'pad stick l 0 0 300' >/dev/null; sleep 1.5; }   # the press a pad starts with is lost
awake() { local i; for i in 1 2 3; do dc "$1" controls | grep -q ' camera=1' || return 0; dc "$1" 'pad stick r 0.4 0 300' >/dev/null; sleep 1.5; done; }
_on_box() { dc "$1" crosshair | grep -q "$BOX"; }
_listed() { dc "$1" gifts | grep -qE "viewing=0*${BOX#"${BOX%%[!0]*}"}\(quick list\) copies=1 "; }
_unviewed() { dc "$1" gifts | grep -q 'viewing=- copies=0 '; }
_lies() { [ "$(lying "$1")" = "$2" ]; }
_joined() { dc vm 'net status' | grep -q 'status=joined'; }
# look <who>: beside the container with the crosshair on it
look() {
	local a; _ropen_look "$1" "$BOX" aim; _ropen_near || rwalk "$1" "$BOX" 110
	plug "$1"; awake "$1"
	for a in aim "aim 15" "aim -15" aim; do _ropen_look "$1" "$BOX" "$a"; wait_for 3 _on_box "$1" && return 0; done
	void "$1 never had the crosshair on it: $(dc "$1" crosshair | cut -c1-80)"
}
away() { local i; for i in 1 2 3 4; do dc "$1" 'pad stick r 1 0 700' >/dev/null; sleep 1.2; _on_box "$1" || return 0; done; void "$1 could not look away"; }
none_of() { dc "$1" "console player.removeitem $ITEM 99" >/dev/null; sleep 0.5; }
give() {   # the host's gun into the container
	local was; was=$(lying vm)
	dc host "console player.additem $ITEM 1" >/dev/null; sleep 1
	dc host "gifts view $BOX" >/dev/null; dc host "gifts put $BOX $ITEM 1" >/dev/null; sleep 2; dc host 'gifts close' >/dev/null
	wait_for 10 _lies vm $((was + 1)) || void "the host's gun was not given: $(dc host gifts)"
}
judge() {   # one gun in all: with a player, or lying and in nobody's container once they look away
	local h v l; h=$(n_has host); v=$(n_has vm); l=$(lying host)
	say "QUICK: $STEP $1: host $h, friend $v, lying $l; $(dc vm gifts | grep -oE '(taken|received|takenFirst|givenBack|giveFailed|copyMissing|dupRisk|ownRefused)=[0-9]+' | paste -sd' ' -)"
	[ "$h $v $l" = "$2" ] || bad "want $2"
}
case $STEP in
setup)
	dc host gifts | grep -q 'gifts=on' || void "the host's rule is off"
	for w in host vm; do dc $w "console $BOX.removeallitems" >/dev/null; none_of $w; done; sleep 2
	[ "$(lying host)" = 0 ] || void "gifts from before: $(dc host 'gifts list' | head -3)"
	give; away vm 2>/dev/null; look vm; say "QUICK: setup ok" ;;
look)
	look vm; wait_for 4 _listed vm || bad "the list doesn't show it"
	[ "$(n_box vm) $(n_box host)" = "1 0" ] || bad "the container holds $(n_box vm) for the friend, $(n_box host) for the host"
	away vm; wait_for 2 _unviewed vm && [ "$(n_box vm)" = 0 ] || bad "a copy stayed after the look"
	look vm; wait_for 4 _listed vm || bad "the second look doesn't show it"; judge "looked twice" "0 0 1" ;;
save)
	look vm; wait_for 4 _listed vm || bad "the list doesn't show it"
	rmark vm save; dc vm "console save $SAVE" >/dev/null
	_saved() { rsince vm save | grep -qE "Save: .* written \\("; }; wait_for 25 _saved || void "no save was written"
	wait_for 4 _listed vm || bad "the list lost it after the save"
	rmark vm load; dc vm 'net leave' >/dev/null; sleep 2; dc vm "console load $SAVE" >/dev/null
	for i in 1 2 3 4 5 6 7 8; do sleep 2; rsince vm load | grep -q "Save: loading " && break; dc vm controls | grep -qE "stack=0,1,2|stack=[0-9,]*1,2" && { plug vm; dc vm "pad button a 120" >/dev/null; }; done
	rsince vm load | grep -q "Save: loading " || void "the load did not begin: $(menus vm)"
	sleep 10; wait_ingame vm 60
	[ "$(n_box vm) $(n_has vm)" = "0 0" ] || bad "the save holds a copy: container $(n_box vm), friend $(n_has vm)"
	say "QUICK: save: the loaded save holds none" ;;
menu)
	_joined || void "the friend isn't in the session"
	wait_for 20 _lies vm 1 || bad "the gift is not told to the friend who came back"
	look vm; wait_for 4 _listed vm || bad "the list doesn't show it"
	dc vm 'pad button x 100' >/dev/null; wait_for 4 menu_open vm ContainerMenu || void "X did not open the menu"
	sleep 1; dc vm gifts | grep -qE 'viewing=[0-9A-F]+ copies=1 ' || bad "the menu doesn't have it"
	[ "$(n_box vm)" = 1 ] || bad "the menu holds $(n_box vm)"
	dc vm 'pad button b 100' >/dev/null; sleep 1.5; menu_open vm ContainerMenu && void "B did not close the menu"
	look vm; wait_for 4 _listed vm || bad "the list doesn't show it after the menu"; [ "$(n_box vm)" = 1 ] || bad "the list holds $(n_box vm)"; judge "menu and back" "0 0 1" ;;
travel)
	look vm; wait_for 4 _listed vm || bad "the list does not show it"
	dc vm "console coc DmndValentines01" >/dev/null; sleep 8; wait_ingame vm 60; sleep 2
	dc vm gifts | grep -q "viewing=- copies=0 " || bad "the view is still open far away"
	dc vm "console coc SanctuaryExt" >/dev/null; sleep 8; wait_ingame vm 60; sleep 3
	[ "$(n_box vm) $(n_has vm)" = "0 0" ] || bad "a copy stayed: container $(n_box vm), friend $(n_has vm)"
	say "QUICK: travel: $(dc vm gifts | grep -oE "(copyMissing|strays|offThread)=[0-9/]+" | paste -sd" " -)"
	judge "sent away and back" "0 0 1" ;;
take)
	look vm; wait_for 4 _listed vm || bad "the list doesn't show it"
	dc vm 'pad button a 100' >/dev/null; sleep 5; judge "the friend pressed A" "0 1 0"
	[ "$(n_box vm) $(n_box host)" = "0 0" ] || bad "one is still in the container" ;;
both)
	none_of vm; none_of host; give; look host; look vm; plug host; plug vm
	{ wait_for 4 _listed host && wait_for 4 _listed vm; } || bad "not in both lists"
	bash "$RIG/dcfast.sh" race 0 'pad button a 100' 'pad button a 100' >/dev/null; sleep 7
	h=$(n_has host); v=$(n_has vm); [ $((h + v)) = 1 ] || bad "host $h, friend $v"
	judge "both pressed A" "$h $v 0" ;;
npc)
	none_of vm; none_of host; dc vm "console $NPC.removeitem $ITEM 99" >/dev/null; sleep 1
	dc vm "gifts count $NPC $ITEM" | grep -q 'holds 0' || void "the friend's game has no $NPC: $(dc vm "gifts count $NPC $ITEM")"
	give; look vm; wait_for 4 _listed vm || bad "the list doesn't show it"
	dc vm "console $BOX.removeallitems $NPC" >/dev/null; sleep 5
	say "QUICK: npc: $(dc vm gifts | grep -oE '(taken|takenByNpc|received|copyMissing|dupRisk)=[0-9]+' | paste -sd' ' -)"
	judge "somebody else took it" "0 0 0"
	[ "$(dc vm "gifts count $NPC $ITEM" | grep -oE 'holds [0-9]+')" = "holds 1" ] || bad "they don't have it"
	[ "$(n_box vm) $(n_box host)" = "0 0" ] || bad "one is still in the container"
	dc vm "console $NPC.removeitem $ITEM 99" >/dev/null ;;
clean) none_of host; none_of vm
	# (the step save made it: left there, the next run would find it changed)
	vmssh "Remove-Item -LiteralPath '$(_vm_win "$VM_SAVES")\\$SAVE.fos','$(_vm_win "$VM_SAVES")\\$SAVE.f4se' -ErrorAction SilentlyContinue" >/dev/null
	say "QUICK: clean: $(dc host gifts | cut -c1-120)" ;;
*) echo "usage: gifts-quick.sh setup|look|save|menu|travel|take|both|npc|clean"; exit 2 ;;
esac
exit 0
