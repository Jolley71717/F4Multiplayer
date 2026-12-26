#!/bin/bash
# robot-look.sh: the name a player gave a robot, looked at on a friend's screen (PR #1170): over its health bar and as it is looked at.
# CLAIM    None checked beyond the names the game gives: pictures for a person to look at.
# SCENE    Set-up by the console and the dev channel, said so: the host's robot is placeatme of 01001EED, recruited, named Sprocket, and hurt.
# REPRO: NO the friend's copy has the name and the clips were made (exit 0). YES it has not (exit 1). VOID no robot (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 240; need_session
fetch() { local i; for i in $(seq 1 25); do scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/$1.mp4" 2>/dev/null; ffprobe -v error "$REPRO_OUT/$1.mp4" >/dev/null 2>&1 && { say "clip $1.mp4"; return 0; }; sleep 1; done; say "clip $1: not made"; }
bots() { dc $1 'actors 4000' | tr ';' '\n' | grep -F 'Automatron' | grep -oE '[0-9A-F]{8}' ; }
old=" $(bots host | tr '\n' ' ') "; dc host "console player.placeatme 01001EED 1" >/dev/null; H=""
for i in $(seq 1 10); do sleep 1; for r in $(bots host); do case "$old" in *" $r "*) ;; *) H=$r;; esac; done; [ -n "$H" ] && break; done; [ -n "$H" ] || verdict VOID "no robot in the host's game"
dc host "console cqf Followers \"FollowersScript.SetCompanion\" $H 1 1 1" >/dev/null; dc host "npcname $H Sprocket" >/dev/null
HS=""; for i in $(seq 1 30); do HS=$(rlog host 600 | grep -aoE "Spawns: sharing $H \(base [0-9A-F]{8}\) as FF[0-9A-F]{6}" | tail -1 | grep -oE 'FF[0-9A-F]{6}$'); [ -n "$HS" ] && break; sleep 1; done; [ -n "$HS" ] || verdict VOID "the robot is not shared"
C=""; for i in $(seq 1 30); do C=$(dc vm "gap $HS 0 0" | grep -oE 'a=[0-9A-F]{8}' | cut -d= -f2); [ -n "$C" ] && [ "$C" != 00000000 ] && break; sleep 1; done; [ -n "$C" ] || verdict VOID "no copy in the friend's game"
ok=0; for i in $(seq 1 45); do dc vm "npcname $C" | grep -q 'shown=.Sprocket' && { ok=1; break; }; sleep 1; done; say "the friend's copy $C: $(dc vm "npcname $C" | cut -c1-160)"
dc vm "draw off" >/dev/null; sleep 1; rwalk vm $C 80; say "the friend stands $(dc vm "gap 00000014 $C" | grep -oE "gap=[0-9]+") from it"; dc host "console $H.damageactorvalue health 40" >/dev/null; sleep 1; say "hurt: $(dc host "refinfo $H" | grep -oE 'hp=[0-9.]+ permHp=[0-9.]+' | head -1)"
# the host out of the way (its name was in the crosshair) and first person, or the crosshair is beside what is looked at
h=$(dc host pos); dc host "setpos 00000014 $(awk -v x="$(field "$h" x)" "BEGIN { printf \"%.0f\", x - 400 }") $(field "$h" y) $(field "$h" z)" >/dev/null; for i in 1 2 3 4 5; do dc vm controls | grep -q "camera=0" && break; dc vm focus >/dev/null; dc vm "mouse wheel 480" >/dev/null; sleep 1.2; done
bash "$STAGE/film/vmrec.sh" 14 >/dev/null 2>&1; for i in 1 2 3 4 5 6; do dc vm "turnto $C 200 aim" >/dev/null; sleep 1.7; done; fetch robot-bar
[ $ok = 1 ] && verdict NO "the friend's copy is named; the clip is for a person to look at"
verdict YES "the friend's copy never got the name"
