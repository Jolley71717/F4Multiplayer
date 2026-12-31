#!/bin/bash
# placed-suit.sh <part>: one power armor frame the game itself placed (000370E3, a T-45 without a core in the open, nobody's, which every
# game has under the same id), used by the host, seen, borrowed and later used for themself by the friend.
#   setup    both players beside it on the museum's roof (console cow and setpos), Out of Time (0001CC2A) and When Freedom Calls
#            (001A001C) stopped in both games by console, as they hold this suit while they run; in neither game its first fill counts as a change
#   used     the host puts a core in (console), WALKS to it, gets in by a real E, walks off in it and climbs out. The friend sees a copy
#            there with the host's pieces; the friend's own frame has not moved, holds what it held and is drawn
#   under    the host's suit put back where the frame stood (console setpos, for the walk): the friend's own is not drawn while the copy
#            stands on it, untouched. With a second word 'held' (setup's too) the quests run until then: first the friend's own stays,
#            drawn and with no copy on it, then they are stopped, and it goes undrawn without a reload. The friend makes a real F5
#   alone    the friend leaves the session (dev net leave) and loads that save (a real F9): their own frame has its pieces, counts as unchanged, is
#            drawn, and no copy is left
#   borrow   (after joining again) the friend walks to the copy, E: lent by the host, walked in, given back, the host's pieces as before
#   mine     the friend gets into their OWN frame: theirs from now on, the host's stays where it is, drawn, with its pieces
#   reports  a suit of the host's own, placed by console, seen by the friend before the host ever got in (1459) and after they got out (1460)
#   apart, missing, strip, bare, after   (a plan of their own) the two players' reports as their games had them: a placed suit of the host's in
#            Sanctuary, off in the friend's world, which the host never got into (1459), then the friend's own bare but for a core, on the same spot (1460)
#   raider   (a plan of its own) a raider of the host's world gets into the frame, walks off after the host and gets out: the friend's own
#            untouched frame stands there too, one frame alone, also after the area is loaded again
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/placed-suit}}
. ./lib.sh
RUNPLAN_LIB=1; . "$RIG/assert.sh" >/dev/null 2>&1; . "$RIG/state.sh"; . "$RIG/steps.sh"; . "$RIG/rigops.sh"
REPRO_YES_EXIT=1; run_cap 400
R=000370E3; CORE=00075FE4; X=-55701; Y=68383; Z=6828; BAD=""; PART=$1; HELD=$2; KEEP=$REPRO_OUT/keep
bad() { BAD="$BAD $1;"; say "BAD $1"; }
ops_say() { say "$*"; }
clean() { dc vm 'pad unplug' >/dev/null; dc host 'pad unplug' >/dev/null; }
on_end clean
keep() { grep -v "^$1=" "$KEEP" > "$KEEP.new" 2>/dev/null; echo "$1=$2" >> "$KEEP.new"; mv -f "$KEEP.new" "$KEEP"; }
kept() { grep "^$1=" "$KEEP" 2>/dev/null | cut -d= -f2-; }
pieces() { local r; r=$(dc "$1" "contents $2"); grep -qi 'no inventory' <<<"$r" && return; grep -oE '[0-9A-F]{8}x[0-9]+' <<<"$r" | sort | tr '\n' ' '; }
look() { dc "$1" "mirror $R"; }
spot() { dc "$1" "refinfo $2" | awk '{ for (i = 1; i <= NF; i++) { if ($i ~ /^x=/) x = substr($i, 3); if ($i ~ /^y=/) y = substr($i, 3) } } END { printf "%.0f %.0f", x, y }'; }
near() { local n; n=$(dist_xy "$1" "$2"); is_int "$n" && [ "$n" -le "$3" ]; }
changed() { [ "$(field "$(look "$1")" changed)" = true ]; }   # by what it holds against its base's fill (FrameShare::ChangedHere), the game's 0x20 alone is set by a leveled fill too
copy_of() { local c; c=$(field "$(look "$1")" copy); [ "$c" = 00000000 ] || echo "$c"; }
say_both() { local w; for w in host vm; do say "$1: $w: $(look $w)"; done; }
get_in() {   # get_in <who> <ref>
	local f t; f=$(spot "$1" "$2"); rwalk "$1" "${f% *}" "${f#* }" 110; say "$1 walked: $WALKED"
	for t in 1 2 3 4; do rpress_e "$1" "$2"; say "$1's E $t: crosshair '$ROLLOVER', $PRESS_DIST units"; wait_for 9 pa_in "$1" && return 0
		[ $t = 2 ] && { dc "$1" 'pad stick l 1 0 500' >/dev/null; sleep 1; dc "$1" 'pad unplug' >/dev/null; }; done
	return 1
}
untouched_there() {   # untouched_there <label>: the friend's own frame, as it was at the set-up
	near "$(spot vm $R)" "$X $Y" 40 || bad "$1: the friend's own frame moved to $(spot vm $R)"
	[ "$(pieces vm $R)" = "$(kept vm0)" ] || bad "$1: the friend's own frame held '$(kept vm0)' and holds '$(pieces vm $R)'"
	changed vm && bad "$1: the friend's own frame counts as changed"
	return 0
}
finish() { [ -z "$BAD" ] || verdict YES "$BAD"; verdict NO "$1"; }

free_it() {   # the two quests that hold this suit (an alias of 0001CC2A, borrowed by 001A001C) stopped by console: a quest's suit is never hidden or moved
	local w; for w in host vm; do dc $w "console stopquest 001A001C" >/dev/null; dc $w "console stopquest 0001CC2A" >/dev/null; done; sleep 4
	for w in ${1:-host vm}; do [ "$(field "$(look $w)" untouched)" = true ] || verdict VOID "$w: the suit still counts as somebody's with those quests stopped ($(look $w))"; done
}
[ "$PART" = alone ] || need_session
case "$PART" in
setup)
	: > "$KEEP"
	for w in host vm; do dc $w "god on" >/dev/null; dc $w "console cow Commonwealth -14 16" >/dev/null; done; sleep 15
	wait_ingame host 60 && wait_ingame vm 60 || verdict VOID "a game did not come back from its loading"
	beside() { local a; for a in "x $((X + $2))" "y $Y" "z $((Z + 25))"; do dc "$1" "console player.setpos $a" >/dev/null; done; }
	beside host 120; beside vm -200; sleep 8
	for w in host vm; do z=$(field "$(dc $w pos)" z); [ "${z%.*}" -gt $((Z - 60)) ] || verdict VOID "$w does not stand beside it (z $z)"; done
	for w in host vm; do [ "$(field "$(dc $w "refinfo $R")" 3d)" = true ] || verdict VOID "$w has no 3D of $R"; done
	[ "$HELD" = held ] || free_it; say_both setup
	for w in host vm; do changed $w && bad "FIRST FILL: $w's frame counts as changed with nobody ever at it"; done
	keep vm0 "$(pieces vm $R)"; keep host0 "$(pieces host $R)"; say "it holds: host '$(kept host0)', friend '$(kept vm0)'"
	[ -n "$(kept vm0)" ] || verdict VOID "the frame is empty in the friend's game"
	finish "beside it, untouched in both games" ;;
used)
	dc host "console $R.additem $CORE 1" >/dev/null; sleep 2; rmark host used; rmark vm used
	get_in host $R || verdict VOID "the host did not get in"
	sleep 4; say_both worn; untouched_there "while the host wears theirs"
	a=$(pos_of host); dc host 'pad stick l 0 1 4000' >/dev/null; sleep 5; dc host 'pad unplug' >/dev/null; say "the host walked $(dist_xy "$a" "$(pos_of host)") units in it"
	pa_climb_out host 3 || verdict VOID "the host doesn't get out: $PA_DIAG"
	sleep 5; keep host1 "$(pieces host $R)"; H=$(spot host $R); say "the host's suit stands at $H with '$(kept host1)'"
	near "$H" "$X $Y" 100 && verdict VOID "the host's suit was not moved from its first spot"
	_seen() { C=$(copy_of vm); [ -n "$C" ] && near "$(spot vm "$C")" "$H" 40; }
	wait_for 30 _seen || bad "the friend has no copy at the host's suit ($(look vm))"
	say_both parked
	[ -z "$C" ] || { p=$(pieces vm "$C"); say "the friend's copy $C holds '$p'"; [ -n "$p" ] || bad "the friend's copy is empty"; }
	untouched_there "the host's parked elsewhere"
	[ "$(field "$(look vm)" drawn)" = true ] || bad "the friend's own frame is not drawn with nothing on its spot"
	finish "the host's suit is shown as a copy; the friend's own frame is as it was" ;;
under)
	for a in "x $X" "y $Y" "z $Z"; do dc host "console $R.setpos $a" >/dev/null; done
	_hid() { [ "$(field "$(look vm)" hidden)" = true ]; }
	if [ "$HELD" = held ]; then   # the quests still hold it: the friend's own stays and is drawn, and ends of them mid-session are noticed without a reload
		sleep 12; say_both "the quests hold it"; _hid && bad "the friend's own frame is hidden while a quest holds it"
		[ -z "$(copy_of vm)" ] || bad "the host's copy stands on a frame the friend's quest holds"
		free_it vm; say "both quests stopped by console, in the session"
	fi
	wait_for 40 _hid || bad "the friend's own frame is still drawn under the copy ($(look vm))"
	say_both under; untouched_there "under the copy"; sleep 2
	rquicksave vm || verdict VOID "the friend's F5 made no save"; say "saved: $QUICK_SAVED"
	sleep 3; say_both saved; _hid || bad "after the save the friend's own frame is drawn under the copy"
	finish "not drawn under the copy, untouched, and saved so" ;;
alone)
	dc vm "net leave" >/dev/null; sleep 5; say "left: $(look vm)"
	[ "$(field "$(look vm)" drawn)" = true ] || bad "the friend left and their own frame is still not drawn"
	rquickload vm || verdict VOID "the friend's F9 loaded nothing"; say "loaded: $QUICK_LOADED"; sleep 6
	say "alone: $(look vm)"; untouched_there "the save loaded without a session"
	[ "$(field "$(look vm)" drawn)" = true ] || bad "loaded without a session, the friend's own frame is not drawn"
	f=$(dc vm "paframes 400"); say "frames there: $f"; n=$(tr ';' '\n' <<<"$f" | grep -c ' disabled=false 3d=true '); [ "$n" = 1 ] || bad "$n frames there, not 1: a copy came with the save"
	finish "the save holds the friend's own frame alone, whole and drawn" ;;
borrow)
	wait_for 40 eval '[ -n "$(copy_of vm)" ]' || verdict VOID "the friend has no copy of the host's suit after joining again ($(look vm))"
	h0=$(pieces host $R); rmark host borrow; rmark vm borrow; C=$(copy_of vm); say "the copy: $C; the host's holds '$h0'"
	get_in vm "$C" || { rsince vm borrow | grep -E "FrameLoans|FriendFrame" | tail -6 | cut -c1-260 | while read -r l; do say "vm: $l"; done; verdict YES "the friend did not get into the copy"; }
	rsince vm borrow | grep -q 'FrameLoans: player [0-9]* lent us frame' || bad "the friend is in it and no loan took place"
	sleep 4; untouched_there "while the friend wears the host's"
	a=$(pos_of vm); dc vm 'pad stick l 0 1 4000' >/dev/null; sleep 5; dc vm 'pad unplug' >/dev/null; say "the friend walked $(dist_xy "$a" "$(pos_of vm)") units in it"
	pa_climb_out vm 3 || verdict YES "the friend doesn't get out: $PA_DIAG;$BAD"
	_back() { rsince host borrow | grep -qE "FrameLoans: player [0-9]+ gave our frame $R back"; }
	wait_for 20 _back || bad "the host's log doesn't say the suit came back"; sleep 5
	h1=$(pieces host $R); [ "$h1" = "$h0" ] || bad "the host's suit held '$h0' and holds '$h1'"
	say_both given-back; untouched_there "given back"
	[ "$(field "$(look host)" mine)" = true ] || bad "the host's suit is no longer the host's"
	finish "lent, walked in, given back whole; the friend's own frame untouched" ;;
mine)
	H=$(spot host $R); h0=$(pieces host $R); dc vm "console $R.additem $CORE 1" >/dev/null; sleep 2
	get_in vm $R || verdict VOID "the friend did not get into their own frame"
	sleep 4; a=$(pos_of vm); dc vm 'pad stick l 0 1 4000' >/dev/null; sleep 5; dc vm 'pad unplug' >/dev/null; say "the friend walked $(dist_xy "$a" "$(pos_of vm)") units"
	pa_climb_out vm 3 || verdict YES "the friend doesn't get out of their own: $PA_DIAG"
	sleep 6; V=$(spot vm $R); say_both two-suits
	_theirs() { C=$(copy_of host); [ -n "$C" ] && near "$(spot host "$C")" "$V" 40; }
	wait_for 30 _theirs || bad "the host has no copy of the friend's suit ($(look host))"
	near "$(spot host $R)" "$H" 5 || bad "the host's own suit moved from $H to $(spot host $R)"
	[ "$(pieces host $R)" = "$h0" ] || bad "the host's own suit held '$h0' and holds '$(pieces host $R)'"
	[ "$(field "$(look host)" drawn)" = true ] || bad "the host's own suit is not drawn"
	finish "two suits of the same id: each player's own stands where they left it" ;;
raider)   # raider: an NPC of the host's world walks off in the frame; the friend's own, untouched, stands where it was left, also after a reload
	rmark host raider; rmark vm raider
	r=$(dc host "spawnenemies 001AE38D 1 300" | grep -oE 'FF[0-9A-F]{6}' | head -1); [ -n "$r" ] || verdict VOID "no raider was made"
	dc host "console $r.moveto player 0 100 5" >/dev/null   # onto the roof: it may have been made in the street
	sleep 5; dc host "console $r.cf \"Actor.SwitchToPowerArmor\" $R" >/dev/null
	_in() { [ "$(field "$(dc host "refinfo $R")" disabled)" = true ]; }
	wait_for 40 _in || verdict VOID "the raider $r did not get into $R ($(dc host "refinfo $R" | cut -c1-200))"
	say "raider $r (set-up, dev spawnenemies) is in the frame in the host's game"; sleep 5
	a=$(pos_of host); rwalk host $((X + 1500)) "$Y" 150; say "the host walked: $WALKED; the raider goes after them"; sleep 12
	near "$(spot host "$r")" "$X $Y" 200 && { say "the raider stayed on the roof: set beside the host (console moveto), in the frame"; dc host "console $r.moveto player 300 0 20" >/dev/null; sleep 6; }
	dc host "console $r.cf \"Actor.SwitchToPowerArmor\" None" >/dev/null
	_out() { ! _in; }
	wait_for 40 _out || verdict VOID "the raider did not get out"
	sleep 4; H=$(spot host $R); say "the host's frame stands at $H, $(dist_xy "$H" "$X $Y") units from its first spot"
	near "$H" "$X $Y" 150 && verdict VOID "the raider did not walk off in it"
	_there() { near "$(spot vm $R)" "$(spot host $R)" 40; }
	if ! wait_for 40 _there; then rwalk vm ${H% *} ${H#* } 400; wait_for 20 _there || bad "the friend's frame stands at $(spot vm $R), the host's at $(spot host $R)"; fi
	say_both raider
	one() { local f n; f=$(dc vm "paframes 5000"); say "$1: the friend's frames near: $f"; n=$(tr ';' '\n' <<<"$f" | grep -c ' disabled=false 3d=true '); [ "$n" = 1 ] || bad "$1: the friend has $n frames there, not 1"; }
	one "left"
	dc vm "console cow Commonwealth 0 0" >/dev/null; sleep 20; wait_ingame vm 60 || verdict VOID "the friend's game did not come back"
	dc vm "console cow Commonwealth -14 16" >/dev/null; sleep 20; wait_ingame vm 60 || verdict VOID "the friend's game did not come back"
	dc vm "console player.setpos x $((${H% *} + 300))" >/dev/null; dc vm "console player.setpos y ${H#* }" >/dev/null; sleep 10
	_there || bad "after a reload of the area the friend's frame stands at $(spot vm $R), the host's at $(spot host $R)"
	one "reloaded"; changed vm && bad "the friend's frame counts as changed"
	finish "one frame where the raider left it, in both games, also after a reload" ;;
reports)   # reports: a suit the host has standing at hand, which the host never got into: the friend sees it with its plates (issue 1459), and still does once the host got in and out (issue 1460)
	list() { dc "$1" "refs 42 $2" | grep -oE 'FF[0-9A-F]{6}' | sort -u; }
	new() { comm -13 <(tr ' ' '\n' <<<"$1" | sort -u) <(list "$2" 3000) | head -1; }
	h=$(list host 3000 | tr '\n' ' '); v=$(list vm 3000 | tr '\n' ' ')
	dc host "console player.placeatme 0019DED9 1" >/dev/null; sleep 4; P=$(new "$h" host); [ -n "$P" ] || verdict VOID "no suit was made"
	say "flags: the new suit before anything was added: $(dc host "mirror $P" | cut -c1-400)"
	dc host "console $P.moveto player 0 260 5" >/dev/null; dc host "console $P.additem $CORE 1" >/dev/null
	_copy() { C=$(new "$v" vm); [ -n "$C" ] && [ "$(field "$(dc vm "refinfo $C")" 3d)" = true ]; }
	plates() { tr ' ' '\n' <<<"$(pieces "$1" "$2")" | grep -v "^$CORE" | grep . | tr '\n' ' '; }
	if wait_for 30 _copy; then sleep 4; p0=$(plates vm "$C"); say "1459: the host never got into $P ('$(plates host "$P")'); the friend sees a copy $C with '$p0'"
	else say "1459: SEEN: the friend has nothing where the host's suit $P stands"; bad "1459: the friend doesn't see a suit the host never got into"; p0=""; fi
	[ -n "$p0" ] || bad "1459: the friend sees no plates on it"
	get_in host "$P" || verdict VOID "the host did not get into $P;$BAD"; sleep 5
	pa_climb_out host 3 || verdict VOID "the host doesn't get out: $PA_DIAG;$BAD"
	T0=$(date +%s); for i in 1 2 3 4 5 6; do C=$(new "$v" vm); say "1460: $(($(date +%s) - T0)) s after the host got out, the friend's copy '${C:-none}' has '$([ -n "$C" ] && plates vm "$C")', the host's '$(plates host "$P")'"; sleep 2; done
	[ -n "$C" ] && [ "$(plates vm "$C" | wc -w)" = "$(plates host "$P" | wc -w)" ] || bad "1460: the plates on the friend's copy are not those the host's suit holds"
	finish "the friend sees the plates before the host ever got in and after they got out" ;;
apart | strip)   # the friend out of the session: the two worlds set up by console, as the players' saves had them
	dc vm "net leave" >/dev/null; _left() { ! grep -q "status=joined" <<<"$(dc vm "net status")"; }; wait_for 20 _left || verdict VOID "the friend did not leave"; sleep 4
	if [ "$PART" = apart ]; then
		: > "$KEEP"; for w in host vm; do dc $w "god on" >/dev/null; done
		for w in host vm; do dc $w "console 000250FE.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; done; sleep 2   # the settlement is theirs in both worlds
		free_it; dc host "console $R.moveto player 0 260 5" >/dev/null; sleep 4
		# a frame brought here before its first sight was never filled: the six pieces it would have, by console
		[ -n "$(pieces host $R)" ] || for p in 00154ABD 00154ABE 00154ABF 00154AC0 00154AC1 00154AC2; do dc host "console $R.additem $p 1" >/dev/null; done; sleep 2
		keep at "$(dc host "refinfo $R" | grep -oE ' [xyz]=[-0-9.]+' | cut -d= -f2 | tr '\n' ' ')"
		dc vm "console $R.moveto player 0 260 5" >/dev/null; sleep 3; dc vm "console $R.disable" >/dev/null
	else
		dc vm "console $R.enable" >/dev/null; sleep 3; for p in $(pieces vm $R); do [ "${p%x*}" = $CORE ] || dc vm "console $R.removeitem ${p%x*} ${p#*x}" >/dev/null; done; dc vm "console $R.additem $CORE 1" >/dev/null; sleep 2; keep own "$(pieces vm $R)"
	fi
	read -r x y z <<<"$(kept at)"; [ -n "$z" ] || verdict VOID "no spot of the host's suit"
	for a in "x $x" "y $y" "z $z"; do dc vm "console $R.setpos $a" >/dev/null; done; sleep 4
	for w in host vm; do say "$w: $(dc $w "refinfo $R" | cut -c1-260)"; say "$w: holds '$(pieces $w $R)' $(look $w)"; done
	[ "$(pieces host $R | wc -w)" = 6 ] || verdict VOID "the host's suit has not six pieces"
	[ "$PART" = apart ] || [ "$(kept own)" = "${CORE}x1 " ] || verdict VOID "the friend's own does not hold one core alone ('$(kept own)')"
	finish "set up; the friend joins again next" ;;
after)   # the friend out of the session: their own frame drawn again, with what was left in it
	dc vm "net leave" >/dev/null; sleep 8; say "after: $(dc vm "refinfo $R" | cut -c1-240) $(look vm)"
	[ "$(pieces vm $R)" = "$(kept own)" ] || bad "after the session the friend's own frame held '$(kept own)' and holds '$(pieces vm $R)'"
	[ "$(field "$(look vm)" drawn)" = true ] || bad "after the session the friend's own frame is not drawn"
	finish "the friend's own frame is back with its core" ;;
missing | bare)
	_six() { C=$(copy_of vm); [ -n "$C" ] && [ "$(field "$(dc vm "refinfo $C")" 3d)" = true ] && [ "$(pieces vm "$C" | grep -oE '[0-9A-F]{8}x1' | grep -vc "^$CORE")" = 6 ]; }
	wait_for 60 _six || bad "joined: the friend has no copy of the host's suit with six pieces (copy '$(copy_of vm)', '$([ -n "$(copy_of vm)" ] && pieces vm "$(copy_of vm)")')"
	say_both "$PART"; say "the friend's copy: '$C' $(dc vm "refinfo ${C:-0}" | cut -c1-240)"
	if [ "$PART" = bare ]; then
		[ "$(field "$(look vm)" hidden)" = true ] || bad "the friend's own bare frame is drawn over the copy"
		dc host "console $R.additem $CORE 1" >/dev/null; sleep 2; get_in host $R || verdict VOID "the host did not get in;$BAD"; sleep 5
		pa_climb_out host 3 || verdict VOID "the host doesn't get out: $PA_DIAG;$BAD"; sleep 5
		wait_for 40 _six || bad "after the host got in and out: the friend has no copy with six pieces (copy '$(copy_of vm)')"
		say_both "in and out"; [ "$(pieces vm $R)" = "$(kept own)" ] || bad "the friend's own frame held '$(kept own)' and holds '$(pieces vm $R)'"
	fi
	finish "$PART: the friend sees the host's suit with its six pieces" ;;
*) verdict VOID "no such part '$PART'" ;;
esac
