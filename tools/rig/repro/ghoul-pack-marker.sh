#!/bin/bash
# ghoul-pack-marker.sh [vm|host]: a ghoul pack that a trigger wakes through its enable marker, woken by one player's walk, must
# come on in the other player's game too. The marker is off in Fallout4.esm; a trigger switches it on in the game of the player
# who walks through it (dungeon quests and their triggers are each game's own), and only its own reset script
# (DefaultDisableRefOnLoadOrReset) turns it off again. The other game switches its copy of the marker on when the friend's
# ghouls run (NpcSync::SwitchOn, EnableChain.h). Up to 0.29.6 it refused when another plugin changed the marker or a ghoul (the
# Unofficial Patch), when a script of the game turns the marker off (its reset script counted), with sStory = own, and after
# three tries: one player fought ghouls the other could not see (GitHub issue 862).
#   1. Both players are moved to START by console (player.moveto, said; the marker itself by default), god mode on. The marker
#      must be off in both games, with live ghouls under it (dev enablechain lists what it switches); the plan each game would
#      make for the first ghoul is logged.
#   2. Both walk (the pad) AWAY units from it, the other game's player first, and the marker must still be off in both: the
#      arrival and the walk woke nothing.
#   3. The waker (the VM's player by default, as in the report: the host never saw the ghouls) walks (the pad) to each ghoul's
#      spot in turn until the marker is on in the waker's game: the trigger on the way. The other player stands still, so their
#      own game's trigger never fires.
#   4. For SEE_S seconds the other game is read: every live ghoul under the marker must be on there.
# REPRO: YES when a live ghoul the waker's game runs stays off in the other game for SEE_S s (the log's "is off here but its
# owner's copy is running; result: ..." says why). NO when every one comes on. VOID when the scene could not be made: the marker
# already on or the ghouls dead in a save (pick another MARKER, or a save from before), the arrival or the walk away woke it,
# or the waker's walk woke nothing in WAKE_S s.
# Other trigger-woken packs (DisabledParents::RESETS): MARKER=000D39D1 (DN024_GhoulPipeEnabler), 000EF109 / 000EF121 (DN068's
# back and loading-area ghouls), 001152F4 (DN165_GhoulEnableMarker_Subway, Boston Airport, 12 ghouls). START= any reference to
# arrive at instead of the marker (the place's entrance door, when arriving at the marker sets the trigger off). Run it once with
# the Unofficial Patch in both games and once without: the result line says when a plugin changes a link of the chain.
# The woken ghouls stay in both games' state until the cell resets: back up and restore the saves as the rig rules say.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
WAKER=${1:-vm}
case "$WAKER" in vm|host) ;; *) echo "usage: ghoul-pack-marker.sh [vm|host]"; exit 2 ;; esac
OTHER=$(other_game "$WAKER")
MARKER=${MARKER:-000EF108}  # DN068_GhoulFrontEnabler: off in its plugin, three ghouls, only its reset script turns it off
START=${START:-$MARKER}
AWAY=${AWAY:-1500}
WAKE_S=${WAKE_S:-180}       # the waker's walks, at most
SEE_S=${SEE_S:-45}          # the other game's three tries come 5 s apart from the first state: 45 s is the first round and more
run_cap 1500
need_session

chain() { dc "$1" "enablechain $2"; }
marker_off() { [ "$(field "$(dc "$1" "refinfo $MARKER")" disabled)" = true ]; }
marker_on() { [ "$(field "$(dc "$1" "refinfo $MARKER")" disabled)" = false ]; }
# ghouls <who>: the live actors the marker switches in that game (dev enablechain's kids, those marked :npc and not :dead)
ghouls() { field "$(chain "$1" "$MARKER")" kids | tr '+' '\n' | grep -E ':npc' | grep -v ':dead' | cut -d: -f1; }
xy_of() { local i; i=$(dc "$1" "refinfo $2"); echo "$(field "$i" x) $(field "$i" y)"; }
off_in() { [ "$(field "$(dc "$1" "refinfo $2")" disabled)" = true ]; }
# still_off <who>: the ghouls of GHOULS still off in that game (none: all came on)
still_off() { local g; for g in $GHOULS; do off_in "$1" "$g" && echo "$g"; done; }
_all_on() { [ -z "$(still_off "$OTHER")" ]; }
_woken() { marker_on "$WAKER"; }

# 1. both players at START, god mode on
for w in host vm; do dc "$w" 'god on' >/dev/null; done
on_end dc host 'god on'
on_end dc vm 'god on'
for w in $OTHER $WAKER; do
	say "set-up: $w goes to $START (console player.moveto $START)"
	dc "$w" focus >/dev/null; dc "$w" "console player.moveto $START" >/dev/null; sleep 12
	wait_ingame "$w" 90 || verdict VOID "$w is not in the game after the move"
done
sleep 5
for w in host vm; do
	say "set-up: the $w's marker: $(chain "$w" "$MARKER" | cut -c1-400)"
	say "set-up: the $w is at $(dc "$w" status | grep -oE "cell=[0-9A-F]+|location=[0-9A-F]+ '[^']*'" | paste -sd' ' -)"
done
for w in host vm; do
	marker_off "$w" || verdict VOID "the marker $MARKER is on in the $w's game already (woken in its save, or by the arrival at $START): another MARKER, START or save"
done
GHOULS=$(ghouls "$WAKER"); THEIRS=$(ghouls "$OTHER")
[ -n "$GHOULS" ] || verdict VOID "no live actor under the marker $MARKER in the $WAKER's game (dead in its save, or its cell not loaded)"
[ -n "$THEIRS" ] || verdict VOID "no live actor under the marker $MARKER in the $OTHER's game (dead in its save, or its cell not loaded)"
FIRST=$(head -1 <<<"$GHOULS")
for w in host vm; do say "set-up: what the $w's game would do to switch $FIRST on (nothing switched): $(chain "$w" "$FIRST" | grep -oE 'verdict=.*' | cut -c1-300)"; done
say "set-up: the ghouls under $MARKER in the $WAKER's game: $(echo $GHOULS); in the $OTHER's: $(echo $THEIRS)"

# 2. both walk AWAY units from the marker, the other first
MXY=$(xy_of "$OTHER" "$MARKER"); [ -n "$(echo $MXY | tr -d ' ')" ] || verdict VOID "the $OTHER's game can't place the marker $MARKER"
mx=${MXY% *}; my=${MXY#* }; went=""
for dir in "1 0" "0 1" "-1 0" "0 -1"; do
	dx=${dir% *}; dy=${dir#* }
	tx=$(awk -v m="$mx" -v d="$dx" -v a="$AWAY" 'BEGIN{printf "%d", m + d * a}'); ty=$(awk -v m="$my" -v d="$dy" -v a="$AWAY" 'BEGIN{printf "%d", m + d * a}')
	rwalk "$OTHER" "$tx" "$ty" 150 || true
	d=$(dist_xy "$(pos_of "$OTHER")" "$MXY"); [ -n "$d" ] && [ "$d" -ge $((AWAY * 6 / 10)) ] && { went="$tx $ty"; break; }
	say "set-up: the $OTHER's walk toward ($tx, $ty) ended $d u from the marker; another way"
done
[ -n "$went" ] || verdict VOID "the $OTHER could not walk $AWAY u from the marker any way"
rwalk "$WAKER" $(awk -v p="$(pos_of "$OTHER")" -v dx="$dx" -v dy="$dy" 'BEGIN{split(p,q," "); printf "%d %d", q[1] + dy * 250, q[2] + dx * 250}') 150 || true
say "set-up: the $OTHER stands $(dist_xy "$(pos_of "$OTHER")" "$MXY") u from the marker, the $WAKER $(dist_xy "$(pos_of "$WAKER")" "$MXY") u (walked, the pad)"
for w in host vm; do
	marker_off "$w" || verdict VOID "the walk away woke the marker $MARKER in the $w's game: start elsewhere (START=)"
done
WID=$(field "$(dc "$WAKER" 'net status')" id); OID=$(field "$(dc "$OTHER" 'net status')" id)
rmark host wake; rmark vm wake

# 3. the waker walks to the ghouls' spots until its game wakes them; the other stands still
t0=$SECONDS
for g in $GHOULS $GHOULS; do
	marker_on "$WAKER" && break
	[ $((SECONDS - t0)) -ge "$WAKE_S" ] && break
	say "the $WAKER walks (the pad) to ghoul $g's spot ($(xy_of "$WAKER" "$g"))"
	rwalk "$WAKER" $(xy_of "$WAKER" "$g") 200 || say "the walk ended short ($WALKED)"
done
scene_live "the $WAKER's walk woke the ghoul pack (the marker $MARKER is on in its game)" 15 _woken
say "the marker is on in the $WAKER's game after $((SECONDS - t0)) s; the $OTHER's game: marker $(field "$(dc "$OTHER" "refinfo $MARKER")" disabled | sed 's/true/off/; s/false/on/')"

# 4. the other game must have them on too
t1=$SECONDS
if wait_for "$SEE_S" _all_on; then OK=1; else OK=0; fi
took=$((SECONDS - t1))
for g in $GHOULS; do
	say "  $g: the $WAKER's $(dc "$WAKER" "refinfo $g" | grep -oE '(disabled|owner|dead)=[^ ]*' | paste -sd' ' -); the $OTHER's $(dc "$OTHER" "refinfo $g" | grep -oE '(disabled|owner|dead)=[^ ]*' | paste -sd' ' -)"
done
rsince "$OTHER" wake | grep -aE "NpcSync: .*(is off here|last try of|still off here|leaving .* off)|WorldSync: .* is off here" | tail -12 | sed "s/^/  $OTHER| /" | tee -a "$REPRO_OUT/run.log"
rsince "$OTHER" wake | grep -aq "a plugin outside the game's own files changes a link" && say "the $OTHER's game names a plugin that changes a link of the chain (the Unofficial Patch, say)"
say "net status, the $OTHER: $(dc "$OTHER" 'net status' | grep -oE '(switchedOn|gaveUp|keptOffStory)=[^ ]*' | paste -sd' ' -)"
rkeep host ghoul-pack-marker; rkeep vm ghoul-pack-marker
if [ "$OK" = 1 ]; then
	verdict NO "every live ghoul under $MARKER that the $WAKER's walk woke came on in the $OTHER's game too, within $took s (players: $WAKER $WID, $OTHER $OID)"
fi
verdict YES "ghouls woken in the $WAKER's game stayed off in the $OTHER's for $SEE_S s: $(still_off "$OTHER" | paste -sd' ' -) (the $OTHER's log above says why)"
