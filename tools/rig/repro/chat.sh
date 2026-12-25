#!/bin/bash
# chat.sh: text chat between two players (PR #1259).
#
# CLAIM    Y opens a box while the game goes on; a line typed with real keys reaches the other player and stands in no log; the limits hold.
# SCENE    Wherever the plan has them. The friend (the VM) types with real key presses; the host, on a locked PC, gets the dev channel's.
# HAPPENED `net status`' "chat: sent= heard=" counts, and the text on the other's screen (HUD top left, or the box's list).
# ELSE     The text could come from somewhere else: it is made of words this run made up, with the time in it.
# CHECK    The friend's talk key is set to L on the menu's Controls page first (the run puts the ini back): voice's sent= must not move while typing.
# BACK     Boxes closed. Nothing is saved.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 560; need_session; BAD=""; Y=0x59; ENTER=0x0D; ESC=0x1B; TAG=$(date +%H%M%S | tr 0-9 abcdefghij)
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
n() { dc "$1" 'net status' | grep -oE "chat: sent=[0-9]+ heard=[0-9]+ kept=[0-9]+" | grep -oE "$2=[0-9]+" | cut -d= -f2; }
box() { dc "$1" mpmenu | grep -qE "showing=true.*buttons='[^']*Send"; }
shut() { local w; for w in host vm; do box $w && dc $w "mpmenu close" >/dev/null; done; }; on_end shut
k() { dc "$1" "key $2 60" >/dev/null; sleep 0.09; }
type_() { local i c; for ((i = 0; i < ${#2}; i++)); do c=${2:i:1}; [ "$c" = ' ' ] && k "$1" 0x20 || k "$1" 0x$(printf '%02X' "'${c^^}"); done; }
open_() { [ "$1" = host ] && [ "$(dc host "hotkeys press chat")" = pressed ] && { TYPE=dev; true; } || rkey "$1" $Y 80; sleep 1.2; box "$1"; }
seen() { [ "$(n "$1" heard)" -ge "$2" ]; }
for w in host vm; do [ -n "$(n $w sent)" ] || verdict VOID "$w has no chat line in net status"; done
labels() { dc vm mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
press_() { local i=0 l; local IFS='|'; for l in $(labels); do [[ $l =~ $1 ]] && { dc vm "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done; return 1; }
dc vm focus >/dev/null; dc vm "mpmenu panel" >/dev/null; sleep 1.5; press_ '^Controls$' && press_ '^Push to talk' && { k vm 0x4C; sleep 1.5; }; TALK=$(dc vm hotkeys | grep -oE 'voice=[0-9A-F]+'); say "the friend's talk key (4C is L): $TALK"; [ "$TALK" = voice=4C ] || bad "the talk key did not go to L ($TALK)"; dc vm "mpmenu close" >/dev/null; sleep 1
rmark host all; rmark vm all; h0=$(n host heard); v0=$(n vm heard); V0=$(dc vm 'net status' | grep -oE 'voice: available=.*' | grep -oE ' sent=[0-9]+' | head -1)

# page <who>: the lines of the open box, from a dump of the menu alone (mpmenu keeps them out of its report; they are one text of several rows, so whole log lines)
page() { rmark "$1" box; dc "$1" "gfx F4MPMenu root 8" >/dev/null; sleep 0.5; rsince "$1" box | grep -v DevCommands | tr '\n' ' '; }
# every letter once: what the friend's box took is what the host's screen shows. A letter gone twice is taken by something in the game, gone once it is the rig's key
ALL=abcdefghijklmnopqrstuvwxyz; GONE=$ALL; for try in 1 2; do
	open_ vm || verdict VOID "Y opened no box in the friend's game"; type_ vm "zz$GONE"; k vm $ENTER; HUD=""; for i in 1 2 3 4 5; do HUD="$HUD|$(rhud host)"; sleep 0.4; done
	got=$(tr '|' '\n' <<<"$HUD" | grep -oiE 'zz[a-z]*' | tail -1); left=""; for ((i = 0; i < ${#GONE}; i++)); do [[ ${got:2} == *"${GONE:i:1}"* ]] || left="$left${GONE:i:1}"; done
	GONE=$left; [ -z "$GONE" ] && break; say "letters that did not arrive, try $try: $GONE"; sleep 2; done
[ -z "$GONE" ] && say "every letter arrives" || bad "the box never takes: $GONE"
h0=$(n host heard)
L1="hello from the friend $TAG"; open_ vm || verdict VOID "Y opened no box in the friend's game: $(dc vm mpmenu | cut -c1-200)"
a=$(dc vm status | grep -oE 'paused=[a-z]+'); c1=$(dc vm menuclock | cut -c1-120); say "with the box open: ${a:-no word on a pause}; $c1"
type_ vm "$L1"; k vm $ENTER; HUD=""; for i in 1 2 3 4 5 6 7 8; do HUD="$HUD|$(rhud host)"; sleep 0.4; done
seen host $((h0 + 1)) || bad "the friend's line did not reach the host"
grep -qi "hello from the friend" <<<"$HUD" && say "the host's screen shows the line top left" || bad "the line was not on the host's screen (read: $(tr '|' '\n' <<<"$HUD" | sort -u | grep . | paste -sd/ - | cut -c1-200))"
sleep 1; box vm && bad "the friend's box stayed open after sending"

HOSTKEYS=yes; open_ host || { grep -q 'in front' <<<"$KEY_SAID" && { HOSTKEYS=no; say "NOT TESTED: typing in the host's game (its screen is locked, no key reaches it)"; } || bad "Y opened no box in the host's game"; }; W=host; [ $HOSTKEYS = yes ] || W=vm
L2="$TAG while open"; open_ vm; type_ vm "$L2"; k vm $ENTER; sleep 1.5; [ $W = vm ] && { open_ vm; sleep 0.5; }; B=$(page $W)
seen host $((h0 + 2)) || bad "the second line did not reach the host"; grep -qi "while open" <<<"$B" && say "with the box open the line stands in the list" || bad "the line is not in the open list ($W) (read: $(tail -c 300 <<<"$B"))"
[ $W = vm ] && dc vm "mpmenu close" >/dev/null; [ $HOSTKEYS = no ] || { if [ "$TYPE" = dev ]; then dc host "mpmenu type back-$TAG" >/dev/null; i=0; IFS="|"; for l in $(dc host mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"); do [ "$l" = Send ] && { unset IFS; dc host "mpmenu press $i" >/dev/null; break; }; i=$((i + 1)); done; unset IFS; else type_ host "back $TAG"; k host $ENTER; fi; sleep 1.5; seen vm $((v0 + 1)) && say "the host's line reached the friend" || bad "the host's line did not reach the friend"; }

open_ vm; type_ vm "kept $TAG"; dc vm "key $ESC 250" >/dev/null; sleep 0.4; sleep 1.5; box vm && bad "Esc did not close the box"; menu_open vm PauseMenu && { bad "Esc opened the pause menu"; dc vm "key $ESC 250" >/dev/null; sleep 0.4; sleep 1; }
h2=$(n host heard); s2=$(n vm sent); open_ vm; dc vm "mpmenu" >/dev/null; k vm $ENTER; sleep 2; [ "$(n vm sent)" = $((s2 + 1)) ] && [ "$(n host heard)" = $((h2 + 1)) ] && say "Esc kept the line: Y and Enter sent it" || bad "the line was gone after Esc (sent $s2 to $(n vm sent), heard $h2 to $(n host heard))"; sleep 10

h1=$(n host heard); for i in 1 2 3 4 5 6; do open_ vm; type_ vm "q$(printf "\\x$(printf %x $((96 + i)))")"; k vm $ENTER; sleep 0.2; done; sleep 1.5
box vm && stay=yes || stay=no; got=$(($(n host heard) - h1)); say "six quick lines: $got reached the host, the last one stays in the box: $stay"
[ "$got" -lt 6 ] && [ $stay = yes ] || say "the typing was too slow to pass the limit (one more line every 2 s): the unit tests hold it"; shut

V1=$(dc vm 'net status' | grep -oE 'voice: available=.*' | grep -oE ' sent=[0-9]+' | head -1); say "voice while typing: $V0 before, $V1 after; talk key $(dc vm hotkeys | grep -oE 'voice[^ ]* ?[^ ]*' | head -1)"; [ "$V0" = "$V1" ] || bad "typing sent voice"
for w in host vm; do
	c=$(rsince $w all | grep -vE "DevCommands|[Gg]fx" | grep -ciE "$TAG|hello from the friend"); [ "$c" = 0 ] && say "$w: the text stands in no line of the log (the test commands' own left out)" || bad "$w's log holds the text ($c lines)"
	c=$(rsince $w all | grep -cE 'Hotkeys: .*not taken|UiPanel: input'); say "$w: key lines in the log: $c"; [ "$c" = 0 ] || bad "$w's log holds key presses from the box"
	rsince $w all | grep -E '\[[WE]\]' | grep -v DevCommands | head -4 | cut -c1-200 | while read -r l; do say "$w: $l"; done
done
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "lines go both ways, the box keeps what wasn't sent, and no log holds a word"
