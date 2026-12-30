#!/bin/bash
# roof-terminal.sh use <who>: that player, standing at the terminal on Fort Hagen's roof, opens it with the pad and picks its entry, which
#   opens the roof's doors, or closes them when they stand open: the terminal shows one entry at a time. Exit 0: the doors' own script says
#   the other of open and closed than before. 1: it doesn't. 2: the terminal's menu never opened.
# roof-terminal.sh flight <who> <seconds>: where that game's airship effect is, now and that much later. Exit 0: it moved.
# roof-terminal.sh stage <who> <questHex> <n> yes|no: whether that stage is done in that game.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
TERM_REF=000BF413; DOOR=000BF414; EFFECT=0019537C; WHO=${2:?who}
door() { dc "$WHO" "scriptvars $DOOR Default2StateActivator isOpen" | grep -oE "isOpen=(true|false)" | cut -d= -f2; }
place() { dc "$WHO" "describe $EFFECT" | grep -oE '\b(x|y|z|pos|3d)=\(?[-0-9.,a-z]+\)?' | paste -sd' ' -; }
case ${1:-} in
use)
	before=$(door); say "TERMINAL: $WHO: the doors open before: ${before:-?}"
	dc "$WHO" 'pad stick r 0.3 0 200' >/dev/null; sleep 1.5   # the press a pad starts with is lost, and the idle camera sees nothing
	for i in 1 2 3; do
		dc "$WHO" "aimat $TERM_REF" >/dev/null; sleep 1.2
		say "TERMINAL: $WHO looks at $(dc "$WHO" crosshair | cut -c1-100)"
		dc "$WHO" crosshair | grep -q "$TERM_REF" || continue
		dc "$WHO" 'pad button a 250' >/dev/null; wait_for 8 menu_open "$WHO" TerminalMenu && break
	done
	menu_open "$WHO" TerminalMenu || { say "TERMINAL: $WHO: the menu never opened (menus $(dc "$WHO" menus | cut -c1-120))"; exit 2; }
	sleep 8; dc "$WHO" 'pad button a 120' >/dev/null; sleep 3   # once: the text is typed out by then, and a second press would undo the first
	for i in 1 2 3 4; do menu_open "$WHO" TerminalMenu || break; dc "$WHO" 'pad button b 120' >/dev/null; sleep 2; done
	for t in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15; do sleep 1; after=$(door); [ -z "$after" ] || [ "$after" = "$before" ] || break; done   # the menu holds the game still: only now do the doors move
	say "TERMINAL: $WHO: the doors open after: ${after:-?}"; [ -n "$before" ] && [ -n "$after" ] && [ "$after" != "$before" ] ;;
flight)
	a=$(place); sleep "${3:?seconds}"; b=$(place); say "FLIGHT: $WHO: $a, then $b"; [ -n "$a" ] && [ -n "$b" ] && [ "$a" != "$b" ] ;;
stage)
	r=$(dc "$WHO" "stages $3"); say "STAGE: $WHO: $(cut -c1-160 <<<"$r")"
	if grep -qE "done\([0-9]+\)=([0-9]+,)*0*$4(,| |$)" <<<"$r"; then [ "$5" = yes ]; else [ "$5" = no ]; fi ;;
*) sed -n 2,7p "$0"; exit 2 ;;
esac
