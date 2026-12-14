#!/bin/bash
# standin-relaxed-back.sh [mover]: a friend who stood still a moment with their weapon out and then backs away is drawn in a
# forward run for 0.2 to 0.45 s before their stand-in backpedals (public issue #711; seen standing up from a crouch on the rig,
# 2026-11-29, where every such take had first stood ~4 s). The cause read from that night's legsprobe: standing with its
# weapon out, the stand-in's graph goes into its relaxed idle (the idle flavour's RelaxedStateStart, ~2 s after it stopped),
# which refuses "moveStart" yet acts on it (ExitOnMoveStart, then the forward Run on its next update). The drive held it to
# stand (Speed 0, no gait, its way not told) until the next resync's stop found it running, up to 0.5 s on (src/game/MoveSync.h,
# SET_OFF_CHECK).
#
# The mover (default host) backs and steps with real keys (S 53, W 57, crouch Left Ctrl 11) and the other game (the watcher)
# records its stand-in's graph with the dev `legsprobe` (src/game/GraphProbe.cpp), marking each take. TAKES rounds (3) of:
#   relaxedBack-N  the mover stands RELAX_S s (7) with the weapon out, then backs 2.5 s (S); then steps back to the start (W)
#   relaxedFwd-N   the same, then forward (W): the forward set-off's Speed (and so its gait) out of the relaxed idle; S back after
#   crouchBack-N   crouch, 2 s, stand up, 0.4 s, back 2.5 s (the issue's own words); W after
# tools/rig/setoff.awk reads the watcher's file: per take whether it set off from the relaxed idle (the graph refused the start,
# then came out by ExitOnMoveStart), how long from the graph's first locomotion state to RunBack (back=) and to a Speed over 0
# (speed=).
# REPRO: YES when a take set off from the relaxed idle going back shows the forward run longer than MAX ms (150), a forward one is
# held at Speed 0 longer than that, or a crouch-stand back take shows the forward run longer than that. NO when at least two
# relaxed back takes set off from the relaxed idle and every judged take met its bar. VOID when fewer did (the idle never relaxed).
# On main the bar is missed with back= 208 to 453 ms (the 2026-11-29 probes, read with setoff.awk); the fix finds the set-off on
# the update after the refusal.
# Start with both players in one session on open, flat ground, within 1500 units, the mover with ~800 units clear behind them,
# third person, the watcher a few metres to the mover's side. Nothing is teleported; the watcher only looks at the stand-in
# (dev turnto) so its graph updates in full. The mover's weapon is drawn (dev `draw on`) and left drawn.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
M=${1:-host}
W=$(other_game "$M")
TAKES=${TAKES:-3}
RELAX_S=${RELAX_S:-7}
MAX=${MAX:-150}
run_cap 900
need_session
REPORT=$REPRO_OUT/report.txt
: > "$REPORT"

SI=$(dc "$W" 'net status' | grep -oE "puppet=FF[0-9A-F]+" | head -1 | cut -d= -f2)
[ -n "$SI" ] || verdict VOID "no stand-in of the $M's player in the $W's game ('net status' names no puppet)"
legs=$(dc "$W" puppetlegs)
say "[$W] $legs; the $M's player's stand-in there is $SI"
grep -q 'legs=events' <<<"$legs" || verdict VOID "the $W's puppetlegs is not events (the shipped mode): $legs"
apart=$(dist_xy "$(pos_of "$M")" "$(pos_of "$W")")
is_int "$apart" && [ "$apart" -le 1500 ] || verdict VOID "the two players are ${apart:-?} units apart, want at most 1500"

key() { dc "$M" focus >/dev/null; dc "$M" "key $1 $2" >/dev/null; }   # a real key press into the mover's window, held for ms (returns at once)
mark() { dc "$W" "legsprobe mark $1" >/dev/null; say "take $1"; }
dc "$M" "draw on" >/dev/null; sleep 2
dc "$W" "turnto $SI 300" >/dev/null; sleep 0.8
rmark "$W"
say "[$W] $(dc "$W" "legsprobe start $SI")"
on_end dc "$W" "legsprobe stop"

for i in $(seq 1 "$TAKES"); do
	sleep "$RELAX_S"; mark "relaxedBack-$i"; key 0x53 2500; sleep 3.5
	mark "ret-$i-a"; key 0x57 2500; sleep 3.5
	sleep "$RELAX_S"; mark "relaxedFwd-$i"; key 0x57 2500; sleep 3.5
	mark "ret-$i-b"; key 0x53 2500; sleep 3.5
	key 0x11 120; sleep 2; key 0x11 120; sleep 0.4; mark "crouchBack-$i"; key 0x53 2500; sleep 3.5
	mark "ret-$i-c"; key 0x57 2500; sleep 3.5
	dc "$W" "turnto $SI 300" >/dev/null
done
mark end
say "[$W] after: $(dc "$W" puppetlegs)"
say "[$W] $(dc "$W" "legsprobe stop")"
CSV=$REPRO_OUT/legs-$W.csv
if [ "$W" = host ]; then
	cp -f "$HOST_F4SE/F4Multiplayer_legs.csv" "$CSV"
else
	scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:$VM_F4SE/F4Multiplayer_legs.csv" "$CSV"
fi
[ -s "$CSV" ] || verdict VOID "no legsprobe file came back from the $W's game"
gawk -f "$RIG/setoff.awk" -v WHO="$SI" -v MAX="$MAX" "$CSV" | tee "$REPORT" | sed 's/^/  /'
rsince "$W" | grep -E "Puppets: $SI's graph (set off on a start it refused|was out of step)" | sed 's/^/  log: /' | tee -a "$REPORT"
v=$(grep '^VERDICT ' "$REPORT" | tail -1)
[ -n "$v" ] || verdict VOID "setoff.awk gave no verdict"
read -r _ what why <<<"$v"
verdict "$what" "$why"
