#!/bin/bash
# bench-attacked.sh [map]: the host is shot at a weapons workbench, in rounds (tools/rig/plans/bench-attacked.plan, GitHub #1579).
#
# The game's own way out is the reaction to a hit (+CD6F70, ID 2231180), which for a player in furniture calls
# Actor::StopInteractingQuick (+CDBFA0, ID 2231227) without the instant flag: the menus told to hide, the camera put back, sit state 4 and
# the exit idle. The idle's end (PlayerFurnitureExitHandler, +DFD8D0, ID 2235292) sets sit state 0. A hit in state 4 does nothing more.
# So the rounds vary when the first shots come: before the E, on the way in, as the menu opens, and with the menu up for a while.
#
# Exit 0 when every round with a hit let the player go (REPRO: NO), 1 when one did not (REPRO: YES), 2 when no round got as far (VOID).
cd "$(dirname "$0")" || exit 2
REPRO_NAME=bench-attacked
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/bench-attacked}}
. ./lib.sh
REPRO_YES_EXIT=1
run_cap "${REPRO_CAP:-1700}"
BENCH=${BENCH:-001AB844}; RAIDER=${RAIDER:-001AE38D}; PISTOL=00004822; RING=${RING:-260}; N=${N:-3}
ROUNDS=${ROUNDS:-"none up5 -1 0 1 2 up5 up3 none"}   # none: no shooters, the menu told to hide after 6 s (what an ordinary way out takes). upN: shooters N s after the menu opened. A number: shooters so many s after the E (minus: before)
WATCH=${WATCH:-22}; FREE=${FREE:-12}               # s sampled a round; s after the first hit by which the player must be free

sit() { field "$(dc host pos)" sit; }
camera() { dc host controls | grep -oE 'camera=[^ |]+' | cut -d= -f2; }
open() { dc host menus | grep -oE '^open=.*' | sed 's/longest.*//' | grep -oE '[A-Za-z]+Menu' | paste -sd,; }
bench_menu() { [[ $(open) == *ExamineMenu* ]]; }
health() { field "$(dc host pos)" hp; }
xy() { dc host pos | grep -oE '(^| )[xy]=[-0-9.]+' | head -2 | cut -d= -f2 | paste -sd' '; }
apart() { awk -v a="$1" -v b="$2" 'BEGIN { split(a, p, " "); split(b, q, " "); printf "%.0f", sqrt((p[1] - q[1]) ^ 2 + (p[2] - q[2]) ^ 2) }'; }
FOES=""
shooters() { FOES=$(dc host "spawnenemies $RAIDER $N $RING" | grep -oE 'ids=[0-9A-F,]+' | cut -d= -f2 | tr , ' '); [ -n "$FOES" ] || return 1
	local f; for f in $FOES; do dc host "console $f.modav health 3000" >/dev/null; dc host "console $f.startcombat player" >/dev/null; done; }   # set-up (console): hardy, so Sanctuary's own don't end them, and after the player
no_shooters() { local f; for f in $FOES; do dc host "remove $f" >/dev/null; done; FOES=""; dc host 'console player.stopcombat' >/dev/null; }
at_bench() {   # set-up (console): placed 130 units from the bench, on the first side from which the crosshair gets it
	[ "$BY" = console ] && return 0
	local b a x how; b=$(dc host "refinfo $BENCH")
	for a in $SIDE 0 45 90 135 180 225 270 315; do
		x=$(awk -v x="$(field "$b" x)" -v y="$(field "$b" y)" -v z="$(field "$b" z)" -v r="$(field "$b" rz)" -v a="$a" 'BEGIN { t = (r + a) * 3.14159265 / 180; printf "%.1f %.1f %.1f", x + 130 * sin(t), y + 130 * cos(t), z + 8 }')
		set -- $x; dc host "console player.setpos x $1" >/dev/null; dc host "console player.setpos y $2" >/dev/null; dc host "console player.setpos z $3" >/dev/null; sleep 1.5
		for how in "" aim "aim -25" "aim 20"; do
			dc host "turnto $BENCH 300 $how" >/dev/null; sleep 0.8
			dc host controls | grep -qi "pick=$BENCH qc=1" && { [ "$SIDE" = "$a" ] || say "the bench is taken from its side at $a degrees"; SIDE=$a; BY=pad; return 0; }
		done
		[ -z "$LOOKED" ] && say "  from $a degrees: $(dc host controls | grep -oE 'pick=[^ ]+ qc=[01]'), $(dc host pos | grep -oE ' [xyz]=[-0-9.]+' | paste -sd' ')"
	done
	# no side gives it to the crosshair: the same use asked for by console (the bench's own Activate by the player)
	[ -z "$LOOKED" ] && say "the crosshair gets the bench from no side: it is used by console (activate player) from here on"
	LOOKED=1; BY=console; SIDE=${SIDE:-0}; return 0
}
SIDE=""; BY=""; LOOKED=""
stands() { local a b; a=$(xy); sleep 0.7; b=$(xy); [ "$(apart "$a" "$b")" -lt 3 ]; }
moved() {   # how far the stick takes the player
	local a b; dc host 'pad stick l 0 0 200' >/dev/null; sleep 0.5; a=$(xy); dc host 'pad stick l 0 -1 1200' >/dev/null; sleep 1.7; b=$(xy); apart "$a" "$b"
}
use() { if [ "$BY" = console ]; then dc host "console $BENCH.activate player" >/dev/null; else dc host 'pad button a' >/dev/null; fi; }
# after_us: every raider after the player, told again when it turned to somebody else (console startcombat, set-up); what they do is noted
after_us() { local f c t all=""; for f in $FOES; do c=$(dc host "combat $f"); t=$(field "$c" target); all="$all $f>$t/$(field "$c" dead)"; [ "$t" = 00000014 ] || { dc host "console $f.stopcombat" >/dev/null; dc host "console $f.startcombat player" >/dev/null; }; done; echo "$(date +%T) round $r:$all" >> "$REPRO_OUT/targets.txt"; }
# elsewhere: a bench in the game's own test room, where nobody else is there to be shot at
elsewhere() {
	say "no shot reached the player here: on to the weapons bench of the game's test room (console coc CTEST, set-up)"
	dc host 'console coc CTEST' >/dev/null; sleep 5; wait_ingame host 60 || verdict VOID "the test room did not load"; sleep 4
	BENCH=00247F63; SIDE=""; BY=""; LOOKED=""; RING=200; MOVED=1; dc host focus >/dev/null
	say "there: $(dc host status | cut -c1-120); bench $(dc host "refinfo $BENCH" | cut -c1-120)"
}
standing() { [ "$(sit)" = 0 ]; }
ms() { date +%s%3N; }

need_session
dc host "console player.additem $PISTOL 1" >/dev/null
dc host 'god off' >/dev/null; dc host 'console player.modav health 9000' >/dev/null; sleep 1; say "god: $(field "$(dc host status)" god)"
say "set-up (console): a pistol, health $(health); bench $(dc host "refinfo $BENCH" | cut -c1-200)"
dc host focus >/dev/null; dc host 'pad stick l 0 0 300' >/dev/null; sleep 1.2
DRY=0; MOVED=""; STUCK=0; TRIED=0; HELD=0; r=0
say "set-up (console): the friend is sent away to Red Rocket, so the raiders have only the host's player"; dc vm 'console coc RedRocketExt' >/dev/null
set -- "$1" $ROUNDS; MAP=$1; shift
while [ $# -gt 0 ]; do
	when=$1; shift
	r=$((r + 1)); S=$REPRO_OUT/round-$r.tsv; rmark host round
	at_bench || { say "round $r ($when): the crosshair never came on the bench: $(dc host controls | grep -oE 'pick=.{0,40}')"; if [ $r = 3 ] && [ -z "$SIDE" ]; then verdict VOID "the bench could not be reached from any side"; fi; continue; }
	h0=$(health); spawned=""
	if [[ $when == -* ]]; then shooters; spawned=$(ms); sleep "${when#-}"; fi
	t0=$(ms); use; opened=""; hit=""; free=""; last=""; out=""; told=""; held=0
	while :; do
		now=$(ms); t=$((now - t0)); [ $t -gt $((WATCH * 1000)) ] && break
		q=$(dc host pos); p=$(field "$q" sit); h=$(field "$q" hp); m=$(open); c=$(camera)
		[[ -z $opened && $m == *ExamineMenu* ]] && opened=$t
		[ "$when" = none ] && [ -z "$told" ] && [ -n "$opened" ] && [ $((t - opened)) -ge 6000 ] && { dc host 'menu ExamineMenu hide' >/dev/null; told=$t; }
		if [ -z "$spawned" ] && [ "$when" != none ]; then
			if [[ $when == up* ]]; then [ -n "$opened" ] && [ $((t - opened)) -ge $((${when#up} * 1000)) ] && { shooters; spawned=$now; }
			elif [ $t -ge $((when * 1000)) ]; then shooters; spawned=$now; fi
		fi
		[ -z "$hit" ] && awk -v a="$h" -v b="$h0" 'BEGIN { exit !(a != "" && a < b - 0.5) }' && hit=$t
		[ -n "$spawned" ] && [ -z "$hit$out" ] && [ $((now - held)) -gt 2500 ] && { after_us; held=$now; }
		s="sit=$p camera=$c menus=$m"; [ "$s" != "$last" ] && { echo "$t	$s	health=$h" >> "$S"; last=$s; }
		[ -z "$out" ] && [ -n "$opened" ] && { [ "$p" = 4 ] || [[ $m != *ExamineMenu* ]]; } && out=$t   # on the way out of the bench
		[ -n "$out" ] && [ -z "$free" ] && [ "$p" = 0 ] && [[ $m != *ExamineMenu* ]] && free=$t
		[ -n "$out" ] && [ -n "$free" ] && break
		[ -n "$out" ] && [ $((t - out)) -gt $((FREE * 1000)) ] && break
	done
	if [ -z "$out" ]; then say "round $r ($when): menu at ${opened:-never} ms, first hit ${hit:-never}, the player never began to leave"; [ -n "$hit" ] && HELD=$((HELD + 1))
	else
		[ "$when" = none ] || TRIED=$((TRIED + 1)); d=$(moved)
		say "round $r ($when): menu at ${opened:-never} ms, first hit seen at ${hit:-never}, on the way out at $out, free at ${free:-never}; the stick moves the player $d; $(tail -1 "$S" | cut -f2)"
		if [ -z "$free" ] || [ "$d" -lt 40 ]; then
			STUCK=$((STUCK + 1)); say "round $r: NOT LET GO. $(dc host controls | cut -c1-900)"; say "$(dc host pos | cut -c1-300)"; say "$(dc host benchwatch | cut -c1-400)"
			e0=$SECONDS; for i in $(seq 1 20); do sleep 3; say "  +$((SECONDS - e0)) s: sit=$(sit) camera=$(camera) menus=$(open) moves $(moved)"; [ "$(sit)" = 0 ] && break; done
			rlog host 300 > "$REPRO_OUT/round-$r-stuck.log"
		fi
	fi
	tr '\t' ' ' < "$S" | sed 's/^/    /' | tee -a "$REPRO_OUT/run.log"
	[ "$when" != none ] && { if [ -z "$hit$out" ]; then DRY=$((DRY + 1)); else DRY=0; fi; }
	no_shooters; bench_menu && dc host 'menu ExamineMenu hide' >/dev/null; wait_for 20 standing || say "  still sit=$(sit) before the next round"; sleep 1
	[ $DRY -ge 2 ] && [ -z "$MOVED" ] && { elsewhere; set -- none up5 -1 0 1 2 up5 up3; }
done
if [ -n "$MAP" ]; then   # the map travel by pad, tried once in the same turn
	for m in 0009B1B1; do dc host "console $m.cf \"ObjectReference.AddToMap\" 1" >/dev/null; done
	bash "$RIG/maptravel.sh" host 0009B1B1 Tenpines > "$REPRO_OUT/travel.log" 2>&1; say "map travel by pad: exit $?, $(tail -1 "$REPRO_OUT/travel.log")"
fi
[ $TRIED = 0 ] && verdict VOID "no round had the player shot out of the bench ($HELD with a hit that did not take them out)"
[ $STUCK = 0 ] && verdict NO "$TRIED rounds shot out of the bench, the player was let go each time ($HELD with a hit that did not take them out)"
verdict YES "$STUCK of $TRIED rounds left the player held at the bench"
