#!/bin/bash
# rogue-robot.sh: Automatron's Rogue Robot jobs (the DLC01MQPostQuestRadiant quests but Assault05_BOS) are shared by their run
# (src/game/RadiantRules.h, TRIGGERED; src/game/RadiantSync.cpp). Before, each game rolled its own job at a trigger and the other
# player saw nothing of it. Now the game whose player walks into the trigger owns the run: once the job is handed out (20) the
# friend's game starts the same quest at the same trigger and follows the owner's robots, marks the hand-out (20) and the rescue
# (an assault's 40) done without their scripts, and runs the job's 200 (CompleteRadiantQuest: DLC01MQ03Count + 1) once; one trigger
# rolls one run in the session.
#   1. Both games in a session with Automatron's main quest past A New Threat (DLC01MQ04, $P002833, 300 done) and no Rogue Robot
#      job running, DLC01PlayerOnRadiant ($P002E14) 0 in both; else VOID. $QUEST (default Assault01) at $TRIGGER, a trigger box's
#      reference (its hex as the host's game names it; required: the trigger boxes are placed in many cells, none named here), in
#      $TRIGGER_CELL. Both players to that cell by console (coc, said); both get a 10mm and rounds (console additem, said).
#   2. The host's game rolls the job as the trigger's story event would: dev `radiantstart $QUEST $TRIGGER` (said; the console's
#      startquest can't fill the TRIGGER alias). The host's player walks to the robot (rwalk to the first alias actor): the job is
#      handed out (20) by the game's own line within $SETTLE s; if not, console setstage $QUEST 20 on the host (said: VOID-worthy
#      only if it then isn't shared).
#   3. Within $SETTLE s the VM's game runs the same quest, its TRIGGER alias holding the same trigger, following the host's run
#      (net status radiants followedActors > 0), its own made actors gone (its log: "removes ... made here"), 20 done, and
#      DLC01PlayerOnRadiant 1 in both.
#   4. The robots die: the VM's player shoots the host's robots' copies (real clicks, up to $SHOTS); the rest are killed on the host
#      by console (<ref>.kill, said: standing for the host's fight). Within $SETTLE s: 40, 200 and 500 done in both games, the
#      VM's 40 set without its script (its log: "set ... stage 40 ... without its script") if it came from the host, and
#      DLC01MQ03Count ($P002883) up by exactly 1 in each game, still so $SETTLE s later.
#   5. One run per trigger (CLASH=1, default on): both games' job stopped and reset, then both roll $QUEST at $TRIGGER within a
#      second (radiantstart in both, said), the host's player walks to the robot. Within $SETTLE s exactly one run stands: the two
#      games' TRIGGER aliases hold the trigger, one game follows the other's run (net status triggerYields >= 1 in one game, or
#      a run declined with "one run per trigger" while neither had handed out yet), and only one set of robots stands (the
#      follower's own made actors gone).
# REPRO: YES when any of 3-5 fails (named); NO when all hold. VOID when the scene can't be made (no session, Automatron not far
# enough, no $TRIGGER, the job not starting). It changes both saves (a job done, the count raised): throwaway saves only.
# Not yet run on the rig.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
P=${DLCROBOT:-02}                    # DLCRobot.esm's load index in both games (the rig's: 02)
QUEST=${QUEST:-${P}003E8A}           # DLC01MQPostQuestRadiantAssault01
TRIGGER=${TRIGGER:-}
TRIGGER_CELL=${TRIGGER_CELL:-}
ON_RADIANT=${P}002E14                # DLC01PlayerOnRadiant
COUNT=${P}002883                     # DLC01MQ03Count
MQ04=${P}002833                      # DLC01MQ04, A New Threat
CLASH=${CLASH:-1}
SETTLE=${SETTLE:-30}
SHOTS=${SHOTS:-15}
run_cap 2400
need_session

[ -n "$TRIGGER" ] || verdict VOID "no TRIGGER: give a Rogue Robot trigger box's reference (and TRIGGER_CELL, the cell it stands in)"
done_has() { dc "$1" "stages $2" | grep -oE 'done\([0-9]+\)=[0-9,a-z]+' | cut -d= -f2 | tr ',' '\n' | grep -qx "$3"; }
running() { [ $(( 0x$(field "$(dc "$1" "stages $2")" flags) & 1 )) -ne 0 ]; }
gval() { dc "$1" "global $2" | awk '{print int($2)}'; }
trigger_here() { dc "$1" "aliases $QUEST" | tr '|' '\n' | grep -E '^ ?[A-Za-z]+ 1 ' | grep -oE 'here=[0-9A-F]{8}' | head -1 | cut -d= -f2; }
alias_actors() { dc "$1" "aliases $QUEST" | tr '|' '\n' | grep -oE 'here=[0-9A-F]{8}' | cut -d= -f2 | grep -v '^00000000$' | sort -u; }
radiants() { dc "$1" 'net status' | grep -oE 'radiants: [^|]*'; }
count_since() { rsince "$1" "$2" | grep -cE "$3"; }
dead() { [ "$(field "$(dc "$1" "refinfo $2")" dead)" = true ]; }
FAMILY="${P}003E8A ${P}003E8F ${P}003E90 ${P}008508 ${P}00AF4C ${P}00AF4D ${P}00AF50 ${P}00D5FC"

# 1. the scene
for w in host vm; do
	done_has $w $MQ04 300 || verdict VOID "$w's A New Threat ($MQ04) hasn't its 300 done: load a save further into Automatron"
	for q in $FAMILY; do running $w $q && verdict VOID "$w runs a Rogue Robot job already ($q): load a save with none"; done
	[ "$(gval $w $ON_RADIANT)" = 0 ] || verdict VOID "$w's DLC01PlayerOnRadiant is $(gval $w $ON_RADIANT): a job is on"
	if [ -n "$TRIGGER_CELL" ]; then
		say "set-up: $w to $TRIGGER_CELL (console coc)"
		dc $w focus >/dev/null; dc $w "console coc $TRIGGER_CELL" >/dev/null; sleep 12; wait_ingame $w 60
	fi
	dc $w "console player.additem 00004822 1" >/dev/null; dc $w "console player.additem 0001F276 300" >/dev/null
	dc $w "console player.equipitem 00004822" >/dev/null
	say "set-up: $w at $(pos_of $w), a 10mm and 300 rounds (console additem)"
done
C0_HOST=$(gval host $COUNT); C0_VM=$(gval vm $COUNT)
on_end dc vm "console tgm"
dc vm "console tgm" >/dev/null
BAD=""
rmark host run; rmark vm run

# 2. the host rolls the job and is handed it
say "the host's game rolls $QUEST at $TRIGGER: dev radiantstart (standing for the trigger's story event): $(dc host "radiantstart $QUEST $TRIGGER" | cut -c1-120)"
running host $QUEST || verdict VOID "the host's $QUEST didn't start: $(dc host "aliases $QUEST" | cut -c1-160)"
ROBOT=$(alias_actors host | grep -v "^$TRIGGER$" | head -1)
[ -n "$ROBOT" ] && { say "the host's player walks to $ROBOT"; rwalk host "$ROBOT" 400 >/dev/null 2>&1; }
_given() { done_has host $QUEST 20; }
if ! wait_for "$SETTLE" _given; then
	say "the job wasn't handed out by its line within $SETTLE s: console setstage $QUEST 20 on the host"
	dc host "console setstage $QUEST 20" >/dev/null
fi

# 3. the VM follows the host's run at the same trigger
_vm_runs() { running vm $QUEST && [ "$(trigger_here vm)" = "$(trigger_here host)" ]; }
wait_for "$SETTLE" _vm_runs || BAD="$BAD the VM doesn't run $QUEST at the trigger ($(trigger_here vm) vs $(trigger_here host));"
_vm_given() { done_has vm $QUEST 20; }
wait_for "$SETTLE" _vm_given || BAD="$BAD the VM's 20 isn't done;"
for w in host vm; do [ "$(gval $w $ON_RADIANT)" = 1 ] || BAD="$BAD $w's DLC01PlayerOnRadiant is $(gval $w $ON_RADIANT), not 1;"; done
[ "$(field "$(radiants vm)" followedActors)" -gt 0 ] 2>/dev/null || BAD="$BAD the VM follows none of the host's actors ($(radiants vm | cut -c1-160));"
say "[run] host: $(radiants host | cut -c1-220)"
say "[run] vm: $(radiants vm | cut -c1-220)"

# 4. the robots die; the job counts once in each game
kills=0
for i in $(seq 1 "$SHOTS"); do
	target=$(dc vm 'actors 4000' | tr ';' '\n' | grep -E '^ ?FF[0-9A-F]{6} ' | grep 'dead=false' | grep -oE '^ ?FF[0-9A-F]{6}' | tr -d ' ' | head -1)
	[ -n "$target" ] || break
	dc vm "turnto $target 300 aim" >/dev/null; sleep 0.5; dc vm "click 80" >/dev/null; sleep 1.2
	dead vm "$target" && { kills=$((kills + 1)); say "[fight] the VM killed the copy $target"; }
done
say "[fight] the VM's player killed $kills in $SHOTS tries; the rest killed on the host by console (<ref>.kill)"
for a in $(alias_actors host); do
	[ "$a" = "$TRIGGER" ] && continue
	[ "$(field "$(dc host "refinfo $a")" actor)" = false ] && continue
	dead host "$a" || dc host "console $a.kill" >/dev/null
done
for w in host vm; do
	for s in 40 200 500; do
		_s() { done_has $w $QUEST $s; }
		wait_for "$SETTLE" _s || BAD="$BAD $w's $s isn't done;"
	done
done
sleep "$SETTLE"
C1_HOST=$(gval host $COUNT); C1_VM=$(gval vm $COUNT)
[ "$((C1_HOST - C0_HOST))" = 1 ] || BAD="$BAD the host's count went $C0_HOST -> $C1_HOST;"
[ "$((C1_VM - C0_VM))" = 1 ] || BAD="$BAD the VM's count went $C0_VM -> $C1_VM;"
[ "$(count_since vm run "set $QUEST .* stage 200 ")" -le 1 ] || BAD="$BAD the VM set 200 more than once;"
say "count: host $C0_HOST -> $C1_HOST, vm $C0_VM -> $C1_VM; vm's 40: $(rsince vm run | grep -E "set $QUEST .* stage 40 " | tail -1 | cut -c1-200)"

# 5. one run per trigger
if [ "$CLASH" = 1 ]; then
	for w in host vm; do dc $w "console resetquest $QUEST" >/dev/null; done
	sleep 5
	rmark host clash; rmark vm clash
	say "both games roll $QUEST at $TRIGGER at once (dev radiantstart in each)"
	dc host "radiantstart $QUEST $TRIGGER" >/dev/null & dc vm "radiantstart $QUEST $TRIGGER" >/dev/null; wait
	ROBOT=$(alias_actors host | grep -v "^$TRIGGER$" | head -1)
	[ -n "$ROBOT" ] && rwalk host "$ROBOT" 400 >/dev/null 2>&1
	sleep "$SETTLE"
	yh=$(field "$(radiants host)" triggerYields); yv=$(field "$(radiants vm)" triggerYields)
	kh=$(field "$(radiants host)" triggerKept); kv=$(field "$(radiants vm)" triggerKept)
	say "[clash] host yields=$yh kept=$kh; vm yields=$yv kept=$kv; host $(dc host "stages $QUEST" | cut -c1-100); vm $(dc vm "stages $QUEST" | cut -c1-100)"
	[ $((yh + yv)) -ge 1 ] || [ "$(count_since host clash 'one run per trigger') $(count_since vm clash 'one run per trigger')" != "0 0" ] ||
		BAD="$BAD neither game gave way at the shared trigger (two runs);"
	{ running host $QUEST && running vm $QUEST && [ "$(trigger_here vm)" = "$(trigger_here host)" ]; } || BAD="$BAD after the clash the two games don't run one job at the trigger;"
	[ "$(field "$(radiants host)" followedActors)$(field "$(radiants vm)" followedActors)" != "00" ] || BAD="$BAD neither game follows the other's robots after the clash;"
fi

rsince host run | grep -E 'RadiantSync:' | tail -15 | sed 's/^/  host| /' | tee -a "$REPRO_OUT/run.log"
rsince vm run | grep -E 'RadiantSync:|QuestSync: set '"$QUEST" | tail -15 | sed 's/^/  vm| /' | tee -a "$REPRO_OUT/run.log"
rkeep host rogue-robot; rkeep vm rogue-robot
[ -n "$BAD" ] && verdict YES "the Rogue Robot job isn't one shared run:$BAD"
verdict NO "one run at the trigger, followed by the VM; 20/40 the owner's, 200 once in each game, the count +1 in each"
