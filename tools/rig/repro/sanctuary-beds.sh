#!/bin/bash
# sanctuary-beds.sh [host|vm] [plan]: Sanctuary's "Build beds for the settlers" (Min01 1000, done at its 1010) met by one player's
# beds stays met in the other player's game (Nexus 0.29.x, GitHub #861: two players at the host's Sanctuary, food, water and power
# counted for both, but each had to build 5 beds). The objective reads this game's own beds (GetBaseValue on the workbench, which
# the resource mirror never touches), and with its rollbackObjective the game's own count takes a completion back: the other
# game took the builder's 1010 (a shared stage), then its own next bed (1 of 5) reopened it. src/game/WorkshopObjectives.h.
# What moves the count (Fallout4.esm and its scripts): Min01's script (Min01Script, a WorkshopEventsQuestScript) counts on
# WorkshopParentScript's workshop events (WorkshopObjectBuilt and the rest: UpdateWorkshopObjectives, then
# UpdateWorkshopObjectivesSpecific reads the beds from the workbench's base value and moves Min01BedCount, its rollbackObjective
# set, and sets 1010 when met). The quest takes those events only once its stage 250 has run (Preston's "help Sanctuary": its
# fragment calls RegisterForWorkshopEvents(true), then sets 1000, whose fragment shows the objective and counts the beds there
# already). A console setstage 1000 alone skips 250: the objective shows but nothing counts (the 2026-12-07 VOID).
# Set-up (console, said where it happens): both games at Sanctuary (coc SanctuaryExt, when not there); the host's Sanctuary made
# the host's (WorkshopScript.SetOwnedByPlayer, as the rig's checks do), and with the shared workshop off the friend's too (each
# game builds its own there); Min01 brought to its beds objective the way the game does, by its stage 250, set by console in the
# builder's game (setstage 0005DEE4 250; the other game takes it as any shared stage and runs the same fragment, or is given it
# by console too if it doesn't within 30 s, said). The builder's first bed must move the count in the game whose piece it is
# (VOID otherwise). Min01 must not have begun in either game: a fresh coc character in both, one direction per session (after
# a console resetquest Min01 never starts again in that game, not by setstage nor startquest: rig, 2026-12-07). Everything
# else is real input: the builder walks (the pad) to the workbench, presses E, picks the first bed of FURNITURE > BEDS with the menu's keys, turns it green with real
# mouse moves and puts it down with Enter, five times; then the other player builds one bed of their own the same way. The beds
# this run built are scrapped at its end (dev wsscrap), so the next run starts on clear ground.
# Wrap-up (WRAPUP=0 skips it): Preston's wrap-up line (INFOs 0009181E and 00091828, topic 000A7CC9) waits for Min01's 1410 done,
# 1500 not done and bAllObjectivesComplete, which only Min01Script.HandleWorkshopEvent sets, from its objectives' states. After
# the other player's bed, the builder's game is brought to 1410 by console (setstage 1100 1110 1200 1210 1300 1310 1400 1410:
# the water, food and defense builds are left out), and its own HandleWorkshopEvent called by console (cqf), as its own last
# build would; the other game takes the stages, and must have bAllObjectivesComplete within 30 s with nothing more done, then
# again 30 s after one more bed of its own (its own count takes back what it doesn't count itself).
# Mode: the host's bSharedWorkshop. On (the default), every bed is the host's piece; off (bSharedWorkshop = 0 in the host's
# F4Multiplayer.ini, backup.sh first, the session started again), each game builds its own, the report's case. Run it in both.
# Direction (default host): host (the host builds the 5, the friend's objective is checked, then the friend's own bed), vm (the
# friend builds the 5, the host's is checked, then the host's own bed). Each in its own session, from fresh coc characters.
# How far along it reads (the goals dev command, src/game/GoalCounts.h; left out on a build without it): after each of the builder's
# beds both games' percent for the objective is the same and higher than before within 20 s, and 100 in both once it is met and
# after the other player's own bed. Each game's goals line is in the notes. One that differs is a YES too.
# With "plan" as the second word (a runplan plan's run line, which reads the exit code) a YES exits 1, not 0.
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
run_cap 1500   # 25 minutes; longer is a finding
DIRS=${1:-host}
case "$DIRS" in host|vm) ;; *) echo "usage: sanctuary-beds.sh [host|vm] [plan] (one direction per session, from fresh coc characters)"; exit 2;; esac
need_session
SHARED=$(field "$(dc host rules)" sharedWorkshop)
case "$SHARED" in true) MODE="shared workshop (every bed is the host's piece)";; false) MODE="each game builds its own (the report's case)";; *) verdict VOID "the host's rules gave no sharedWorkshop ('$SHARED')";; esac
case "$(dc host goals)" in goals:*) GOALS=yes;; *) GOALS=no; say "this build has no goals command: how far along the objective reads is not checked";; esac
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
_all() { field "$(dc "$1" "scriptvars $MIN01 Min01Script bAllObjectivesComplete")" bAllObjectivesComplete; }
_wrapup_ok() { [ "$(_all "$1")" = true ] && _has "$1" 1410 && ! _has "$1" 1500; }   # Preston's wrap-up line's conditions
_wrapup() { echo "$1: 1410=$(_has "$1" 1410 && echo done || echo no) 1500=$(_has "$1" 1500 && echo done || echo no) bAllObjectivesComplete=$(_all "$1") objectives $(dc "$1" "objectives $MIN01" | tr ';' '\n' | grep -oE '^ ?(1000|1200|1300|1400) state=[0-9]+' | tr -d ' ' | paste -sd, -)"; }
_goal() { dc "$1" goals | tr ";" "\n" | grep -E "^ ?$MIN01 objective=$BEDS " | head -1; }   # that game's line of the objective in the goals command
_percent() { field "$(_goal "$1")" percent; }
# _percent_same <above>: both games read the same percent, higher than that
_percent_same() {
	local h v; h=$(_percent host); v=$(_percent vm)
	[ -n "$h" ] && [ -n "$v" ] && awk -v h="$h" -v v="$v" -v a="$1" 'BEGIN { d = h - v; exit !(d < 0.01 && d > -0.01 && h + 0 > a + 0) }'
}
LAST_PERCENT=0
# _goals_check <label> <above>: that within 20 s, and each game's line in the notes
_goals_check() {
	[ "$GOALS" = yes ] || return 0
	if wait_for 20 _percent_same "$2"; then LAST_PERCENT=$(_percent host); say "$1: both games read $LAST_PERCENT%"
	else fail "$1: the objective's percent is not the same in both games, above $2, within 20 s (host $(_percent host), friend $(_percent vm))"; RESULTS="$RESULTS percent-differs"; fi
	say "$1: goals host:$(_goal host) | friend:$(_goal vm)"
}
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
	if ! _has "$b" 250; then
		say "set-up: Min01 brought to its beds objective in $b's game the game's way (console setstage $MIN01 250: its fragment registers the quest for workshop events and sets $BEDS)"
		dc "$b" "console setstage $MIN01 250" >/dev/null
	fi
	if ! wait_for 30 _obj_shown "$o"; then
		say "set-up: $o's game did not take Min01 250 within 30 s (its stages: $(_done "$o" | cut -c1-80)): console setstage $MIN01 250 there too"
		dc "$o" "console setstage $MIN01 250" >/dev/null
	fi
	scene_live "the beds objective shown in both games" 30 eval '_obj_shown host && _obj_shown vm'
	say "$ph: Min01 in both games: host stages $(_done host | cut -c1-80); friend $(_done vm | cut -c1-80)"
	# the game whose piece a bed is: a friend's build at the host's settlement with the shared workshop on is the host's
	local counter=$b; [ "$b" = vm ] && [ "$SHARED" = true ] && counter=host
	if [ "$counter" != "$b" ]; then
		# a friend's build is the host's piece only once the host has opened that workshop (else "the host hasn't opened that
		# workshop yet": the friend's own piece)
		say "set-up: the host opens Sanctuary's workshop first (real E), so the friend's beds are the host's pieces"
		_in_ws host || verdict VOID "the host could not enter workshop mode"
		ws_leave host
	fi
	local i c0; c0=$(_count "$counter"); c0=${c0%.*}
	for i in $(seq 1 "$NEED"); do
		_bed "$b" "$ph bed $i" || verdict VOID "$WHY"
		say "$ph bed $i: $(_facts "$b")"
		_goals_check "$ph bed $i" "$LAST_PERCENT"
		if [ "$i" = 1 ]; then
			_moved() { local c; c=$(_count "$counter"); c=${c%.*}; is_int "$c" && [ "$c" -gt "${c0:-0}" ]; }
			scene_live "the first bed moved the count in $counter's game (Min01BedCount was ${c0:-?})" 20 _moved
		fi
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
	_goals_check "$ph, met" 99.9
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
	_goals_check "$ph, after $o's own bed" 99.9
	[ "${WRAPUP:-1}" = 1 ] && _wrapup_step "$b" "$o"
	rkeep host "sanctuary-beds-$b"; rkeep vm "sanctuary-beds-$b"
}

# _wrapup_step <builder> <other>: the builder's game at Min01's 1410 with its bAllObjectivesComplete set (console: the stages,
# then its own HandleWorkshopEvent), and the other game must meet Preston's wrap-up line's conditions too
_wrapup_step() {
	local b=$1 o=$2 st ph="$1 builds, wrap-up"
	say "set-up: $ph: $b's game brought to 1410 (console setstage $MIN01 1100 1110 1200 1210 1300 1310 1400 1410; the water, food and defense builds left out)"
	for st in 1100 1110 1200 1210 1300 1310 1400 1410; do _has "$b" $st || dc "$b" "console setstage $MIN01 $st" >/dev/null; sleep 1; done
	sleep 2
	say "set-up: $ph: $b's own Min01Script.HandleWorkshopEvent (console cqf $MIN01 HandleWorkshopEvent), as its last build's event would"
	dc "$b" "console cqf $MIN01 \"Min01Script.HandleWorkshopEvent\"" >/dev/null
	scene_live "$ph: $b's game meets Preston's wrap-up line ($(_wrapup "$b"))" 20 _wrapup_ok "$b"
	wait_for 30 _has "$o" 1410 || { fail "$ph: $o's game never took Min01 1410 within 30 s ($(_wrapup "$o"))"; RESULTS="$RESULTS $b:wrapup-stage-not-shared"; return; }
	if wait_for 30 _wrapup_ok "$o"; then say "$ph: $o's game meets Preston's wrap-up line with nothing more done: $(_wrapup "$o")"
	else fail "$ph: $o's game took 1410 but not Preston's wrap-up line 30 s on, nothing more done ($(_wrapup "$o"))"; RESULTS="$RESULTS $b:wrapup-missing"; fi
	rmark "$o" wrap
	_bed "$o" "$ph, $o's next bed" || verdict VOID "$WHY"
	ws_leave "$o"
	sleep 30
	say "$ph: 30 s after $o's next bed: $(_wrapup "$o"); refreshes: $(rsince "$o" wrap | grep -cE "QuestSync: $MIN01 '[^']*' objective [0-9]+ reads open with its done stage") completion(s) again, $(rsince "$o" wrap | grep -c "could not call Min01Script.HandleWorkshopEvent") failed call(s)"
	if _wrapup_ok "$o"; then RESULTS="$RESULTS $b:wrapup-kept"
	else fail "$ph: $o's own bed left Preston's wrap-up line's conditions unmet ($(_wrapup "$o"))"; RESULTS="$RESULTS $b:wrapup-lost"; fi
}

_direction "$DIRS"

say "results:$RESULTS"
if [ -n "$FAILS" ] && [ "$2" = plan ]; then _repro_finish; say "REPRO: YES - ${FAILS#; } (mode: $MODE)"; say "logs and notes: $REPRO_OUT"; exit 1; fi
if [ -n "$FAILS" ]; then verdict YES "${FAILS#; } (mode: $MODE)"; fi
verdict NO "the beds objective met in one game stayed met in the other, through that player's own bed ($RESULTS; mode: $MODE)"
