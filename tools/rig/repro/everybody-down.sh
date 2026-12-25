#!/bin/bash
# everybody-down.sh: with every player down nobody waits for the bleed-out: it ends after 2 s, and each comes back from their own save (PR #1239).
#
# CLAIM    One down with a friend on their feet, near or far, lies there as before. Once the second is down too, both die within 4 s, each game
#          loads its own save, and they play on together in the same session.
# COVERS   DownRules::Self (nobodyLeft), RemotePlayers::NobodyLeftToHelp, and what a status says of a friend who loads.
# ENGINE   The death's reload takes the newest save this game itself made or loaded. A game begun by console has none and goes to the main menu, and a
#          modded game refuses one there whose name lacks the M of a modded save (read in its code 2026-11-09, seen 2026-12-24). The VM
#          makes a real F5. The host's PC is mostly locked, its game takes no key: a console save with a name as the game itself gives, number 9001.
# SCENE    Sanctuary, both on open ground, the host 700 to 1500 units from the friend, out of reach for a help-up (300). Set-up by console:
#          health brought down to 10. The lethal hit is a frag grenade's blast at their feet, as downed-after-memory.sh's.
# HAPPENED Each log says "Downed: down;" for its own player before anything is judged.
# CHECK    The logs' own lines and times: the first one still down after 6 s with the friend up; "everybody in the session" in both games, 2 to 4 s
#          after the host went down; one death each; the save loaded is the one made here; both back in play, joined, up, each with the other's body.
# ELSE     The bleed-out's own time (45 s) could end it: that is more than 6 s after the first down, and the line above is only the new rule's.
# BREAK    0.37.0 has no such line; the times are read off the logs, and more than 4 s says no.
# BACK     God mode on, health back. The two quick saves are taken out by the caller after the games are closed.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 420; need_session
HOSTSAVE=Save9001_00000000M_Commonwealth_000001_$(date +%Y%m%d%H%M%S)_2_2; FRAG_BLAST=000E574F; BAD=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
is_down() { [ "$(field "$(dc "$1" rules)" down)" = true ]; }
is_up() { [ "$(field "$(dc "$1" rules)" down)" = false ]; }
tod() { rsince "$1" "$2" | grep -E "$3" | head -1 | sed -E 's/^\[([0-9:.]+)\].*/\1/' | awk -F'[:.]' '{ print (($1 * 60 + $2) * 60 + $3) * 1000 + $4 }'; }
count() { rsince "$1" "$2" | grep -cE "$3"; }
ended() { rsince "$1" down | grep -q 'Downed: everybody in the session'; }
loaded() { rsince "$1" down | grep -q '\] Save: loading'; }
# which_save <who> <mark> <line>: the save a line names; the log tells some saves by the length of their name only
which_save() { rsince "$1" "$2" | grep -E "$3" | head -1 | grep -oE "(Quicksave|Save|Autosave)[0-9]+ \([^)]*\)|[0-9]+ characters"; }
hit() {   # hit <who>: the lethal hit, as downed-after-memory.sh does it
	local hp; [ "$(dc "$1" 'god off' >/dev/null; sleep 0.5; dc "$1" 'god off')" = "god=false" ] || verdict VOID "$1's god mode would not go off"
	hp=$(field "$(dc "$1" 'flags 00000014')" health); hp=${hp%.*}
	is_int "$hp" && [ "$hp" -gt 10 ] && dc "$1" "console player.damageav health $((hp - 10))" >/dev/null
	dc "$1" "console player.placeatme $FRAG_BLAST" >/dev/null
}
for w in host vm; do r=$(dc $w rules); [ "$(field "$r" revive)" = true ] || verdict VOID "$w: downed mode is off ($(cut -c1-80 <<<"$r"))"; is_up $w || verdict VOID "$w is down already"; dc $w 'god on' >/dev/null; done

# The host walks away from the friend: out of reach for a help-up, and awake for the HUD.
p=$(pos_of vm); d=$(dist_xy "$p" "$(pos_of host)")
for step in "900 0" "0 900" "-900 0" "0 -900"; do
	is_int "$d" && [ "$d" -ge 700 ] && [ "$d" -le 1500 ] && break
	rwalk host $(awk -v p="$p" -v s="$step" 'BEGIN { split(p, a, " "); split(s, b, " "); printf "%.0f %.0f", a[1] + b[1], a[2] + b[2] }') 60; d=$(dist_xy "$p" "$(pos_of host)"); say "the host walks away: $d units from the friend ($WALKED)"
done
is_int "$d" && [ "$d" -ge 700 ] && [ "$d" -le 1500 ] || verdict VOID "the host stands ${d:-?} units from the friend, wanted 700 to 1500"

rmark host save; rmark vm save; dc host "console save $HOSTSAVE" >/dev/null; rquicksave vm || verdict VOID "the VM: F5 made no save"; sleep 2
for w in host vm; do l=$(rsince $w save | grep -E 'Save: .* begins' | tail -1 | cut -c1-200); say "$w: ${l:-no line of a save}"; [ -n "$l" ] || verdict VOID "$w made no save, a death there would end at the main menu"; done

rmark host down; rmark vm down; hit vm; wait_for 10 is_down vm || verdict VOID "the friend did not go down"
say "the friend is down, the host stands $d units away"; sleep 6
is_down vm && ! ended vm && ! ended host || bad "with the host up, the friend's down ended early"
say "after 6 s: the friend still down, helped by nobody"

hit host; got() { rsince host down | grep -q 'Downed: down;'; }; wait_for 10 got || verdict VOID "the host did not go down"
both() { ended host && ended vm; }; HUD=""; for i in $(seq 1 12); do HUD="$HUD|$(rhud host)"; rsince host down | grep -q '\] Save: loading' && break; done
wait_for 8 both || bad "no early end: host $(ended host && echo yes || echo no), friend $(ended vm && echo yes || echo no)"
h=$(tod host down 'Downed: down;')
for w in host vm; do e=$(tod $w down 'Downed: everybody in the session'); [ -n "$e" ] && { t=$((e - h)); say "$w: ended $t ms after the host went down"; [ $t -ge 1500 ] && [ $t -le 4000 ] || bad "$w's down ended $t ms after the host's down, wanted 2000 to 4000 (the two clocks may differ a little)"; }; done
grep -q 'Everybody is down' <<<"$HUD" && say "the host's screen said: Everybody is down." || bad "\"Everybody is down.\" was not on the host's screen (read: $(tr '|' '\n' <<<"$HUD" | sort -u | paste -sd'/' - | cut -c1-200))"
if grep -q "you die and the game loads your last save" <<<"$HUD"; then bad "the host's screen still promised a wait for help"; fi

for w in host vm; do wait_for 30 loaded $w || bad "$w's game loaded no save after the death"; done; sleep 5
for w in host vm; do wait_ingame $w 45 || bad "$w is not back in play"; say "$w: $(rsince $w down | grep '\] Save: loading' | head -1 | cut -c1-200)"; [ -n "$(which_save $w save 'Save: .* begins')" ] && [ "$(which_save $w save 'Save: .* begins')" = "$(which_save $w down '\] Save: loading')" ] || bad "$w loaded another save than the one made here"; done
joined() { dc host 'net status' | grep -q 'status=joined' && dc vm 'net status' | grep -q 'status=joined'; }
wait_for 60 joined || bad "they are not both back in the session (host $(dc host 'net status' | cut -c1-60), friend $(dc vm 'net status' | cut -c1-60))"
body() { dc "$1" 'net status' | grep -qE 'puppet=FF[0-9A-F]+'; }; for w in host vm; do wait_for 45 body $w || bad "$w does not see the other player's body"; done
sleep 8; for w in host vm; do
	is_up $w || bad "$w is down again"
	say "$w: downs $(count $w down 'Downed: down;'), early ends $(count $w down 'Downed: everybody in the session'), loads $(count $w down '\] Save: loading'); $(dc $w 'flags 00000014' | grep -oE 'lifeState=[0-9]+ health=[-0-9.]+')"
	[ "$(count $w down 'Downed: everybody in the session')" = 1 ] && [ "$(count $w down '\] Save: loading')" = 1 ] || bad "$w ended or loaded more than once"
	rsince $w down | grep -E '\[[WE]\]' | grep -v DevCommands | head -4 | cut -c1-220 | while read -r l; do say "$w: $l"; done
done
a=$(pos_of vm); for w in host vm; do dc $w 'god on' >/dev/null; done; rwalk vm $(awk -v p="$a" 'BEGIN { split(p, q, " "); printf "%.0f %.0f", q[1] + 300, q[2] }') 60; m=$(dist_xy "$a" "$(pos_of vm)"); say "the friend walks afterwards: $m units"; is_int "$m" && [ "$m" -ge 100 ] || bad "the friend does not walk after it"
for w in host vm; do dc $w 'console player.restoreav health 10000' >/dev/null; done
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "one down waits as before; both down ends in 2 to 4 s, each comes back from its own save, together in the session"
