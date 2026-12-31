#!/bin/bash
# mission-back.sh: a mission fails in a session, and the host loads the save from before it without stopping hosting. Reported: it
# stays failed however far back they load.
#   1. Nuka-Cola Needs (FFDiamondCity08) runs in both games and the host saves (S1).
#   2. It fails by its own stage (500: FailAllObjectives, Stop), in the host's game, and the friend's game has the failure too.
#   3. The host loads S1 by the game, hosting all the while: the question must come up, and its second button (Down, Enter: real
#      keys) goes back. The save loads once more and hosting starts again with nobody pressing anything.
#   4. The friend is in again by themselves, and WATCH s later the mission still hasn't failed in the host's game: the friend's own
#      game remembers the failure and must not bring it back.
# Console, said so: the quest started, its stages, the save and the first load.
# S1 stays in the host's Saves folder for its owner to remove (backup.sh check says it as new).
# REPRO: YES when the mission is still failed, the host is stuck or the friend stays out; NO when all is right; VOID without the scene.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. ./back-lib.sh
REPRO_YES_EXIT=1
S1=f4mpback3; KEEP=mission-back; QUEST=000502AC; FAIL=500; WATCH=${WATCH:-60}
run_cap 900
done_in() { dc "$1" "stages $QUEST" | grep -oE "done\([0-9]+\)=[0-9,]*" | cut -d= -f2 | tr ',' '\n' | grep -qx "$2"; }
undone_in() { local s; s=$(dc "$1" "stages $QUEST"); grep -q "done(" <<<"$s" && ! done_in "$1" "$2"; }
in_session() { dc vm "net status" | grep -q "status=joined"; }

need_session
dc host "console startquest $QUEST" >/dev/null; sleep 2; dc host "console setstage $QUEST 10" >/dev/null
wait_for 20 done_in host 10 || verdict VOID "the mission did not start: $(dc host "stages $QUEST" | cut -c1-200)"
wait_for 40 done_in vm 10 || say "note: the friend's game has no 10 of it: $(dc vm "stages $QUEST" | cut -c1-160)"
undone_in host $FAIL || verdict VOID "it had failed before"
host_saves $S1 || verdict VOID "no copy of the session came with the host's save"
dc host "console setstage $QUEST $FAIL" >/dev/null
wait_for 20 done_in host $FAIL || verdict VOID "the mission did not fail: $(dc host "stages $QUEST" | cut -c1-200)"
wait_for 40 done_in vm $FAIL || say "note: the friend's game did not take the failure: $(dc vm "stages $QUEST" | cut -c1-160)"
say "failed: host $(dc host "stages $QUEST" | cut -c1-120); vm $(dc vm "stages $QUEST" | cut -c1-120)"

# The engine's own box before a load is answered; any other stays, as another may lead to the sign-in screen.
engine_box() {
	menu_open host MessageBoxMenu || return 0
	local box; box=$(rmsgbox host)
	if grep -qiE "currently loaded|not present" <<<"$box"; then asking || rkey host $VK_ENTER; else say "note: a box is up, not answered: $(cut -c1-160 <<<"$box")"; fi
}
hosts || verdict VOID "the host does not host"
rmark host back; rmark vm back; dc host focus >/dev/null; dc host "console load $S1" >/dev/null
ASKED=""
for _ in $(seq 1 60); do
	sleep 2; asking && { ASKED=1; break; }
	engine_box
done
[ -n "$ASKED" ] || verdict YES "no question came after the load: $(dc host 'net back')"
hosts || verdict YES "hosting stopped behind the question"
say "the question: $(rmsgbox host | cut -c1-400)"
rkey host $VK_DOWN; sleep 0.5; rkey host $VK_ENTER
sleep 2   # the question's own box goes before the load's is looked for
again() { engine_box; rsince host back | grep -q "the save to go back to is loaded: hosting stops and starts again" && hosts && dc host status | grep -q 'ingame=true'; }
wait_for 120 again || verdict YES "the host is stuck: $(dc host 'net back'); $(dc host 'net status' | cut -c1-200)"
rsince host back | grep -E "Session: .*(going back|back at|carries on|earlier|set aside)" | cut -c1-300 | while read -r l; do say "  host: $l"; done
rsince host back | grep -q "the session is back at the save's copy" || verdict YES "hosting started again without going back"
undone_in host $FAIL || verdict YES "the mission is still failed right after going back"
wait_for 120 in_session || verdict YES "the friend did not come back by themselves: $(dc vm 'net status' | cut -c1-200)"
say "the friend is in again; watching $WATCH s"
sleep "$WATCH"
is "the mission hasn't failed in the host's game" "$(undone_in host $FAIL && echo yes || echo no)" yes
is "it still runs there, its 10 done" "$(done_in host 10 && echo yes || echo no)" yes
is "the friend stays in the session" "$(in_session && echo yes || echo no)" yes
say "the friend's own game: $(dc vm "stages $QUEST" | cut -c1-160)"
say "left in the host's Saves folder, for its owner to remove: $S1 (.fos and .f4se)"
finish all "the mission runs again for the host, and the friend came back by themselves"
