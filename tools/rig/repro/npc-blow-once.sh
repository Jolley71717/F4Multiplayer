#!/bin/bash
# npc-blow-once.sh: an NPC one game runs fights the other game's player; how much of each of its blows that player takes, while
# who runs it changes (specs/tla/NpcAttack.tla, #833). Up to 0.29.3 a player could take an NPC's blows twice: once from their
# own game's copy of it (when that copy acts: nobody runs the NPC, or its runner's states went silent and the copy was let go
# to its own AI) and once more as the runner's game's report of the same NPC's blow on their stand-in.
#
# Scene (set-up by console, said so where it happens): both games coc to SanctuaryExt, then the host's game to CELL first and
# the VM's after it, so the host's game runs the raiders there. The host's player has god mode and is put in the raiders'
# faction (they leave it for the stand-in, as npc-hit-on-player.sh found); every other living NPC within 5000 u is restrained in
# both games (setrestrained: a restrained actor never attacks); the raider RAIDER is moved to the VM's stand-in in the host's
# game (moveto) and told to fight it (startcombat). The VM's player has god mode off and 3000 more health (modav), restored
# by console between phases (restoreav) so it never goes down.
# Phases, each PHASE s, read as fast as the dev channel answers in the VM's game (about every 3 s on the rig): its player's health (dev av), net status' hits (taken=,
# ignored=, and on builds that have them dealt= and npcBlowsOnUs=), its copy of the raider (dev mirror: puppet or acting).
#   plain       the host's game runs the raider: each blow comes once, as the host's report (taken=)
#   stall-host  the host's main thread held STALL s (dev stall): the VM's copy goes silent and acts after 3 s; when the host's
#               game runs again its raider's blows come again while the VM's copy may still act
#   stall-vm    the VM's main thread held STALL s: the host's raider keeps hitting the stand-in, its reports come in a burst
#   takeover    the VM's player shoots the raider (dev click; the VM's game takes it over): the VM's copy acts from then on
#   save-vm     (not in the default PHASES) the VM's game saves (console save SAVE_NAME, one throwaway save overwritten each
#               run): its copy is let go of for the save and mirrored again after it, never acting. The host's raider's
#               blows struck meanwhile must be taken (ignored= stays 0), not counted as the bug's moments
# A drop of health with no report taken between two reads is the VM's own copy's blow; one with a report taken is the
# host's. Each phase's line: health lost, reports taken/ignored (and the health they cost, dealt=), the VM's own copies' blows
# (npcBlowsOnUs=, or the drops with no report on a build without it), and the reads between which BOTH kinds landed while
# the VM's copy acted (a blow taken twice: the bug's moments).
# REPRO: YES when a report of the raider's blow was taken while the VM's own copy of it acted and hurt its player (the same
# NPC's blows from both games). NO when no report was taken while the VM's copy acted, and the plain phase's reports were taken
# (hits still land). VOID when the raider never hit the VM's player in the plain phase. With save-vm in PHASES, YES as well when
# a report was ignored in that phase (the save's copy read as acting: the raider's blows landed zero times).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
CELL=${CELL:-CorvegaAssemblyPlant01}; RAIDER=${RAIDER:-0007BCF4}; PHASE=${PHASE:-15}; STALL=${STALL:-8}
PHASES=${PHASES:-plain stall-host plain stall-vm plain takeover}
SAVE_NAME=${SAVE_NAME:-f4mp_repro_npc_blow_once}
RAIDERS=0001CBED   # RaiderFaction
AV_HEALTH=000002D4
run_cap 1200
need_session

hp() { local v; v=$(dc vm "av 00000014 $AV_HEALTH"); awk -v v="$v" 'BEGIN { if (v ~ /^-?[0-9.]+$/) printf "%.1f", v }'; }
standin_of() { dc "$1" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2; }
# ns: taken ignored dealt blows blowDamage puppetHitsOnUs ("-" for a field the build has not)
ns() {
	local s; s=$(dc vm 'net status')
	local t i d b
	t=$(grep -oE 'hits: taken=[0-9]+' <<<"$s" | cut -d= -f2); i=$(grep -oE ' ignored=[0-9]+ (dealt|mult)=' <<<"$s" | head -1 | grep -oE '[0-9]+')
	d=$(grep -oE ' dealt=[0-9.]+' <<<"$s" | head -1 | cut -d= -f2); b=$(grep -oE 'npcBlowsOnUs=[0-9]+/[0-9.]+' <<<"$s" | cut -d= -f2)
	local b4=${b%%/*} bd=${b#*/} ph; ph=$(grep -oE 'puppetHitsOnUs=[0-9]+' <<<"$s" | cut -d= -f2)
	echo "${t:-0} ${i:-0} ${d:--} ${b4:--} ${bd:--} ${ph:-0}"
}
# num <word>: the word when it is a whole number, else 0 (a field the build has not)
num() { [[ $1 =~ ^[0-9]+$ ]] && echo "$1" || echo 0; }
acts() { local m; m=$(dc vm "mirror $RAIDER"); grep -q 'mirror=true' <<<"$m" && grep -q 'registered=true' <<<"$m" && echo puppet || echo acts; }   # registered: a puppet mirrored from the runner's states

say "set-up: both games to SanctuaryExt, then the host's game to $CELL first and the VM's after (console coc), so the host's runs the raiders"
enter_both SanctuaryExt 14; sleep 8
dc host "console coc $CELL" >/dev/null; sleep 8; wait_ingame host 60; sleep 10
dc vm "console coc $CELL" >/dev/null; sleep 8; wait_ingame vm 60; sleep 10
dc host 'god on' >/dev/null; dc vm 'god off' >/dev/null
dc vm 'god off' | grep -q 'god=false' || verdict VOID "the VM's god mode would not go off"
P=$(standin_of host); [ -n "$P" ] || verdict VOID "the host's game has no stand-in for the VM's player"
O=$(field "$(dc host "ghosts $RAIDER")" owner); say "the host's game: raider $RAIDER owner=$O (1 = the host's game), the VM's stand-in $P"
dc vm 'console player.modav health 3000' >/dev/null; dc vm 'console player.restoreav health 10000' >/dev/null
on_end dc vm 'god on'
on_end dc vm 'console player.modav health -3000'
dc host "console player.addtofaction $RAIDERS 1" >/dev/null
on_end dc host "console player.removefromfaction $RAIDERS"
QUIET=$(dc host "actors 5000" | grep -oE "[0-9A-F]{8} '[^']*' dead=false" | cut -c1-8 | grep -vE "^(FF|00000014|$RAIDER)")
for r in $QUIET; do for g in host vm; do dc "$g" "console $r.setrestrained 1" >/dev/null; dc "$g" "console $r.stopcombat" >/dev/null; done; done
say "set-up: the host's player in the raiders' faction (addtofaction); the other NPCs within 5000 u restrained in both games (setrestrained): $(wc -w <<<"$QUIET") of them"
free_quiet() { local r g; for r in $QUIET; do for g in host vm; do dc "$g" "console $r.setrestrained 0" >/dev/null; done; done; }
on_end free_quiet
say "set-up: raider $RAIDER moved to the VM's stand-in in the host's game (moveto) and told to fight it (startcombat)"
dc host "console $RAIDER.stopcombat" >/dev/null; dc host "console $RAIDER.moveto $P" >/dev/null; sleep 1; dc host "console $RAIDER.startcombat $P" >/dev/null   # stopcombat first: still on the host's player, it kept it (2026-12-05)
say "set-up: the raider's health raised to 2000 in the host's game (modav), so the VM's shots never kill it; the VM's player armed (10mm pistol: additem, equipitem, dev draw on)"
dc host "console $RAIDER.modav health 2000" >/dev/null; on_end dc host "console $RAIDER.modav health -2000"
dc vm "console player.additem 00004822 1" >/dev/null; dc vm "console player.additem 0001F276 300" >/dev/null; dc vm "console player.equipitem 00004822" >/dev/null; sleep 2; dc vm 'draw on' >/dev/null
on_end dc vm 'draw off'
dc vm 'log level debug' >/dev/null; dc host 'log level debug' >/dev/null
on_end dc vm 'log level info'
on_end dc host 'log level info'
rmark vm all; rmark host all
_hit() { local t; t=$(ns | cut -d' ' -f1); is_int "$t" && [ "$t" -gt "${T0:-0}" ]; }
T0=$(ns | cut -d' ' -f1)
# told again up to 3 times: it can stay on the host's player, or out of reach (VOID twice, 2026-12-05)
for try in 1 2; do
	wait_for 15 _hit && break
	say "set-up: no blow yet; the raider moved to the stand-in again and told to fight it (stopcombat, moveto, startcombat)"
	dc host "console $RAIDER.stopcombat" >/dev/null; dc host "console $RAIDER.moveto $P" >/dev/null; sleep 1; dc host "console $RAIDER.startcombat $P" >/dev/null
done
scene_live "a report of the raider's blow on the VM's stand-in is taken in the VM's game" 20 _hit

BUG=0; TAKEN_PLAIN=0; SAVE_IGNORED=0
# phase <name>: samples for PHASE s (plus the stall), one line of what came of them
phase() {
	local name=$1 h0 h1 n0 n1 a end lost=0 own=0 both=0 rep=0
	local f=$REPRO_OUT/phase-$name-$SECONDS.tsv
	dc vm 'console player.restoreav health 10000' >/dev/null; sleep 0.3
	h0=$(hp); n0=$(ns); end=$((SECONDS + PHASE))
	case "$name" in
	stall-host) say "  the host's main thread held $STALL s (dev stall)"; (dc host "stall $STALL" >/dev/null &); end=$((end + STALL)) ;;
	stall-vm) say "  the VM's main thread held $STALL s (dev stall)"; (dc vm "stall $STALL" >/dev/null &); end=$((end + STALL)) ;;
	takeover)
		local k o
		for k in 1 2 3 4 5 6; do
			dc vm "turnto $RAIDER 200 aim" >/dev/null; sleep 0.3; dc vm "click 120" >/dev/null; sleep 1
			o=$(field "$(dc host "ghosts $RAIDER")" owner); [ "$o" = 2 ] && break
		done
		say "  the VM's player shot the raider $k time(s) (dev turnto and click: real fire); who runs it now: player $o (2 = the VM's game)"
		[ "$o" = 2 ] || say "  note: the VM's game did not take the raider over"
		;;
	save-vm) say "  the VM's game saves (console save $SAVE_NAME: a throwaway save, overwritten each run)"; (dc vm "console save $SAVE_NAME" >/dev/null &) ;;
	esac
	local hp_a=$h0 n_a=$n0
	while [ $SECONDS -lt "$end" ]; do
		sleep 0.25
		h1=$(hp); n1=$(ns); a=$(acts)
		[ -n "$h1" ] || continue
		printf '%s\t%s\t%s\t%s\n' "$(date +%T.%N | cut -c1-12)" "$h1" "$n1" "$a" >> "$f"
		local dt dh ob
		dt=$(( $(num "$(cut -d' ' -f1 <<<"$n1")") - $(num "$(cut -d' ' -f1 <<<"$n_a")") ))
		dh=$(awk -v a="$hp_a" -v b="$h1" 'BEGIN { d = a - b; print (d > 0.5) ? 1 : 0 }')
		ob=$(( $(num "$(cut -d' ' -f4 <<<"$n1")") - $(num "$(cut -d' ' -f4 <<<"$n_a")") ))
		[ "$dt" -gt 0 ] && rep=$((rep + dt))
		if [ "$dh" = 1 ] && [ "$dt" -le 0 ]; then own=$((own + 1)); fi
		if [ "$a" = acts ] && [ "$dt" -gt 0 ]; then both=$((both + dt)); fi
		hp_a=$h1; n_a=$n1
	done
	lost=$(awk -v a="$h0" -v b="$(hp)" 'BEGIN { printf "%.0f", a - b }')
	read -r t0 i0 d0 b0 bd0 p0 <<<"$n0"; read -r t1 i1 d1 b1 bd1 p1 <<<"$(ns)"
	local dealt="-" blows="-"
	[ "$d0" != - ] && dealt=$(awk -v a="$d0" -v b="$d1" 'BEGIN { printf "%.0f", b - a }')
	[ "$b0" != - ] && blows="$((b1 - b0)) ($(awk -v a="$bd0" -v b="$bd1" 'BEGIN { printf "%.0f", b - a }') health)"
	say "$name: health lost $lost; reports taken $((t1 - t0)) costing ${dealt}, ignored $((i1 - i0)); the VM's own copies' blows ${blows} (drops with no report: $own); puppet replays on it $((p1 - p0)); reports taken while its own copy of the raider acted: $both"
	[ "$name" = plain ] && TAKEN_PLAIN=$((TAKEN_PLAIN + t1 - t0))
	local ownb; ownb=${blows%% *}; [ "$ownb" = - ] && ownb=$own
	# A save's copy reads as acting for the frames it is let go of, never acting: its reports are taken by design, no bug's moment
	if [ "$name" = save-vm ]; then
		SAVE_IGNORED=$((SAVE_IGNORED + i1 - i0))
		return 0
	fi
	[ "$both" -gt 0 ] && [ "$ownb" -gt 0 ] && BUG=$((BUG + both))
	return 0
}
for p in $PHASES; do
	# still on the stand-in in the game that runs it: it drops a fight and walks off now and then (1600 u off after the VM's
	# stall, 2026-12-05): moved back to the stand-in (console moveto, set-up) and told again
	if [ "$(field "$(dc host "ghosts $RAIDER")" owner)" = 1 ] && ! dc host "combat $RAIDER" | grep -q "target=$P"; then
		say "set-up: the raider had left the stand-in; moved back to it (moveto) and told to fight it again (startcombat)"
		dc host "console $RAIDER.stopcombat" >/dev/null; dc host "console $RAIDER.moveto $P" >/dev/null; sleep 1; dc host "console $RAIDER.startcombat $P" >/dev/null; sleep 2
	fi
	phase "$p"
done
rsince vm all > "$REPRO_OUT/run-vm.log"; rsince host all > "$REPRO_OUT/run-host.log"
say "VM log: reports taken $(grep -c 'Session: a hit by .* taken (' "$REPRO_OUT/run-vm.log"), ignored $(grep -c 'Session: a hit by .* ignored' "$REPRO_OUT/run-vm.log"), own copies' blows $(grep -c 'our player was hit by .* acting here' "$REPRO_OUT/run-vm.log"), let go to its own AI $(grep -c "$RAIDER runs its own AI here" "$REPRO_OUT/run-vm.log")"
say "host log: blows on stand-ins left out (not ours) $(grep -oE 'standInHitsNotOurs=[0-9]+' <<<"$(dc host 'net status')"), server relays refused $(grep -c 'not the runner\|from its runner' "$REPRO_OUT/run-host.log")"
[ "$TAKEN_PLAIN" -gt 0 ] || verdict VOID "no report of the raider's blows was taken in the plain phases: the scene did not happen"
[ "$SAVE_IGNORED" -gt 0 ] && verdict YES "the VM's game ignored $SAVE_IGNORED report(s) of the raider's blows around its save, while its copy never acted"
[ "$BUG" -gt 0 ] && verdict YES "the VM's player took $BUG report(s) of the raider's blows from the host's game while its own copy of the raider acted and hurt it in the same phase"
verdict NO "no report was taken while the VM's own copy acted; the plain phases' reports were taken ($TAKEN_PLAIN)"
