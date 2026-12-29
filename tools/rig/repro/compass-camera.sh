#!/bin/bash
# compass-camera.sh: a friend's marker on the compass follows the camera in third person, as the game's own compass does.
#
# CLAIM    With the camera turned away from a body that stands still, the marker moves by as much as the camera turned.
# SCENE    The VM's player stands still in third person, no weapon out, the camera turned by the mouse until the friend is on the
#          compass and the camera is at least 25 degrees off the body. A person looks at the pictures.
# HAPPENED The camera's way is proven by the game itself: a step forward turns the body to where the camera looks. The marker must
#          be where it was, and the body's new angle the heading the marker used.
# REPRO: NO as said. YES the marker is off, by how much. VOID the scene was not reached.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 300
T=vm; F=host; VK_W=0x57
mark() { dc $T 'net status' | grep -oE "marks=[^ ]*" | cut -d= -f2 | tr ',' '\n' | grep -E "^$ID:" | cut -d: -f2; }
heading() { dc $T 'net status' | grep -oE 'compass: heading=[-0-9.]+' | cut -d= -f2; }
body() { field "$(dc $T 'refinfo 00000014')" rz; }
off() { awk -v a="$1" -v b="$2" 'BEGIN { d = a - b; while (d > 180) d -= 360; while (d < -180) d += 360; printf "%.0f", d < 0 ? -d : d }'; }
want() {   # where the marker belongs for a compass turned to $1: the way to the friend, 3.02 a degree, kept inside 148 (Compass.cpp)
	local p r; p=$(dc $T pos); r=$(dc $F pos)
	awk -v x="$(field "$p" x)" -v y="$(field "$p" y)" -v a="$(field "$r" x)" -v b="$(field "$r" y)" -v h="$1" \
		'BEGIN { d = atan2(a - x, b - y) * 57.29578 - h; while (d > 180) d -= 360; while (d < -180) d += 360; d *= 3.02; if (d > 148) d = 148; if (d < -148) d = -148; printf "%.1f", d }'
}
near() { awk -v a="$1" -v b="$2" -v m="$3" 'BEGIN { d = a - b; exit !(d <= m && d >= -m) }'; }

need_session
ID=$(dc $T party | grep -oE '\[friend [0-9]+ cell' | head -1 | grep -oE '[0-9]+'); is_int "$ID" || verdict VOID "no number of the host's player in the VM's game"
[ -n "$(mark)" ] || verdict VOID "the VM's compass has no marker for the host: $(dc $T 'net status' | grep -oE 'compass: [^;]{0,120}')"
dc $T focus >/dev/null; dc $T 'draw off' >/dev/null; sleep 1.5
for i in 1 2 3 4 5; do c=$(dc $T controls | grep -oE 'camera=[0-9]+' | head -1 | cut -d= -f2); [ -n "$c" ] && [ "$c" != 0 ] && break; dc $T 'mouse wheel -120' >/dev/null; sleep 1.2; done
[ -n "$c" ] && [ "$c" != 0 ] || verdict VOID "the camera isn't in third person"
PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh start 40 | while read -r l; do say "$l"; done

# The host walks off first: next to each other, a single step changes the way to the friend by many degrees.
dc $F "pad stick l 0 0 300" >/dev/null; sleep 1.5; dc $F "pad stick l 0 1 4000" >/dev/null; sleep 5.5; dc $F "pad unplug" >/dev/null
far=$(awk -v a="$(field "$(dc $T pos)" x)" -v b="$(field "$(dc $T pos)" y)" -v c="$(field "$(dc $F pos)" x)" -v d="$(field "$(dc $F pos)" y)" 'BEGIN { printf "%d", sqrt((a - c) ^ 2 + (b - d) ^ 2) }')
[ "$far" -ge 500 ] || verdict VOID "the host stands only $far units away"

# The camera round, the body still, until the friend is well inside the compass.
for i in $(seq 1 24); do
	dc $T 'mouse 250 0' >/dev/null; sleep 0.7; H=$(heading); B=$(body); M=$(mark)
	[ "$(off "$H" "$B")" -ge 25 ] && near "$M" 0 120 && break
done
A=$(off "$H" "$B"); W=$(want "$H"); WB=$(want "$B")
say "the camera looks $H, the body $B ($A degrees apart); the marker is at $M, by the camera it belongs at $W, by the body at $WB"
[ "$A" -ge 25 ] && near "$M" 0 120 || verdict VOID "the camera did not come to look near the friend with the body turned away"
near "$M" "$W" 12 || verdict YES "the marker is at $M, not at $W where the camera has the friend"
near "$M" "$WB" 12 && verdict VOID "the camera and the body would put it at the same place"
sleep 2
dc $T "key $VK_W 350" >/dev/null; sleep 1.2; H2=$(heading); B2=$(body); M2=$(mark); W2=$(want "$B2")
PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh fetch compass | while read -r l; do say "$l"; done
say "after a step forward: the camera $H2, the body $B2, the marker $M2, by the body now $W2"
[ "$(off "$B2" "$H")" -le 8 ] || verdict VOID "the step did not turn the body to the camera ($B2, the camera was at $H)"
near "$M2" "$W2" 15 || verdict YES "with the body turned to the camera the marker is at $M2, not at $W2"
near "$M" "$M2" 40 || verdict YES "the marker jumped from $M to $M2 as the body turned to where the camera looked"
verdict NO "the marker follows the camera: $M with the body $A degrees away, $M2 with the body turned there"
