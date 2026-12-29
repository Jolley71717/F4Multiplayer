#!/bin/bash
# grab-ends.sh: a creature's grab that ends early throws nobody, and friends see a grab of the player whose game runs the creature (PR #1230).
#
# Three grabs, each begun in the host's game by the dev channel (`pairidle`):
#   normal   a Deathclaw's 001A6D8F on the VM's stand-in, left to its own end: the VM's player is thrown, hit once, walks; `unstopped` as before.
#   early    the same, taken apart right after its start by the dev channel (`pairstop`), as the engine does for a creature that dies.
# grab-ends.sh bloodbug plays the last one alone.
#   bloodbug a Bloodbug's first-person 00063F34 on the host's own player: shared as 00064134, played on both copies in the VM's game.
# Set-up, said where it happens: the host's player in god mode, the VM's not; the VM's health raised by 5000 (console modav, put back at
# the end); the host walks to the stand-in; the creatures are made there (dev spawn, console moveto), told not to fight.
# REPRO: NO   all three as said (exit 0). YES anything else, named (exit 1). VOID the scene was not reached, or a grab did not begin (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
T=vm; F=host; GRAB=001A6D8F; CLAW=${DEATHCLAW:-0001DB4C}; BUG=${BLOODBUG:-001423B4}; SIP=00063F34; SEEN=00064134
REPRO_YES_EXIT=1
run_cap 420
D=""; BAD=""
cleanup() {
	touch "$REPRO_OUT"/{normal,early,bloodbug}.stop
	[ -n "$D" ] && dc $F "remove $D" >/dev/null
	dc $T 'console player.restoreav health 10000' >/dev/null   # first: with damage left, the 5000 taken away put the player down
	dc $T 'console player.modav health -5000' >/dev/null; dc $T 'console player.restoreav health 10000' >/dev/null
	dc $T 'animlog off' >/dev/null; dc $F 'animlog off' >/dev/null; dc $T 'pad unplug' >/dev/null; dc $F 'pad unplug' >/dev/null
}
count() { dc "$1" 'net status' | grep -oE 'grabs: reported=.* waiting=[0-9]+' | grep -oE " $2=[0-9]+" | head -1 | grep -oE '[0-9]+$'; }
hits() { dc $T 'net status' | grep -oE ' realHits=[0-9]+' | head -1 | grep -oE '[0-9]+$'; }
bad() { BAD="$BAD [$1] $2;"; }
# far <file>: the farthest the VM's player got from where the first line has them
far() { perl -ne 'if (/ref=00000014 x=(\S+) y=(\S+) z=(\S+)/) { ($a, $b, $c) = ($1, $2, $3) unless defined $a; my $d = sqrt(($1 - $a)**2 + ($2 - $b)**2 + ($3 - $c)**2); $m = $d if $d > $m } END { printf "%d\n", $m }' "$1"; }
begun() { rsince $F "$N" | grep 'SyncAnimProbe: a paired animation started' | grep -q "$D .*$IDLE"; }
make() {   # make <base> <beside whom>: D, a creature told not to fight
	D=$(field "$(dc $F "spawn $1 200")" ref); [ -n "$D" ] || verdict VOID "$1 could not be made"
	dc $F "console $D.setav aggression 0" >/dev/null; dc $F "console $D.stopcombat" >/dev/null
}
watch() {   # watch <copy in the VM's game>: every 0.2 s, both games
	bash "$RIG/dcfast.sh" $F watch "$REPRO_OUT/$N.stop" "refinfo $VICTIM" "refinfo $D" > "$REPRO_OUT/$N-pos-host.txt" 2>/dev/null &
	bash "$RIG/dcfast.sh" $T watch "$REPRO_OUT/$N.stop" 'refinfo 14' "refinfo $C" > "$REPRO_OUT/$N-pos-vm.txt" 2>/dev/null &
	sleep 1
}
start() {
	say "[$N] $(dc $F "pairidle $D $IDLE $VICTIM" | cut -c1-200)"
	wait_for 2 begun && return
	say "[$N] its own conditions said no: asked again without them: $(dc $F "pairidle $D $IDLE $VICTIM untested" | cut -c1-200)"
	wait_for 3 begun || verdict VOID "[$N] the pair did not begin in the host's game: $(dc $F syncanims | cut -c1-240)"
}
finish() {   # the logs and events of this grab, the creature away
	touch "$REPRO_OUT/$N.stop"; sleep 0.6
	dc $T 'animlog off' > "$REPRO_OUT/$N-events-vm.txt"; dc $F 'animlog off' > "$REPRO_OUT/$N-events-host.txt"
	rsince $F "$N" > "$REPRO_OUT/$N-host.log"; rsince $T "$N" > "$REPRO_OUT/$N-vm.log"
	for g in host vm; do grep -E 'GrabSync:|SyncAnimProbe:|RealHits: a hit' "$REPRO_OUT/$N-$g.log" | cut -c1-420 | head -10 | while read -r l; do say "[$N] $g: $l"; done; done
	dc $F "remove $D" >/dev/null; D=""
}
walks() {   # walks <who>
	local a m; a=$(pos_of "$1"); dc "$1" 'pad stick l 0 1 1500' >/dev/null; sleep 2.5; m=$(dist_xy "$a" "$(pos_of "$1")"); dc "$1" 'pad unplug' >/dev/null
	say "[$N] $1 walked $m units with the stick forward afterwards"; is_int "$m" && [ "$m" -ge 60 ] || verdict YES "[$N] $1 does not walk after the grab ($m units)"
}
gap() { local a b; a=$(field "$(dc "$1" "refinfo $2")" x),$(field "$(dc "$1" "refinfo $2")" y); b=$(field "$(dc "$1" "refinfo $3")" x),$(field "$(dc "$1" "refinfo $3")" y); awk -F, -v b="$b" '{ split(b, q, ","); printf "%d\n", sqrt(($1 - q[1]) ^ 2 + ($2 - q[2]) ^ 2) }' <<<"$a"; }
beside() {   # the creature beside the stand-in in both games: it walks off when left alone (480 units in 4 s, 2026-12-24), and the friend's copy follows late
	local i h v copy
	copy=$(rlog vm 3000 | grep -oE "placed FF[0-9A-F]+ .* as our copy of player 1's $D" | tail -1 | grep -oE 'placed FF[0-9A-F]+' | cut -d' ' -f2)
	for i in 1 2 3 4 5 6; do
		dc $F "console $D.moveto $P 130 0 0" >/dev/null; sleep 1.5
		h=$(gap $F "$D" "$P"); v=9999; [ -n "$copy" ] && v=$(gap $T "$copy" 14)
		is_int "$h" && is_int "$v" && [ "$h" -lt 220 ] && [ "$v" -lt 260 ] && { say "[$N] the Deathclaw stands $h units from the stand-in, its copy $v from the VM's player"; return; }
	done
	verdict VOID "[$N] the Deathclaw would not stay beside them (host $h, vm $v units)"
}
claw() {   # claw <normal|early>: MOVED, how far the VM's player got
	local u0 u1 h0 h1; N=$1; IDLE=$GRAB; VICTIM=$P
	make $CLAW
	sleep 2
	dc $T 'animlog off' >/dev/null; dc $T 'animlog on' >/dev/null; dc $F 'animlog off' >/dev/null; dc $F "animlog on $D" >/dev/null
	rmark $F "$N"; rmark $T "$N"; beside
	u0=$(count $F unstopped); h0=$(hits); is_int "$u0" && is_int "$h0" || verdict VOID "[$N] no unstopped= in net status (not the build under test), or no hits"   # after beside: a plain hit may land before
	watch
	start; [ "$N" = early ] && say "[$N] cut: $(dc $F "pairstop $D $VICTIM" | cut -c1-120)"; sleep 8; finish
	u1=$(count $F unstopped); h1=$(hits); MOVED=$(far "$REPRO_OUT/$N-pos-vm.txt")
	say "[$N] unstopped $u0 -> $u1; hits made real in the VM's game $h0 -> $h1; the VM's player got $MOVED units from where they stood"
	[ "$(field "$(dc $T controls)" inSyncAnim)" = false ] || verdict YES "[$N] the VM's player is still in the pair: stuck"
	grep 'SyncAnimProbe: a paired animation started' "$REPRO_OUT/$N-vm.log" | grep -q "(player).*$GRAB" || bad "$N" "not played on the VM's player"
	if [ "$N" = normal ]; then
		[ "$u1" = "$u0" ] || bad "$N" "unstopped went from $u0 to $u1: a grab at its own end was taken for a cut one"
		[ $((h1 - h0)) = 1 ] || bad "$N" "$((h1 - h0)) hits, not one"
	else
		grep -qE "GrabSync: our .*ended [0-9]+ ms after its start with no stop from its clip: cut off" "$REPRO_OUT/$N-host.log" || CUT=no
		[ "$CUT" = no ] && verdict VOID "[$N] the host's pair was not taken apart early (no line says so): the scene was not reached"
		[ "$u1" = $((u0 + 1)) ] || bad "$N" "unstopped went from $u0 to $u1, not up by one"
	fi
	walks $T; sleep 3
}

need_session
[ "$(field "$(dc $T rules)" down)" = false ] || verdict VOID "$T is down already"
dc $F 'god on' >/dev/null; dc $T 'god off' >/dev/null; dc $T 'god off' | grep -q 'god=false' || verdict VOID "$T's god mode would not go off"
P=$(dc $F 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); C=$(dc $T 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2)
[ -n "$P" ] && [ -n "$C" ] || verdict VOID "a stand-in is missing (host shows '$P', vm '$C')"
on_end cleanup
dc $T 'console player.modav health 5000' >/dev/null; dc $T 'console player.restoreav health 10000' >/dev/null
rwalk $F "$P" 300; say "$F walks to the stand-in ($WALKED)"

if [ "${1:-}" != bloodbug ]; then
claw normal; FULL=$MOVED
[ "$FULL" -ge 150 ] || bad normal "the VM's player was hardly thrown ($FULL units)"
claw early
[ "$MOVED" -lt $((FULL / 2)) ] || bad early "the VM's player got $MOVED units, the whole throw is $FULL"
fi

# ---- the host's own player, in first person
N=bloodbug; IDLE=$SIP; VICTIM=00000014
fp() { [ "$(field "$(dc $F controls)" camera)" = 0 ]; }
fp || { say "[$N] the host's camera is in state $(field "$(dc $F controls)" camera): a nudge of the right stick (the idle camera)"; dc $F 'pad stick r 0.2 0 100' >/dev/null; wait_for 4 fp; }
fp || { dc $F 'pad button back' >/dev/null; wait_for 4 fp; }; dc $F 'pad unplug' >/dev/null
fp || verdict VOID "[$N] the host's camera is not in first person (state $(field "$(dc $F controls)" camera))"
make $BUG; dc $F "console $D.moveto player 0 120 60" >/dev/null; sleep 4
dc $F 'animlog off' >/dev/null; dc $F "animlog on $D" >/dev/null
rmark $F $N; rmark $T $N; watch; start; sleep 9; finish
grep -q "GrabSync: .*grabbed our player (idle $SIP, shown as $SEEN" "$REPRO_OUT/$N-host.log" || bad $N "the host did not share it as $SEEN"
grep 'SyncAnimProbe: a paired animation started' "$REPRO_OUT/$N-vm.log" | grep "$C " | grep -q "$SEEN" || bad $N "not played on the host's stand-in in the VM's game"
[ "$(field "$(dc $F controls)" inSyncAnim)" = false ] || verdict YES "[$N] the host's player is still in the pair: stuck"
walks $F

for g in host vm; do line=$(dc $g 'net status' | grep -oE 'grabs: reported=.* waiting=[0-9]+'); say "$g at the end: $line"; grep -qE ' freed=0 .* own=0 theirs=0 waiting=0' <<<"$line" || BAD="$BAD $g left over: $line;"; done
[ -z "$BAD" ] || verdict YES "$BAD"
[ "${1:-}" = bloodbug ] && verdict NO "the friend sees the grab of the host's own player"
verdict NO "a normal end throws ($FULL units), an early one lets go ($MOVED units), and the friend sees a grab of the host's own player"
