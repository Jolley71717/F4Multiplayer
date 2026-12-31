#!/usr/bin/env bash
# fixes-0351.sh <gone|relay|talk|trade|raider|intercom|vault|stuck|shop|mine|hostends>: the game tests of 0.35.1's six fixes, one part each (plans/batch-0351.plan).
#   gone      (#1189) the VM leaves, the host stops hosting, the VM joins the lobby that was: the HUD says that game can't be joined
#   relay     (#1205) Force Steam relay switched on in both F1 menus, the host hosts again, the VM joins over Steam: both relay only
#   talk      (#1203) one real E of the VM's on a trader the host's game runs: the talk opens by itself, once
#   trade     (#1199, #1203) a real choice opens the trader's window: open for 65 s, once, and the mod ends no talk
#   raider    (#1202) the host's raider at part health, shot by the VM and taken over: its health does not climb
#   intercom  (#1199) both arrive at Vault 81's entrance: a conversation that holds the VM's player plays or lets go
#   mine      (#1201) mine-warning.sh laid host: the blast of a mine that lay well over 8 s is set off in the VM's game
#   hostends  (#1189) the host's game is ended with the VM in the session: the VM's game leaves the lobby. Last: no host after it
# Exit 0: every check passed. 1: a check failed. 2: VOID, the scene was not reached, so nothing was tested.
# Set-up by console, said so in the plan and here: cells, places, health, guns. Real: the E, the shots, the walks, the Steam joins.
cd "$(dirname "$0")" || exit 2
PART=${1:-}
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/fixes-0351-$PART}}; [ -n "$REPRO_OUT" ] || unset REPRO_OUT
. ./lib.sh
run_cap 600
BAD=0
ok() { say "PASS $*"; }
bad() { say "FAIL $*"; BAD=$((BAD + 1)); }
void() { say "VOID $*"; _repro_finish; exit 2; }
fin() { _repro_finish; [ $BAD = 0 ] && exit 0; exit 1; }
st() { field "$(dc "$1" 'net status')" status; }
is_st() { [ "$(st "$1")" = "$2" ]; }
not_st() { [ "$(st "$1")" != "$2" ]; }
lobby() { field "$(dc host steam)" lobby; }
has_lobby() { local l; l=$(lobby); [[ $l =~ ^[0-9]{6,}$ ]]; }
logs() { rsince "$1" | grep -qE "$2"; }
line() { rsince "$1" | grep -E "$2" | tail -1 | cut -c1-420; }
_mp_labels() { dc "$1" mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
_mp_has() { local l; local IFS='|'; for l in $(_mp_labels "$1"); do [[ $l =~ $2 ]] && return 0; done; return 1; }
_mp_press() { local i=0 l; local IFS='|'; for l in $(_mp_labels "$1"); do [[ $l =~ $2 ]] && { dc "$1" "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done; return 1; }
owner() { field "$(dc "$1" "refinfo $2")" owner; }
hp() { field "$(dc "$1" "refinfo $2")" hp; }

gone() {
	need_session; local l; l=$(lobby); has_lobby || void "the host has no lobby: $(dc host steam | cut -c1-200)"
	rmark vm; dc vm "net leave" >/dev/null; wait_for 15 not_st vm joined || void "the VM did not leave"
	dc host "net stophost" >/dev/null; sleep 5
	[ "$(lobby)" != "$l" ] || void "the host still has its lobby"
	rmark vm; dc vm "steam join $l" >/dev/null
	_said() { logs vm "can.t be joined|cant_enter" || rhud vm | grep -q "can.t be joined"; }
	if wait_for 28 _said; then ok "the VM is told that the game can't be joined: $(rhud vm | cut -c1-160)"
	else bad "the VM is told nothing in 28 s: HUD '$(rhud vm | cut -c1-160)'"; fi
	say "the VM's log: $(rsince vm | grep -iE 'steam|lobby|session' | tail -5 | cut -c1-240)"
	not_st vm joined && ok "and it is in no session" || bad "the VM says joined"
	fin
}
relay() {
	local w l s
	for w in host vm; do
		dc "$w" "mpmenu close" >/dev/null; sleep 1; dc "$w" focus >/dev/null; dc "$w" "mpmenu panel" >/dev/null; sleep 1.5
		_mp_press "$w" '^Settings$' || void "no Settings in $w's menu: $(_mp_labels "$w")"
		_mp_press "$w" '^Game$' || void "no Game page in $w's settings: $(_mp_labels "$w")"
		_mp_has "$w" '^Force Steam relay' || void "no relay row in $w's Game page: $(_mp_labels "$w")"
		_mp_has "$w" '^Force Steam relay: On' || _mp_press "$w" '^Force Steam relay'
		_mp_has "$w" '^On$' && _mp_press "$w" '^On$'
		dc "$w" "mpmenu close" >/dev/null; dc "$w" "mpmenu panel" >/dev/null; sleep 1.2; _mp_press "$w" '^Settings$'; _mp_press "$w" '^Game$'
		_mp_has "$w" '^Force Steam relay: On' && ok "$w's switch is on" || void "$w's switch did not turn: $(_mp_labels "$w")"
		dc "$w" "mpmenu close" >/dev/null
	done
	if is_st vm joined; then dc vm "net leave" >/dev/null; wait_for 15 not_st vm joined; fi
	has_lobby && { dc host "net stophost" >/dev/null; sleep 5; }
	say "the host hosts: $(dc host 'net host')"; wait_for 40 has_lobby || void "the host has no lobby: $(dc host steam | cut -c1-200)"
	sleep 2; l=$(lobby); dc vm "steam join $l" >/dev/null
	wait_for 90 is_st vm joined && ok "the VM joined over Steam" || { bad "the VM did not join in 90 s: $(dc vm 'net status' | cut -c1-200)"; fin; }
	sleep 5
	for w in host vm; do s=$(dc "$w" steam); [ "$(field "$s" relayOnly)" = true ] && ok "$w: relayOnly=true" || bad "$w: relayOnly='$(field "$s" relayOnly)'"; done
	_seen() { dc "$1" 'net status' | grep -qE 'puppet=FF[0-9A-F]+'; }
	for w in host vm; do wait_for 60 _seen "$w" && ok "$w sees the other player" || bad "$w sees nobody"; done
	fin
}
talk() {
	need_session; local n=${TRADER:-000DC939} h i opened=0 was=0 now
	h=$(field "$(dc host 'net status')" id)
	for i in host vm; do dc "$i" "console $n.setrestrained 1" >/dev/null; on_end dc "$i" "console $n.setrestrained 0"; done
	dc host "console $n.moveto player" >/dev/null; sleep 6
	_hosts() { [ "$(owner host "$n")" = "$h" ] && [ "$(owner vm "$n")" = "$h" ]; }
	scene_live "the host's game runs the trader, and the VM's says so" 40 _hosts
	rwalk vm "$n" 90 0.5; _hosts || void "the trader changed hands before the E"
	rmark vm; rpress_e vm "$n"; [ -n "$ROLLOVER" ] || void "the crosshair was on nothing ($PRESS_DIST u; walk: $WALKED)"
	say "one E on '$ROLLOVER' at $PRESS_DIST u"
	for i in $(seq 1 24); do if menu_open vm DialogueMenu; then now=1; else now=0; fi; [ $now = 1 ] && [ $was = 0 ] && opened=$((opened + 1)); was=$now; sleep 0.5; done
	logs vm "our E on $n came while another player's game ran it" && ok "$(line vm "our E on $n came while")" || bad "the E was not played again: $(line vm "our E on $n|$n")"
	[ "$opened" = 1 ] && ok "the talk opened once" || bad "the talk opened $opened times in 12 s"
	i=$(rsince vm | grep -c "our E on $n came while"); [ "$i" -le 1 ] && ok "played again $i time(s)" || bad "played again $i times"
	for i in 1 2 3; do menu_open vm DialogueMenu || break; dc vm "dialogue reset" >/dev/null; sleep 2; done
	fin
}
# the trade (#1199: never ended; the window once): the VM talks to the trader with a real E and picks with the pad until the window opens
# words: the choices as the menu draws them, "<path> <text>" one a line
words() { rmark vm words; dc vm "gfx DialogueMenu root 6" >/dev/null; sleep 0.4; rsince vm words | tr -d "\r" | grep "gfx: " | grep "text=" | sed -E "s/.*gfx: ([^ ]+) .*text='(.*)' color=.*/\1 \2/" | grep -vE "^[^ ]+ *$"; }
trade() {
	need_session; local n=${TRADER:-000DC939} i k now=0 was=0 b=0 t0 end0 lost=0 w hit r x y
	if [ -n "${AT_SHOP:-}" ]; then dc vm "console player.moveto $n" >/dev/null; sleep 1; r=$(dc vm "refinfo $n"); read -r x y <<<"$(awk -v x="$(field "$r" x)" -v y="$(field "$r" y)" -v z="$(field "$r" rz)" 'BEGIN { t = z * 3.14159265 / 180; printf "%.0f %.0f", x + 110 * sin(t), y + 110 * cos(t) }')"; dc vm "console player.setpos x $x" >/dev/null; dc vm "console player.setpos y $y" >/dev/null; sleep 4; rmark vm; rpress_e vm "$n"; else
	for i in host vm; do dc "$i" "console $n.setrestrained 1" >/dev/null; on_end dc "$i" "console $n.setrestrained 0"; done
	dc vm "console $n.moveto player" >/dev/null; dc host "console $n.moveto player" >/dev/null; sleep 6; rwalk vm "$n" 90 0.5; rmark vm; rpress_e vm "$n"
	fi
	wait_for 12 menu_open vm DialogueMenu || void "no talk opened: crosshair '$ROLLOVER' $PRESS_DIST u"
	for k in ${CHOICES:-a b x a y x a a a x y b x b a}; do
		menu_open vm BarterMenu && break
		for i in 1 2 3 4 5 6 7 8; do dc vm "dialogue menu" | grep -q "buttonsShown=true" && break; menu_open vm BarterMenu && break; sleep 1; done
		menu_open vm BarterMenu && break
		menu_open vm DialogueMenu || { say "the talk ended before a trade: E again"; sleep 2; dc vm "pad unplug" >/dev/null; sleep 1; rpress_e vm "$n"; wait_for 10 menu_open vm DialogueMenu; continue; }
		w=$(words); echo "-- $k" >> "$REPRO_OUT/words.txt"; echo "$w" >> "$REPRO_OUT/words.txt"; hit=$(grep -iE "trad|barter|buy|wares|goods|shop|selling|for sale" <<<"$w" | head -1)
		case "${hit%% *}" in *Positive*) k=a ;; *Negative*) k=b ;; *Neutral*) k=x ;; *Question*) k=y ;; esac
		say "the choice $k${hit:+ ($hit)}: $(cut -d" " -f2- <<<"$w" | paste -sd"|" - | cut -c1-200)"; dc vm "pad button $k 120" >/dev/null; sleep 2.5
	done
	dc vm "pad unplug" >/dev/null
	end0=$(rsince vm | grep -c "Dialogue: ended a conversation"); wait_for 5 menu_open vm BarterMenu || void "no choice opened the Barter window: $(dc vm menus | cut -c1-160)"
	ok "the Barter window opened by the trader's own choice"
	t0=$SECONDS
	while [ $((SECONDS - t0)) -lt 65 ]; do if menu_open vm BarterMenu; then now=1; else now=0; lost=1; fi; [ $now = 1 ] && [ $was = 0 ] && b=$((b + 1)); was=$now; sleep 1; done
	[ $lost = 0 ] && ok "the Barter window stayed open for 65 s" || bad "the Barter window closed by itself within 65 s"
	[ "$b" = 1 ] && ok "it opened once" || bad "it opened $b times"
	rkey vm 0x09 80; sleep 2; menu_open vm BarterMenu && dc vm "menu BarterMenu hide" >/dev/null
	for i in $(seq 1 20); do menu_open vm BarterMenu && { bad "the Barter window opened again after it was closed"; break; }; sleep 0.5; done
	[ "$(rsince vm | grep -c 'Dialogue: ended a conversation')" = "$end0" ] && ok "the mod ended no conversation during the trade" || bad "$(line vm 'Dialogue: ended a conversation')"
	_quiet() { ! menu_open vm DialogueMenu; }
	wait_for 45 _quiet && say "the talk ended by itself" || say "the talk still waits for a choice 45 s after the trade (the rig makes none): $(dc vm dialogue | cut -c1-240)"
	for i in 1 2 3; do menu_open vm DialogueMenu || break; dc vm "dialogue reset" >/dev/null; sleep 2; done
	fin
}
raider() {
	need_session; local r=${RAIDER:-0007BCF4} h v i a b top t0
	h=$(field "$(dc host 'net status')" id); v=$(field "$(dc vm 'net status')" id)
	_hosts() { [ "$(owner host "$r")" = "$h" ] && [ "$(owner vm "$r")" = "$h" ]; }
	_vms() { [ "$(owner vm "$r")" = "$v" ]; }
	scene_live "the host's game runs the raider" 40 _hosts
	a=$(hp host "$r"); dc host "console $r.damageav health $(awk -v a="$a" 'BEGIN{printf "%d", a*0.6}')" >/dev/null; sleep 3
	b=$(hp vm "$r"); awk -v a="$a" -v b="$b" 'BEGIN{exit !(b>0 && b<a*0.6)}' || void "the VM's game does not have the raider hurt: host $a before, VM $b now"
	say "hurt: $a -> host $(hp host "$r"), VM $b; now the VM's player shoots him (real clicks)"
	rmark vm; dc vm focus >/dev/null
	for i in 1 2 3 4 5 6 7 8; do dc vm "aimat $r 300" >/dev/null; sleep 0.5; dc vm "click 60" >/dev/null; wait_for 2 _vms && break; done
	_vms || void "the VM's shots did not take the raider over (owner $(owner vm "$r"))"
	b=$(hp vm "$r"); top=$b; t0=$SECONDS; a="$b"
	while [ $((SECONDS - t0)) -lt 12 ]; do i=$(hp vm "$r"); a="$a $i"; top=$(awk -v x="$top" -v y="${i:-0}" 'BEGIN{print (y>x)?y:x}'); sleep 0.4; done
	say "health after the takeover: $a"
	awk -v b="$b" -v t="$top" 'BEGIN{exit !(b>0 && t<=b*1.03+2)}' && ok "his health did not climb ($b, highest $top)" || bad "his health climbed from $b to $top"
	logs vm "$r came to us mid-fight" && ok "$(line vm "$r came to us mid-fight")" || bad "no 'came to us mid-fight' line"
	logs vm "$r held its regen" && ok "$(line vm "$r held its regen")" || bad "no 'held its regen' line"
	fin
}
# vault: Austin's greeting inside Vault 81, where both games once began it and the friend sat in it with no way out. The players are put
# beside him by console (the vault's corridors are no straight walk); his quest is started if he says nothing, then intercom() judges it
vault() {
	front() { # <who> <u to the side>: that player 150 u in front of Austin, not on his spot (input needs him in sight), turned to him
		dc "$1" "console player.moveto $a" >/dev/null; sleep 1; local r x y z; r=$(dc "$1" "refinfo $a"); z=$(field "$r" rz)
		read -r x y <<<"$(awk -v x="$(field "$r" x)" -v y="$(field "$r" y)" -v z="$z" -v s="$2" 'BEGIN { t = z * 3.14159265 / 180; printf "%.0f %.0f", x + 150 * sin(t) + s * cos(t), y + 150 * cos(t) - s * sin(t) }')"
		dc "$1" "console player.setpos x $x" >/dev/null; dc "$1" "console player.setpos y $y" >/dev/null; dc "$1" "turnto $a 1000 aim" >/dev/null
	}
	need_session; local a=${AUSTIN:-000581B6} i
	_talks() { menu_open vm DialogueMenu || dc vm dialogue | grep -qE "inDialogue=true|menuOpen=true"; }
	front host 60; front vm 0
	if wait_for 25 _talks; then say "Austin greets the VM's player by himself"
	else
		say "no greeting in 25 s: his quest MS19 is started in both games by console"
		for i in host vm; do dc "$i" "console startquest MS19" >/dev/null; done; sleep 3
		front host 60; front vm 0; wait_for 25 _talks || say "still no greeting: $(dc vm dialogue | cut -c1-200)"
	fi
	say "Austin: host $(dc host "refinfo $a" | cut -c1-140); vm $(dc vm "refinfo $a" | cut -c1-140)"
	say "the VM's player stands $(dc vm "turnto $a 300 aim" | grep -oE "dist=[0-9.]+") from him; $(dc vm "dialogue menu" | cut -c1-200)"
	intercom
}
# shop: the trade with a keeper in her own shop (Alexis in Vault 81): a trader taken from their place opens no window
shop() { AT_SHOP=1; TRADER=${TRADER:-0002A81A}; trade; }
# stuck: the same greeting with the player on Austin's own spot: out of the player's sight, no answer can be given, and he repeats a line every 43 s.
# The mod must end it, and the player walks away free
stuck() {
	need_session; local a=${AUSTIN:-000581B6} i t0 d x p
	_talks() { menu_open vm DialogueMenu; }
	rmark vm; for i in host vm; do dc "$i" "console player.moveto $a" >/dev/null; sleep 3; done
	wait_for 25 _talks || void "no greeting: $(dc vm dialogue | cut -c1-200)"
	t0=$SECONDS; x=0; while [ $((SECONDS - t0)) -lt 130 ]; do d=$(dc vm dialogue); echo "$((SECONDS - t0)) $d" >> "$REPRO_OUT/stuck.txt"; grep -q "allowInput=true" <<<"$d" && x=$((x + 1)); logs vm "Dialogue: ended a conversation" && break; sleep 1; done
	[ $x -le 3 ] || void "the player could answer in $x reads: nobody was stuck"
	if logs vm "Dialogue: ended a conversation"; then ok "ended after $((SECONDS - t0)) s: $(line vm "Dialogue: ended a conversation" | cut -c1-500)"; else bad "not ended in 130 s: $(tail -1 "$REPRO_OUT/stuck.txt" | cut -c1-600)"; fi
	sleep 4; say "4 s later: $(dc vm dialogue | cut -c1-330)"; p=$(pos_of vm); dc vm focus >/dev/null; rkey vm 0x57 1500; sleep 1; x=$(dist_xy "$p" "$(pos_of vm)")
	is_int "$x" && [ "$x" -ge 60 ] && ok "the VM's player walks away ($x u)" || bad "the VM's player does not walk ($x u)"
	sleep 8; menu_open vm DialogueMenu && say "a conversation is open again: $(dc vm dialogue | cut -c1-300)" || ok "no conversation holds the player any more"
	fin
}
intercom() {
	need_session; local i d x held=0 longest=0 s=0 t0
	t0=$SECONDS
	while [ $((SECONDS - t0)) -lt 75 ]; do
		d=$(dc vm dialogue); x=$(dc vm controls | grep -oE 'movement=[a-z]+' | head -1)
		if menu_open vm DialogueMenu || [ "$x" = movement=off ] || grep -qE 'talking=true|open=true|menu=true' <<<"$d"; then
			held=1; [ $s = 0 ] && s=$SECONDS; [ $((SECONDS - s)) -gt $longest ] && longest=$((SECONDS - s))
		else s=0; fi
		echo "$((SECONDS - t0)) $x $d" >> "$REPRO_OUT/dialogue.txt"; sleep 1
	done
	say "the VM's player was in a conversation: $([ $held = 1 ] && echo "yes, $longest s at the longest" || echo no)"
	rsince vm | grep -E "Dialogue: (ended a conversation|our player is still held)" | cut -c1-700 | while IFS= read -r i; do say "$i"; done
	say "the last read: $(tail -1 "$REPRO_OUT/dialogue.txt" | cut -c1-500)"
	[ $held = 1 ] || void "no conversation held the VM's player at the entrance: nothing was tested"
	logs vm "our player is still held" && bad "the player stayed held: $(line vm 'our player is still held')"
	[ $s = 0 ] && ok "it is over" || { logs vm "ended a conversation" || say "still going on: its lines are in dialogue.txt"; }
	a=$(pos_of vm); dc vm focus >/dev/null; rkey vm 0x57 1500; sleep 1; x=$(dist_xy "$a" "$(pos_of vm)")
	for i in 1 4 8 12; do sleep 3; say "$i. read after the walk: $(dc vm dialogue | grep -oE "(dialogueMenu|inDialogue|allowInput|playerScene|stillFor|ended|open|playerDialogueActions|dialogueCamera)=[^ ]*" | tr "\n" " ")"; done
	is_int "$x" && [ "$x" -ge 60 ] && ok "the VM's player walks ($x u with W)" || bad "the VM's player does not walk ($x u with W): $(dc vm dialogue | cut -c1-300)"
	fin
}
mine() {
	local o; o=$(REPRO_OUT= PLAN_OUT="$PLAN_OUT" bash ./mine-warning.sh laid "${2:-host}" 2>&1); tail -12 <<<"$o"
	grep -q "its blast was set off in vm" <<<"$o" && { ok "the blast reached the VM: $(grep -oE "its blast was set off in [^;(]*" <<<"$o" | tail -1)"; fin; }
	grep -q "its blast was NOT set off" <<<"$o" && { bad "the blast was not set off in the VM's game"; fin; }
	void "no mine of the host's was set off: $(grep -E "REPRO|VOID" <<<"$o" | tail -1)"
}
hostends() {
	need_session; rmark vm; say "the host's game is ended, as a crash would"
	taskkill //F //IM Fallout4.exe >/dev/null 2>&1
	_left() { logs vm "has lost its host: left"; }
	wait_for 90 _left && ok "$(line vm 'has lost its host')" || bad "the VM's game did not leave the lobby in 90 s: $(rsince vm | grep -iE 'lobby|steam' | tail -4 | cut -c1-240)"
	dc vm status | grep -q 'ingame=true' && ok "the VM's game goes on" || bad "the VM's game is not in the game: $(dc vm status | cut -c1-160)"
	fin
}
case "$PART" in gone | relay | talk | trade | raider | intercom | vault | stuck | shop | mine | hostends) "$PART" ;; *) echo "usage: fixes-0351.sh gone|relay|talk|trade|raider|intercom|vault|stuck|shop|mine|hostends"; exit 2 ;; esac
