#!/bin/bash
# used-numbers.sh: a creature with a run-time ID (FF......) that something else had before is a new one to everyone. The engine
# hands the ID it freed last out first. With the bug a friend's game took the new one for the old: no copy, or a dead one.
#   item      a raider dies, the gun it dropped goes back into its body (DeathDrops) and frees its ID, and the next raider gets it
#   creature  dead raiders are deleted, and once the engine lets go of them the next ones get their IDs. Both players stay: with
#             its cell unloaded first, a reference's saved record stays, and the engine then throws the ID away (+BEDEB0).
# A raider with a used ID must be shared, have a living copy in the friend's game, and that copy must die when it does.
# Set-up by console and dev channel, said here: god mode (the plan's), dev spawnenemies, kills by console kill 14 (the player's),
# disable and markfordelete.
# REPRO: YES when a check fails, NO when at least one used ID was checked and all held (the line says which kinds), VOID when no
# raider got a used ID.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1
BASES=(000CE987 00019562); TRIES=${TRIES:-10}; GONE_WAIT=${GONE_WAIT:-180}
run_cap 800
need_session
BAD=""; bad() { say "FAIL $*"; BAD="$BAD $1;"; }
ITEM=0; CREATURE=0; DEAD=""
ids_of() { grep -oE 'ids=[0-9A-F,]+' <<<"$1" | grep -oE 'FF[0-9A-F]{6}'; }
gone() { dc host "refinfo $1" | grep -q 'no such reference'; }
kill_it() { dc host "console $1.kill 14" >/dev/null; DEAD="$DEAD $1"; }
guns() { rsince host all | sed -nE 's/.*DeathDrops: [0-9A-F]{8} dropped (FF[0-9A-F]{6}) .*picking it back up.*/\1/p' | sort -u; }

# look <id> <item|creature>: that new raider in both games, then its death in both (marks: "new", set before it was made)
look() {
	local r=$1 h v SID=""
	_shared() { SID=$(rsince host new | sed -nE "s/.*Spawns: sharing $r \\(base [0-9A-F]+\\) as ([0-9A-F]{8}).*/\\1/p" | tail -1); [ -n "$SID" ]; }   # the session's number for it: another one when a friend may still hold the old
	_copy() { local d; d=$(dc vm "describe $SID"); COPY=$(field "$d" ref); [ -n "$COPY" ] && [ "$(field "$d" 3d)" = true ]; }
	wait_for 30 _shared || { bad "$2: $r was not shared: $(dc host "sharewhy $r" | cut -c1-240)"; kill_it $r; return; }
	wait_for 30 _copy || { bad "$2: $r has no new copy in the friend's game: $(dc vm "describe $SID" | cut -c1-240)"; kill_it $r; return; }
	sleep 6; h=$(dc host "refinfo $r"); v=$(dc vm "refinfo $COPY")
	say "$2: $r host: $(dc host "equipped $r" | cut -c1-260)"; say "$2: $r vm ($COPY): $(dc vm "equipped $COPY" | cut -c1-260)"
	grep -q 'dead=false' <<<"$h" || { say "$r died in the host's game before the look: not counted"; DEAD="$DEAD $r"; return; }
	grep -q 'dead=false' <<<"$v" || bad "$2: $r lives in the host's game, its copy $COPY doesn't: $(cut -c1-200 <<<"$v")"
	[ "$(field "$h" female)" = "$(field "$v" female)" ] || bad "$2: $r and its copy $COPY aren't the same raider: female $(field "$h" female), $(field "$v" female)"
	kill_it $r
	_dead() { dc vm "refinfo $COPY" | grep -q 'dead=true'; }
	if wait_for 15 _dead; then say "PASS $2: $r is shared as $SID, its copy $COPY lived, and died with it"; [ $2 = item ] && ITEM=$((ITEM + 1)) || CREATURE=$((CREATURE + 1))
	else bad "$2: $r died, its copy $COPY did not: $(dc vm "refinfo $COPY" | cut -c1-200)"; fi
}

# ---- an item's ID to a creature
rmark host all
for i in $(seq 1 $TRIES); do
	G=$(guns); rmark host new; rmark vm new
	r=$(ids_of "$(dc host "spawnenemies ${BASES[$((i % 2))]} 1 600")" | head -1); [ -n "$r" ] || continue
	if grep -qw "$r" <<<"$G"; then say "$r had been a dropped gun"; look $r item; else sleep 7; kill_it $r; fi
	sleep 5; [ $ITEM -ge 2 ] && [ $i -ge 6 ] && break
done
say "raiders made: $(wc -w <<<"$DEAD"), guns put back: $(guns | paste -sd' ' -), used ones checked: $ITEM"

# ---- a creature's ID to a creature
for r in $DEAD; do dc host "console $r.disable" >/dev/null; dc host "console $r.markfordelete" >/dev/null; done
t0=$(date +%s); FREE=""; WAS=$DEAD
while [ $(($(date +%s) - t0)) -lt $GONE_WAIT ]; do
	FREE=""; for r in $WAS; do gone $r && FREE="$FREE $r"; done; [ -n "$FREE" ] && break; sleep 1
done
say "deleted, players staying: gone after $(($(date +%s) - t0)) s: ${FREE:-none} (of $(wc -w <<<"$WAS"))"
if [ -n "$FREE" ]; then
	rmark host new; rmark vm new; NEW=$(ids_of "$(dc host "spawnenemies ${BASES[1]} 6 600")" | paste -sd' ' -); say "new ones: $NEW"
	for r in $NEW; do grep -qw "$r" <<<"$WAS" && [ $CREATURE -lt 3 ] && { say "$r had been a raider"; look $r creature; }; done
	for r in $NEW; do dc host "console $r.disable" >/dev/null; dc host "console $r.markfordelete" >/dev/null; done
fi
[ -z "$BAD" ] || verdict YES "$BAD"
[ $((ITEM + CREATURE)) -gt 0 ] || verdict VOID "no raider got a used ID"
verdict NO "a raider with a used ID is a new one in both games: $ITEM that had been a gun's, $CREATURE that had been a raider's"
