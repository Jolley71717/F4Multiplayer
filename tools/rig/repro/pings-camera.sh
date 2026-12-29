#!/bin/bash
# pings-camera.sh: a ping lies under the crosshair in third person too (PR #1235, the ray from the camera).
#
# CLAIM    With the camera turned away from the body, a tap, an item, a raider and the own mark are what the crosshair is on, not what the body faces.
# SCENE    The VM's player stands still in third person, no weapon out, the camera turned by the mouse (dev mouse). The item and the raider are put on
#          the line the first ping found, so the picture of that first ping says whether the line is right: a person looks at it.
# HAPPENED The body faces at least 25 degrees away from the mark (checked). F8 is pressed by the dev channel's key, with a weapon out.
# ELSE     The raider's word on the host's HUD is read all the time from before the ping.
# REPRO: NO all as said. YES something else, named. VOID the scene was not reached.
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
N=setup
PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh start 150 | while read -r l; do say "$l"; done

# ---- the parts, each judged by itself: one that isn't reached leaves the others standing
view() {   # view first|third: the mouse wheel until `controls` says so
	local i c; for i in 1 2 3 4 5; do c=$(dc $T controls | grep -oE 'camera=[0-9]+' | head -1 | cut -d= -f2)
		if [ "$1" = first ]; then [ "$c" = 0 ] && return 0; else [ -n "$c" ] && [ "$c" != 0 ] && return 0; fi
		dc $T focus >/dev/null; dc $T "mouse wheel $([ "$1" = third ] && echo -120 || echo 480)" >/dev/null; sleep 1.2; done; return 1; }
spot() { mark $T | grep -oE 'at=[-0-9,]+' | cut -d= -f2 | tr ',' ' '; }
away() {   # away <x> <y>: how many degrees the body faces away from there
	local p r; p=$(dc $T pos); r=$(field "$(dc $T 'refinfo 00000014')" rz)
	awk -v x="$(field "$p" x)" -v y="$(field "$p" y)" -v a="$1" -v b="$2" -v r="$r" 'BEGIN { d = atan2(a - x, b - y) * 57.29578 - r; while (d > 180) d -= 360; while (d < -180) d += 360; printf "%d", d < 0 ? -d : d }'; }
hudlog() { ( for _ in $(seq 1 25); do echo "$(date +%T.%N | cut -c1-12) $(rhud $F | tr '\n' ' ')"; sleep 0.25; done ) > "$REPRO_OUT/hud-$N" 2>&1 & HP=$!; }
part_third() {
	dc $T 'draw off' >/dev/null; sleep 1.5; dc $T 'console player.setangle x 12' >/dev/null; view third || verdict VOID "[third] the camera isn't in third person: $(dc $T controls | cut -c1-200)"
	fresh third; local i A; for i in 1 2 3 4; do dc $T 'mouse 450 0' >/dev/null; sleep 0.8; done
	hudlog; dc $T 'party ping' >/dev/null; sleep 0.5; read -r SX SY SZ <<<"$(spot)"; A=$([ -n "$SZ" ] && away $SX $SY); judge spot 0 "Look here"; wait $HP
	[ -n "$SZ" ] || verdict VOID "[third] the ping's place was not read"
	echo "$SX $SY $SZ" > "$REPRO_OUT/spot"; say "[third] the mark is at $SX $SY $SZ; the body faces $A degrees away from it; $(dc $T controls | grep -oE 'camera=[0-9]+' | head -1)"
	[ "$A" -ge 25 ] || verdict VOID "[third] the camera did not turn from the body ($A degrees)"
}
part_loot() {
	read -r SX SY SZ < "$REPRO_OUT/spot" || verdict VOID "[loot] no line from the first ping"
	fresh loot; dc $T 'console player.placeatme 00023736 1 200 1' >/dev/null; sleep 1.5
	ITEM=$(dc $T 'refs 48 900' | tr ';' '\n' | grep 'base=00023736' | grep -oE 'FF[0-9A-F]{6}' | head -1); [ -n "$ITEM" ] || verdict VOID "[loot] no Stimpak near the VM's player"
	dc $T "console $ITEM.setpos x $SX" >/dev/null; dc $T "console $ITEM.setpos y $SY" >/dev/null; dc $T "console $ITEM.setpos z $((SZ + 4))" >/dev/null; sleep 1.5
	say "[loot] the Stimpak: $(dc $T "refinfo $ITEM" | cut -c1-120)"; dc $T 'party ping' >/dev/null; judge item 0 'Loot'
	dc $T "remove $ITEM" >/dev/null; ITEM=""
}
part_enemy() {
	read -r SX SY SZ < "$REPRO_OUT/spot" || verdict VOID "[enemy] no line from the first ping"
	fresh enemy; D=$(field "$(dc $F 'spawn 001AE38D 250')" ref); [ -n "$D" ] || verdict VOID "[enemy] no raider"; echo "$D" > "$REPRO_OUT/raider"
	dc $F "console $D.setav aggression 0" >/dev/null; dc $F "console $D.stopcombat" >/dev/null; dc $F "console $D.setrestrained 1" >/dev/null
	local p; p=$(dc $T pos); read -r X Y Z <<<"$(awk -v x="$(field "$p" x)" -v y="$(field "$p" y)" -v z="$(field "$p" z)" -v a=$SX -v b=$SY -v c=$SZ 'BEGIN { f = 0.4; printf "%.0f %.0f %.0f", a + f * (x - a), b + f * (y - b), c + f * (z - c) }')"
	dc $F "console $D.setpos x $X" >/dev/null; dc $F "console $D.setpos y $Y" >/dev/null; dc $F "console $D.setpos z $Z" >/dev/null; sleep 4
	C=$(rlog $T 3000 | grep -oE "placed FF[0-9A-F]+ .* as our copy of player 1's $D" | tail -1 | grep -oE 'FF[0-9A-F]+' | head -1); [ -n "$C" ] || verdict VOID "[enemy] the raider has no copy in the VM's game"
	say "[enemy] the raider, wanted at $X $Y: $(dc $T "refinfo $C" | cut -c1-120)"; hudlog
	dc $T 'party ping' >/dev/null; dc $T 'party enemy' >/dev/null; judge actor 1 'Enemy here'; wait $HP
	say "[enemy] the host's HUD: $(cut -d' ' -f2- "$REPRO_OUT/hud-$N" | uniq -c | tr -s ' ' | tr '\n' '|' | cut -c1-500)"
	dc $F "remove $D" >/dev/null; rm -f "$REPRO_OUT/raider"; D=""
}
part_off() {
	fresh off; dc $T 'party ping' >/dev/null; wait_for 3 has $F spot || verdict VOID "[off] no ping to take away"; sleep 1.2; rmark $T $N
	dc $T 'party ping' >/dev/null; sleep 1
	rsince $T $N | grep -q 'our ping is taken away' || bad "the second tap at the same place did not take the mark: $(rsince $T $N | grep 'Party: ' | tail -1 | cut -c1-200)"
	for g in $T $F; do wait_for 3 none $g || bad "still up in $g's game: $(mark $g)"; done
}
part_key() {
	dc $T 'draw on' >/dev/null; sleep 2.5; local M0; M0=$(menus $T | sed -E 's#:[0-9.]+##g')
	fresh key; say "[key] $(dc $T 'key 77 90')"; judge spot 0 'Look here'
	[ "$(menus $T | sed -E 's#:[0-9.]+##g')" = "$M0" ] && say "[key] with a weapon out F8 opened nothing: $M0" || bad "with a weapon out the menus went from $M0 to $(menus $T | sed -E 's#:[0-9.]+##g')"
	say "[key] $(rsince $T $N | grep 'Hotkeys: ' | tail -1 | cut -c1-200)"
}
part_first() {
	dc $T 'draw off' >/dev/null; sleep 1.5; view first || verdict VOID "[first] the camera isn't in first person"
	fresh first; dc $T 'party ping' >/dev/null; judge spot 0 'Look here'
}
VOIDS=""; FAILS=""
for part in third loot enemy off key first; do
	dc $T focus >/dev/null
	( BAD=""; verdict() { [ "$1" = VOID ] && { say "PART $part: VOID: $2"; [ -n "$BAD" ] && exit 1; exit 2; }; say "PART $part: $1: $2"; exit 1; }
	  "part_$part"; [ -z "$BAD" ] && { say "PART $part: PASS"; exit 0; }; say "PART $part: FAIL:$BAD"; exit 1 )
	case $? in 0) ;; 2) VOIDS="$VOIDS $part" ;; *) FAILS="$FAILS $part" ;; esac
done
PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh fetch pings | while read -r l; do say "$l"; done
for g in $T $F; do say "$g at the end: $(dc $g party | grep -oE 'pings: sent=.*')"; done
[ -z "$FAILS" ] || verdict YES "failed:$FAILS; not reached:${VOIDS:- none}"
[ -z "$VOIDS" ] || verdict VOID "not reached:$VOIDS; the others pass"
verdict NO "a ping lies under the crosshair with the camera turned from the body: ground, item, raider, own mark, F8 with a weapon out, first person"
