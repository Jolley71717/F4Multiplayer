#!/bin/bash
# crawl-default.sh <older|fresh>: crawling while down is on by itself (#1601).
# The host's settings say which: older has bDownedCrawl = false and no bDownedCrawlChosen (a file from before 0.49.3), fresh has what the
# shipped file has. Set-up by console: the friend 500 u from the host, so nobody helps, and hurt till they go down. Real: the friend's stick.
# REPRO: NO when the friend, down, moves by the stick in their own game, and an older file's host says once in its log that crawling was
# turned on. YES when they can't. VOID when they don't go down.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 240; need_session; KIND=${1:?older or fresh}; BAD=""
TOLD=$(grep -c "crawling while down is on by default now" "$HOST_F4SE/F4Multiplayer.log"); say "the host's settings are $KIND; its log says $TOLD time(s) that crawling was turned on"
[ "$TOLD" = "$([ "$KIND" = older ] && echo 1 || echo 0)" ] || BAD="the host's log says $TOLD time(s) that crawling was turned on;"
X=$(field "$(dc vm pos)" x); dc vm "console player.setpos x $(awk -v x="$X" 'BEGIN{printf "%.0f", x + 500}')" >/dev/null; sleep 2
for i in 1 2 3 4; do dc vm "god off" | grep -q false && break; done
crawl() { dc vm "net status" | grep -oE 'crawl: may=[^|]*' | head -1; }
down() { dc vm "net status" | grep -q ' down=true'; }
B=$(crawl); dc vm "console player.damageav health 10000" >/dev/null; wait_for 8 down || verdict VOID "the friend did not go down"
sleep 5; P0=$(dc vm pos); dc vm "pad stick l 0 0 300" >/dev/null; sleep 1.5; dc vm "pad stick l 0 1 4000" >/dev/null; sleep 5; A=$(crawl); P1=$(dc vm pos); ST=$(down && echo yes || echo no)
MOVED=$(awk -v a="$(field "$P0" x)" -v b="$(field "$P0" y)" -v c="$(field "$P1" x)" -v d="$(field "$P1" y)" 'BEGIN{printf "%.0f", sqrt((a-c)^2+(b-d)^2)}')
say "before: $B"; say "after 4 s of the stick: $A; moved $MOVED u; still down: $ST"
grep -q 'may=true' <<<"$A" && [ "$MOVED" -ge 20 ] && [ "$ST" = yes ] || BAD="$BAD the friend, down, didn't crawl ($MOVED u);"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "with $KIND settings the friend crawled $MOVED u while down"
