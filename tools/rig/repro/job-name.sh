#!/bin/bash
# job-name.sh: the notice that a friend's job isn't shared names the job whole, with the friend's place (issue 1575).
#   1. Out of the session, each player gets Clearing the Way (MinRecruit05, 0015F03F) for a settlement of their own: the host for
#      Tenpines Bluff, the friend for Abernathy Farm (by command: the reset, dev `radiantstart`, and its 50, which shows the objective).
#   2. The friend joins. Their HUD is read once a second for $LOOK s.
# REPRO: NO when the notice reads "Clearing the Way for Tenpines Bluff is not shared with you ...", YES when it lacks that place.
# VOID when the jobs did not start, or no notice came.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
REPRO_YES_EXIT=1
# (Finch Farm will not do for the friend: Out of the Fire, DN121, holds its workbench, and the job has to have it to itself)
JOB=0015F03F; HOSTS=0009B1AC; FRIENDS=0006F5C5; DANGER=001654BD; PLACE="Tenpines Bluff"; LOOK=${LOOK:-90}
run_cap 600
need_session
joined() { dc vm 'net status' | grep -q 'status=joined'; }
not_joined() { ! joined; }
has_goal() { dc "$1" "stages $JOB" | grep -qE 'done\([0-9]+\)=([0-9]+,)*50(,| )'; }

dc vm 'net leave' >/dev/null; wait_for 20 not_joined || verdict VOID "the friend did not leave"
sleep 5; wait_ingame vm 30 || verdict VOID "the friend's game is not in play"
# Each goes to their settlement: its settlers, one of whom speaks for it, are in the world only while it is loaded. Theirs before they
# arrive, as a settlement nobody has offers a job of its own.
for w in host vm; do
	[ $w = host ] && b=$HOSTS || b=$FRIENDS
	dc $w "console $b.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; dc $w "console player.moveto $b" >/dev/null
done
sleep 10
for w in host vm; do wait_ingame $w 60 || verdict VOID "the $w never got to their settlement"; done
say "set-up: the host at Tenpines Bluff, the friend at Abernathy Farm, each their own (console)"
for w in host vm; do
	# Besides the settlement: who speaks for it, and the place to clear (Croup Manor), which the game else picks by the player's level
	[ $w = host ] && { b=$HOSTS; who=0009B1AB; } || { b=$FRIENDS; who=0006D3A2; }
	dc $w "console resetquest $JOB" >/dev/null; sleep 2
	say "$w: radiantstart for $b: $(dc $w "radiantstart $JOB $b - 9=$b 6=$who 20=$DANGER")"; sleep 3
	dc $w "console setstage $JOB 50" >/dev/null
	wait_for 10 has_goal $w || verdict VOID "the job did not start in the $w's game ($(dc $w "stages $JOB" | cut -c1-200))"
	say "$w: $(dc $w "aliases $JOB" | tr '|' '\n' | grep -E ' ActualLocation | Workshop ' | paste -sd'|' - | cut -c1-240)"
done
rmark vm named; rmark host named
ops_vm_join >/dev/null || verdict VOID "the friend did not join"
wait_ingame vm 30
seen=""; end=$((SECONDS + LOOK))
while [ $SECONDS -lt $end ]; do
	t=$(rhud vm); h=$(rhud host)
	[ -n "$t" ] && say "the friend's HUD: $t"
	[ -n "$h" ] && say "the host's HUD: $h"
	case "$t" in *"is not shared with you"*) seen=$t; break ;; esac
	sleep 1
done
rsince vm named | grep "$JOB" | cut -c1-260 | head -12
[ -n "$seen" ] || verdict VOID "no such notice came in $LOOK s"
case "$seen" in *"Clearing the Way for $PLACE is not shared with you"*) verdict NO "the notice has the whole name: $seen" ;; esac
verdict YES "the notice lacks the friend's place: $seen"
