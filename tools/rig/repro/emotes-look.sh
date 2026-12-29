#!/bin/bash
# emotes-look.sh: the ten emotes under "More emotes" (PR #1261), picked from the multiplayer list as a player picks them, and filmed.
# CLAIM    Each plays on the player and on their stand-in; a pose goes from its way in to its loop without standing up and lasts; the key ends it
#          by its way out, moving ends it at once; the player walks freely after each.
# SCENE    Open ground. First the friend's (the VM's) own player in third person, then the host's stand-in seen by the friend: only the VM's screen can be filmed.
# RESULT   Clips to be judged by eye; checked here: the log lines of each file, how it ended, and the walk after it.
# REPRO: NO all of that held (exit 0). YES something did not (exit 1). VOID the scene was not made (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 1080; need_session; BAD=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
back() { local w; for w in host vm; do dc $w "mpmenu close" >/dev/null; dc $w "pad unplug" >/dev/null; done; dc vm "mouse wheel 480" >/dev/null; }; on_end back
fetch() { local i; for i in $(seq 1 25); do scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/$1.mp4" 2>/dev/null; ffprobe -v error "$REPRO_OUT/$1.mp4" >/dev/null 2>&1 && { say "clip $1.mp4"; return 0; }; sleep 1; done; say "clip $1: none"; }
film() { bash "$STAGE/film/vmrec.sh" "$1" >/dev/null 2>&1; sleep 2.5; }
cam() { dc vm controls | grep -oE 'camera=[0-9]+' | head -1 | cut -d= -f2; }
press() {   # press <who> <label>: that button of the page now open
	local i n b; for i in 1 2 3 4 5 6 7 8 9 10; do b=$(dc $1 mpmenu | sed -n "s/.*buttons='\([^']*\)'.*/\1/p"); n=$(tr '|' '\n' <<<"$b" | grep -nxF -- "$2" | head -1 | cut -d: -f1); [ -n "$n" ] && { dc $1 "mpmenu press $((n - 1))" >/dev/null; return 0; }; sleep 0.3; done
	bad "$1: no button '$2' in '$b'"; return 1; }
pick() { dc $1 "hotkeys press togetherlist" >/dev/null; press $1 "More emotes" && press $1 "$2"; }
emotes() { rlog $1 400 | grep -a 'Emotes: ' | tail -"$2" | sed 's/^.*Emotes: //' | cut -c1-170; }
free() { local p d; sleep 0.5; p=$(pos_of $1); dc $1 'pad stick l 0 1 900' >/dev/null; sleep 1.3; d=$(dist_xy "$p" "$(pos_of $1)"); dc $1 'pad unplug' >/dev/null; is_int "$d" && [ "$d" -ge 60 ] && say "  free after $2: walked $d units" || bad "after $2 $1's player walked only ${d:-?} units"; dc $1 'pad stick l 0 -1 900' >/dev/null; sleep 1.3; dc $1 'pad unplug' >/dev/null; }
# one <who> <clip> <label> <film seconds> <gesture's seconds | 0: a pose, ended by the key after 9 s>
one() {
	local l want; say "---- $1: $3"; film "$4"; pick $1 "$3" || return
	if [ "$5" = 0 ]; then sleep 9; dc $1 "hotkeys press together" >/dev/null; sleep 6.5; want=3; else sleep "$5"; want=1; fi
	l=$(emotes $1 $((want + 1))); say "$l"; [ "$(grep -c 'our player plays .*: asked' <<<"$l")" = $want ] && grep -q "over after .*: it is done" <<<"$l" || bad "$1: $3 did not play its $want file(s) to the end"
	if [ $1 = host ]; then l=$(rlog vm 400 | grep -a 'Emotes: player .*figure plays' | tail -$want | sed 's/^.*Emotes: //' | cut -c1-170); say "$l"; [ "$(grep -c ': asked' <<<"$l")" = $want ] || bad "the stand-in did not play $3"; fi
	fetch "$2"; free $1 "$3"
}
all() { one $1 $2salute "Salute" 9 6; one $1 $2nod "Nod" 8 5; one $1 $2shake "Shake your head" 8 5; one $1 $2boo "Boo" 11 8; one $1 $2victory "Victory" 17 13.5
	one $1 $2sit "Sit on the ground" 21 0; one $1 $2push-ups "Push-ups" 21 0; one $1 $2pray "Kneel and pray" 21 0; one $1 $2hands-up "Hands up" 21 0; one $1 $2cower "Cower" 21 0; }

for w in host vm; do dc $w "god on" >/dev/null; dc $w 'draw off' >/dev/null; dc $w 'sneak off' >/dev/null; done
for i in 1 2 3; do dc host "setpos 00000014 -79918 90040 7890 180" >/dev/null; dc vm "setpos 00000014 -79918 89820 7890 0" >/dev/null; sleep 2; done
say "host $(dc host pos)"; say "vm $(dc vm pos)"
for i in 1 2 3 4 5; do [ "$(cam)" != 0 ] && break; dc vm focus >/dev/null; dc vm "mouse wheel -120" >/dev/null; sleep 1.2; done; [ "$(cam)" != 0 ] || verdict VOID "the friend's camera did not go to third person"
all vm own-

say "---- W while sitting ends it at once"; film 14; pick vm "Sit on the ground"; sleep 7; p=$(pos_of vm); rkey vm 0x57 1500; sleep 1.8; d=$(dist_xy "$p" "$(pos_of vm)"); say "W held 1.5 s while sitting: moved $d units"
l=$(emotes vm 1); say "$l"; grep -q 'over after' <<<"$l" && ! grep -q 'it is done' <<<"$l" || bad "walking did not end the pose"; is_int "$d" && [ "$d" -ge 60 ] || bad "W moved the sitting player only ${d:-?} units"; fetch own-sit-walk

say "==== the host's stand-in, seen by the friend"
for i in 1 2 3 4 5; do [ "$(cam)" = 0 ] && break; dc vm focus >/dev/null; dc vm "mouse wheel 480" >/dev/null; sleep 1.2; done
for i in 1 2; do dc host "setpos 00000014 -79918 90000 7890 180" >/dev/null; dc vm "setpos 00000014 -79918 89820 7890 0" >/dev/null; sleep 2; done
S=$(dc vm 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); dc vm "turnto $S 300 aim" >/dev/null; sleep 1
all host figure-
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "all ten were played, ended and filmed, on the player and on the stand-in"
