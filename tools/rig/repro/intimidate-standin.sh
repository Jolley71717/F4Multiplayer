#!/bin/bash
# intimidate-standin.sh: a player with Intimidation aims at their friend's stand-in (GitHub #713). A Nexus report on 0.26.0: with
# Charisma 10 the perk pacified a friend's stand-in by accident, and on the intimidator's screen the stand-in walked on with its
# hands up and its gun over its head until they slept. The perk's pacify is a spell (HoldupPacifySpell 000E1A53) whose effect,
# holdupPacifyEffect (000E1A52), sets HoldupAV (000E7726) to 1 and the hands-up walk on its target; with the fix a stand-in
# refuses it (and the rest of the calm, fear, frenzy and command class: src/game/StandInSpells.h), and its game logs so.
#   1. The VM's player is the intimidator: console player.addperk 001D02B5 (Intimidation, rank 1) and player.setav charisma 10,
#      and a 10mm pistol (console additem, equipitem; dev draw on). The perk needs a target of a lower level than its player:
#      console player.setlevel 60 (the rig's character is low; none of this is saved: the run saves nothing).
#   2. The VM's player walks (the pad) to about 350 u from the host's stand-in (first 400 u away from it when they stand
#      closer), looks at it (dev turnto ... aim) and aims down its sights with a real trigger (the pad's left trigger, held), as
#      a player does; the host's player stands still. The perk's pacify succeeds on a roll (holdupPacifyChanceGlobal, 40, plus
#      the perk's bonus): console set holdupPacifyChanceGlobal to 1000 makes it certain for the run, and back to 40 at its end.
#   3. If the aim pacified nothing in 10 s (the perk's conditions), the perk's spell is cast on the stand-in itself (console
#      <stand-in>.cios 000E1A53, said so): the same spell and effect the perk's fragment casts. (player.cast does not reach it:
#      the spell is self-delivered.) A stand-in already pacified at the start is let go first (console <stand-in>.dispel).
#   4. The VM's player puts its weapon away (dev draw off), which ends a hold-up (the effect's script dispels itself on the
#      player's weaponSheathe), and the host's player walks (the pad) 600 u and back, its stand-in with it in the VM's game.
# On 0.26.0 the stand-in raises its hands at the pacify and keeps them up whenever it stands still, minutes after the effect
# ended (HoldupAV back to 0: the effect's own undo does not reach a stand-in's animation): the clip shows it, the log cannot.
# With CLIP=<seconds> the VM's screen is recorded from step 2 on (ffmpeg on the VM) and fetched to $REPRO_OUT/clip.mp4; the VM's
# idle camera is kept in first person by a nudge of the pad's right stick before each part (the game's auto vanity camera).
# REPRO: YES when the stand-in's HoldupAV goes to 1: the pacify reached it. NO when it stays 0 through the aim and the cast and
# the VM's game logged the effect refused on it. VOID when the scene could not be made (no stand-in, the players not near,
# neither the aim nor the cast reached the stand-in).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
INTIMIDATION=001D02B5; PACIFY_SPELL=000E1A53; HOLDUP_AV=000E7726
run_cap 900
need_session

standin_of() { dc "$1" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2; }
holdup() { dc vm "av $SI $HOLDUP_AV" | tr -d '[:space:]'; }
pacified() { awk -v a="$(holdup)" 'BEGIN { exit !(a != "" && a + 0 >= 1) }'; }
refused() { rsince vm aim | grep -qE "Puppets: stand-in $SI refused the hold-up effect"; }
on_end dc vm "pad unplug"
on_end dc vm "console set holdupPacifyChanceGlobal to 40"
on_end dc host "pad unplug"

SI=$(standin_of vm)
[ -n "$SI" ] || verdict VOID "the VM's game has no stand-in for the host's player (no puppet= in its net status)"
d=$(dist_xy "$(pos_of host)" "$(pos_of vm)")
[ -n "$d" ] && [ "$d" -le 3000 ] || verdict VOID "the two players are not near each other (${d:-other spaces})"
say "intimidate-standin: the VM's stand-in of the host's player is $SI; the players are $d u apart; HoldupAV $(holdup)"
if pacified; then
	dc vm "console $SI.dispel $PACIFY_SPELL" >/dev/null; sleep 2
	say "the stand-in was pacified already (an earlier run): let go (console $SI.dispel $PACIFY_SPELL); HoldupAV $(holdup)"
fi

# 1. the intimidator
dc vm focus >/dev/null
for c in "player.addperk $INTIMIDATION" "player.setav charisma 10" "player.setlevel 60" "player.additem 00004822 1" "player.additem 0001F276 100" "player.equipitem 00004822"; do
	dc vm "console $c" >/dev/null; sleep 0.4
done
dc vm "console set holdupPacifyChanceGlobal to 1000" >/dev/null
sleep 1; dc vm "draw on" >/dev/null; sleep 2
say "set-up: the VM's player has Intimidation (console player.addperk $INTIMIDATION), charisma 10, level 60 and a drawn 10mm pistol (console, dev draw on); the pacify roll made certain (console set holdupPacifyChanceGlobal to 1000)"

# 2. the aim
if [ "$(dist_xy "$(pos_of host)" "$(pos_of vm)")" -lt 250 ]; then
	step_aside vm "$SI" 400 || true
	say "the players stood close: the VM's player stepped 400 u away from the stand-in first ($WALKED)"
fi
rwalk vm "$SI" 350 || say "the VM's walk to the stand-in ended short ($WALKED)"
rmark vm aim; rmark host aim
dc vm "pad stick r 0.2 0 100" >/dev/null
[ -n "$CLIP" ] && { bash "$STAGE/film/vmrec.sh" "$CLIP" >/dev/null; say "recording the VM's screen for $CLIP s"; sleep 3; }
dc vm "turnto $SI 300 aim" >/dev/null; sleep 0.6
dc vm "pad trigger l 1 9000" >/dev/null
say "the VM's player looks at $SI and aims down its sights (the pad's left trigger, held)"
HOW=""
for i in $(seq 1 10); do
	dc vm "turnto $SI 150 aim" >/dev/null
	pacified && { HOW="by the aim (the perk's own pacify)"; break; }
	refused && { HOW="by the aim (the perk's pacify, refused)"; break; }
	sleep 0.5
done
dc vm "pad trigger l 0" >/dev/null
# 3. the perk's spell, cast on it, when the aim did nothing (the perk's roll, or its conditions)
if [ -z "$HOW" ]; then
	dc vm "console $SI.cios $PACIFY_SPELL" >/dev/null
	say "the aim pacified nothing: the perk's own spell is cast on the stand-in (console $SI.cios $PACIFY_SPELL)"
	wait_for 6 pacified && HOW="by the perk's spell, cast (console)"
	[ -z "$HOW" ] && refused && HOW="by the perk's spell, cast (console), refused"
fi
sleep 2
A1=$(holdup)
say "after the aim: HoldupAV $A1 (${HOW:-nothing reached it})"
rsince vm aim | grep -E "Puppets: stand-in|holdup|Holdup" | tail -6 | sed 's/^/  vm| /' | tee -a "$REPRO_OUT/run.log"

# 4. the host walks off and back, the VM's gun away
dc vm "draw off" >/dev/null; sleep 3
say "the VM's player put its weapon away (dev draw off): HoldupAV $(holdup)"
P0=$(pos_of host)
read -r hx hy <<<"$P0"
dc vm "pad stick r 0.2 0 100" >/dev/null; dc vm "turnto $SI 300" >/dev/null
rwalk host "$((${hx%.*} + 600))" "${hy%.*}" 80 0.5 || true
dc vm "turnto $SI 300" >/dev/null
rwalk host "${hx%.*}" "${hy%.*}" 80 0.5 || true
for i in 1 2 3 4 5 6; do dc vm "turnto $SI 200" >/dev/null; sleep 1; done
A2=$(holdup)
say "after the host's walk: HoldupAV $A2"
rkeep vm intimidate; rkeep host intimidate
if [ -n "$CLIP" ]; then
	sleep $((CLIP > 60 ? 5 : 3))
	for i in $(seq 1 30); do vmssh 'if ((Test-Path C:\F4MP\rec.mp4) -and -not (Get-Process ffmpeg -ErrorAction SilentlyContinue)) { "done" }' | grep -q done && break; sleep 2; done
	scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/clip.mp4" 2>/dev/null && say "clip: $REPRO_OUT/clip.mp4" || say "clip: not fetched"
fi

applied=$(rsince vm aim | grep -cE "Puppets: stand-in $SI refused the hold-up effect")
if awk -v a="$A1" -v b="$A2" 'BEGIN { exit !((a != "" && a + 0 >= 1) || (b != "" && b + 0 >= 1)) }'; then
	verdict YES "the host's stand-in $SI in the VM's game was pacified ($HOW): HoldupAV $A1 after the aim, $A2 after the weapon was put away and the host walked off and back (the clip shows whether its hands stayed up)"
fi
[ -n "$HOW" ] || verdict VOID "neither the aim nor the perk's spell cast on it reached the stand-in $SI (HoldupAV $A1, nothing refused in the log)"
[ "$applied" -gt 0 ] && verdict NO "the stand-in $SI refused the pacify ($HOW): HoldupAV $A1, then $A2 after the host's walk; its game logged it refused $applied time(s)"
verdict VOID "HoldupAV stayed $A1 but the VM's log names no refusal ($HOW)"
