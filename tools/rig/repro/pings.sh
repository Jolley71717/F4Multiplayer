#!/bin/bash
# pings.sh: what a ping says and where it is drawn, on both screens (PR #1235).
#
# CLAIM    A friend's tap, double tap and hold read as "look here", "enemy here" and "going here" in both games, drawn in the world, and a tap
#          on the own mark takes it away for both.
# SCENE    The VM's player (the friend) stands still and pings; the host stands near. The VM's view is turned by dev turnto/aimat and setangle.
#          Set-up by console: a Stimpak and a raider told not to fight, both near the VM's player.
# Each part passes, fails or is missed by itself. Seen before and not repeated: a plain ping drawn in both games, the mark at the edge.
# HAPPENED The VM's log says "Party: pinged a <kind>"; judged after it: the host's own list of pings (`party`), `pinghud` in both, the host's HUD.
# KEYS     look, loot, enemy, going, behind and off by the dev channel (`party ping|enemy|going`); then the real key: F8 tap, double tap and
#          hold, and the far side button of the mouse picked in the F1 menu with that button, pressed in the VM by a task of its own.
# ELSE     The host pings nothing, so a mark there is the friend's. Pictures of the VM's screen once a second (folder pings): a person judges the
#          icons, their colors, the distance and the pointer at the edge.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 540
T=vm; F=host; D=""; ITEM=""; BAD=""; OLDKEY=""
bad() { BAD="$BAD [$N] $1;"; say "[$N] FAIL $1"; }
_labels() { dc $T mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
_press() { local i=0 l; local IFS='|'; for l in $(_labels); do [[ $l =~ $1 ]] && { dc $T "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done; return 1; }
controls_page() { dc $T "mpmenu close" >/dev/null; sleep 1; dc $T focus >/dev/null; dc $T "mpmenu panel" >/dev/null; sleep 1.5; _press '^Controls$'; }
hand() {   # hand <tap|double|hold|side>: real input, made by a task of the VM's own
	vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-Press -Exe 'C:\\Windows\\System32\\WindowsPowerShell\\v1.0\\powershell.exe' -Arguments '-WindowStyle Hidden -NoProfile -File C:\\F4MP\\press.ps1 $1'" >/dev/null
}
cleanup() {
	[ -f "$REPRO_OUT/raider" ] && dc $F "remove $(cat "$REPRO_OUT/raider")" >/dev/null
	[ -n "$D" ] && dc $F "remove $D" >/dev/null; [ -n "$ITEM" ] && dc $T "remove $ITEM" >/dev/null
	dc $T "mpmenu close" >/dev/null; vmssh "Unregister-ScheduledTask -TaskName F4MP-Press -Confirm:\$false -EA 0; Remove-Item C:\\F4MP\\press.ps1 -EA 0" >/dev/null
}
mark() { dc "$1" party | grep -oE "\[ping $ID [^]]*\]"; }   # the VM's player's ping as that game has it
has() { mark "$1" | grep -qE "$2"; }
none() { [ -z "$(mark "$1")" ]; }
hud() { field "$(dc "$1" pinghud)" "$2"; }
fresh() { N=$1; local g; for g in $T $F; do wait_for 17 none $g || verdict VOID "[$N] the last ping never ran out in $g's game"; done; sleep 0.6; rmark $T "$N"; rmark $F "$N"; }
judge() {   # judge <kind> <means> <the HUD's word>: both games have it so, drawn, and the host is told
	local g seen="" i
	for i in 1 2 3 4 5 6 7 8; do seen=$(rhud $F); grep -q "$3" <<<"$seen" && break; sleep 0.3; done   # first: the line is on the HUD for a few seconds only
	rsince $T "$N" | grep -q 'Party: pinged a ' || wait_for 4 eval "rsince $T $N | grep -q 'Party: pinged a '" || verdict VOID "[$N] the VM made no ping"
	for g in $T $F; do
		wait_for 3 has $g " $1 means=$2 " || bad "$g has '$(mark $g)', not a $1 that means $2"
		i=$(hud $g shown); is_int "$i" && [ "$i" -ge 1 ] || bad "$g's movie shows no mark: $(dc $g pinghud)"
	done
	grep -q "$3" <<<"$seen" || bad "the host's HUD doesn't say '$3': $seen"
	say "[$N] vm: $(mark $T) $(dc $T pinghud); host: $(mark $F) $(dc $F pinghud); the host reads: $(tr '\n' ' ' <<<"$seen" | cut -c1-160)"
	sleep 1.5   # for the pictures
}

need_session
dc $T status | grep -q 'ingame=true' || verdict VOID "the VM's player is not in the world"
[ "$(hud $T noMovie)" = false ] && [ "$(hud $F noMovie)" = false ] || verdict VOID "the movie of the marks is missing: vm $(dc $T pinghud), host $(dc $F pinghud)"
ID=$(dc $F party | grep -oE '\[friend [0-9]+ cell' | head -1 | grep -oE '[0-9]+'); is_int "$ID" || verdict VOID "no number of the VM's player in the host's game: $(dc $F party | cut -c1-300)"
on_end cleanup
cat > "$REPRO_OUT/press.ps1" <<'PS'
param([string]$What)
Add-Type 'using System;using System.Runtime.InteropServices;public class P{[DllImport("user32.dll")]public static extern void keybd_event(byte v,byte s,uint f,UIntPtr e);[DllImport("user32.dll")]public static extern void mouse_event(uint f,int x,int y,uint d,UIntPtr e);}'
function Key([int]$Ms) { [P]::keybd_event(0x77, 0x42, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds $Ms; [P]::keybd_event(0x77, 0x42, 2, [UIntPtr]::Zero) }
switch ($What) {
	'tap' { Key 90 }
	'double' { Key 80; Start-Sleep -Milliseconds 120; Key 80 }
	'hold' { Key 800 }
	'side' { [P]::mouse_event(0x80, 0, 0, 2, [UIntPtr]::Zero); Start-Sleep -Milliseconds 90; [P]::mouse_event(0x100, 0, 0, 2, [UIntPtr]::Zero) }
}
PS
scp -q -i "$VM_KEY" -o LogLevel=ERROR "$REPRO_OUT/press.ps1" "$VM_SSH:C:/F4MP/press.ps1"
N=setup; say "the hint: $(vmssh "Select-String -LiteralPath '$VM_GAME/Data/F4SE/Plugins/F4Multiplayer.ini' -Pattern '^bPingHintShown' | ForEach-Object { \$_.Line }" | tr -d '\r'); the VM's log: $(rlog vm 6000 | grep -iE 'hint|to be read' | tail -2 | tr '\n' ' ')"
PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh start 240 | while read -r l; do say "$l"; done

# ---- the parts, each judged by itself: one that isn't reached leaves the others standing
part_loot() {
fresh loot; dc $T 'console player.placeatme 00023736 1 200 1' >/dev/null; sleep 1.5
ITEM=$(dc $T 'refs 48 900' | tr ';' '\n' | grep 'base=00023736' | grep -oE 'FF[0-9A-F]{6}' | head -1); [ -n "$ITEM" ] || verdict VOID "[$N] no Stimpak near the VM's player: $(dc $T 'refs 48 900' | cut -c1-300)"
dc $T "aimat $ITEM 300" >/dev/null; sleep 0.8; rmark $T $N; rmark $F $N; dc $T 'party ping' >/dev/null; judge item 0 'Loot'
}
part_enemy() {
fresh enemy; D=$(field "$(dc $F 'spawn 001AE38D 250')" ref); [ -n "$D" ] || verdict VOID "[$N] no raider"; echo "$D" > "$REPRO_OUT/raider"
P=$(dc $F 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2)
dc $F "console $D.setav aggression 0" >/dev/null; dc $F "console $D.stopcombat" >/dev/null; dc $F "console $D.setrestrained 1" >/dev/null; dc $F "console $D.moveto $P 0 300 0" >/dev/null; sleep 4
C=$(rlog $T 3000 | grep -oE "placed FF[0-9A-F]+ .* as our copy of player 1's $D" | tail -1 | grep -oE 'FF[0-9A-F]+' | head -1); [ -n "$C" ] || verdict VOID "[$N] the raider has no copy in the VM's game"
dc $T "aimat $C 300" >/dev/null; sleep 0.8; rmark $T $N; rmark $F $N
dc $T 'party ping' >/dev/null; dc $T 'party enemy' >/dev/null; judge actor 1 'Enemy here'
[ "$(rsince $T $N | grep -c 'Party: pinged a ')" = 1 ] || bad "two pings, not one that changed its meaning"
dc $F "remove $D" >/dev/null; D=""
}
part_going() {
fresh going; dc $T 'console player.setangle x 12' >/dev/null; sleep 0.6; dc $T 'party going' >/dev/null; judge spot 2 'Going here'
}
part_off() {
fresh off; dc $T 'party ping' >/dev/null; wait_for 3 has $F spot || verdict VOID "[$N] no ping to take away"   # then aimed at the own mark, which hangs 25 units over the spot
read -r mx my mz <<<"$(mark $T | grep -oE 'at=[-0-9,]+' | cut -d= -f2 | tr ',' ' ')"; p=$(dc $T pos)
read -r ax az <<<"$(awk -v x="$(field "$p" x)" -v y="$(field "$p" y)" -v z="$(field "$p" z)" -v a="$mx" -v b="$my" -v c="$mz" 'BEGIN { p = 57.29578; dx = a - x; dy = b - y; dz = c + 25 - z - 120; printf "%.2f %.2f", -atan2(dz, sqrt(dx * dx + dy * dy)) * p, atan2(dx, dy) * p }')"
dc $T "console player.setangle x $ax" >/dev/null; dc $T "console player.setangle z $az" >/dev/null; sleep 0.8
rmark $T $N; dc $T 'party ping' >/dev/null
if rsince $T $N | grep -q 'our ping is taken away' || { sleep 1; rsince $T $N | grep -q 'our ping is taken away'; }; then
	for g in $T $F; do wait_for 3 none $g && say "[$N] gone in $g's game: $(dc $g pinghud)" || bad "still up in $g's game: $(mark $g)"; done
else bad "the tap did not take the own mark for its target (angles $ax $az): $(rsince $T $N | grep 'Party: ' | tail -1 | cut -c1-200)"; fi
}
part_tap() {
dc $T 'draw on' >/dev/null; sleep 2; M0=$(menus $T | sed -E 's#:[0-9.]+##g')   # a weapon out: F8 must do nothing of the game's own
fresh key-tap; hand tap; judge spot 0 'Look here'
[ "$(menus $T | sed -E 's#:[0-9.]+##g')" = "$M0" ] && say "[$N] with a weapon out F8 opened nothing: $M0" || bad "with a weapon out the menus went from $M0 to $(menus $T | sed -E 's#:[0-9.]+##g')"
}
part_double() {
fresh key-double; hand double; sleep 0.5; judge spot 1 'Enemy here'
}
part_hold() {
fresh key-hold; hand hold; sleep 0.5; judge spot 2 'Going here'
}
part_side() {
N=side
if controls_page && _press '^Ping'; then
	say "[$N] the row waits for a key: $(_labels | tr '|' '\n' | grep -i ping)"; hand side; sleep 3
	say "[$N] after the side button: $(_labels | tr '|' '\n' | grep -i ping)"; dc $T "mpmenu close" >/dev/null; sleep 1
	fresh side; hand side; judge spot 0 'Look here'
else say "[$N] the menu shows: $(_labels)"; bad "no Ping row on the menu's Controls page"; dc $T "mpmenu close" >/dev/null; fi
}
VOIDS=""; FAILS=""
for part in going off loot enemy tap double hold side; do
	dc $T focus >/dev/null; dc $T 'console player.setangle x 12' >/dev/null; [ $part = double ] && dc $T 'console player.setangle z 40' >/dev/null
	( BAD=""; verdict() { [ "$1" = VOID ] && { say "PART $part: VOID: $2"; [ -n "$BAD" ] && exit 1; exit 2; }; say "PART $part: $1: $2"; exit 1; }
	  "part_$part"; [ -z "$BAD" ] && { say "PART $part: PASS"; exit 0; }; say "PART $part: FAIL:$BAD"; exit 1 )
	case $? in 0) ;; 2) VOIDS="$VOIDS $part" ;; *) FAILS="$FAILS $part" ;; esac
done
PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh fetch pings | while read -r l; do say "$l"; done
for g in $T $F; do say "$g at the end: $(dc $g party | grep -oE 'pings: sent=.*')"; done
[ -z "$FAILS" ] || verdict YES "failed:$FAILS; not reached:${VOIDS:- none}"
[ -z "$VOIDS" ] || verdict VOID "not reached:$VOIDS; the others pass"
verdict NO "loot, enemy, going and taking it away are right in both games, by the dev channel and by hand"
