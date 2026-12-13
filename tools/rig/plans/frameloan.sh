#!/bin/bash
# frameloan.sh <command> [args]: the power armor loan steps the plans 919 and 922 run with `run plans/frameloan.sh ...`.
# The plan format can't keep a value from one reply for a later line (a frame's reference, a count to compare), so these
# keep them in $CHECKS/frameloan.state between calls. The host lends, the VM borrows. Real movement (walkto.sh, the pad) and
# real keys (E); console placement only to set the scene, said in the output.
#   newframe <base> [x y]   the host walks to (x, y), places a frame of that base there (console placeatme), walks off; the
#                           host's frame (its log's "sharing our frame") and the VM's copy (paframes) are kept. Exit 1: none
#   setcores <none|ordinary2|nosteal2>   the VM's player holds exactly that many fusion cores (console removeitem/additem)
#   cores <tag>             the VM player's cores now (ordinary and no-steal counts), kept under the tag
#   samecores <tag> <tag>   exit 0 when the two readings are the same, 1 when not
#   borrow                  the VM walks to the copy and presses a real E on it (up to 4 times) until in the suit. Exit 1: never in
#   out                     a real hold of E (1.5 s); exit 0 once the VM is out of the suit within 15 s
#   endloan                 the host's console disables its frame: the loan ends with the lender still in the session
#   moves                   a real forward key moves the VM's player 20 u or more (exit 1: frozen)
#   inpa                    exit 0 when the VM's player is in power armor
#   hostcore                exit 0 when the host's frame holds its no-steal core
#   bird                    the VM's console places a BoS vertibird (0005BCA6) by its player and keeps it
#   board / unboard         a walk to the vertibird, then a real E on it (up to 4) until seated (sitState=3) / a real E
#                           off its seat
RIG=$(cd "$(dirname "$0")/.." && pwd)
. "$RIG/env.sh"
ST=$CHECKS/frameloan.state; touch "$ST"
get() { sed -n "s/^$1=//p" "$ST" | tail -1; }
put() { grep -v "^$1=" "$ST" > "$ST.t"; echo "$1=$2" >> "$ST.t"; mv -f "$ST.t" "$ST"; }
fld() { grep -oE "(^| )$2=[^ ]*" <<<"$1" | head -1 | sed "s/^ *$2=//"; }
walk() { bash "$RIG/walkto.sh" "$@" 2>&1 | tail -1; dc "$1" "pad unplug" >/dev/null; }
hostlines() { dc host "log flush" >/dev/null; wc -l < "$HOST_F4SE/F4Multiplayer.log"; }
inpa() { [ "$(dc vm pa | grep -oE 'engineSaysPA=[a-z]+')" = engineSaysPA=true ]; }
ORD=00075FE4; NOSTEAL=001BBFCA; PLAYER=00000014
count() { dc vm "count $PLAYER $1" | grep -oE '[0-9]+$'; }
# The VM's copy of the host's frame now: it makes a new one when a loan ends (the frame given back), so the one newframe saw
# is gone after the first borrow. Of the free, enabled copies of its base, the one nearest the host's frame.
copynow() {
	local f base hr hx hy best="" bd=999999999 c r d
	f=$(get HOSTFRAME); base=$(get BASE); hr=$(dc host "refinfo $f"); hx=$(fld "$hr" x | cut -d. -f1); hy=$(fld "$hr" y | cut -d. -f1)
	for c in $(dc vm paframes | grep -oE "FF[0-9A-F]{6} base=$base free[^;]*disabled=false" | cut -c1-8); do
		r=$(dc vm "refinfo $c"); d=$(awk -v a="$(fld "$r" x)" -v b="$(fld "$r" y)" -v x="$hx" -v y="$hy" 'BEGIN{if (a==""||x=="") {print 999999999; exit}; printf "%d", sqrt((a-x)^2+(b-y)^2)}')
		[ "$d" -lt "$bd" ] && { bd=$d; best=$c; }
	done
	[ -n "$best" ] && put VMCOPY "$best"; echo "$best"
}
case "$1" in
newframe)
	base=$2; x=${3:--79700}; y=${4:-89100}
	echo "host walks to ($x, $y): $(walk host "$x" "$y" 1 150 25)"
	n=$(hostlines); dc host "console player.placeatme $base 1" >/dev/null; echo "console placement: the host's player.placeatme $base"; sleep 4
	F=$(tail -n +"$n" "$HOST_F4SE/F4Multiplayer.log" | grep -oE 'sharing our frame FF[0-9A-F]+' | tail -1 | awk '{print $4}')
	echo "host walks off: $(walk host -79300 88700 1 150 25)"
	C=""; for i in 1 2 3 4 5; do C=$(dc vm paframes | grep -oE "FF[0-9A-F]{6} base=$base free[^;]*disabled=false" | cut -c1-8 | tail -1); [ -n "$C" ] && break; sleep 2; done
	put HOSTFRAME "$F"; put BASE "$base"; put VMCOPY "$C"; echo "frame: host $F, the VM's copy $C"
	[ -n "$F" ] && [ -n "$C" ] ;;
setcores)
	for id in $ORD $NOSTEAL; do c=$(count $id); [ "${c:-0}" -gt 0 ] && dc vm "console player.removeitem $id $c" >/dev/null; done
	case "$2" in none) ;; ordinary2) dc vm "console player.additem $ORD 2" >/dev/null ;; nosteal2) dc vm "console player.additem $NOSTEAL 2" >/dev/null ;;
		*) echo "setcores: none, ordinary2 or nosteal2"; exit 2 ;; esac
	sleep 1; echo "console set-up: the VM holds $2: ordinary=$(count $ORD) nosteal=$(count $NOSTEAL)" ;;
cores) v="ordinary=$(count $ORD) nosteal=$(count $NOSTEAL)"; put "CORES_$2" "$v"; echo "$2: $v" ;;
samecores) a=$(get "CORES_$2"); b=$(get "CORES_$3"); echo "$2: $a; $3: $b"; [ -n "$a" ] && [ "$a" = "$b" ] ;;
borrow)
	[ -n "$(get HOSTFRAME)" ] || { echo "no frame kept: newframe first"; exit 2; }
	c=$(copynow); [ -n "$c" ] || { echo "no free copy of the host's frame on the VM: $(dc vm paframes | cut -c1-200)"; exit 1; }
	ri=$(dc vm "refinfo $c"); echo "VM walks to $c: $(walk vm "$(fld "$ri" x | cut -d. -f1)" "$(fld "$ri" y | cut -d. -f1)" 1 110 25)"
	for i in 1 2 3 4; do dc vm "turnto $c 300 aim" >/dev/null; sleep 0.8; dc vm focus >/dev/null; dc vm "key 0x45 80" >/dev/null; echo "real E $i on $c"
		for s in $(seq 1 12); do inpa && { echo "in the suit after E $i"; exit 0; }; sleep 1; done; done
	echo "never in the suit after 4 real E presses: $(dc vm pa | cut -c1-200)"; exit 1 ;;
out)
	dc vm focus >/dev/null; dc vm "key 0x45 1500" >/dev/null; echo "real hold of E (1.5 s)"
	for s in $(seq 1 15); do inpa || { echo "out after $s s"; exit 0; }; sleep 1; done
	echo "still in the suit 15 s after a real hold of E: $(dc vm pa | cut -c1-200)"; exit 1 ;;
endloan) f=$(get HOSTFRAME); [ -n "$f" ] || exit 2; dc host "console $f.disable" >/dev/null; echo "console: the host disables its frame $f (the loan ends, the lender still here)" ;;
moves)
	p0=$(dc vm pos); dc vm focus >/dev/null; dc vm "key 0x57 800" >/dev/null; sleep 1.6; p1=$(dc vm pos); dc vm "key 0x53 800" >/dev/null; sleep 1.2
	d=$(awk -v a="$(fld "$p0" x) $(fld "$p0" y)" -v b="$(fld "$p1" x) $(fld "$p1" y)" 'BEGIN{split(a,p," "); split(b,q," "); if (p[1]==""||q[1]=="") exit; printf "%d", sqrt((q[1]-p[1])^2+(q[2]-p[2])^2)}')
	echo "a real W moved the VM's player ${d:-?} u; controls: $(dc vm controls | cut -c1-200)"; [ -n "$d" ] && [ "$d" -ge 20 ] ;;
bird)
	b0=$(dc vm actors | grep -oE 'FF[0-9A-F]{6}' | sort)
	dc vm "console player.placeatme 0005BCA6" >/dev/null; echo "console placement: the VM's player.placeatme 0005BCA6 (a BoS vertibird)"; sleep 20
	B=$(comm -13 <(echo "$b0") <(dc vm actors | grep -oE 'FF[0-9A-F]{6}' | sort) | head -1); put BIRD "$B"; echo "vertibird $B"; [ -n "$B" ] ;;
board)
	B=$(get BIRD); [ -n "$B" ] || exit 2
	# to it first (the bird may have been placed where the VM stood before it walked to the frame)
	r=$(dc vm "refinfo $B"); bx=$(fld "$r" x | cut -d. -f1); by=$(fld "$r" y | cut -d. -f1)
	[ -n "$bx" ] && echo "VM walks to the bird $B: $(walk vm "$bx" "$by" 1 300 40)"
	for i in 1 2 3 4; do dc vm "turnto $B 300 aim" >/dev/null; sleep 0.8; dc vm focus >/dev/null; dc vm "key 0x45 80" >/dev/null
		# getting in (sitState 1-2) takes the boarding animation: no second E until it is seated or has given up (a press
		# while getting in cancels it)
		for t in $(seq 1 15); do sleep 1; s=$(dc vm paframes | grep -oE 'sitState=[0-9]+ occupied=[0-9A-F]+')
			grep -qE 'sitState=[12] ' <<<"$s" || break; done
		echo "real E $i on $B: $s after ${t} s"; grep -q 'sitState=3' <<<"$s" && exit 0; done; exit 1 ;;
unboard)
	dc vm focus >/dev/null; dc vm "key 0x45 80" >/dev/null; sleep 4; s=$(dc vm paframes | grep -oE 'sitState=[0-9]+'); echo "real E off the seat: $s"; [ "$s" = sitState=0 ] ;;
inpa) inpa ;;
hostcore) f=$(get HOSTFRAME); n=$(dc host "count $f $NOSTEAL" | grep -oE "[0-9]+$"); echo "the host's frame $f holds $n no-steal core(s)"; [ "${n:-0}" -ge 1 ] ;;
*) sed -n '2,20p' "$0"; exit 2 ;;
esac
