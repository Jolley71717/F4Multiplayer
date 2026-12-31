#!/bin/bash
# hug-look.sh: the first look at a hug made of the game's own animation files, and at a hand held at a place (dev commands idlefile and armpose, PR #1255).
# CLAIM    `idlefile` plays CoupleHolding's files on an NPC, on our player and on a friend's stand-in, over and over, and `stop` ends them; `armpose` holds a hand.
# SCENE    All in the friend's game, whose screen can be filmed: two NPCs of its own stand 39 units apart, looked at from the side.
# RESULT   Clips and numbers for a person to judge; REPRO NO: every part was played and filmed. A set-up that fails is said and the next part goes on.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 840; need_session
W=vm; BASE=${BASE:-0020A57B}; BAD=""; A=""; B=""; C='Actors\Character\Animations\Furniture\CoupleHolding'; V='Actors\Character\Animations\Furniture\HandingOutVaultSuit'
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
back() { local r w; for w in host vm; do dc $w "console 0001CA7D.enable" >/dev/null; done; dc $W "idlefile 14 stop" >/dev/null; dc $W "armpose 14 off" >/dev/null; for r in $A $B; do dc $W "armpose $r off" >/dev/null; dc $W "puppet $r 0" >/dev/null; dc $W "remove $r" >/dev/null; done; dc $W "pad unplug" >/dev/null; }
on_end back
# fetch <name>: the VM's recording once it is whole (the recorder starts some seconds late, so when it ends isn't known)
fetch() { local i; for i in $(seq 1 25); do scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/$1.mp4" 2>/dev/null; ffprobe -v error "$REPRO_OUT/$1.mp4" >/dev/null 2>&1 && { say "clip $1: $REPRO_OUT/$1.mp4"; return 0; }; sleep 2; done; bad "no clip $1"; }
film() { bash "$STAGE/film/vmrec.sh" "${2:-5}" >/dev/null 2>&1; sleep "${2:-5}"; fetch "$1"; }
play() { say "idlefile $1 ...\\$(tail -c 32 <<<"$2"): $(dc $W "idlefile $1 $2")"; }
npc() { local r c; r=$(dc $W "spawn $BASE 200" | grep -oE 'ref=[0-9A-F]+' | head -1 | cut -d= -f2); [ -n "$r" ] && { sleep 1.5; for c in "setav aggression 0" "setghost 1"; do dc $W "console $r.$c" >/dev/null; done; dc $W "puppet $r 1" >/dev/null; echo "$r"; }; }   # out of its own control, so that it stays and faces as it is put
put() { dc $W "setpos $1 $2 $3 $Z $4" >/dev/null; }
hook() { rlog $W 1500 | grep 'IdleFile:' | tail -"$1" | cut -c1-200 | while read -r l; do say "$l"; done; }
view() { local i c; for i in 1 2 3 4 5; do c=$(dc $W controls | grep -oE 'camera=[0-9]+' | head -1 | cut -d= -f2)   # first|third: the mouse wheel until `controls` says so
	if [ "$1" = first ]; then [ "$c" = 0 ] && return 0; else [ -n "$c" ] && [ "$c" != 0 ] && return 0; fi
	dc $W focus >/dev/null; dc $W "mouse wheel $([ "$1" = third ] && echo -120 || echo 480)" >/dev/null; sleep 1.2; done; return 1; }

at() { awk -v a="$1" -v b="$2" 'BEGIN { printf "%.0f", a + b }'; }
gone() { local w i; for i in 1 2 3; do for w in host vm; do dc $w "setpos 0001CA7D $(at "$X" 2000) $(at "$Y" 1700) $(at "$Z" 60) 0" >/dev/null; dc $w "console 0001CA7D.disable" >/dev/null; done; sleep 1; done; }   # Codsworth kills them at sight and floats before the camera; switched off he may come back, so far off too
dc $W "god on" >/dev/null; dc $W "sneak off" >/dev/null; dc $W "draw off" >/dev/null; P=$(dc $W pos); X=$(field "$P" x); Y=$(field "$P" y); Z=$(awk -v z="$(field "$P" z)" 'BEGIN { printf "%.0f", z + 10 }')
gone
A=$(npc); B=$(npc); [ -n "$A" ] && [ -n "$B" ] || verdict VOID "no two NPCs were made"
if [ "$1" = pair ]; then   # the files turn the bodies: NPC1 looks to the west, NPC2 to the east, so they stand in a line from west to east, seen from the south
	for r in $A $B; do say "$(dc $W "nopush $r on")"; done   # or their bodies push each other apart while they hold each other (PR #1255)
	for try in "39 5" "39 -5"; do read -r D O <<<"$try"; put $B "$X" "$(at "$Y" 170)" 0; put $A "$(at "$X" "$D")" "$(at "$Y" $((170 + O)))" 0; sleep 2; dc $W "pad stick r 0.2 0 100" >/dev/null; sleep 0.6; dc $W "pad unplug" >/dev/null; dc $W "turnto $A 300 aim" >/dev/null; sleep 1
		say "---- $D apart, $O to the side"; dc $W "idlefile $A $C\\NPC1\\SyncIdle.hkx" >/dev/null & dc $W "idlefile $B $C\\NPC2\\SyncIdle.hkx" >/dev/null; wait $!; hook 2; film "pair${D}_$O" 6; for r in $A $B; do dc $W "idlefile $r stop" >/dev/null; done; done
	for r in $A $B; do dc $W "nopush $r off" >/dev/null; done; dc $W gamekeys > "$REPRO_OUT/gamekeys.txt"; say "the keys the game leaves free: $(head -1 "$REPRO_OUT/gamekeys.txt")"
	[ -z "$BAD" ] || verdict YES "$BAD"; verdict NO "the pair was filmed in two places: to be judged by eye"
fi
stand() { put $A "$(at "$X" 170)" "$(at "$Y" -20)" 0; put $B "$(at "$X" 175)" "$(at "$Y" 19)" 0; sleep 2; dc $W "pad stick r 0.2 0 100" >/dev/null; sleep 0.6; dc $W "pad unplug" >/dev/null; dc $W "turnto $A 300 aim" >/dev/null; sleep 1; }
stand; say "two NPCs, looked at from the side: $(dc $W "refinfo $A" | grep -oE '(^| )(x|y|z|rz)=[^ ]*' | paste -sd' ' -) / $(dc $W "refinfo $B" | grep -oE '(^| )(x|y|z|rz)=[^ ]*' | paste -sd' ' -)"

say "---- 1 and 3: the holding pair, both at once, then the pose, then the end"
play $A "$C\\NPC1\\SyncIdle.hkx"; play $B "$C\\NPC2\\SyncIdle.hkx"; hook 2; film hold 8
play $A "$C\\NPC1\\PoseA_Idle1.hkx"; play $B "$C\\NPC2\\PoseA_Idle1.hkx"; film pose 5
for r in $A $B; do say "stop: $(dc $W "idlefile $r stop")"; done; film stopped 4
play $A "Meshes\\$C\\NPC1\\SyncIdle.hkx"; film with-meshes 4; dc $W "idlefile $A stop" >/dev/null
say "---- 4: handing out the suit"
stand; play $A "$V\\NPC1\\SyncIdle.hkx"; play $B "$V\\NPC2\\SyncIdle.hkx"; film suit 6; for r in $A $B; do dc $W "idlefile $r stop" >/dev/null; done
say "---- 5: a hand held at a place"
stand; I=$(dc $W "refinfo $A"); AT="$(field "$I" x) $(at "$(field "$I" y)" 40) $(at "$(field "$I" z)" 110)"; say "the hand's place: $AT, the NPC: $(field "$I" x) $(field "$I" y) $(field "$I" z)"; dc $W "armpose $A right $AT" >/dev/null; sleep 2; say "$(dc $W armpose)"; film arm 5; say "$(dc $W armpose)"; say "off: $(dc $W "armpose $A off")"; film arm-off 4
say "---- 2: on the host's stand-in, then on our own player"
S=$(dc $W 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); dc $W "turnto $S 300 aim" >/dev/null; sleep 1; play "$S" "$C\\NPC1\\SyncIdle.hkx"; film stand-in 5; say "stop: $(dc $W "idlefile $S stop")"
dc $W "sneak off" >/dev/null; view third || say "the camera did not go to third person: $(dc $W controls | grep -oE 'camera=[0-9]+')"; sleep 1
play 14 "$C\\NPC1\\SyncIdle.hkx"; film player 6; say "stop: $(dc $W "idlefile 14 stop")"; film player-stopped 4
view first; hook 9
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "all parts were played and filmed: to be judged by eye"
