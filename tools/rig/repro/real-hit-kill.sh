#!/bin/bash
# real-hit-kill.sh [victim]: the hit that kills. An enemy the friend's game runs hits the victim (host, the default, or vm) at low
# health: the engine itself deals that damage in the victim's game (RealHits), so it also does the killing.
#   down     the victim goes down, the last hit made real is the raider's, and the console took no health after the raider was made
#   up       the friend walks over (a real walk) and gets them up: alive, standing, what they wear as before, and they walk off
#   grenade  a raider with frag grenades, 3 minutes at most: a blast that is made real on the victim. None thrown: "not covered", no fault
# Set-up as npc-hit-on-player.sh's: both in SanctuaryExt, the runner's player and the NPCs near it in the raiders' faction, those NPCs
# restrained, the raiders made by the dev channel and told to fight the victim's stand-in (console startcombat). The victim's health is
# taken down to LOW by console before the raider is made. For the grenades it is raised by 1000 and kept full.
# REPRO: YES when `down` or `up` fails, NO when both held, VOID when the scene was not the one meant.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1
run_cap 720
WHO=${1:-host}; RUNNER=$(other_game "$WHO"); LOW=${LOW:-14}
MELEE=00047162; SHOOTER=001AE38D; PISTOL=00004822; AMMO=0001F276; FRAG=000589F2; RAIDERS=0001CBED; AV_HEALTH=000002D4
need_session
BAD=""; bad() { say "FAIL $*"; BAD="$BAD $1;"; }
hp() { dc "$WHO" "av 00000014 $AV_HEALTH" | awk '/^-?[0-9.]+$/ { printf "%d", $1 }'; }
st() { field "$(dc "$WHO" 'net status')" "$1"; }
last() { dc "$WHO" 'net status' | sed -nE "s/.*realLast='([^']*)'.*/\1/p"; }
down_is() { [ "$(field "$(dc "$WHO" rules)" down)" = "$1" ]; }
worn() { dc "$WHO" 'equipped 00000014' | grep -oE '[0-9A-F]{8}' | sort -u | paste -sd' ' -; }
alive() { dc "$WHO" controls | grep -qE 'life=0'; }

enter_both SanctuaryExt 16
[ "$(field "$(dc "$WHO" rules)" revive)" = true ] || verdict VOID "downed mode is off in the session's rules"
P=$(dc "$RUNNER" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); [ -n "$P" ] || verdict VOID "$RUNNER shows no stand-in of $WHO"
dc "$RUNNER" 'god on' >/dev/null; dc "$WHO" 'console player.restoreav health 10000' >/dev/null
read -r rx ry <<<"$(pos_of "$RUNNER")"
rwalk "$WHO" "$(awk -v x="$rx" 'BEGIN { printf "%d", x + 700 }')" "$ry" 120; say "$WHO walks away from $RUNNER's player ($WALKED)"; sleep 2
D=$(dist_xy "$(pos_of "$RUNNER")" "$(pos_of "$WHO")"); is_int "$D" || verdict VOID "could not read the players' places"
QUIET=$(dc "$RUNNER" "actors 4000" | grep -oE "[0-9A-F]{8} '[^']*' dead=false" | cut -c1-8 | grep -vE "^(FF|00000014)"); grep -q 0001CA7D <<<"$QUIET" || QUIET="$QUIET 0001CA7D"
M=""; G=""; MORE=0
back() {
	local r g
	for r in $M $G; do dc "$RUNNER" "remove $r" >/dev/null; done
	[ $MORE = 1 ] && dc "$WHO" 'console player.modav health -1000' >/dev/null
	dc "$WHO" 'console player.restoreav health 10000' >/dev/null; dc "$WHO" 'god on' >/dev/null
	dc "$RUNNER" "console player.removefromfaction $RAIDERS" >/dev/null
	for r in $QUIET; do for g in "$RUNNER" "$WHO"; do dc "$g" "console $r.setrestrained 0" >/dev/null; dc "$g" "console $r.removefromfaction $RAIDERS" >/dev/null; done; done
}
on_end back
dc "$RUNNER" "console player.addtofaction $RAIDERS 1" >/dev/null
for r in $QUIET; do for g in "$RUNNER" "$WHO"; do dc "$g" "console $r.addtofaction $RAIDERS 1" >/dev/null; dc "$g" "console $r.setrestrained 1" >/dev/null; dc "$g" "console $r.stopcombat" >/dev/null; done; done

# something to wear and to carry: a character brought here by coc may have nothing
for c in 'additem 000AF0E2 1' 'equipitem 000AF0E2' 'additem 00023736 7'; do dc "$WHO" "console player.$c" >/dev/null; done; sleep 2

# ---- down
W0=$(worn); rmark "$WHO"; rmark "$RUNNER"
dc "$WHO" 'god off' | grep -q 'god=false' || dc "$WHO" 'god off' | grep -q 'god=false' || verdict VOID "$WHO's god mode would not go off"
h=$(hp); is_int "$h" && [ "$h" -gt "$LOW" ] || verdict VOID "$WHO's health could not be read ('$h')"
dc "$WHO" "console player.damageav health $((h - LOW))" >/dev/null; sleep 2; h=$(hp)
down_is false && is_int "$h" && [ "$h" -gt 0 ] || verdict VOID "$WHO is down before any raider was made (health '$h')"
N0=$(st realHits); dc "$RUNNER" "turnto $P 300" >/dev/null; sleep 0.8
M=$(field "$(dc "$RUNNER" "spawn $MELEE $((D - 100))")" ref); [ -n "$M" ] || verdict VOID "the raider could not be made"
dc "$RUNNER" "console $M.startcombat $P" >/dev/null
say "set-up: $WHO at $h health (console, before the raider), then raider $M told to fight its stand-in $P; hits made real before: $N0"
wait_for 60 down_is true || { say "$WHO: health $(hp), hits made real $(st realHits), last '$(last)'; the raider: $(dc "$RUNNER" "combat $M" | cut -c1-160)"
	n=$(st realHits); [ "${n:-0}" = "$N0" ] && verdict VOID "no hit came in 60 s"; [ "$(hp)" -gt 0 ] 2>/dev/null || { bad "down: no health left, but $WHO is not down"; verdict YES "$BAD"; }; verdict VOID "hits came, none took the last health"; }
L=$(last); N1=$(st realHits); say "$WHO is down: $((N1 - N0)) hit(s) made real since, the last: $L"
dc "$RUNNER" "remove $M" >/dev/null
[ "$N1" -gt "$N0" ] && [[ $L == *" by $M "* ]] || bad "down: the last hit made real is not the raider's"
[ -n "$BAD" ] || say "PASS down: by the raider's own hit"
sleep 3; down_is true || bad "down: up again by itself"

# ---- up
B=$BAD; R0=$(field "$(dc "$WHO" rules)" revives)
rwalk "$RUNNER" "$P" 150; say "$RUNNER walks to $WHO's stand-in ($WALKED)"
if wait_for 30 down_is false; then
	sleep 5; R1=$(field "$(dc "$WHO" rules)" revives); W1=$(worn); h=$(hp)
	[ "${R1:-0}" -gt "${R0:-0}" ] || bad "up: not by the friend's help (revives $R0 -> $R1)"
	alive && [ "${h:-0}" -gt 0 ] || bad "up: not alive ($(dc "$WHO" controls | grep -oE 'life=[0-9]+'), health $h)"
	[ -n "$W0" ] && [ "$W0" = "$W1" ] || bad "up: wears '$W1', before '$W0'"
	read -r x y <<<"$(pos_of "$WHO")"; rwalk "$WHO" "$(awk -v x="$x" 'BEGIN { printf "%d", x + 300 }')" "$y" 100
	m=$(dist_xy "$(pos_of "$WHO")" "$x $y"); is_int "$m" && [ "$m" -ge 120 ] || bad "up: walked $m units only"
	say "$WHO up: health $h, wears what it wore ($(wc -w <<<"$W1") forms named), walked $m units"
	[ "$BAD" != "$B" ] || say "PASS up: helped up by the friend, walks, gear as before"
else bad "up: not helped up within 30 s ($(dc "$WHO" rules | grep -oE 'downed: [^|]*' | cut -c1-200))"; fi
rkeep "$WHO" kill 2>/dev/null; rkeep "$RUNNER" kill 2>/dev/null
[ -z "$BAD" ] || verdict YES "$BAD"

# ---- grenade
dc "$WHO" 'console player.modav health 1000' >/dev/null; MORE=1; dc "$WHO" 'console player.restoreav health 10000' >/dev/null
dc "$RUNNER" "turnto $P 300" >/dev/null
read -r rx ry <<<"$(pos_of "$RUNNER")"; rwalk "$WHO" "$(awk -v x="$rx" 'BEGIN { printf "%d", x + 900 }')" "$ry" 150; sleep 2
dc "$RUNNER" "turnto $P 300" >/dev/null; sleep 0.8; rmark "$WHO" blast
G=$(field "$(dc "$RUNNER" "spawn $SHOOTER 100")" ref)
if [ -n "$G" ]; then
	for c in "additem $PISTOL 1" "additem $AMMO 200" "equipitem $PISTOL" "additem $FRAG 20" "equipitem $FRAG"; do dc "$RUNNER" "console $G.$c" >/dev/null; done
	dc "$RUNNER" "console $G.startcombat $P" >/dev/null; F0=$(st realHitsFailed)
	say "grenade: raider $G with a pistol and 20 frag grenades, $(dist_xy "$(pos_of "$RUNNER")" "$(pos_of "$WHO")") units off"
	hit=""; end=$((SECONDS + 180))
	while [ $SECONDS -lt $end ]; do
		l=$(last); [[ $l == explosion* ]] && { hit=$l; break; }
		dc "$WHO" 'console player.restoreav health 10000' >/dev/null; sleep 0.5
	done
	[ -n "$hit" ] || hit=$(rsince "$WHO" blast | grep -E 'RealHits: a hit on our stand-in made real on our player: explosion' | head -1 | cut -c1-260)
	F1=$(st realHitsFailed)
	if [ "${F1:-0}" != "${F0:-0}" ]; then say "grenade: NOTE $((F1 - F0)) hits could not be made real: $(rsince "$WHO" blast | grep -E 'RealHits: .*not made real' | tail -1 | cut -c1-200)"; fi
	if [ -n "$hit" ]; then say "PASS grenade: a blast made real: $hit"; else say "grenade: not covered, no blast reached $WHO in 3 minutes (hits made real: $(st realHits))"; fi
else say "grenade: not covered, the raider could not be made"; fi
verdict NO "the raider's own hit put $WHO down, the friend got them up, they walk and wear what they wore"
