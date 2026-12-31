#!/bin/bash
# nuka-cache-job.sh <raiders|job|walk|fight|turnin|next>: one of Nuka-World's jobs on a cache (StealCache), the host's, played by both
# players to its end. For plans/nuka-cache-job.plan, one word a step; what a step needs of the ones before is kept in $PLAN_OUT.
#   raiders  both players on the raiders' path; the factions that hold each player for an enemy are noted
#   job      a new run for the host (set by command: the enemy's faction, the start, taking it), and the friend has it too
#   walk     both players walk up to the cache from about 6000 units away: the assault begins (11) in both games. In the friend's no
#            faction has turned on the player
#   fight    the enemies fought in both games; the cache looted by the host
#   turnin   the host talks to the giver: the reward's stage and the end in both games, and still no faction in the friend's
#   next     the host's next run of the same job is shared too
# Exit 0: as said above. 1 (YES): the mod's fault. 2 (VOID): the scene could not be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1
QUEST=${QUEST:-0401B170}      # DLC04_RQ_StealCache, by the rig's load order
GIVER=${GIVER:-04018045}      # Mags Black
ENEMY=${ENEMY:-000994F6}      # RailroadFaction: the one roll whose crime faction a story would miss
CRIME=${CRIME:-000BDAAA}      # its agents' crime faction
AWAY=${AWAY:-6000}
KEEP=${PLAN_OUT:-$REPRO_OUT}
run_cap 1500
need_session

done_in() { dc "$1" "stages $QUEST" | grep -oE 'done\([0-9]+\)=[0-9,]+' | cut -d= -f2 | tr ',' '\n' | grep -qx "$2"; }
running() { local f; f=$(field "$(dc "$1" "stages $QUEST")" flags); [ -n "$f" ] && (( 16#$f & 1 )); }
stopped() { ! running "$1"; }
alias_ref() { dc "$1" "aliases $QUEST" | tr '|' '\n' | grep -iE "^ Ref [0-9]+ $2 " | grep -oE 'here=[0-9A-F]{8}' | cut -d= -f2 | grep -v '^00000000$'; }
enemies_of() { dc "$1" playerenemies | grep -oE 'playerenemies=.*'; }
# same_enemies <when>: nobody more holds the friend for an enemy than before the job
same_enemies() {
	local was now; was=$(cat "$KEEP/enemies-vm.txt" 2>/dev/null); now=$(enemies_of vm)
	[ -n "$was" ] && [ -n "$now" ] || verdict VOID "the friend's enemies can't be read ($1)"
	[ "$was" = "$now" ] || verdict YES "a faction's word on the friend changed $1: before '$was', now '$now'"
	say "the friend's enemies are the same $1: $now"
}
both_have() { done_in host "$1" && done_in vm "$1"; }

# start_run: a new run of the job in the host's game, its enemies the faction we name, and taken
start_run() {
	local re; running host && verdict VOID "the job runs in the host's game already"
	running vm && verdict VOID "the job runs in the friend's game already"
	rmark host run; rmark vm run
	say "set by command: the next enemy ($ENEMY), the start as the story manager's event, and the job taken (stage 10)"
	dc host "console cqf DLC04_RQ_Manager SetDebugForcedEnemyFaction $ENEMY" >/dev/null; sleep 2
	say "start: $(dc host "radiantstart $QUEST $GIVER" | cut -c1-200)"
	wait_for 30 running host || verdict VOID "the job didn't start in the host's game"
	sleep 5   # its 0 places everybody
	dc host "console setstage $QUEST 10" >/dev/null
	wait_for 10 done_in host 10 || verdict VOID "the job wasn't taken in the host's game"
	re="RadiantSync: sharing player [0-9]+'s run [0-9]+ of $QUEST"
	wait_for 60 eval "rsince vm run | grep -qE \"$re\"" || verdict YES "the friend's game doesn't share the host's run: $(rsince vm run | grep -E "RadiantSync: .*$QUEST" | tail -2 | cut -c1-260)"
	wait_for 30 done_in vm 10 || verdict YES "the friend's game shares the run and hasn't its stage 10"
}

case "$1" in
raiders)
	for w in host vm; do
		enemies_of $w > "$KEEP/enemies-$w.txt"; [ -s "$KEEP/enemies-$w.txt" ] || verdict VOID "$w: no answer to playerenemies"
		say "$w: $(cat "$KEEP/enemies-$w.txt")"
	done
	grep -q "$CRIME" "$KEEP/enemies-vm.txt" && verdict VOID "the friend's save holds $CRIME for an enemy already: nothing could be seen"
	verdict NO "the enemies of both are noted" ;;
job)
	start_run
	host_roll=$(dc host "scriptvars $QUEST DLC04:DLC04_RQ_QuestScript EnemyCrimeFaction"); say "the host's: $host_roll"
	grep -q "$CRIME" <<<"$host_roll" || verdict VOID "the host's job rolled another enemy than $ENEMY"
	c=$(alias_ref host Container); t=$(alias_ref host TRIGGER)
	[ -n "$c" ] && [ -n "$t" ] || verdict VOID "the cache or its trigger can't be read"
	[ "$c" = "$(alias_ref vm Container)" ] || verdict YES "the two games have different caches: $c, $(alias_ref vm Container)"
	echo "$c $t" > "$KEEP/cache.txt"
	verdict NO "one cache, $c, in both games" ;;
walk)
	read -r c t < "$KEEP/cache.txt" || verdict VOID "no job from the step before"
	p=$(dc host "refinfo $t"); x=$(field "$p" x); y=$(field "$p" y); z=$(field "$p" z)
	[ -n "$x" ] && [ -n "$y" ] && [ -n "$z" ] || verdict VOID "no place for the cache: $p"
	say "set by command: both players $AWAY units south of the cache"
	place host "$x" "$(awk -v y="$y" -v a="$AWAY" 'BEGIN { print y - a }')" "$(awk -v z="$z" 'BEGIN { print z + 200 }')" 0 || verdict VOID "the host didn't get there"
	place vm "$(awk -v x="$x" 'BEGIN { print x + 200 }')" "$(awk -v y="$y" -v a="$AWAY" 'BEGIN { print y - a }')" "$(awk -v z="$z" 'BEGIN { print z + 200 }')" 0 || verdict VOID "the friend didn't get there"
	sleep 10
	done_in host 11 && verdict VOID "the assault began before anybody walked"
	../travelto.sh vm "$c" 1500 400 > "$REPRO_OUT/walk-vm.txt" 2>&1 & vmwalk=$!
	../travelto.sh host "$c" 900 400; say "the host's walk ended: exit $?"
	wait $vmwalk; say "the friend's: $(tail -1 "$REPRO_OUT/walk-vm.txt")"
	wait_for 60 done_in host 11 || verdict VOID "the host came to the cache and its game never began the assault"
	wait_for 45 done_in vm 11 || verdict YES "the assault began in the host's game and not in the friend's within 45 s"
	sleep 3
	same_enemies "at the assault"
	say "the friend's variable: $(dc vm "scriptvars $QUEST DLC04:DLC04_RQ_QuestScript EnemyCrimeFaction")"
	rsince vm run | grep -E 'stage 11 ran with enemy faction' && verdict YES "the friend's 11 ran with its own roll"
	verdict NO "the assault began in both games" ;;
fight)
	read -r c t < "$KEEP/cache.txt" || verdict VOID "no job from the step before"
	left() { ! dc "$1" 'enemies 4000' | grep -q 'combat=true'; }
	wait_for 20 left host || verdict VOID "enemies still fight the host"
	if ! done_in host 100; then
		for i in 1 2 3; do
			rwalk host "$c" 110 >/dev/null; dc host "activate $c" >/dev/null   # the host PC may be locked: no real key reaches it
			wait_for 5 menu_open host ContainerMenu && break
		done
		menu_open host ContainerMenu || verdict VOID "the host couldn't open the cache"
		sleep 1.5; dc host 'pad button x 120' >/dev/null; sleep 2   # take all
		for i in 1 2 3; do menu_open host ContainerMenu || break; dc host 'pad button b 120' >/dev/null; sleep 1.5; done
	fi
	wait_for 30 done_in host 100 || verdict VOID "the host's game doesn't call the job done (100)"
	wait_for 30 done_in vm 100 || verdict YES "the job is done in the host's game and not in the friend's"
	verdict NO "the job is done in both games" ;;
turnin)
	say "set by command: the host beside the giver, $GIVER"
	h0=$(dc host 'count 14 F'); v0=$(dc vm 'count 14 F')
	dc host "console player.moveto $GIVER" >/dev/null; sleep 5; wait_ingame host 60 || verdict VOID "the host didn't come back into the game"
	rwalk host "$GIVER" 130 >/dev/null
	menu_open host DialogueMenu || dc host "activate $GIVER" >/dev/null   # they may speak first
	wait_for 150 done_in host 150 || verdict VOID "the giver didn't pay the host (150)"
	wait_for 30 done_in vm 150 || verdict YES "the host is paid and the friend isn't"
	say "caps: host $h0 -> $(dc host 'count 14 F'); friend $v0 -> $(dc vm 'count 14 F')"
	wait_for 90 stopped host || verdict VOID "the host's job goes on after its reward: its last scene never ended"
	wait_for 30 stopped vm || verdict YES "the job is over in the host's game and goes on in the friend's"
	same_enemies "after the job"
	verdict NO "paid and over in both games" ;;
next)
	start_run
	same_enemies "at the next job"
	verdict NO "the next run is shared too" ;;
*) sed -n '2,14p' "$0"; exit 2 ;;
esac
