#!/bin/bash
# shared-kill-move.sh [vm|host] [idle]: a kill move with a chance among its own conditions, begun in one game, is played in the
# friend's game too, without that chance being rolled a second time (PR #1223).
#
# The runner's game (the VM's unless said) starts a Deathclaw's move 0012B414 on a raider by the dev channel (`pairidle ...
# untested`): both of its own NPCs, copies in the friend's game. Before the fix the friend's game asked the conditions again and
# could refuse the move, so its player saw the raider just fall.
# Set-up, said where it happens: the two made in front of the runner (dev spawn), told not to fight (console), both players in god mode.
# REPRO: NO   the friend's game played it (the engine said true), the pair began there, and the raider is dead in the runner's game (exit 0).
#        YES  begun in the runner's game but refused, not begun or not even received in the friend's (exit 1).
#        VOID it did not begin in the runner's game, or the two were no copies in the friend's (exit 2).
# One pass can't show that the old code refused it by chance; that no condition is asked is the unit test's part.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
T=${1:-vm}; IDLE=${2:-0012B414}
{ [ "$T" = host ] || [ "$T" = vm ]; } || verdict VOID "usage: shared-kill-move.sh [vm|host] [idle]"
F=$(other_game "$T"); CLAW=${CLAW:-0001DB4C}; RAIDER=${RAIDER:-001AE38D}
REPRO_YES_EXIT=1
run_cap 240
need_session
D=""; R=""
cleanup() { [ -n "$D" ] && dc "$T" "remove $D" >/dev/null; [ -n "$R" ] && dc "$T" "remove $R" >/dev/null; }
on_end cleanup
for g in host vm; do dc "$g" 'god on' >/dev/null; dc "$g" 'draw off' >/dev/null; done
say "the idle: $(dc "$T" "idles pa_KillMoveDeathclaw" | tr ';' '\n' | grep -E "^ *$IDLE" | cut -c1-200)"
rmark "$T" move; rmark "$F" move
D=$(field "$(dc "$T" "spawn $CLAW 350")" ref); R=$(field "$(dc "$T" "spawn $RAIDER 250")" ref)
[ -n "$D" ] && [ -n "$R" ] || verdict VOID "the Deathclaw or the raider could not be made"
for r in $D $R; do dc "$T" "console $r.setav aggression 0" >/dev/null; dc "$T" "console $r.stopcombat" >/dev/null; done
say "set-up: Deathclaw $D and raider $R made in front of $T's player, told not to fight; 4 s for the copies in $F's game"
sleep 4
[ "$(field "$(dc "$T" "flags $R")" dead)" = false ] || verdict VOID "the raider died before the move"
say "$T: $(dc "$T" "pairidle $D $IDLE $R untested" | cut -c1-200)"
begun() { rsince "$T" move | grep -E 'SyncAnimProbe: a paired animation started' | grep -qE "$D .*$R .*$IDLE"; }
wait_for 4 begun || verdict VOID "the move did not begin in $T's game: $(dc "$T" syncanims | cut -c1-240)"
sleep 10
rsince "$T" move > "$REPRO_OUT/move-$T.log"; rsince "$F" move > "$REPRO_OUT/move-$F.log"
grep -E 'KillMoveSync: a kill move of ours' "$REPRO_OUT/move-$T.log" | head -2 | while read -r l; do say "$T: ${l:0:260}"; done
grep -E 'KillMoveSync|SyncAnimProbe: a paired' "$REPRO_OUT/move-$F.log" | head -6 | while read -r l; do say "$F: ${l:0:330}"; done
say "the raider in $T's game: $(dc "$T" "flags $R" | grep -oE 'lifeState=[0-9]+|dead=[a-z]+' | paste -sd' ' -)"
P=$(grep -E "KillMoveSync: player [0-9]+'s kill move played here.*idle $IDLE" "$REPRO_OUT/move-$F.log" | head -1)
if [ -z "$P" ]; then
	N=$(grep -E "KillMoveSync: player [0-9]+'s kill move .*(isn't played here|taken as its replay)" "$REPRO_OUT/move-$F.log" | head -1)
	grep -qE "KillMoveSync: a kill move of ours" "$REPRO_OUT/move-$T.log" && verdict YES "$F's game did not play the move: ${N:-no word of it in its log}"
	verdict VOID "$T's game did not share the move"
fi
grep -q 'the engine said true' <<<"$P" || verdict YES "$F's engine refused the move: ${P:0:300}"
grep -E 'SyncAnimProbe: a paired animation started' "$REPRO_OUT/move-$F.log" | grep -q "$IDLE" || verdict YES "$F's engine said true, but no pair began there"
[ "$(field "$(dc "$T" "flags $R")" dead)" = true ] || verdict YES "played in both games, but the raider is not dead in $T's"
verdict NO "begun in $T's game, played in $F's (the engine said true, the pair began), the raider dead"
