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
REPRO_YES_EXIT=1; run_cap 900; need_session
RAIDER=${RAIDER:-001AE38D}; MODE=${1:-}; case $MODE in rest|companion) HOURS="";; esac   # rest: without the measurement; companion: the last part alone
CODSWORTH=0001CA7D; PISTOL=00004822; AMMO=0001F276; PERKS="0004C935 000B9882 000B9883 000B9884 000B9881"; BAD=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
sn() { dc "$1" "sneaking $2"; }
sb=""
level() { local v; v=$(field "$(sn host "$SID")" player2); is_int "$v" && echo "$v"; }
# steady <command>: the middle of five looks, half a second apart (the engine looks again in its own time)
steady() { local i; for i in 1 2 3 4 5; do "$@"; sleep 0.5; done | sort -n | sed -n 3p; }
eye() { dc vm "gfx HUDMenu root 3" >/dev/null; rlog vm 600 | grep -iE "gfx: [^ ]*(stealth|sneak)[^ ]* .*text='" | sed -E "s/.*text='([^']*)'.*/\1/" | grep . | tail -1; }
skilled() { local p; for p in $PERKS; do dc vm "console player.$1 $p" >/dev/null; done; dc vm "console player.setav agility $2" >/dev/null; sleep 2; }
# both down, and seen to be: an "on" sent right after an "off" can be lost
crouch() { local w i; for w in host vm; do for i in 1 2 3 4; do dc $w "sneak on" >/dev/null; sleep 1.5; dc $w "refinfo 00000014" | grep -qE 'sneaking=(true|1)' && continue 2; done; verdict VOID "$BAD $w's player did not crouch"; done; }
R=""
awake() { local w; for w in host vm; do dc $w "console $CODSWORTH.setunconscious 0" >/dev/null; done; }
back() { dc host "console set gamehour to 12" >/dev/null; dc host "pad unplug" >/dev/null; dc vm "pad unplug" >/dev/null; for p in $PERKS; do dc host "console player.removeperk $p" >/dev/null; done; dc vm "console $sb.enable" >/dev/null; dc host "sneak off" >/dev/null; dc vm "sneak off" >/dev/null; skilled removeperk 5; dc host "console $CODSWORTH.setplayerteammate 0" >/dev/null; [ -z "$R" ] || dc host "remove $R" >/dev/null; for w in host vm; do dc $w "pad unplug" >/dev/null; dc $w 'god on' >/dev/null; done; }
on_end awake
on_end back
hooks=$(sn vm | cut -c1-60); say "the friend's game: $hooks"; for w in host vm; do sn $w | grep -q 'hooks=sum:1,attack:1,eye:1' || bad "$w: not every hook is in"; dc $w 'god on' >/dev/null; done
for c in "additem $PISTOL 1" "additem $AMMO 100" "equipitem $PISTOL"; do dc vm "console player.$c" >/dev/null; done
sb=$(dc vm 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2); [ -n "$sb" ] || verdict VOID "the friend's game shows no body of the host"

# Nobody else about: a settler or a companion would notice, shoot or draw fire
CLEARED=""; hb=$(field "$(dc host 'net status')" puppet)
for w in host vm; do for a in $(dc $w 'actors 6000' | tr ';' '\n' | grep 'dead=false off=false' | grep -oE '^ *[0-9A-F]{8}'); do
	[ "$a" = "$hb" ] || [ "$a" = "$sb" ] || [ "$a" = 00000014 ] || { dc $w "console $a.disable" >/dev/null; CLEARED="$CLEARED $w:$a"; }
done; done; say "set-up: switched off for the run:${CLEARED:- nobody}"
# `actors` lists the player's own cell only. Codsworth, a cell away, notices both by day, and switched off he comes back on: unconscious he notices nobody
if [ "$MODE" != companion ]; then for w in host vm; do dc $w "console $CODSWORTH.setunconscious 1" >/dev/null; done; sleep 3; say "Codsworth out cold, his level for the host: $(field "$(sn host $CODSWORTH)" us)"; fi
# raider <distance> [back]: one that stands still and only looks, set down that far to the east of the host (spawned anywhere it may land a street away). R
to_start() { local w; for w in host vm; do dc $w "sneak off" >/dev/null; dc $w "pad unplug" >/dev/null; done; sleep 2; rwalk host $P0 40; rwalk vm $P1 40; for w in host vm; do dc $w "console player.setangle z 90" >/dev/null; done; crouch; }
raider() {
	local r i k; rmark host made; rmark vm made; r=$(dc host "spawnenemies $RAIDER 1 600"); R=$(grep -oE 'ids=[0-9A-F]+' <<<"$r" | cut -d= -f2); [ -n "$R" ] || verdict VOID "no raider was made: $r"
	dc host "console $R.setav aggression 0" >/dev/null; dc host "console $R.setav health 5000" >/dev/null
	dc host "console $R.setrestrained 1" >/dev/null; dc host "console $R.stopcombat" >/dev/null   # before he is set down: one in a fight walks off
	for k in 1 2 3 4; do dc host "setpos $R $(awk -v x="${P0% *}" -v d="$1" 'BEGIN { printf "%.0f", x + d }') ${P0#* } $(awk -v z="$(field "$(dc host pos)" z)" 'BEGIN { printf "%.0f", z + 10 }') $([ "$2" = back ] && echo 90 || echo 270)" >/dev/null; sleep 1.5; i=$(dc host "refinfo $R"); [ "$(dist_xy "$P0" "$(field "$i" x) $(field "$i" y)")" -lt $(($1 + 120)) ] && break; done
	dc host "console $R.setangle z $([ "$2" = back ] && echo 90 || echo 270)" >/dev/null; for i in 1 2 3; do dc host "console $R.stopcombat" >/dev/null; sleep 1.5; done
	SID=$(rsince host made | grep -oE "sharing $R .* as FF[0-9A-F]{6}" | tail -1 | grep -oE "[0-9A-F]{8}$"); [ -n "$SID" ] || verdict VOID "$BAD the session has no number for the raider $R"
	i=$(dc host "refinfo $R"); AT="$(field "$i" x) $(field "$i" y)"; say "raider $R (session $SID)${2:+ (its back to them)}: $(dist_xy "$(pos_of host)" "$AT") u from the host, $(dist_xy "$(pos_of vm)" "$AT") from the friend; $(grep -oE '(rz|z)=[^ ]*' <<<"$i" | paste -sd' ' -)"
	[ "$(dist_xy "$(pos_of host)" "$AT")" -lt $(($1 + 200)) ] || verdict VOID "$BAD the raider did not come to its place"
}
off() { [ -z "$R" ] || dc host "remove $R" >/dev/null; R=""; sleep 2; }
p=$(pos_of host); rwalk vm $(awk -v p="$p" 'BEGIN { split(p, a, " "); printf "%.0f %.0f", a[1] + 130, a[2] }') 50; dc vm "draw off" >/dev/null; crouch

# Side by side, one with every sneak perk and one with none, then the other way round, still and walking crouched to and fro, by day and by night. The
# host's own player is the control: that one the game itself reckons. Where its perks count, the friend's must count as much
P0=$(pos_of host | awk '{ printf "%.0f %.0f", $1, $2 }'); P1=$(awk -v p="$P0" 'BEGIN { split(p, a, " "); printf "%.0f %.0f", a[1], a[2] + 130 }')
perks() { local p; for p in $PERKS; do dc $1 "console player.$2 $p" >/dev/null; done; dc $1 "console player.setav agility $3" >/dev/null; }   # perks <who> addperk|removeperk <agility>
most() { local i s; for i in $(seq 1 ${1:-6}); do s=$(sn host "$SID"); echo "$(field "$s" us) $(field "$s" player2)"; sleep 0.15; done | awk '{ if (NR == 1 || $1 > a) a = $1; if (NR == 1 || $2 > b) b = $2 } END { print a, b }'; }
moving() { local w; { for w in host vm; do dc $w "pad stick l 1 0 1100" >/dev/null; done; most 5; sleep 0.4; for w in host vm; do dc $w "pad stick l -1 0 1100" >/dev/null; done; most 5; } | awk "{ if (NR == 1 || \$1 > a) a = \$1; if (NR == 1 || \$2 > b) b = \$2 } END { print a, b }"; }
SHOWN=""; ONLY=""; n0=$(field "$(sn host)" reckoned)
for hour in ${HOURS-12 23}; do dc host "console set gamehour to $hour" >/dev/null; sleep 4; for D in ${DISTANCES:-450 800}; do
	to_start; raider $D
	perks host addperk 10; perks vm removeperk 1; sleep 3; read -r HS FU <<<"$(most)"; read -r MHS MFU <<<"$(moving)"; sleep 1
	perks host removeperk 1; perks vm addperk 10; sleep 3; read -r HU FS <<<"$(most)"; read -r MHU MFS <<<"$(moving)"; off
	say "hour $hour, $D u in front of it: still: the host $HU without perks, $HS with; the friend $FU and $FS | walking: the host $MHU and $MHS; the friend $MFU and $MFS"
	for v in "$HU $HS $FU $FS still" "$MHU $MHS $MFU $MFS walking"; do read -r a b c d how <<<"$v"; is_int "$a" && is_int "$b" && is_int "$c" && is_int "$d" || verdict VOID "$BAD a level is missing ($v)"
		{ [ "$a" -gt 0 ] && [ "$d" -le 0 ]; } || { [ "$c" -gt 0 ] && [ "$b" -le 0 ]; } && ONLY="$ONLY hour $hour $D u $how;"
		[ "$a" -ge $((b + 6)) ] || continue; SHOWN=1; [ "$c" -ge $((d + (a - b) / 2)) ] || bad "hour $hour, $D u, $how: perks take $((a - b)) off the host's level and $((c - d)) off the friend's"; done
done; done; dc host "console set gamehour to 12" >/dev/null
n1=$(field "$(sn host)" reckoned); [ -n "$MODE" ] || [ "${n1:-0}" -gt "${n0:-0}" ] || bad "the raider's looks at the friend did not use the friend's numbers ($n0 to $n1)"
say "only the one without perks was noticed: ${ONLY:-never}"; [ -n "$SHOWN" ] || say "NOT SHOWN: nowhere did the engine's own player gain by the perks"
perks host removeperk 1; perks vm addperk 10; to_start

if [ "$MODE" != companion ]; then
# Alone, crouched side by side: both read HIDDEN. Then a raider in front who sees the friend: their line must still say so
heye() { dc "$1" "gfx HUDMenu root 3" >/dev/null; rlog "$1" 600 | grep -iE "gfx: [^ ]*StealthText[^ ]* .*text='" | sed -E "s/.*text='([^']*)'.*/\1/" | grep . | tail -1; }
sleep 7; E0=$(heye host); E1=$(heye vm); say "alone side by side: the host's line '$E0', the friend's '$E1'; crouched: $(for w in host vm; do dc $w "refinfo 00000014" | grep -oE 'sneaking=[a-z0-9]+'; done | paste -sd' ' -); the friend's own numbers: $(rlog host 3000 | grep 'is noticed by their own' | tail -1 | grep -oE 'agility=.*')"
[ "$E0" = HIDDEN ] && [ "$E1" = HIDDEN ] || bad "alone together they don't both read HIDDEN (host '$E0', friend '$E1')"
raider 700; sleep 2; S=$(steady level); E1=$(heye vm); say "a raider in front: his level for the friend ${S:-?}, the friend's line '$E1'"; is_int "$S" && [ "$S" -gt 0 ] || bad "the raider in front did not notice the friend"
[ "$E1" != HIDDEN ] && [ -n "$E1" ] || bad "seen by a raider the friend's line says '$E1'"; off

# The hidden shot, at one that runs in the host's game and looks away
dc host "console set gamehour to 23" >/dev/null; sleep 4; raider 500 back; sleep 8; S=$(steady level); C=$(rsince vm made | grep -oE "placed FF[0-9A-F]+ .* as our copy of player 1's $SID" | tail -1 | grep -oE 'FF[0-9A-F]+' | head -1); [ -n "$C" ] || verdict VOID "$BAD the raider has no copy in the friend's game"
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
dc host "console set gamehour to 12" >/dev/null

fi

# The host's companion beside the friend: a stranger may be told of, a companion never, and the line says HIDDEN
awake; dc host "console $CODSWORTH.setplayerteammate 1" >/dev/null; dc host "console $CODSWORTH.moveto $hb" >/dev/null; crouch; sleep 9
# Knocked out before, he takes his time to come to
for i in $(seq 30); do L=$(field "$(sn host "$CODSWORTH")" player2); is_int "$L" && [ "$L" -gt -1000 ] && break; sleep 2; done; say "Codsworth is awake: his level for the friend $L"
# He must notice the friend, or the line proves nothing: the friend walks crouched to and fro
L=""; for i in 1 2 3 4; do dc vm "pad stick l $([ $((i % 2)) = 1 ] && echo 1 || echo -1) 0 2500" >/dev/null; sleep 1.2; L=$(field "$(sn host "$CODSWORTH")" player2); C=$(field "$(sn vm "$CODSWORTH")" word); E2=$(eye); say "the host's companion Codsworth, the friend walking by: his level for them in the host's game $L, told $C; the friend's line says '$E2'"; is_int "$L" && [ "$L" -gt 0 ] && ! grep -qi hidden <<<"$E2" && break; sleep 1.5; done; dc vm "pad unplug" >/dev/null
is_int "$L" && [ "$L" -gt 0 ] || bad "NOT SHOWN: the companion never noticed the friend ($L)"
[ "$C" = none ] || [ "$C" = aside ] || bad "the host's companion still counts for the friend's line ($C)"
S0=$(sn vm "$CODSWORTH"); say "in the friend's game: $(grep -oE 'asides=[0-9]+' <<<"$S0") $(grep -oE 'npc=.*' <<<"$S0")"
grep -qi hidden <<<"$E2" || bad "the friend's line does not say HIDDEN beside the host's companion ('$E2')"
# The other way: no companion any more, he gives the friend away
dc host "console $CODSWORTH.setplayerteammate 0" >/dev/null; sleep 2; O=""; for i in 1 2 3 4; do dc vm "pad stick l $([ $((i % 2)) = 1 ] && echo 1 || echo -1) 0 2500" >/dev/null; sleep 1.2; L=$(field "$(sn host "$CODSWORTH")" player2); E3=$(eye); say "no companion any more: his level $L, told $(field "$(sn vm "$CODSWORTH")" word); the friend's line says '$E3'"; is_int "$L" && [ "$L" -gt 0 ] && ! grep -qi hidden <<<"$E3" && { O=1; break; }; sleep 1.5; done; dc vm "pad unplug" >/dev/null
[ -n "$O" ] || bad "as a stranger he did not bring the line off HIDDEN: the check above proves nothing"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "the raider noticed the friend by the friend's own sneaking, the hidden shot was a sneak attack, and the companion did not count"
