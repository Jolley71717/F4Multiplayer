#!/bin/bash
# takeover-blows.sh: a friend's grenade, then their shot that takes the NPC over (PR 908, "lastword"). Up to 0.32.1 the blast
# could be lost: the game that ran the NPC dealt it, its health share was still held back (HealthShare::THROTTLE, 250 ms), the
# friend's shot took the NPC over first, and the server dropped the old runner's report as stale. With the fix, for 2 s after a
# takeover the server sends the old runner's report to the new runner alone (common/TakeoverWord.h), and the new runner takes
# off what goes beyond its own reading (src/game/HandOverWord.h).
#
# Scene (set-up by console, said so where it happens), as npc-blow-once.sh builds it: both games coc to SanctuaryExt, then the
# host's game to CELL first and the VM's after, so the host's game runs the raiders there. The host's player has god mode and is
# put in the raiders' faction (the raider fights the VM's stand-in, not him); every other living NPC within 5000 u is restrained
# in both games; the raider's own throwables are taken in both games. The VM's player has god mode (their own grenade at their
# feet), 10mm pistol and frag grenades (additem, equipitem). The raider gets RAIDER_HP more health in both games (modav), so a
# blast and a shot never kill him.
#
# Each try takes a fresh raider the host's game runs (the others near, restrained, so each stands still): no raider is ever
# given back (the host's injected shot for that never fired, rig run 4). The VM's player is put beside him (console moveto) and
# looks at him (dev turnto). The VM's player throws
# a frag (the virtual pad, RB held 1 s: the game's own throw) and, D s after the pad command, fires (dev click, the left button, with the pad unplugged again after the throw: while it was plugged in neither the click nor its trigger fired, rig 2026-12-19;
# real input). D sweeps round the fuse measured first (a throw with no shot: from the pad command to the VM's log of its own
# explosion, as fast as the log can be read, so coarse), in DSTEP steps, up to TRIES tries.
#
# A try counts when the shot took the raider over (refinfo owner= the VM's id in both games). Read 3 s later:
#   word     the host's log has the server's "who ran it until it was taken over, sent to player <VM> alone" line for him and the
#            VM's log has "which ran <raider> until our hit took it over": the fix's path ran
#   hp       refinfo hp= in both games, which must agree (within 2), and stand at or below the start less what the word said the
#            old runner dealt (the VM's line, "what it dealt there since our copy heard it, <n> health")
# REPRO: NO (fixed) when a try had the word and both games agree, at or below that. YES when a try's takeover had the word line
# but the VM's health stood above the old runner's word (the blast taken off nowhere). VOID when no try's shot took the raider
# over in a window where the word came (the timing was never hit: not a verdict), or the scene could not be reached.
# The release half of PR 908's recipe (the host's player walks through a door as the blast goes off) is not scripted here.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
CELL=${CELL:-CorvegaAssemblyPlant01}; RAIDER=${RAIDER:-0007BCF4}; TRIES=${TRIES:-20}; DSTEP=${DSTEP:-0.2}; RAIDER_HP=${RAIDER_HP:-600}
RAIDERS=0001CBED; FRAG=000EEBED; PISTOL=00004822; AMMO=0001F276; THROWABLES=${THROWABLES:-0010C3C6}
run_cap 1500
need_session

id_of() { field "$(dc "$1" 'net status')" id; }
hp_of() { field "$(dc "$1" "refinfo $RAIDER")" hp; }
owner_of() { field "$(dc "$1" "refinfo $RAIDER")" owner; }
now() { date +%s.%N; }
since() { awk -v a="$1" -v b="$(now)" 'BEGIN { printf "%.2f", b - a }'; }

say "set-up: both games to SanctuaryExt, then the host's game to $CELL first and the VM's after (console coc), so the host's runs the raiders"
enter_both SanctuaryExt 14; sleep 8
dc host "console coc $CELL" >/dev/null; sleep 8; wait_ingame host 60; sleep 10
dc vm "console coc $CELL" >/dev/null; sleep 8; wait_ingame vm 60; sleep 10
HOST=$(id_of host); FRIEND=$(id_of vm)
{ is_int "$HOST" && is_int "$FRIEND"; } || verdict VOID "no player ids in net status (host '$HOST', vm '$FRIEND')"
[ "$(field "$(dc host "combat $RAIDER")" dead)" = true ] && verdict VOID "raider $RAIDER is dead in the host's game: start the games again"
[ "$(owner_of host)" = "$HOST" ] || verdict VOID "the host's game does not run raider $RAIDER (owner=$(owner_of host))"
dc host 'god on' >/dev/null; dc vm 'god on' >/dev/null
on_end dc vm 'god off'
dc host "console player.addtofaction $RAIDERS 1" >/dev/null
on_end dc host "console player.removefromfaction $RAIDERS"
QUIET=$(dc host "actors 5000" | grep -oE "[0-9A-F]{8} '[^']*' dead=false" | cut -c1-8 | grep -vE "^(FF|00000014|$RAIDER)")
for r in $QUIET; do for g in host vm; do dc "$g" "console $r.setrestrained 1" >/dev/null; dc "$g" "console $r.stopcombat" >/dev/null; done; done
free_quiet() { local r g; for r in $QUIET; do for g in host vm; do dc "$g" "console $r.setrestrained 0" >/dev/null; done; done; }
on_end free_quiet
say "set-up: the host's player in the raiders' faction; $(wc -w <<<"$QUIET") other NPCs within 5000 u restrained in both games (setrestrained)"
for x in $THROWABLES; do for g in host vm; do dc $g "console $RAIDER.removeitem $x 100" >/dev/null; done; done
for g in host vm; do dc $g "console $RAIDER.modav health $RAIDER_HP" >/dev/null; done
for g in host vm; do
	dc $g "console player.additem $AMMO 400" >/dev/null; dc $g "console player.additem $PISTOL 1" >/dev/null
	dc $g "console player.equipitem $PISTOL" >/dev/null
done
dc vm "console player.additem $FRAG $((TRIES + 6))" >/dev/null; dc vm "console player.equipitem $FRAG" >/dev/null
sleep 8
dc vm equipped | grep -qE "held:.* $FRAG@2" || verdict VOID "the VM's player does not hold the frag in the grenade slot (RB would bash, not throw)"
dc host 'draw on' >/dev/null; dc vm 'draw on' >/dev/null; sleep 2
on_end dc vm 'pad unplug'
say "set-up: raider $RAIDER +$RAIDER_HP health in both games (modav), his throwables taken; the VM's player: god mode, a 10mm pistol drawn, frags equipped"

# Each try takes a fresh raider the host's game runs (restrained above: he stands still, which keeps the aim on him), so no
# raider ever has to be given back: the host's injected give-back shot never fired on the rig (run 4, 2026-12-19), and a
# raider the friend's hit took over stays theirs while their game holds it (NpcHold::FOUGHT).
TARGETS=$(dc host "actors 5000" | grep -oE "[0-9A-F]{8} '[^']*Raider[^']*' dead=false" | cut -c1-8 | grep -vE "^(FF|$RAIDER)")
say "set-up: $(wc -w <<<"$TARGETS") other raiders within 5000 u for the tries: $(tr '\n' ' ' <<<"$TARGETS")"
for r in $TARGETS; do for g in host vm; do dc $g "console $r.modav health $RAIDER_HP" >/dev/null; done; done
# ready <ref>: the raider the host's game's in both games and standing, the VM's player beside him (console moveto) and looking at him
ready() {
	RAIDER=$1
	[ "$(field "$(dc host "combat $RAIDER")" dead)" = true ] && return 1
	[ "$(owner_of host)" = "$HOST" ] && [ "$(owner_of vm)" = "$HOST" ] || return 1
	dc vm "console player.moveto $RAIDER" >/dev/null; sleep 1.5
	dc vm "turnto $RAIDER 250 aim" >/dev/null; sleep 0.4
}
throw() { dc vm 'pad button rb 1000' >/dev/null; sleep 1.3; dc vm 'pad unplug' >/dev/null; }   # the pad unplugged once RB is let go (1 s): while it is plugged in the mouse's click fires nothing, and its trigger fired nothing either (rig 2026-12-19, runs 2 and 3)
shoot() { say "  before the shot: $(dc vm equipped | cut -c1-200)"; dc vm "turnto $RAIDER 100 aim" >/dev/null; sleep 0.12; dc vm 'click 120' >/dev/null; }   # the left button, real input (run 4: it took the raider over)

# ---- the fuse, measured once on the first raider: a throw with no shot -----------------------------------------------------------
FIRST=$RAIDER
ready "$FIRST" || verdict VOID "raider $FIRST is not the host's game's and standing for the fuse"
H0=$(hp_of host); rmark vm fuse; T0=$(now); throw; FUSE=""
while :; do
	rsince vm fuse | grep -qE "WeaponFire: our explosion [0-9A-F]{8} \(000E574F\) .*set off by 00000014" && { FUSE=$(since "$T0"); break; }
	awk -v t="$(since "$T0")" 'BEGIN { exit !(t > 12) }' && break
done
sleep 3; H1=$(hp_of host)
[ -n "$FUSE" ] || verdict VOID "the VM's frag never went off in its log within 12 s of the throw"
say "fuse: the VM's explosion read $FUSE s after the pad command (coarse: as fast as its log reads); the raider's health in the host's game $H0 -> $H1"
awk -v a="$H0" -v b="$H1" 'BEGIN { exit !(a - b > 5) }' || say "note: the blast barely hurt the raider in the runner's game ($H0 -> $H1): the throw may land off him"

# ---- the shot alone takes the first raider over (no grenade): else no try can mean anything -------------------------------------
dc vm 'draw on' >/dev/null; sleep 1.5
say "before the shot-alone check: $(dc vm equipped | cut -c1-200)"
dc vm equipped | grep -q 'drawn=true' || verdict VOID "the VM's pistol is not drawn (dev equipped: $(dc vm equipped | cut -c1-160))"
sleep 12   # the fuse's blast is not a claim, but give both games' holds time anyway
ready "$FIRST" || verdict VOID "raider $FIRST is not the host's game's and standing for the shot-alone check"
TAKES=0
for k in 1 2 3; do
	shoot; sleep 3
	OV=$(owner_of vm); say "shot alone $k: owner host=$(owner_of host) vm=$OV  hp host=$(hp_of host) vm=$(hp_of vm)  focus: $(dc vm focus | cut -c1-160)"
	[ "$OV" = "$FRIEND" ] && { TAKES=1; break; }
done
[ $TAKES = 1 ] || verdict VOID "the VM's shot alone never took raider $FIRST over (3 shots): a miss, a dropped click (focus above) or a claim refused (the host's log: 'takeover of $FIRST refused')"

# ---- the tries: one fresh raider each -------------------------------------------------------------------------------------------
read -r DLO DHI < <(awk -v f="$FUSE" 'BEGIN { lo = f - 1.4; if (lo < 1.5) lo = 1.5; printf "%.2f %.2f", lo, f + 0.4 }')
D=$DLO; GOT=0; FIXED=0; LOST=0; t=0
for r in $TARGETS; do
	[ $t -ge "$TRIES" ] && break
	ready "$r" || { say "raider $r: not the host's game's and standing, skipped"; continue; }
	t=$((t + 1))
	HS=$(hp_of host); rmark host t$t; rmark vm t$t
	throw; sleep "$(awk -v d="$D" 'BEGIN { printf "%.2f", d - 1.3 }')"; shoot   # D counts from the pad command, as the fuse does: throw() took 1.3 s of it
	sleep 3
	OH=$(owner_of host); OV=$(owner_of vm); HH=$(hp_of host); HV=$(hp_of vm)
	SRV=$(rsince host t$t | grep -E "server: health of $RAIDER from player $HOST, who ran it until it was taken over, sent to player $FRIEND alone" | head -1)
	WORD=$(rsince vm t$t | grep -E "WorldSync: player $HOST's game, which ran $RAIDER until our hit took it over" | head -1)
	DEALT=$(grep -oE 'since our copy heard it, [0-9.]+ health' <<<"$WORD" | grep -oE '[0-9.]+' | head -1)
	ORW=$(field "$(dc vm 'net status')" oldRunnerWords)
	say "try $t ($RAIDER): D=$D s  owner host=$OH vm=$OV  hp start=$HS host=$HH vm=$HV  server word=$([ -n "$SRV" ] && echo yes || echo no) vm word=$([ -n "$WORD" ] && echo "yes${DEALT:+ (dealt $DEALT)}" || echo no)  oldRunnerWords=$ORW"
	[ -n "$WORD" ] && say "  ${WORD:0:260}"
	if [ "$OV" = "$FRIEND" ] && [ -n "$SRV" ] && [ -n "$WORD" ]; then
		GOT=$((GOT + 1))
		if awk -v a="$HH" -v b="$HV" -v s="$HS" -v d="${DEALT:-0}" 'BEGIN { exit !((a - b < 2 && b - a < 2) && b <= s - d + 1) }'; then FIXED=$((FIXED + 1)); else LOST=$((LOST + 1)); fi
		[ $FIXED -ge 2 ] && break
	fi
	D=$(awk -v d="$D" -v s="$DSTEP" -v lo="$DLO" -v hi="$DHI" 'BEGIN { d += s; if (d > hi) d = lo; printf "%.2f", d }')
done
rkeep host end; rkeep vm end
[ $LOST -gt 0 ] && verdict YES "$LOST of $GOT takeovers with the old runner's word still left the VM's health above it (or the games apart)"
[ $FIXED -gt 0 ] && verdict NO "$FIXED takeovers came with the old runner's word, and both games agree at or below it"
verdict VOID "no try's shot took a raider over while the old runner's word was due ($t tries, D $DLO..$DHI s): the timing was never hit"
