#!/bin/bash
# creature-kills.sh: a creature's kill move on a friend plays to its end and puts them down once it is over, and one the friend's game refuses is
# let go, after which the creature fights on (PR #1232).
#
# The host's game runs the creatures and fights nobody itself (god mode); the VM's player has little health and stands still.
#   plays    A Deathclaw attacks, the VM's player at 30 health. Wanted: "began a kill move" in the host's game, the pair on the VM's player, "the kill move
#            on our player is over: down now" and the down within 2 s of it, helped up by the host standing by, no second down, the camera's view
#            as before, the player walks. If a plain hit puts them down first, they are helped up and it is tried again,
#            up to six fights: the question and its yes are always the creature's own.
#   refused  The same with much resistance (console modav, unknown to the host's game): the host's game thinks the blow is enough, the VM's own says no.
#            Wanted: the host's "refused our ... kill move ... let go", nobody in a pair, hits made real in the VM's game after it.
#   host-victim  The same Deathclaw on the host's own player: down within 2 s of the end, seen by the friend, helped up.
# No flying creature: a Bloodbug asks from its flying attack, where the mod doesn't answer, so it never begins one.
# Pictures of the VM's screen once a second through `plays` (folder kill-move): for a person to judge the view.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
T=vm; F=host; CLAW=${DEATHCLAW:-0001DB4C}; CALM=0001CBED; MOVE=00024F16; RES="damageresist energyresist poisonresist"
REPRO_YES_EXIT=1
run_cap 1200
D=""; BAD=""; TOUGH=no
bad() { BAD="$BAD [$N] $1;"; }
tough() { local r; [ "$TOUGH" = "$1" ] && return; for r in $RES; do dc $T "console player.modav $r $([ "$1" = yes ] && echo 5000 || echo -5000)" >/dev/null; done; TOUGH=$1; }
cleanup() { T=vm; F=host; for g in host vm; do dc $g "console player.removefromfaction $CALM" >/dev/null; done; [ -n "$D" ] && dc $F "remove $D" >/dev/null; tough no; dc $T 'god on' >/dev/null; dc $T 'console player.restoreav health 10000' >/dev/null; dc $T 'pad unplug' >/dev/null; dc $F 'pad unplug' >/dev/null; }
kills() { field "$(dc "$1" 'net status' | grep -oE 'creatureKills: .* victims=[0-9]+')" "$2"; }
hits() { dc $T 'net status' | grep -oE ' realHits=[0-9]+' | head -1 | grep -oE '[0-9]+$'; }
health() { local h; h=$(field "$(dc $T 'flags 00000014')" health); echo "${h%.*}"; }
health_to() { dc $T 'console player.restoreav health 10000' >/dev/null; sleep 0.3; dc $T "console player.damageav health $(($(health) - $1))" >/dev/null; }
is_down() { [ "$(field "$(dc $T rules)" down)" = true ]; }
is_up() { [ "$(field "$(dc $T rules)" down)" = false ]; }
said() { rsince "$1" "$N" | grep -qE "$2"; }
tod() { rsince "$1" "$N" | grep -E "$2" | head -1 | sed -E 's/^\[([0-9:.]+)\].*/\1/' | awk -F'[:.]' '{ print (($1 * 60 + $2) * 60 + $3) * 1000 + $4 }'; }
# set_health <n>: set, and 1 s later said and checked before the creature may attack; told to the host's game by then
set_health() { health_to "$1"; sleep 1; local h; h=$(health); say "[$N] $T's health $h"; is_int "$h" && [ "$h" -ge $(($1 - 5)) ] && [ "$h" -le $(($1 + 10)) ] || verdict VOID "[$N] $T's health is $h, not $1"; }
gone() { [ -n "$D" ] && dc $F "remove $D" >/dev/null; D=""; }
logs() { for g in host vm; do rsince $g "$N" > "$REPRO_OUT/$N-$g.log"; grep -E 'GrabSync:|CreatureKills:|SyncAnimProbe:|Downed: (down|helped|up again)' "$REPRO_OUT/$N-$g.log" | cut -c1-360 | head -14 | while read -r l; do say "[$N] $g: $l"; done; say "[$N] $g: $(dc $g 'net status' | grep -oE 'creatureKills: .* victims=[0-9]+')"; done; }
target() { field "$(dc host "combat $D")" target; }
attack() {   # attack <base>: a creature of the host's, made far off, its fight stopped, put 250 units from the other player's stand-in and told to fight them
	local i t
	D=$(field "$(dc $F "spawn $1 2500")" ref); [ -n "$D" ] || verdict VOID "[$N] $1 could not be made"
	dc $F "console $D.setav aggression 0" >/dev/null
	dc $F "console player.addtofaction $CALM 1" >/dev/null; dc $F "console $D.addtofaction $CALM 1" >/dev/null   # no enemy of the one who stands by
	dc $F "console $D.stopcombat" >/dev/null; sleep 1; dc $F "console $D.moveto $P 250 0 0" >/dev/null; sleep 1
	for i in 1 2 3 4 5 6; do dc $F "console $D.startcombat $P" >/dev/null; sleep 1; t=$(target); [ "$t" = "$P" ] && break; dc $F "console $D.stopcombat" >/dev/null; sleep 0.5; done
	[ "$t" = "$P" ] || verdict VOID "[$N] $D ($1) is after ${t:-nobody}, not the stand-in $P: no fight counts"
	say "[$N] $D ($1) is after the stand-in $P"
}
# hold: the creature still after the stand-in; the one who stands by is no part of this fight
hold() { local t; t=$(target); [ "$t" = "$P" ] && return; say "[$N] the creature is after ${t:-nobody}: sent back to the stand-in"; [ "$t" = 00000014 ] && { dc $F "console $D.stopcombat" >/dev/null; sleep 0.3; }; dc $F "console $D.startcombat $P" >/dev/null; }
gap() { local a b; a=$(field "$(dc "$1" "refinfo $2")" x),$(field "$(dc "$1" "refinfo $2")" y); b=$(field "$(dc "$1" "refinfo $3")" x),$(field "$(dc "$1" "refinfo $3")" y); awk -F, -v b="$b" '{ split(b, q, ","); printf "%d\n", sqrt(($1 - q[1]) ^ 2 + ($2 - q[2]) ^ 2) }' <<<"$a"; }
beside() {   # the creature beside the stand-in in both games: it walks off when left alone (480 units in 4 s, 2026-12-24), and the friend's copy follows late
	local i h v copy
	copy=$(rlog vm 3000 | grep -oE "placed FF[0-9A-F]+ .* as our copy of player 1's $D" | tail -1 | grep -oE 'placed FF[0-9A-F]+' | cut -d' ' -f2)
	for i in 1 2 3 4 5 6; do
		dc $F "console $D.moveto $P 130 0 0" >/dev/null; sleep 1.5
		h=$(gap $F "$D" "$P"); v=9999; [ -n "$copy" ] && v=$(gap $T "$copy" 14)
		is_int "$h" && is_int "$v" && [ "$h" -lt 220 ] && [ "$v" -lt 260 ] && { say "[$N] the Deathclaw stands $h units from the stand-in, its copy $v from the VM's player"; return; }
	done
	verdict VOID "[$N] the Deathclaw would not stay beside them (host $h, vm $v units)"
}

help_up() {
	gone; wait_for 6 is_up && return
	rwalk $F "$P" 90 0.6; say "[$N] $F walks to the stand-in to help ($WALKED)"; wait_for 25 is_up
}

# The one who isn't the victim stands well off: beside them the creature fights the nearer one, a player in god mode, asks about that one and
# is told a blow of 0 (twice, 2026-12-24).
off() { step_aside "$1" "$2" 2000; say "[$N] $1 stands $(gap "$1" 14 "$2") units off"; }

need_session
[ "$(field "$(dc $T rules)" revive)" = true ] || verdict VOID "downed mode is off in the session's rules"
[ "$(kills $F on)" = true ] && [ "$(kills $T on)" = true ] || verdict VOID "creature kill moves are not on in both games (host '$(kills $F on)', vm '$(kills $T on)')"
P=$(dc $F 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); [ -n "$P" ] || verdict VOID "$F shows no stand-in of $T"
on_end cleanup
dc $F 'god on' >/dev/null; dc $T 'god off' | grep -q 'god=false' || dc $T 'god off' | grep -q 'god=false' || verdict VOID "$T's god mode would not go off"
is_up || verdict VOID "$T is down already"
rwalk $F "$P" 300; say "$F walks to the stand-in ($WALKED)"

ONLY=${1:-}   # "host": the host's own player as the victim, nothing else
OVER='CreatureKills: the kill move on our player is over: down now'
# ---- a move that plays to its end
N=plays; sleep 5; d0=$(kills $T 'done'); cam0=$(field "$(dc $T controls)" camera)
[ "$ONLY" = host ] || PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh start 200 | while read -r l; do say "$l"; done
OVER='CreatureKills: the kill move on our player is over: down now'
# The host stands by and helps the friend up within 2 s, so a down is read from the log, not from the moment's state.
went_down() { said $T 'Downed: down'; }
ended() { said $T "$OVER" || went_down; }
# The words of the clip that kill (KillActor, KillMoveEnd) are held back in both games: the player goes down once, by the mod, and their
# stand-in never drops by itself in the other game (2026-12-24: the end word got past, the down came with no "is over" line).
once() {
	local c; c=$(rsince $T "$N" | grep -c "$OVER"); [ "$c" = 1 ] || bad "the move was over $c times for one move"
	c=$(rsince $T "$N" | grep -c 'Downed: down'); [ "$c" = 1 ] || bad "$c downs for one move"
	said $T 'a clip says Kill(Actor|MoveEnd) for .*our player.*: held' || bad "no word of the clip was held for the player"
	said $F 'stand-in .* knocked down here .* while its friend is up' && bad "the stand-in was knocked down in the other game while the player was up"
	rsince $T "$N" | grep -iE 'CreatureKills: .*(held|KillMoveEnd|KillActor)' | head -4 | while read -r l; do say "[$N] $l"; done
}
if [ "$ONLY" != host ]; then
# A plain hit may come first, and the moves are a matter of chance: up to six fights or 10 minutes, each with the friend at 30 health.
T0=$SECONDS
for round in 1 2 3 4 5 6; do
	N=plays$round; off $F "$P"; set_health 30; rmark $F $N; rmark $T $N; attack $CLAW
	for i in $(seq 1 10); do wait_for 4 ended && break; said $F "began a kill move on" || hold; done; sleep 2.5
	said $T "$OVER" && break
	logs; said $F "began a kill move on" && verdict YES "[$N] a kill move began and its end never put the player down (down now: $(went_down && echo yes || echo no))"
	say "[$N] no kill move: $(went_down && echo "a plain hit put the player down" || echo "no down in 40 s")"
	grep -E "asks for a kill move on $P .*: yes" "$REPRO_OUT/$N-host.log" | grep -q . && verdict YES "[$N] the friend's game was asked with a yes and no kill move began"
	{ [ $round = 6 ] || [ $((SECONDS - T0)) -ge 540 ]; } && verdict VOID "no kill move of the creature's own in $round fights against the friend ($((SECONDS - T0)) s)"
	went_down && { help_up || verdict VOID "[$N] the VM's player was not helped up"; }; gone; sleep 5
done
a=$(tod $T "$OVER"); b=$(tod $T 'Downed: down')
[ -n "$b" ] && [ $((b - a)) -ge -100 ] && [ $((b - a)) -le 2000 ] || { logs; verdict YES "[$N] the move was over and the player was not down within 2 s of it (${b:-no down line} - $a ms; down=$(field "$(dc $T rules)" down))"; }
once
say "[$N] down $((b - a)) ms after the move was over; done= $d0 -> $(kills $T 'done')"
said $F 'began a kill move on' || bad "the host's game has no line that it began a kill move"
help_up || { logs; verdict YES "[$N] the VM's player was not helped up after the kill move"; }
say "[$N] helped up; watched 8 s for a second down"
downs() { rsince $T "$N" | grep -c 'Downed: down'; }; again() { [ "$(downs)" -gt 1 ]; }; wait_for 8 again && bad "a second down right after the help-up"
logs; PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh fetch kill-move | while read -r l; do say "$l"; done
[ "$(field "$(dc $T controls)" inSyncAnim)" = false ] || bad "the VM's player is still in the pair"
cam1=$(field "$(dc $T controls)" camera); say "[$N] the VM's camera state $cam0 before, $cam1 after"; [ "$cam0" = "$cam1" ] || bad "the camera's view is not back ($cam0 -> $cam1)"
a=$(pos_of $T); dc $T 'pad stick l 0 1 1500' >/dev/null; sleep 2.5; m=$(dist_xy "$a" "$(pos_of $T)"); say "[$N] walked $m units with the stick afterwards"
is_int "$m" && [ "$m" -ge 60 ] || bad "the player does not walk after it ($m units)"

# ---- a move the friend's game refuses
# 30 health: the host sees a blow of about 60, the friend with this resistance takes a tenth of it (measured 2026-12-24: 60 -> 6).
N=refused; WHO=$CLAW; tough yes; off $F "$P"; set_health 30; r0=$(kills $F refused); rmark $F $N; rmark $T $N; attack $CLAW
refused() { local h; said $F "refused our .* kill move" && return 0; h=$(health); is_int "$h" && [ "$h" -lt 15 ] && health_to 30; return 1; }
wait_for 25 refused || { say "[$N] no move chosen in 25 s: asked for by the dev channel, its conditions run"; say "[$N] $(dc $F "pairidle $D $MOVE $P" | cut -c1-200)"; wait_for 8 refused; }
said $F "refused our .* kill move" || { logs; verdict VOID "[$N] no kill move was refused: the scene was not reached"; }
h0=$(hits); say "[$N] refused= $r0 -> $(kills $F refused); hits so far $h0"
more() { local h; h=$(hits); is_int "$h" && [ "$h" -gt "$h0" ]; }
wait_for 15 more || bad "no hit of the creature counted in the 15 s after the refusal"
say "[$N] hits made real in the VM's game $h0 -> $(hits); health $(health)"
[ "$(field "$(dc $T controls)" inSyncAnim)" = false ] || bad "the VM's player is in a pair after the refusal"
gone; logs; is_up || help_up; tough no
fi

# ---- the host's own player as the victim: another path, the engine starts the move on them itself
N=host-victim; sleep 4; T=host; F=vm; TOUGH=no
C=$(dc vm 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); [ -n "$C" ] || verdict VOID "[$N] the VM's game shows no stand-in of the host"
dc vm 'god on' >/dev/null; dc host 'god off' | grep -q 'god=false' || dc host 'god off' | grep -q 'god=false' || verdict VOID "[$N] the host's god mode would not go off"
on_end dc host 'god on'
dc host "console player.removefromfaction $CALM" >/dev/null
d0=$(kills host 'done'); cam0=$(field "$(dc host controls)" camera)
beast() { D=$(field "$(dc host "spawn $CLAW 200")" ref); [ -n "$D" ] || verdict VOID "[$N] no Deathclaw"; dc host "console $D.setav aggression 0" >/dev/null; }
unbeast() { [ -n "$D" ] && dc host "remove $D" >/dev/null; D=""; }
on_end unbeast
host_up() { unbeast; wait_for 6 is_up && return; rwalk vm "$C" 90 0.6; say "[$N] the VM's player walks to the host's stand-in to help ($WALKED)"; wait_for 25 is_up; }
off vm "$C"; set_health 30; rmark host $N; rmark vm $N; beast; dc host "console $D.moveto player 0 250 0" >/dev/null; sleep 2; dc host "console $D.startcombat player" >/dev/null; say "[$N] $D attacks the host's player"
for i in $(seq 1 15); do wait_for 4 ended && break; said host 'began a kill move on' && continue; t=$(target); [ "$t" = 00000014 ] && continue; [ $((i % 5)) = 1 ] && say "[$N] it is after ${t:-nobody}: told again"; [ "$t" = "$C" ] && dc host "console $D.stopcombat" >/dev/null; dc host "console $D.startcombat player" >/dev/null; done; sleep 2.5
if ! said host "$OVER"; then
	logs; said host 'began a kill move on' && verdict YES "[$N] a kill move began on the host and its end never put them down (down now: $(went_down && echo yes || echo no))"
	went_down || verdict VOID "[$N] neither a kill move nor a down of the host in 60 s"
	say "[$N] a plain hit put the host down, no kill move was chosen: helped up, and the move asked for by the dev channel"
	host_up || verdict VOID "[$N] the host was not helped up after a plain hit"
	sleep 6; N=host-victim-asked; set_health 30; beast; rmark host $N; rmark vm $N; dc host "console $D.moveto player 0 130 0" >/dev/null; sleep 3
	said host 'began a kill move on' && say "[$N] the creature began one by itself" || say "[$N] $(dc host "pairidle $D 0012AFF4 00000014" | cut -c1-200)"; wait_for 25 ended; sleep 2.5
	said host "$OVER" || { logs; said host 'began a kill move on' && verdict YES "[$N] a kill move began on the host and its end never put them down"; verdict VOID "[$N] no kill move began on the host"; }
fi
a=$(tod host "$OVER"); b=$(tod host 'Downed: down')
[ -n "$b" ] && [ $((b - a)) -ge -100 ] && [ $((b - a)) -le 2000 ] || { logs; verdict YES "[$N] the move was over and the host was not down within 2 s of it (${b:-no down line} - $a ms)"; }
once
say "[$N] the host down $((b - a)) ms after the move was over; done= $d0 -> $(kills host 'done')"
rsince vm $N | grep 'SyncAnimProbe: a paired animation started' | grep -q "$C" || bad "the friend's game did not play the move on the host's stand-in $C"
host_up || { logs; verdict YES "[$N] the host was not helped up after the kill move"; }
say "[$N] the host helped up; watched 8 s for a second down"; wait_for 8 again && bad "a second down of the host right after the help-up"
logs; [ "$(field "$(dc host controls)" inSyncAnim)" = false ] || bad "the host is still in the pair"
cam1=$(field "$(dc host controls)" camera); say "[$N] the host's camera state $cam0 before, $cam1 after"; [ "$cam0" = "$cam1" ] || bad "the host's view is not back ($cam0 -> $cam1)"
a=$(pos_of host); dc host 'pad stick l 0 1 1500' >/dev/null; sleep 2.5; m=$(dist_xy "$a" "$(pos_of host)"); dc host 'pad unplug' >/dev/null; say "[$N] the host walked $m units with the stick afterwards"
is_int "$m" && [ "$m" -ge 60 ] || bad "the host does not walk after it ($m units)"
dc host 'god on' >/dev/null; dc host 'console player.restoreav health 10000' >/dev/null

[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "a refused kill move is let go and the creature fights on; one that plays puts the player down as it ends, and they are helped up"
