#!/bin/bash
# nuka-raid.sh <own|raid|fight|over|saved|alone|rejoin>: a raid of the host's on Tenpines Bluff, which both players' games own, with the
# friend there. For plans/nuka-raid.plan, one word a step; what a step needs of the ones before is kept in $PLAN_OUT.
#   own     both players at the workbench, the settlement made each one's own; its settlers and who runs them are noted
#   raid    the raid begins in the host's game: its settlers are shielded in the friend's, which still owns the place and runs none
#   fight   the attack: the settlers die in the host's world. In the friend's they live on, hidden
#   over    the raid is won and over: the friend still owns the settlement and the dead are still hidden there
#   saved   the friend saves in the session and leaves: nothing of ours is left on a settler
#   alone   after that save is loaded (the plan's load): the settler is there, at the settlement, and can die
#   rejoin  after it is loaded again: the friend joins: the settler is hidden again
# By console and the dev channel: both moved there, the ownership (WorkshopScript.SetOwnedByPlayer), the raid's start (storyevent, as
# Shank's talk sends it), its approval (SetUpRaid), the attack (stage 50) and the flag (105). Real: the gang's fight, the host's shots, the save's load.
# Exit 0: as said above. 1 (YES): the mod's fault. 2 (VOID): the scene could not be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
REPRO_YES_EXIT=1
BENCH=0009B1AC; GANG=${GANG:-1}
SAVE=${SAVED_AS:-nukaraid1}
KEEP=${PLAN_OUT:-$REPRO_OUT}
run_cap 1500

# The raid (DLC04RaidWipeOut) and its keyword, by where this PC's load order has Nuka-World
for NUKA in 06 04 05 03 07 02 01 08; do dc host "stages ${NUKA}00DB37" | grep -q 'stages=23' && break; NUKA=; done
[ -n "$NUKA" ] || verdict VOID "the raid's quest is not in the host's game: is Nuka-World loaded?"
QUEST=${NUKA}00DB37; KEYWORD=${NUKA}00DBCD
RAID=DLC04:DLC04RaidWipeOutScript

done_in() { dc "$1" "stages $QUEST" | grep -oE 'done\([0-9]+\)=[0-9,]+' | cut -d= -f2 | tr ',' '\n' | grep -qx "$2"; }
running() { local f; f=$(field "$(dc "$1" "stages $QUEST")" flags); [ -n "$f" ] && (( 16#$f & 1 )); }
owned() { [ "$(field "$(dc "$1" "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)" = true ]; }
joined() { dc vm 'net status' | grep -q 'status=joined'; }
not_joined() { ! joined; }
ward() { field "$(dc vm 'net status')" "$1"; }
ward_at_least() { local n; n=$(ward "$1"); is_int "$n" && [ "$n" -ge "$2" ]; }
# By the life state (1 dying, 2 dead): refinfo says dead=true also of a settler who is only down (7) and gets up again
dead() { [ "$(field "$(dc "$1" "flags $2")" lifeState)" = 2 ]; }
alive() { local l; l=$(field "$(dc "$1" "flags $2")" lifeState); is_int "$l" && [ "$l" != 1 ] && [ "$l" != 2 ]; }
settlers() { cat "$KEEP/settlers.txt" 2>/dev/null; }
fell() { local s; for s in $(settlers); do dead host "$s" && { FELL=$s; return 0; }; done; return 1; }

case "$1" in
own)
	# Owned before anybody comes there: as an unowned place loads, a Minutemen quest may take it, and a raid leaves a taken one alone
	for w in host vm; do
		dc $w 'god on' >/dev/null
		owned $w || dc $w "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null
		wait_for 15 owned $w || verdict VOID "$w: the settlement is not its own"
	done
	sleep 5; for w in host vm; do dc $w "console player.moveto $BENCH" >/dev/null; done
	sleep 15; wait_ingame host 60 && wait_ingame vm 60 || verdict VOID "a game didn't come back from the move"
	sleep 20   # each game takes up the settlers near it
	dc host 'actors 6000' | tr ';' '\n' > "$REPRO_OUT/actors-host.txt"; dc vm 'actors 6000' | tr ';' '\n' > "$REPRO_OUT/actors-vm.txt"
	verdict NO "both own the settlement" ;;
raid)
	rmark vm raid; rmark host raid
	say "the raid's start: $(dc host "storyevent $KEYWORD $BENCH $GANG")"
	# The game calls a raid off again after a few seconds that nobody approved (its start-up fail-safe, stage 760): approved as soon as it is set up
	wait_for 15 eval "done_in host 10 && dc host \"scriptvars $QUEST $RAID bProcessingStartup\" | grep -q \"bProcessingStartup=false\""
	if done_in host 750; then
		say "why: $(dc host "scriptvars $QUEST $RAID bEssentialNPCPresent bCompanionPresent bNoGangChosen bLocationRequiresUnlock bTeleporterPresent bWorkshopReserved")"
		say "quests that run: $(dc host 'quests Min' | tr ';|' '\n\n' | grep -E 'flags=[0-9A-F]*[13579BDF] ' | tr '\n' ';' | cut -c1-600)"
		verdict VOID "the game's own check refused the raid (stage 750)"
	fi
	running host || verdict VOID "the raid's quest doesn't run in the host's game"
	done_in host 20 || { say "approved by command (SetUpRaid): $(dc host "console cqf DLC04RaidWipeOut SetUpRaid")"; }
	wait_for 60 done_in host 20 || verdict VOID "the raid never came to its stage 20: $(dc host "stages $QUEST" | cut -c1-200)"
	wait_for 30 eval "rsince vm raid | grep -qE 'RaidWard: player [0-9]+ raids the settlement of workbench $BENCH, its settlers [0-9A-F]{8}'" || verdict YES "the friend's game isn't told of the raid and its settlers"
	rsince vm raid | grep -E "RaidWard: player .* $BENCH" | tail -1 | grep -oE 'its settlers( [0-9A-F]{8})+' | grep -oE '[0-9A-F]{8}' > "$KEEP/settlers.txt"
	say "its settlers: $(settlers | tr '\n' ' ')"
	wait_for 20 ward_at_least raidGuarded "$(grep -c . "$KEEP/settlers.txt")" || verdict YES "the friend's game shields $(ward raidGuarded) of them"
	owned vm || verdict YES "the friend's own world lost the settlement to the host's raid"
	me=$(field "$(dc vm 'net status')" localId); sleep 10
	for s in $(settlers); do
		r=$(dc vm "refinfo $s"); say "$s: run by player $(field "$r" owner) in the friend's game's word, by $(field "$(dc host "refinfo $s")" owner) in the host's"
		[ -n "$me" ] && [ "$(field "$r" owner)" = "$me" ] && verdict YES "the friend's game still runs $s"
	done
	verdict NO "shielded, and none of them is the friend's to run" ;;
fight)
	[ -n "$(settlers)" ] || verdict VOID "no settlers from the step before"
	say "the attack by command (stage 50)"; dc host "console setstage $QUEST 50" >/dev/null
	# The gang only brings a settler down (protected): the host's player finishes each, by pad
	wait_for 30 eval 'rsince host raid | grep -q "raids the settlement"'
	for n in 1F66A DF42E; do dc host "console player.additem $n 300" >/dev/null; done; dc host "console player.equipitem DF42E" >/dev/null; sleep 2; dc host "pad stick l 0 0 200" >/dev/null
	for t in $(seq 1 40); do
		for s in $(settlers); do
			dead host "$s" && continue
			bash "$RIG/walkto.sh" host "$s" 1 220 12 >/dev/null 2>&1
			for k in 1 2 3; do dc host "turnto $s 250 aim" >/dev/null; sleep 0.35; dc host "pad trigger r 1 150" >/dev/null; sleep 0.5; done
		done
		for s in $(settlers); do dead host "$s" || continue 2; done; break
	done
	wait_for 5 fell || verdict VOID "no settler died: $(for s in $(settlers); do dc host "refinfo $s" | grep -oE ' hp=[0-9.-]+'; done | tr '\n' ' ')"
	say "$FELL died in the host's world"; echo "$FELL" > "$KEEP/fell.txt"
	wait_for 20 ward_at_least raidHidden 1 || verdict YES "the friend's game hides nobody"
	alive vm "$FELL" || verdict YES "$FELL is dead in the friend's world too"
	wait_for 240 done_in host 100 || say "look: the raid isn't won yet, 4 minutes after the first death"
	for s in $(settlers); do alive vm "$s" || verdict YES "$s is dead in the friend's world"; done
	say "look: $(dc vm "describe $FELL" | cut -c1-300)"
	verdict NO "$FELL is dead for the host, alive and hidden for the friend" ;;
over)
	done_in host 100 || verdict VOID "the host's raid isn't won"
	say "the flag by command (105), which ends the raid"; dc host "console setstage $QUEST 105" >/dev/null
	wait_for 60 eval '! running host' || verdict VOID "the raid's quest goes on in the host's game"
	sleep 15
	owned vm || verdict YES "the friend's world lost the settlement as the raid ended"
	f=$(cat "$KEEP/fell.txt"); alive vm "$f" || verdict YES "$f is dead in the friend's world"
	ward_at_least raidHidden 1 || verdict YES "$f is shown again in the friend's game although it is dead in the raider's"
	verdict NO "over, and the friend's settlement is as it was" ;;
saved)
	f=$(cat "$KEEP/fell.txt") || verdict VOID "nobody fell in the step before"
	say "the friend saves in the session (console save $SAVE), leaves and loads it alone"
	dc vm "console save $SAVE" >/dev/null; sleep 8; ward_at_least raidHidden 1 || verdict YES "after the friend's save $f is no longer hidden"
	dc vm 'net leave' >/dev/null; wait_for 20 not_joined || verdict VOID "the friend did not leave"
	sleep 8; [ "$(ward raidHidden)" = 0 ] && [ "$(ward raidGuarded)" = 0 ] || verdict YES "out of the session something of ours is still on a settler"
	for s in $(settlers); do r=$(dc vm "flags $s"); say "$s out of the session: $(cut -c1-160 <<<"$r")"; [[ $r == *"lifeState=0 "* ]] || verdict YES "$s is not on its feet once the session is over"; done
	verdict NO "saved as $SAVE, and nothing of ours is on a settler outside the session" ;;
alone)
	f=$(cat "$KEEP/fell.txt") || verdict VOID "nobody fell"
	sleep 10; joined && verdict VOID "the friend joined by itself"
	alive vm "$f" || verdict YES "$f is dead in the friend's save"
	r=$(dc vm "describe $f"); say "$f: $(cut -c1-400 <<<"$r")"
	grep -q 'disabled=true' <<<"$r" && verdict YES "$f is switched off in the friend's save"
	say "its place: $(dc vm "wsinfo $f" | cut -c1-300)"
	# Settlers are protected by the game: only a player kills one, anybody else brings it down. So the player's kill is the question.
	say "can it die: killed by command as the player's, which this world never saves: before $(dc vm "flags $f")"; dc vm "console $f.kill player" >/dev/null
	wait_for 10 dead vm "$f" || verdict YES "$f can't die in the friend's own world: the shield went into the save: $(dc vm "flags $f")"
	verdict NO "$f is there in the friend's save, at its settlement and mortal" ;;
rejoin)
	f=$(cat "$KEEP/fell.txt") || verdict VOID "nobody fell"
	alive vm "$f" || verdict VOID "$f is dead in the save"
	ops_vm_join >/dev/null || verdict VOID "the friend did not join"
	wait_ingame vm 30
	wait_for 40 ward_at_least raidHidden 1 || verdict YES "back in the session $f isn't hidden"
	alive vm "$f" || verdict YES "$f died in the friend's world on the way back in"
	verdict NO "hidden again" ;;
*) sed -n '2,15p' "$0"; exit 2 ;;
esac
