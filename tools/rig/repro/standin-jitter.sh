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
# Start with both players in one session on open, flat ground, within 1500 units of each other, the mover facing 75 m of clear
# ground (the longest leg, the three sprints, goes about that far). After each flat leg the mover walks back to where they started
# and a few steps on to face the way they did (the pad: real movement, untraced), and the watcher too when they ran alongside:
# so every leg's stand-in is drawn near, and the next mover still finds the two within 1500 units. Nothing is teleported;
# console steps are said where they happen (none in the default course).
#
# REPRO: YES when a flat leg's stand-in misses the bars on what is DRAWN (jitter.awk's D line: the place its 3D was drawn at,
# frame to frame: back-steps or reversals on more than 1% of its moving frames, or its step speed off its 300 ms average by more
# than 15% mean or 40% p95), or plays a Direction more than 45 degrees off on more than 1% of them. The put path (M1) is printed
# but is no bar: 2026-11-29 the glided put path was 7% off while the drawn body was 298% off and stepped back on 18% of its
# frames (the engine walked it on along its heading between our updates, src/game/StandInMove.h). Also YES when the stand-in's
# drawn height misses the vertical bars (jitter.awk's V line, against the mover's own trace) on the jump, stairs or ledge leg.
# NO when every flat leg meets them, and every one of those legs the vertical ones. VOID when the two are not near each other or no leg had a moving stand-in.
# All the numbers are in $REPRO_OUT/report.txt either way.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
MOVERS=${1:-vm host}
run_cap 2400
need_session
REPORT=$REPRO_OUT/report.txt
: > "$REPORT"

# view <who> first|third: that player's camera (the mouse wheel, `mouse wheel`, turned until `controls` says camera=0 for
# first person: no key sent through the dev channel switched the view on the rig, 2026-11-29; F is the Favorites menu)
view() {
	local who=$1 want=$2 i c
	for i in 1 2 3; do
		c=$(field "$(dc "$who" controls)" camera)
		{ [ "$want" = first ] && [ "$c" = 0 ]; } || { [ "$want" = third ] && is_int "$c" && [ "$c" != 0 ]; } && return 0
		dc "$who" focus >/dev/null; dc "$who" "mouse wheel $([ "$want" = third ] && echo -120 || echo 480)" >/dev/null; sleep 1.2
	done
	say "[$who] could not put the camera in $want person (camera=$c): the leg runs as it is (S2 splits by the camera it had)"
	return 1
}
weapon() { dc "$1" "draw $2" >/dev/null; sleep 1.5; }
# start_of <who>: "x y fx fy": where that player stands, and a point 200 units ahead of them (pos's rz, degrees)
start_of() { awk -v p="$(dc "$1" pos)" 'BEGIN { n = split(p, f, " "); for (i = 1; i <= n; i++) { split(f[i], kv, "="); v[kv[1]] = kv[2] } if (v["x"] == "" || v["rz"] == "") exit; r = v["rz"] * 3.14159265 / 180; printf "%d %d %d %d", v["x"], v["y"], v["x"] + 200 * sin(r), v["y"] + 200 * cos(r) }'; }
# home <who> <x y fx fy>: that player walks back to (x,y) and on toward (fx,fy), so they face the way they started
home() {
	local who=$1
	[ -n "$5" ] || return 0
	rwalk "$who" "$2" "$3" 60 1.0 || say "[$who] the walk back to the start ($2,$3) ended: $WALKED"
	rwalk "$who" "$4" "$5" 120 0.4 || say "[$who] the turn back to the course ended: $WALKED"
}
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
	MS=$(start_of "$M"); WS=$(start_of "$W")
	[ -n "$MS" ] || say "[$M] start not read: the mover is not walked back between legs"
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
			ji=$(awk -f "$RIG/jitter.awk" -v who="ep$ID" -v label="stand-in as the $W draws it" "$WF" "$MF"); echo "$ji"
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
		# Back to the start after a flat leg, untraced: the course goes on one way, and the next leg's stand-in is to be drawn near
		case " $FLAT " in *" $leg "*) home "$M" $MS ;; esac
		[ "$leg" = alongside ] && home "$W" $WS
		# The vertical bar (V), on the legs that go up or down
		case " $leg " in *" jump "*|*" stairs "*|*" ledge "*)
			vert=$(grep -F "  V drawn vertical against" <<<"$ji")
			if grep -q " FAIL (bars" <<<"$vert"; then
				BAD="$BAD [$M moves, $leg] drawn height: $(sed -E 's/^.* spans \([^)]*\) \| //; s/ \| (engine vertical|FAIL).*$//' <<<"$vert");"
			fi ;;
		esac
		# The bars, on the flat legs only
		case " $FLAT " in *" $leg "*) ;; *) continue ;; esac
		drawn=$(grep -F "  D drawn path (what" <<<"$ji")
		side=$(grep -oE 'way it went [0-9]+/[0-9]+ \([0-9.]+%' <<<"$ji" | grep -oE '[0-9.]+%' | tr -d '%')
		[ -n "$drawn" ] || { say "[$M/$leg] no moving stand-in frames drawn in the $W's trace"; continue; }
		LEGS_MEASURED=$((LEGS_MEASURED + 1))
		if grep -q " FAIL (bars" <<<"$drawn" || awk -v s="${side:-0}" 'BEGIN { exit !(s > 1) }'; then
			BAD="$BAD [$M moves, $leg] drawn: $(sed -E 's/^.* frames \| //; s/ \| velocity change.*$//' <<<"$drawn"); Direction off on ${side:-?}% of frames;"
		fi
	done
	# The optional legs end where their places are: back to the start for the next mover
	[ "$LEGS" = "$FLAT" ] || home "$M" $MS
done
[ "$LEGS_MEASURED" -gt 0 ] || verdict VOID "no flat leg had a moving stand-in in the watcher's trace (a build without trace probe?)"
[ -n "$BAD" ] && verdict YES "the drawn stand-in misses the bars (back-steps and reversals 1%, step speed 15% mean and 40% p95; Direction 1%) on:$BAD see report.txt"
verdict NO "every flat leg's stand-in is drawn without back-steps or reversals, within 15% mean and 40% p95 of its pace, and plays the way it goes; see report.txt"
