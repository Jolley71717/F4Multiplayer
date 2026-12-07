#!/bin/bash
# sanctuary-beds.sh [host|vm|both]: Sanctuary's "Build beds for the settlers" (Min01 1000, done at its 1010) met by one player's
# beds stays met in the other player's game (Nexus 0.29.x, GitHub #861: two players at the host's Sanctuary, food, water and power
# counted for both, but each had to build 5 beds). The objective reads this game's own beds (GetBaseValue on the workbench, which
# the resource mirror never touches), and with its rollbackObjective the game's own count takes a completion back: the other
# game took the builder's 1010 (a shared stage), then its own next bed (1 of 5) reopened it. src/game/WorkshopObjectives.h.
# Set-up (console, said where it happens): both games at Sanctuary (coc SanctuaryExt, when not there); the host's Sanctuary made
# the host's (WorkshopScript.SetOwnedByPlayer, as the rig's checks do), and with the shared workshop off the friend's too (each
# game builds its own there); Min01 brought to its beds objective by its console stage in the builder's game (setstage 0005DEE4
# 1000; the other game takes it as any shared stage, or is given it by console too if it doesn't within 30 s, said). Min01's 1010
# must not be done in either game (a fresh coc character; between two directions the beds are scrapped by the dev channel and
# Min01 reset in both games by console: resetquest, set Min01BedCount to 0). Everything else is real input: the builder walks
# (the pad) to the workbench, presses E, picks the first bed of FURNITURE > BEDS with the menu's keys, turns it green with real
# mouse moves and puts it down with Enter, five times; then the other player builds one bed of their own the same way. The beds
# this run built are scrapped at its end (dev wsscrap), so the next run starts on clear ground.
# Mode: the host's bSharedWorkshop. On (the default), every bed is the host's piece; off (bSharedWorkshop = 0 in the host's
# F4Multiplayer.ini, backup.sh first, the session started again), each game builds its own, the report's case. Run it in both.
# Directions (default both): host (the host builds the 5, the friend's objective is checked, then the friend's own bed), vm (the
# friend builds the 5, the host's is checked, then the host's own bed).
# REPRO: YES when, once the builder's game met it (its 1010 done, its objective 1000 completed), the other game's objective 1000
# is not completed within 30 s of taking 1010, or reads open 20 s after that player's own bed (a rollback left standing); NO when it
# stays completed in both games; VOID when a step could not be done (a ghost never green, the stage never shared): never a pass.
cd "$(dirname "${BASH_SOURCE[0]}")" || exit 2
. ./lib.sh
BENCH=000250FE
MIN01=0005DEE4
BEDS=1000
BEDS_DONE=1010
NEED=${NEED:-5}                     # Min01BedTotal
BEDPATH=${BEDPATH:-"FURNITURE BEDS"}
run_cap 3600
DIRS=${1:-both}; [ "$DIRS" = both ] && DIRS="host vm"
need_session
SHARED=$(field "$(dc host rules)" sharedWorkshop)
case "$SHARED" in true) MODE="shared workshop (every bed is the host's piece)";; false) MODE="each game builds its own (the report's case)";; *) verdict VOID "the host's rules gave no sharedWorkshop ('$SHARED')";; esac
say "sanctuary-beds: directions $DIRS; mode: $MODE; out $REPRO_OUT"
rmark host; rmark vm
FAILS=""; RESULTS=""
fail() { FAILS="$FAILS; $*"; say "FAIL: $*"; }
BUILT=""   # who:ref of every bed standing that this run built (the game whose piece it is)

# ---- reads --------------------------------------------------------------------------------------------------------------------------
_obj_state() { dc "$1" "objectives $MIN01" | tr ';' '\n' | grep -E "^ ?$BEDS state=" | grep -oE 'state=[0-9]+' | cut -d= -f2; }
_obj_shown() { local s; s=$(_obj_state "$1"); is_int "$s" && [ $((s & 1)) -ne 0 ]; }
_obj_completed() { local s; s=$(_obj_state "$1"); is_int "$s" && [ $((s & 2)) -ne 0 ]; }
_obj_open() { local s; s=$(_obj_state "$1"); is_int "$s" && [ $((s & 1)) -ne 0 ] && [ $((s & 6)) -eq 0 ]; }
_done() { dc "$1" "stages $MIN01" | sed -nE 's/.* done\([0-9]+\)=([0-9,]+|none).*/\1/p'; }
_has() { case ",$(_done "$1")," in *",$2,"*) return 0;; esac; return 1; }
_count() { dc "$1" "global 0005FD8D" | awk '{print $2}'; }   # Min01BedCount: that game's own count of the objective
_facts() { echo "$1: objective $BEDS state=$(_obj_state "$1") 1010=$(_has "$1" $BEDS_DONE && echo done || echo no) Min01BedCount=$(_count "$1") all=$(field "$(dc "$1" "scriptvars $MIN01 Min01Script bAllObjectivesComplete")" bAllObjectivesComplete)"; }

# ---- set-up -------------------------------------------------------------------------------------------------------------------------
for w in host vm; do
	case "$(dc $w status | grep -oE "location=[0-9A-F]+ '[^']*'")" in *Sanctuary*) ;; *) say "set-up: $w to Sanctuary (console coc SanctuaryExt)"; dc $w focus >/dev/null; dc $w "console coc SanctuaryExt" >/dev/null; sleep 5; wait_ingame $w 60;; esac
done
_own() {
	[ "$(field "$(dc "$1" "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)" = true ] && return 0
	say "set-up: $1's Sanctuary made its own (console $BENCH.cf WorkshopScript.SetOwnedByPlayer 1)"
	dc "$1" "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3
}
_own host
[ "$SHARED" = false ] && _own vm
say "Sanctuary: host OwnedByPlayer=$(field "$(dc host "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer), friend's game OwnedByPlayer=$(field "$(dc vm "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)"

# ---- real-menu helpers (as workshop-host-builds.sh's) ---------------------------------------------------------------------------
SPOTS="-79100,90250 -78950,89850 -79600,90300 -78700,90100"   # open ground north of the bench, for a ghost that is never green
_in_ws() {
	_ws_in "$1" && return 0
	ws_enter_real "$1" "$BENCH" && { say "$1 in workshop mode by its real E ($ENTER_SAID)"; return 0; }
	say "set-up: $1's walk to the workbench ended $BENCH_DIST u off (console coc SanctuaryExt, then the walk again)"
	dc "$1" focus >/dev/null; dc "$1" "console coc SanctuaryExt" >/dev/null; sleep 6; wait_ingame "$1" 60
	ws_enter_real "$1" "$BENCH" && { say "$1 in workshop mode by its real E ($ENTER_SAID)"; return 0; }
	say "$1's real E opened no workshop mode ($ENTER_SAID; rollover '$ROLLOVER')"; return 1
}
_top() { local who=$1; [ "$(field "$(ws_state "$who")" held)" != 00000000 ] && { rkey "$who" $VK_TAB; sleep 1; }; ws_top "$who"; }
# _bed <who> <label>: that player builds one bed through the menu (the first of BEDPATH); BED: the piece put down. 1 = VOID's reason in WHY
_bed() {
	local who=$1 label=$2 try spot g
	BED=""
	_in_ws "$who" || { WHY="$label: $who could not enter workshop mode"; return 1; }
	for try in 0 1 2 3 4; do
		if [ "$try" -gt 0 ]; then spot=$(cut -d' ' -f$try <<<"$SPOTS" | tr ',' ' '); say "$label: $WHY: $who walks to $spot"; _top "$who"; rwalk "$who" $spot 80; fi
		_top "$who" || { WHY="$label: menu top ($(ws_path "$who"))"; continue; }
		# shellcheck disable=SC2086
		ws_nav "$who" $BEDPATH || { WHY="$label: menu ($WS_NAV)"; return 1; }
		g=$(field "$(ws_state "$who")" held)
		[ -n "$g" ] && [ "$g" != 00000000 ] || { WHY="$label: no ghost ($WS_NAV)"; return 1; }
		ws_green "$who" || { WHY="never green ($(ws_state "$who" | grep -oE 'canPlace=[a-z]+ placeStatus=[0-9]+'))"; continue; }
		rkey "$who" $VK_ENTER; sleep 2
		if [ "$(field "$(ws_state "$who")" held)" = "$g" ] || [ "$(field "$(dc "$who" "refinfo $g")" deleted)" != false ]; then WHY="Enter put nothing down"; continue; fi
		BED=$g; break
	done
	[ -n "$BED" ] || { WHY="$label: $WHY after 5 spots"; return 1; }
	# whose piece it is: a friend's build at the host's settlement with the shared workshop on is the host's (adopted as a copy here)
	local host_ref=""
	if [ "$who" = vm ] && [ "$SHARED" = true ]; then
		sleep 3
		host_ref=$(rsince vm | grep -oE "WorkshopSync: our $BED \(base [0-9A-F]+\) is the host's piece now: adopted as our copy of player [0-9]+'s [0-9A-F]{8}" | tail -1 | grep -oE '[0-9A-F]{8}$')
	fi
	if [ -n "$host_ref" ]; then BUILT="$BUILT host:$host_ref"; say "$label: $who put down bed $BED, the host's piece $host_ref"
	else BUILT="$BUILT $who:$BED"; say "$label: $who put down bed $BED"; fi
	return 0
}
_cleanup() {
	local e who ref
	for e in $BUILT; do who=${e%%:*}; ref=${e#*:}; [ "$(field "$(dc "$who" "refinfo $ref")" deleted)" = false ] && dc "$who" "wsscrap $ref" >/dev/null; done
	BUILT=""
	say "the beds this run built scrapped (dev wsscrap)"
}
on_end _cleanup
on_end ws_leave host
on_end ws_leave vm

# ---- one direction ------------------------------------------------------------------------------------------------------------------
# _direction <builder>: the builder's five beds meet it in its game; the other game takes 1010 and has the objective completed; the
# other player's own bed (its own count 1 of 5) leaves it completed 20 s on
_direction() {
	local b=$1 o; o=$(other_game "$b")
	local ph="$b builds"
	say "---- $ph: $(_facts host) | $(_facts vm)"
	if _has host $BEDS_DONE || _has vm $BEDS_DONE; then
		verdict VOID "$ph: Min01's 1010 is done already (host $(_done host | cut -c1-80); friend $(_done vm | cut -c1-80)): a fresh coc character in both games, or run one direction"
	fi
	if ! _has "$b" $BEDS; then
		say "set-up: Min01 brought to its beds objective in $b's game (console setstage $MIN01 $BEDS)"
		dc "$b" "console setstage $MIN01 $BEDS" >/dev/null
	fi
	if ! wait_for 30 _obj_shown "$o"; then
		say "set-up: $o's game did not take Min01 $BEDS within 30 s (its stages: $(_done "$o" | cut -c1-80)): console setstage $MIN01 $BEDS there too"
		dc "$o" "console setstage $MIN01 $BEDS" >/dev/null
	fi
	scene_live "the beds objective shown in both games" 30 eval '_obj_shown host && _obj_shown vm'
	local i
	for i in $(seq 1 "$NEED"); do
		_bed "$b" "$ph bed $i" || verdict VOID "$WHY"
		say "$ph bed $i: $(_facts "$b")"
		_has "$b" $BEDS_DONE && break
	done
	ws_leave "$b"
	scene_live "$b's own count met it (its 1010)" 30 _has "$b" $BEDS_DONE
	say "$ph: met in $b's game: $(_facts "$b")"
	_obj_completed "$b" || fail "$ph: $b's own objective $BEDS reads open after its own 1010 ($(_facts "$b"))"
	# the other game: the shared 1010, and the objective completed by it
	if ! wait_for 30 _has "$o" $BEDS_DONE; then
		fail "$ph: $o's game never took Min01 $BEDS_DONE within 30 s ($(_facts "$o"); waiting: $(dc "$o" "stages $MIN01" | grep -oE 'waiting=[^ ]*'))"
		RESULTS="$RESULTS $b:stage-not-shared"; return
	fi
	if wait_for 30 _obj_completed "$o"; then say "$ph: $o's game took 1010 and its objective is completed: $(_facts "$o")"
	else fail "$ph: $o's game took 1010 but its objective $BEDS still reads open 30 s on ($(_facts "$o"))"; RESULTS="$RESULTS $b:open-after-stage"; fi
	# the other player's own bed: its game's own count (1 of 5) is what took the completion back
	rmark "$o" bed
	_bed "$o" "$ph, $o's own bed" || verdict VOID "$WHY"
	ws_leave "$o"
	local t open_seen=no
	for t in $(seq 1 20); do _obj_open "$o" && open_seen=yes; sleep 1; done
	local kept; kept=$(rsince "$o" bed | grep -cE "QuestSync: $MIN01 '[^']*' objective $BEDS reads open with its done stage $BEDS_DONE done here")
	say "$ph: 20 s after $o's own bed: $(_facts "$o"); read open in between: $open_seen; the session completed it again: $kept time(s)"
	if _obj_completed "$o"; then RESULTS="$RESULTS $b:kept"
	else fail "$ph: $o's own bed took the objective back and it stays open ($(_facts "$o"))"; RESULTS="$RESULTS $b:taken-back"; fi
	_obj_completed "$b" || fail "$ph: $b's objective reads open at the end ($(_facts "$b"))"
	rkeep host "sanctuary-beds-$b"; rkeep vm "sanctuary-beds-$b"
}

# _reset: between two directions, the beds scrapped and Min01 reset in both games (console resetquest; its count global to 0)
_reset() {
	_cleanup; sleep 3
	for w in host vm; do
		say "set-up: Min01 reset in $w's game (console resetquest $MIN01; set Min01BedCount to 0)"
		dc $w "console resetquest $MIN01" >/dev/null; sleep 1
		dc $w "console set Min01BedCount to 0" >/dev/null; sleep 1
	done
	sleep 3
	say "after the reset: $(_facts host) | $(_facts vm)"
}

first=1
for d in $DIRS; do
	case "$d" in host|vm) ;; *) verdict VOID "usage: sanctuary-beds.sh [host|vm|both] (got '$d')";; esac
	[ "$first" = 1 ] || _reset
	first=0
	_direction "$d"
done

say "results:$RESULTS"
if [ -n "$FAILS" ]; then verdict YES "${FAILS#; } (mode: $MODE)"; fi
verdict NO "the beds objective met in one game stayed met in the other, through that player's own bed ($RESULTS; mode: $MODE)"
