#!/bin/bash
# office-trips.sh [trips]: the friend's game started anew each time, then into the session and by console (coc) into Valentine's office,
# the trip in which a dialogue line came out as a cell (Fallout4.exe+693B0E). The host's game stays up. Run it from a plan whose first
# step has the session share the quests of other plugins. Set-up by console, said so; nothing is saved.
# REPRO: YES when the friend's game crashed on a trip, NO when every trip ended in the office, VOID when a trip could not be made twice.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. ../rigops.sh
. ../crashlib.sh
N=${1:-20}; run_cap $((N * 420 + 300)); need_session
vm_logs() { crash_list_vm | awk '$1 != "ok" {print $1}' | sort; }
before=$(vm_logs); done_=0; bad=0
for n in $(seq 1 "$N"); do
	t0=$SECONDS
	if ! { _restart_one vm && _load vm SanctuaryExt && ops_vm_join; } >> "$REPRO_OUT/trips.txt" 2>&1; then
		new=$(comm -13 <(echo "$before") <(vm_logs))
		[ -n "$new" ] && { say "trip $n: a crash before the trip: $new"; echo "REPRO: YES"; exit 1; }
		bad=$((bad + 1)); say "trip $n: the friend's game could not be started and joined"; [ $bad -ge 2 ] && { echo "REPRO: VOID"; exit 2; }; continue
	fi
	sleep $((5 + n * 3 % 40))   # the crash came 2 to 5 minutes after a start: not the same moment each time
	at=$((SECONDS - t0)); dc vm "console coc DmndValentines01" >/dev/null
	wait_for 90 eval 'dc vm status | grep -q "cell=00001E47"'; got=$?
	sleep 5; new=$(comm -13 <(echo "$before") <(vm_logs))
	[ -n "$new" ] && { say "trip $n: CRASH $new (the trip $at s after the restart began)"; echo "REPRO: YES"; exit 1; }
	[ $got = 0 ] && { done_=$((done_ + 1)); say "trip $n: in the office (the trip $at s after the restart began)"; } || { bad=$((bad + 1)); say "trip $n: not in the office after 90 s, no crash"; [ $bad -ge 2 ] && { echo "REPRO: VOID"; exit 2; }; }
done
say "$done_ of $N trips ended in the office, no crash"; [ $done_ -ge $((N - 1)) ] && { echo "REPRO: NO"; exit 0; }; echo "REPRO: VOID"; exit 2
