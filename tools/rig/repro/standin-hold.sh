#!/bin/bash
# standin-hold.sh: friends' stand-ins hold a player fast, or push them (GitHub #714). Player report (Nexus, 0.26.0, a group of
# five): with several friends standing close round a player, that player could not move (a save used to let them walk out: the
# stand-ins vanished for a moment, which 0.26.0 fixed), and players close together were pushed off walls and billboards.
# The rig has two players, so this runs what two can. The walker is the player whose game is judged (WALKER, vm by default: its
# window can be filmed); the friend is the other.
#   pillar   the walker pushes (the pad's stick held ahead) dead-centre at the friend's stand-in, touching it, for PUSH_S s, in the
#            open. Held: it got less than PAST u beyond where the friend stands.
#   doorway  the same with the friend standing in a doorway (DOOR="x y z heading": the doorway's middle and the way through it,
#            found on the rig), so the walker cannot slide round it: the stand-in with a wall either side. Skipped without DOOR.
#   arrive   the friend comes onto the walker's spot (console moveto onto the walker's stand-in in the friend's game: where a door or
#            a fast travel to where we stand lands them; set-up, said so). The walker's game draws them a step out from it
#            (StandInSpace), inside its body. Pushed: the walker moved more than SHOVE u in the SETTLE_S s after, its stick untouched.
#            With a WALL ("x y heading": a spot with a wall behind it, facing away from the wall) the walker stands there, and then
#            tries to walk out to either side (the stick, STEP_S s each way): pinned when it gets less than PAST u either way.
#   meet     both players run (the stick held ahead) at each other from MEET_APART u for MEET_S s, then let go; each game sees the
#            other a moment late, so each stand-in can end up inside the other's player. Pushed: a player moved more than SHOVE u
#            in the SETTLE_S s after letting go (nothing else moves them then).
# Set-up, said so where it happens: both games at SanctuaryExt by console coc (CELL); players placed by console setpos (place);
# turned by dev turnto (a look). Movement is real (the pad's stick); positions are read, never set, while a scene is judged.
# Every scene's positions, read four times a second in both games, are kept in $REPRO_OUT/<scene>-track.tsv.
# REPRO: YES when any scene held the walker or pushed a player; NO when none did; VOID when no scene could be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 1500
need_session
WALKER=${WALKER:-vm}; FRIEND=$(other_game "$WALKER")
CELL=${CELL:-SanctuaryExt}
SPOT=${SPOT:-"-80350 89600 7800"}; HEADING=${HEADING:-60}   # clear ground (steps.sh's bump line)
PUSH_S=${PUSH_S:-6}; PAST=${PAST:-40}; SHOVE=${SHOVE:-8}; SETTLE_S=${SETTLE_S:-3}; STEP_S=${STEP_S:-3}
MEET_APART=${MEET_APART:-400}; MEET_S=${MEET_S:-1.4}
SCENES=${SCENES:-"pillar doorway arrive meet"}
HELD=""; PUSHED=""; MADE=0
on_end dc host "pad unplug"
on_end dc vm "pad unplug"

# along <x y z heading> <ahead> [right]: "x y z" that far ahead along the heading (degrees: 0 along +y, 90 along +x) and to its right
along() { awk -v s="$1" -v a="$2" -v r="${3:-0}" 'BEGIN{ split(s, p, " "); t = p[4] * 3.14159265358979 / 180; printf "%.0f %.0f %s", p[1] + a * sin(t) + r * cos(t), p[2] + a * cos(t) - r * sin(t), p[3] }'; }
# ahead_of <x y z heading> <"x y">: how far that point is ahead of the spot along its heading (negative: behind it)
ahead_of() { awk -v s="$1" -v q="$2" 'BEGIN{ split(s, p, " "); split(q, b, " "); if (b[1] == "") { print ""; exit } t = p[4] * 3.14159265358979 / 180; printf "%d", (b[1] - p[1]) * sin(t) + (b[2] - p[2]) * cos(t) }'; }
standin_in() { dc "$1" 'net status' | grep -oE "puppet=FF[0-9A-F]+" | head -1 | cut -d= -f2; }
pos3() { local p; p=$(dc "$1" pos); echo "$(field "$p" x) $(field "$p" y) $(field "$p" z)"; }
# counts <who>: what that game's own counters say of stand-ins it was held by or let through (the old step aside's, or the let-through's)
counts() { dc "$1" 'net status' | grep -oE '(spaced|steppedAside|asideFrames|passed|passedInside|passFrames)=[0-9]+' | tr '\n' ' '; }
# track <scene>: both games' players and stand-ins, four times a second, until untrack
track() {
	local f="$REPRO_OUT/$1-track.tsv" hs vs
	hs=$(standin_in host); vs=$(standin_in vm)
	echo -e "ms\thost\thost's stand-in of vm\tvm\tvm's stand-in of host" > "$f"
	( t0=$(date +%s%3N); while :; do
		local a b c d
		a=$(pos3 host); c=$(pos3 vm)
		b=$(field "$(dc host "refinfo $hs")" x)" "$(field "$(dc host "refinfo $hs")" y)
		d=$(field "$(dc vm "refinfo $vs")" x)" "$(field "$(dc vm "refinfo $vs")" y)
		echo -e "$(( $(date +%s%3N) - t0 ))\t$a\t$b\t$c\t$d" >> "$f"; sleep 0.15
	done ) &
	TRACK=$!
}
untrack() { [ -n "$TRACK" ] && kill "$TRACK" 2>/dev/null; wait "$TRACK" 2>/dev/null; TRACK=""; }
on_end untrack
logs_since() { rsince "$1" "$2" | grep -E "stand-in (steps aside|goes back)|let through|solid to our player|put inside our player" | sed -E 's/^.*RemotePlayers: //' | head -6 | sed "s/^/  $1 log: /"; }

# push_at <scene> <x y z heading>: the friend stands at the spot facing back along the line; the walker is placed touching them
# from behind on the line, turns to the stand-in, and pushes the stick ahead for PUSH_S s
push_at() {
	local scene=$1 s=$2 si p0 p1 got back
	say "$scene: set-up: the $FRIEND stands at ($s) facing back along the line, the $WALKER $((56 + 14)) u behind it facing it (console setpos)"
	back=$(awk -v h="$(cut -d' ' -f4 <<<"$s")" 'BEGIN{ printf "%d", (h + 180) % 360 }')
	place "$FRIEND" $(cut -d' ' -f1-3 <<<"$s") "$back"; sleep 3
	place "$WALKER" $(along "$s" -70) "$(cut -d' ' -f4 <<<"$s")"; sleep 3
	si=$(standin_in "$WALKER")
	[ -n "$si" ] || { say "$scene: no stand-in of the friend in the $WALKER's game: skipped"; return; }
	dc "$WALKER" "turnto $si 300" >/dev/null; sleep 0.8
	p0=$(pos_of "$WALKER"); rmark "$WALKER" "$scene"
	say "$scene: the $WALKER at ($p0), $(ahead_of "$s" "$p0") u along the line from the friend's spot; counts: $(counts "$WALKER")"
	track "$scene"
	dc "$WALKER" "pad stick l 0 1 $((PUSH_S * 1000))" >/dev/null; sleep "$PUSH_S"; sleep 0.6
	untrack
	p1=$(pos_of "$WALKER"); got=$(ahead_of "$s" "$p1")
	say "$scene: after $PUSH_S s of the stick held ahead: the $WALKER at ($p1), $got u along the line past the friend's spot (needs $PAST); counts: $(counts "$WALKER")"
	logs_since "$WALKER" "$scene" | while read -r l; do say "$l"; done
	MADE=$((MADE + 1))
	if is_int "$got" && [ "$got" -ge "$PAST" ]; then say "$scene: NOT held: the walker got past the friend"; else say "$scene: HELD: the walker did not get past the friend"; HELD="$HELD $scene"; fi
	dc "$WALKER" "pad unplug" >/dev/null
}

# drift <who> <"x y" before>: how far that player is now from there
drift() { dist_xy "$2" "$(pos_of "$1")"; }

say "set-up: both games to $CELL by console coc"
enter_both "$CELL" 14
dc "$WALKER" 'standinpass' | grep -q '^standinpass:' && say "the let-through is in this build: $(dc "$WALKER" standinpass | cut -c1-200)" || say "no let-through in this build (dev standinpass unknown)"

for scene in $SCENES; do
	case $scene in
	pillar) push_at pillar "$SPOT $HEADING" ;;
	doorway)
		if [ -z "$DOOR" ]; then say "doorway: no DOOR given: skipped"; else push_at doorway "$DOOR"; fi ;;
	arrive)
		local_s="$SPOT $HEADING"; [ -n "$WALL" ] && local_s="$(cut -d' ' -f1-2 <<<"$WALL") $(cut -d' ' -f3 <<<"$SPOT") $(cut -d' ' -f3 <<<"$WALL")"
		say "arrive: set-up: the $WALKER stands at ($local_s)${WALL:+, its back to a wall}; the $FRIEND 300 u ahead of it (console setpos)"
		place "$WALKER" $(cut -d' ' -f1-4 <<<"$local_s"); place "$FRIEND" $(along "$local_s" 300) 0; sleep 4
		si=$(standin_in "$FRIEND")
		[ -n "$si" ] || { say "arrive: no stand-in of the walker in the friend's game: skipped"; continue; }
		p0=$(pos_of "$WALKER"); f0=$(pos_of "$FRIEND"); rmark "$WALKER" arrive; rmark "$FRIEND" arrive
		track arrive
		say "arrive: the $FRIEND comes onto the $WALKER's spot: console player.moveto $si (its stand-in of the $WALKER; set-up, as a door or a fast travel lands them)"
		dc "$FRIEND" "console player.moveto $si" >/dev/null
		sleep 0.8; pa=$(pos_of "$WALKER"); fa=$(pos_of "$FRIEND")
		sleep "$SETTLE_S"; untrack
		d=$(drift "$WALKER" "$p0"); fd=$(drift "$FRIEND" "$fa")
		say "arrive: the $WALKER, its stick untouched, moved $d u (from ($p0) to ($(pos_of "$WALKER"))); the $FRIEND moved $fd u after it landed at ($fa); the two $(dist_xy "$(pos_of "$WALKER")" "$(pos_of "$FRIEND")") u apart now"
		say "arrive: counts: $WALKER $(counts "$WALKER"); $FRIEND $(counts "$FRIEND")"
		logs_since "$WALKER" arrive | while read -r l; do say "$l"; done
		logs_since "$FRIEND" arrive | while read -r l; do say "$l"; done
		MADE=$((MADE + 1))
		if is_int "$d" && [ "$d" -gt "$SHOVE" ]; then say "arrive: PUSHED: the $WALKER was moved $d u by the stand-in put in its body"; PUSHED="$PUSHED arrive"; else say "arrive: not pushed"; fi
		if [ -n "$WALL" ]; then
			for side in 1 -1; do
				p0=$(pos_of "$WALKER")
				dc "$WALKER" "pad stick l $side 0 $((STEP_S * 1000))" >/dev/null; sleep "$STEP_S"; sleep 0.5
				d=$(drift "$WALKER" "$p0")
				say "arrive: the $WALKER pushed the stick $([ "$side" = 1 ] && echo right || echo left) for $STEP_S s along the wall: moved $d u"
				is_int "$d" && [ "$d" -lt "$PAST" ] && { say "arrive: PINNED: it could not move along the wall"; HELD="$HELD pinned"; }
			done
			dc "$WALKER" "pad unplug" >/dev/null
		fi ;;
	meet)
		say "meet: set-up: the two placed $MEET_APART u apart on the line, facing each other (console setpos)"
		place host $(along "$SPOT $HEADING" "-$((MEET_APART / 2))") "$HEADING"
		place vm $(along "$SPOT $HEADING" "$((MEET_APART / 2))") "$(( (HEADING + 180) % 360 ))"; sleep 4
		rmark host meet; rmark vm meet
		track meet
		say "meet: both run at each other (the stick held ahead) for $MEET_S s, then let go"
		bash "$RIG/dcfast.sh" both "pad stick l 0 1 $(awk -v s="$MEET_S" 'BEGIN{ printf "%d", s * 1000 }')" >/dev/null
		sleep "$MEET_S"; sleep 0.3
		h0=$(pos_of host); v0=$(pos_of vm)
		sleep "$SETTLE_S"; untrack
		hd=$(drift host "$h0"); vd=$(drift vm "$v0")
		say "meet: as they let go the two were $(dist_xy "$h0" "$v0") u apart; in the $SETTLE_S s after, the host moved $hd u and the vm $vd u, their sticks untouched (now $(dist_xy "$(pos_of host)" "$(pos_of vm)") u apart)"
		say "meet: counts: host $(counts host); vm $(counts vm)"
		logs_since host meet | while read -r l; do say "$l"; done
		logs_since vm meet | while read -r l; do say "$l"; done
		MADE=$((MADE + 1))
		if { is_int "$hd" && [ "$hd" -gt "$SHOVE" ]; } || { is_int "$vd" && [ "$vd" -gt "$SHOVE" ]; }; then say "meet: PUSHED: a player moved with its stick untouched"; PUSHED="$PUSHED meet"; else say "meet: not pushed"; fi
		bash "$RIG/dcfast.sh" both "pad unplug" >/dev/null ;;
	*) say "unknown scene '$scene': skipped" ;;
	esac
done

rkeep host all; rkeep vm all
[ "$MADE" -gt 0 ] || verdict VOID "no scene could be made"
[ -n "$HELD$PUSHED" ] && verdict YES "held:${HELD:- none}; pushed:${PUSHED:- none}"
verdict NO "no scene held the walker or pushed a player ($MADE scene(s))"
