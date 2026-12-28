#!/bin/bash
# back-locks.sh play | check | door | first | last: the shared session goes back to an earlier save of the host's while the friend's game stays up
# (docs/DESIGN.md "Going back to an earlier save"). The locks opened since are on again for the friend, the dead stand up, and the
# friend is told once when their running game can't follow.
#   play   Set-up by console, said so: two containers locked in both games (LATER, SOONER). The friend uses SOONER and it is unlocked;
#          the host saves (S1). The friend uses LATER and a door that is locked in both games (DOOR), and both are unlocked; an NPC of the
#          place is killed; the host picks a thing up. The host stops hosting, loads S1, hosts and goes back. (The friend's use is the
#          game's own activate, the unlocking the console's: the mod sees both as it sees a picked lock.)
#   check  With the friend in again, their game never loaded: LATER is locked, SOONER open, DOOR as it was (they stand in its cell), the
#          NPC stands up, the line came once.
#   door   The friend leaves the place and comes back: DOOR is locked.
#   first  The friend quick saves (the VM's own save) and unlocks LATER again, the host picks another thing up and goes back to S1
#          again; the friend's game loads its save before it joins. Then the plan's rejoin.
#   last   LATER is locked as in the friend's save, and no line came.
# The host's save is a console save under session-back.sh's first name (S1), one of the two the owner of the host's Saves folder allows
# there: none of the host player's is written over. Each run of either script writes it afresh. It stays there and is named at the end.
# REPRO: YES when something isn't as above; NO when all is; VOID when the scene couldn't be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. ./back-lib.sh
REPRO_YES_EXIT=1
S1=f4mpback1; STATE=$CHECKS/back-locks.state; KEEP=back-locks
CELL=${CELL:-SuperDuperMart01}; AWAY=${AWAY:-RedRocketExt}
LINE='Session: the session went back with a save of the host'
run_cap 1200
locked() { field "$(dc "$1" "refinfo $2")" locked; }
is_locked() { [ "$(locked "$1" "$2")" = yes ]; }
is_open() { case $(locked "$1" "$2") in no | -) return 0 ;; *) return 1 ;; esac; }   # - : it never had a lock
plugin_refs() { dc "$1" "refs $2 $3" | tr ';' '\n' | grep -oE '^ *[0-9A-F]{8}' | tr -d ' ' | grep -v '^FF'; }
god_on() { dc "$1" status | grep -q "god=true" || { on_end dc "$1" "console tgm"; dc "$1" "console tgm" >/dev/null; }; }   # off again at the end
dead() { dc "$1" "actors 20000" | tr ';' '\n' | grep "$2" | grep -oE 'dead=[a-z]+' | cut -d= -f2; }
stands() { [ "$(dead vm "$1")" = false ]; }
lines() { rlog vm | grep -c "$LINE"; }
# friend_opens <ref>: the friend uses it, and its lock goes: both games have it unlocked
friend_opens() {
	dc vm "console player.moveto $1 0 -60 0" >/dev/null; sleep 2   # an unlock is told only from beside it
	dc vm focus >/dev/null; dc vm "console $1.activate player" >/dev/null; sleep 2.5
	menu_open vm LockpickingMenu && { rkey vm $VK_TAB; sleep 1.5; }
	dc vm "console $1.unlock" >/dev/null
	wait_for 10 is_open host "$1" && is_open vm "$1"
}
# host_takes: the host picks up the nearest loose thing of the place; the friend's game loses it too
host_takes() {
	local r i
	for r in $(plugin_refs host 35 3000 | head -12); do
		[ "$(field "$(dc vm "refinfo $r")" disabled)" = false ] || continue
		dc host "console $r.activate player" >/dev/null
		for i in 1 2 3 4 5; do sleep 1; dc vm "refs 35 3000" | grep -q "$r" || { say "the host picked $r up"; return 0; }; done
	done
	return 1
}
case "$1" in
play)
	need_session; rm -f "$STATE"
	say "set-up: both games to $CELL by console coc"; enter_both "$CELL" 16; god_on host; god_on vm
	LATER=""; SOONER=""; DOOR=""
	for r in $(plugin_refs host 31 3000); do
		is_open host "$r" && is_open vm "$r" || continue
		for w in host vm; do dc $w "console $r.lock 25" >/dev/null; done; sleep 1
		is_locked host "$r" && is_locked vm "$r" || continue
		if [ -z "$LATER" ]; then LATER=$r; else SOONER=$r; break; fi
	done
	[ -n "$SOONER" ] || verdict VOID "no two containers of $CELL could be locked in both games"
	for r in $(plugin_refs vm 32 8000); do is_locked host "$r" && is_locked vm "$r" && { DOOR=$r; break; }; done
	say "set-up by console: containers $LATER and $SOONER locked in both games; a locked door of the place: ${DOOR:-none}"
	friend_opens "$SOONER" || verdict VOID "the friend's unlocking of $SOONER was not shared"
	host_saves $S1 || verdict VOID "no copy of the session came with the host's save"
	friend_opens "$LATER" || verdict VOID "the friend's unlocking of $LATER was not shared"
	if [ -n "$DOOR" ] && ! friend_opens "$DOOR"; then say "NOT PLAYED: the door $DOOR (its unlocking was not shared)"; DOOR=""; fi
	NPC=$(dc host "actors 4000" | grep -oE "[0-9A-F]{8} '[^']*' dead=false" | cut -c1-8 | grep -vE '^(FF|00000014)' | head -1)
	if [ -n "$NPC" ]; then
		for w in host vm; do dc $w "console $NPC.kill" >/dev/null; done; sleep 5
		[ "$(dead host "$NPC") $(dead vm "$NPC")" = "true true" ] || { say "NOT PLAYED: the NPC $NPC did not die in both games"; NPC=""; }
	else say "NOT PLAYED: no NPC of the place near the host"; fi
	host_takes || verdict VOID "nothing the host picked up was shared: no reason for the line"
	declare -p LATER SOONER DOOR NPC | sed 's/^declare -- //' > "$STATE"; lines > "$STATE.lines"
	goes_back play ;;
check)
	need_session; [ -s "$STATE" ] || verdict VOID "play did not get through"
	. "$STATE"; wait_for 20 is_locked vm "$LATER"; sleep 12
	is "the friend's $LATER, unlocked after the save, is locked" "$(is_locked vm "$LATER" && echo yes || echo no)" yes
	is "the friend's $SOONER, unlocked before the save, is open" "$(is_open vm "$SOONER" && echo yes || echo no)" yes
	is "the host's $LATER is locked" "$(is_locked host "$LATER" && echo yes || echo no)" yes
	is "the host's $SOONER is open" "$(is_open host "$SOONER" && echo yes || echo no)" yes
	[ -n "$DOOR" ] && is "the friend's door $DOOR is left while they are in its cell" "$(is_open vm "$DOOR" && echo yes || echo no)" yes
	is "times the friend was told" "$(($(lines) - $(cat "$STATE.lines")))" 1
	say "on the friend's screen: $(rhud vm | cut -c1-200)"
	if [ -n "$NPC" ]; then
		wait_for 90 stands "$NPC"; is "the host's $NPC is dead" "$(dead host "$NPC")" false; is "the friend's $NPC is dead" "$(dead vm "$NPC")" false
	fi
	finish check "the lock opened since is on, the earlier one open, the dead stand" ;;
door)
	need_session; . "$STATE" || verdict VOID "play did not get through"
	[ -n "$DOOR" ] || verdict VOID "no locked door was played"
	dc vm "console coc $AWAY" >/dev/null; sleep 16; wait_ingame vm 30; sleep 12
	dc vm "console coc $CELL" >/dev/null; sleep 16; wait_ingame vm 30
	wait_for 15 is_locked vm "$DOOR"
	is "the friend's door $DOOR is locked as they come back" "$(is_locked vm "$DOOR" && echo yes || echo no)" yes
	finish door "the door is locked once the friend came in again" ;;
first)
	need_session; . "$STATE" || verdict VOID "play did not get through"
	rquicksave vm || verdict VOID "the friend's quick save was not written"
	friend_opens "$LATER" || verdict VOID "the friend's second unlocking of $LATER was not shared"
	host_takes || verdict VOID "nothing the host picked up was shared: no reason for the line"
	lines > "$STATE.lines"; stops_hosting || verdict VOID "the host's Stop hosting did not stop it"
	rquickload vm || verdict VOID "the friend's quick load did not begin"
	goes_back first ;;
last)
	need_session; . "$STATE" || verdict VOID "play did not get through"
	sleep 15
	is "the friend's $LATER is locked" "$(is_locked vm "$LATER" && echo yes || echo no)" yes
	is "times the friend was told after loading first" "$(($(lines) - $(cat "$STATE.lines")))" 0
	say "left in the host's Saves folder, for its owner to remove: $S1 (.fos and .f4se)"
	finish last "a friend who loaded first is told nothing" ;;
*) echo "back-locks.sh play | check | door | first | last"; exit 2 ;;
esac
