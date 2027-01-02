#!/bin/bash
# friend-failed-quest.sh: a mission fails in a session and the host goes back to before it. The friend's running game keeps the failure
# and is offered the friend's own save from before it.
#   1. Nuka-Cola Needs (FFDiamondCity08) runs in both games. The host saves (S1), then the friend (S2).
#   2. The friend gets a 10mm pistol (ITEM), and the mission fails by its own stage (500: FailAllObjectives, Stop) in both games.
#   3. The host loads S1 and takes the session back to it (real keys). The friend comes back in by themselves.
#   4. The box comes up in the friend's game and names the mission. Its second button (Down, Enter: real keys) loads S2.
#   5. The friend is in the session again with what S2 holds: the mission runs, and every stack the friend carries is the save's.
# Console, said so: the quest started, its stages, both saves, the host's first load and ITEM.
# S1 stays in the host's Saves folder and S2 in the VM's, for their owner to remove.
# REPRO: YES when no box comes, it doesn't load, or the friend's game isn't the save's; NO when all is right; VOID without the scene.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. ./back-lib.sh
REPRO_YES_EXIT=1
S1=f4mpback4; S2=f4mpfriendback; KEEP=friend-failed-quest; QUEST=000502AC; FAIL=500; ITEM=00004822
run_cap 1200
done_in() { dc "$1" "stages $QUEST" | grep -oE "done\([0-9]+\)=[0-9,]*" | cut -d= -f2 | tr ',' '\n' | grep -qx "$2"; }
undone_in() { local s; s=$(dc "$1" "stages $QUEST"); grep -q "done(" <<<"$s" && ! done_in "$1" "$2"; }
in_session() { dc vm "net status" | grep -q "status=joined"; }
carries() { dc vm "contents 00000014" | tr -d "\r" | cut -d: -f2- | tr " " "\n" | grep -E "^[0-9A-F]{8}x[0-9]+$" | sort | paste -sd" " -; }   # every stack: the first 60
friend_asked() { [ "$(field "$(dc vm 'net back')" friendShown)" = true ]; }

need_session
dc host "console startquest $QUEST" >/dev/null; sleep 2; dc host "console setstage $QUEST 10" >/dev/null
wait_for 20 done_in host 10 || verdict VOID "the mission did not start: $(dc host "stages $QUEST" | cut -c1-200)"
wait_for 40 done_in vm 10 || verdict VOID "the friend's game did not take the mission: $(dc vm "stages $QUEST" | cut -c1-160)"
host_saves $S1 || verdict VOID "no copy of the session came with the host's save"
BEFORE=$(carries)
[ -n "$BEFORE" ] || verdict VOID "the friend's things can't be listed: $(dc vm "contents 00000014" | cut -c1-160)"
rmark vm save; dc vm "console save $S2" >/dev/null; sleep 8; wait_ingame vm 30 || verdict VOID "the friend never came back from the save"
say "the friend saved $S2 carrying $BEFORE"
sleep 12   # a save just before the failure doesn't count (WentBack::JUST_BEFORE)
dc vm "console player.additem $ITEM 1" >/dev/null; sleep 2
AFTER=$(carries); [ "$AFTER" != "$BEFORE" ] || verdict VOID "the friend did not get the pistol: $AFTER"
dc host "console setstage $QUEST $FAIL" >/dev/null
wait_for 20 done_in host $FAIL || verdict VOID "the mission did not fail: $(dc host "stages $QUEST" | cut -c1-200)"
wait_for 40 done_in vm $FAIL || verdict VOID "the friend's game did not take the failure: $(dc vm "stages $QUEST" | cut -c1-160)"
say "failed in both games; the friend now carries $AFTER"

# The engine's own box before a load ("Creations are currently loaded"); any other stays.
engine_box() {   # engine_box <who> <ours>: not while our own question is up
	menu_open "$1" MessageBoxMenu || return 0
	local box; box=$(rmsgbox "$1")
	if grep -qiE "currently loaded|not present" <<<"$box"; then "$2" || rkey "$1" $VK_ENTER; fi
}
hosts || verdict VOID "the host does not host"
rmark host back; rmark vm back; dc host focus >/dev/null; dc host "console load $S1" >/dev/null
ASKED=""
for _ in $(seq 1 60); do
	sleep 2; asking && { ASKED=1; break; }
	engine_box host asking
done
[ -n "$ASKED" ] || verdict VOID "no question came after the host's load: $(dc host 'net back')"
rkey host $VK_DOWN; sleep 0.5; rkey host $VK_ENTER
sleep 2
again() { engine_box host asking; rsince host back | grep -q "the save to go back to is loaded: hosting stops and starts again" && hosts && dc host status | grep -q 'ingame=true'; }
wait_for 120 again || verdict VOID "the host is stuck: $(dc host 'net back'); $(dc host 'net status' | cut -c1-200)"
undone_in host $FAIL || verdict VOID "the mission is still failed for the host"
wait_for 120 in_session || verdict YES "the friend did not come back by themselves: $(dc vm 'net status' | cut -c1-200)"

wait_for 60 friend_asked || verdict YES "the friend is not asked: $(dc vm 'net back'); $(rsince vm back | grep -E 'failed quests|went back' | tail -2 | cut -c1-250)"
BOX=$(rmsgbox vm); say "the friend's box: $(cut -c1-500 <<<"$BOX")"
is "the box names the mission" "$(grep -q 'Nuka-Cola Needs' <<<"$BOX" && echo yes || echo no)" yes
is "the friend's game still has the failure behind it" "$(done_in vm $FAIL && echo yes || echo no)" yes
is "the session hasn't got it back" "$(undone_in host $FAIL && echo yes || echo no)" yes
rmark vm load; dc vm focus >/dev/null; rkey vm $VK_DOWN; sleep 0.5; rkey vm $VK_ENTER
sleep 2
loaded() { engine_box vm friend_asked; rsince vm load | grep -q "save loaded; asking for the session's changes" && in_session && dc vm status | grep -q 'ingame=true'; }
wait_for 120 loaded || verdict YES "the friend's save did not load: $(rsince vm load | grep -E 'Session: ' | tail -3 | cut -c1-200)"
sleep 15
is "the friend carries what the save holds" "$(carries)" "$BEFORE"
is "the mission hasn't failed in the friend's game" "$(undone_in vm $FAIL && echo yes || echo no)" yes
is "it runs there, its 10 done" "$(done_in vm 10 && echo yes || echo no)" yes
is "nor in the host's" "$(undone_in host $FAIL && echo yes || echo no)" yes
say "left for their owner to remove: $S1 in the host's Saves folder and $S2 in the VM's (.fos and .f4se)"
finish all "the friend was asked, loaded their own save and plays on with the host"
