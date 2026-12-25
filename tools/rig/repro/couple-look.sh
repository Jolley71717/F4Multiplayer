#!/bin/bash
# couple-look.sh: a look, not a test: the game's own two-person hold (furniture NPCCoupleHolding, 0019EDD7), with two NPCs and then with our player.
# On the VM, in Sanctuary, on flat ground. The furniture and the two NPCs are made by the dev channel and the console and removed at the end; nothing is
# saved while they stand. Every step's answer is said, pictures go to $REPRO_OUT. Always REPRO: NO once it ran to its end; VOID when the furniture can't be made.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 420; need_session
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
n=0; for sex in female male; do
	b=$(dc vm "safenpc $sex" | grep -oE '^[0-9A-F]{8}'); r=$(dc vm "spawn $b 150"); a=$(grep -oE 'FF[0-9A-F]{6}' <<<"$r" | head -1); [ -n "$a" ] || { say "2. no NPC from $b: $r"; continue; }
	MADE="$a $MADE"; sleep 1.5; say "2. NPC $a ($b), puppet: $(dc vm "puppet $a 1" | cut -c1-120)"; SAT=""
	for how in snap activate "activate ai"; do r=$(dc vm "seat $a $F $how"); sleep 5; s=$(dc vm "refinfo $a" | cut -c1-420); say "   seat $how: $(cut -c1-160 <<<"$r") | $s"; [ "$(grep -oE "sit=[0-9]+" <<<"$s" | head -1)" != sit=0 ] && { SAT=1; break; }; done
	[ -n "$SAT" ] && n=$((n + 1))
done
say "   $n of 2 took a place"
shot couple-front; dc vm "turnto $F 300 aim" >/dev/null; shot couple-front-close
rwalk vm $(awk -v x="$fx" -v y="$fy" 'BEGIN { printf "%.0f %.0f", x + 220, y }') 40; dc vm "turnto $F 300" >/dev/null; sleep 1; shot couple-side
rwalk vm $(awk -v x="$fx" -v y="$fy" 'BEGIN { printf "%.0f %.0f", x + 20, y + 220 }') 40; dc vm "turnto $F 300" >/dev/null; sleep 1; shot couple-other-side
# our player in it: one NPC makes room
for r in $MADE; do [ "$r" = "$F" ] || dc vm "remove $r" >/dev/null; done; MADE="$F"; sleep 2; rwalk vm "$F" 100 0.6
dc vm "pad button rs 100" >/dev/null; p0=$(pos_of vm); say "4. our player: activate says $(dc vm "activate $F" | cut -c1-160)"; sleep 5
s=$(dc vm "refinfo 00000014" | cut -c1-300); say "   after 5 s: $s; moved $(dist_xy "$p0" "$(pos_of vm)") u"; shot player-in
p1=$(pos_of vm); dc vm "pad stick l 0 1 2500" >/dev/null; sleep 5; say "   the stick pushed for 2.5 s: moved $(dist_xy "$p1" "$(pos_of vm)") u; $(dc vm 'refinfo 00000014' | cut -c1-300)"
p1=$(pos_of vm); dc vm "pad stick l 0 1 1500" >/dev/null; sleep 3; say "   once more: moved $(dist_xy "$p1" "$(pos_of vm)") u"; shot player-after
verdict NO "looked at; see the lines and pictures"
