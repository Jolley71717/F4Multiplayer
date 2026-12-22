#!/bin/bash
# standin-pa-climb-armed.sh <armed climbs> <unarmed climbs> <vm|host>: a friend with their gun out and a grenade equipped a moment
# before gets into power armor, and the watcher's stand-in must not stand frozen beside the frame.
# 0.33.0-rc1's gate, 2026-12-21: 4 of 4 climbs stuck at sit state 1 and were stopped after 12 s. The furniture start had taken the
# frame, but the entry idle could not start yet, and it was never asked again. standin-pa-climb-joined.sh (weapon away) passed.
# Each round: a frame placed by console (0004A9C1), the driver aimed at it; armed, the pistol drawn and the grenade equipped by
# console right before a real E; unarmed, both away. Judged from the watcher's plugin log and net status:
#   the stand-in reaches sit state 2 (the entry idle plays) or is switched into the suit at once, within $START_S s of its set-up;
#   it is never "stopped climbing"; it is in the suit with all its pieces within $SUIT_S s of the climb's begin; it climbs out again.
# Exit 0: all held. 1: one did not (REPRO: YES). 2: VOID, no driver got in.
cd "$(dirname "$0")" || exit 2
ARMED=${1:-5}; BARE=${2:-2}; DRIVER=${3:-vm}
START_S=${START_S:-3.2}; SUIT_S=${SUIT_S:-15}     # 2.5 s of asking again, and a margin for the poll and the deferred item work
. ./lib.sh
. "$RIG/crashlib.sh"
run_cap 1500
need_session
. "$RIG/assert.sh" >/dev/null 2>&1
. "$RIG/state.sh"
. "$RIG/steps.sh"
W=$(other_game "$DRIVER"); BAD=0; JUDGED=0
CH0=$(crash_list_host); CV0=$(crash_list_vm)
tidy() { pa_in "$DRIVER" && pa_force_out "$DRIVER"; _pa_frames_off "$DRIVER"; }
on_end tidy
bad() { say "FAIL $*"; BAD=$((BAD + 1)); }
secs() { sed -E 's/^\[([0-9]+):([0-9]+):([0-9.]+)\].*/\1 \2 \3/' <<<"$1" | awk '{ printf "%.3f\n", $1 * 3600 + $2 * 60 + $3 }'; }   # a log line's time of day, s
since() { awk -v a="$1" -v b="$2" 'BEGIN { d = b - a; if (d < 0) d += 86400; printf "%.2f", d }'; }
suit() { dc "$W" 'net status' | grep -oE 'in=[a-z]* skel=[a-z]* tries=[0-9]* pieces=[0-9]*/[0-9]*' | head -1; }
suited() { local s; s=$(suit); [[ $s =~ ^in=true\ skel=true\ .*pieces=([0-9]+)/([0-9]+)$ ]] && [ "${BASH_REMATCH[1]}" = "${BASH_REMATCH[2]}" ] && [ "${BASH_REMATCH[2]}" != 0 ]; }
in_or_stopped() { suited || rsince "$W" "$TAG" | grep -q "was stopped climbing"; }

one() {   # <tag> <armed|bare>
	TAG=$1; local before r fr l setup two sw t0 s t
	enter_both SanctuaryExt 16
	if [ "$DRIVER" = vm ]; then place host -80560 89240 7790 45; place vm -80240 89560 7790 225
	else place vm -80050 89150 7790 45; place host -79950 89250 7790 225; fi
	sleep 3; before=$(_pa_listed "$DRIVER"); PA_FRAME=""
	dc "$DRIVER" "console player.placeatme 0004A9C1" >/dev/null; sleep 2
	for r in $(_pa_listed "$DRIVER"); do grep -qx "$r" <<<"$before" || PA_FRAME=$r; done
	[ -n "$PA_FRAME" ] || { say "RIG $TAG: no new frame listed"; return; }
	dc "$DRIVER" focus >/dev/null; sleep 0.5; dc "$DRIVER" "key 0x53 300" >/dev/null; sleep 1.2; dc "$DRIVER" "key 0x57 120" >/dev/null; sleep 1
	if [ "$2" = armed ]; then
		dc "$DRIVER" "console player.additem 000EEBED 5" >/dev/null; dc "$DRIVER" "console player.additem 00004822 1" >/dev/null
		dc "$DRIVER" "console player.equipitem 00004822" >/dev/null; dc "$DRIVER" "draw on" >/dev/null; sleep 2
	else dc "$DRIVER" "draw off" >/dev/null; sleep 2.5; fi
	for t in 1 2 3; do
		case $t in 1) dc "$DRIVER" "turnto $PA_FRAME 300" >/dev/null; sleep 1; dc "$DRIVER" "mouse 0 -150" >/dev/null; sleep 0.8 ;; *) dc "$DRIVER" "key 0x41 200" >/dev/null; sleep 1; dc "$DRIVER" "turnto $PA_FRAME 300 aim" >/dev/null; sleep 1.2 ;; esac
		rmark "$W" "$TAG"
		if [ "$2" = armed ]; then dc "$DRIVER" "console player.unequipitem 000EEBED" >/dev/null; dc "$DRIVER" "console player.equipitem 000EEBED" >/dev/null; fi
		fr=$(dc "$DRIVER" "key 0x45 120" | grep -oE 'front=[a-z]+')
		wait_for 4 eval 'rsince "$W" "$TAG" | grep -q "climbs into a copy of it"' && break
	done
	l=$(rsince "$W" "$TAG" | grep -E "climbs into a copy of it" | head -1)
	[ -n "$l" ] || { say "RIG $TAG: the driver did not get in ($fr)"; return; }
	JUDGED=$((JUDGED + 1)); t0=$(secs "$l"); wait_for "$SUIT_S" in_or_stopped; sleep 1
	rsince "$W" "$TAG" | grep -aE "climb|switch-in|switched|throwable|sit state" > "$REPRO_OUT/$TAG.log"
	setup=$(grep -E "climb set up for" "$REPRO_OUT/$TAG.log" | head -1); two=$(grep -E "sit state set to 2 " "$REPRO_OUT/$TAG.log" | head -1); sw=$(grep -E "switched at once" "$REPRO_OUT/$TAG.log" | head -1)
	say "$TAG: set-up at +$([ -n "$setup" ] && since "$t0" "$(secs "$setup")" || echo none), sit state 1 seen $(grep -c 'sit state set to 1 ' "$REPRO_OUT/$TAG.log") time(s)"
	if [ -n "$two" ]; then s=$(since "$(secs "${setup:-$l}")" "$(secs "$two")"); r="the entry idle plays (sit state 2)"
	elif [ -n "$sw" ]; then s=$(since "$(secs "${setup:-$l}")" "$(secs "$sw")"); r="switched at once"
	else s=999; r="neither sit state 2 nor a switch"; fi
	if awk -v s="$s" -v m="$START_S" 'BEGIN { exit !(s <= m) }'; then say "PASS $TAG: $r, $s s after the set-up"; else bad "$TAG: $r, ${s/999/never} (at most $START_S s after the set-up)"; fi
	grep -q "was stopped climbing" "$REPRO_OUT/$TAG.log" && bad "$TAG: $(grep -m1 'was stopped climbing' "$REPRO_OUT/$TAG.log" | cut -c1-260)"
	if suited; then say "PASS $TAG: in the suit: $(suit)"; else bad "$TAG: not in the suit $SUIT_S s after the climb began: $(suit)"; fi
	sleep 2; clear_menus "$DRIVER" >/dev/null
	if pa_climb_out "$DRIVER" 3; then
		wait_for 10 eval '[ "$(dc "$W" "net status" | grep -oE "pa=[a-z]+/[a-z]+" | head -1)" = pa=false/false ]' && say "PASS $TAG: out again on both screens" || bad "$TAG: the driver is out, the stand-in is not: $(suit)"
	else say "RIG $TAG: the driver did not climb out:$PA_DIAG"; pa_force_out "$DRIVER"; fi
	_pa_frames_off "$DRIVER"; sleep 2
	r="$(crash_new "$CH0" "$(crash_list_host)")$(crash_new "$CV0" "$(crash_list_vm)")"; [ -z "$r" ] || { bad "$TAG: a game crashed: $r"; done_with; }
}
done_with() {
	_repro_finish; rkeep host climb; rkeep vm climb
	[ "$JUDGED" -gt 0 ] || { say "REPRO: VOID - no driver got into a frame"; exit 2; }
	[ "$BAD" = 0 ] && { say "REPRO: NO - $JUDGED climb(s), none stood frozen"; exit 0; }
	say "REPRO: YES - $BAD failure(s) in $JUDGED climb(s)"; exit 1
}
for i in $(seq 1 "$ARMED"); do one "$DRIVER-armed$i" armed; done
for i in $(seq 1 "$BARE"); do one "$DRIVER-bare$i" bare; done
[ "$JUDGED" -ge $(((ARMED + BARE + 1) / 2)) ] || { say "only $JUDGED of $((ARMED + BARE)) climbs were judged"; [ "$BAD" = 0 ] && JUDGED=0; }
done_with
