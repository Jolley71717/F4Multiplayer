#!/bin/bash
# standin-strafe-back.sh [movers]: a friend's strafes and backing up are drawn otherwise than their own game draws them (seen
# 2026-12-14, two players on 0.30.0). The joiner watching the host saw a strafe as a full-speed run facing the way it went, and
# backing up as forward-running legs going back; the host watching the joiner saw strafes right and backing up as a moonwalk.
# What the game's own graphs hold (its Animations archive, read 2026-12-16): weapon away (MTBehavior) only forward clips,
# leans and 180 degree turns, so a holstered body has no strafe or backpedal of its own; weapon out (WeaponBehavior) a Forward
# and a Backward state for each walk and run machine.
#
# Each of the movers (default "host vm") in turn moves with the pad's left stick (real input, `pad stick`), while the other
# game (the watcher) looks at their stand-in. For each camera (third, first), weapon (away, out), pace (walk: the stick at
# WALK, run: full) and way (left, right, back) one take of TAKE_MS, then the stick the other way to come back (not judged).
# Each take is traced in both games (dev `trace start 60 probe`: the mover's sme rows, the stand-in's ep rows) and probed
# (dev `legsprobe`: the mover's own graph, me, and the stand-in's, p<id>), and tools/rig/waytake.awk judges it: whether the
# stand-in faced the way its friend's state asked, whether the clip its legs played (its root motion, engWay) went the way
# the body really went, and whether its graph itself entered a Backward state when the state asked it to go back (our own
# writes are not read, since they read back right under a forward clip). The mover's id comes from their `net status`. A
# take whose camera or weapon was not the one its name says is reported and left out of the verdict.
# REPRO: YES when any judged take has facing OFF or TURNED, legs OFF or way MISSED; NO when at least 12 takes of each mover were judged
# and none did; VOID otherwise (the two not near, no stand-in, the pad not hooked). The numbers per take are in report.txt.
# Start with both players in one session on open, flat ground, within 1500 units, each with 300 units clear around them.
# Nothing is teleported and no console placement is used.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
MOVERS=${1:-host vm}
WALK=${WALK:-0.35}
TAKE_MS=${TAKE_MS:-1800}
run_cap 2400
need_session
REPORT=$REPRO_OUT/report.txt
: > "$REPORT"

# view <who> first|third: that player's camera, by the mouse wheel until `controls` says camera=0 for first person (no key sent
# through the dev channel switched the view on the rig, 2026-11-29: tools/rig/repro/standin-jitter.sh). The pad is unplugged for it:
# with a pad in, the game takes no wheel, and the third person takes ran in first person (2026-12-16).
view() {
	local who=$1 want=$2 i c said=1
	dc "$who" "pad unplug" >/dev/null; sleep 1
	for i in 1 2 3; do
		c=$(field "$(dc "$who" controls)" camera)
		{ [ "$want" = first ] && [ "$c" = 0 ]; } || { [ "$want" = third ] && is_int "$c" && [ "$c" != 0 ]; } && { said=0; break; }
		dc "$who" focus >/dev/null; dc "$who" "mouse wheel $([ "$want" = third ] && echo -120 || echo 480)" >/dev/null; sleep 1.2
	done
	[ $said = 0 ] || say "[$who] could not put the camera in $want person (camera=$c): those takes run as it is"
	dc "$who" "pad stick l 0 0 100" >/dev/null; sleep 1   # the pad back in before the takes
	return $said
}
weapon() { dc "$1" "draw $2" >/dev/null; sleep 1.5; }
# stick <who> <x> <y> <ms>: the pad's left stick held that long (returns at once)
stick() { dc "$1" "pad stick l $2 $3 $4" >/dev/null; }
fetch() {  # fetch <game> <dev file> <to>
	if [ "$1" = host ]; then cp -f "$HOST_F4SE/$2" "$3"; else scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:$VM_F4SE/$2" "$3"; fi
}

on_end bash "$RIG/dcfast.sh" both "trace stop"
on_end bash "$RIG/dcfast.sh" both "legsprobe stop"
on_end bash "$RIG/dcfast.sh" both "pad unplug"
on_end dc host "draw off"
on_end dc vm "draw off"

JUDGED=""
for M in $MOVERS; do
	W=$(other_game "$M")
	d=$(dist_xy "$(pos_of host)" "$(pos_of vm)")
	is_int "$d" && [ "$d" -le 1500 ] || verdict VOID "the two players are not within 1500 units of each other (${d:-other spaces})"
	SI=$(dc "$W" 'net status' | grep -oE "puppet=FF[0-9A-F]+" | head -1 | cut -d= -f2)
	[ -n "$SI" ] || verdict VOID "no stand-in of the $M's player in the $W's game ('net status' names no puppet)"
	ID=$(field "$(dc "$M" 'net status')" id)   # the mover's id, as the watcher's rows name it (ep<id>, p<id>), which a rejoin changes
	is_int "$ID" && [ "$ID" -gt 0 ] || verdict VOID "the $M's player id was not read from 'net status' ($ID)"
	say "== the $M moves (player $ID), the $W watches its stand-in $SI; $(dc "$W" puppetlegs)"
	echo "== the $M moves, the $W watches" >> "$REPORT"
	pad=$(dc "$M" "pad stick l 0 0 100")
	grep -q "^error" <<<"$pad" && verdict VOID "the $M's pad: $pad"
	n=0
	for v in third first; do
		view "$M" "$v"
		for w in off on; do
			weapon "$M" "$w"
			for pace in walk run; do
				s=$([ "$pace" = walk ] && echo "$WALK" || echo 1)
				for way in left right back; do
					case $way in left) x=-$s y=0 ;; right) x=$s y=0 ;; back) x=0 y=-$s ;; esac
					T="$v-weapon$w-$pace-$way"
					dc "$W" "turnto $SI 300" >/dev/null; sleep 0.6
					bash "$RIG/dcfast.sh" both "trace start 60 probe" >/dev/null
					dc "$M" "legsprobe start me" >/dev/null; dc "$W" "legsprobe start standins" >/dev/null
					stick "$M" "$x" "$y" "$TAKE_MS"; sleep "$(awk -v m="$TAKE_MS" 'BEGIN { printf "%.1f", m / 1000 + 0.5 }')"
					bash "$RIG/dcfast.sh" both "trace stop" >/dev/null
					dc "$M" "legsprobe stop" >/dev/null; dc "$W" "legsprobe stop" >/dev/null
					B=$REPRO_OUT/$M-$T
					fetch "$M" F4Multiplayer_trace.csv "$B-mover-trace.csv"; fetch "$W" F4Multiplayer_trace.csv "$B-watcher-trace.csv"
					fetch "$M" F4Multiplayer_legs.csv "$B-mover-legs.csv"; fetch "$W" F4Multiplayer_legs.csv "$B-watcher-legs.csv"
					line=$(gawk -f "$RIG/waytake.awk" -v ID="$ID" -v TAKE="$M-$T" "$B-mover-trace.csv" "$B-watcher-trace.csv" "$B-mover-legs.csv" "$B-watcher-legs.csv")
					echo "$line" | tee -a "$REPORT" | sed 's/^/  /'
					# Judged only when the take ran as named: the camera and weapon the mover's game had are in the line.
					wantFirst=$([ "$v" = first ] && echo 1 || echo 0); wantDrawn=$([ "$w" = on ] && echo 1 || echo 0)
					if ! grep -q "facing=" <<<"$line"; then
						:
					elif [ "$(field "$line" first)" != "$wantFirst" ] || [ "$(field "$line" drawn)" != "$wantDrawn" ]; then
						sed -i '$ s/$/ (LEFT OUT: not the camera or weapon its name says)/' "$REPORT"
					else
						n=$((n + 1))
					fi
					# back to where they were, the other way (not judged)
					stick "$M" "$(awk -v a="$x" 'BEGIN { print -a }')" "$(awk -v a="$y" 'BEGIN { print -a }')" "$TAKE_MS"
					sleep "$(awk -v m="$TAKE_MS" 'BEGIN { printf "%.1f", m / 1000 + 0.6 }')"
				done
			done
		done
	done
	view "$M" third; weapon "$M" off
	JUDGED="$JUDGED $M=$n"
	[ "$n" -ge 12 ] || verdict VOID "only $n takes of the $M's were judged (want 12): see report.txt"
done

bad=$(grep -v "LEFT OUT" "$REPORT" | grep -E "facing=OFF|facing=TURNED|legs=OFF|way=MISSED" | awk '{ print $1 }' | tr '\n' ' ')
[ -n "$bad" ] && verdict YES "takes drawn otherwise than their friend's game draws them:$( [ ${#bad} -gt 300 ] && echo " ${bad:0:300}..." || echo " $bad")"
verdict NO "every judged take faced, stepped and went back as the friend's state asked (judged:$JUDGED)"
