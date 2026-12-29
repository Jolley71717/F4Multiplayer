#!/bin/bash
# pair-on-player.sh [first|third] [host|vm]: does the engine play a paired kill move on the real player? The first try for sharing
# kill moves on players (GitHub #674), before any code for it: nothing of the mod starts one, the dev channel does.
#
# In a session downed mode makes the player essential, and the engine never picks a kill move on an essential actor, so none is
# ever seen. Here one is asked for outright: a Deathclaw's idle on our own player, by the actor's AI process (dev `pairidle`),
# with the camera in first or third person. Read from the game's code, not yet seen: the move's kill puts an essential actor down
# (life state 7) instead of dead, and the pair is taken off both actors at the end.
# Set-up, said where it happens:
#   - the friend walks FAR units away (a real walk), so the help-up doesn't come while the pair is watched; it walks back after;
#   - the player's health raised by 5000 (console modav, put back): a plain blow of the Deathclaw can't down them, so a down is
#     the move's own kill;
#   - a Deathclaw made in front of the player (dev spawn), told not to attack (console setav aggression 0, stopcombat).
# Which idles: the moves themselves, by id: 0012B412 pairedDeathclawPlayerPickUpSlam (third person) and 0012AFF4
# DeathclawKillMoveRaiderPickUpStab1stP (first). The DeathclawVSPlayerKillMove* ones are only nodes above them whose condition
# (ShouldAttackKill) always says no for an essential player: PlayIdle asks it and refuses (the first run, 2026-12-24).
# Looked at for WATCH seconds from the start: the player's life state and pair mark, the Deathclaw's pair mark, the camera.
# REPRO: NO   the pair started with the player in it, they went down (not dead), both were let go, a friend helped them up and they
#             walked (exit 0).
#        YES  anything else, named: refused, dead, never down, one of the two still in the pair, or stuck after it (exit 1).
#        VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
VIEW=${1:-first}; T=${2:-host}
{ [ "$VIEW" = first ] || [ "$VIEW" = third ]; } && { [ "$T" = host ] || [ "$T" = vm ]; } || verdict VOID "usage: pair-on-player.sh [first|third] [host|vm]"
F=$(other_game "$T"); FAR=${FAR:-900}; WATCH=${WATCH:-15}; AWAY=${AWAY:-150}
REPRO_YES_EXIT=1
run_cap 600

view() {   # as standin-strafe-back.sh's: the mouse wheel, with the pad out, until `controls` says so (camera=0: first person)
	local want=$1 c
	dc "$T" 'pad unplug' >/dev/null; sleep 1
	for _ in 1 2 3 4; do
		c=$(field "$(dc "$T" controls)" camera)
		[ "$want" = first ] && [ "$c" = 0 ] && return 0
		[ "$want" = third ] && is_int "$c" && [ "$c" != 0 ] && return 0
		dc "$T" focus >/dev/null; dc "$T" "mouse wheel $([ "$want" = third ] && echo -120 || echo 480)" >/dev/null; sleep 1.2
	done
	return 1
}
life() { field "$(dc "$1" "flags $2")" lifeState; }
is_down() { [ "$(field "$(dc "$T" rules)" down)" = true ]; }
is_up() { [ "$(field "$(dc "$T" rules)" down)" = false ]; }
marked() { field "$(dc "$T" controls)" inSyncAnim; }
starts() { rsince "$T" pair | grep -E 'SyncAnimProbe: a paired animation started' | grep -E "$1"; }

# ---- the scene -------------------------------------------------------------------------------------------------------------------
need_session
R=$(dc "$T" rules)
[ "$(field "$R" revive)" = true ] || verdict VOID "downed mode is off in the session's rules"
is_up || verdict VOID "$T is down already"
[ "$(field "$R" essential)" = true ] || verdict VOID "downed mode has not made $T essential: not the state a session has"
P=$(dc "$F" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2)
[ -n "$P" ] || verdict VOID "$F shows no stand-in of $T"
TRY="0012AFF4 DeathclawKillMoveRaiderPickUpStab1stP"; [ "$VIEW" = third ] && TRY="0012B412 pairedDeathclawPlayerPickUpSlam"
say "the idle: $TRY; the game knows it as: $(dc "$T" "idles ${TRY#* }" | cut -c1-200)"
BASE=${DEATHCLAW:-0001DB4C}   # the plain Deathclaw: `findnpc` names 15 at most, all legendary ones

dc "$F" 'god on' >/dev/null; dc "$T" 'god off' >/dev/null
dc "$T" 'god off' | grep -q 'god=false' || verdict VOID "$T's god mode would not go off"
D=""
cleanup() {
	[ -n "$D" ] && dc "$T" "remove $D" >/dev/null
	dc "$T" 'console player.restoreav health 10000' >/dev/null   # first: with damage left, the 5000 taken away put the player down
	dc "$T" 'console player.modav health -5000' >/dev/null; dc "$T" 'console player.restoreav health 10000' >/dev/null
	dc "$T" 'pad unplug' >/dev/null
}
dc "$T" 'console player.modav health 5000' >/dev/null; dc "$T" 'console player.restoreav health 10000' >/dev/null
on_end cleanup
say "set-up: $T's health raised by 5000 (console modav, put back at the end)"
read -r tx ty <<<"$(pos_of "$T")"
rwalk "$F" "$(awk -v x="$tx" -v d="$FAR" 'BEGIN { printf "%d", x + d }')" "$ty" 150
APART=$(dist_xy "$(pos_of "$F")" "$tx $ty")
say "$F walks away from $T ($WALKED): $APART units apart"
is_int "$APART" && [ "$APART" -ge 450 ] || verdict VOID "$F is only $APART units away: its help would come while the pair is watched"
view "$VIEW" || verdict VOID "$T's camera would not go to the $VIEW person"

# ---- the pair --------------------------------------------------------------------------------------------------------------------
STARTED=""
while read -r id name; do
	rmark "$T" pair; rmark "$F" pair
	D=$(field "$(dc "$T" "spawn $BASE $AWAY")" ref)
	[ -n "$D" ] || verdict VOID "the Deathclaw could not be made"
	dc "$T" "console $D.setav aggression 0" >/dev/null; dc "$T" "console $D.stopcombat" >/dev/null
	sleep 1.5
	[ "$(life "$T" "$D")" = 0 ] || verdict VOID "the Deathclaw $D does not stand"
	is_up || verdict VOID "$T went down before the move"
	SAID=$(dc "$T" "pairidle $D $id 00000014")
	say "$name ($id) on $D with $T's player, $VIEW person: $SAID"
	# The start's own log line tells, not the answer (SyncAnimProbe.h: PlayIdle said "refused" once for one that did start).
	for _ in 1 2 3 4; do STARTED=$(starts "$D" | head -1); [ -n "$STARTED" ] && break; sleep 0.4; done
	[ -n "$STARTED" ] && break
	say "nothing started: $(dc "$T" syncanims | cut -c1-240)"
	say "the two then: player $(dc "$T" pos | cut -c1-160)"; say "the two then: Deathclaw $(dc "$T" "refinfo $D" | cut -c1-260)"
	dc "$T" "remove $D" >/dev/null; D=""; sleep 2
done <<<"$TRY"
[ -n "$STARTED" ] || verdict YES "the engine starts none of the Deathclaw's kill moves on the real player ($VIEW person)"
grep -q '(player)' <<<"$STARTED" || verdict YES "a pair started, but the player is not in it: ${STARTED:0:300}"
say "started: ${STARTED:0:400}"

T0=$SECONDS; WENT=""; DEAD=""; LET_GO=""; CAMS=""
while [ $((SECONDS - T0)) -lt "$WATCH" ]; do
	c=$(dc "$T" controls); m=$(field "$c" inSyncAnim); cam=$(field "$c" camera); l=$(life "$T" 00000014)
	case " $CAMS " in *" $cam "*) ;; *) CAMS="$CAMS $cam" ;; esac
	echo "$((SECONDS - T0)) inPair=$m camera=$cam life=$l deathclaw=$(life "$T" "$D")" >> "$REPRO_OUT/watch.txt"
	case $l in 1|2) DEAD="life state $l after $((SECONDS - T0)) s"; break ;; esac
	[ -z "$WENT" ] && is_down && WENT=$((SECONDS - T0))
	[ -z "$LET_GO" ] && [ "$m" = false ] && LET_GO=$((SECONDS - T0))
	[ -n "$WENT" ] && [ -n "$LET_GO" ] && [ $((SECONDS - T0)) -ge $((WENT + 4)) ] && break
	sleep 0.3
done
rsince "$T" pair > "$REPRO_OUT/pair-$T.log"; rsince "$F" pair > "$REPRO_OUT/pair-$F.log"
[ -z "$DEAD" ] && grep -q 'Save: loading' "$REPRO_OUT/pair-$T.log" && DEAD="the game loaded a save"
say "watched (watch.txt): down after ${WENT:-never} s, let go of the pair after ${LET_GO:-never} s, cameras$CAMS${DEAD:+, dead: $DEAD}"
grep -E 'SyncAnimProbe: start|Downed: |RealTime: the game started a kill cam' "$REPRO_OUT/pair-$T.log" | cut -c1-300 | head -8 | while read -r l; do say "$T: $l"; done
say "the friend's game: $(dc "$F" "flags $P" | cut -c1-160)"
[ -z "$DEAD" ] || verdict YES "the move killed the essential player outright ($DEAD)"
[ -n "$LET_GO" ] || verdict YES "$T's player is still marked in the pair after $WATCH s$([ -n "$WENT" ] && echo ", down")"
[ -n "$WENT" ] || verdict YES "the pair played but $T never went down: the move's kill did nothing to an essential player"

# ---- after it: can they be helped up and walk? --------------------------------------------------------------------------------------
dc "$T" "remove $D" >/dev/null; D=""
rwalk "$F" "$P" 150; say "$F walks to $T's stand-in to help ($WALKED)"
wait_for 25 is_up || verdict YES "$T went down but was not helped up within 25 s"
sleep 4
[ "$(marked)" = false ] || verdict YES "$T is up again but still marked in a pair"
A=$(pos_of "$T"); dc "$T" 'pad stick l 0 1 1500' >/dev/null; sleep 2.5
MOVED=$(dist_xy "$A" "$(pos_of "$T")")
say "$T after the help-up: walked $MOVED units with the stick forward; $(dc "$T" controls | grep -oE 'camera=[^ ]*|movement=[a-z]+|handlersOff=[^ ]*' | paste -sd' ' -)"
is_int "$MOVED" && [ "$MOVED" -ge 60 ] || verdict YES "$T is up again but does not walk ($MOVED units)"
verdict NO "the pair played on the real player in the $VIEW person, they went down after $WENT s, were let go after $LET_GO s, helped up, and walked $MOVED units"
