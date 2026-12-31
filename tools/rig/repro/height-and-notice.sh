#!/bin/bash
# height-and-notice.sh arrows|crash: what PR #1231 draws, in pictures of the VM's screen (the PC's own is locked) and in the HUD's own texts.
#
# arrows  The VM's player looks at the host's player (a stand-in 400 units off) from the same floor, then with the host's 230 units higher, then
#         230 lower, then level again. Set-up, said here: the host's player is held at each height with collision off (console tcl, setpos).
#         Each time a picture of the compass and one of the Pip-Boy's local map, <n>-<where>-compass.png and -map.png. A person judges the
#         triangle: over the mark, under it, none on the same floor. Checked here: the heights as the VM's game has them.
# crash   The VM's game is crashed on purpose (crashtest read), started again and a save from just before loaded, as a player does (a new game
#         begins a quest, whose banner clears the notices: seen 2026-12-24): the bug report message must come
#         once the player is in the world, stay 5 s or longer (the HUD's texts, asked again and again; pictures once a second beside them), and
#         a notice sent while it is up must still show after it.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
. ../rigops.sh
REPRO_YES_EXIT=1; SAVE=F4MPRigCrash   # a throwaway save on the VM
_shot_there() { vmssh 'Test-Path C:\F4MP\shot.png' | grep -q True; }
shot() {   # shot <name>
	vmssh 'Remove-Item C:\F4MP\shot.png -ErrorAction SilentlyContinue' >/dev/null
	vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-Shot -Exe 'C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe' -Arguments '-NoProfile -WindowStyle Hidden -File C:\\F4MP\\vmshot.ps1'" >/dev/null
	wait_for 20 _shot_there && sleep 0.5 && scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/shot.png" "$REPRO_OUT/$1.png" 2>/dev/null
	[ -s "$REPRO_OUT/$1.png" ] || verdict VOID "no picture $1 of the VM's screen"
	say "picture: $REPRO_OUT/$1.png"
}
z_of() { field "$(dc "$1" pos)" z | cut -d. -f1; }
pip_up() { menu_open vm PipboyMenu; }
map_up() { [ "$(field "$(dc vm friendmap)" map)" = "$1" ]; }
pip_down() { local i; for i in 1 2 3; do pip_up || return 0; rkey vm "$VK_TAB" 80; sleep 2; done; ! pip_up; }

arrows() {
	run_cap 300; need_session
	COLLISION=on
	back() { pip_down; [ "$COLLISION" = off ] && dc host 'console tcl' >/dev/null; }
	on_end back
	local v n x y z0 want d seen
	pip_down || verdict VOID "the VM's Pip-Boy would not shut"
	read -r x y <<<"$(pos_of vm)"; z0=$(z_of vm); is_int "$z0" || verdict VOID "no height of the VM's player"
	STAND=$(dc vm "net status" | grep -oE "puppet=FF[0-9A-F]+" | head -1 | cut -d= -f2); [ -n "$STAND" ] || verdict VOID "the VM's game has no stand-in of the host"; say "the host's stand-in in the VM's game: $STAND"
	dc host 'console tcl' >/dev/null; COLLISION=off
	dc host "console player.setpos x $((${x%.*} + 400))" >/dev/null; dc host "console player.setpos y ${y%.*}" >/dev/null
	n=0
	for want in same:0 above:230 below:-230 again:0; do
		n=$((n + 1)); d=${want#*:}; v="$n-${want%:*}"
		dc host "console player.setpos z $((z0 + d))" >/dev/null; sleep 2.5
		seen=$(dc vm "refinfo $STAND"); say "[$v] the host's player at height $(z_of host), the VM's at $(z_of vm); the VM's game has: $(cut -c1-260 <<<"$seen")"
		awk -v a="$(z_of host)" -v b="$(z_of vm)" -v d="$d" 'BEGIN { e = a - b - d; exit !(a != "" && b != "" && e < 60 && e > -60) }' || verdict VOID "[$v] the host's player is not $d units over the VM's"
		dc vm "turnto $STAND 5000 aim" >/dev/null; sleep 1
		shot "$v-compass"
		rkey vm 0x4D 80; wait_for 8 pip_up || { rkey vm 0x4D 80; wait_for 8 pip_up; } || verdict VOID "[$v] the VM's Pip-Boy did not open on its map"
		sleep 1.5; for i in 1 2 3; do map_up local && break; dc vm 'key 0x52 80' >/dev/null; sleep 2; done
		map_up local || verdict VOID "[$v] no local map"
		say "[$v] $(dc vm friendmap | cut -c1-300)"; shot "$v-map"
		pip_down || verdict VOID "[$v] the VM's Pip-Boy would not shut"
	done
	verdict NO "8 pictures taken; a person looks at the triangles"
}

crash() {
	run_cap 600; need_session
	local t first="" last="" other="" text i up
	dc vm "console save $SAVE" >/dev/null; sleep 8; wait_ingame vm 30 || verdict VOID "the VM never came back from the save"
	dc vm 'crashtest read' >/dev/null 2>&1
	gone() { [ "$(vmssh 'if (Get-Process Fallout4 -ErrorAction SilentlyContinue) { "up" } else { "down" }' | tr -d '[:space:]')" = down ]; }
	wait_for 60 gone || say "the crashed game still shows as running after 60 s; it is stopped by the restart"
	_restart_one vm || verdict VOID "the VM's game did not answer after the restart"
	rlog vm 4000 | grep -E 'Bug report:' | tail -5 | while read -r t; do say "vm: $(cut -c1-220 <<<"$t")"; done
	rlog vm 4000 | grep -qE 'Bug report: wrote' || verdict VOID "the restarted game wrote no bug report about the crash"
	PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh start 75 | while read -r t; do say "$t"; done
	_front vm; dc vm "console load $SAVE" >/dev/null; sleep 3; wait_ingame vm 60 || verdict VOID "the VM's game did not load"
	say "the VM's player is in the world"
	for ((i = 0; i < 80; i++)); do
		text=$(rhud vm); t=$(date +%s%3N); [ -n "$text" ] && echo "$(date +%T.%3N) $text" >> "$REPRO_OUT/hud.txt"
		if grep -qi 'report' <<<"$text"; then
			[ -z "$first" ] && { first=$t; say "the message is up: $text"; dc vm 'console player.additem 0000000F 1' >/dev/null; }
			last=$t
		elif [ -n "$first" ]; then
			grep -qi 'cap' <<<"$text" && { other=$text; break; }
			[ $((t - last)) -gt 12000 ] && break
		elif [ "$i" -ge 60 ]; then break; fi
	done
	PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh fetch after-crash | while read -r t; do say "$t"; done
	[ -n "$first" ] || verdict YES "the message about the crash never showed in the world"
	up=$((last - first)); say "the message was read for $up ms from the first look that had it to the last"
	[ "$up" -ge 5000 ] || verdict YES "the message stayed only $up ms (looks are far apart: compare the pictures)"
	[ -n "$other" ] || verdict YES "the notice sent while it was up never showed after it (compare the pictures)"
	verdict NO "the message stayed $up ms or longer in the world, and the next notice came after it: $other"
}

case "$1" in arrows) arrows;; crash) crash;; *) echo "height-and-notice.sh arrows|crash"; exit 2;; esac
