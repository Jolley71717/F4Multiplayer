#!/bin/bash
# live-rules.sh: the host changes the session's rules in its menu while two play, and they count at once (PR #1246).
#
# CLAIM    Friendly fire on: the friend's shots hurt the host; off again: they don't. A bleed-out time changed while the friend is down leaves that down
#          as it was and counts from their next one. Revive turned off while they are down: the host can still help them up.
# COVERS   HostAction::kSetRules, SessionRules::WithLive, WorldSync::OnFriendlyFire, DownRules::Self::SetRules, and Downed's help for a friend.
# SCENE    Sanctuary, both on open ground. The host's menu rows are pressed by the dev channel (the PC is locked); the friend shoots with its own mouse.
# HAPPENED The friend's crosshair is on the host's stand-in and its ammo falls; the friend's log says "Downed: down;".
# CHECK    The host's health, both games' `rules` lines, and both screens' messages.
# ELSE     The host heals or takes a stray hit: god mode off only for the shots, and the same shots are fired with friendly fire off, before and after.
# BREAK    0.37.0 says "takes effect in the next session you host" and changes nothing here.
# BACK     Friendly fire off, revive on, bleed-out 45 s through the same menu; god mode on; health back.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 480; need_session
PISTOL=00004822; AMMO=0001F276; FRAG_BLAST=000E574F; BAD=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
labels() { dc host mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
press() { local i=0 l; local IFS='|'; for l in $(labels); do [[ $l =~ $1 ]] && { dc host "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done; return 1; }
page() { dc host "mpmenu close" >/dev/null; sleep 1; dc host "mpmenu panel" >/dev/null; sleep 1.5; press '^Settings$' && press '^Session options' && press "^$1"; }
# set_row <page> <row> <value as shown>: a switch flips at a press, a longer list opens its values
set_row() {
	page "$1" || return 1
	labels | tr '|' '\n' | grep -qE "^$2: $3" && { dc host "mpmenu close" >/dev/null; return 0; }
	press "^$2: " || return 1
	labels | tr '|' '\n' | grep -qE "^$2: " || press "^$3" || return 1
	dc host "mpmenu close" >/dev/null; sleep 1
}
rule() { field "$(dc "$1" rules)" "$2"; }
rule_is() { [ "$(rule "$1" "$2")" = "$3" ]; }
is_down() { rule_is vm down true; }
is_up() { rule_is vm down false; }
health() { local h; h=$(field "$(dc host 'flags 00000014')" health); echo "${h%.*}"; }
rounds() { dc vm "contents 00000014" | grep -oE "$AMMO ?x[0-9]+" | head -1 | sed "s/.*x//"; }   # the ammo left in the friend's pack
body() { dc vm 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2; }
said() { local i t=""; for i in $(seq 1 "$3"); do t="$t|$(rhud "$1")"; grep -q "$2" <<<"$t" && return 0; sleep 0.4; done; SAID=$(tr '|' '\n' <<<"$t" | sort -u | paste -sd/ - | cut -c1-200); return 1; }
# told <what the friend's screen must say> <command...>: the screen is read while the command runs, as a notice is up for a few seconds only
told() {
	local w=$1 r; shift; ( said vm "$w" 30; r=$?; echo "$SAID" > "$REPRO_OUT/told"; exit $r ) & r=$!
	"$@"; local did=$?; wait $r; r=$?; SAID=$(cat "$REPRO_OUT/told"); [ $did = 0 ] || verdict VOID "the menu row was not reached ($*; $(labels | cut -c1-200))"; return $r
}
# shots <label>: six shots at the host's body; LOST is what the host's health fell by. The friend's god mode is off too: it spends no ammo
shots() {
	local b i h0 r0 r1; b=$(body); [ -n "$b" ] || verdict VOID "$1: the friend's game shows no body of the host"
	dc vm "turnto $b 300 aim" | grep -q 'inPick=true' || { rwalk vm "$b" 400 0.8; dc vm "turnto $b 300 aim" | grep -q 'inPick=true'; } || verdict VOID "$1: the friend has no clear line to the host"
	dc host 'god off' >/dev/null; dc vm 'god off' >/dev/null; sleep 0.5; h0=$(health); r0=$(rounds)
	for i in 1 2 3 4 5 6; do dc vm "turnto $b 200 aim" >/dev/null; sleep 0.3; dc vm "click 120" >/dev/null; sleep 0.9; done; sleep 1
	LOST=$((h0 - $(health))); r1=$(rounds); dc host 'god on' >/dev/null; dc vm 'god on' >/dev/null; dc host 'console player.restoreav health 10000' >/dev/null
	say "$1: the host's health fell by $LOST (from $h0); the friend's rounds ${r0:-?} to ${r1:-?}"
	is_int "$r0" && is_int "$r1" && [ "$r1" -ge "$r0" ] && verdict VOID "$1: the friend's gun did not fire"
}
go_down() {
	local hp; dc vm 'god off' >/dev/null; sleep 0.5; hp=$(field "$(dc vm 'flags 00000014')" health); hp=${hp%.*}
	is_int "$hp" && [ "$hp" -gt 10 ] && dc vm "console player.damageav health $((hp - 10))" >/dev/null
	dc vm "console player.placeatme $FRAG_BLAST" >/dev/null; wait_for 10 is_down || verdict VOID "the friend did not go down"
}
help_up() { local b; b=$(field "$(dc host 'net status')" puppet); rwalk host "$b" 90 0.8; wait_for 12 is_up; }
back() { dc host "mpmenu close" >/dev/null; set_row 'Combat and enemies' 'Friendly fire' Off; set_row 'Down and revive' Revive On; set_row 'Down and revive' 'Bleed-out time' '45 s'; dc host "mpmenu close" >/dev/null; for w in host vm; do dc $w 'god on' >/dev/null; dc $w 'console player.restoreav health 10000' >/dev/null; done; }
on_end back
for w in host vm; do rule_is $w revive true || verdict VOID "$w: revive is off"; rule_is $w bleedOut 45s || verdict VOID "$w: the bleed-out is $(rule $w bleedOut), wanted 45s"; dc $w 'god on' >/dev/null; done
for c in "additem $PISTOL 1" "additem $AMMO 200" "equipitem $PISTOL"; do dc vm "console player.$c" >/dev/null; done; sleep 2; dc vm "draw on" >/dev/null; sleep 1

if [ "$1" = notice ]; then   # the two notices alone
	told "friendly fire is on" set_row "Combat and enemies" "Friendly fire" On || bad "not told friendly fire is on (read: $SAID)"
	told "friendly fire is off" set_row "Combat and enemies" "Friendly fire" Off || bad "not told friendly fire is off (read: $SAID)"
	[ -z "$BAD" ] || verdict YES "$BAD"; verdict NO "the friend's screen said friendly fire is on, then off"
fi

# Friendly fire: off, on, off
shots "friendly fire off"; [ "$LOST" -le 0 ] || verdict VOID "the host lost $LOST health with friendly fire off: something else hurts them"
set_row 'Combat and enemies' 'Friendly fire' On || verdict VOID "the menu's friendly fire row was not reached ($(labels | cut -c1-200))"
said vm 'friendly fire is on' 12 && say "the friend's screen said friendly fire is on" || bad "the friend was not told friendly fire is on (read: $SAID)"
shots "friendly fire on"; [ "$LOST" -gt 0 ] || bad "friendly fire on, but the friend's shots took nothing off the host"
told "friendly fire is off" set_row "Combat and enemies" "Friendly fire" Off || bad "the friend was not told friendly fire is off (read: $SAID)"
shots "friendly fire off again"; [ "$LOST" -le 0 ] || bad "friendly fire off again, but the host still lost $LOST health"

# The rules for being down, changed while the friend is down (help is kept off: the host stays where it is, out of reach)
b=$(field "$(dc host 'net status')" puppet); d=$(dist_xy "$(pos_of vm)" "$(pos_of host)")
is_int "$d" && [ "$d" -lt 500 ] && { p=$(pos_of vm); rwalk host $(awk -v p="$p" 'BEGIN { split(p, a, " "); printf "%.0f %.0f", a[1] + 700, a[2] }') 60; }
rmark vm down; go_down; say "the friend is down"
set_row 'Down and revive' 'Bleed-out time' '90 s' || bad "the bleed-out row was not reached"
new() { rule_is vm bleedOut 90s; }; wait_for 5 new || bad "the friend's game did not hear of 90 s ($(rule vm bleedOut))"
[ "$(rule vm rulesWaiting)" = true ] && say "the friend's down goes on under the rules it began with" || bad "the friend's down took the new rules at once (rulesWaiting=$(rule vm rulesWaiting))"
said vm 'to bleed out' 15 && say "the friend's screen told the new rule" || bad "the friend was not told of the new rule (read: $SAID)"
set_row 'Down and revive' Revive Off || bad "the revive row was not reached"; is_down || verdict VOID "the friend was up or dead before the host could help"
if help_up; then say "revive off, and the host still helped the friend up"; else bad "revive turned off while the friend was down: the host beside them could not help ($(dc host rules | grep -oE 'helped=[0-9]+ friendsDown=[0-9]+'))"; fi
set_row 'Down and revive' Revive On; on() { rule_is vm revive true; }; wait_for 5 on || bad "the friend's game did not hear that revive is on again"
is_up || verdict YES "$BAD the friend was not up for the second down"
p=$(pos_of vm); rwalk host $(awk -v p="$p" 'BEGIN { split(p, a, " "); printf "%.0f %.0f", a[1] + 700, a[2] }') 60; sleep 5
rmark vm again; go_down; sleep 50; is_down && say "the next down: still down after 50 s, so the 90 s count" || bad "the next down ended before 50 s"
help_up || bad "the host could not help the friend up from the second down"
set_row 'Down and revive' 'Bleed-out time' '45 s'; said vm 'the usual ones' 15 && say "back to the usual rules: the friend's screen says so" || bad "the friend was not told the rules are the usual ones again (read: $SAID)"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "friendly fire counts from the next shot, a down keeps its own rules and can be helped, the next one takes the new rules"
