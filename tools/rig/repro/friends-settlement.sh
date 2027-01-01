#!/bin/bash
# friends-settlement.sh <part>: one part of the friends-settlement plan: a settlement the friend's own save owns, with pieces built
# there before the session, that the host doesn't own. The friend's game runs it: the host sees every piece.
#
# Parts, each of which makes what it needs when no part before it did (the set-up below), so any one runs alone:
#   show    The host alone at the settlement: its frame time. The friend joins: as many copies in the host's game as the friend built,
#           and the frame time again. The friend leaves: the copies stand, and the frame time once more (the pieces without the player).
#   recruits  RECRUITS settlers made there by the friend alone. The friend joins: the host's game has a copy of every one, taken as a
#           settler. The friend leaves: the copies go. The friend comes back: they are there again.
#   figures   The friend joins, with a settler of theirs there: the host's game holds the settlement's figures as the friend's game counts them,
#           and its settlers and their jobs. The friend leaves: both are gone. They come back: both are there again.
#   cleared   JUNK of the settlement's own things (trees, wrecks) gone in the friend's world before the session, standing in the host's. The
#           friend joins: the host's game hides each, and none is switched off or deleted there. The friend leaves: they stay hidden. The
#           host's switch for it is not touched. How many things stand in the cell's one mesh, and can't be hidden, is a look.
#   combined  A look, no check: how much of what stands at Sanctuary and at the Red Rocket is in the cell's one mesh (combined=), in the
#           host's game (console coc there and back).
#   owner   The host becomes the owner with both standing there: nothing changes while anybody is there. Both go away: the host runs it, the
#           copies are gone from the host's game, and every piece still stands in the friend's own world.
#   saved   The host's save in the session, with the copies in it; then the host, no longer hosting, loads it (both by console: a locked
#           rig PC gives the game no keys):
#           not one of the copies is there.
#
# Set-up, by console and the dev channel, said so: Sanctuary made the friend's own out of the session (WorkshopScript.SetOwnedByPlayer)
# and PIECES pieces built there by the friend alone (wsreport place + wsfinish, the engine's own finish), in rows by the river.
# The junk is gone by console (disable, markfordelete), which leaves a thing as workshop mode's scrap does.
# The recruits come of WorkshopParentScript.CreateActor (what a recruitment beacon calls), by console.
# Real: the friend's joins and leaves. The save and the load are the console's.
#
# Exit 0 when all held (REPRO: NO), 1 when something did not (REPRO: YES, each one named), 2 when the scene was not reached (VOID).
cd "$(dirname "$0")" || exit 2
REPRO_NAME=friends-settlement
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/friends-settlement}}
. ./lib.sh
. "$RIG/rigops.sh" 2>/dev/null
. ./back-lib.sh   # host_saves, host_loads
S1=${SAVED_AS:-friendsettle1}
REPRO_YES_EXIT=1
run_cap "${REPRO_CAP:-5400}"
BENCH=000250FE
PIECES=${PIECES:-300}
RECRUITS=${RECRUITS:-6}
JUNK=${JUNK:-10}
KINDS=(00118F57 0009F42A)   # a bed and a box
FRAMES=${FRAMES:-60}        # s, for a frame time
COMES=${COMES:-120}         # s, for all of the pieces to come
STATE=${PLAN_OUT:-$REPRO_OUT}/friends-settlement.state
BUILT=${PLAN_OUT:-$REPRO_OUT}/friends-settlement.pieces
MADE=${PLAN_OUT:-$REPRO_OUT}/friends-settlement.recruits
GONE=${PLAN_OUT:-$REPRO_OUT}/friends-settlement.cleared
PART=$1; touch "$STATE" "$BUILT" "$MADE" "$GONE"

BAD=""
bad() { BAD="$BAD [$1]"; say "FAIL: $1"; }
end() { [ -z "$BAD" ] || verdict YES "$PART:$BAD"; verdict NO "$PART: $1"; }
joined() { dc vm 'net status' | grep -q 'status=joined'; }
not_joined() { ! joined; }
owned() { [ "$(field "$(dc "$1" "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)" = true ]; }
own_it() { owned "$1" || { say "Sanctuary made $1's own (console WorkshopScript.SetOwnedByPlayer)"; dc "$1" "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; wait_for 15 owned "$1"; }; }
copies() { dc host 'wspower copies' > "$REPRO_OUT/copies.txt"; }
# seen: how many of the friend's pieces the host's game has a copy of now
seen() { copies; grep -oE '=[0-9]+:[0-9A-F]{8}' "$REPRO_OUT/copies.txt" | cut -d: -f2 | sort -u | comm -12 - <(sort -u "$BUILT") | grep -c .; }
all_seen() { [ "$(seen)" -ge "$(grep -c . "$BUILT")" ]; }
none_seen() { [ "$(seen)" = 0 ]; }
runs() { [ "$(field "$(dc "$1" wsputaway)" "$2")" = "$3" ]; }

leave() { joined || return 0; dc vm 'net leave' >/dev/null; wait_for 20 not_joined || verdict VOID "the friend did not leave"; sleep 5; wait_ingame vm 30 || verdict VOID "the friend's game is not in play"; }
join() { joined || ops_vm_join >/dev/null || verdict VOID "the friend did not join"; wait_ingame vm 30; dc vm 'god on' >/dev/null; }

_has3d() { [ "$(field "$(dc vm "refinfo $1")" 3d)" = true ]; }
_finish() { dc vm "wsfinish $1 $BENCH" | grep -q '^finished'; }
set_up() {
	local p x y z i made
	dc host 'god on' >/dev/null; dc vm 'god on' >/dev/null
	owned host && [ "$(sed -n 's/^owner //p' "$STATE")" != yes ] && verdict VOID "the host's game owns Sanctuary already: a fresh world is needed"
	[ "$(grep -c . "$BUILT")" -ge "$PIECES" ] && return
	leave
	own_it vm || verdict VOID "Sanctuary is not the friend's own"
	rwalk vm ${FRIEND_SPOT:--79900 89350} 100
	p=$(dc vm pos); x=$(field "$p" x); y=$(field "$p" y); z=$(field "$p" z); x=${x%.*}; y=${y%.*}; z=${z%.*}
	is_int "$x" && is_int "$y" && is_int "$z" || verdict VOID "the friend's place is not known ($p)"
	say "set-up, the friend alone: $PIECES pieces built from $x $y $z on"
	i=$(grep -c . "$BUILT")
	while [ "$i" -lt "$PIECES" ]; do
		made=$(dc vm "wsreport place ${KINDS[$((i % ${#KINDS[@]}))]} $BENCH quiet" | grep -oE 'placed [0-9A-F]{8}' | cut -d' ' -f2)
		[ -n "$made" ] || verdict VOID "the friend's piece $i was not made"
		dc vm "setpos $made $((x + 200 + (i % 20) * 150)) $((y + 200 + (i / 20) * 150)) $z" >/dev/null
		wait_for 15 _has3d "$made"
		wait_for 15 _finish "$made" || verdict VOID "the friend's piece $made was not finished"
		echo "$made" >> "$BUILT"; i=$((i + 1))
		[ $((i % 50)) = 0 ] && say "  $i built"
	done
}

# frames <label>: the host's frame time, standing still
frames() {
	local r; dc host frames >/dev/null; sleep "$FRAMES"; r=$(dc host frames)
	say "look: the host's frames, $1: $(grep -oE '(frames|mean|worst|hitches)=[^ ]*' <<<"$r" | paste -sd' ' -)"
	say "look: our own work in them, $1: $(dc host perf | cut -c1-300)"; dc host 'perf reset' >/dev/null
}

show() {
	local n
	set_up; leave
	rwalk host ${HOST_SPOT:--79750 89150} 100
	none_seen || say "the host's game has $(seen) copies of the friend's pieces from before (an earlier part)"
	dc host 'perf reset' >/dev/null; frames "without the friend's settlement"
	join
	wait_for 30 runs vm ours 1 || bad "the friend's game does not run its settlement ($(dc vm wsputaway | cut -c1-80))"
	wait_for "$COMES" all_seen; n=$(seen)
	say "the friend built $(grep -c . "$BUILT"), the host's game shows $n"
	all_seen || bad "the host's game shows $n of the friend's $(grep -c . "$BUILT") pieces"
	owned host && bad "the host's game owns the settlement now"
	sleep 10; frames "with the friend and the settlement"
	leave; sleep 5
	all_seen || bad "after the friend left the host's game shows $(seen) pieces"
	frames "with the settlement, the friend gone"
	join; end "the host's game shows all $n pieces, and goes on showing them when the friend leaves"
}

_go() { dc host "console coc $1" >/dev/null; dc vm "console coc $1" >/dev/null; sleep 8; wait_ingame host 60; wait_ingame vm 60; }
owner() {
	local p gone=0
	set_up; join; wait_for "$COMES" all_seen || verdict VOID "the host's game shows $(seen) pieces"
	echo "owner yes" >> "$STATE"
	own_it host || verdict VOID "Sanctuary is not the host's own"
	sleep 25
	all_seen || bad "the pieces went while both stood there: $(seen) left"
	runs host runners 1 || bad "the runner changed while both stood there ($(dc host wsputaway | cut -c1-80))"
	say "both go away (console coc Vault111Cryo)"; _go Vault111Cryo
	wait_for 60 runs host runners 0 || bad "with nobody there the host's game does not run it ($(dc host wsputaway | cut -c1-80))"
	wait_for 30 none_seen || bad "the host's game still has $(seen) of the friend's pieces"
	_go SanctuaryExt; sleep 20
	none_seen || bad "back there, the host's game shows $(seen) of the friend's pieces"
	while read -r p; do [[ $(dc vm "refinfo $p") == *"deleted=false disabled=false"* ]] || gone=$((gone + 1)); done < "$BUILT"
	[ "$gone" = 0 ] || bad "$gone of the friend's own pieces no longer stand in their world"
	end "nothing changed while anybody was there, then the host ran it and the friend's world kept every piece"
}

saved() {
	local id left=0 n
	set_up; join; wait_for "$COMES" all_seen || verdict VOID "the host's game shows $(seen) pieces"
	copies; grep -oE '(^|; )[0-9A-F]{8}' "$REPRO_OUT/copies.txt" | grep -oE '[0-9A-F]{8}' > "$REPRO_OUT/ids.txt"; n=$(grep -c . "$REPRO_OUT/ids.txt")
	say "the host saves in the session with $n copies there (console save $S1)"
	host_saves $S1 || verdict VOID "no copy of the session came with the host's save"
	leave
	say "the host stops hosting and loads that save alone (console load $S1)"
	host_loads $S1 || verdict VOID "the host's game did not come back from the load"
	asking && verdict VOID "the host is asked about the session: the save was not loaded alone"
	wait_ingame host 60 || verdict VOID "the host's game is not in play after the load"
	sleep 30
	while read -r id; do
		case "$(dc host "refinfo $id")" in error* | "" | *deleted=true*) ;; *) left=$((left + 1)); [ $left -le 5 ] && say "still there: $id: $(dc host "wsinfo $id" | cut -c1-160)";; esac
	done < "$REPRO_OUT/ids.txt"
	say "saved copies: $(dc host wspower | grep -oE 'savedCopies=.*' | cut -c1-160)"
	[ "$left" = 0 ] || bad "$left of the $n copies are in the host's save, loaded alone"
	owned host && [ "$(sed -n 's/^owner //p' "$STATE")" != yes ] && bad "the host's save owns the settlement"
	hosts && verdict VOID "the host is hosting again: the save was not loaded alone"
	say "left in the host's Saves folder, for its owner to remove: $S1 (.fos and .f4se)"
	end "the host's save, loaded alone, has none of the $n copies"
}

# a field of the spawns' settlers segment (the radiants line has a settlersHeld= of its own)
settlers_of() { field "$(dc "$1" 'net status' | grep -oE 'settlers: settlersAwaiting=.* piecesKept=[0-9]+' | head -1)" "$2"; }
copies_of() { field "$(dc "$1" 'net status' | grep -oE 'spawns: ours=.* unrun' | head -1)" copies; }
shares() { [ "$(settlers_of vm settlersOurs)" -ge "$1" ] 2>/dev/null; }
hears() { [ "$(settlers_of host settlersTheirs)" -ge "$1" ] 2>/dev/null; }
hears_none() { [ "$(settlers_of host settlersTheirs)" = 0 ]; }
places() { [ "$(copies_of host)" -ge "$1" ] 2>/dev/null; }
recruits() {
	local i n was
	set_up; leave
	rwalk vm ${FRIEND_SPOT:--79900 89350} 100; rwalk host ${HOST_SPOT:--79750 89150} 100
	i=$(grep -c . "$MADE")
	say "set-up, the friend alone: $((RECRUITS - i)) settlers made (console WorkshopParentScript.CreateActor)"
	while [ "$i" -lt "$RECRUITS" ]; do
		dc vm "console cqf WorkshopParent \"WorkshopParentScript.CreateActor\" $BENCH" >/dev/null; sleep 2
		i=$((i + 1)); echo "$i" >> "$MADE"
	done
	was=$(copies_of host); is_int "$was" || verdict VOID "the host's net status has no copies="
	join
	wait_for 30 runs vm ours 1 || verdict VOID "the friend's game does not run its settlement"
	wait_for 60 shares "$RECRUITS"; n=$(settlers_of vm settlersOurs); is_int "$n" || verdict VOID "the friend's net status has no settlersOurs="
	[ "$n" -ge "$RECRUITS" ] || verdict VOID "the friend's game shares $n settlers of $RECRUITS made"
	wait_for 60 hears "$n" || bad "the host's game heard of $(settlers_of host settlersTheirs) settlers, of $n"
	wait_for 60 places $((was + n)) || bad "the host's game has $(($(copies_of host) - was)) copies of $n settlers"
	say "the friend's game shares $n settlers, the host's has $(settlers_of host settlersTheirs) as settlers"
	leave
	wait_for 60 hears_none || bad "after the friend left the host's game still has $(settlers_of host settlersTheirs) of the settlers"
	join; wait_for 60 shares "$n" || bad "back, the friend's game shares $(settlers_of vm settlersOurs) settlers, $n before"
	wait_for 60 hears "$n" || bad "back, the host's game heard of $(settlers_of host settlersTheirs) settlers, of $n"
	end "the host's game shows all $n of the friend's settlers while the friend is there, and none after"
}

# clearable <game>: the things its game would hide around its player, one a line
FIGURES="power powerUsed food water defense beds population happiness"
figures_in() { local l f o=""; l=$(dc "$1" "wsnumbers $BENCH"); [ "$(field "$l" hosts)" = 1 ] || return 0; for f in $FIGURES; do o="$o $f=$(field "$l" "$f")"; done; echo "${o# }"; }
figures_same() { local a b; a=$(figures_in vm); b=$(figures_in host); [ -n "$a" ] && [ "$a" = "$b" ]; }
figures_gone() { [ -z "$(figures_in host)" ]; }
jobs_at_least() { [ "$(field "$(dc host wsmode)" jobBenches)" -ge "$1" ] 2>/dev/null; }
jobs_gone() { [ "$(field "$(dc host wsmode)" jobBenches)" = 0 ]; }
figures() {
	set_up; leave
	rwalk vm ${FRIEND_SPOT:--79900 89350} 100; rwalk host ${HOST_SPOT:--79750 89150} 100
	if [ "$(grep -c . "$MADE")" = 0 ]; then
		say "set-up, the friend alone: a settler made (console WorkshopParentScript.CreateActor)"
		dc vm "console cqf WorkshopParent \"WorkshopParentScript.CreateActor\" $BENCH" >/dev/null; sleep 2; echo 1 >> "$MADE"
	fi
	figures_gone || bad "with the friend away the host's game holds figures there ($(figures_in host))"
	join
	wait_for 30 runs vm ours 1 || verdict VOID "the friend's game does not run its settlement"
	wait_for 60 figures_same || bad "the host's game holds '$(figures_in host)', the friend's counts '$(figures_in vm)'"
	wait_for 60 jobs_at_least 1 || bad "the host's game heard of no settlers and jobs ($(dc host wsmode | grep -oE 'jobBenches=[0-9]+'))"
	say "the friend's figures: $(figures_in vm)"; say "the host's:           $(figures_in host)"
	say "look: worth of the friend's pieces on the host's own workbench there: mirrorOn=$(field "$(dc host "wsnumbers $BENCH")" mirrorOn) (0: none, or guns alone)"
	leave
	wait_for 30 figures_gone || bad "after the friend left the host's game still holds '$(figures_in host)'"
	wait_for 30 jobs_gone || bad "after the friend left the host's game still holds the jobs of a settlement"
	join
	wait_for 60 figures_same || bad "back, the host's game holds '$(figures_in host)', the friend's counts '$(figures_in vm)'"
	end "the host's game holds the figures and the settlers' jobs of the friend's settlement while the friend is there, and none after"
}
clearable() { dc "$1" "wsputaway near $BENCH 4000" | tee "$REPRO_OUT/clearable-$1.txt" | sed 's/.*|//' | grep -oE '[0-9A-F]{8}' | sort -u; }
hides() { [[ $(dc host "wsputaway $1") == *"culled=true away=true"* ]]; }
hidden() { local p n=0; while read -r p; do hides "$p" && n=$((n + 1)); done < "$GONE"; echo "$n"; }
all_hidden() { [ "$(hidden)" = "$(grep -c . "$GONE")" ]; }
cleared() {
	local p n
	owned host && [ "$(sed -n 's/^owner //p' "$STATE")" != yes ] && verdict VOID "the host's game owns Sanctuary already: a fresh world is needed"
	dc host 'god on' >/dev/null; dc vm 'god on' >/dev/null
	leave; own_it vm || verdict VOID "Sanctuary is not the friend's own"
	rwalk vm ${FRIEND_SPOT:--79900 89350} 100; rwalk host ${HOST_SPOT:--79750 89150} 100
	if [ "$(grep -c . "$GONE")" = 0 ]; then
		comm -12 <(clearable host) <(clearable vm) | head -n "$JUNK" > "$GONE"
		say "look: what stands around the host, and why it can or can't be hidden: $(sed 's/ |.*//' "$REPRO_OUT/clearable-host.txt")"
		say "set-up, the friend alone: $(grep -c . "$GONE") things of the settlement's own gone (console disable, markfordelete)"
		while read -r p; do dc vm "console $p.disable" >/dev/null; dc vm "console $p.markfordelete" >/dev/null; done < "$GONE"
	fi
	n=$(grep -c . "$GONE"); [ "$n" -gt 0 ] || verdict VOID "nothing around both players can be hidden ($(sed 's/ |.*//' "$REPRO_OUT/clearable-host.txt"))"
	while read -r p; do [[ $(dc vm "refinfo $p") == *"deleted=true disabled=true"* ]] || verdict VOID "$p is not gone in the friend's world"; done < "$GONE"
	[ "$(hidden)" = 0 ] || say "the host's game hides $(hidden) of them from before (an earlier part)"
	join
	wait_for 30 runs vm ours 1 || verdict VOID "the friend's game does not run its settlement"
	wait_for 90 all_hidden || bad "the host's game hides $(hidden) of the $n things gone in the friend's world"
	say "the friend's: $(dc vm wsputaway | grep -oE 'cleared: .*')"; say "the host's: $(dc host wsputaway | grep -oE 'cleared: .*')"
	while read -r p; do [[ $(dc host "refinfo $p") == *"deleted=false disabled=false"* ]] || bad "$p is switched off or deleted in the host's world"; done < "$GONE"
	leave; sleep 10
	all_hidden || bad "after the friend left the host's game hides $(hidden) of $n"
	join; end "the host's game hides all $n, also after the friend leaves, and none is switched off or deleted in its world"
}

# count_at <place>: what stands around the host at the settlement it is in
count_at() {
	local b; b=$(dc host wsbenches | tr ';' '\n' | grep 'you are in its build area' | grep -oE '[0-9A-F]{8}' | head -1)
	[ -n "$b" ] || { say "look: $1: not counted, the host stands in no build area ($(dc host wsbenches | cut -c1-160))"; return 1; }
	say "look: $1, workbench $b: $(dc host "wsputaway near $b 6000" | sed 's/ |.*//')"
}
combined() {
	local n=0
	dc host 'god on' >/dev/null
	rwalk host ${HOST_SPOT:--79750 89150} 100; count_at Sanctuary && n=$((n + 1))
	dc host 'console coc RedRocketExt' >/dev/null; sleep 8; wait_ingame host 60; sleep 10; count_at "the Red Rocket" && n=$((n + 1))
	dc host 'console coc SanctuaryExt' >/dev/null; sleep 8; wait_ingame host 60
	[ "$n" -gt 0 ] || verdict VOID "neither settlement was counted"
	end "counted at $n of 2 settlements (the look lines)"
}

need_session
case "$PART" in show | recruits | figures | cleared | combined | owner | saved) "$PART";; *) verdict VOID "no part '$PART'";; esac
