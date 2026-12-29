#!/bin/bash
# water-job.sh: the percent of a settlement's water job is the same in both games while the host builds the water.
#
# CLAIM    After each water pump the host builds, the friend reads the host's whole percent, and both read 100 once it is met.
# SCENE    The Minutemen's water job (00161D1D, start stage 120, done stage 200) runs at the Red Rocket in both games, each
#          with a target of its own (the plan sets it up). The host builds pumps from workshop mode's own menu, with the keys (on a
#          locked PC the pad stands in for them).
# HAPPENED The host's own script counts each pump: its percent goes up by the pump, and its own game sets the done stage.
# In between, after the first pump, the friend saves with an own percent of 0: the plan's last step loads that save.
# REPRO: NO as claimed (exit 0). YES the percents differ (exit 1). VOID a step could not be done (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 1200; need_session
B=00054BAE; Q=00161D1D; PUMP=${PUMP:-000DB83B}; SAVE=${SAVE:-F4MPRigGoals}; MAX=${MAX:-6}
goal() { dc "$1" goals | tr ';' '\n' | grep -E "^ ?$Q " | grep 'started=true' | grep -E "$ROW" | head -1; }
pct() { local p; p=$(field "$(goal "$1")" percent); echo "${p%%.*}"; }
job_done() { dc "$1" "stages $Q" | grep -qE 'done\([0-9]+\)=([0-9]+,)*200(,| |$)'; }
ROW='rating=[0-9]+'
# The water row: the one whose start stage (120) is done. Which rating it asks for is read from the host's game, where only that row is started.
ROW="rating=$(field "$(goal host)" rating) "
[ "$ROW" != "rating= " ] || verdict VOID "the host's game has no started job: $(dc host goals | tr ';' '\n' | grep "$Q" | head -2 | tr '\n' '|')"
say "at the start: host:$(goal host) | friend:$(goal vm)"
_same() { local h v; h=$(pct host); v=$(pct vm); [ -n "$h" ] && [ "$h" = "$v" ] && [ "$h" -gt "$1" ]; }
BUILT=""
back() { ws_leave host; dc host "pad unplug" >/dev/null; }
on_end back
_ws_in host || ws_enter_real host $B || { dc host "pad button back 1800" >/dev/null; wait_for 8 _ws_in host; } || verdict VOID "neither the host's E ($ENTER_SAID) nor the pad's Back opened workshop mode"
dc host "pad stick l 0 0 300" >/dev/null; sleep 1.5   # the first press of a pad is lost
WS_NAV="not tried"
SPOTS=("-69600 81500" "-69200 81200" "-70000 81400" "-70400 81200" "-69000 80800" "-69900 80900")   # open ground by the station
LAST=-1; n=0
for spot in "${SPOTS[@]}"; do
	[ $n -lt "$MAX" ] || break
	job_done host && break
	# shellcheck disable=SC2086
	rwalk host $spot 80
	open=0; for _ in 1 2 3; do ws_top host && ws_nav host RESOURCES WATER && { open=1; break; }; say "the menu: $WS_NAV, once more"; done
	[ $open = 1 ] || verdict VOID "the menu path: $WS_NAV"
	for _ in $(seq 1 12); do [ "$(field "$(ws_state host)" heldBase)" = "$PUMP" ] && break; rkey host $VK_RIGHT; sleep 0.7; done
	g=$(field "$(ws_state host)" held)
	[ "$(field "$(ws_state host)" heldBase)" = "$PUMP" ] || verdict VOID "no pump $PUMP there (at '$(ws_path host)'; $(ws_state host | cut -c1-200))"
	ws_green host || { say "never green at $spot ($(ws_state host | grep -oE 'canPlace=[a-z]+ placeStatus=[0-9]+'))"; continue; }
	rkey host $VK_ENTER; sleep 2
	[ "$(field "$(ws_state host)" held)" != "$g" ] && [ "$(field "$(dc host "refinfo $g")" deleted)" = false ] || { say "Enter put nothing down at $spot"; continue; }
	n=$((n + 1)); BUILT="$BUILT $g"
	# the last pump may meet the job: both games then read 100 by the done stage
	if wait_for 25 _same "$LAST"; then LAST=$(pct host); say "pump $n ($g): both games read $LAST%"
	else verdict YES "after pump $n the percents are not the same above $LAST: host:$(goal host) | friend:$(goal vm)"; fi
	say "  host:$(goal host) | friend:$(goal vm)"
	if [ $n = 1 ]; then
		[ "$LAST" -lt 100 ] || verdict VOID "one pump met the whole job: nothing in between was seen"
		own=$(field "$(goal vm)" ownPercent); [ "${own%%.*}" = 0 ] || verdict VOID "the friend's own percent is $own, not the 0 the plan looks for in the save"
		dc vm "console save $SAVE" >/dev/null; sleep 6
		say "the friend saved with its own percent at $own, shown $(field "$(goal vm)" percent)"
		wait_for 15 _same 0 || verdict YES "after the friend's save the percents differ: host:$(goal host) | friend:$(goal vm)"
	fi
done
[ $n -ge 2 ] || verdict VOID "only $n pump(s) stood"
wait_for 20 job_done host || verdict VOID "the job was not met after $n pumps: host:$(goal host)"
wait_for 20 job_done vm || verdict YES "the host's job is met, the friend's has no stage 200"
_all() { [ "$(pct host)" = 100 ] && [ "$(pct vm)" = 100 ]; }
wait_for 20 _all || verdict YES "met, but not 100 in both: host:$(goal host) | friend:$(goal vm)"
verdict NO "the same percent after each of $n pumps, and 100 in both at stage 200"
