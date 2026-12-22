#!/bin/bash
# getup-slide.sh <host|vm>: that player goes down beside the friend and holds the stick forward from before the help-up. Does the
# friend see the figure slide off while it still looks downed (GitHub #681)?
#
# The two stand SanctuaryExt's road, close enough for the help to come by itself (DownRules::HELP_RANGE 300, HELP_TIME 2 s), and a
# friend that near also keeps the downed one from crawling. The down is the console's damageav. The stick is the plugin's virtual
# pad, pushed as soon as the down is seen. From the help-up the friend's game is asked again and again where the stand-in is drawn
# (refinfo's 3dx, 3dy) and which life state it has (flags). The get-up takes about 2 s. Without the hold the player ran from about
# 0.6 s after the help-up (one PC, 2026-12-21).
# REPRO: YES  drawn more than SLIDE units away before that player's own game gave movement back (its log: "movement given back after the
#             get-up"), or it gave it back within EARLY ms of the help-up, or never held it (exit 1).
#        NO   still in place then, and away by the end, so the stick did reach the game (exit 0).
#        VOID the scene was not reached, or the player never moved at all (exit 2).
REPRO_NAME=getup-slide
. "$(dirname "$0")/lib.sh"
T=${1:-vm}; [ "$T" = host ] || [ "$T" = vm ] || verdict VOID "usage: getup-slide.sh [host|vm]"
F=$(other_game "$T")
SLIDE=${SLIDE:-40}; EARLY=${EARLY:-1500}; AWAY=${AWAY:-200}; LOOK=${LOOK:-7000}
ms() { local t=${EPOCHREALTIME/[.,]/}; echo $((t / 1000)); }
# day <hh:mm:ss.mmm>: a log line's time as ms of the day; now_day: this PC's, for the same comparison
day() { awk -F'[:.]' '{ print (($1 * 60 + $2) * 60 + $3) * 1000 + $4 }' <<<"$1"; }
Z=$(date +%z); Z=$(( (10#${Z:1:2} * 60 + 10#${Z:3:2}) * 60000 )); [ "$(date +%z | cut -c1)" = - ] && Z=$((-Z))
now_day() { echo $((($(ms) + Z) % 86400000)); }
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

dc "$F" "turnto $P 300" >/dev/null   # so that pictures taken on that screen show the figure
rmark "$T" down; rmark "$F" down
dc "$T" 'console player.damageav health 10000' >/dev/null
wait_for 8 down_is true || verdict VOID "$T did not go down"
stick=$(dc "$T" 'pad stick l 0 1 60000')
down_is true || verdict VOID "$T was up again before the stick was pushed"
say "$T is down, the stick forward ($stick)"

# Each row: the time its answer was here (ms of the day) and the drawn place. The looks begin while the player lies, by
# themselves: seeing the help-up first and looking after missed the first second of the get-up (rig, 2026-12-22).
: > "$REPRO_OUT/slide.txt"; LAST_LOOK=$((SECONDS + 45 + LOOK / 1000))
( while [ ! -e "$REPRO_OUT/looked" ] && [ "$SECONDS" -lt "$LAST_LOOK" ]; do   # never on after a run that was cut
	r=$(dc "$F" "refinfo $P"); echo "$(now_day) $(field "$r" 3dx) $(field "$r" 3dy)" >> "$REPRO_OUT/slide.txt"
done ) & LOOKS=$!
looked() { touch "$REPRO_OUT/looked"; wait "$LOOKS"; }
wait_for 25 down_is false || { looked; verdict VOID "$T was not helped up"; }
sleep "$((LOOK / 1000))"; looked

dc "$T" 'pad unplug' >/dev/null
rkeep "$T" getup; rkeep "$F" getup
rsince "$F" down | grep -E "stand-in $P (lies down|gets up)" | cut -c1-200 | while read -r l; do say "$F: $l"; done
rsince "$T" down | grep -E 'Downed: (helped up|up again|the get-up has played out)' | cut -c1-160 | while read -r l; do say "$T: $l"; done

# How long the player's own game held them still, by its log. A look counts as early when its answer was here before movement was given back
at() { rsince "$T" down | grep -E "$1" | head -1 | sed -E 's/^\[([0-9:.]+)\].*/\1/'; }
up=$(at 'Downed: helped up'); free=$(at 'Downed: movement given back after the get-up')
[ -n "$up" ] || verdict VOID "$T's log has no help-up"
HELD=0; [ -n "$free" ] && HELD=$(($(day "$free") - $(day "$up")))
END=$(($(day "$up") + (HELD > EARLY ? HELD : EARLY)))
say "$T's own game held them still for $HELD ms"
# From the last look before the help-up, where it lay
read -r rows early edge last first < <(awk -v lim="$SLIDE" -v u="$(day "$up")" -v e="$END" '
	NF < 3 { next }
	$1 <= u || !b { x = $2; y = $3; b = 1; if ($1 <= u) { lay = 1; next } }
	{ n++; d = sqrt(($2 - x)^2 + ($3 - y)^2); if ($1 <= e) { k++; if (d > m) m = d } if (d > lim && f == "") f = $1 - u; l = d }
	END { printf "%d %d %d %d %s\n", n, m, lay ? k : 0, l, f == "" ? "never" : f }' "$REPRO_OUT/slide.txt")
say "$F saw $T's stand-in: $early u away at most before movement was given back ($edge looks), past $SLIDE u at $first ms, $last u at the end ($rows looks, slide.txt)"
[ "$edge" -ge 3 ] || verdict VOID "only $edge looks before movement was given back"
if [ "$early" -gt "$SLIDE" ] || [ "$HELD" -lt "$EARLY" ]; then
	_repro_finish; say "REPRO: YES - the figure slid $early u before movement was given back, which the game held for $HELD ms"; say "logs and notes: $REPRO_OUT"; exit 1
fi
[ "$last" -ge "$AWAY" ] || verdict VOID "the player never got away ($last u): the stick did not reach the game, or something is in the way"
verdict NO "in place for the get-up, then off at $first ms"
