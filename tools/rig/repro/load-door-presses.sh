#!/bin/bash
# load-door-presses.sh: how many presses a load door takes. The players go back and forth through the Corvega Assembly Plant's
# load door pair (the interior's way out 00057B0E, the outside's way in 00057280), ROUNDS times each way per order, and the run
# counts the presses each player's transit took. Every press is written up as it happens: the player's distance to the door, what
# the HUD named under the crosshair (rcross: the rollover's name, so a press at a wall, at the friend's stand-in or at nothing shows),
# the door's open state in every game, whether the game read the key, and, for a press that took no one through, press_facts (the
# menus, the input layers with Activate off, the contexts) and the plugin log's last lines.
#
#   PLAYERS="host vm"   both players (a session: rig.sh join first), each order (host first, then the friend first), the second
#                       pressing GAP_MIN..GAP_MAX s after the first. PLAYERS=host: the host alone (no session needed).
#   ROUNDS=5            round trips per order
#   INPUT=pad           the virtual pad's A (as the 0.25.0 door test pressed it); INPUT=key: a real E (dev key, the game in front)
#   AIM=plain           turnto <door> 300 (the 0.25.0 test's look: toward the door's origin, 60 u up, from the feet + 120);
#                       AIM=aim: at the middle of the door's 3D from the eye (rpress_e's look)
#   WAIT=5              s a press is given to start the load (the loading screen, or a new cell) before it counts as not taken
#   VERIFY=0            1: no press until the HUD names the door under that player's crosshair (looks again at the door's middle
#                       and beside it, AIM lines; a player too far off walks back to their spot first). A press then tells the
#                       game's own answer to a press at the door apart from a press at a stand-in, a raider or nothing.
#
# Movement is real (walkto.sh: the pad's stick); the only console step is the coc to the plant at the start (said). Each round's
# DATA line is the 0.25.0 test's; PRESS lines say every press. The end: PRESSES transits=<n> first_try=<n> extra=<n> and the
# verdict: REPRO: YES when any transit took more than one press.
REPRO_NAME=${REPRO_NAME:-load-door-presses}
. "$(dirname "${BASH_SOURCE[0]}")/lib.sh"
PLAYERS=${PLAYERS:-host vm}; ROUNDS=${ROUNDS:-5}; INPUT=${INPUT:-pad}; AIM=${AIM:-plain}; WAIT=${WAIT:-5}; VERIFY=${VERIFY:-0}
GAP_MIN=${GAP_MIN:-0.5}; GAP_MAX=${GAP_MAX:-1.0}; MAX_PRESSES=${MAX_PRESSES:-5}
IN_CELL=00057127; INDOOR=00057B0E; OUTDOOR=00057280
declare -A DOOR_NAME=([$INDOOR]="COMMONWEALTH" [$OUTDOOR]="CORVEGA ASSEMBLY PLANT")   # what the HUD names each door by
declare -A SPOT_IN=([host]="-668 1620" [vm]="-612 1620") SPOT_OUT=([host]="-35898 33590" [vm]="-35842 33590")
run_cap $((ROUNDS * ${#PLAYERS} * 400 + 900))
set -- $PLAYERS; NP=$#
[ "$NP" = 2 ] && need_session
for w in $PLAYERS; do dc "$w" "god on" >/dev/null; done

# through <who> <fromCell>: that game is loading or in another cell
through() { local s; s=$(dc "$1" status); [ "$(field "$s" ingame)" = false ] || { [ -n "$(field "$s" cell)" ] && [ "$(field "$s" cell)" != "$2" ]; } || menu_open "$1" LoadingMenu; }
# reach <who>: REACH = yes when the game read the input after the press (the pad: its answered count grew; a key: front=yes)
ans() { field "$(dc "$1" pad)" answered; }
door_states() { local w o=""; for w in $PLAYERS; do o="$o $w:$(field "$(dc "$w" "openstate $1")" open)"; done; echo "${o# }"; }
look() {
	if [ "$AIM" = aim ]; then LOOK=$(dc "$1" "turnto $2 300 aim"); else LOOK=$(dc "$1" "turnto $2 300"); fi
}
# press <who> <door>: one press; REACH, and the facts before it in PRE_<who>
press() {
	local who=$1 a0 a1
	if [ "$INPUT" = key ]; then
		rkey "$who" "$VK_E" 100; REACH=$(grep -oE 'front=(yes|no)' <<<"$KEY_SAID")
	else
		a0=$(ans "$who"); dc "$who" "pad button a" >/dev/null; sleep 0.4; a1=$(ans "$who")
		is_int "$a0" && is_int "$a1" && [ "$a1" -gt "$a0" ] && REACH="pad read" || REACH="pad NOT read"
	fi
}
# aimed <who> <door> <label>: (VERIFY=1) that player looks at the door until the HUD names it: the plain look, the door's middle
# from the eye, 25 u to either side of it, 30 u above it; past all five, a walk back to their spot and the five again. 1: never named
aimed() {
	local who=$1 door=$2 label=$3 want=${DOOR_NAME[$2]} i round spot
	for round in 1 2; do
		for i in 0 1 2 3 4; do
			case $i in
				0) look "$who" "$door" ;;
				1) LOOK=$(dc "$who" "turnto $door 300 aim") ;;
				2) LOOK=$(dc "$who" "turnto $door 300 aim 0 25") ;;
				3) LOOK=$(dc "$who" "turnto $door 300 aim 0 -25") ;;
				4) LOOK=$(dc "$who" "turnto $door 300 aim 30") ;;
			esac
			sleep 0.8; rcross "$who"
			[ "$CROSS_NAME" = "$want" ] && return 0
			say "AIM $label $who look $round.$i: the HUD names '$CROSS_NAME' ($CROSS_KIND), not the door"
		done
		[ "$round" = 1 ] || break
		[ "$door" = "$INDOOR" ] && spot=SPOT_IN[$who] || spot=SPOT_OUT[$who]
		say "AIM $label $who: walks back to their spot (${!spot}) and looks again"
		# shellcheck disable=SC2086
		bash "$RIG/walkto.sh" "$who" ${!spot} 0.5 15 20 2>&1 | tail -1 | sed 's/^/  /'
	done
	return 1
}
# facts <who> <door>: the press's facts (distance, crosshair, the door in each game) into FACTS
facts() {
	local d; d=$(dist_xy "$(pos_of "$1")" "$(field "$(dc "$1" "refinfo $2")" x) $(field "$(dc "$1" "refinfo $2")" y)")
	rcross "$1"
	FACTS="dist=$d cross=$CROSS_KIND:'$CROSS_NAME' crosshair=$(grep -oE "crosshair itself [a-z?]+" <<<"$CROSS" | cut -d' ' -f3) doors=[$(door_states "$2")] look='$(grep -oE 'pitch [-0-9.]+' <<<"$LOOK")'"
}

TRANSITS=0; FIRST_TRY=0; EXTRA=0; NAMED_MISS=0; UNNAMED=0; declare -A NPRESS LASTPRE
# transit <first> [second] <door> <fromCell> <label>
transit() {
	local order=("${@:1:$NP}"); shift "$NP"
	local door=$1 from=$2 label=$3 w gap t0 pending tries
	for w in "${order[@]}"; do dc "$w" "pad stick l 0 0 300" >/dev/null; done; sleep 1.5
	for w in "${order[@]}"; do look "$w" "$door"; done; sleep 1
	declare -A F
	for w in "${order[@]}"; do
		[ "$VERIFY" = 1 ] && { aimed "$w" "$door" "$label" || UNNAMED=$((UNNAMED + 1)); }
		facts "$w" "$door"; F[$w]=$FACTS; NPRESS[$w]=0
	done
	gap=$(awk -v r=$RANDOM -v a="$GAP_MIN" -v b="$GAP_MAX" 'BEGIN{printf "%.2f", a+(b-a)*(r%1000)/1000}')
	for w in "${order[@]}"; do
		[ "$w" != "${order[0]}" ] && sleep "$(awk -v g="$gap" 'BEGIN{print (g>0.4)?g-0.4:0}')"
		press "$w"; NPRESS[$w]=1; LASTPRE[$w]=${F[$w]}
		say "PRESS $label $w #1 ($REACH) ${F[$w]}"
	done
	pending="${order[*]}"
	for tries in $(seq 1 "$MAX_PRESSES"); do
		t0=$SECONDS
		while [ -n "$pending" ] && [ $((SECONDS - t0)) -lt "$WAIT" ]; do
			for w in $pending; do through "$w" "$from" && pending=$(tr ' ' '\n' <<<"$pending" | grep -vx "$w" | paste -sd' ' -); done
			[ -n "$pending" ] && sleep 0.5
		done
		[ -z "$pending" ] && break
		for w in $pending; do
			facts "$w" "$door"
			say "NOT-TAKEN $label $w press #${NPRESS[$w]} after ${WAIT}s: now $FACTS; $(press_facts "$w")"
			grep -q "cross=rollover:'${DOOR_NAME[$door]}'" <<<"${LASTPRE[$w]}" && { NAMED_MISS=$((NAMED_MISS + 1)); say "NAMED-MISS $label $w: the HUD named the door before that press"; }
			rlog "$w" 40 | grep -vE 'gfx: |Pad: walkto' | tail -8 | sed "s/^/    $w log: /" | tee -a "$REPRO_OUT/run.log"
		done
		[ "$tries" = "$MAX_PRESSES" ] && break
		for w in $pending; do
			# a load that started while the facts were read: that press took them after all (late), no new press
			if through "$w" "$from"; then
				say "LATE $label $w: press #${NPRESS[$w]} took them through after more than ${WAIT}s"
				pending=$(tr ' ' '\n' <<<"$pending" | grep -vx "$w" | paste -sd' ' -); continue
			fi
			if [ "$VERIFY" = 1 ]; then aimed "$w" "$door" "$label" || UNNAMED=$((UNNAMED + 1)); else look "$w" "$door"; sleep 1; fi
			facts "$w" "$door"
			press "$w"; NPRESS[$w]=$((NPRESS[$w] + 1)); LASTPRE[$w]=$FACTS
			say "PRESS $label $w #${NPRESS[$w]} ($REACH) $FACTS"
		done
	done
	for w in "${order[@]}"; do
		TRANSITS=$((TRANSITS + 1))
		[ "${NPRESS[$w]}" = 1 ] && FIRST_TRY=$((FIRST_TRY + 1)) || EXTRA=$((EXTRA + 1))
	done
	local p=""; for w in $PLAYERS; do p="$p $w=${NPRESS[$w]}"; done
	[ -n "$pending" ] && { say "DATA $label | order=${order[*]} gap=${gap}s | presses$p | NOT through: $pending"; return 1; }
	# both through: wait until every game is in one new cell and in the game
	local end=$((SECONDS + 90)) c ok
	while [ $SECONDS -lt $end ]; do
		ok=1; c=""
		for w in $PLAYERS; do
			s=$(dc "$w" status)
			[ "$(field "$s" ingame)" = true ] && [ "$(field "$s" cell)" != "$from" ] && [ -n "$(field "$s" cell)" ] || { ok=0; break; }
			[ -z "$c" ] && c=$(field "$s" cell); [ "$(field "$s" cell)" = "$c" ] || { ok=0; break; }
		done
		[ $ok = 1 ] && break; sleep 2
	done
	[ $ok = 1 ] || { say "DATA $label | not settled in one cell after 90 s"; return 1; }
	sleep 4; NEWCELL=$c
	say "DATA $label | order=${order[*]} gap=${gap}s | presses$p | all through to $c"
}

walk_spots() { local w; for w in $PLAYERS; do local s=${1}[$w]; s=${!s}; bash "$RIG/walkto.sh" "$w" $s 0.7 15 40 2>&1 | tail -1 | sed 's/^/  /'; done; }
orders=("$PLAYERS"); [ "$NP" = 2 ] && orders=("host vm" "vm host")
say "load-door-presses: players '$PLAYERS' rounds $ROUNDS input $INPUT aim $AIM verify $VERIFY wait ${WAIT}s"
for o in "${orders[@]}"; do
	for w in $PLAYERS; do dc "$w" "pad unplug" >/dev/null; done
	say "console step: coc CorvegaAssemblyPlant01 ($PLAYERS)"
	if [ "$NP" = 2 ]; then bash "$RIG/dcfast.sh" both "console coc CorvegaAssemblyPlant01" >/dev/null 2>&1; else dc "$PLAYERS" "console coc CorvegaAssemblyPlant01" >/dev/null; fi
	sleep 20; for w in $PLAYERS; do wait_ingame "$w" 60; done; sleep 3
	for i in $(seq 1 "$ROUNDS"); do
		say "[$o first] round $i: interior exit, cell $(cell_of "${PLAYERS%% *}")"
		walk_spots SPOT_IN
		# shellcheck disable=SC2086
		transit $o $INDOOR "$(cell_of "${PLAYERS%% *}")" "interior-exit" || break 2
		walk_spots SPOT_OUT
		# shellcheck disable=SC2086
		transit $o $OUTDOOR "$NEWCELL" "exterior-entry" || break 2
		[ "$NEWCELL" = "$IN_CELL" ] || say "  note: back in $NEWCELL, not $IN_CELL"
	done
done
say "PRESSES transits=$TRANSITS first_try=$FIRST_TRY extra=$EXTRA named_misses=$NAMED_MISS (presses with the door named that took no one) unnamed=$UNNAMED (looks that never named it)"
[ "$TRANSITS" -gt 0 ] || verdict VOID "no transit was made"
[ "$EXTRA" -gt 0 ] && verdict YES "$EXTRA of $TRANSITS transits took more than one press" || verdict NO "all $TRANSITS transits went through on the first press"
