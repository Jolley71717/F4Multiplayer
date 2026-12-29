#!/bin/bash
# pings-idle.sh: the line of a friend's ping on the host's HUD, with the host moving and with the host idle (PR #1235).
#
# CLAIM    "Look here", "Enemy here" and "Going here" come on the host's HUD each time. Missing before (pings.sh, pings-camera.sh) only
#          because the host had stood idle for two minutes: the game's own idle camera (fAutoVanityModeDelay, 120 s) hides the HUD.
# SCENE    The host walks a little before each of the first three pings. Then it stands still until its camera changes by itself.
# HAPPENED The host's log has each ping; its camera's number is read at each (`controls`), and before and after the idle time.
# REPRO: NO all three lines read, none while idle. YES a line missing with the host active, or one shown while idle. VOID not reached.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 420
need_session; T=vm; F=host; BAD=""
cam() { dc $F controls | grep -oE 'camera=[0-9]+' | head -1; }
step() { local p; p=$(dc $F pos); rwalk $F $(awk -v x="$(field "$p" x)" -v y="$(field "$p" y)" -v d="$1" 'BEGIN { printf "%.0f %.0f", x + d, y }') 40; say "$WALKED"; }
ping() {   # ping <name> <dev word> <the HUD's word>: sets SEEN
	local c i; rmark $F "$1"; c=$(cam); dc $T 'party ping' >/dev/null; [ "$2" = ping ] || dc $T "party $2" >/dev/null; SEEN=""
	for i in 1 2 3 4 5 6; do SEEN="$SEEN $(rhud $F)"; grep -q "$3" <<<"$SEEN" && break; done
	rsince $F "$1" | grep -q 'Party: player [0-9]* pinged' || verdict VOID "[$1] the host's game got no ping"
	say "[$1] the host's $c, then $(cam): $(grep -q "$3" <<<"$SEEN" && echo "the line is there" || echo "no line"): ${SEEN:0:200}"
}
i=0; for w in "ping|Look here" "enemy|Enemy here" "going|Going here"; do
	i=$((i + 1)); step $((i % 2 ? 150 : -150)); ping "active-${w%%|*}" "${w%%|*}" "${w##*|}"; grep -q "${w##*|}" <<<"$SEEN" || BAD="$BAD ${w%%|*}"; sleep 16
done
C0=$(cam); s=$(date +%s); while [ "$(cam)" = "$C0" ] && [ $(($(date +%s) - s)) -lt 150 ]; do sleep 4; done
C1=$(cam); say "the host stood still for $(($(date +%s) - s)) s: $C0, then $C1"; [ "$C1" != "$C0" ] || verdict VOID "the host's camera did not change by itself; the lines missing while active:${BAD:- none}"
ping idle enemy 'Enemy here'; IDLE=$(grep -q 'Enemy here' <<<"$SEEN" && echo shown || echo none)
step 150; sleep 2; say "moving again: $(cam); the HUD: $(rhud $F)"; sleep 14; ping again enemy 'Enemy here'; grep -q 'Enemy here' <<<"$SEEN" || BAD="$BAD again"
[ -z "$BAD" ] || verdict YES "with the host active these lines are missing:$BAD (while idle: $IDLE)"
[ $IDLE = none ] || verdict YES "the line shows while idle too, so the idle camera is not the reason"
verdict NO "every line shows while the host moves; none in the game's idle camera"
