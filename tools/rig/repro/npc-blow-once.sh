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
# The raider is kept on the fight (2026-12-05: in two runs it dropped it or walked off, and its molotov's fire burned the VM's
# player for 30 and 98 health with no report): its throwables are taken in both games (removeitem of what it holds at the grenade
# slot, as hits.sh does; an explosion goes off in every game and each game burns its own player, so its fire is no report and
# no blow of the copy either, and it hid the count), it is made foolhardy and very aggressive in both games (setav confidence 4,
# aggression 2: it doesn't run for cover), and before every phase it is told to fight the stand-in there is then (the host's
# game makes a new one after 5 s without the VM's states) again (startcombat), moved
# back to it first (moveto) when it is off it or more than NEAR u away. A phase in which no blow landed is run again once
# (PHASE_TRIES), after the raider is told again. Explosions from the host's game that went off in the VM's during a phase are
# counted from its log (they would hurt its player with no report).
# Phases, each PHASE s, read as fast as the dev channel answers in the VM's game (about every 3 s on the rig): its player's health (dev av), net status' hits (taken=,
# ignored=, and on builds that have them dealt= and npcBlowsOnUs=), its copy of the raider (dev mirror: puppet or acting).
#   plain       the host's game runs the raider: each blow comes once, as the host's report (taken=)
#   stall-host  the host's main thread held STALL s (dev stall): the VM's copy goes silent and acts after 3 s; when the host's
#               game runs again its raider's blows come again while the VM's copy may still act
#   stall-vm    the VM's main thread held STALL_VM s: the host's raider keeps hitting the stand-in, its reports come in a burst.
#               Under 5 s (StateBuffer::STALE_AFTER): past it the host's game deletes the stand-in and makes a new one when the
#               VM's states come back, and the raider loses its target (2026-12-05, an 8 s stall)
#   takeover    the VM's player shoots the raider (dev click; the VM's game takes it over): the VM's copy acts from then on
#   save-vm     (not in the default PHASES) the VM's player quick saves (a real F5, as a player saves; the game's own
#               quick save, as the other F5 repros make): its copy is let go of for the save and mirrored again after it, never
#               acting. The host's raider's blows struck meanwhile must be taken (ignored= stays 0), not counted as the bug's
#               moments. Not a console save: one run inside the console's queued command crashed the VM's game twice right
#               after the save (2026-12-05: an evp the mod queued as the copy was let go of for the save moved the engine's
#               console queue under the command it was running; lib.sh rquicksave). A phase whose save was not written is VOID
# A drop of health with no report taken between two reads is the VM's own copy's blow; one with a report taken is the
# host's. Each phase's line: health lost, reports taken/ignored (and the health they cost, dealt=), the VM's own copies' blows
# (npcBlowsOnUs=, or the drops with no report on a build without it), and the reads between which BOTH kinds landed while
# the VM's copy acted (a blow taken twice: the bug's moments).
# REPRO: YES when a report of the raider's blow was taken while the VM's own copy of it acted and hurt its player (the same
# NPC's blows from both games). NO when no report was taken while the VM's copy acted, and the plain phase's reports were taken
# (hits still land). VOID when the raider never hit the VM's player in the plain phase. With save-vm in PHASES, YES as well when
# a report was ignored in that phase (the save's copy read as acting: the raider's blows landed zero times).
# ONCE: a second line for a build with the dev counts (dealt=, npcBlowsOnUs=): every phase had blows, no report was ignored,
# none was taken while the VM's copy acted, and the health each phase lost is what its reports and its copy's blows cost
# (within 1). Each phase's own line ends in "once: yes", "once: NO (why)" or "once: -" (a build without the counts).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
CELL=${CELL:-CorvegaAssemblyPlant01}; RAIDER=${RAIDER:-0007BCF4}; PHASE=${PHASE:-15}; STALL=${STALL:-8}; STALL_VM=${STALL_VM:-4}
NEAR=${NEAR:-400}; PHASE_TRIES=${PHASE_TRIES:-2}
PHASES=${PHASES:-plain stall-host plain stall-vm plain takeover}
RAIDERS=0001CBED   # RaiderFaction
AV_HEALTH=000002D4
run_cap 1200
need_session

hp() { local v; v=$(dc vm "av 00000014 $AV_HEALTH"); awk -v v="$v" 'BEGIN { if (v ~ /^-?[0-9.]+$/) printf "%.1f", v }'; }
standin_of() { dc "$1" 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2; }
# ns: taken ignored dealt blows blowDamage puppetHitsOnUs ("-" for a field the build has not)
# Asked again (up to 8 times, 1 s apart) while the answer has no hit counts: during the VM's save one came back without them,
# read as "none of the fields", and the phase's sums failed (2026-12-05)
ns() {
	local s k; for k in 1 2 3 4 5 6 7 8; do s=$(dc vm 'net status'); grep -q 'hits: taken=' <<<"$s" && break; sleep 1; done
	local t i d b
	t=$(grep -oE 'hits: taken=[0-9]+' <<<"$s" | cut -d= -f2); i=$(grep -oE ' ignored=[0-9]+ (dealt|mult)=' <<<"$s" | head -1 | grep -oE '[0-9]+')
	d=$(grep -oE ' dealt=[0-9.]+' <<<"$s" | head -1 | cut -d= -f2); b=$(grep -oE 'npcBlowsOnUs=[0-9]+/[0-9.]+' <<<"$s" | cut -d= -f2)
	local b4=${b%%/*} bd=${b#*/} ph; ph=$(grep -oE 'puppetHitsOnUs=[0-9]+' <<<"$s" | cut -d= -f2)
	echo "${t:-0} ${i:-0} ${d:--} ${b4:--} ${bd:--} ${ph:-0}"
}
# num <word>: the word when it is a whole number, else 0 (a field the build has not)
num() { [[ $1 =~ ^[0-9]+$ ]] && echo "$1" || echo 0; }
# snap: the VM player's health (SH) and its hit counts (SN) read together: the counts, the health, the counts again, until the
# two count reads agree (up to 5 tries), so no report lands between the health and its counts. A report taken between a phase's
# health read and its counts read was once a drop "with no report" (2026-12-05, 19:13:58)
snap() {
	local a b k; for k in 1 2 3 4 5; do a=$(ns); SH=$(hp); b=$(ns); [ "$a" = "$b" ] && [ -n "$SH" ] && break; done
	SN=$b
}
acts() { local m; m=$(dc vm "mirror $RAIDER"); grep -q 'mirror=true' <<<"$m" && grep -q 'registered=true' <<<"$m" && echo puppet || echo acts; }   # registered: a puppet mirrored from the runner's states

say "set-up: both games to SanctuaryExt, then the host's game to $CELL first and the VM's after (console coc), so the host's runs the raiders"
enter_both SanctuaryExt 14; sleep 8
dc host "console coc $CELL" >/dev/null; sleep 8; wait_ingame host 60; sleep 10
dc vm "console coc $CELL" >/dev/null; sleep 8; wait_ingame vm 60; sleep 10
dc host 'god on' >/dev/null; dc vm 'god off' >/dev/null
dc vm 'god off' | grep -q 'god=false' || verdict VOID "the VM's god mode would not go off"
P=$(standin_of host); [ -n "$P" ] || verdict VOID "the host's game has no stand-in for the VM's player"
O=$(field "$(dc host "ghosts $RAIDER")" owner); say "the host's game: raider $RAIDER owner=$O (1 = the host's game), the VM's stand-in $P"
[ "$(field "$(dc host "combat $RAIDER")" dead)" = true ] && verdict VOID "raider $RAIDER is dead in the host's game (a run before killed it): start the games again"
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
# disarm: the raider's throwables taken in both games, the host's first (its gear is the copy's); prints what was taken. Which:
# what either game shows at its grenade slot (dev `equipped`: @2) and THROWABLES (the molotov it carries at Corvega). The slot
# alone missed a stack it carried unequipped (2026-12-05: none held at the host's slot, 1 molotov in its inventory, and its
# copy held one at the slot), so each is counted (dev `count`) and taken until none is left
THROWABLES=${THROWABLES:-0010C3C6}
disarm() {
	local g k x n ids out=""
	ids=$( { for g in host vm; do dc $g "equipped $RAIDER" | grep -oE '[0-9A-F]{8}@2([( ]|$)' | cut -c1-8; done; tr ' ' '\n' <<<"$THROWABLES"; } | grep . | sort -u)
	for x in $ids; do
		for g in host vm; do
			for k in 1 2 3; do
				n=$(dc $g "count $RAIDER $x" | grep -oE -- '-?[0-9]+' | tail -1)
				{ is_int "$n" && [ "$n" -gt 0 ]; } || break
				dc $g "console $RAIDER.removeitem $x 100" >/dev/null; out="$out $g:$x($n)"; sleep 0.5
			done
			{ is_int "$n" && [ "$n" -gt 0 ]; } && out="$out $g:$x-still-$n"
		done
	done
	echo "${out# }"
}
# standin: the VM's player's stand-in in the host's game now (P). The host's game deletes it when the VM's states stop for 5 s
# and makes a new one, with a new form ID, when they come back (an 8 s stall did, 2026-12-05): the raider was then sent to the
# old one, 1600 u off, and the phases after it had no blow. Read again before every phase; said when it changed
standin() {
	local p; p=$(standin_of host)
	[ -n "$p" ] && [ "$p" != "$P" ] && { say "  the host's game has a new stand-in for the VM's player: $p (was $P)"; P=$p; }
	return 0
}
xy_of() { local r; r=$(dc "$1" "refinfo $2"); echo "$(field "$r" x) $(field "$r" y)"; }
# retell [force]: in the host's game, the raider told to fight the stand-in (startcombat); moved back to it first (moveto)
# when it fights something else, is more than NEAR u from it, or with force. Prints what was done (console set-up).
retell() {
	local d t; d=$(dist_xy "$(xy_of host "$RAIDER")" "$(xy_of host "$P")"); t=$(field "$(dc host "combat $RAIDER")" target)
	if [ -n "$1" ] || [ "$t" != "$P" ] || ! is_int "$d" || [ "$d" -gt "$NEAR" ]; then
		dc host "console $RAIDER.stopcombat" >/dev/null; dc host "console $RAIDER.moveto $P" >/dev/null; sleep 1
		dc host "console $RAIDER.startcombat $P" >/dev/null
		echo "moved back to the stand-in (moveto; it was ${d:-?} u off, fighting ${t:-nothing}) and told to fight it (startcombat)"
	else
		dc host "console $RAIDER.startcombat $P" >/dev/null
		echo "told to fight the stand-in again (startcombat; it was $d u off, on it)"
	fi
}
say "set-up: raider $RAIDER's throwables taken in both games (removeitem): $(disarm | sed 's/^$/none held/')"
for g in host vm; do dc $g "console $RAIDER.setav confidence 4" >/dev/null; dc $g "console $RAIDER.setav aggression 2" >/dev/null; done
say "set-up: raider $RAIDER made foolhardy and very aggressive in both games (setav confidence 4, aggression 2)"
on_end dc host "console $RAIDER.setrestrained 0"   # the takeover holds it still for its shots
on_end dc vm "console $RAIDER.setrestrained 0"
say "set-up: raider $RAIDER moved to the VM's stand-in in the host's game (moveto) and told to fight it (startcombat)"
dc host "console $RAIDER.stopcombat" >/dev/null; dc host "console $RAIDER.moveto $P" >/dev/null; sleep 1; dc host "console $RAIDER.startcombat $P" >/dev/null   # stopcombat first: still on the host's player, it kept it (2026-12-05)
say "set-up: the raider's health raised by 2000 and filled in the host's game (modav, restoreav: one run after another in the same game wore it down until the takeover's shots killed it), so the VM's shots never kill it; the VM's player armed (10mm pistol: additem, equipitem, dev draw on)"
dc host "console $RAIDER.modav health 2000" >/dev/null; dc host "console $RAIDER.restoreav health 10000" >/dev/null; on_end dc host "console $RAIDER.modav health -2000"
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
	say "set-up: no blow yet; the raider $(retell force)"
done
scene_live "a report of the raider's blow on the VM's stand-in is taken in the VM's game" 20 _hit

BUG=0; TAKEN_PLAIN=0; SAVE_IGNORED=0
# phase <name>: samples for PHASE s (plus the stall), one line of what came of them
phase() {
	local name=$1 h0 h1 n0 n1 a end lost=0 own=0 both=0 rep=0
	local f=$REPRO_OUT/phase-$name-$SECONDS.tsv
	dc vm 'console player.restoreav health 10000' >/dev/null; sleep 0.3
	snap; h0=$SH; n0=$SN; end=$((SECONDS + PHASE))
	case "$name" in
	stall-host) say "  the host's main thread held $STALL s (dev stall)"; (dc host "stall $STALL" >/dev/null &); end=$((end + STALL)) ;;
	stall-vm) say "  the VM's main thread held $STALL_VM s (dev stall)"; (dc vm "stall $STALL_VM" >/dev/null &); end=$((end + STALL_VM)) ;;
	takeover)
		local k o
		# held still for the shots (console setrestrained in the host's game, set-up): moving about it took none of 6 shots in
		# three runs (2026-12-05, they hit the scenery), so the VM's game never took it over. Let go in both games after
		dc host "console $RAIDER.setrestrained 1" >/dev/null; sleep 1.5
		for k in 1 2 3 4 5 6 7 8; do
			dc vm "turnto $RAIDER 300 aim" >/dev/null; sleep 0.5; dc vm "click 120" >/dev/null; sleep 1
			o=$(field "$(dc host "ghosts $RAIDER")" owner); [ "$o" = 2 ] && break
		done
		for g in host vm; do dc $g "console $RAIDER.setrestrained 0" >/dev/null; done
		say "  the VM's player shot the raider $k time(s) (dev turnto and click: real fire; it was held still for them: setrestrained); who runs it now: player $o (2 = the VM's game)"
		[ "$o" = 2 ] || say "  note: the VM's game did not take the raider over"
		;;
	save-vm)
		# in the background, as the phase reads on through the save; its line is looked for after the phase
		say "  the VM's player quick saves (a real F5)"; rmark vm save; (rkey vm $VK_F5 80 &) ;;
	esac
	CALL_PH+=("$PH_N")   # this call's restoreav opens its stretch of the VM's log (the explosions count below)
	local hp_a=$h0 n_a=$n0
	while [ $SECONDS -lt "$end" ]; do
		sleep 0.25
		snap; h1=$SH; n1=$SN; a=$(acts)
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
	snap; lost=$(awk -v a="$h0" -v b="$SH" 'BEGIN { printf "%.0f", a - b }')
	read -r t0 i0 d0 b0 bd0 p0 <<<"$n0"; read -r t1 i1 d1 b1 bd1 p1 <<<"$SN"
	local dealt="-" blows="-"
	[ "$d0" != - ] && dealt=$(awk -v a="$d0" -v b="$d1" 'BEGIN { printf "%.0f", b - a }')
	[ "$b0" != - ] && blows="$((b1 - b0)) ($(awk -v a="$bd0" -v b="$bd1" 'BEGIN { printf "%.0f", b - a }') health)"
	say "$name: health lost $lost; reports taken $((t1 - t0)) costing ${dealt}, ignored $((i1 - i0)); the VM's own copies' blows ${blows} (drops with no report: $own); puppet replays on it $((p1 - p0)); reports taken while its own copy of the raider acted: $both"
	[ "$name" = plain ] && TAKEN_PLAIN=$((TAKEN_PLAIN + t1 - t0))
	local ownb; ownb=${blows%% *}; [ "$ownb" = - ] && ownb=$own
	# once (a build with the dev counts): blows landed, each once. A report is ignored by design only while the VM's copy acts or
	# for 1 s after (stall-host, takeover); in any other phase an ignored one is a blow lost
	local once="-" why="" owndmg cost
	if [ "$d0" != - ] && [ "$b0" != - ]; then
		owndmg=$(awk -v a="$bd0" -v b="$bd1" 'BEGIN { printf "%.1f", b - a }'); cost=$(awk -v d="$dealt" -v o="$owndmg" 'BEGIN { printf "%.0f", d + o }')
		[ $((t1 - t0 + b1 - b0)) -gt 0 ] || why="no blow landed"
		case "$name" in stall-host|takeover) ;; *) [ $((i1 - i0)) -eq 0 ] || why="$why${why:+, }$((i1 - i0)) report(s) ignored while its copy was a puppet" ;; esac
		[ "$both" -eq 0 ] || why="$why${why:+, }$both report(s) taken while its copy acted"
		awk -v l="$lost" -v c="$cost" 'BEGIN { d = l - c; exit !(d > 1 || d < -1) }' && why="$why${why:+, }health lost $lost but its blows cost $cost"
		once=yes; [ -n "$why" ] && once="NO ($why)"
	fi
	say "  $name: once: $once"
	PH_NAMES[PH_N]=$name; PH_ONCE[PH_N]=$once
	# A save's copy reads as acting for the frames it is let go of, never acting: its reports are taken by design, no bug's moment
	if [ "$name" = save-vm ]; then
		local saved; saved=$(rsince vm save | grep -E 'Save: .* written \(' | tail -1 | cut -c1-160)
		[ -n "$saved" ] || verdict VOID "the VM's quick save (a real F5) was not written in the save phase: it tested nothing (key: $(dc vm focus | cut -c1-80))"
		say "  save-vm: $saved"
		SAVE_IGNORED=$((SAVE_IGNORED + i1 - i0))
	else
		[ "$both" -gt 0 ] && [ "$ownb" -gt 0 ] && BUG=$((BUG + both))
	fi
	# 1: no blow landed (no report taken, none of its copy's, no health lost): the caller may run the phase again
	[ $((t1 - t0)) -gt 0 ] || [ "$(num "$ownb")" -gt 0 ] || [ "$own" -gt 0 ] || [ "$lost" -gt 0 ]
}
PH_NAMES=(); PH_ONCE=(); PH_N=0; CALL_PH=()
for p in $PHASES; do
	for try in $(seq 1 "$PHASE_TRIES"); do
		# kept on the stand-in in the game that runs it, the one there is now (standin): it drops a fight and walks off now and
		# then. Told again before every phase (console set-up), not while the VM's game runs it (after a takeover)
		standin
		if [ "$(field "$(dc host "ghosts $RAIDER")" owner)" = 1 ]; then
			if [ "$try" -gt 1 ]; then say "set-up: before $p, the raider $(retell force)"; else say "set-up: before $p, the raider $(retell)"; fi
			sleep 2
		fi
		phase "$p" && break
		[ "$try" -lt "$PHASE_TRIES" ] && say "  $p: no blow landed; the phase is run again"
	done
	PH_N=$((PH_N + 1))   # a phase run again keeps its last try's line
	# both games still up: the VM's game crashed in the engine's console right after the save phase's save (2026-12-05 19:14:36),
	# and the run went on reading nothing for minutes
	for g in host vm; do wait_for 20 eval "dc $g status | grep -q ingame=" || verdict VOID "$g's game no longer answers after the $p phase (crashed or closed): see its crash log"; done
done
rsince vm all > "$REPRO_OUT/run-vm.log"; rsince host all > "$REPRO_OUT/run-host.log"
say "VM log: reports taken $(grep -c 'Session: a hit by .* taken (' "$REPRO_OUT/run-vm.log"), ignored $(grep -c 'Session: a hit by .* ignored' "$REPRO_OUT/run-vm.log"), own copies' blows $(grep -c 'our player was hit by .* acting here' "$REPRO_OUT/run-vm.log"), let go to its own AI $(grep -c "$RAIDER runs its own AI here" "$REPRO_OUT/run-vm.log")"
# explosions from the host's game set off in the VM's, per phase call: each call opens with its restoreav (the set-up's is
# before the log's mark; one before the first phase is counted as "before"). An explosion burns the VM's player there with no
# report, and its fire outlasts the phase it went off in (the 30 health of 2026-12-05 was a molotov's thrown 3 s before the
# phase), so a run with any is no clean count
EXPL=($(awk '/DevCommands: console player.restoreav health 10000/ { k++ } /WeaponFire: explosion [0-9A-F]+ radius .* from player [0-9]+: set off/ { n[k + 0]++ }
	END { for (i = 0; i <= k; i++) printf "%d ", n[i] + 0 }' "$REPRO_OUT/run-vm.log"))
EXPL_ALL=0; for e in "${EXPL[@]}"; do EXPL_ALL=$((EXPL_ALL + e)); done
declare -A PH_EXPL
for c in "${!CALL_PH[@]}"; do PH_EXPL[${CALL_PH[$c]}]=${EXPL[$((c + 1))]:-?}; done
ALL_ONCE=1; SUMMARY=""
for i in "${!PH_NAMES[@]}"; do
	o=${PH_ONCE[$i]}; [ "$o" = yes ] || ALL_ONCE=0
	SUMMARY="$SUMMARY${SUMMARY:+; }${PH_NAMES[$i]} $o (explosions ${PH_EXPL[$i]:-?})"
done
say "phases: $SUMMARY; explosions before the first phase: ${EXPL[0]:-0}"
if [ "${PH_ONCE[0]:--}" = - ]; then say "ONCE: - (this build has no dev counts of the health its blows cost; explosions in the run: $EXPL_ALL)"
elif [ "$ALL_ONCE" = 1 ] && [ "$EXPL_ALL" = 0 ]; then say "ONCE: yes - every phase had blows, and each landed once at its own cost, none ignored outside the copy's own fight; no explosion"
else say "ONCE: NO - see the phases above (explosions in the run: $EXPL_ALL)"; fi
say "host log: blows on stand-ins left out (not ours) $(grep -oE 'standInHitsNotOurs=[0-9]+' <<<"$(dc host 'net status')"), server relays refused $(grep -c 'not the runner\|from its runner' "$REPRO_OUT/run-host.log")"
[ "$TAKEN_PLAIN" -gt 0 ] || verdict VOID "no report of the raider's blows was taken in the plain phases: the scene did not happen"
[ "$SAVE_IGNORED" -gt 0 ] && verdict YES "the VM's game ignored $SAVE_IGNORED report(s) of the raider's blows around its save, while its copy never acted"
[ "$BUG" -gt 0 ] && verdict YES "the VM's player took $BUG report(s) of the raider's blows from the host's game while its own copy of the raider acted and hurt it in the same phase"
verdict NO "no report was taken while the VM's own copy acted; the plain phases' reports were taken ($TAKEN_PLAIN)"
