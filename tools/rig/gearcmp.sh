#!/bin/bash
# gearcmp.sh [--from host|vm] [--n N] [--wait S] [--again S] [base ...]: does a friend's copy of a leveled NPC wear and carry what
# its owner's game rolled? (docs/DESIGN.md, "Rolled gear")
#   1. The owner's game (--from, the host by default) places N NPCs of each leveled base (dev spawnenemies, 800 u around its
#      player). Each is taken out of all its factions and made unaggressive (console removefromallfactions, setav aggression 0,
#      stopcombat), and so is its copy in the friend's game as soon as it is there: a raider, a gunner and a super mutant of the
#      factions they come with fight each other, and a player's companion (Codsworth) attacked them in both games, so the
#      2026-11-29 run's spawns died within 20 s; and a raider that picked up a dead gunner's laser gun no longer wore its roll.
#      Factionless, nobody is anybody's enemy: they stand and live to be read. Nothing is teleported, the players stand still.
#   2. After --wait s (20 by default: shared, a copy placed, dressed) both games' `gear` lines are read for each living one: the
#      owner's worn and carried lists, the copy's, and the friend's game's copy of the owner's report ("owner's ...: worn= carried=
#      unrolled= match="). Read again --again s later (45 by default): the engine rolls a copy's outfit again or puts the outfit's
#      own items back on when its AI looks at it (RolledGear.h), so a copy that matched at first must still match.
#   3. Each copy: its worn and carried lists against the report, as its game reads them (the same ids), and match=yes (a dressing
#      would change nothing). The owner's lists against the report as well, for the items of Fallout4.esm (the only plugin whose ids
#      both games share whatever the load order: the report is translated, the lists are not). The report's unrolled= items (what
#      the owner's NPC came by in play, which its copy's lists can't give and is never given: RolledGear.h) are said as notes, not
#      differences, and so is the copy's own item worn in the slot of an unrolled one.
# The friend's `net status` gearRolled= before and after (six numbers: dressings, items taken, given, copies left to their own gear,
# given up, looks that found a dressed copy changed since), and its log's "no longer matches its owner's roll" lines, are said.
# Its dressEquips= (the dressings' equips and unequips without the engine's sound/with it) as well: one with its sound is a
# difference, and so is a "ClickWatch: equips happened" warning in its log (the 2026-11-29 run's 41 equips in 10 s, a repeating sound).
# The spawns are disabled and marked for deletion at the end, however the run ends.
# Default bases (Fallout4.esm): 00047162 EncRaider01Melee, 000758AF EncRaider02, 000CE985 EncGunner01, 000EDCC6
# EncSuperMutant01Rifle, 00083AD2 EncTriggerman01. N is 3 by default.
# REPRO: YES when a living copy's lists differ from its owner's (either read), it says match=no, it has no copy in the friend's
# game, or a dressing equipped or unequipped with a sound (dressEquips' second number rose, or ClickWatch warned of equips). NO when every living
# one's copy matches at both reads, quietly. VOID when the scene could not be made: both games not joined, the
# players more than 2000 u apart (the copies would not load: stand together first), nothing placed, every NPC dead before its read.
# Rig rules (AGENTS.md): take rig.lock and back up the ini and session files first (tools/rig/backup.sh); restore after.
cd "$(dirname "$0")" || exit 2
REPRO_NAME=gearcmp
. ./repro/lib.sh
OWNER=host N=3 WAIT=20 AGAIN=45 BASES=()
while [ $# -gt 0 ]; do
	case "$1" in
		--from) OWNER=$2; shift 2 ;;
		--n) N=$2; shift 2 ;;
		--wait) WAIT=$2; shift 2 ;;
		--again) AGAIN=$2; shift 2 ;;
		-h|--help) awk 'NR > 1 && /^#/ { sub(/^# ?/, ""); print; next } NR > 1 { exit }' "$0"; exit 0 ;;
		*) BASES+=("$1"); shift ;;
	esac
done
case "$OWNER" in host|vm) ;; *) echo "usage: gearcmp.sh [--from host|vm] [--n N] [--wait S] [--again S] [base ...]"; exit 2 ;; esac
[ ${#BASES[@]} -eq 0 ] && BASES=(00047162 000758AF 000CE985 000EDCC6 00083AD2)
FRIEND=$(other_game "$OWNER")
run_cap 1200
need_session

# the players must stand together: a copy far from the friend's player has no 3D, and only a loaded copy is dressed
D=$(dist_xy "$(pos_of host)" "$(pos_of vm)")
is_int "$D" || verdict VOID "the players' positions could not be read (dev pos)"
[ "$D" -le 2000 ] || verdict VOID "the players stand $D u apart: put them together first (the copies would not load)"
say "the players stand $D u apart; $OWNER places, $FRIEND holds the copies"

# lst <line> <name>: a list's value in a gear line (field stops at a comma)
lst() { grep -oE "(^| )$2=[^ ]*" <<<"$1" | head -1 | sed 's/^ *[^=]*=//'; }
# set <list>: a comma list (or -) as sorted lines
set_of() { tr ',' '\n' <<<"$1" | grep -E '^[0-9A-F]{8}$' | sort -u; }
# diff_sets <a> <b>: "missing a,b extra c" (b against a), empty when the same
diff_sets() {
	local miss extra
	miss=$(comm -23 <(set_of "$1") <(set_of "$2") | paste -sd, -)
	extra=$(comm -13 <(set_of "$1") <(set_of "$2") | paste -sd, -)
	[ -z "$miss$extra" ] && return 0
	echo "missing ${miss:--} extra ${extra:--}"
}
# esm_only <list>: the Fallout4.esm items of a comma list
esm_only() { set_of "$1" | grep -E '^00' | paste -sd, -; }
# the owner's section of a friend's gear line, and the copy's own part before it
own_part() { sed 's/ | owner.s.*//' <<<"$1"; }
report_part() { grep -oE ' \| owner.s \(player [0-9]+\):.*' <<<"$1"; }
rolled_of() { field "$(dc "$1" 'net status')" gearRolled; }
equips_of() { field "$(dc "$1" 'net status')" dressEquips; }
# calm <game> <ref>: out of every faction and unaggressive, so it fights nobody and nobody fights it (step 1)
calm() { local c; for c in removefromallfactions 'setav aggression 0' stopcombat; do dc "$1" "console $2.$c" >/dev/null; done; }
# unrolled_out <list> <unrolled>: the comma list without the unrolled items
unrolled_out() { comm -23 <(set_of "$1") <(set_of "$2") | paste -sd, -; }

R0=$(rolled_of "$FRIEND")
E0=$(equips_of "$FRIEND")
rmark "$FRIEND" run
say "$FRIEND gearRolled=$R0 dressEquips=$E0 before"

# 1. the NPCs
SPAWNED=()
declare -A BASE_OF  # spawn -> its base
# the spawns gone at the end: disabled at once, and deleted with the cell's next clean-up (markfordelete), however the run ends
remove_all() { local r; for r in "${SPAWNED[@]}"; do dc "$OWNER" "console $r.disable" >/dev/null; dc "$OWNER" "console $r.markfordelete" >/dev/null; done; }
on_end remove_all
for b in "${BASES[@]}"; do
	a=$(dc "$OWNER" "spawnenemies $b $N 800")
	ids=$(lst "$a" ids)
	say "$OWNER spawnenemies $b $N 800: $a"
	[ -z "$ids" ] || [ "$ids" = none ] && continue
	for r in ${ids//,/ }; do
		SPAWNED+=("$r")
		BASE_OF[$r]=$b
		calm "$OWNER" "$r"
	done
done
[ ${#SPAWNED[@]} -gt 0 ] || verdict VOID "nothing was placed (spawnenemies placed none of ${BASES[*]})"
say "placed ${#SPAWNED[@]}: ${SPAWNED[*]}"

# their copies in the friend's game calmed the moment each is there, within --wait
declare -A CALMED  # spawn -> its copy's id in the friend's game
END=$((SECONDS + WAIT))
while [ $SECONDS -lt $END ] && [ ${#CALMED[@]} -lt ${#SPAWNED[@]} ]; do
	for r in "${SPAWNED[@]}"; do
		[ -n "${CALMED[$r]}" ] && continue
		sid=$(field "$(dc "$OWNER" "gear $r")" sid)
		[[ $sid =~ ^[0-9A-F]{8}$ ]] && [ "$sid" != 00000000 ] || continue
		f=$(dc "$FRIEND" "gear $sid")
		# Only its copy: with none yet, `gear` reads the session id as a plain form id, and an NPC of the friend's own with
		# that id (a runtime one of its save) would be taken out of its factions for good. The copy's line names the session
		# id (sid=) and a local id of its own.
		[ "$(field "$f" sid)" = "$sid" ] || continue
		loc=$(field "$f" local)
		[[ $loc =~ ^[0-9A-F]{8}$ ]] && [ "$loc" != "$sid" ] || continue
		calm "$FRIEND" "$loc"
		CALMED[$r]=$loc
	done
	sleep 1
done
say "calmed ${#CALMED[@]} of ${#SPAWNED[@]} copies in $FRIEND's game: ${CALMED[*]}"
[ $SECONDS -lt $END ] && sleep $((END - SECONDS))

# 2-3. the reads
BAD=0 READ=0
# compare <label>: one read of every spawn; BAD counts the copies that differ
compare() {
	local label=$1 r o sid dead f fown frep diffs notes d un own_worn live=0
	say "---- read $label"
	for r in "${SPAWNED[@]}"; do
		o=$(dc "$OWNER" "gear $r")
		sid=$(field "$o" sid)
		dead=$(field "$o" dead)
		if [ "$dead" = true ]; then say "$r (base ${BASE_OF[$r]}): dead, skipped (a dead NPC drops its weapons and is not reported again)"; continue; fi
		if [ -z "$sid" ] || [ "$sid" = 00000000 ]; then say "$r (base ${BASE_OF[$r]}): not shared yet: $o"; BAD=$((BAD + 1)); continue; fi
		f=$(dc "$FRIEND" "gear $sid")
		if grep -q '^error' <<<"$f"; then say "$r as $sid: no copy in $FRIEND's game ($f)"; BAD=$((BAD + 1)); continue; fi
		live=$((live + 1))
		fown=$(own_part "$f"); frep=$(report_part "$f")
		diffs="" notes=""
		if [ -z "$frep" ]; then
			diffs+=" no rolled report in $FRIEND's game;"
		else
			# the owner's unrolled items are not the copy's to have; where one is worn, the copy keeps its own in that slot
			un=$(lst "$frep" unrolled)
			[ -n "$(set_of "$un")" ] && notes+=" unrolled (the owner's NPC came by them in play, never given) $un;"
			own_worn=$(comm -13 <(set_of "$(lst "$frep" worn)") <(set_of "$(lst "$fown" worn)") | paste -sd, -)
			if [ -n "$(comm -12 <(set_of "$un") <(set_of "$(lst "$frep" worn)"))" ] && [ -n "$own_worn" ] &&
				[ "$(set_of "$own_worn" | wc -l)" -le "$(comm -12 <(set_of "$un") <(set_of "$(lst "$frep" worn)") | wc -l)" ]; then
				notes+=" its own worn in an unrolled item's slot $own_worn;"
				own_worn=$(lst "$fown" worn | tr ',' '\n' | grep -vxF -f <(set_of "$own_worn") | paste -sd, -)
			else
				own_worn=$(lst "$fown" worn)
			fi
			d=$(diff_sets "$(unrolled_out "$(lst "$frep" worn)" "$un")" "$own_worn") || true; [ -n "$d" ] && diffs+=" copy worn $d;"
			d=$(diff_sets "$(unrolled_out "$(lst "$frep" carried)" "$un")" "$(lst "$fown" carried)") || true; [ -n "$d" ] && diffs+=" copy carried $d;"
			d=$(diff_sets "$(esm_only "$(lst "$o" worn)")" "$(esm_only "$(lst "$frep" worn)")") || true; [ -n "$d" ] && diffs+=" report worn $d;"
			d=$(diff_sets "$(esm_only "$(lst "$o" carried)")" "$(esm_only "$(lst "$frep" carried)")") || true; [ -n "$d" ] && diffs+=" report carried $d;"
			case "$(field "$frep" match)" in
				yes) ;;
				unloaded) diffs+=" the copy has no 3D (not dressed);" ;;
				own) notes+=" keeps its own gear (a settler or our companion, never dressed);" ;;
				*) diffs+=" match=$(grep -oE 'match=no \([^)]*\)' <<<"$frep");" ;;
			esac
			[ "$(field "$frep" givenUp)" = true ] && diffs+=" given up;"
		fi
		if [ -n "$diffs" ]; then
			BAD=$((BAD + 1))
			say "DIFF $r as $sid (base ${BASE_OF[$r]}):$diffs"
			say "     $OWNER: $o"
			say "     $FRIEND: $f"
		else
			say "same $r as $sid (base ${BASE_OF[$r]}): worn $(lst "$o" worn) carried $(lst "$o" carried) outfit marks $(lst "$fown" marked)"
		fi
		[ -n "$notes" ] && say "     note $r as $sid:$notes"
	done
	READ=$((READ + live))
	say "read $label: $live living copies read"
}
sleep "$WAIT"
compare "after ${WAIT} s"
sleep "$AGAIN"
compare "after $((WAIT + AGAIN)) s"

R1=$(rolled_of "$FRIEND")
E1=$(equips_of "$FRIEND")
say "$FRIEND gearRolled=$R1 after (was $R0: dressings/taken/given/own gear/given up/found changed since)"
say "$FRIEND dressEquips=$E1 after (was $E0: the dressings' equips and unequips without their sound/with it)"
LOUD=0
is_int "${E0#*/}" && is_int "${E1#*/}" && LOUD=$((${E1#*/} - ${E0#*/}))
[ "$LOUD" -gt 0 ] && BAD=$((BAD + 1)) && say "DIFF: $LOUD of the dressings' equips or unequips played the engine's sound (the equip manager refused them)"
CLICKS=$(rsince "$FRIEND" run | grep -ac "ClickWatch: equips happened" || true)
[ "$CLICKS" -gt 0 ] && BAD=$((BAD + 1)) && say "DIFF: $FRIEND's log warned $CLICKS times of repeating equips: $(rsince "$FRIEND" run | grep -a "ClickWatch: equips happened" | tail -1)"
CHANGED=$(rsince "$FRIEND" run | grep -ac "no longer matches its owner's roll" || true)
say "$FRIEND's log: $CHANGED copies found changed after their dressing (and dressed again)"
GAVEUP=$(rsince "$FRIEND" run | grep -ac "is given up on;" || true)
say "$FRIEND's log: $GAVEUP copies given up on (what the engine rolled on top of them taken out)"
rsince "$FRIEND" run | grep -aE "no longer matches its owner's roll|dressed as its owner's game rolled it|is given up on|went with its old one" > "$REPRO_OUT/dressings-$FRIEND.log" || true

[ "$READ" -gt 0 ] || verdict VOID "no living copy was read (every NPC dead or unshared)"
[ "$BAD" -eq 0 ] && verdict NO "every living copy wore and carried what its owner's game rolled, at both reads ($READ reads)"
verdict YES "$BAD of the copy reads differed from their owner's, or dressings were heard (DIFF lines above)"
