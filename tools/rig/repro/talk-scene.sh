#!/bin/bash
# talk-scene.sh: does a talk keep its choices with people in a street chat under the crosshair? A part of talk-scene.plan.
#     bash tools/rig/repro/talk-scene.sh [seconds to wait for a chat, 420]
# The host stands in Diamond City's market until two people there start a chat of their own (no command starts one: startquest on
# their quests does nothing in a fresh world). Then, by console: the host in front of Arturo Rodriguez, and one of the two beside
# him, so that both are in view. His talk is opened by the dev channel, as the crosshair is on the other one. The answer is the pad's.
# The game shows a talk's choices only with the speaker's face in view, chat or no chat: so once the chat's scene was tried, the host
# turns to his face, and answers.
# YES: our player got the chat's scene, or no choices came after it. NO: kept out of it, choices shown, out by a pressed answer. VOID:
# no chat in the time, never on them, or their chat ended before the talk was open.
REPRO_NAME=talk-scene; REPRO_YES_EXIT=1
. "$(dirname "$0")/lib.sh"
need_session
WAIT=${1:-420}; A=2CB9; OWN=00004E1E   # Arturo, and the scene of his greeting
d() { dc host dialogue; }
chats() { dc host 'scenes 9000' | tr ';' '\n' | grep -oE "[0-9A-F]{8} '[^']*' scene=[0-9A-F]{8} sceneFlags=[0-9A-F]+" | grep -v "$OWN\\|^00002CB9\\|^00002F1F\\|^00002F21"; }   # nor Piper and Nat, who can't be moved out of theirs
refused() { field "$(d)" scenesRefused; }
on_them() { dc host "crosshair $N" | grep -q '^ok'; }
chatting() { chats | grep -q "^$N .*scene=$SCENE "; }
out() { d | grep -q 'dialogueMenu=false .*playerScene=00000000'; }
# the idle camera (controls camera=1, after a while without a stick) looks at nobody: a nudge of the stick ends it
first_person() { local i c; for i in 1 2 3 4; do c=$(dc host controls | grep -oE "camera=[0-9]+"); case $c in camera=0) return 0 ;; camera=1) dc host "pad stick r 0.6 0 150" >/dev/null; sleep 0.6 ;; *) dc host "pad button back 100" >/dev/null; sleep 1.5 ;; esac; done; return 1; }
aim_them() { local k; for k in 0 1 2 3 0 1; do dc host "aimat $N 300 try $k" >/dev/null; sleep 0.4; on_them && return 0; done; return 1; }

dc host "console player.moveto $A -300 -400 0" >/dev/null; sleep 8
dc host "refinfo $A" | grep -q ' 3d=true ' || verdict VOID "Arturo isn't loaded"
rmark host talk
tries=0; end=$((SECONDS + WAIT)); opened=
while [ $SECONDS -lt $end ] && [ -z "$opened" ]; do
	list=$(chats); [ -n "$list" ] || { sleep 1.5; continue; }
	N=$(head -1 <<<"$list" | cut -c1-8); SCENE=$(head -1 <<<"$list" | grep -oE 'scene=[0-9A-F]{8}' | cut -d= -f2)
	tries=$((tries + 1)); say "a chat: $(paste -sd';' <<<"$list")"
	dc host "console player.moveto $A 150 0 0" >/dev/null; sleep 0.6; first_person
	dc host "console $N.moveto $A 0 65 0" >/dev/null; sleep 0.5
	aim_them || { say "never on $N"; dc host "console player.moveto $A -300 -400 0" >/dev/null; sleep 4; continue; }
	chatting || { say "their chat ended first"; dc host "console player.moveto $A -300 -400 0" >/dev/null; sleep 4; continue; }
	say "on $N with their chat on, our player: $(d | grep -oE 'playerScene=[0-9A-F]+')"
	dc host "activate $A" >/dev/null; wait_for 4 eval 'd | grep -q "dialogueMenu=true"' && chatting && opened=yes
	[ -n "$opened" ] || { say "the talk didn't open while they chatted"; dc host "console player.moveto $A -300 -400 0" >/dev/null; sleep 6; }
done
[ -n "$opened" ] || verdict VOID "no chat to use in ${WAIT}s ($tries tried)"

# 8 s of looking at them: whose scene our player is in
given=; choices=; pressed=; seen=0
state() { x=$(d); say "$1: playerScene=$(field "$x" playerScene) allowInput=$(field "$x" allowInput) shown=$(field "$x" shown) refused=$(field "$x" scenesRefused) $(dc host controls | grep -oE "camera=[0-9]+")"; [ "$(field "$x" playerScene)" = "$SCENE" ] && given=yes; }
for i in $(seq 1 8); do
	c=no; on_them && c=yes; ch=no; chatting && ch=yes; [ $c$ch = yesyes ] && seen=$((seen + 1))
	state "on them=$c, chatting=$ch"; [ $seen -ge 2 ] && [ "$(refused)" != 0 ] && break
	[ $c = yes ] || { first_person; dc host "console $N.moveto $A 0 65 0" >/dev/null; sleep 0.4; aim_them; }   # they walk off: put back beside him
	sleep 0.4
done
# then his face, and the choices
face() { first_person; dc host "turnto $A 200" >/dev/null; sleep 0.3; dc host 'console player.setangle x 3' >/dev/null; }
face
for i in $(seq 1 20); do
	state "on Arturo's face"; [ "$(field "$x" allowInput)" = true ] && { choices=yes; break; }
	[ $((i % 5)) = 0 ] && face
	sleep 1
done

say "answering with the pad (B, not interested)"
for i in $(seq 1 25); do
	out && break
	x=$(d); [ "$(field "$x" allowInput)" = true ] && { dc host 'pad button b 120' >/dev/null; pressed=yes; sleep 1.5; }
	[ $((i % 4)) = 0 ] && face
	sleep 1
done
rkeep host talk
rsince host talk | grep 'Dialogue: ' | cut -c1-260 | while read -r l; do say "log: $l"; done
stall=$(rsince host talk | grep -c 'Dialogue: ended a conversation')
[ -n "$given" ] && verdict YES "our player was put in scene $SCENE"
[ $seen -ge 1 ] || verdict VOID "the crosshair wasn't on them while they chatted with the talk open"
[ "$(refused)" != 0 ] || verdict VOID "nothing was refused and the scene never given: the game didn't try"
[ -n "$choices" ] || verdict YES "no choices came"
[ "$stall" = 0 ] || verdict YES "the stall guard ended the talk"
out && [ -n "$pressed" ] || verdict YES "a pressed answer didn't end the talk: $(d | cut -c1-200)"
verdict NO "kept out of $SCENE ($(refused) refused), choices shown once on his face, out by a pressed answer"
