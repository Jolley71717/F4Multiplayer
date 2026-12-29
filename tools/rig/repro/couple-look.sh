#!/bin/bash
# couple-look.sh: a look, not a test: the game's own two-person hold (furniture NPCCoupleHolding, 0019EDD7), with two NPCs and then with our player.
# On the VM, in Sanctuary, on flat ground. The furniture and the two NPCs are made by the dev channel and the console and removed at the end; nothing is
# saved while they stand. Every step's answer is said, pictures go to $REPRO_OUT. Always REPRO: NO once it ran to its end; VOID when the furniture can't be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 560; need_session
HOLD=0019EDD7; MADE=""
_shot_there() { vmssh 'Test-Path C:\F4MP\shot.png' | grep -q True; }
shot() {
	vmssh 'Remove-Item C:\F4MP\shot.png -ErrorAction SilentlyContinue' >/dev/null
	vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-Shot -Exe 'C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe' -Arguments '-NoProfile -WindowStyle Hidden -File C:\\F4MP\\vmshot.ps1'" >/dev/null
	wait_for 20 _shot_there && sleep 0.5 && scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/shot.png" "$REPRO_OUT/$1.png" 2>/dev/null
	[ -s "$REPRO_OUT/$1.png" ] && say "picture: $REPRO_OUT/$1.png" || say "no picture $1"
}
hold_ref() { dc vm "refs 42 1500" | tr ';' '\n' | grep "base=$HOLD" | grep -oE '[0-9A-F]{8}' | head -1; }
back() { local r; dc vm "pad unplug" >/dev/null; for r in $MADE; do dc vm "remove $r" >/dev/null; done; say "end: what was made is removed ($MADE)"; }
on_end back
_ws_in vm && ws_leave vm; rwalk vm -78900 89950 60; dc vm "sneak off" >/dev/null; dc vm "draw off" >/dev/null
dc vm "console player.placeatme $HOLD 1" >/dev/null; sleep 2; F=$(hold_ref); [ -n "$F" ] || verdict VOID "the furniture was not made ($(dc vm 'refs 42 1500' | cut -c1-200))"
MADE="$F"; i=$(dc vm "refinfo $F"); fx=$(field "$i" x); fy=$(field "$i" y); say "1. the furniture stands: $F at $fx $fy"
rwalk vm $(awk -v x="$fx" -v y="$fy" 'BEGIN { printf "%.0f %.0f", x, y - 220 }') 40; dc vm "turnto $F 300" >/dev/null; sleep 0.6
n=0
sit() { dc vm "refinfo $1" | grep -oE 'sit=[0-9]+' | head -1 | cut -d= -f2; }
# watch <ref>: its seat state every second for 10 s, as one line; done early once it is 3 (in)
watch_sit() { local i s t=""; for i in 1 2 3 4 5 6 7 8 9 10; do s=$(sit "$1"); t="$t${s:-?}"; [ "$s" = 3 ] && break; sleep 1; done; SEEN=$t; [ "${s:-0}" = 3 ]; }
make() { local b r; b=$(dc vm "safenpc $1" | grep -oE '^[0-9A-F]{8}'); r=$(dc vm "spawn $b 150"); A=$(grep -oE 'FF[0-9A-F]{6}' <<<"$r" | head -1); [ -n "$A" ] || { say "   no NPC: $r"; return 1; }; MADE="$A $MADE"; wait_for 15 _solid; }
_solid() { dc vm "refinfo $A" | grep -q '3d=true'; }
clear_npcs() { local r; for r in $MADE; do [ "$r" = "$F" ] || dc vm "remove $r" >/dev/null; done; MADE="$F"; sleep 2; }
side_shots() { rwalk vm $(awk -v x="$fx" -v y="$fy" 'BEGIN { printf "%.0f %.0f", x + 220, y }') 40; dc vm "turnto $F 300" >/dev/null; sleep 1; shot "$1-side"; }
for how in "snap ai" "activate ai" plain; do
	n=0; for sex in female male; do
		make $sex || continue
		if [ "$how" = plain ]; then r=$(dc vm "console $A.cf \"Actor.SnapIntoInteraction\" $F"); else dc vm "puppet $A 1" >/dev/null; sleep 1; r=$(dc vm "seat $A $F $how"); fi
		watch_sit "$A" && n=$((n + 1)); say "2. $sex NPC $A, $([ "$how" = plain ] && echo "never a puppet, the game's SnapIntoInteraction" || echo "puppet, seat $how"): seat states $SEEN | $(cut -c1-140 <<<"$r") | $(dist_xy "$(field "$(dc vm "refinfo $A")" x) $(field "$(dc vm "refinfo $A")" y)" "$fx $fy") u away"
	done; say "   $how: $n of 2 went in"
	[ $n -gt 0 ] && side_shots "${how// /-}"; [ $n = 2 ] && [ "$how" != plain ] && break; clear_npcs
done; clear_npcs
# our player in it, alone: standing, weapon away, third person
rwalk vm "$F" 100 0.6; dc vm "sneak off" >/dev/null; dc vm "draw off" >/dev/null; dc vm "pad button rs 100" >/dev/null; sleep 1.5; p0=$(pos_of vm); say "4. our player: activate says $(dc vm "activate $F" | cut -c1-120)"
t="$(rhud vm)"; watch_sit 00000014 && IN=1 || IN=""; say "   seat states $SEEN, moved $(dist_xy "$p0" "$(pos_of vm)") u; the screen: $(tr '\n' '/' <<<"$t" | cut -c1-200)"
if [ -n "$IN" ]; then
	shot player-in; p1=$(pos_of vm); dc vm "pad stick l 0 1 2500" >/dev/null; sleep 5; say "   out by moving: seat state $(sit 00000014), moved $(dist_xy "$p1" "$(pos_of vm)") u"
	p1=$(pos_of vm); dc vm "pad stick l 0 1 1500" >/dev/null; sleep 3; say "   once more: moved $(dist_xy "$p1" "$(pos_of vm)") u"
fi
verdict NO "looked at; see the lines and pictures"
