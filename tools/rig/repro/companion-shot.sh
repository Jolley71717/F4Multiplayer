#!/bin/bash
# companion-shot.sh host|friend: a player's stray shots at the other player's companion turn that companion on nobody.
#   host    the host's companion, shot by the friend
#   friend  the friend's own companion, shot by the host
# The shots are real (the pad's right trigger, a 10mm pistol) at the companion's middle. Read in both games for WATCH s after the
# last one: whether the companion is in combat, and with whom. Then a raider is put beside the companion's player, and the
# companion must fight that one: calm toward friends is not calm toward all.
# Console, said so: recruiting, the companion brought to its player, the shooter put on its free side (its player stood in the
# line of fire else), the pistol and its ammo, the raider.
# Exit 0: as it should be, 1: not, 2: VOID (no shot landed, or the scene was never reached).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 600
STEP=${1:-}; SHOTS=${SHOTS:-10}; WATCH=${WATCH:-12}; PISTOL=00004822; AMMO=0001F276; RAIDER=${RAIDER:-001AE38D}
case "$STEP" in
host) OWNER=host; WHO=${HOSTS:-00002F1F} ;;     # Piper
friend) OWNER=vm; WHO=${FRIENDS:-00002F1F} ;;   # Piper again: a pistol bullet passes Codsworth by
*) echo "companion-shot.sh host|friend"; exit 2 ;;
esac
SHOOTER=$(other_game "$OWNER"); MADE=""
void() { say "SHOT: $STEP VOID: $*"; exit 2; }
bad() { say "SHOT: $STEP WRONG: $*"; exit 1; }
clean() {
	local r; for r in $MADE; do dc "$OWNER" "remove $r" >/dev/null; done
	dc "$SHOOTER" "pad unplug" >/dev/null
	dc "$OWNER" "console cqf Followers \"FollowersScript.DismissCompanion\" $WHO 0 1" >/dev/null
}
on_end clean
ours() { dc "$1" companions | grep -qE "=$2 '[^']*' owner=[0-9]+ ours=true"; }
mirrored() { dc "$1" "mirror $2" | grep -q 'mirror=true loaded=true'; }
kept() { field "$(dc "$1" 'net status')" companionsKeptCalm; }
fights() { [ "$(field "$(dc "$1" "combat $WHO")" inCombat)" = true ]; }

need_session
for w in host vm; do dc $w "god on" >/dev/null; is_int "$(kept $w)" || void "the $w's build counts no companionsKeptCalm"; done
dc "$OWNER" "console $WHO.enable" >/dev/null; dc "$OWNER" "console $WHO.moveto player" >/dev/null; sleep 4
dc "$OWNER" "console cqf Followers \"FollowersScript.SetCompanion\" $WHO 1 1 1" >/dev/null
wait_for 20 ours "$OWNER" "$WHO" || void "$WHO is not the $OWNER's companion: $(dc "$OWNER" companions | cut -c1-200)"
wait_for 40 mirrored "$SHOOTER" "$WHO" || void "the $SHOOTER's game does not mirror $WHO"
dc "$SHOOTER" "console player.additem $PISTOL 1" >/dev/null; dc "$SHOOTER" "console player.additem $AMMO 100" >/dev/null
dc "$SHOOTER" "console player.equipitem $PISTOL" >/dev/null; dc "$SHOOTER" 'pad stick l 0 0 300' >/dev/null; sleep 2; dc "$SHOOTER" "draw on" >/dev/null; sleep 2
for w in host vm; do fights $w && void "$WHO fights in the $w's game before any shot: $(dc $w "combat $WHO")"; done
# The shooter 160 units from the companion, with the companion between them and its own player.
clear_line() {
	local c p x y
	c=$(dc "$OWNER" "refinfo $WHO"); p=$(dc "$OWNER" pos)
	read -r x y < <(awk -v cx="$(field "$c" x)" -v cy="$(field "$c" y)" -v px="$(field "$p" x)" -v py="$(field "$p" y)" 'BEGIN { dx = cx - px; dy = cy - py; d = sqrt(dx * dx + dy * dy); if (d < 1) { dx = 1; dy = 0; d = 1 }; printf "%d %d\n", cx + 160 * dx / d, cy + 160 * dy / d }')
	dc "$SHOOTER" "console player.setpos x $x" >/dev/null; dc "$SHOOTER" "console player.setpos y $y" >/dev/null
	dc "$SHOOTER" "console player.setpos z $(awk -v z="$(field "$c" z)" 'BEGIN { printf "%d", z + 20 }')" >/dev/null
	sleep 2
}
clear_line
K0=$(($(kept host) + $(kept vm))); H0=$(field "$(dc "$OWNER" "combat $WHO")" hp)
say "SHOT: $STEP: $WHO is the $OWNER's companion; the $SHOOTER shoots them $SHOTS times"
for _ in $(seq 1 "$SHOTS"); do dc "$SHOOTER" "turnto $WHO 200 aim" >/dev/null; sleep 0.4; dc "$SHOOTER" "pad trigger r 1 150" >/dev/null; sleep 0.8; done
ANGRY=""
for _ in $(seq 1 $((WATCH / 2))); do
	for w in host vm; do fights $w && ANGRY="${ANGRY}$w: $(dc $w "combat $WHO"); "; done
	sleep 2
done
K1=$(($(kept host) + $(kept vm))); H1=$(field "$(dc "$OWNER" "combat $WHO")" hp)
say "SHOT: $STEP: hits that left them calm: $((K1 - K0)); health $H0 to $H1"
[ -z "$ANGRY" ] || bad "$WHO fights after the shots: ${ANGRY:0:300}"
[ $((K1 - K0)) -gt 0 ] || void "no shot landed on $WHO"

MADE=$(dc "$OWNER" "spawnenemies $RAIDER 1 500" | grep -oE 'ids=[^ ]*' | cut -d= -f2 | tr ',' ' ')
[ -n "$MADE" ] || void "no raider was made"
wait_for 40 fights "$OWNER" || bad "$WHO does not fight a raider beside them: $(dc "$OWNER" "combat $WHO")"
say "SHOT: $STEP: $WHO fights the raider: $(dc "$OWNER" "combat $WHO")"
say "SHOT: $STEP RIGHT: calm toward the friend who shot them, not toward a raider"
exit 0
