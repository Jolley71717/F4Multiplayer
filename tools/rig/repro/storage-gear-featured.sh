#!/bin/bash
# storage-gear-featured.sh <step>: a featured weapon (the Broadsider has the FeaturedItem keyword) in shared storage
# (plans/storage-gear-featured.plan). In every step the gun is counted in both games: one in all.
#   setup  the settlement made the host's (console), shared storage with weapons and armor on, none of the gun in the box or the pockets
#   put    the host gets one (console) and puts it in the box: the host's box holds it
#   take   the friend opens the box, sees it there and takes it: the box is empty for both, the friend has it
#   back   the friend opens the box again (nothing in it), puts the gun back: the host's box holds it, the friend has none
#   look   the friend opens the box once more: one gun there, and the host takes it out: the host has it, the box is empty for both
#   clean  the gun gone
# Real: every opening and closing of the box. By the dev channel: the moves (`storage put` and `take`, as the menu makes them) and the
# gun. The game shows such an item as it comes into the pockets (ExamineMenu) and stands still until that is closed: closed by its hide.
# Each line begins "FEATURED: <step>". Exit 0: as it should be, 1: not, 2: VOID (the scene was never reached).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 420
STEP=${1:-}; BOX=${BOX:-00086214}; BENCH=${BENCH:-000250FE}; GUN=${GUN:-000FD11B}; NAME=${NAME:-Broadsider}; SETTLE=${SETTLE:-6}
void() { say "FEATURED: $STEP VOID: $*"; exit 2; }
bad() { say "FEATURED: $STEP WRONG: $*"; exit 1; }
n_box() { dc "$1" "storage count $BOX $GUN" | grep -oE 'holds [0-9]+' | cut -d' ' -f2; }
n_has() { dc "$1" "storage count $BOX $GUN" | grep -oE 'player [0-9]+' | cut -d' ' -f2; }
state() { say "FEATURED: $STEP: box $(n_box host)/$(n_box vm), host $(n_has host), friend $(n_has vm)"; }
# are <host's box> <host> <friend>: with no menu open
are() { [ "$(n_box host) $(n_has host) $(n_has vm)" = "$1 $2 $3" ]; }
shown() { local i; sleep 1.5; for i in 1 2 3; do menu_open "$1" ExamineMenu || return 0; dc "$1" 'menu ExamineMenu hide' >/dev/null; sleep 1.5; done; void "the $1's look at the gun stayed open: $(menus "$1")"; }
opened() { local i; for i in 1 2 3; do rwalk "$1" "$BOX" 110 >/dev/null; dc "$1" "activate $BOX" >/dev/null; wait_for 5 menu_open "$1" ContainerMenu && { sleep "$SETTLE"; return 0; }; done; void "the $1 could not open the box: $(menus "$1")"; }
shut() { local i; for i in 1 2 3; do menu_open "$1" ContainerMenu || return 0; dc "$1" 'pad button b 100' >/dev/null; sleep 1.5; done; void "the $1's menu stayed open: $(menus "$1")"; }
none() { local w; for w in host vm; do dc $w "console player.removeitem $GUN 99" >/dev/null; dc $w "console $BOX.removeitem $GUN 99" >/dev/null; done; sleep 2; }
on_end dc host "pad unplug"; on_end dc vm "pad unplug"

case $STEP in
setup)
	need_session; dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; dc host 'rules set sharedStorage on' >/dev/null; sleep 6
	dc host 'rules set storageGear on' >/dev/null; sleep 3
	for w in host vm; do dc $w 'storage gear' | grep -q 'gear=on' || void "weapons and armor are not on in the $w's game: $(dc $w 'storage gear')"; done
	none; opened host; shut host; opened vm; shut vm; state; are 0 0 0 && [ "$(n_box vm)" = 0 ] || void "the gun is there already" ;;
put)
	dc host "console player.additem $GUN 1" >/dev/null; shown host; [ "$(n_has host)" = 1 ] || void "the host has no $GUN after additem"
	dc host "itemmods $GUN" | grep -qi "$NAME" || dc host "contents 00000014" | grep -qi "$NAME" || say "FEATURED: put: the game doesn't name $GUN here; look that it is the $NAME"
	opened host; dc host "storage put $BOX $GUN 1" >/dev/null; sleep "$SETTLE"; shut host; state; are 1 0 0 || bad "not one in the host's box" ;;
take)
	opened vm; n=$(n_box vm); say "FEATURED: take: the friend's menu shows $n"; [ "$n" = 1 ] || { shut vm; bad "the friend doesn't see the one gun"; }
	dc vm "storage take $BOX $GUN 1" >/dev/null; shown vm; sleep "$SETTLE"; shut vm; state; are 0 0 1 && [ "$(n_box vm)" = 0 ] || bad "not one, the friend's" ;;
back)
	opened vm; n=$(n_box vm); say "FEATURED: back: the friend's menu shows $n"; [ "$n" = 0 ] || { shut vm; bad "the box shows $n after the gun was taken"; }
	dc vm "storage put $BOX $GUN 1" >/dev/null; sleep "$SETTLE"; shut vm; state; are 1 0 0 && [ "$(n_box vm)" = 0 ] || bad "not one in the host's box" ;;
look)
	opened vm; n=$(n_box vm); say "FEATURED: look: the friend's menu shows $n"; shut vm; [ "$n" = 1 ] || bad "the friend doesn't see the one gun"
	opened host; dc host "storage take $BOX $GUN 1" >/dev/null; shown host; sleep "$SETTLE"; shut host; state; are 0 1 0 || bad "not one, the host's"
	opened vm; n=$(n_box vm); shut vm; [ "$n" = 0 ] || bad "the friend's menu shows $n after the host took it" ;;
clean) none; state ;;
*) echo "usage: storage-gear-featured.sh setup|put|take|back|look|clean"; exit 2 ;;
esac
exit 0
