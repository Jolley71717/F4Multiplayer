#!/bin/bash
# sneak-control.sh: what the engine itself makes of sneak perks, on the host's own player (the control for sneak-two.sh, PR #1250). Prints; judges nothing.
# The same raider's place, in front and from behind, without and with every sneak perk and Agility 10; the friend's stand-in read beside it.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 300; need_session; PERKS="0004C935 000B9882 000B9883 000B9884 000B9881"; R=""
sn() { dc host "sneaking $1"; }
skilled() { local p; for p in $PERKS; do dc host "console player.$1 $p" >/dev/null; done; dc host "console player.setav agility $2" >/dev/null; sleep 1.5; }
back() { skilled removeperk 1; dc host "sneak off" >/dev/null; [ -z "$R" ] || dc host "remove $R" >/dev/null; }
on_end back
dc vm "sneak on" >/dev/null; dc host 'god on' >/dev/null
for turn in front back; do for how in "removeperk 1" "addperk 10"; do
	skilled $how; dc host "sneak on" >/dev/null; sleep 1; rmark host made; R=$(dc host "spawnenemies 001AE38D 1 900" | grep -oE 'ids=[0-9A-F]+' | cut -d= -f2); [ -n "$R" ] || verdict VOID "no raider"
	dc host "console $R.setav aggression 0" >/dev/null; dc host "console $R.setrestrained 1" >/dev/null; dc host "console $R.setav health 5000" >/dev/null
	[ $turn = back ] && { z=$(field "$(dc host "refinfo $R")" rz); z=${z%.*}; dc host "console $R.setangle z $(( (${z:-0} + 180) % 360 ))" >/dev/null; }; sleep 5
	SID=$(rsince host made | grep -oE "sharing $R .* as FF[0-9A-F]{6}" | tail -1 | grep -oE '[0-9A-F]{8}$'); t=""; for i in 1 2 3 4 5; do s=$(sn "$SID"); t="$t $(field "$s" us)/$(field "$s" player2)"; sleep 0.5; done
	say "$turn, host $how: the raider's level for the host/friend:$t | $(grep -oE 'ours=\([^)]*' <<<"$s")"; dc host "remove $R" >/dev/null; R=""; sleep 2
done; done
# who keeps the friend's line at DETECTED with nobody about: the level each one near has of the friend, in the friend's own game
dc host "sneak on" >/dev/null; dc vm "sneak on" >/dev/null; sleep 9
eye() { dc vm "gfx HUDMenu root 3" >/dev/null; rlog vm 600 | grep -iE "gfx: [^ ]*(stealth|sneak)" | tail -8 | sed -E "s/.*gfx: //; s/ (w|h)=[^ ]*//g" | cut -c1-170; }
for a in $(dc vm "actors 6000" | tr ";" "\n" | grep -oE "^ *[0-9A-F]{8}"); do say "the raider's level: near the friend, $(dc vm "refinfo $a" | grep -oE "(base|dead|disabled|companion)=[^ ]*" | paste -sd" " -): $(dc vm "sneaking $a" | grep -oE "npc=.*")"; done
say "the raider's level: the friend's HUD: $(eye | paste -sd"~" -)"
verdict NO "read"
