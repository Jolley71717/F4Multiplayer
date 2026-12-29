#!/bin/bash
# form-type-race.sh [starts]: the game's signature-to-form-type lookup from two threads (dev `formtype race`), in the friend's game, at the
# main menu of a game just started: with the fix off wrong answers are expected, with it on none. That game is quit right after, with
# nothing saved. Then <starts> starts of the game timed: to the main menu, and the first load (coc) from there. A build without the
# command (0.35.0-rc1) gives the times alone.
# REPRO: NO when off gave wrong answers and on gave none (or a build without the command was timed), YES when on gave any, VOID else.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. ../rigops.sh
N=${1:-3}; run_cap $((N * 400 + 900)); need_session
menu() { wait_for 90 eval 'dc vm menus | grep -qE "open=(none|MainMenu)"'; }   # the menu opens before the plugin watches the menus, so the list is empty there
ms() { date +%s%3N; }
R=none; REPRO_YES_EXIT=1
_restart_one vm >> "$REPRO_OUT/starts.txt" 2>&1 && menu || verdict VOID "the friend's game did not reach its main menu"
sleep 15; f=$(dc vm formtype); say "formtype: $f"
if grep -q 'the fix is on' <<<"$f"; then
	t=$(ms); off=$(dc vm 'formtype race off'); say "race off: $off ($(( $(ms) - t )) ms)"
	grep -qE '(: |, )[1-9][0-9]* wrong' <<<"$off" || { off=$(dc vm 'formtype race off 20'); say "race off 20: $off"; }
	for i in 1 2; do t=$(ms); on=$(dc vm 'formtype race on 20'); say "race on 20: $on ($(( $(ms) - t )) ms)"; grep -q 'fix on: 0 wrong of 20 million INFO lookups, 0 wrong' <<<"$on" || R=wrong; done
	grep -qE '(: |, )[1-9][0-9]* wrong' <<<"$off" && [ $R = none ] && R=proven
	say "after: $(dc vm formtype)"
elif grep -q 'the fix is not in' <<<"$f"; then R=notin
else R=timed; fi
for i in $(seq 1 "$N"); do
	vmssh 'Stop-Process -Name Fallout4 -Force -ErrorAction SilentlyContinue' >/dev/null; sleep 4; t=$(ms)
	_restart_one vm >> "$REPRO_OUT/starts.txt" 2>&1; menu; a=$(( $(ms) - t )); sleep 10
	t=$(ms); dc vm "console coc SanctuaryExt" >/dev/null; wait_for 120 eval 'dc vm status | grep -q "worldspace=0000003C"' || say "start $i: not in Sanctuary after 120 s"
	say "start $i: main menu after $a ms, first load $(( $(ms) - t )) ms"
done
{ _load vm SanctuaryExt && ops_vm_join; } >> "$REPRO_OUT/starts.txt" 2>&1
case $R in proven) verdict NO "off gave wrong answers, on none";; timed) verdict NO "a build without the command, timed";; wrong) verdict YES "wrong answers with the fix on";; *) verdict VOID "not shown: $R";; esac
