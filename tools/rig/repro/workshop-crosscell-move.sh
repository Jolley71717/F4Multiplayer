#!/bin/bash
# workshop-crosscell-move.sh: a piece the settlement came with, carried over a cell's edge, moves in the other game too (Nexus
# report 2026-12-03: "moved the Chemistry Bench at Sanctuary closer to the pre-war house; it never moved for the other player",
# while built pieces and moves that stayed in one cell did). The mover (MOVER=host, the default, or vm) walks to Sanctuary's
# workbench and presses E (workshop mode), walks to beside the piece, looks at it and presses E (the engine's grab), walks
# (a real walk) over the cell's edge with it held, looks down until the engine lets it be put down past the edge, and presses E.
# Then both games' references are read (dev refinfo: where each stands and the cell that holds it) and the other game's workshop
# counters. Default piece: Sanctuary's Armor Workbench (001A0CAD, a pre-placed piece a few hundred units west of the edge at
# x = -77824); Sanctuary's chemistry station (001AB6B9) sits by an edge too, but no walk reaches it there. The second run (the
# other mover) carries the same piece back over the same edge.
# Set-up by console, said so: a game not at Sanctuary goes there with coc SanctuaryExt; the mover's game is made Sanctuary's owner
# (WorkshopScript.SetOwnedByPlayer) when it isn't. Both games joined first (rig.sh join).
# REPRO: YES when the other game's piece does not stand where the mover's does (within 5 units); NO when it does, in the
# mover's cell; VOID when the carry could not be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
BENCH=000250FE
MOVER=${MOVER:-host}
PIECE=${PIECE:-001A0CAD}
EDGE_X=${EDGE_X:--77824}  # a cell's west edge (a multiple of 4096) between the piece and where it is carried
PAST=${PAST:-180}         # how far past the edge (units) the piece is put down
AWAY=${AWAY:-}            # "x y z": the other player waits there during the carry, where the piece's cell is gone from their
                          # game and the cell it goes into is not (console placement); then comes back to look
OTHER=$(other_game "$MOVER")
run_cap 1200
need_session
say "workshop-crosscell-move: $MOVER carries $PIECE over x=$EDGE_X; out $REPRO_OUT"
_place() { local i; i=$(dc "$1" "refinfo $2"); echo "$(field "$i" x) $(field "$i" y) $(field "$i" z) cell=$(field "$i" cell)"; }
_x() { field "$(dc "$1" "refinfo $2")" x; }
for w in host vm; do
	loc=$(dc $w status | grep -oE "location=[0-9A-F]+ '[^']*'")
	case "$loc" in *"Sanctuary"*) ;; *) say "set-up: $w is not at Sanctuary ($loc): console coc SanctuaryExt"; dc $w focus >/dev/null; dc $w "console coc SanctuaryExt" >/dev/null; sleep 5; wait_ingame $w 60;; esac
done
if [ "$(field "$(dc "$MOVER" "scriptvars $BENCH WorkshopScript OwnedByPlayer")" OwnedByPlayer)" != true ]; then
	say "set-up: the $MOVER's Sanctuary made its own (console $BENCH.cf WorkshopScript.SetOwnedByPlayer 1)"
	dc "$MOVER" "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3
fi
B_M=$(_place "$MOVER" "$PIECE"); B_O=$(_place "$OTHER" "$PIECE")
say "before: $MOVER $B_M | $OTHER $B_O"
px=$(_x "$MOVER" "$PIECE"); px=${px%.*}; is_int "$px" || verdict VOID "the $MOVER's game has no $PIECE loaded ($(dc "$MOVER" "refinfo $PIECE"))"
py=$(field "$(dc "$MOVER" "refinfo $PIECE")" y); py=${py%.*}
if [ "$px" -lt "$EDGE_X" ]; then DIR=1; else DIR=-1; fi   # +1: carried east over the edge, -1: west
if [ -n "$AWAY" ]; then
	# The other player stands where the piece's own cell has gone from their game but the cell it is carried into is still
	# there (console placement, said so): the piece is in memory there with no 3D when the move comes
	read -r awx awy awz <<<"$AWAY"
	say "set-up: the $OTHER's player placed at $awx $awy $awz by console (player.setpos), away from the piece's cell"
	dc "$OTHER" focus >/dev/null
	for ax in "x $awx" "y $awy" "z $awz"; do dc "$OTHER" "console player.setpos $ax" >/dev/null; sleep 1; done
	sleep 12
	AW=$(dc "$OTHER" "refinfo $PIECE")
	say "the $OTHER at $(pos_of "$OTHER") ($(cell_of "$OTHER")); its $PIECE: $(cut -c1-140 <<<"$AW")"
	[ "$(field "$AW" 3d)" = false ] || say "note: the $OTHER's $PIECE still has its 3D there: this run is not the detached case"
fi
C0=$(dc "$OTHER" 'net status' | grep -oE 'movedOwn=[0-9]+ movedOwnAcross=[0-9]+ ownRefused=[0-9]+|movedOwn=[0-9]+ ownRefused=[0-9]+')
rmark host; rmark vm
on_end dc "$MOVER" "pad unplug"
if ! _ws_in "$MOVER"; then
	ws_enter_real "$MOVER" $BENCH || verdict VOID "the $MOVER's real E at its workbench opened no workshop mode ($ENTER_SAID; rollover '$ROLLOVER')"
	say "the $MOVER is in workshop mode by its real E ($ENTER_SAID)"
	# the first visit's tutorial box can open a moment after ws_enter_real looked (the VM's, every fresh game): it holds the
	# player still, so it is closed (Enter) when it is up
	sleep 2; menu_open "$MOVER" MessageBoxMenu && { rkey "$MOVER" "$VK_ENTER"; sleep 1; say "closed the message box over workshop mode (Enter)"; }
fi
# beside the piece, on the side away from the edge, facing it: by way of the open ground north of the bench (VIA, spots split by
# commas; the bench itself stands in the straight line east from where its E is pressed)
IFS=, read -ra _via <<<"${VIA--79200 89850,-78900 89900}"
for wp in "${_via[@]}"; do rwalk "$MOVER" $wp 80; done
rwalk "$MOVER" $((px - DIR * 260)) "$py" 60
say "walked to beside $PIECE: $(pos_of "$MOVER") ($WALKED)"
grabbed=""
for try in 1 2 3; do
	dc "$MOVER" "turnto $PIECE 300 aim" >/dev/null; sleep 1
	sel=$(field "$(ws_state "$MOVER")" selected)
	if [ "$sel" != "$PIECE" ]; then say "try $try: $PIECE not highlighted (selected=$sel): a step closer"; rwalk "$MOVER" "$PIECE" 170 0.5; continue; fi
	rkey "$MOVER" $VK_E 100; sleep 1.5
	[ "$(field "$(ws_state "$MOVER")" held)" = "$PIECE" ] && { grabbed=1; break; }
	say "try $try: E did not pick it up ($KEY_SAID; $(ws_state "$MOVER" | cut -c1-160))"
done
[ -n "$grabbed" ] || verdict VOID "the $MOVER never picked $PIECE up with the real E"
say "the $MOVER holds $PIECE (the engine's grab by its real E), at $(_place "$MOVER" "$PIECE")"
# carried over the edge by a real walk: the held piece goes where the player looks, ahead of it
target=$((EDGE_X + DIR * PAST))
for leg in 0 80 160 240 320; do
	rwalk "$MOVER" $((target + DIR * leg)) "$py" 40 0.5
	hx=$(_x "$MOVER" "$PIECE"); hx=${hx%.*}
	is_int "$hx" && [ $(( (hx - EDGE_X) * DIR )) -ge $((PAST / 2)) ] && break
done
hx=$(_x "$MOVER" "$PIECE"); hx=${hx%.*}
is_int "$hx" && [ $(( (hx - EDGE_X) * DIR )) -gt 0 ] || verdict VOID "the held piece never went past the edge (at $(_place "$MOVER" "$PIECE"))"
# looked down (real mouse moves) and turned a little until the engine says it can be put down, still past the edge
green=""
for p in 20 30 40 15; do
	pitch_down "$MOVER" "$p"
	for t in 0 60 -120 180 -240; do
		[ "$t" = 0 ] || { dc "$MOVER" "mouse $t 0" >/dev/null; sleep 0.8; }
		s=$(ws_state "$MOVER"); hx=$(_x "$MOVER" "$PIECE"); hx=${hx%.*}
		if [ "$(field "$s" canPlace)" = true ] && is_int "$hx" && [ $(( (hx - EDGE_X) * DIR )) -gt 20 ]; then green=1; break 2; fi
	done
done
[ -n "$green" ] || verdict VOID "the engine never let the held piece be put down past the edge ($(ws_state "$MOVER" | grep -oE 'canPlace=[a-z]+ placeStatus=[0-9]+'); at $(_place "$MOVER" "$PIECE"))"
rkey "$MOVER" $VK_E 100; sleep 2
[ "$(field "$(ws_state "$MOVER")" held)" != "$PIECE" ] || verdict VOID "the $MOVER's E did not put it down ($(ws_state "$MOVER" | cut -c1-160))"
say "put down with the real E"
sleep 6
A_M=$(_place "$MOVER" "$PIECE"); A_O=$(_place "$OTHER" "$PIECE")
C1=$(dc "$OTHER" 'net status' | grep -oE 'movedOwn=[0-9]+ movedOwnAcross=[0-9]+ ownRefused=[0-9]+|movedOwn=[0-9]+ ownRefused=[0-9]+')
say "after: $MOVER $A_M | $OTHER $A_O"
say "$OTHER's workshop counters: before '$C0' after '$C1'"
rkeep host after; rkeep vm after
grep -hE "WorkshopSync: $PIECE moved" "$REPRO_OUT/after-$OTHER.log" | tail -2 | while read -r l; do say "$OTHER log: $l"; done
ws_leave "$MOVER"
if [ -n "$AWAY" ]; then
	# back to the settlement (console placement): the piece is drawn at its new spot, in its new cell
	say "the $OTHER's $PIECE while away, after the move: $(dc "$OTHER" "refinfo $PIECE" | cut -c1-140)"
	dc "$OTHER" focus >/dev/null
	for ax in "x $((px - 900))" "y $py" "z 8200"; do dc "$OTHER" "console player.setpos $ax" >/dev/null; sleep 1; done
	sleep 12
	A_O=$(_place "$OTHER" "$PIECE")
	say "the $OTHER back at $(pos_of "$OTHER"): its $PIECE $(dc "$OTHER" "refinfo $PIECE" | cut -c1-140); $OTHER game $(dc "$OTHER" status | grep -oE 'ingame=[a-z]+')"
fi
read -r mx my _ mc <<<"$A_M"; read -r ox oy _ oc <<<"$A_O"
d=$(dist_xy "${mx%.*} ${my%.*}" "${ox%.*} ${oy%.*}")
if is_int "$d" && [ "$d" -le 5 ] && [ "$mc" = "$oc" ]; then verdict NO "the $OTHER's $PIECE followed over the edge: $OTHER $A_O, $MOVER $A_M"; fi
verdict YES "the $OTHER's $PIECE is ${d:-?} units from the $MOVER's ($OTHER $A_O, $MOVER $A_M)"
