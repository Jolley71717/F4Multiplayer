#!/bin/bash
# pa-jump-stuck.sh [solo|session] [rounds]: a player in power armor who jumps at the end of a walk can be left stuck. Found by the
# 0.29.8-rc1 gate (2026-12-08) and present in 0.29.7 too: on the VM (~36 ms frames) step_pa's walk (W ~3 s, a jump, a turn, W) left
# the player standing on a slope west of the start, never moving again; three E's that reached the game's window left them in the
# suit and the console's Actor.SwitchToPowerArmor none failed too. dev `pa` then read occupied=00000000 lastFrame=00000000.
# This is step_pa's VM leg alone, with readings:
#   solo     the VM's game only, no session (the mod loaded; nothing shared: no stand-ins, no frame copies). The host's game is
#            left alone. Tells the engine's (with our hooks) from the session's.
#   session  both games joined, as step_pa runs it (the host stands where step_pa puts it).
# Each round: coc SanctuaryExt and setpos/setangle to step_pa's spot (console placement to reach the scene); a frame placed by
# console placeatme 0004A9C1; in by a real E (turned to the frame's chest); then step_pa's walk with real keys and mouse; then the
# climb-out with the keyboard's E held 1.5 s (up to 3 tries). From the moment the player is in until 10 s after the last E a sampler
# reads, as fast as the dev channel answers (~4 Hz): pos, pa, controls, menus and the player's graph (anim 14 ...). A 20 Hz trace
# runs through the walk. A round left in the suit is taken out by the console (said so), else the next round can't run.
# REPRO: YES when any round left the player stuck (no E got them out); NO when every round climbed out; VOID when no round got in.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
MODE=${1:-solo}; ROUNDS=${2:-3}; W=vm; FRAME_BASE=0004A9C1
case "$MODE" in solo|session) ;; *) verdict VOID "usage: pa-jump-stuck.sh [solo|session] [rounds]";; esac
[ "$MODE" = session ] && need_session
[ "$MODE" = solo ] && dc $W 'net status' | grep -q 'puppet=FF' && verdict VOID "solo wants the VM's game out of any session (it has a stand-in)"
ANIM_VARS="bInJumpState iState bAnimationDriven bAllowRotation bIsSprinting bInPowerArmor"

pa_reading() { dc $W pa; }
in_suit() { [ "$(field "$(pa_reading)" extraPA)" = true ]; }
out_suit() { [ "$(field "$(pa_reading)" extraPA)" = false ]; }

# sampler <file>: one line per reading until $REPRO_OUT/stop-sampler exists. It shares the VM's dev channel with the walk's keys: each
# key is held by the game for its own duration, so a reading in between only delays when the next key is sent; SAMPLE_GAP
# (seconds, 0.1 by default) leaves room between rounds of readings.
sampler() {
	local f=$1
	while [ ! -e "$REPRO_OUT/stop-sampler" ]; do
		echo "$(date +%T.%3N) pos: $(dc $W pos | cut -c1-120)" >> "$f"
		echo "$(date +%T.%3N) pa: $(pa_reading)" >> "$f"
		echo "$(date +%T.%3N) controls: $(dc $W controls | cut -c1-400)" >> "$f"
		echo "$(date +%T.%3N) menus: $(dc $W menus | grep -oE 'open=[^ ]*' | cut -c1-120)" >> "$f"
		echo "$(date +%T.%3N) anim: $(dc $W "anim 14 $ANIM_VARS" | cut -c1-500)" >> "$f"
		sleep "${SAMPLE_GAP:-0.1}"
	done
}
frames_off() {
	local r
	for r in $(dc $W "refs 42 3000" | tr ';' '\n' | grep "$FRAME_BASE" | awk '{print $1}' | grep "^FF"); do
		[ "$(field "$(dc $W "refinfo $r")" disabled)" = false ] || continue
		dc $W "console $r.disable" >/dev/null; dc $W "console $r.markfordelete" >/dev/null
	done
}
on_end frames_off
on_end touch "$REPRO_OUT/stop-sampler"   # an early verdict or a signal stops a sampler still running (it polls the VM's dev channel)

got_in=0; stuck=0; summary=""
for round in $(seq 1 "$ROUNDS"); do
	say "round $round ($MODE): coc SanctuaryExt, setpos to step_pa's spot (console placement)"
	if [ "$MODE" = session ]; then enter_both SanctuaryExt 16; place host -80700 89200 7790 45
	else dc $W "console coc SanctuaryExt" >/dev/null; sleep 16; wait_ingame $W 30; fi
	place $W -80240 89560 7790 225; sleep 3
	before=$(dc $W "refs 42 300" | grep -oE "[0-9A-F]{8} base=$FRAME_BASE" | cut -c1-8)
	dc $W "console player.placeatme $FRAME_BASE" >/dev/null; sleep 2
	frame=""
	for r in $(dc $W "refs 42 300" | grep -oE "[0-9A-F]{8} base=$FRAME_BASE" | cut -c1-8); do
		grep -qx "$r" <<<"$before" && continue
		[ "$(field "$(dc $W "refinfo $r")" disabled)" = true ] && continue
		frame=$r; break
	done
	[ -n "$frame" ] || { say "round $round: no new frame listed after placeatme"; continue; }
	dc $W focus >/dev/null; sleep 0.5; dc $W "key 0x53 300" >/dev/null; sleep 1.2; dc $W "key 0x57 120" >/dev/null; sleep 1
	for t in 1 2 3; do
		dc $W "turnto $frame 300" >/dev/null; sleep 1; dc $W "mouse 0 -150" >/dev/null; sleep 0.8
		dc $W "key $VK_E 120" >/dev/null; sleep 10
		in_suit && break
		dc $W "key 0x57 100" >/dev/null; sleep 0.8
	done
	in_suit || { say "round $round: not in frame $frame after 3 E's: $(pa_reading)"; frames_off; continue; }
	got_in=$((got_in + 1))
	f="$REPRO_OUT/samples-$round.txt"; rm -f "$REPRO_OUT/stop-sampler"
	say "round $round: in frame $frame; right after getting in: $(pa_reading)"
	sampler "$f" & spid=$!
	dc $W "trace start 20" >/dev/null; dc $W focus >/dev/null; sleep 0.3
	# step_pa's walk, as it is (steps.sh step_pa)
	dc $W "key 0x57 3000" >/dev/null; dc $W "mouse 600 0" >/dev/null
	for i in $(seq 1 12); do
		case $i in 3) dc $W "key 0x57 2500" >/dev/null;; 5) dc $W "key 0x20 80" >/dev/null; say "round $round: jump at $(dc $W pos | cut -c1-80)";; 6) dc $W "mouse 1587 0" >/dev/null; dc $W "key 0x57 3000" >/dev/null;; esac; sleep 0.6
	done
	sleep 1.5; dc $W "trace stop" >/dev/null
	scp -q -i "$VM_KEY" -o ConnectTimeout=20 "$VM_SSH:$VM_F4SE/F4Multiplayer_trace.csv" "$REPRO_OUT/trace-$round.csv" 2>/dev/null
	endpos=$(dc $W pos); d=$(dist_xy "$(field "$endpos" x) $(field "$endpos" y)" "-80240 89560")
	say "round $round: after the walk at $(cut -c1-80 <<<"$endpos"), $d u from the start (a full walk comes back within ~100)"
	how=""
	for t in 1 2 3; do
		dc $W focus >/dev/null; dc $W "mouse 0 -900" >/dev/null; sleep 0.4
		dc $W "key $VK_E 1500" >/dev/null; sleep 6
		out_suit && { how="E held, try $t"; break; }
	done
	sleep 10; touch "$REPRO_OUT/stop-sampler"; wait $spid 2>/dev/null
	if [ -n "$how" ]; then
		say "round $round: out by $how"; summary="$summary r$round=out(${d}u)"
	else
		stuck=$((stuck + 1))
		say "round $round: STUCK: 3 E's left the player in; $(pa_reading); menus $(menus $W | cut -c1-100)"
		dc $W 'console player.cf "Actor.SwitchToPowerArmor" none' >/dev/null; sleep 6
		if out_suit; then say "round $round: taken out by the console (not a player's action)"
		else say "round $round: the console did not take the player out either; the game is restarted by the rig's holder before anything else"; summary="$summary r$round=STUCK(${d}u,console-failed)"; frames_off; break; fi
		summary="$summary r$round=STUCK(${d}u)"
	fi
	frames_off
done
rkeep $W pa-jump-stuck
[ "$got_in" = 0 ] && verdict VOID "no round got into a frame"
[ "$stuck" -gt 0 ] && verdict YES "$stuck of $got_in rounds left the player stuck in the suit ($MODE):$summary"
verdict NO "every round climbed out ($MODE):$summary"
