#!/bin/bash
# grab-on-friend.sh: a Deathclaw's grab on a friend's stand-in is played on the friend's real player, and they always get free (PR #1227).
#
# The host's game runs a Deathclaw and starts its grab 001A6D8F on the VM's stand-in by the dev channel (`pairidle`); the VM's game
# has to play it on its own player. Two grabs: one in first person left to end by itself, one in third person cut off by removing the
# Deathclaw about 1 s after the start. If the engine refuses the first one in first person, that is an answer, not a fault: its hit
# must still count, and the normal end is then tried in third person.
# Set-up, said where it happens: the host's player in god mode, the VM's not; the VM's health raised by 5000 (console modav, put back
# at the end); the host walks to the stand-in; the Deathclaw is made there (dev spawn, console moveto beside the stand-in), told not to fight.
# For each grab: the `grabs:` line of both games before and after, the health samples, the hits taken against those made real, the
# player's animation events (staggers beyond one a hit are a second flinch), and a walk with the stick after it.
# REPRO: NO   played and over in both ways, each hit once, no second flinch, nothing left over, freed=0, the player walks (exit 0).
#        YES  anything else, named (exit 1). A player who stays stuck ends the run there.
#        VOID the scene was not reached, or the grab did not begin in the host's game (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
T=vm; F=host; IDLE=001A6D8F; BASE=${DEATHCLAW:-0001DB4C}; WATCH=${WATCH:-15}
REPRO_YES_EXIT=1
run_cap 540
view() {   # as pair-on-player.sh's
	local want=$1 c
	dc "$T" 'pad unplug' >/dev/null; sleep 1
	for _ in 1 2 3 4; do
		c=$(field "$(dc "$T" controls)" camera)
		[ "$want" = first ] && [ "$c" = 0 ] && return 0
		[ "$want" = third ] && is_int "$c" && [ "$c" != 0 ] && return 0
		dc "$T" focus >/dev/null; dc "$T" "mouse wheel $([ "$want" = third ] && echo -120 || echo 480)" >/dev/null; sleep 1.2
	done
	return 1
}
grabs() { dc "$1" 'net status' | perl -ne 'print "$1\n" if /(grabs: reported=.*? waiting=\d+)/' | head -1; }
hits() { local s; s=$(dc "$T" 'net status'); echo "$(grep -oE 'hits: taken=[0-9]+' <<<"$s" | head -1 | grep -oE '[0-9]+$') $(grep -oE ' realHits=[0-9]+' <<<"$s" | head -1 | grep -oE '[0-9]+$')"; }
marked() { field "$(dc "$T" controls)" inSyncAnim; }
begun() { rsince "$F" "$N" | grep 'SyncAnimProbe: a paired animation started' | grep -q "$D .*$IDLE"; }
# track <name> <ref in the runner's game>: every 0.2 s, where the player, their stand-in and the attacker are in both games (AMD, 2026-12-24:
# a stand-in stood 350 units off as a grab began). One file a game, <name>-pos-<game>.txt; ends when <name>.stop is made.
track() {
	local n=$1 d=$2 c g; c=$(dc "$T" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2)
	for g in "$F" "$T"; do
		( while [ ! -e "$REPRO_OUT/$n.stop" ]; do
			if [ "$g" = "$F" ]; then echo "$(date +%T.%3N) player $(dc "$g" pos | cut -c1-120) | stand-in $(dc "$g" "refinfo $P" | cut -c1-160) | attacker $(dc "$g" "refinfo $d" | cut -c1-160)"
			else echo "$(date +%T.%3N) player $(dc "$g" pos | cut -c1-120) | host's stand-in $(dc "$g" "refinfo $c" | cut -c1-160)"; fi
			sleep 0.05
		done > "$REPRO_OUT/$n-pos-$g.txt" ) &
	done
}
D=""
cleanup() {
	touch "$REPRO_OUT"/first-itself.stop "$REPRO_OUT"/third-itself.stop "$REPRO_OUT"/third-cut.stop
	[ -n "$D" ] && dc "$F" "remove $D" >/dev/null
	dc "$T" 'console player.restoreav health 10000' >/dev/null   # first: with damage left, the 5000 taken away put the player down
	dc "$T" 'console player.modav health -5000' >/dev/null; dc "$T" 'console player.restoreav health 10000' >/dev/null
	dc "$T" 'animlog off' >/dev/null; dc "$F" 'animlog off' >/dev/null; dc "$T" 'pad unplug' >/dev/null
}

need_session
[ "$(field "$(dc "$T" rules)" down)" = false ] || verdict VOID "$T is down already"
dc "$F" 'god on' >/dev/null; dc "$T" 'god off' >/dev/null
dc "$T" 'god off' | grep -q 'god=false' || verdict VOID "$T's god mode would not go off"
P=$(dc "$F" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2)
[ -n "$P" ] || verdict VOID "$F shows no stand-in of $T"
[ -n "$(grabs "$F")" ] && [ -n "$(grabs "$T")" ] || verdict VOID "no grabs: line in net status: not the build under test"
dc "$T" 'console player.modav health 5000' >/dev/null; dc "$T" 'console player.restoreav health 10000' >/dev/null
on_end cleanup
say "set-up: $T's health raised by 5000, now $(field "$(dc "$T" 'flags 00000014')" health)"
rwalk "$F" "$P" 300; say "$F walks to the stand-in ($WALKED)"

# grab <name> <first|third> <itself|cut>: 0 played; 3 the friend's game did not play it (only its hit is asked).
grab() {
	N=$1; local v=$2 end=$3 h0 r0 h1 r1 m l0 l low drops=0 seen="" free="" t0 a moved flinch g line ran
	view "$v" || verdict VOID "$T's camera would not go to the $v person"
	D=$(field "$(dc "$F" "spawn $BASE 200")" ref); [ -n "$D" ] || verdict VOID "the Deathclaw could not be made"
	dc "$F" "console $D.setav aggression 0" >/dev/null; dc "$F" "console $D.moveto $P 130 0 0" >/dev/null; dc "$F" "console $D.stopcombat" >/dev/null
	sleep 4
	say "[$N] before: $F $(grabs "$F")"; say "[$N] before: $T $(grabs "$T")"
	read -r h0 r0 <<<"$(hits)"; l0=$(field "$(dc "$T" 'flags 00000014')" health); low=$l0
	is_int "$h0" && is_int "$r0" && [ -n "$l0" ] || verdict VOID "$T's hits or health could not be read"
	dc "$T" 'animlog off' >/dev/null; dc "$T" 'animlog on' >/dev/null; dc "$F" 'animlog off' >/dev/null; dc "$F" "animlog on $D" >/dev/null
	rmark "$F" "$N"; rmark "$T" "$N"; track "$N" "$D"; sleep 0.5
	say "[$N] $v person, $end: $(dc "$F" "pairidle $D $IDLE $P" | cut -c1-200)"
	if ! wait_for 2 begun; then
		say "[$N] its own conditions said no: asked again without them: $(dc "$F" "pairidle $D $IDLE $P untested" | cut -c1-200)"
		wait_for 3 begun || verdict VOID "the grab did not begin in $F's game: $(dc "$F" syncanims | cut -c1-240)"
	fi
	if [ "$end" = cut ]; then sleep 0.3; dc "$F" "remove $D" >/dev/null; say "[$N] the Deathclaw removed about 1 s after the start"; D=""; fi
	t0=$SECONDS
	while [ $((SECONDS - t0)) -lt "$WATCH" ]; do
		m=$(marked); l=$(field "$(dc "$T" 'flags 00000014')" health)
		echo "$((SECONDS - t0)) inPair=$m health=$l" >> "$REPRO_OUT/$N.txt"
		[ "$m" = true ] && seen=1; [ "$end" = cut ] && seen=1
		if [ -n "$l" ] && awk -v a="$l" -v b="$low" 'BEGIN { exit !(a < b - 0.5) }'; then drops=$((drops + 1)); low=$l; fi
		if [ "$m" = false ] && { [ -n "$seen" ] || [ $((SECONDS - t0)) -ge 4 ]; }; then free=$((SECONDS - t0)); break; fi
		sleep 0.1
	done
	[ -n "$D" ] && { sleep 0.5; dc "$F" "remove $D" >/dev/null; D=""; }
	sleep 2; touch "$REPRO_OUT/$N.stop"; sleep 0.5   # a hit on its way, and the watch for a player left in the pair
	l=$(field "$(dc "$T" 'flags 00000014')" health); if awk -v a="$l" -v b="$low" 'BEGIN { exit !(a < b - 0.5) }'; then drops=$((drops + 1)); low=$l; fi
	read -r h1 r1 <<<"$(hits)"; h1=$((h1 - h0)); r1=$((r1 - r0))
	dc "$T" 'animlog off' > "$REPRO_OUT/$N-events-$T.txt"; dc "$F" 'animlog off' > "$REPRO_OUT/$N-events-$F.txt"
	flinch=$(grep -oiE 'stagger(start|ed)?|recoil[a-z]*' "$REPRO_OUT/$N-events-$T.txt" | grep -viE 'stop|end' | wc -l)
	rsince "$F" "$N" > "$REPRO_OUT/$N-$F.log"; rsince "$T" "$N" > "$REPRO_OUT/$N-$T.log"
	for g in "$F" "$T"; do grep -E 'GrabSync:|SyncAnimProbe: a paired|RealHits: a|our player was hit|a hit by' "$REPRO_OUT/$N-$g.log" | cut -c1-300 | head -10 | while read -r line; do say "[$N] $g: $line"; done; done
	say "[$N] after: $F $(grabs "$F")"; say "[$N] after: $T $(grabs "$T")"
	say "[$N] $T's health $l0 -> $l in $drops seen drops; hits taken $h1, made real $r1; HitFrames of the Deathclaw in $F: $(grep -oi hitframe "$REPRO_OUT/$N-events-$F.txt" | wc -l); staggers or recoils of $T: $flinch; let go after ${free:-never} s"
	if [ "$(marked)" = true ] || [ -z "$free" ]; then verdict YES "[$N] $T's player is still in the pair: stuck"; fi
	a=$(pos_of "$T"); dc "$T" 'pad stick l 0 1 1500' >/dev/null; sleep 2.5; moved=$(dist_xy "$a" "$(pos_of "$T")"); dc "$T" 'pad unplug' >/dev/null
	say "[$N] $T walked $moved units with the stick forward afterwards"
	is_int "$moved" && [ "$moved" -ge 60 ] || verdict YES "[$N] $T does not walk after the grab ($moved units)"
	ran=0; grep -E 'SyncAnimProbe: a paired animation started' "$REPRO_OUT/$N-$T.log" | grep -q "(player).*$IDLE" || ran=3
	[ "$h1" = "$r1" ] || BAD="$BAD [$N] hits taken $h1 but made real $r1;"
	[ "$end" = itself ] && [ "$h1" -lt 1 ] && BAD="$BAD [$N] no hit was reported;"
	[ "$drops" -le "$r1" ] && { [ "$r1" = 0 ] || [ "$drops" -ge 1 ]; } || BAD="$BAD [$N] health dropped $drops times for $r1 hits;"
	[ "$flinch" -le "$r1" ] || BAD="$BAD [$N] $flinch staggers for $r1 hits;"
	for g in "$F" "$T"; do line=$(grabs "$g"); grep -qE ' freed=0 .* own=0 theirs=0 waiting=0$' <<<"$line" || BAD="$BAD [$N] $g left over: $line;"; done
	return $ran
}
BAD=""; FIRST=played
grab first-itself first itself; r=$?
if [ $r = 3 ]; then FIRST="refused by the engine"; say "in first person $T's game did not play it: the normal end is tried in third person"; sleep 4
	grab third-itself third itself || BAD="$BAD [third-itself] not played on $T's player;"; fi
sleep 4
grab third-cut third cut || BAD="$BAD [third-cut] not played on $T's player;"
[ -z "$BAD" ] || verdict YES "first person: $FIRST;$BAD"
verdict NO "first person: $FIRST; a normal end and a cut both let the player go, who walked; each hit counted once, no second flinch, nothing left over"
