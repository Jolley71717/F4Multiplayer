#!/bin/bash
# rogue-robot.sh: Automatron's Rogue Robot jobs (the DLC01MQPostQuestRadiant quests but Assault05_BOS) are shared by their run
# (src/game/RadiantRules.h, TRIGGERED; src/game/RadiantSync.cpp). Before, each game rolled its own job at a trigger and the other
# player saw nothing of it. Now the game whose player walks into the trigger owns the run: once the job is handed out (20) the
# friend's game starts the same quest at the same trigger and follows the owner's robots. The owner's stages (the hand-out, 20;
# an assault's rescue, 40) are held in the friend's game: marked done as it follows, so its own script never runs them there,
# and set without their script when the owner's come. The job's 200 (CompleteRadiantQuest: DLC01MQ03Count + 1) runs once in
# each game. One trigger rolls one run in the session; a run this mod stops has its 1000 first (the trigger armed again).
#   1. Both games in a session with Automatron's main quest done and no Rogue Robot job running, DLC01PlayerOnRadiant ($P002E14)
#      0 in both; else VOID. "Done" is what the jobs' story manager node (DLC01MQPostQuestRadiants) reads: DLC01MQComplete
#      ($P004462) 1, which only The Mechanist's Lair's end sets (DLC01MQ05 1000/1100; DLC01MQ04, Headhunting, ends at 255 and has
#      no 300). $QUEST (default Assault01) at $TRIGGER in $TRIGGER_CELL: Assault01's TRIGGER takes an RETriggerAssault box
#      (Fallout4.esm 0002E507) in the Commonwealth; the default, 000574AB at Drumlin Diner (cell DrumlinDiner, on the road from
#      Concord), is one of its 13, found offline in Fallout4.esm (the placed references whose base carries RETriggerScript).
#      Set-up by console, said: both players to that cell (coc); where a game hasn't the scene (SETUP=1, default), console
#      `set DLC01MQComplete to 1` (the only state of the DLC the node and the TRIGGER alias read) and `$TRIGGER.enable` (the boxes
#      are placed initially disabled, and a disabled one sends no event); both get a 10mm and rounds (additem). SAVE_AS=<name>
#      then saves both games so (console save; rig-automatron on the rig, made 2026-11-28 from rig.sh join's fresh characters).
#      To reuse it: load it in both games from the main menu (dev `console load rig-automatron`), then
#      `rig.sh join DrumlinDiner` (its coc keeps the loaded game) and run with SETUP=0. The run changes both saves: never
#      save over rig-automatron after the first job.
#   2. The host's game rolls the job as the trigger's story event would: dev `radiantstart $QUEST $TRIGGER - 1=$TRIGGER` (said: TRIGGER, alias 1, is no fill from the event but a
#      "find matching reference" in every job of the family, an RETrigger box of its kind over 5000 units from the player, so it is
#      forced to $TRIGGER; the console's startquest can't). The host's player walks to the robot (rwalk to the first alias actor): the job is
#      handed out (20) by the game's own line within $SETTLE s; if not, console setstage $QUEST 20 on the host (said: VOID-worthy
#      only if it then isn't shared).
#   3. Within $SETTLE s the VM's game runs the same quest, its TRIGGER alias holding the same trigger, following the host's run
#      (net status radiants followedActors > 0), its own made actors gone (its log: "removes ... made here"), 20 done, and
#      DLC01PlayerOnRadiant 1 in both.
#   4. The robots die: the VM's player shoots the host's robots' copies (real clicks, up to $SHOTS); the rest are killed on the host
#      by console (<ref>.kill, said: standing for the host's fight). Within $SETTLE s: 40, 200 and 500 done in both games, the
#      VM's 40 set without its script (its log: "set ... stage 40 ... without its script") if the job has one (an assault), and
#      DLC01MQ03Count ($P002883) up by exactly 1 in each game, still so $SETTLE s later. An assault's rescued settlers are in
#      REDialogueRescued (Fallout4.esm 0002F126) in the host's game (its own 40 ran), and in the VM's game no copy of them (no
#      live runtime actor within 4000 units, none its Defender aliases hold) is: the friend's 40 ran no script.
#   5. The trigger armed again after the job (REARM=1, default on): within $REARM_WAIT s of the 500 the job's own 1000 is done in
#      each game (the host's player walks out of the trigger box meanwhile, real movement), and where it is, the trigger's
#      RETriggerScript is in its state On (dev scriptvars). A game whose 1000 never comes is said, not failed (the game's own
#      clean-up, on its own clock). Then the host's player walks back into the box (real movement): a job rolled there by the
#      trigger itself (a quest of the family running, or the trigger Off) is said; none is no fail either (the story manager's
#      own conditions decide), and a rolled job is reset (console resetquest, said) before step 6.
#   6. One run per trigger, the same job (CLASH=1, default on): both games' $QUEST reset (console resetquest, said), then both roll
#      $QUEST at $TRIGGER within a second (radiantstart in both, said), the host's player walks to the robot. Within $SETTLE s exactly
#      one run stands: the two games' TRIGGER aliases hold the trigger, one game follows the other's run (net status triggerYields
#      >= 1 in one game, or a run declined with "one run per trigger" while neither had handed out yet), and only one set of robots
#      stands (the follower's own made actors gone).
#   7. Different jobs at one trigger (CLASH_OTHER=1, default on): $QUEST and $OTHER (default Assault02: the scenes take RETriggerScene/Object boxes, not this) reset in both games (console
#      resetquest, said). The VM's game rolls $OTHER at $TRIGGER, the host's game rolls $QUEST there (radiantstart, said), and the
#      host's player walks to its robot (its 20: the host's run handed out first, so the VM's, not handed out, gives way). Within
#      $SETTLE s: the VM's $OTHER stopped, its 1000 done first (its log: "is stopped: ... its 1000 first" then "has stopped ...:
#      the stop is over"), and only after that does the VM start the host's run ("starting player N's run ... of $QUEST"); the VM
#      runs $QUEST at the host's trigger, following it, 20 done; DLC01PlayerOnRadiant 1 in both (the VM's stop set it back to 0
#      before the host's run's 20 set it, never after); no alias of the VM's $OTHER holds anything.
#   8. Leaving mid-job (LEAVE=1, default on): with the host's $QUEST from step 7 followed in the VM's game (an assault's 40 held
#      there: the VM saves as $RELOAD_SAVE first, console save, said, for step 9), the VM leaves the session (net leave). Within
#      HOLLOW_JOB_WAIT (5 min) + $SETTLE s the VM's $QUEST is stopped as hollow (its log: "has been hollow"), out of the session by
#      the console (its log: "stopped by the console": no stop is booked out of one), never given up, its 1000 done, the trigger's
#      state On there, DLC01PlayerOnRadiant 0 there; the host's $QUEST still runs.
#   9. A save made while following, loaded alone (RELOAD=1, default on; needs step 8's save): the VM loads $RELOAD_SAVE (console
#      load, said). Within 5 + $SETTLE s its $QUEST runs as its own with 40 not left done without its 200 (its log: "stage 40 let
#      go after the load"): the held mark the save kept is let go, so its own fight can count the job. The VM is out of the
#      session after the run, the save loaded: rejoin (rig.sh join) for the next; $RELOAD_SAVE is a throwaway save.
# REPRO: YES when any of 3-9 fails (named); NO when all hold. VOID when the scene can't be made (no session, Automatron not far
# enough, no $TRIGGER, a job not starting). It changes both saves (jobs done, the count raised): throwaway saves only.
# Not yet run on the rig.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
# DLCRobot.esm's load index, the same in both games: read from the host's game (the one whose DLC01MQComplete answers), unless
# given. The rig's is 01 (Fallout4.esm, DLCRobot.esm, DLCCoast.esm, ...: no DLCworkshop01).
P=${DLCROBOT:-}
if [ -z "$P" ]; then
	for p in 01 02 03 04 05 06; do dc host "global ${p}004462" | grep -q "^${p}004462 " && { P=$p; break; }; done
	[ -n "$P" ] || verdict VOID "DLCRobot.esm isn't in the host's load order (no DLC01MQComplete at index 01..06): Automatron needed"
fi
QUEST=${QUEST:-${P}003E8A}           # DLC01MQPostQuestRadiantAssault01
OTHER=${OTHER:-${P}00AF4D}           # DLC01MQPostQuestRadiantAssault02: another job of the family taking an assault box, for step 7
TRIGGER=${TRIGGER:-000574AB}         # an RETriggerAssault box (Fallout4.esm) at Drumlin Diner, on the road: what Assault01's TRIGGER takes
TRIGGER_CELL=${TRIGGER_CELL:-DrumlinDiner}
ON_RADIANT=${P}002E14                # DLC01PlayerOnRadiant
COUNT=${P}002883                     # DLC01MQ03Count
MQ_DONE=${P}004462                   # DLC01MQComplete: 1 from The Mechanist's Lair's end; the story manager's gate for these jobs
SETUP=${SETUP:-1}                    # make the scene by console when a game hasn't it (DLC01MQComplete, the trigger enabled), said
SAVE_AS=${SAVE_AS:-}                 # a save made in both games once the scene is made (rig-automatron), before the first job
RESCUED=0002F126                     # REDialogueRescued (Fallout4.esm), an assault's 40 puts its settlers in it
CLASH=${CLASH:-1}
CLASH_OTHER=${CLASH_OTHER:-1}
REARM=${REARM:-1}
LEAVE=${LEAVE:-1}
RELOAD=${RELOAD:-1}
RELOAD_SAVE=${RELOAD_SAVE:-f4mp_rr_follow}
SETTLE=${SETTLE:-30}
REARM_WAIT=${REARM_WAIT:-180}
SHOTS=${SHOTS:-15}
run_cap 3000
need_session

[ -n "$TRIGGER" ] || verdict VOID "no TRIGGER: give a Rogue Robot trigger box's reference (and TRIGGER_CELL, the cell it stands in)"
[ "$OTHER" != "$QUEST" ] || verdict VOID "OTHER must be another job of the family than QUEST"
done_has() { dc "$1" "stages $2" | grep -oE 'done\([0-9]+\)=[0-9,a-z]+' | cut -d= -f2 | tr ',' '\n' | grep -qx "$3"; }
running() { [ $(( 0x$(field "$(dc "$1" "stages $2")" flags) & 1 )) -ne 0 ]; }
gval() { dc "$1" "global $2" | awk '{print int($2)}'; }
trigger_of() { dc "$1" "aliases $2" | tr '|' '\n' | grep -E '^ ?[A-Za-z]+ 1 ' | grep -oE 'here=[0-9A-F]{8}' | head -1 | cut -d= -f2; }
trigger_here() { trigger_of "$1" "$QUEST"; }
actors_of() { dc "$1" "aliases $2" | tr '|' '\n' | grep -oE 'here=[0-9A-F]{8}' | cut -d= -f2 | grep -v '^00000000$' | sort -u; }
alias_actors() { actors_of "$1" "$QUEST"; }
defenders() { dc "$1" "aliases $QUEST" | tr '|' '\n' | grep -E ' Defender0[1-5] ' | grep -oE 'here=[0-9A-F]{8}' | cut -d= -f2 | grep -v '^00000000$'; }
in_faction() { [ "$(dc "$1" "infaction $2 $3" | awk '{print $NF}')" = true ]; }
trig_state() { dc "$1" "scriptvars $TRIGGER RETriggerScript" | grep -oE "state='[^']*'" | cut -d"'" -f2; }
radiants() { dc "$1" 'net status' | grep -oE 'radiants: [^|]*'; }
count_since() { rsince "$1" "$2" | grep -cE "$3"; }
line_of() { rsince "$1" "$2" | grep -nE "$3" | head -1 | cut -d: -f1; }
dead() { [ "$(field "$(dc "$1" "refinfo $2")" dead)" = true ]; }
FAMILY="${P}003E8A ${P}003E8F ${P}003E90 ${P}008508 ${P}00AF4C ${P}00AF4D ${P}00AF50 ${P}00D5FC"
family_running() { local q; for q in $FAMILY; do running "$1" "$q" && echo "$q"; done; }
# reset <quest...>: each quest reset in both games by the console's resetquest (said), so a step starts from no job
reset() {
	local w q
	for q in "$@"; do
		say "set-up: console resetquest $q in both games (a fresh job for the next step)"
		for w in host vm; do dc $w "console resetquest $q" >/dev/null; done
	done
	sleep 5
}
# hand_out <quest>: the host's player walks to the job's robot (real movement) and is handed the job (20); console setstage if
# the line doesn't come (said)
hand_out() {
	local robot; robot=$(actors_of host "$1" | grep -v "^$TRIGGER$" | head -1)
	[ -n "$robot" ] && { say "the host's player walks to $robot"; rwalk host "$robot" 400 >/dev/null 2>&1; }
	_given() { done_has host "$1" 20; }
	if ! wait_for "$SETTLE" _given "$1"; then
		say "the job $1 wasn't handed out by its line within $SETTLE s: console setstage $1 20 on the host"
		dc host "console setstage $1 20" >/dev/null
	fi
}
# void_now <why>: the scene for a later step can't be made: YES with what failed so far, else VOID
void_now() { [ -n "$BAD" ] && verdict YES "the Rogue Robot job isn't one shared run:$BAD (then: $1)"; verdict VOID "$1"; }

# 1. the scene
for w in host vm; do
	for q in $FAMILY; do running $w $q && verdict VOID "$w runs a Rogue Robot job already ($q): load a save with none"; done
	[ "$(gval $w $ON_RADIANT)" = 0 ] || verdict VOID "$w's DLC01PlayerOnRadiant is $(gval $w $ON_RADIANT): a job is on"
	if [ -n "$TRIGGER_CELL" ]; then
		say "set-up: $w to $TRIGGER_CELL (console coc)"
		dc $w focus >/dev/null; dc $w "console coc $TRIGGER_CELL" >/dev/null; sleep 12; wait_ingame $w 60
	fi
	if [ "$(gval $w $MQ_DONE)" != 1 ]; then
		[ "$SETUP" = 1 ] || verdict VOID "$w's DLC01MQComplete ($MQ_DONE) is $(gval $w $MQ_DONE): Automatron's main quest isn't done (load $SAVE_AS, or SETUP=1)"
		say "set-up: console set DLC01MQComplete to 1 in $w (what The Mechanist's Lair's 1000 sets: the gate of the story manager's DLC01MQPostQuestRadiants node)"
		dc $w "console set DLC01MQComplete to 1" >/dev/null; sleep 1
		[ "$(gval $w $MQ_DONE)" = 1 ] || verdict VOID "$w's DLC01MQComplete is still $(gval $w $MQ_DONE) after the console's set"
	fi
	if [ "$(field "$(dc $w "refinfo $TRIGGER")" disabled)" = true ]; then
		[ "$SETUP" = 1 ] || verdict VOID "$w's trigger $TRIGGER is disabled (load $SAVE_AS, or SETUP=1)"
		say "set-up: console $TRIGGER.enable in $w (the trigger box is placed initially disabled; disabled, its RETriggerScript sends no event)"
		dc $w "console $TRIGGER.enable" >/dev/null; sleep 1
	fi
	dc $w "console player.additem 00004822 1" >/dev/null; dc $w "console player.additem 0001F276 300" >/dev/null
	dc $w "console player.equipitem 00004822" >/dev/null
	say "set-up: $w at $(pos_of $w), a 10mm and 300 rounds (console additem); DLC01MQComplete $(gval $w $MQ_DONE), the trigger disabled=$(field "$(dc $w "refinfo $TRIGGER")" disabled)"
done
if [ -n "$SAVE_AS" ]; then
	for w in host vm; do
		say "set-up: $w saves as $SAVE_AS (console save, said): the scene made, for the next run to load"
		dc $w "console save $SAVE_AS" >/dev/null; sleep 8; wait_ingame $w 30
	done
fi
say "the trigger $TRIGGER before the job: host state=$(trig_state host), vm state=$(trig_state vm)"
C0_HOST=$(gval host $COUNT); C0_VM=$(gval vm $COUNT)
on_end dc vm "console tgm"
dc vm "console tgm" >/dev/null
BAD=""
rmark host run; rmark vm run

# 2. the host rolls the job and is handed it
say "the host's game rolls $QUEST at $TRIGGER: dev radiantstart (standing for the trigger's story event): $(dc host "radiantstart $QUEST $TRIGGER - 1=$TRIGGER" | cut -c1-120)"
running host $QUEST || verdict VOID "the host's $QUEST didn't start: $(dc host "aliases $QUEST" | cut -c1-160)"
hand_out $QUEST

# 3. the VM follows the host's run at the same trigger
_vm_runs() { running vm $QUEST && [ "$(trigger_here vm)" = "$(trigger_here host)" ]; }
wait_for "$SETTLE" _vm_runs || BAD="$BAD the VM doesn't run $QUEST at the trigger ($(trigger_here vm) vs $(trigger_here host));"
_vm_given() { done_has vm $QUEST 20; }
wait_for "$SETTLE" _vm_given || BAD="$BAD the VM's 20 isn't done;"
for w in host vm; do [ "$(gval $w $ON_RADIANT)" = 1 ] || BAD="$BAD $w's DLC01PlayerOnRadiant is $(gval $w $ON_RADIANT), not 1;"; done
[ "$(field "$(radiants vm)" followedActors)" -gt 0 ] 2>/dev/null || BAD="$BAD the VM follows none of the host's actors ($(radiants vm | cut -c1-160));"
say "[run] host: $(radiants host | cut -c1-220)"
say "[run] vm: $(radiants vm | cut -c1-220)"
HOST_DEFENDERS=$(defenders host | tr '\n' ' ')
say "[run] the host's settlers (Defender aliases): ${HOST_DEFENDERS:-none}; the trigger now: host state=$(trig_state host), vm state=$(trig_state vm)"

# 4. the robots die; the job counts once in each game
kills=0
for i in $(seq 1 "$SHOTS"); do
	target=$(dc vm 'actors 4000' | tr ';' '\n' | grep -E '^ ?FF[0-9A-F]{6} ' | grep 'dead=false' | grep -oE '^ ?FF[0-9A-F]{6}' | tr -d ' ' | grep -vxF -f <(defenders vm; echo none) | head -1)
	[ -n "$target" ] || break
	dc vm "turnto $target 300 aim" >/dev/null; sleep 0.5; dc vm "click 80" >/dev/null; sleep 1.2
	dead vm "$target" && { kills=$((kills + 1)); say "[fight] the VM killed the copy $target"; }
done
say "[fight] the VM's player killed $kills in $SHOTS tries; the rest killed on the host by console (<ref>.kill)"
for a in $(alias_actors host); do
	[ "$a" = "$TRIGGER" ] && continue
	grep -qw "$a" <<<"$HOST_DEFENDERS" && continue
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
# The rescued settlers: the owner's 40 ran in the host's game; the friend's game ran no script of it, so none of its actors is in
# REDialogueRescued (its own Defenders were removed as it followed; the host's settlers' copies are the copies').
if [ -n "$HOST_DEFENDERS" ]; then
	held=$(count_since vm run "set $QUEST .* stage 40 .*without its script")
	[ "$held" -ge 1 ] || BAD="$BAD the VM's 40 wasn't set without its script (the owner's, held);"
	rescued=0
	for d in $HOST_DEFENDERS; do in_faction host "$d" $RESCUED && rescued=$((rescued + 1)); done
	[ "$rescued" -ge 1 ] || BAD="$BAD none of the host's settlers ($HOST_DEFENDERS) is in REDialogueRescued: the host's own 40 didn't run its script;"
	checked=0; inside=""
	for c in $( { defenders vm; dc vm 'actors 4000' | tr ';' '\n' | grep -E '^ ?FF[0-9A-F]{6} ' | grep 'dead=false' | grep -oE 'FF[0-9A-F]{6}'; } | sort -u); do
		checked=$((checked + 1))
		in_faction vm "$c" $RESCUED && inside="$inside $c"
	done
	[ "$checked" -ge 1 ] || BAD="$BAD the VM's game holds no copy of the host's settlers to check;"
	[ -z "$inside" ] || BAD="$BAD the VM's actors$inside are in REDialogueRescued: the friend's 40 ran its script;"
	say "[rescue] host: $rescued of the settlers ($HOST_DEFENDERS) in REDialogueRescued; vm: $checked live copies checked, in it:${inside:- none}"
else
	say "[rescue] $QUEST has no Defender aliases filled in the host's game (not an assault?): the settlers' faction not checked"
fi

# 5. the trigger armed again after the job, then walked into for real
if [ "$REARM" = 1 ]; then
	say "[rearm] the host's player walks out of the trigger box (real movement) while the job's own 1000 comes"
	step_aside host "$TRIGGER" 1500 >/dev/null 2>&1
	for w in host vm; do
		_cleaned() { done_has $w $QUEST 1000; }
		if wait_for "$REARM_WAIT" _cleaned; then
			st=$(trig_state $w)
			[ "$st" = On ] || BAD="$BAD $w's 1000 is done but the trigger's state is '$st', not On (not armed again);"
			say "[rearm] $w: 1000 done, the trigger's state '$st'"
		else
			say "[rearm] $w: the job's own 1000 didn't come within $REARM_WAIT s (the game's clean-up, on its own clock): the trigger's state ($(trig_state $w)) not judged"
		fi
	done
	if [ "$(trig_state host)" = On ]; then
		rmark host walkin
		say "[rearm] the host's player walks back into the trigger box (real movement)"
		rwalk host "$TRIGGER" 60 >/dev/null 2>&1
		_rolled() { [ -n "$(family_running host)" ] || [ "$(trig_state host)" = Off ]; }
		if wait_for "$SETTLE" _rolled; then
			rolled=$(family_running host | tr '\n' ' ')
			say "[rearm] the walk into the armed trigger rolled a job: ${rolled:-none running yet}, the trigger's state $(trig_state host)"
			# shellcheck disable=SC2086
			[ -n "$rolled" ] && reset $rolled
		else
			say "[rearm] the walk into the armed trigger rolled no job within $SETTLE s (the story manager's own conditions decide; the armed state is what this checks)"
		fi
	else
		say "[rearm] the host's trigger isn't On: the walk in is not tried"
	fi
fi

# 6. one run per trigger, the same job
if [ "$CLASH" = 1 ]; then
	reset $QUEST
	rmark host clash; rmark vm clash
	say "both games roll $QUEST at $TRIGGER at once (dev radiantstart in each)"
	dc host "radiantstart $QUEST $TRIGGER - 1=$TRIGGER" >/dev/null & rs=$!; dc vm "radiantstart $QUEST $TRIGGER - 1=$TRIGGER" >/dev/null; wait $rs   # $rs alone: a bare wait waits for the watchers too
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

# 7. different jobs at one trigger: the VM's, not handed out, gives way to the host's, handed out; the stop is over before theirs starts
if [ "$CLASH_OTHER" = 1 ]; then
	reset $QUEST $OTHER
	rmark host other; rmark vm other
	say "the VM's game rolls $OTHER at $TRIGGER (dev radiantstart): $(dc vm "radiantstart $OTHER $TRIGGER - 1=$TRIGGER" | cut -c1-120)"
	running vm $OTHER || void_now "the VM's $OTHER didn't start at $TRIGGER: $(dc vm "aliases $OTHER" | cut -c1-160)"
	say "the host's game rolls $QUEST at $TRIGGER (dev radiantstart): $(dc host "radiantstart $QUEST $TRIGGER - 1=$TRIGGER" | cut -c1-120)"
	running host $QUEST || void_now "the host's $QUEST didn't start at $TRIGGER"
	hand_out $QUEST
	_vm_switched() { ! running vm $OTHER && running vm $QUEST && done_has vm $QUEST 20; }
	wait_for "$((SETTLE + 10))" _vm_switched || BAD="$BAD different jobs: the VM didn't swap its $OTHER for the host's $QUEST (vm $OTHER running=$(running vm $OTHER && echo yes || echo no), $QUEST running=$(running vm $QUEST && echo yes || echo no));"
	done_has vm $OTHER 1000 || BAD="$BAD different jobs: the VM's $OTHER stopped without its 1000 (the trigger left off);"
	stopped_at=$(line_of vm other "RadiantSync: ${OTHER}.* has stopped .*the stop is over")
	started_at=$(line_of vm other "RadiantSync: starting player [0-9]+'s run [0-9]+ of ${QUEST}")
	[ "$(count_since vm other "RadiantSync: ${OTHER} .*is stopped: .*its 1000 first")" -ge 1 ] || BAD="$BAD different jobs: the VM's stop of $OTHER didn't set its 1000 first;"
	if [ -n "$stopped_at" ] && [ -n "$started_at" ]; then
		[ "$stopped_at" -lt "$started_at" ] || BAD="$BAD different jobs: the VM started the host's $QUEST (log line $started_at) before its $OTHER had stopped (line $stopped_at);"
	else
		BAD="$BAD different jobs: the VM's log lacks the stop's end ('$stopped_at') or the start of the host's run ('$started_at');"
	fi
	[ "$(trigger_here vm)" = "$(trigger_here host)" ] || BAD="$BAD different jobs: the VM's $QUEST isn't at the host's trigger;"
	[ -z "$(actors_of vm $OTHER)" ] || BAD="$BAD different jobs: the VM's stopped $OTHER still holds $(actors_of vm $OTHER | tr '\n' ' ');"
	sleep 5
	for w in host vm; do [ "$(gval $w $ON_RADIANT)" = 1 ] || BAD="$BAD different jobs: $w's DLC01PlayerOnRadiant is $(gval $w $ON_RADIANT) with the host's job handed out;"; done
	say "[other] vm: $(radiants vm | grep -oE 'trigger[A-Za-z]+=[0-9]+|onRadiantCleared=[0-9]+' | tr '\n' ' '); stop over at line ${stopped_at:-?}, their start at ${started_at:-?}; the trigger: host $(trig_state host), vm $(trig_state vm)"
fi

# 8. leaving mid-job: the VM's followed run is left hollow, stopped through its 1000, the global set back
if [ "$LEAVE" = 1 ]; then
	{ running host $QUEST && running vm $QUEST && [ "$(field "$(radiants vm)" followedActors)" -gt 0 ] 2>/dev/null; } ||
		void_now "no shared $QUEST runs with the VM following it for the leave (CLASH_OTHER=0, or step 7 failed)"
	SAVED=0
	if [ "$RELOAD" = 1 ] && [ -n "$HOST_DEFENDERS" ] && done_has vm $QUEST 40 && ! done_has vm $QUEST 200; then
		say "[leave] set-up: the VM saves as $RELOAD_SAVE (console save, said) while it follows the host's $QUEST, its 40 held, for step 9"
		dc vm "console save $RELOAD_SAVE" >/dev/null; sleep 8; wait_ingame vm 30
		SAVED=1
	fi
	rmark host leave; rmark vm leave
	say "[leave] the VM leaves the session mid-job (net leave); its followed run is left hollow (HOLLOW_JOB_WAIT 5 min)"
	dc vm "net leave" >/dev/null
	_vm_over() { ! running vm $QUEST; }
	wait_for "$((300 + SETTLE + 30))" _vm_over || BAD="$BAD leave: the VM's $QUEST still runs $((300 + SETTLE + 30)) s after it left;"
	sleep 5
	[ "$(count_since vm leave "RadiantSync: our ${QUEST} .*hollow")" -ge 1 ] || BAD="$BAD leave: the VM's $QUEST wasn't stopped as hollow;"
	# Out of the session no stop is booked (Spawns' Frame runs only in one): the console's stop, at once.
	[ "$(count_since vm leave "RadiantSync: ${QUEST} stopped by the console")" -ge 1 ] || BAD="$BAD leave: the VM's $QUEST wasn't stopped by the console out of the session;"
	[ "$(count_since vm leave "RadiantSync: ${QUEST} .*the stop is given up")" = 0 ] || BAD="$BAD leave: the VM's stop of $QUEST was given up;"
	done_has vm $QUEST 1000 || BAD="$BAD leave: the VM's $QUEST stopped without its 1000 (the trigger left off);"
	st=$(trig_state vm)
	[ "$st" = On ] || BAD="$BAD leave: the VM's trigger is '$st' after its job stopped, not On;"
	[ "$(gval vm $ON_RADIANT)" = 0 ] || BAD="$BAD leave: the VM's DLC01PlayerOnRadiant is $(gval vm $ON_RADIANT) after its job stopped;"
	running host $QUEST || BAD="$BAD leave: the host's $QUEST stopped as the VM left;"
	say "[leave] vm: $(rsince vm leave | grep -E "RadiantSync: .*${QUEST}" | tail -3 | cut -c1-200 | tr '\n' ' '); trigger '$st'; the host's still runs: $(running host $QUEST && echo yes || echo no)"
fi

# 9. a save made while following, loaded alone: the owner's 40 held then is let go (RELOAD=1, with LEAVE=1, an assault)
if [ "$LEAVE" = 1 ] && [ "$RELOAD" = 1 ] && [ "$SAVED" = 1 ]; then
	say "[reload] set-up: the VM loads $RELOAD_SAVE (console load, said), made while it followed the host's $QUEST with its 40 held; out of the session"
	rmark vm reload
	dc vm focus >/dev/null; dc vm "console load $RELOAD_SAVE" >/dev/null; sleep 15; wait_ingame vm 90
	sleep $((5 + SETTLE))
	if running vm $QUEST; then
		{ done_has vm $QUEST 40 && ! done_has vm $QUEST 200; } &&
			BAD="$BAD reload: the VM's $QUEST still reads 40 done and 200 not after the load (the save's held mark kept: its own fight could never count the job);"
		[ "$(count_since vm reload "RadiantSync: ${QUEST} .*stage 40 let go after the load")" -ge 1 ] ||
			BAD="$BAD reload: the VM's log hasn't '$QUEST ... stage 40 let go after the load';"
		say "[reload] vm: $(dc vm "stages $QUEST" | cut -c1-140); $(rsince vm reload | grep -E "RadiantSync: ${QUEST}" | tail -2 | cut -c1-200 | tr '\n' ' ')"
	else
		BAD="$BAD reload: the VM's $QUEST from the save made while following doesn't run after the load;"
	fi
elif [ "$LEAVE" = 1 ] && [ "$RELOAD" = 1 ]; then
	say "[reload] no save was made while following with 40 held ($QUEST not an assault, or 40 not held then): the reload not tried"
fi

rsince host run | grep -E 'RadiantSync:' | tail -25 | sed 's/^/  host| /' | tee -a "$REPRO_OUT/run.log"
rsince vm run | grep -E 'RadiantSync:|QuestSync: set ('"$QUEST|$OTHER"')' | tail -25 | sed 's/^/  vm| /' | tee -a "$REPRO_OUT/run.log"
rkeep host rogue-robot; rkeep vm rogue-robot
[ -n "$BAD" ] && verdict YES "the Rogue Robot job isn't one shared run:$BAD"
verdict NO "one run at the trigger, followed by the VM; the owner's stages held there, 200 once in each game, the count +1 in each; stops arm the trigger first"
