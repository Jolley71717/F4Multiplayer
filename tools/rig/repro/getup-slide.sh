#!/bin/bash
# getup-slide.sh <host|vm>: that player goes down beside the friend and holds the stick forward from before the help-up. Does the
# friend see the figure slide off while it still looks downed (GitHub #681)?
#
# The two stand SanctuaryExt's road, close enough for the help to come by itself (DownRules::HELP_RANGE 300, HELP_TIME 2 s), and a
# friend that near also keeps the downed one from crawling. The down is the console's damageav. The stick is the plugin's virtual
# pad, pushed as soon as the down is seen. From the help-up the friend's game is asked again and again where the stand-in is drawn
# (refinfo's 3dx, 3dy) and which life state it has (flags). The get-up takes about 2 s. Without the hold the player ran from about
# 0.6 s after the help-up (one PC, 2026-12-21).
# REPRO: YES  drawn more than SLIDE units away within EARLY ms of the help-up (exit 1).
#        NO   still in place then, and away by the end, so the stick did reach the game (exit 0).
#        VOID the scene was not reached, or the player never moved at all (exit 2).
REPRO_NAME=getup-slide
. "$(dirname "$0")/lib.sh"
T=${1:-vm}; [ "$T" = host ] || [ "$T" = vm ] || verdict VOID "usage: getup-slide.sh [host|vm]"
F=$(other_game "$T")
SLIDE=${SLIDE:-40}; EARLY=${EARLY:-1500}; AWAY=${AWAY:-200}; LOOK=${LOOK:-7000}
ms() { local t=${EPOCHREALTIME/[.,]/}; echo $((t / 1000)); }
down_is() { [ "$(field "$(dc "$T" rules)" down)" = "$1" ]; }
near() { local a b; a=$(dc "$F" 'refinfo 00000014'); b=$(dc "$F" "refinfo $P"); awk -v x="$(field "$a" x)" -v y="$(field "$a" y)" -v u="$(field "$b" x)" -v v="$(field "$b" y)" 'BEGIN { exit !(x != "" && u != "" && (x-u)^2 + (y-v)^2 < 250^2) }'; }

need_session
[ "$(field "$(dc "$T" rules)" revive)" = true ] || verdict VOID "downed mode is off in the session's rules"
P=$(dc "$F" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2)
[ -n "$P" ] || verdict VOID "$F shows no stand-in of $T"
for w in host vm; do dc "$w" 'god off' | grep -q 'god=true' && dc "$w" 'god off' >/dev/null; dc "$w" 'console player.restoreav health 10000' >/dev/null; done
near || { rwalk "$F" "$P" 150; say "$F walks to $T's stand-in ($WALKED)"; }
near || verdict VOID "$F is not within 250 units of $T's stand-in $P"
on_end dc "$T" 'pad unplug'

rmark "$T" down; rmark "$F" down
dc "$T" 'console player.damageav health 10000' >/dev/null
wait_for 8 down_is true || verdict VOID "$T did not go down"
stick=$(dc "$T" 'pad stick l 0 1 60000')
down_is true || verdict VOID "$T was up again before the stick was pushed"
say "$T is down, the stick forward ($stick)"
wait_for 25 down_is false || verdict VOID "$T was not helped up"
t0=$(ms)

# Each row: ms since the help-up was seen, the drawn place, the life state. The first is where it lay
: > "$REPRO_OUT/slide.txt"
while t=$(($(ms) - t0)); [ "$t" -lt "$LOOK" ]; do
	r=$(dc "$F" "refinfo $P"); s=$(dc "$F" "flags $P")
	echo "$t $(field "$r" 3dx) $(field "$r" 3dy) $(field "$s" lifeState)" >> "$REPRO_OUT/slide.txt"
done
dc "$T" 'pad unplug' >/dev/null
rkeep "$T" getup; rkeep "$F" getup
rsince "$F" down | grep -E "stand-in $P (lies down|gets up)" | cut -c1-200 | while read -r l; do say "$F: $l"; done
rsince "$T" down | grep -E 'Downed: (helped up|up again|the get-up has played out)' | cut -c1-160 | while read -r l; do say "$T: $l"; done

read -r rows early edge last first < <(awk -v lim="$SLIDE" -v e="$EARLY" '
	NF < 4 { next }
	!n { x = $2; y = $3 }
	{ n++; d = sqrt(($2 - x)^2 + ($3 - y)^2); if ($1 <= e) { k++; if (d > m) m = d } if (d > lim && f == "") f = $1; l = d }
	END { printf "%d %d %d %d %s\n", n, m, k, l, f == "" ? "never" : f }' "$REPRO_OUT/slide.txt")
say "$F saw $T's stand-in: $early u away at most in the first $EARLY ms ($edge looks), past $SLIDE u at $first ms, $last u at the end ($rows looks, slide.txt)"
[ "$edge" -ge 3 ] || verdict VOID "only $edge looks in the first $EARLY ms"
if [ "$early" -gt "$SLIDE" ]; then
	_repro_finish; say "REPRO: YES - the figure slid $early u within $EARLY ms of the help-up"; say "logs and notes: $REPRO_OUT"; exit 1
fi
[ "$last" -ge "$AWAY" ] || verdict VOID "the player never got away ($last u): the stick did not reach the game, or something is in the way"
verdict NO "in place for the get-up, then off at $first ms"
