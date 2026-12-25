#!/bin/bash
# group-start.sh [ragdoll]: with everybody down the group starts again together at the last safe spot (PR #1256).
#
# CLAIM    Both walk, both go down: no death and no load. Each gets up at a spot they walked through, with iReviveHealth percent, upright, told so.
# SCENE    Where the plan has them. Set-up by console, said so: god mode off, health brought to 10, the hit. `ragdoll`: the last one to fall (the host) is
#          thrown over by a grenade's blast and a push, so its offer comes late.
# HAPPENED Each log's "Downed: down;" for its own player; the ragdoll by the knock state; the way kept (`rules`: way=).
# CHECK    The logs' lines and times, the places walked, health, the message on both screens (HUD text), the head's height over the feet.
# ELSE     A help-up or the bleed-out's end: neither line may be there. NO SAVE is loaded by either game.
# BACK     God mode on, health back. Nothing is saved.
# REPRO: NO all as said (exit 0). YES something else, named (exit 1). VOID the scene was not reached (exit 2).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; run_cap 420; need_session; MODE=${1:-}; FRAG_BLAST=000E574F; BAD=""
bad() { BAD="$BAD $1;"; say "FAIL $1"; }
R() { dc "$1" rules; }
is_down() { [ "$(field "$(R "$1")" down)" = true ]; }; is_up() { [ "$(field "$(R "$1")" down)" = false ]; }
tod() { rsince "$1" "$2" | grep -E "$3" | head -1 | sed -E 's/^\[([0-9:.]+)\].*/\1/' | awk -F'[:.]' '{ print (($1 * 60 + $2) * 60 + $3) * 1000 + $4 }'; }
has() { rsince "$1" gs | grep -qE "$2"; }
knock() { field "$(dc "$1" sneak)" knock; }
for w in host vm; do r=$(R $w); [ "$(field "$r" revive)" = true ] || verdict VOID "$w: downed mode is off"; grep -qiE 'groupRestart=(true|1)|together=(true|1)' <<<"$r" || say "$w rules: $(grep -oiE '[a-z]*(group|together)[a-z]*=[^ ]*' <<<"$r" | paste -sd' ' -)"; is_up $w || verdict VOID "$w is down already"; dc $w 'god on' >/dev/null; done
god_back() { local w; for w in host vm; do dc $w 'god on' >/dev/null; dc $w 'console player.restoreav health 10000' >/dev/null; dc $w 'pad unplug' >/dev/null; done; }; on_end god_back

# Both walk about: three legs each way, then on. The places they passed are noted.
declare -A WAY
for w in host vm; do
	WAY[$w]="$(pos_of $w)"; n=0
	for s in "500 0" "0 500" "-500 0" "0 -500" "500 0" "0 500"; do
		p=$(pos_of $w); rwalk $w $(awk -v p="$p" -v s="$s" 'BEGIN { split(p, a, " "); split(s, b, " "); printf "%.0f %.0f", a[1] + b[1], a[2] + b[2] }') 80
		q=$(pos_of $w); d=$(dist_xy "$p" "$q"); WAY[$w]="${WAY[$w]}|$q"; is_int "$d" && [ "$d" -ge 90 ] && n=$((n + 1)); [ $n -ge 3 ] && break
	done
	say "$w walked $n legs: $(tr '|' '/' <<<"${WAY[$w]}" | cut -c1-200); way=$(field "$(R $w)" way)"; [ $n -ge 2 ] || verdict VOID "$w did not get to walk"
done
# Ready first, then the last blow: a friend who still stands beside one down helps them up after 2 s.
ready() {
	local hp; dc "$1" 'god off' >/dev/null; sleep 0.4; [ "$(dc "$1" 'god off')" = "god=false" ] || verdict VOID "$1's god mode would not go off"
	hp=$(field "$(dc "$1" 'flags 00000014')" health); hp=${hp%.*}; is_int "$hp" && [ "$hp" -gt 10 ] && dc "$1" "console player.damageav health $((hp - 10))" >/dev/null
	return 0
}
hit() {   # hit <who> [ragdoll]
	[ -n "$2" ] && dc "$1" "console player.placeatme $FRAG_BLAST" >/dev/null || dc "$1" "console player.damageav health 60" >/dev/null
	[ -n "$2" ] && dc "$1" "console player.pushactoraway player 6" >/dev/null
	return 0
}
rmark host gs; rmark vm gs; ready vm; ready host; hit vm; hit host "$MODE"; got() { has host "Downed: down;" && has vm "Downed: down;"; }; wait_for 10 got || verdict VOID "not both went down"; ! has host "Downed: helped player" || verdict VOID "the host helped the friend up before going down"
K=""; HUD_host=""; HUD_vm=""; done_() { has host 'Downed: at the new start|gets up where they lie' && has vm 'Downed: at the new start|gets up where they lie'; }
for i in $(seq 1 20); do [ -n "$MODE" ] && K="$K $(knock host)"; HUD_host="$HUD_host|$(rhud host)"; HUD_vm="$HUD_vm|$(rhud vm)"; done_ && [ $i -ge 6 ] && has host 'the get-up has played out' && has vm 'the get-up has played out' && break; sleep 0.3; done
[ -z "$MODE" ] || say "the host's knock state after the hit:$K"
for i in 1 2 3 4; do HUD_host="$HUD_host|$(rhud host)"; HUD_vm="$HUD_vm|$(rhud vm)"; sleep 0.4; done
sleep 4; h=$(tod host gs 'Downed: down;')
for w in host vm; do
	say "$w: $(rsince $w gs | grep -E 'Downed: (down;|with everybody|everybody is down|at the new start|bled|everybody in)' | sed -E 's/^\[([0-9:.]+)\].*Downed: /\1 /' | cut -c1-170 | paste -sd'/' -)"
	t=$(tod $w gs 'Downed: at the new start|gets up where they lie'); [ -n "$t" ] && say "$w: at the new start $((t - h)) ms after the last one went down" || bad "$w never started again"
	has $w 'Downed: at the new start' || bad "$w was not put at a safe spot"
	if has $w '\] Save: loading|Downed: bled out|everybody in the session'; then bad "$w died or loaded a save"; fi
	at=$(rsince $w gs | grep 'at the new start' | grep -oE '\([-0-9,]+\)' | head -1 | tr -d '()' | tr ',' ' ')
	near=$(tr '|' '\n' <<<"${WAY[host]}|${WAY[vm]}" | awk -v a="$at" 'function seg(px,py,ax,ay,bx,by, t,l){l=(bx-ax)^2+(by-ay)^2; t=l>0?((px-ax)*(bx-ax)+(py-ay)*(by-ay))/l:0; if(t<0)t=0; if(t>1)t=1; return sqrt((px-ax-t*(bx-ax))^2+(py-ay-t*(by-ay))^2)} BEGIN{split(a,p," "); m=1e9} {if(NR>1){d=seg(p[1],p[2],x,y,$1,$2); if(d<m)m=d} x=$1; y=$2} END{printf "%.0f", m}')
	say "$w: the spot ($at) is $near units from the way they walked"; is_int "$near" && [ "$near" -le 250 ] || bad "$w's spot is not on the way walked ($near units off)"
	f=$(dc $w 'flags 00000014'); hp=$(field "$f" health); say "$w: $(grep -oE '(lifeState|health)=[-0-9.a-z]+' <<<"$f" | paste -sd' ' -); $(dc $w "node 00000014 Head" | cut -c1-160)"
	dc $w "console player.restoreav health 10000" >/dev/null; sleep 1; full=$(field "$(dc $w "flags 00000014")" health); pc=$(awk -v a="$hp" -v b="$full" "BEGIN{printf \"%.0f\", b>0?a*100/b:0}"); say "$w: health $hp of $full = $pc percent (the rule: $(grep -oE " health=[0-9]+%" <<<"$(R $w)" | tr -d " "))"
	is_up $w || bad "$w is still down"
	eval "hud=\$HUD_$w"; grep -q 'start again together' <<<"$hud" && say "$w's screen said: $(tr '|' '\n' <<<"$hud" | grep -m1 -oE 'Everybody was down[^/|]*')" || bad "the message was not on $w's screen (read: $(tr '|' '\n' <<<"$hud" | sort -u | grep . | paste -sd'/' - | cut -c1-220))"
	rsince $w gs | grep -E '\[[WE]\]' | grep -v DevCommands | head -4 | cut -c1-200 | while read -r l; do say "$w: $l"; done
done
d=$(dist_xy "$(pos_of host)" "$(pos_of vm)"); say "they stand $d units apart"
a=$(pos_of vm); rwalk vm $(awk -v p="$a" 'BEGIN { split(p, q, " "); printf "%.0f %.0f", q[1] + 200, q[2] }') 60; m=$(dist_xy "$a" "$(pos_of vm)"); say "the friend walks afterwards: $m units"
[ -z "$BAD" ] || verdict YES "$BAD"
verdict NO "both down, both started again at a spot they walked through, upright, told so, with no load"
