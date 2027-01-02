#!/bin/bash
# raid-gang.sh <before|goal|rejoin|calm|near|fight|over>: the gang of the host's raid as the friend sees it, before the fight and in it. For
# plans/raid-gang.plan, after nuka-raid.sh's own and raid steps: both players at Tenpines Bluff, the raid agreed, no attack yet.
#   before  (after own, before raid) what goal and the steps after it are compared with
#   goal    the friend is told the raid's first goal, once, and has neither its quest nor another faction
#   rejoin  the friend leaves and comes back: the goal that is still open is told again, once
#   calm    each raider, the spokesperson and each hired defender is shared, and the friend's game has one living copy of each
#   near    the friend stands among them for a minute and presses E at one raider and at one defender: nobody fights, and the raid is as it was
#   fight   the attack: each goes on as the spawn it was, and one who falls for the host falls for the friend; the friend is told the attack's goal
#   over    the raid is won and over: the friend is told so, and no copy stands whose raider the host's game has no more
# By console: the friend's moves beside one of them, the attack (stage 50) and the flag (105). Real: the walk to them, the E, the gang's fight.
# Exit 0: as said above. 1 (YES): the mod's fault. 2 (VOID): the scene could not be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
REPRO_YES_EXIT=1
KEEP=${PLAN_OUT:-$REPRO_OUT}
run_cap 900
need_session

for NUKA in 06 04 05 03 07 02 01 08; do dc host "stages ${NUKA}00DB37" | grep -q 'stages=23' && break; NUKA=; done
[ -n "$NUKA" ] || verdict VOID "the raid's quest is not in the host's game: is Nuka-World loaded?"
QUEST=${NUKA}00DB37
stages() { dc host "stages $QUEST" | grep -oE 'done\([0-9]+\)=[0-9,]+' | cut -d= -f2; }
done_in() { stages | tr ',' '\n' | grep -qx "$1"; }

# The host's lines of this raid's people: "<their id> <the alias that made them> <spawn id> <spokesperson|one> <calm?>"
told() { rlog host | grep -E "Spawns: sharing [0-9A-F]{8} \(base [0-9A-F]{8}\) as [0-9A-F]{8}, (the spokesperson|one) of our raid $QUEST from alias [0-9]+" |
	sed -E 's/.*sharing ([0-9A-F]{8}) .* as ([0-9A-F]{8}), (the )?(spokesperson|one) of our raid [0-9A-F]{8} from alias ([0-9]+)(.*)/\1 \5 \2 \4\6/; s/ \(calm\)$/ calm/'; }
# Those shared under two spawn ids (a report the server never answered is sent, and logged, again under the same one)
twice() { told | awk '{ print $1, $3 }' | sort -u | cut -d' ' -f1 | uniq -d | tr '\n' ' '; }
gang() { cat "$KEEP/gang.txt" 2>/dev/null; }
# The friend's copy of a spawn, by the spawn id ("describe" takes one): its own id there
copy_of() { dc vm "describe $1" | grep -v '^error' | grep -oE '[0-9A-F]{8}' | head -1; }
stands() { local r; r=$(dc "$1" "combat $2"); [ "$(field "$r" dead)" = false ]; }
all_copied() { local l b s k c; while read -r l b s k c <&3; do MISSING=$s; stands vm "$(copy_of "$s")" || return 1; done 3< <(gang); MISSING=""; }
fighting() { [ "$(field "$(dc "$1" "combat $2")" inCombat)" = true ]; }
# a copy that fights the friend's own player
at_friend() { local r; r=$(dc vm "combat $1"); [ "$(field "$r" inCombat)" = true ] && [ "$(field "$r" target)" = 00000014 ]; }
# hostile to that game's own player
against() { [ "$(field "$(dc "$1" "ghosts $2")" hostile)" = true ]; }
copies() { cat "$KEEP/copies.txt" 2>/dev/null; }   # "<the host's> <spawn id> <the friend's copy> <the alias> <spokesperson|one>"
# Who of them fights in the host's game, or is the friend's enemy in theirs ("" when nobody). A copy's own inCombat says nothing: a blow it took
# sets it, and the engine never runs its fight to an end (NpcSync, Puppets), so for the friend it counts only with them as the target.
trouble() { local l s c b k; while read -r l s c b k <&3; do fighting host "$l" && echo "$l fights in the host's game"; at_friend "$c" && echo "$c fights the friend"; against vm "$c" && echo "$c ($k, alias $b) is hostile to the friend"; done 3< <(copies); }
beside() { # <who> <the host's id> [<units east, 200>]: that player placed so far from where the host's game has it
	local r; r=$(dc host "refinfo $2"); place "$1" "$(awk -v x="$(field "$r" x)" -v d="${3:-200}" 'BEGIN { printf "%d", x + d }')" "$(field "$r" y | cut -d. -f1)" "$(field "$r" z | cut -d. -f1)" $((${3:-200} < 0 ? 90 : 270))
}

# What the friend's game showed of this raid since the mark: "goal 20", "won"
news() { rsince vm "$1" | grep -oE "RaidGoalNotices: player [0-9]+'s raid $QUEST at workbench [0-9A-F]{8}: .*" | sed -E 's/.*workbench [0-9A-F]{8}: //'; }
heard() { news "$1" | grep -qx "$2"; }
# The raid is the host's alone: its quest doesn't run for the friend, who is in the factions they were in
quest_runs() { local f; f=$(field "$(dc "$1" "stages $QUEST")" flags); [ -n "$f" ] && (( 16#$f & 1 )); }
host_alone() {
	quest_runs vm && verdict YES "the raid's quest runs in the friend's game"
	dc vm 'factions 14' > "$REPRO_OUT/factions.txt"; [ -s "$REPRO_OUT/factions.txt" ] || verdict VOID "the friend's factions can't be read"
	[ -f "$KEEP/factions.txt" ] || verdict VOID "no factions from before the raid"
	cmp -s "$KEEP/factions.txt" "$REPRO_OUT/factions.txt" || verdict YES "the friend's factions changed: $(diff "$KEEP/factions.txt" "$REPRO_OUT/factions.txt" | tr '\n' ' ' | cut -c1-300)"
}

case "$1" in
before)
	dc vm 'factions 14' > "$KEEP/factions.txt"; grep -qi '^error' "$KEEP/factions.txt" && verdict VOID "$(cat "$KEEP/factions.txt")"
	done_in 20 && verdict VOID "the raid is agreed already"
	rmark vm news; cp "$REPRO_OUT/mark-vm-news" "$KEEP/"; verdict NO "the friend's factions are noted" ;;
goal)
	cp "$KEEP/mark-vm-news" "$REPRO_OUT/" || verdict VOID "no mark from before the raid"
	wait_for 30 heard news 'goal 20' || verdict YES "the friend isn't told the raid's goal: '$(news news | tr '\n' ';')'"
	sleep 10; [ "$(news news | grep -cx 'goal 20')" = 1 ] || verdict YES "the goal is told more than once: $(news news | tr '\n' ';')"
	host_alone
	verdict NO "told once, and the raid is the host's alone" ;;
rejoin)
	joined() { dc vm 'net status' | grep -q 'status=joined'; }
	gone() { ! joined; }
	dc vm 'net leave' >/dev/null; wait_for 20 gone || verdict VOID "the friend did not leave"
	rmark vm back; ops_vm_join >/dev/null || verdict VOID "the friend did not join"
	wait_ingame vm 30
	wait_for 60 heard back 'goal 20' || verdict YES "back in the session the friend isn't told the open goal: '$(news back | tr '\n' ';')'"
	sleep 10; [ "$(news back | grep -c .)" = 1 ] || verdict YES "told more than the one goal: $(news back | tr '\n' ';')"
	host_alone
	verdict NO "the open goal is told again, once" ;;
calm)
	done_in 20 || verdict VOID "the raid isn't agreed: stages $(stages)"
	done_in 50 && verdict VOID "the attack has begun already"
	some() { [ "$(told | wc -l)" -ge 4 ] && told | grep -q spokesperson; }
	wait_for 60 some || verdict YES "the host's game shares $(told | wc -l) of its raid's people before the fight: $(told | tr '\n' ';')"
	sleep 10; told | sort -u -k1,1 > "$KEEP/gang.txt"
	say "the gang: $(gang | tr '\n' ';')"
	[ -z "$(twice)" ] || verdict YES "shared twice: $(twice)"
	[ "$(gang | wc -l)" -le 8 ] || verdict YES "$(gang | wc -l) are shared, more than one gang of two, its spokesperson and five defenders"
	gang | grep -qv ' calm$' && say "look: not all of them were calm as they were shared"
	lead=$(gang | awk '$4 == "spokesperson" { print $1 }')
	say "the friend is placed beside the spokesperson $lead (console)"; beside vm "$lead"
	wait_for 60 all_copied || verdict YES "the friend's game has no living copy of $MISSING (the spokesperson is $lead)"
	while read -r l b s k c <&3; do echo "$l $s $(copy_of "$s") $b $k"; done 3< <(gang) > "$KEEP/copies.txt"
	[ "$(awk '{ print $3 }' "$KEEP/copies.txt" | sort | uniq -d | wc -l)" = 0 ] || verdict YES "two of them share one copy"
	say "the friend's copies: $(tr '\n' ';' < "$KEEP/copies.txt")"
	verdict NO "$(gang | wc -l) of the raid's people stand in both games, each once" ;;
near)
	[ -n "$(copies)" ] || verdict VOID "no copies from the step before"
	done_in 50 && verdict VOID "the attack has begun already"
	before=$(stages); dc vm 'god off' >/dev/null; on_end dc vm 'god on'; hp=$(field "$(dc vm 'combat 14')" hp)
	t=$(trouble); [ -z "$t" ] || { dc vm "ghosts $(copies | awk 'NR == 1 { print $3 }')" | tee -a "$REPRO_OUT/run.log"; verdict YES "before the friend did anything: $(tr '\n' ';' <<<"$t")"; }
	say "a minute among them, the friend's health $hp"
	for n in $(seq 1 12); do sleep 5; t=$(trouble); [ -z "$t" ] || verdict YES "after $((n * 5)) s: $(tr '\n' ';' <<<"$t")"; done
	[ "$(field "$(dc vm 'combat 14')" hp)" = "$hp" ] || verdict YES "the friend was hurt: $hp, now $(field "$(dc vm 'combat 14')" hp)"
	# One of the gang and one of the defenders: the aliases that made them, the one with fewer first (two raiders, five defenders)
	for b in $(copies | awk '$5 == "one" { print $4 }' | sort | uniq -c | sort -n | awk '{ print $2 }' | sed -n '1p;$p' | uniq); do
		read -r l s c _ < <(copies | awk -v b="$b" '$5 == "one" && $4 == b')
		# from the east, else from the west: one may stand against a wall or walk off
		for d in 200 -200 200; do
			beside vm "$l" $d; sleep 3; rwalk vm "$c" 110
			rpress_e vm "$c"; sleep 4
			[ -n "$ROLLOVER" ] && break
		done
		say "E at $c (alias $b): the eye $PRESS_DIST off, the HUD named '$ROLLOVER'; menus '$(menus vm)'; $(press_facts vm)"
		# named by the HUD: within E's reach, also where the slope puts the middle of the body further off than ACTIVATE_REACH
		[ -n "$ROLLOVER" ] || { is_int "${PRESS_DIST%.*}" && [ "${PRESS_DIST%.*}" -le "$ACTIVATE_REACH" ]; } || verdict VOID "the friend never got within reach of $c"
		menu_open vm DialogueMenu && verdict YES "the friend's E opened a talk with $c"
		t=$(trouble); [ -z "$t" ] || verdict YES "after the friend's E at $c: $(tr '\n' ';' <<<"$t")"
	done
	[ "$(stages)" = "$before" ] || verdict YES "the raid went on by it: stages $before, now $(stages)"
	verdict NO "nobody turned on the friend, and the raid is where it was" ;;
fight)
	[ -n "$(copies)" ] || verdict VOID "no copies from the steps before"
	rmark vm attack; say "the attack by command (stage 50)"; dc host "console setstage $QUEST 50" >/dev/null
	begun() { local l r; while read -r l r <&3; do fighting host "$l" && return 0; done 3< <(copies); return 1; }
	wait_for 60 begun || verdict VOID "nobody fights a minute after the attack"
	sleep 10; told > "$REPRO_OUT/told.txt"
	wait_for 20 heard attack 'goal 50' || verdict YES "the friend isn't told the attack's goal: '$(news attack | tr '\n' ';')'"
	host_alone
	[ -z "$(twice)" ] || verdict YES "shared a second time as the fight began: $(twice)"
	# One who falls: the gang is essential until the raid is won, so it is a defender. By the gang's own fight, else by command
	fell() { local l r; while read -r l r <&3; do stands host "$l" || { FELL=$l; return 0; }; done 3< <(copies); return 1; }
	if ! wait_for 120 fell; then
		FELL=$(copies | awk '$5 == "one" { print $4 }' | sort | uniq -c | sort -rn | awk 'NR == 1 { print $2 }'); FELL=$(copies | awk -v b="$FELL" '$4 == b { print $1; exit }')
		say "nobody fell in two minutes: $FELL is killed by command"; dc host "console $FELL.kill player" >/dev/null
		wait_for 10 fell || verdict VOID "$FELL can't die"
	fi
	s=$(copies | awk -v l="$FELL" '$1 == l { print $2 }'); c=$(copies | awk -v l="$FELL" '$1 == l { print $3 }')
	down() { ! stands vm "$c"; }
	wait_for 20 down || verdict YES "$FELL is dead for the host, and its copy $c (spawn $s) stands for the friend"
	verdict NO "the same spawns fight, and $FELL fell in both games" ;;
over)
	[ -n "$(copies)" ] || verdict VOID "no copies from the steps before"
	if ! wait_for 120 done_in 100; then
		say "the raid isn't won: its defenders and settlers are killed by command"
		b=$(copies | awk '$5 == "one" { print $4 }' | sort | uniq -c | sort -rn | awk 'NR == 1 { print $2 }')
		for l in $(copies | awk -v b="$b" '$5 == "one" && $4 == b { print $1 }') $(cat "$KEEP/settlers.txt" 2>/dev/null); do dc host "console $l.kill player" >/dev/null; done
		wait_for 60 done_in 100 || verdict VOID "the host's raid isn't won: stages $(stages)"
	fi
	rmark vm end; say "the flag by command (105), which ends the raid"; dc host "console setstage $QUEST 105" >/dev/null
	ended() { local f; f=$(field "$(dc host "stages $QUEST")" flags); [ -n "$f" ] && ! (( 16#$f & 1 )); }
	wait_for 60 ended || verdict VOID "the raid's quest goes on in the host's game"
	wait_for 20 heard end won || verdict YES "the friend isn't told that the raid succeeded: '$(news end | tr '\n' ';')'"
	host_alone
	sleep 20
	while read -r l s c b k <&3; do
		stands vm "$c" || continue
		stands host "$l" || verdict YES "$c stands for the friend, and the host's $l is dead or gone"
		say "look: $l ($k) stayed, and stands in both games: $(dc host "sharewhy $l" | cut -c1-200)"
	done 3< <(copies)
	verdict NO "whoever stands for the friend stands for the host" ;;
*) sed -n '2,11p' "$0"; exit 2 ;;
esac
