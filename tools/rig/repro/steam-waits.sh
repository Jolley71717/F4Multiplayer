#!/bin/bash
# steam-waits.sh: a friend joins over real Steam while Steam refuses what comes on top of a small queue (steam/SendQueue.h).
# The host drops DROPS things, so that a joiner gets many messages. The friend joins once as always, which shows the largest message
# of a join; then the host's Steam queue is set just above that (dev `steam buffer`) and its sending slowed (dev `steam rate`: at its
# own 256 KB a second Steam empties such a queue within milliseconds, and was never full), and the friend joins again: at each of
# RATES in turn until Steam was full. Then Steam sends at its own rate again, and what waited has to go out.
# Good: Steam was full (full=), something waited (most=), nothing waits at the end (now=0), the log says both, and the friend's game
# holds every thing the host's does. Then the same link is used for 20 s in play, with the small queue still set.
# Set-up by the dev channel, said so: the drops, the friend leaving, the queue's size and the rate. Both are put back at the end,
# however the run ends. The join is the rig's own, by Steam's lobby.
# VOID: not over Steam, Steam didn't take the size or the rate, or it was never full.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/rigops.sh"
REPRO_YES_EXIT=1
run_cap 600
DROPS=${DROPS:-60}; ITEM=${ITEM:-00059B1C}   # a toy car
RATES=${RATES:-16 8 4 2}   # KB a second
on_end dc host "steam buffer default"; on_end dc host "steam rate default"
waits() { dc "$1" 'net status' | grep -oE 'steamWaits=\[[^]]*\]'; }
num() { grep -oE "$1=[0-9]+" <<<"$2" | tail -1 | cut -d= -f2; }
lying() { field "$(dc "$1" drops)" lying; }
there() { dc "$1" drops | grep -oE "base=$ITEM" | wc -l; }
again() { dc vm 'net leave' >/dev/null; sleep 6; ops_vm_join || verdict VOID "the friend did not join again${1:+ with the host sending $1 KB a second}"; }
# set_steam <what> <value> <the answer's start>: a dev command of the host's that sets Steam
set_steam() { local r; r=$(dc host "steam $1 $2"); say "steam $1 $2: $r"; grep -q "^$3=" <<<"$r" || verdict VOID "the host's Steam didn't take '$1 $2': $r"; }
was_full() { w=$(waits host); full=$(num full "$w"); [ "${full:-0}" -gt 0 ]; }
all_out() { w=$(waits host); [ "$(num now "$w")" = 0 ]; }
need_session
dc vm 'net status' | grep -q "server='steam'" || verdict VOID "the friend isn't connected over Steam"
dc host "console player.additem $ITEM $DROPS" >/dev/null; sleep 1
for _ in $(seq 1 "$DROPS"); do dc host "dropitem $ITEM" >/dev/null; sleep 0.15; done; sleep 6
have=$(there host); say "the host dropped $DROPS things, the session holds $have of them"
[ "${have:-0}" -ge $((DROPS / 2)) ] || verdict VOID "the host's drops are not in the session"
again; sleep 8; w=$(waits host); big=$(num largest "$w"); say "an ordinary join, the host: $w"
[ -n "$big" ] || verdict VOID "the host's status has no steamWaits"
kb=$(((big + 64) / 1024 + 1)); rmark host small; set_steam buffer "$kb" sendBuffer
for rate in $RATES; do
	set_steam rate "$rate" sendRate
	again "$rate"; wait_for 5 was_full && break
	say "a join at $rate KB a second: Steam was not full: $w"
done
say "the join with the small queue at $rate KB a second, the host: $w; the friend: $(waits vm)"
set_steam rate default sendRate
[ "${full:-0}" -gt 0 ] || verdict VOID "Steam was never full, at ${RATES// /, } KB a second with a queue of $kb KB: the join is too small to fill it"
wait_for 20 all_out || verdict YES "$(num now "$w") bytes still wait 20 s after the join, with Steam at its own rate"
most=$(num most "$w"); full=$(num full "$w"); sleep 5
[ "${most:-0}" -gt 0 ] || verdict VOID "Steam was full, and nothing of ours waited: $w"
rsince host small | grep -E 'SteamServer:' | while read -r l; do say "the host's log: ${l:0:170}"; done
a=$(there host); b=$(there vm); say "things lying: host $a, friend $b"
[ "$a" = "$b" ] || verdict YES "the friend's game holds $b of $a things"
for _ in 1 2 3 4 5; do dc host "dropitem $ITEM" >/dev/null 2>&1; sleep 4; done
dc vm 'net status' | grep -q 'status=joined' || verdict YES "the friend is no longer in the session"
w=$(waits host); say "after 20 s more: $w"; [ "$(num now "$w")" = 0 ] || { sleep 5; [ "$(num now "$(waits host)")" = 0 ] || verdict YES "something waits for good"; }
verdict NO "Steam was full $full times, up to $most bytes waited, all of it arrived"
