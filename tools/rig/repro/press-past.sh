#!/bin/bash
# press-past.sh: E goes past a friend to the chest behind them.
#
# CLAIM    With a friend between our player and a chest the prompt names the chest and E opens it. With nothing behind the friend, or a wall
#          between the friend and the chest, the prompt names the friend and E opens the window to give them something.
# COVERS   PickPast.h, PickPastHook.cpp (the picker's second run), Puppets.cpp's press on a friend, Trades.cpp's window.
# SCENE    Sanctuary, on open ground. Set-up by console: the friend stands FRIEND_AT units in front of the host, a toolbox (00059A9A, empty) at
#          CHEST_AT units on the same line, and for the wall's part a piece of wall WALL_AT units off.
# HAPPENED The friend's body was between them (each part first shows that the crosshair reached the friend with `presspast off`).
# CHECK    The HUD's prompt, which container menu opened (the give window logs its own line), and `presspast`'s counters.
# BREAK    `presspast off` is how 0.49.1 did it: the same press opens the give window.
# BACK     The toolbox and the wall are deleted by console.
# WALL=<base id of a solid wall, 8 hex digits>   needed for the wall's part. Without it that part is not run, and the verdict says so.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 600; need_session
BOX=00059A9A; WALL=${WALL:-}; FRIEND_AT=${FRIEND_AT:-70}; WALL_AT=${WALL_AT:-100}; CHEST_AT=${CHEST_AT:-120}; BAD=""; MADE=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
body() { dc host 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2; }
in_menu() { menu_open host ContainerMenu; }
out_menu() { ! in_menu; }
shut() { dc host "pad button b 100" >/dev/null; wait_for 6 out_menu || verdict VOID "the host's window did not close"; dc host "pad unplug" >/dev/null; }
back() { local r; in_menu && dc host "pad button b 100" >/dev/null; dc host "pad unplug" >/dev/null; dc host "presspast on" >/dev/null; for r in $MADE; do gone "$r"; done; }
gone() { dc host "console $1.disable" >/dev/null; dc host "console $1.markfordelete" >/dev/null; }
on_end back
move() { local a; for a in "x $2" "y $3" "z $4"; do dc "$1" "console ${5:-player}.setpos $a" >/dev/null; done; sleep 1; }
# on_line <units>: the spot that far in front of the host, on the line the scene is laid along
on_line() { awk -v x="$HX" -v y="$HY" -v a="$YAW" -v d="$1" 'BEGIN { a *= atan2(0, -1) / 180; printf "%.0f %.0f", x + d * sin(a), y + d * cos(a) }'; }
toolboxes() { dc host containers | grep -oE "FF[0-9A-F]{6} 'Toolbox'" | cut -d' ' -f1 | sort; }

dc host "draw off" >/dev/null; dc vm "draw off" >/dev/null; sleep 1
P=$(dc host pos); HX=$(field "$P" x); HY=$(field "$P" y); HZ=$(field "$P" z); YAW=${YAW:-0}
[ -n "$HZ" ] || verdict VOID "the host's place isn't known ($P)"
# shellcheck disable=SC2046
move vm $(on_line "$FRIEND_AT") "$HZ"; sleep 3
B=$(body); [ -n "$B" ] || verdict VOID "the host's game shows no body of the friend"
B0=$(toolboxes); dc host "console player.placeatme $BOX" >/dev/null; sleep 2
C=$(comm -13 <(echo "$B0") <(toolboxes) | head -1); [ -n "$C" ] || verdict VOID "the toolbox was not made"; MADE=$C
# shellcheck disable=SC2046
move host $(on_line "$CHEST_AT") "$HZ" "$C"
say "set-up (console): the friend's body $B ${FRIEND_AT} u in front of the host, the toolbox $C ${CHEST_AT} u, on one line"

# press <label>: one real E along the look at where the toolbox stands. OPENED: box, give or nothing; PROMPT
press() {
	dc host "turnto $C 300 aim" >/dev/null; sleep 1; rcross host; PROMPT=$CROSS_NAME; rmark host press; rkey host "$VK_E" 100
	if wait_for 5 in_menu; then rsince host press | grep -q 'Trades: the window asked for' && OPENED=give || OPENED=box; else OPENED=nothing; fi
	say "$1: the prompt '$PROMPT', E opened $OPENED ($(dc host presspast))"; [ "$OPENED" = nothing ] || shut; sleep 1
}
is_box() { grep -qi toolbox <<<"$PROMPT"; }
# places: where the host, the friend's body, the toolbox and the wall ($W) stand in the host's game
places() { local r; say "places: the host $(dc host pos | cut -c1-120)"; for r in "$B" "$C" ${W:-}; do say "  $(dc host "refinfo $r" | cut -c1-240)"; done; }
# in_the_way <label>: with the old way the same press must find the friend, or the scene shows nothing
in_the_way() {
	dc host "presspast off" >/dev/null; dc host "turnto $C 300 aim" >/dev/null; sleep 1; rcross host; say "$1: with presspast off the prompt is '$CROSS_NAME'"
	places; dc host "presspast on" >/dev/null; [ -n "$CROSS_NAME" ] && ! grep -qi toolbox <<<"$CROSS_NAME"
}

in_the_way "a chest behind the friend" || verdict VOID "the friend isn't between the host and the toolbox"
press "a chest behind the friend"
is_box || bad "the prompt named '$PROMPT', not the toolbox behind the friend"; [ "$OPENED" = box ] || bad "E opened $OPENED, not the toolbox behind the friend"

WALLSAID="the wall's part was not run (no WALL given)"; NOWALL=""; W=""
if [ -n "$WALL" ]; then
	S0=$(dc host "refs 36 400" | grep -oE 'FF[0-9A-F]{6}' | sort -u); dc host "console player.placeatme $WALL" >/dev/null; sleep 2
	W=$(comm -13 <(echo "$S0") <(dc host "refs 36 400" | grep -oE 'FF[0-9A-F]{6}' | sort -u) | head -1); [ -n "$W" ] || verdict VOID "$BAD the wall $WALL was not made"; MADE="$MADE $W"
	# shellcheck disable=SC2046
	move host $(on_line "$WALL_AT") "$HZ" "$W"; dc host "console $W.setangle z $YAW" >/dev/null; sleep 1
	if in_the_way "a wall between"; then
		press "a wall between"; WALLSAID="a wall keeps the chest behind it"
		is_box && bad "the prompt named the toolbox through a wall"; [ "$OPENED" = give ] || bad "with a wall behind the friend E opened $OPENED, not the window to give"
	else
		NOWALL=1; WALLSAID="the wall's part was not reached: the wall or a step aside kept the crosshair off the friend (see places)"
	fi
	gone "$W"
fi

# Nothing behind: the toolbox is taken away, the look goes to the friend
dc host "console $C.disable" >/dev/null; sleep 1; dc host "turnto $B 300 aim" >/dev/null; sleep 1; rcross host; PROMPT=$CROSS_NAME
rmark host press; rkey host "$VK_E" 100
if wait_for 5 in_menu; then rsince host press | grep -q 'Trades: the window asked for' && OPENED=give || OPENED=another; shut; else OPENED=nothing; fi
say "nothing behind the friend: the prompt '$PROMPT', E opened $OPENED"; [ "$OPENED" = give ] || bad "with nothing behind the friend E opened $OPENED, not the window to give"
say "the picker: $(dc host presspast)"
[ -z "$BAD" ] || verdict YES "$BAD ($WALLSAID)"
[ -z "$NOWALL" ] || verdict VOID "the chest behind a friend and the friend alone went as said, but $WALLSAID"
verdict NO "the chest behind a friend opens and the prompt names it; with nothing there the give window opens; $WALLSAID"
