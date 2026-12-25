#!/bin/bash
# sneak-two.sh: two players crouch near one raider the host's game runs, and each is noticed by their own sneaking (PR #1250).
#
# CLAIM    The raider notices the friend by the friend's own perks and numbers, not their stand-in's. The friend's shot at it is a sneak attack while it has
#          not noticed them. A companion of the host's beside the crouched friend does not keep the friend's line from HIDDEN.
# COVERS   Sneaking.cpp's four hooks, SneakRules::Theirs/Watch/Words/Sights/Counts, Server.cpp's handleSneak.
# SCENE    Sanctuary, everybody else near switched off for the run (console disable, both games). A raider by dev spawnenemies in the host's game, held still
#          and without anger (console), so it only looks. Both players walk (pad) side by side and crouch (dev sneak on) before it is made. Perks and values
#          by console, on the friend, taken away again. The hidden shot is at a raider with its back to them.
# HAPPENED The host's game runs the raider (owner), both are crouched, the friend's numbers in the host's `sneaking` change with the perks, reckoned rises.
# CHECK    The raider's level for the friend with and without the perks, in the host's game; the friend's word of it; the friend's HUD; the attacks count.
# OTHER WAY Without the perks at the same spot the raider notices the friend much more.
# BREAK    0.37.0 reads the stand-in: the level is the same with and without the perks.
# BACK     Perks, values, the raider and the companion's flag; none of it is saved.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 600; need_session
RAIDER=${RAIDER:-001AE38D}; CODSWORTH=0001CA7D; PISTOL=00004822; AMMO=0001F276; PERKS="0004C935 000B9882 000B9883 000B9884 000B9881"; BAD=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
sn() { dc "$1" "sneaking $2"; }
sb=""
level() { local v; v=$(field "$(sn host "$SID")" player2); is_int "$v" && echo "$v"; }
# steady <command>: the middle of five looks, half a second apart (the engine looks again in its own time)
steady() { local i; for i in 1 2 3 4 5; do "$@"; sleep 0.5; done | sort -n | sed -n 3p; }
eye() { dc vm "gfx HUDMenu root 3" >/dev/null; rlog vm 600 | grep -iE "gfx: [^ ]*(stealth|sneak)[^ ]* .*text='" | sed -E "s/.*text='([^']*)'.*/\1/" | grep . | tail -1; }
skilled() { local p; for p in $PERKS; do dc vm "console player.$1 $p" >/dev/null; done; dc vm "console player.setav agility $2" >/dev/null; sleep 2; }
crouch() { local w; for w in host vm; do dc $w "sneak on" >/dev/null; done; sleep 1.5; }
R=""
back() { dc host "pad unplug" >/dev/null; dc vm "pad unplug" >/dev/null; for p in $PERKS; do dc host "console player.removeperk $p" >/dev/null; done; dc vm "console $sb.enable" >/dev/null; dc host "sneak off" >/dev/null; dc vm "sneak off" >/dev/null; skilled removeperk 5; dc host "console $CODSWORTH.setplayerteammate 0" >/dev/null; [ -z "$R" ] || dc host "remove $R" >/dev/null; for w in host vm; do dc $w "pad unplug" >/dev/null; dc $w 'god on' >/dev/null; done; }
on_end back
hooks=$(sn vm | cut -c1-60); say "the friend's game: $hooks"; for w in host vm; do sn $w | grep -q 'hooks=sum:1,attack:1,eye:1' || bad "$w: not every hook is in"; dc $w 'god on' >/dev/null; done
for c in "additem $PISTOL 1" "additem $AMMO 100" "equipitem $PISTOL"; do dc vm "console player.$c" >/dev/null; done
sb=$(dc vm 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); [ -n "$sb" ] || verdict VOID "the friend's game shows no body of the host"

# Nobody else about: a settler or a companion would notice, shoot or draw fire
CLEARED=""; hb=$(field "$(dc host 'net status')" puppet)
for w in host vm; do for a in $(dc $w 'actors 6000' | tr ';' '\n' | grep 'dead=false off=false' | grep -oE '^ *[0-9A-F]{8}'); do
	[ "$a" = "$hb" ] || [ "$a" = "$sb" ] || [ "$a" = 00000014 ] || { dc $w "console $a.disable" >/dev/null; CLEARED="$CLEARED $w:$a"; }
done; done; say "set-up: switched off for the run:${CLEARED:- nobody}"
# raider <distance> [back]: one that stands still and only looks. R
raider() {
	local r z; rmark host made; r=$(dc host "spawnenemies $RAIDER 1 $1"); R=$(grep -oE 'ids=[0-9A-F]+' <<<"$r" | cut -d= -f2); [ -n "$R" ] || verdict VOID "no raider was made: $r"
	dc host "console $R.setav aggression 0" >/dev/null; dc host "console $R.setrestrained 1" >/dev/null; dc host "console $R.setav health 5000" >/dev/null
	[ "$2" = back ] && { z=$(field "$(dc host "refinfo $R")" rz); z=${z%.*}; dc host "console $R.setangle z $(( (${z:-0} + 180) % 360 ))" >/dev/null; }; sleep 5
	SID=$(rsince host made | grep -oE "sharing $R .* as FF[0-9A-F]{6}" | tail -1 | grep -oE "[0-9A-F]{8}$"); [ -n "$SID" ] || verdict VOID "$BAD the session has no number for the raider $R"
	i=$(dc host "refinfo $R"); AT="$(field "$i" x) $(field "$i" y)"; say "raider $R (session $SID)${2:+ (its back to them)}: $(dist_xy "$(pos_of host)" "$AT") u from the host, $(dist_xy "$(pos_of vm)" "$AT") from the friend; $(grep -oE 'rz=[^ ]*' <<<"$i")"
}
off() { [ -z "$R" ] || dc host "remove $R" >/dev/null; R=""; sleep 2; }
p=$(pos_of host); rwalk vm $(awk -v p="$p" 'BEGIN { split(p, a, " "); printf "%.0f %.0f", a[1] + 130, a[2] }') 50; dc vm "draw off" >/dev/null; crouch

# The same raider's place, its back to both, who walk crouched past it side by side: noise is what the perks take away. The host's own player is the
# control, as the game itself reckons that one (seen standing in plain daylight the engine lets no perk count: 40 to 39; still behind it, -18 to -20)
walked() {   # walked: both walk crouched for 3 s, the highest level each reached: "<host> <friend>"
	local i s; dc host "pad stick l 1 0 3200" >/dev/null; dc vm "pad stick l -1 0 3200" >/dev/null
	for i in $(seq 1 9); do s=$(sn host "$SID"); echo "$(field "$s" us) $(field "$s" player2)"; sleep 0.1; done | awk '{ if (NR == 1 || $1 > a) a = $1; if (NR == 1 || $2 > b) b = $2 } END { print a, b }'
}
both() { local w p; for w in host vm; do for p in $PERKS; do dc $w "console player.$1 $p" >/dev/null; done; dc $w "console player.setav agility $2" >/dev/null; done; sleep 2; }
SHOWN=""
for D in ${DISTANCES:-250 450}; do
	n0=$(field "$(sn host)" reckoned); both removeperk 1; crouch; raider $D back; read -r UH U <<<"$(walked)"; off; both addperk 10; crouch; raider $D back; read -r SH S <<<"$(walked)"; off; n1=$(field "$(sn host)" reckoned)
	say "$D u behind it, walking crouched: the host's own level $UH without perks, $SH with; the friend's $U and $S"
	is_int "$U" && is_int "$S" && is_int "$UH" && is_int "$SH" || verdict VOID "$BAD a level is missing"
	[ "${n1:-0}" -gt "${n0:-0}" ] || bad "the raider's looks at the friend did not use the friend's numbers ($n0 to $n1)"
	[ "$UH" -ge $((SH + 6)) ] || { say "   (the engine makes little of the host's own perks here: not judged)"; continue; }
	SHOWN=1; [ "$U" -ge $((S + (UH - SH) / 2)) ] || bad "$D u: perks take $((UH - SH)) off the host's level and $((U - S)) off the friend's"
done
[ -n "$SHOWN" ] || say "NOT SHOWN: at no distance did the engine's own player gain by the perks"
both removeperk 1; skilled addperk 10; crouch

# Alone, crouched side by side: both read HIDDEN. Then a raider in front who sees the friend: their line must still say so
heye() { dc "$1" "gfx HUDMenu root 3" >/dev/null; rlog "$1" 600 | grep -iE "gfx: [^ ]*StealthText[^ ]* .*text='" | sed -E "s/.*text='([^']*)'.*/\1/" | grep . | tail -1; }
sleep 7; E0=$(heye host); E1=$(heye vm); say "alone side by side: the host's line '$E0', the friend's '$E1'"
[ "$E0" = HIDDEN ] && [ "$E1" = HIDDEN ] || bad "alone together they don't both read HIDDEN (host '$E0', friend '$E1')"
raider 700; sleep 2; S=$(steady level); E1=$(heye vm); say "a raider in front: his level for the friend ${S:-?}, the friend's line '$E1'"; is_int "$S" && [ "$S" -gt 0 ] || bad "the raider in front did not notice the friend"
[ "$E1" != HIDDEN ] && [ -n "$E1" ] || bad "seen by a raider the friend's line says '$E1'"; off

# The hidden shot, at one that runs in the host's game and looks away
rmark vm made; raider 500 back; S=$(steady level); C=$(rsince vm made | grep -oE "placed FF[0-9A-F]+ .* as our copy of player 1's $SID" | tail -1 | grep -oE 'FF[0-9A-F]+' | head -1); [ -n "$C" ] || verdict VOID "$BAD the raider has no copy in the friend's game"
say "the friend is noticed at ${S:-?} before the shot; its line says '$(eye)'"
if is_int "$S" && [ "$S" -le 0 ]; then
	dc vm "console player.equipitem $PISTOL" >/dev/null; dc vm "pad unplug" >/dev/null; dc vm "draw on" >/dev/null; sleep 2; t=""; hit=""
	for i in 1 2 3; do
		a0=$(field "$(sn vm)" attacks); rmark host shot; dc vm "turnto $C 400 aim" >/dev/null; sleep 0.7; dc vm "click 120" >/dev/null
		for k in 1 2 3; do t="$t|$(rhud vm)"; sleep 0.3; done; a1=$(field "$(sn vm)" attacks); [ "${a1:-0}" -gt "${a0:-0}" ] && { hit=$i; break; }; [ "$(field "$(sn host "$SID")" player2)" -le 0 ] 2>/dev/null || break
	done
	t=$(tr '|' '\n' <<<"$t" | sort -u | grep . | paste -sd/ -); say "the hidden shot${hit:+ $hit}: attacks told $a0 to $a1; the friend's screen: $t; the raider's level now $(field "$(sn host "$SID")" player2)"
	[ -n "$hit" ] || bad "no shot was judged by the raider's own notice (or all missed)"
	grep -qi 'sneak attack' <<<"$t" || bad "the friend's screen said no sneak attack"
else bad "a raider with its back to them noticed the friend with every sneak perk ($S)"; fi
dc vm "draw off" >/dev/null; off

# The host's companion beside the friend: a stranger may be told of, a companion never, and the line says HIDDEN
for w in host vm; do dc $w "console $CODSWORTH.enable" >/dev/null; done; dc host "console $CODSWORTH.setplayerteammate 1" >/dev/null; dc host "console $CODSWORTH.moveto $hb" >/dev/null; crouch; sleep 9
C=$(field "$(sn vm "$CODSWORTH")" word); E2=$(eye); say "the host's companion Codsworth beside the friend: his level for them in the host's game $(field "$(sn host "$CODSWORTH")" player2), told $C; the friend's line says '$E2'"
[ "$C" = none ] || bad "the host's companion still counts for the friend's line ($C)"
grep -qi hidden <<<"$E2" || bad "the friend's line does not say HIDDEN beside the host's companion ('$E2')"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "the raider noticed the friend by the friend's own sneaking, the hidden shot was a sneak attack, and the companion did not count"
