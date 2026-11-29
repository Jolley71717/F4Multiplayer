#!/bin/bash
# standin-jitter.sh [movers]: a friend's stand-in jumps through space instead of walking, and sometimes plays a sideways run
# while its friend runs forward (public issue #679). One player (the mover) runs a course with real input while the other (the
# watcher) stands and draws their stand-in; both games trace every frame with the puppets' probe (dev `trace start 240 probe`,
# src/DevCommands.cpp TraceCmd), one trace a leg. Each of the movers (default "vm host") in turn.
#
# Per leg, from the watcher's file (the stand-in's probe rows, ep<id>) and the mover's (their own player, me and sme):
#   M1, M2   smooth.awk on the stand-in's rows (stamped with the engine frame's time): its step speed against its 300 ms
#            average, and how far it is off the line between its neighbours; the same for the mover's own player and for a
#            game NPC walking near the watcher (the control), when there is one
#   M3-M5    jitter.awk: how far the engine moved it between our updates, the vertical bobbing and controller state flips, and
#            how often its played Direction is more than 45 degrees off the way it really went (the sideways run)
#   S2       jitter.awk on the mover's sme rows: their own graph's Direction (what they send) against the way they went, per
#            camera and weapon state
#   M6       trace.sh analyse: the stand-in against its friend's own path (lag, error), with the VM's clock offset taken out
# Mirrored NPCs moving near the watcher (en<form id> rows) get M1-M5 too.
#
# The course: run on the flat (the watcher standing), the same with the watcher running alongside, strafing left, right and back
# with the weapon out and away in third and then first person, three sprints and stops, a run with three jumps, a sneak-walk.
# Optional legs, each run only when its place is given (console placement to reach it is the caller's, and said in the report):
#   STAIRS="x1 y1 x2 y2"  the mover walks from (x1,y1) up to (x2,y2) and back down (walkto: the pad's stick, real movement)
#   LEDGE="x1 y1 x2 y2"   the same along a ledge or across curbs
#   DOOR=<ref hex>        the mover goes through the door and back (lib.sh go_through)
# Start with both players in one session on open, flat ground, within 1500 units of each other, the mover facing 30 m of clear
# ground. Nothing is teleported; console steps are said where they happen (none in the default course).
#
# REPRO: YES when a flat leg's stand-in misses the plan's bars: step speed off its average by more than 5% mean or 12% p95,
# or a played Direction more than 45 degrees off on more than 1% of its moving frames (today's build is expected to: this is
# the baseline). NO when every flat leg meets them. VOID when the two are not near each other or no leg had a moving stand-in.
# All the numbers are in $REPRO_OUT/report.txt either way.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
MOVERS=${1:-vm host}
run_cap 2400
need_session
REPORT=$REPRO_OUT/report.txt
: > "$REPORT"

# view <who> first|third: that player's camera (the toggle key, F, pressed until `controls` says camera=0 for first person)
view() {
	local who=$1 want=$2 i c
	for i in 1 2 3; do
		c=$(field "$(dc "$who" controls)" camera)
		{ [ "$want" = first ] && [ "$c" = 0 ]; } || { [ "$want" = third ] && is_int "$c" && [ "$c" != 0 ]; } && return 0
		rkey "$who" 0x46 80; sleep 1.2
	done
	say "[$who] could not put the camera in $want person (camera=$c): the leg runs as it is (S2 splits by the camera it had)"
	return 1
}
weapon() { dc "$1" "draw $2" >/dev/null; sleep 1.5; }
key() { dc "$1" "key $2 $3" >/dev/null; }   # a real key press into that game's window, held for ms (returns at once)

# The legs: each moves the mover with real keys (W 57, A 41, S 53, D 44, sprint Left Alt A4, sneak Left Ctrl 11, jump space 20)
leg_run() { key "$M" 0x57 4000; sleep 4.4; }
leg_alongside() { bash "$RIG/dcfast.sh" both "key 0x57 4000" >/dev/null; sleep 4.4; }
leg_strafe() {
	local v w
	for v in third first; do
		view "$M" "$v"
		for w in on off; do
			weapon "$M" "$w"
			key "$M" 0x41 1800; sleep 2.2; key "$M" 0x44 1800; sleep 2.2; key "$M" 0x53 1800; sleep 2.2; key "$M" 0x57 1800; sleep 2.2
		done
	done
	view "$M" third
}
leg_sprint() { local i; for i in 1 2 3; do key "$M" 0x57 3000; sleep 0.3; key "$M" 0xA4 2400; sleep 3.2; sleep 1.5; done; }
leg_jump() { local i; key "$M" 0x57 5000; for i in 1 2 3; do sleep 1.2; key "$M" 0x20 80; done; sleep 1.8; }
leg_sneak() { key "$M" 0x11 100; sleep 0.8; key "$M" 0x57 3000; sleep 3.4; key "$M" 0x11 100; sleep 0.8; }
leg_there_and_back() {  # <x1 y1 x2 y2>
	rwalk "$M" "$1" "$2" 80 0.8 || say "[$M] walk to the start ($1,$2) ended: $WALKED"
	rwalk "$M" "$3" "$4" 80 1.0 || say "[$M] walk to ($3,$4) ended: $WALKED"
	rwalk "$M" "$1" "$2" 80 1.0 || say "[$M] walk back to ($1,$2) ended: $WALKED"
}
leg_stairs() { leg_there_and_back $STAIRS; }
leg_ledge() { leg_there_and_back $LEDGE; }
leg_door() { go_through "$M" "door leg" "$DOOR" || say "[$M] the door $DOOR took them nowhere"; sleep 3; go_through "$M" "door leg, back" || say "[$M] no door back"; sleep 3; }
FLAT="run alongside strafe sprint jump sneak"
LEGS="$FLAT"
[ -n "$STAIRS" ] && LEGS="$LEGS stairs"
[ -n "$LEDGE" ] && LEGS="$LEGS ledge"
[ -n "$DOOR" ] && LEGS="$LEGS door"

on_end bash "$RIG/dcfast.sh" both "trace stop"
on_end dc host "draw off"
on_end dc vm "draw off"

# The VM's clock against the host's, for M6 (trace.sh analyse); measured once, over ssh
OFF=$(bash "$RIG/trace.sh" offset 2>/dev/null | tail -1)
is_int "$OFF" || { say "VM clock offset not read: M6 is fitted without it"; OFF=""; }
say "standin-jitter: movers '$MOVERS', legs '$LEGS', VM clock offset ${OFF:-unknown} ms"

BAD=""
LEGS_MEASURED=0
for M in $MOVERS; do
	W=$(other_game "$M")
	d=$(dist_xy "$(pos_of host)" "$(pos_of vm)")
	[ -n "$d" ] && [ "$d" -le 1500 ] || verdict VOID "the two players are not within 1500 units of each other (${d:-other spaces})"
	ID=$([ "$M" = vm ] && echo 2 || echo 1)   # the mover's id, as the watcher's stand-in rows name it (ep<id>, p<id>)
	view "$M" third; weapon "$M" off
	for leg in $LEGS; do
		bash "$RIG/dcfast.sh" both "trace start 240 probe" >/dev/null
		dc "$M" focus >/dev/null; sleep 0.5
		"leg_$leg"
		sleep 0.5
		hs=$(dc host "trace stop"); vs=$(dc vm "trace stop")
		H=$REPRO_OUT/$M-$leg-host.csv; V=$REPRO_OUT/$M-$leg-vm.csv
		cp "$HOST_F4SE/F4Multiplayer_trace.csv" "$H"
		scp -q -i "$VM_KEY" "$VM_SSH:$VM_F4SE/F4Multiplayer_trace.csv" "$V"
		WF=$([ "$W" = host ] && echo "$H" || echo "$V"); MF=$([ "$W" = host ] && echo "$V" || echo "$H")
		{
			echo "== $M moves, $W watches: $leg (host: $hs | vm: $vs)"
			sm=$(awk -f "$RIG/smooth.awk" -v who="ep$ID" -v label="M1/M2 stand-in as the $W draws it" "$WF"); echo "$sm"
			awk -f "$RIG/smooth.awk" -v who=me -v label="M1/M2 the $M's player in their own game" "$MF"
			ji=$(awk -f "$RIG/jitter.awk" -v who="ep$ID" -v label="stand-in as the $W draws it" "$WF"); echo "$ji"
			awk -f "$RIG/jitter.awk" -v who=sme -v label="S2 the $M's own player" "$MF"
			# mirrored NPCs and game NPCs near the watcher (the control), those that moved in this leg
			for e in $(awk -F, 'FNR > 1 && $2 ~ /^en/ { print $2 }' "$WF" | sort | uniq -c | sort -rn | awk '$1 > 60 { print $2 }' | head -3); do
				awk -f "$RIG/smooth.awk" -v who="$e" -v label="M1/M2 mirrored NPC $e" "$WF" | grep -v 'too few\|not enough'
				awk -f "$RIG/jitter.awk" -v who="$e" -v label="mirrored NPC $e" "$WF" | grep -v 'too few'
			done
			for c in $(awk -F, 'FNR > 1 && $2 ~ /^n[0-9A-F]{8}$/ { print $2 }' "$WF" | sort | uniq -c | sort -rn | awk '$1 > 60 { print $2 }' | head -5); do
				awk -f "$RIG/smooth.awk" -v who="$c" -v label="M1/M2 control: game NPC $c in the $W's game" "$WF" | grep -v 'too few\|not enough'
			done
			[ -n "$OFF" ] && bash "$RIG/trace.sh" analyse "$H" "$V" "$OFF" 2>&1 | grep -E "sees them:" | sed 's/^/M6 /'
		} | tee -a "$REPORT" | tee -a "$REPRO_OUT/run.log"
		# The bars, on the flat legs only
		case " $FLAT " in *" $leg "*) ;; *) continue ;; esac
		mean=$(grep -oE 'mean [0-9.]+%' <<<"$sm" | head -1 | grep -oE '[0-9.]+'); p95=$(grep -oE 'p95 [0-9]+%' <<<"$sm" | grep -oE '[0-9]+')
		side=$(grep -oE 'way it went [0-9]+/[0-9]+ \([0-9.]+%' <<<"$ji" | grep -oE '[0-9.]+%' | tr -d '%')
		[ -n "$mean" ] || { say "[$M/$leg] no moving stand-in frames in the $W's trace"; continue; }
		LEGS_MEASURED=$((LEGS_MEASURED + 1))
		awk -v m="$mean" -v p="$p95" -v s="${side:-0}" 'BEGIN { exit !(m > 5 || p > 12 || s > 1) }' &&
			BAD="$BAD [$M moves, $leg] step speed off ${mean}% mean, ${p95}% p95; Direction off on ${side:-?}% of frames;"
	done
done
[ "$LEGS_MEASURED" -gt 0 ] || verdict VOID "no flat leg had a moving stand-in in the watcher's trace (a build without trace probe?)"
[ -n "$BAD" ] && verdict YES "the stand-in misses the bars (5% mean, 12% p95 step speed; 1% Direction) on:$BAD see report.txt"
verdict NO "every flat leg's stand-in steps within 5% mean and 12% p95 of its pace and plays the way it goes; see report.txt"
