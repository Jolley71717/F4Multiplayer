#!/bin/bash
# dev-hud.sh: the developer HUD in a real game (PR #306).
#
# CLAIM    F11 shows and hides it, it names both players, it comes back after a loading screen, and the player list still draws.
# SCENE    The VM's player in Sanctuary, joined to the host. A person looks at the pictures: the top right corner, and that it covers nothing.
# HAPPENED The movie took the text (applied= rises), read from the game itself.
# REPRO: NO all as said. YES something else, named. VOID the scene was not reached.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 420
T=vm; F11=0x7A; F6=0x75; BAD=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
hud() { field "$(dc $T devhud)" "$1"; }
is() { [ "$(hud "$1")" = "$2" ]; }
press() { dc $T focus >/dev/null; sleep 0.3; dc $T "key $1 90" >/dev/null; sleep 1; }
rising() { local a b; a=$(hud applied); sleep 2; b=$(hud applied); is_int "$a" && is_int "$b" && [ "$b" -gt "$a" ]; }
ingame() { dc $T status | grep -q 'ingame=true'; }
cleanup() { dc $T 'devhud off' >/dev/null; }

need_session
is on false || verdict VOID "the HUD is on at the start: $(dc $T devhud | cut -c1-200)"
on_end cleanup
PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh start 100 | while read -r l; do say "$l"; done

press $F11; wait_for 6 is open true || bad "F11 did not show it: $(dc $T devhud | cut -c1-240)"
is noMovie false || bad "its movie is missing"
rising || bad "the movie takes no text"
S=$(dc $T devhud); say "shown: $(cut -c1-500 <<<"$S")"
grep -q 'JOINED' <<<"$S" || bad "it doesn't say JOINED"
grep -q '(me)' <<<"$S" && grep -q '(host)' <<<"$S" || bad "it doesn't list both players"
press $F6; sleep 2; press $F6                                   # the player list, whose markers are drawn by the shared file now
# A loading screen each: into an indoor cell and back (inside Sanctuary there may be none).
for c in DmndDugoutInn01 SanctuaryExt; do dc $T "console coc $c" >/dev/null; sleep 12; wait_for 60 ingame || verdict VOID "no way to $c"; done
wait_for 30 is open true && rising || bad "it did not come back after a loading screen: $(dc $T devhud | cut -c1-240)"
press $F11; wait_for 6 is open false || bad "F11 did not hide it: $(dc $T devhud | cut -c1-240)"
PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh fetch devhud | while read -r l; do say "$l"; done
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "F11 shows and hides it, both players are in it, and it comes back after a loading screen"
