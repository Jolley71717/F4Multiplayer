#!/bin/bash
# standin-pa-climb.sh [rounds]: can a puppet (what a friend's stand-in is) climb into a power armor frame and out of it with the
# game's own animations (Furniture\PowerArmor EnterFromStand and ExitToStand), rather than be switched at once as a stand-in is today?
# The dev channel's `paclimb` runs the engine's furniture entry and exit a step at a time (Equipment::ClimbSetUp and the rest).
# An experiment ahead of the stand-in's climb itself. Each game on its own, out of any session (no stand-ins: the puppet is Piper,
# made one by the dev channel's `puppet`), the host's game first, then the VM's.
# Each round, in each game:
#   1. At Sanctuary (console coc SanctuaryExt when not there, said). Piper (00002F1F) enabled and brought to the player (console
#      moveto), made a puppet, and a frame (base 0004A9C1) placed at her (console placeatme). All console set-up, said.
#   2. paclimb setup: the frame as her current furniture, its marker picked and the puppet put at the entry point.
#   3. paclimb start, asked again every 0.25 s for up to 10 s until her sit state leaves 0; then up to 15 s for power armor state 2
#      (in), switched in by the entry's own graph event (ChairEnterHandler). Round 2 runs it with `ai` (the engine's AI update
#      let run 6 s, as a stand-in's climb into power armor is given today); round 1 without. From the first start she is held for the
#      furniture (Puppets::Hold) until in or out, so the clips carry her; let go, the log says how far she is from the frame.
#   4. After 3 s in: paclimb out (begun; stepped once the frame shows, and the engine finishes it at once from state 5 to 6,
#      seated in the frame; paclimb finish only if it stays at 5). Seated at 6, the plugin (Equipment::ClimbFrame) performs the
#      interaction exit action at once with the AI let run (its package logged as it changes), and 10 s later, if still
#      seated, stops it at once (StopInteractingQuick), each logged.
#      Up to 22 s for power armor state 7 (ExtraPowerArmor gone).
#   5. Piper let go (puppet 0), the frame disabled and marked for delete.
# Every change of her states is in the plugin log ("Equipment: climb"), kept with the dev channel's answers.
# REPRO: NO when every round in both games got in through the sit machine (sit state 1 or 2 seen, then in) and out through state 6
# to 7 by an animated get-up (not the quick stop), let go in within 40 units of the frame, with no crash: the engine's climb runs on a puppet. YES when a round never left sit state 0, never got in, was let go in away from the frame, or never got out,
# or a game crashed or stopped answering (the steps and states said). VOID when the set-up failed (no Piper, no frame) or a game is
# in a session.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. "$RIG/crashlib.sh"
ROUNDS=${1:-2}; AI_MODE=${2:-alternate}; PIPER=00002F1F; FRAME_BASE=0004A9C1  # AI_MODE: alternate (even rounds `ai`), all or none
for w in host vm; do
	dc $w 'net status' | grep -q 'puppet=FF' && verdict VOID "$w's game is in a session (it has a stand-in): run this out of any session"
done
CH0=$(crash_list_host); CV0=$(crash_list_vm)
crashed() {
	local nh nv w
	nh=$(crash_new "$CH0" "$(crash_list_host)"); nv=$(crash_new "$CV0" "$(crash_list_vm)")
	CRASH="${nh:+host crash log: $nh; }${nv:+vm crash log: $nv; }"
	for w in host vm; do dc "$w" status | grep -q 'ingame=' || CRASH="$CRASH$w does not answer ($(dc "$w" status | cut -c1-80)); "; done
	[ -n "$CRASH" ]
}
alive_or_yes() { crashed || return 0; rkeep vm pa-climb; rkeep host pa-climb; verdict YES "$1: $CRASH"; }

FRAME=""; W=""
frame_off() { [ -n "$FRAME" ] && [ -n "$W" ] || return 0; dc $W "console $FRAME.disable" >/dev/null; dc $W "console $FRAME.markfordelete" >/dev/null; FRAME=""; }
let_go() { [ -n "$W" ] && dc $W "puppet $PIPER 0" >/dev/null; frame_off; }
on_end let_go

climb() { dc $W "paclimb $PIPER $*"; }
st() { climb status; }
pa_is() { [ "$(field "$(st)" pa)" = "$1" ]; }
interacting_is() { [ "$(field "$(st)" interacting)" = "$1" ]; }
pa_past() { local p; p=$(field "$(st)" pa); [ -n "$p" ] && [ "$p" -ge "$1" ]; }

FAILED=""; RAN=0
fail() { FAILED="$FAILED $W/$1"; say "$W round $round: FAIL: $2"; }

for W in host vm; do
	loc=$(dc $W status | grep -oE "location=[0-9A-F]+ '[^']*'")
	case "$loc" in *"Sanctuary"*) ;; *) say "set-up: $W is not at Sanctuary ($loc): console coc SanctuaryExt"; dc $W focus >/dev/null; dc $W "console coc SanctuaryExt" >/dev/null; sleep 5; wait_ingame $W 60;; esac
	for round in $(seq 1 "$ROUNDS"); do
		case "$AI_MODE" in all) AI=ai;; none) AI="";; *) AI=""; [ $((round % 2)) -eq 0 ] && AI=ai;; esac
		say "$W round $round${AI:+ (ai)}: set-up: Piper enabled and brought to the player (console moveto), made a puppet, a frame placed at her (console placeatme)"
		dc $W "puppet $PIPER 0" >/dev/null
		dc $W "console $PIPER.enable" >/dev/null; sleep 1
		dc $W "console $PIPER.moveto player" >/dev/null; sleep 3
		r=$(dc $W "puppet $PIPER"); grep -q '^puppeted' <<<"$r" || verdict VOID "$W: Piper not made a puppet: $r"
		before=$(dc $W "refs 42 1500" | grep -oE "[0-9A-F]{8} base=$FRAME_BASE" | cut -c1-8)
		dc $W "console $PIPER.placeatme $FRAME_BASE" >/dev/null; sleep 2
		FRAME=""
		for r in $(dc $W "refs 42 1500" | grep -oE "[0-9A-F]{8} base=$FRAME_BASE" | cut -c1-8); do
			grep -qx "$r" <<<"$before" && continue
			[ "$(field "$(dc $W "refinfo $r")" disabled)" = true ] && continue
			FRAME=$r; break
		done
		[ -n "$FRAME" ] || verdict VOID "$W round $round: no new frame listed after placeatme"
		worn_before=$(dc $W "equipped $PIPER" | grep -oE "[0-9A-F]{8} '" | cut -c1-8 | sort -u)
		in_frame_before=$(dc $W "contents $FRAME" | grep -oE " [0-9A-F]{8}x" | cut -c2-9 | sort -u)
		rmark $W climb
		dc $W "trace start 30" >/dev/null
		say "$W round $round: setup: $(climb setup $FRAME | cut -c1-260)"
		alive_or_yes "$W round $round setup"; sleep 2
		# 3. in
		t0=$SECONDS; sat=""
		for i in $(seq 1 40); do
			r=$(climb start $AI); s=$(field "$r" sit)
			[ "$i" -eq 1 ] && say "$W round $round: first start: $(cut -c1-200 <<<"$r")"
			[ -n "$s" ] && [ "$s" != 0 ] && { sat=$s; break; }
			sleep 0.25
		done
		alive_or_yes "$W round $round start"
		if [ -z "$sat" ]; then
			fail in-nosit "the sit state never left 0 after 40 starts: $(st | cut -c1-200)"
			let_go; continue
		fi
		say "$W round $round: sit state $sat after $((SECONDS - t0)) s; waiting for power armor state 2"
		if wait_for 15 pa_is 2; then
			say "$W round $round: in after $((SECONDS - t0)) s: $(st | cut -c1-200)"
		else
			fail in-notin "not in after 15 s: $(st | cut -c1-200)"
			alive_or_yes "$W round $round in"; let_go; continue
		fi
		alive_or_yes "$W round $round in"
		# the frame's pieces go on her with the switch-in (Equipment::ClimbSetUp keeps them in the frame)
		worn_in=$(dc $W "equipped $PIPER")
		# what she put on that was in the frame before (the engine's own frame skin, worn in any frame, is in neither)
		from_frame=$(grep -oE "[0-9A-F]{8} '" <<<"$worn_in" | cut -c1-8 | sort -u | comm -23 - <(echo "$worn_before"))
		from_frame=$(comm -12 <(echo "$from_frame") <(echo "$in_frame_before") | grep .)
		say "$W round $round: put on from the frame: $(echo $from_frame)"
		[ -n "$from_frame" ] || fail pieces-not-worn "nothing worn in the frame that she did not wear before"
		say "$W round $round: worn in the frame: $(cut -c1-300 <<<"$worn_in")"
		dc $W "anim $PIPER" | cut -c1-300 | sed "s/^/$(date +%T) $W anim in: /" >> "$REPRO_OUT/run.log"
		sleep 3
		# 4. out
		t1=$SECONDS
		say "$W round $round: out: $(climb out | cut -c1-200)"
		alive_or_yes "$W round $round out"
		# the step waits for the frame's 3D (at most 5 s, Equipment::ClimbFrame); the engine's own update then finishes it from
		# state 5 to 6, seated in the frame (the run of 2026-12-16: 5 lasted 0.1 s), so 5 or past it
		if wait_for 8 pa_past 5; then say "$W round $round: state $(field "$(st)" pa) after $((SECONDS - t1)) s: $(st | cut -c1-200)"
		else say "$W round $round: not at state 5 after 8 s: $(st | cut -c1-200)"; fi
		alive_or_yes "$W round $round step"
		if pa_is 5; then
			fin=""
			for i in $(seq 1 10); do
				r=$(climb finish); grep -q '^error' <<<"$r" || { fin=1; say "$W round $round: finish: $(cut -c1-200 <<<"$r")"; break; }
				sleep 0.5
			done
			[ -n "$fin" ] || say "$W round $round: finish refused 10 times: $(cut -c1-200 <<<"$r")"
		fi
		# seated at 6: ClimbFrame performs the interaction exit action at once, and 10 s later stops it at once if still seated
		if wait_for 22 pa_is 7; then
			say "$W round $round: out after $((SECONDS - t1)) s: $(st | cut -c1-200)"
		else
			fail out "not out 22 s after state 6: $(st | cut -c1-200)"
		fi
		alive_or_yes "$W round $round finish"
		# and back into the frame with the way out: an armored frame went in, an armored frame is left (a run-6 video showed
		# the pieces gone from both once she was in, the frame emptied at set-up)
		left=$(dc $W "contents $FRAME")
		missing=""
		for p in $from_frame; do grep -q " $p"x <<<"$left" || missing="$missing $p"; done
		say "$W round $round: left in the frame after the way out: $(cut -c1-300 <<<"$left")"
		[ -z "$missing" ] || fail pieces-lost "put on from the frame but not back in it after the way out:$missing"
		dc $W "anim $PIPER" | cut -c1-300 | sed "s/^/$(date +%T) $W anim out: /" >> "$REPRO_OUT/run.log"
		dc $W "trace stop" >/dev/null
		rsince $W climb | grep -E "Equipment: climb|ChairEnter|power armor" > "$REPRO_OUT/climb-$W-$round.log"
		how=$(grep -oE "interaction exit action [a-z ]*|stopped at once" "$REPRO_OUT/climb-$W-$round.log" | tail -1)
		say "$W round $round: $(grep -c 'Equipment: climb' "$REPRO_OUT/climb-$W-$round.log") state changes logged (climb-$W-$round.log); last get-up step: ${how:-none}"
		grep -q "stopped at once" "$REPRO_OUT/climb-$W-$round.log" && fail out-quick "stood up only by StopInteractingQuick (no get-up animation)"
		# held for the furniture on the way in, the enter clip carries her into the frame: let go in at the frame's place
		in_at=$(grep -oE "let go in, [0-9-]+ units" "$REPRO_OUT/climb-$W-$round.log" | grep -oE "[0-9-]+" | tail -1)
		out_at=$(grep -oE "let go out, [0-9-]+ units" "$REPRO_OUT/climb-$W-$round.log" | grep -oE "[0-9-]+" | tail -1)
		say "$W round $round: $(grep -oE "the warp after failed paths: [a-z ]+" "$REPRO_OUT/climb-$W-$round.log" | head -1)"
		say "$W round $round: let go in ${in_at:-never} units from the frame, out ${out_at:-never}"
		# a way in broken off: let go where she stood and put in at once instead (Equipment::ClimbFrame), said and failed
		if grep -q "the way in broke off" "$REPRO_OUT/climb-$W-$round.log"; then
			say "$W round $round: $(grep -oE "the way in broke off.*" "$REPRO_OUT/climb-$W-$round.log" | head -1 | cut -c1-400)"
			say "$W round $round: $(grep -oE "put in the frame at once instead: [a-z]+" "$REPRO_OUT/climb-$W-$round.log" | head -1)"
			say "$W round $round: who set her sit state before it: $(sed "/the way in broke off/q" "$REPRO_OUT/climb-$W-$round.log" | grep -oE "sit state set to .*" | tail -3 | tr '\n' '|' | cut -c1-600)"
			fail in-abort "the way in broke off (the lines above)"
		else
			{ [ -n "$in_at" ] && [ "$in_at" -ge 0 ] && [ "$in_at" -le 40 ]; } || fail in-place "not let go inside the frame (in at ${in_at:-never} units)"
		fi
		RAN=$((RAN + 1))
		let_go; sleep 2
	done
done
rkeep host pa-climb; rkeep vm pa-climb
[ "$RAN" -gt 0 ] || verdict VOID "no round ran"
[ -z "$FAILED" ] && verdict NO "the engine's climb in and out ran on a puppet in every round ($RAN) in both games"
verdict YES "failed:$FAILED"
