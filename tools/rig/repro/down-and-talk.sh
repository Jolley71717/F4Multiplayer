#!/bin/bash
# down-and-talk.sh <ramp|teleport|waiting|doctor|alone|refused|notices|treated>: one part of tools/rig/plans/down-and-talk.plan, both games in one
# session in Sanctuary. Exit 0: right, 1: wrong, 2: VOID (the scene was not reached).
#   ramp      the friend walks up a flight of stairs and goes down there: "You're down!" on their screen, the notice on the host's, the
#             camera over the feet while they look round (real mouse), and the host walks over and helps them up.
#   teleport  the friend holds the real teleport key once, far from the host, and arrives beside them.
#   waiting   the host's Multiplayer menu is open and untouched while a bot (RIG_BOT) joins by 127.0.0.1: the count shows by itself on
#             the main page and on Host controls, and Let in lets that one in.
#   doctor    set-up: a settler of the host's as the beacon's recruit is made, given a first aid station.
#   refused   the friend talks to that doctor (a real E); the host's press on the same doctor is refused, with the name.
#   notices   the host's screen still shows messages (their own player list) after that refusal, but for the game's idle camera.
#   alone     the friend opens a talk with that doctor and answers it with the pad alone, nobody else in it.
#   treated   after the refusal the friend picks "Cure me" and "Cure Health" in that talk: caps paid, health back, the talk over.
# Said as set-up: the stairs (console PlaceAtMe, in the friend's game alone), the down (console damageav), caps and wounds (console), the
# station (wsreport place, wsfinish), the job (the workshop's own AssignActorToObjectPUBLIC), the time of day, and where the host
# stands before the teleport (console coc). The bot's session password is read from the host's settings file and never shown.
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/down-and-talk-$1}}
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 600
PART=$1; BENCH=000250FE; STAIRS=000E0BB1; STATION=0018AF95; CLINIC=0010C047; CAPS=0000000F; HEALTH=000002D4
STATE=${PLAN_OUT:-$REPRO_OUT}/down-and-talk.state; touch "$STATE"
put() { echo "$*" >> "$STATE"; }
get() { sed -n "s/^$1 //p" "$STATE" | tail -1; }
WRONG=0
ok() { if [ "$2" = yes ]; then say "ok: $1"; else say "WRONG: $1 ($2)"; WRONG=1; fi; }
end() { for g in host vm; do rkeep "$g" "$PART"; done; _repro_finish; say "$PART: $([ $WRONG = 0 ] && echo RIGHT || echo WRONG)"; exit $WRONG; }
void() { for g in host vm; do rkeep "$g" "$PART"; done; verdict VOID "$1"; }
saw() { rsince "$1" "$2" | grep -qE "$3"; }
whole() { echo "${1%.*}"; }
need_session

ramp() {
	local p x y z z2 side i stand hud_vm="" hud_host="" h t0 hostread
	down() { [ "$(field "$(dc vm rules)" down)" = "$1" ]; }
	[ "$(field "$(dc vm rules)" revive)" = true ] || void "downed mode is off in the session's rules"
	dc vm 'god off' | grep -q 'god=true' && dc vm 'god off' >/dev/null
	rwalk host -79750 89150 100; rwalk vm -79900 89950 100
	p=$(dc vm pos); x=$(whole "$(field "$p" x)"); y=$(whole "$(field "$p" y)"); z=$(whole "$(field "$p" z)")
	is_int "$x" && is_int "$y" && is_int "$z" || void "the friend's place is not known"
	stand=$(dc vm "wsreport place $STAIRS $BENCH quiet" | grep -oE 'placed [0-9A-F]{8}' | cut -d' ' -f2)
	[ -n "$stand" ] || void "no stairs"
	on_end dc vm "console $stand.disable"
	dc vm "setpos $stand $((x + 200)) $y $z" >/dev/null; dc vm "console $stand.setangle z 0" >/dev/null; sleep 3
	say "set-up: stairs $stand at $((x + 200)) $y $z, in the friend's game alone"
	# the low end is on one side: walked up from the west, else from the east
	for side in west east; do
		if [ $side = west ]; then rwalk vm $((x + 100)) "$y" 40; rwalk vm $((x + 330)) "$y" 40
		else rwalk vm $((x + 250)) $((y + 250)) 60; rwalk vm $((x + 560)) "$y" 60; rwalk vm $((x + 320)) "$y" 40; fi
		p=$(dc vm pos); z2=$(whole "$(field "$p" z)"); say "from the $side: $WALKED, height $((z2 - z)) over the ground"
		[ $((z2 - z)) -gt 30 ] && break
	done
	[ $((z2 - z)) -gt 30 ] || void "the friend is not on the stairs"
	rmark vm down; rmark host down
	say "the host before it: $(dc host 'net status' | grep -oE 'hud: .*hold=[a-z ]+' | cut -c1-160), messages: $(rhud host)"
	# the host is read for 14 s from before the down on, beside the friend: our queue's state and the HUD's own list each time
	{ t0=$SECONDS; while [ $((SECONDS - t0)) -lt 14 ]; do echo "$(date +%T.%N | cut -c1-12) $(dc host 'net status' | grep -oE 'hud: .*hold=[a-z ]+' | cut -c1-160) | messages: $(rhud host)"; done > "$REPRO_OUT/host-notices.txt"; } &
	hostread=$!
	dc vm 'console player.damageav health 10000' >/dev/null
	wait_for 8 down true || void "the friend did not go down"
	for i in 1 2 3 4 5 6; do
		h=$(rhud vm); [[ $h == *"You're down"* ]] && hud_vm=$h; [ $i = 1 ] && say "the friend's messages: $h"
		dc vm focus >/dev/null; dc vm "mouse 250 $((i % 2 ? 40 : -40))" >/dev/null; sleep 0.5
	done
	for i in 1 2 3; do dc vm "mouse 300 0" >/dev/null; sleep 0.4; [ -z "$RIG_SHOT" ] || $RIG_SHOT "$(cygpath -w "$REPRO_OUT/down-$i.png")" >/dev/null 2>&1; done   # RIG_SHOT: a command that takes a picture of the friend's screen
	wait $hostread; grep -q 'is down!' "$REPRO_OUT/host-notices.txt" && hud_host=yes
	while read -r h; do say "the host: $h"; done < "$REPRO_OUT/host-notices.txt"
	ok "\"You're down!\" showed to the friend" "$([ -n "$hud_vm" ] && echo yes || echo no)"
	ok "the host was told that the friend is down" "$([ -n "$hud_host" ] && echo yes || echo no)"
	ok "the friend can look round while down" "$(saw vm down 'Downed: looking around while down' && echo yes || echo no)"
	say "$(rsince vm down | grep -E 'the camera circles over' | cut -c1-260 | paste -sd'|' -)"
	# which of the two it is depends on how the body came to lie
	ok "the camera circles over the feet when the stairs are over the torso, else over the torso" "$(saw vm down 'circles over the (feet .*something between true|torso .*something between false)' && echo yes || echo no)"
	down true || void "the friend was up before the host came"
	p=$(dc host "refinfo $(dc host 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2)")
	rwalk host "$(whole "$(field "$p" x)")" "$(whole "$(field "$p" y)")" 200; say "the host walks over: $WALKED"
	wait_for 25 down false; ok "helped up" "$(saw vm down 'Downed: helped up by player' && echo yes || echo no)"
	sleep 4; h=$(rhud vm)
	ok "no \"You're down!\" is left on the friend's screen" "$([[ $h == *"You're down"* ]] && echo no || echo yes)"
	ok "the game's own line was left out" "$(saw vm down "the game's own line for a down is left out" && echo yes || echo no)"
	say "$(rsince vm down | grep "notices are over" | tail -1 | cut -c1-200)"
	dc vm 'god on' >/dev/null; end
}

teleport() {
	local a b n
	in_talk vm && { say "the last part's talk is still open: ended by the dev channel"; dc vm 'dialogue reset' >/dev/null; sleep 3; }
	dc vm 'pad unplug' >/dev/null
	dc host "console coc RedRocketExt" >/dev/null; sleep 4; wait_ingame host 60 || void "the host's game is not back"
	sleep 6; say "set-up: the host in $(field "$(dc host status)" cell), the friend in Sanctuary"
	rmark vm go; rkey vm 0x76 1200; say "the friend holds the teleport key: $KEY_SAID"
	_there() { saw vm go 'Party: (teleported to|arrived beside) player'; }
	wait_for 60 _there; wait_ingame vm 60; sleep 5
	n=$(rsince vm go | grep -cE 'Party: (teleported to|arrived beside) player')
	say "$(rsince vm go | grep -E 'Party: .*(teleport|arrived|landed)' | cut -c1-200 | paste -sd'|' -)"
	a=$(dc host pos); b=$(dc vm pos)
	ok "arrived, once" "$([ "$n" = 1 ] && echo yes || echo "$n lines")"
	n=$(dist_xy "$(field "$a" x) $(field "$a" y)" "$(field "$b" x) $(field "$b" y)")
	ok "beside the host" "$([ -n "$n" ] && [ "$n" -lt 600 ] && echo yes || echo "$n units away")"
	ok "the rescue saw nobody out of the world" "$(saw vm go 'Out of the world' && echo no || echo yes)"
	end
}

labels() { dc host mpmenu | sed -nE "s/.*buttons='(.*)' body='.*/\1/p"; }
press() {   # press <label regex>: the button with that label, waited for up to 8 s
	local i t l IFS
	for t in 1 2 3 4 5 6 7 8; do
		i=0; IFS='|'; for l in $(labels); do [[ $l =~ $1 ]] && { dc host "mpmenu press $i" >/dev/null; sleep 1.2; return 0; }; i=$((i + 1)); done
		unset IFS; sleep 1
	done
	return 1
}
waiting() {
	local st pos hash port pw bot log=$REPRO_OUT/bot.log ini="$HOST_GAME/Data/F4SE/Plugins/F4Multiplayer.ini"
	[ -f "$ini" ] || void "no settings file of the host"
	[ -f "$RIG_BOT" ] || void "no bot (RIG_BOT)"
	hash=$(field "$(dc host 'net status')" hash); st=$(dc host status); pos=$(dc host pos)
	port=$(tr -d '\r' < "$ini" | sed -nE 's/^iPort[[:blank:]]*=[[:blank:]]*([0-9]+).*/\1/p' | head -1)
	pw=$(tr -d '\r' < "$ini" | sed -nE 's/^sPassword[[:blank:]]*=[[:blank:]]*([^[:blank:]]*).*/\1/p' | head -1)
	bot_join() {   # bot_join <name>
		"$RIG_BOT" --server "127.0.0.1:${port:-7779}" --name "$1" ${pw:+--password "$pw"} --content-hash "$hash" --identity "$(printf 'rigbot-%s' "$1" | sha256sum | cut -c1-16)" --seconds 240 \
			--cell 0 --worldspace "$(field "$st" worldspace)" --x "$(field "$pos" x)" --y "$(field "$pos" y)" --z "$(field "$pos" z)" --radius 60 > "$log" 2>&1 &
		bot=$!; on_end kill "$bot"
	}
	_count() { rgfx_text host F4MPMenu root 8 '' | grep -qE "^true Waiting to join: $1$"; }   # as the page draws it, its rows and what stands beside them
	dc host "mpmenu close" >/dev/null; sleep 1; dc host focus >/dev/null; dc host "mpmenu open" >/dev/null; sleep 2
	menu_open host F4MPMenu || void "the host's Multiplayer menu did not open"
	on_end dc host "mpmenu close"
	ok "the main page shows nobody waiting" "$(_count 1 && echo no || echo yes)"
	bot_join Rig
	wait_for 20 _count 1; ok "the open main page shows \"Waiting to join: 1\", nothing pressed" "$(_count 1 && echo yes || echo no)"
	say "the main page: $(labels | cut -c1-200)"
	press 'Host controls' || void "no Host controls"
	ok "Host controls shows it too" "$(_count 1 && echo yes || echo no)"
	kill "$bot"; wait "$bot" 2>/dev/null
	wait_for 40 _count 0; ok "gone again when they leave, nothing pressed" "$(_count 0 && echo yes || echo no)"
	bot_join Rig
	wait_for 20 _count 1; ok "Host controls shows the next one by itself" "$(_count 1 && echo yes || echo no)"
	press '^Waiting to join: 1$' && press '^Rig$' && press '^Let Rig in$' || say "the menu: $(labels | cut -c1-200)"
	_in() { grep -q '^welcomed as player ' "$log"; }
	wait_for 20 _in; ok "Let in lets that one in" "$(_in && echo yes || echo no)"
	kill "$bot"; wait "$bot" 2>/dev/null; dc host "mpmenu close" >/dev/null; sleep 3
	end
}

# the settlers of the host's own, and the friend's copy of one
people() { dc host "wsres people $BENCH" | tr ';' '\n' | grep -oE '^ ?FF[0-9A-F]{6}' | tr -d ' ' | sort; }
copy_of() { rlog vm | grep -oE "Spawns: placed FF[0-9A-F]{6} .*as our copy of player [0-9]+.s $1" | tail -1 | grep -oE 'FF[0-9A-F]{6}' | head -1; }
doctor() {
	local was new made p x y z copy
	for g in host vm; do dc $g 'god on' >/dev/null; done
	dc host "console set gamehour to 10" >/dev/null   # a doctor works from 8 to 20
	dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; sleep 3
	rwalk host -79750 89150 100; rwalk vm -79600 89350 100
	was=$(people); dc host "console cqf WorkshopParent \"WorkshopParentScript.CreateActor\" $BENCH" >/dev/null
	_new() { new=$(comm -13 <(echo "$was") <(people) | head -1); [ -n "$new" ]; }
	wait_for 40 _new || void "no settler came"
	p=$(dc host pos); x=$(whole "$(field "$p" x)"); y=$(whole "$(field "$p" y)"); z=$(whole "$(field "$p" z)")
	made=$(dc host "wsreport place $STATION $BENCH quiet" | grep -oE 'placed [0-9A-F]{8}' | cut -d' ' -f2); [ -n "$made" ] || void "no station"
	dc host "setpos $made $x $((y + 250)) $z" >/dev/null; sleep 3
	_done() { dc host "wsfinish $made $BENCH" | grep -q '^finished'; }
	wait_for 15 _done || void "the station was not finished"
	dc host "console $new.moveto player" >/dev/null; sleep 3
	dc host "console cqf WorkshopParent \"WorkshopParentScript.AssignActorToObjectPUBLIC\" $new $made" >/dev/null
	_clinic() { dc host "infaction $new $CLINIC" | grep -q ': true$'; }
	wait_for 40 _clinic || void "the settler is no doctor: $(dc host "wsinfo $made" | cut -c1-200)"
	_copied() { copy=$(copy_of "$new"); [ -n "$copy" ] && dc vm "refinfo $copy" | grep -q ' 3d=true'; }
	wait_for 40 _copied || void "the friend has no copy of the doctor"
	put doctor "$new"; put copy "$copy"
	say "set-up: the host's settler $new has the first aid station $made; the friend's copy is $copy, a doctor there: $(dc vm "infaction $copy $CLINIC" | cut -c1-100)"
	dc host "console $new.setrestrained 1" >/dev/null; sleep 2
	end
}

in_talk() { menu_open "$1" DialogueMenu; }
start_talk() {   # start_talk <who> <ref>: walks up and presses E, up to three times
	local i
	rwalk "$1" "$2" 130; say "$1 walks to the doctor: $WALKED"
	for i in 1 2 3; do rpress_e "$1" "$2"; say "$1 presses on '$ROLLOVER' at $PRESS_DIST"; wait_for "${3:-8}" in_talk "$1" && return 0; done
	return 1
}
# the answers the friend's wheel shows now, "<Positive|Negative|Neutral|Question> <text>" one a line
wheel() { dc vm "gfx DialogueMenu root.Menu_mc.FadeHolder_mc 5" >/dev/null; rlog vm 150 | grep -oE "FadeHolder_mc\.(Positive|Negative|Neutral|Question)\.Holder\.Button_mc\.textField_tf .*text='[^']*" | sed -E "s/FadeHolder_mc\.([A-Za-z]+)\..*text='/\1 /" | tail -4; }
state() { echo "$(dc vm dialogue | cut -c1-330) | $(dc vm 'dialogue menu' | cut -c1-260) | $(dc vm 'pad status' | cut -c1-330)"; }
# answer <regex>: the friend picks that answer as a player does, with the pad, else with the keyboard's arrow. 0 when the talk went on
answer() {
	local i w one b k now
	_asks() { dc vm dialogue | grep -q 'allowInput=true' && dc vm 'dialogue menu' | grep -q 'buttonsShown=true'; }
	for i in 1 2 3 4; do
		wait_for 15 _asks || { say "no answer is asked for: $(state)"; c=$(get copy); dc vm "turnto $c 250 3" >/dev/null; continue; }
		w=$(wheel); one=$(grep -iE "^[A-Za-z]+ ($1)$" <<<"$w" | head -1)
		[ -n "$one" ] || { say "'$1' is not among: $(paste -sd'|' - <<<"$w")"; sleep 1.5; continue; }
		case $one in Positive*) b=a; k=$VK_DOWN ;; Negative*) b=b; k=$VK_RIGHT ;; Neutral*) b=x; k=$VK_LEFT ;; *) b=y; k=$VK_UP ;; esac
		if [ $i -le 2 ] || [ -n "$PAD_ONLY" ]; then
			dc vm 'pad stick l 0 0 300' >/dev/null; sleep 1.5   # the press a pad starts with is lost
			dc vm "pad button $b 120" >/dev/null; now="the pad's $b"
		else dc vm 'pad unplug' >/dev/null; sleep 1.5; rkey vm "$k" 100; now="the keyboard's arrow ($KEY_SAID)"; fi
		sleep 2
		if ! in_talk vm || ! _asks || [ "$(wheel)" != "$w" ]; then say "the friend answers '${one#* }' of $(paste -sd'|' - <<<"$w") with $now"; return 0; fi
		say "not taken, $now on '${one#* }': $(state)"
	done
	return 1
}
talk_over() { dc vm dialogue | grep -q 'dialogueMenu=false.*playerScene=00000000'; }
# the friend talks to the doctor with nobody else near, and leaves the talk by its own answer
alone() {
	local c i; c=$(get copy); [ -n "$c" ] || void "no doctor was made"
	dc vm "god off" | grep -q 'god=true' && dc vm 'god off' >/dev/null
	dc vm "console player.damageav health 40" >/dev/null; sleep 1
	# as a player with a controller: the talk is opened and answered with the pad alone
	rwalk vm "$c" 130; dc vm 'pad stick l 0 0 300' >/dev/null; sleep 1.5
	for i in 1 2 3 4; do
		dc vm "turnto $c 250 aim" >/dev/null; sleep 0.9; say "the friend's crosshair names '$(rrollover vm)'; the pad's A"
		dc vm 'pad button a 150' >/dev/null; wait_for 6 in_talk vm && break
	done
	in_talk vm || void "the pad's A did not open the talk"
	ok "a talk opened with the pad: 'Cure me' is taken with the pad's A" "$(PAD_ONLY=1 answer 'cure me' >&2 && echo yes || echo no)"
	ok "a talk opened with the pad: the next answer is taken with the pad's B" "$(PAD_ONLY=1 answer 'never mind|nothing|not interested' >&2 && echo yes || echo no)"
	wait_for 30 talk_over; ok "that talk ended" "$(talk_over && echo yes || echo no)"
	dc vm 'pad unplug' >/dev/null; sleep 2
	end
}
refused() {
	local d c hud="" h
	d=$(get doctor); c=$(get copy); [ -n "$c" ] || void "no doctor was made"
	dc vm "god off" | grep -q 'god=true' && dc vm 'god off' >/dev/null
	dc vm "console player.additem $CAPS 500" >/dev/null; sleep 1
	put health "$(dc vm "av 00000014 $HEALTH")"; put caps "$(dc vm "count 00000014 $CAPS")"
	rmark vm talk; rmark host talk
	start_talk vm "$c" || void "the friend's talk did not open"
	ok "a message shows on the host's screen before their press" "$(shows host && echo yes || echo no)"; sleep 6; say "the friend talks: $(field "$(dc vm 'net status')" talkingTo)"
	rwalk host "$d" 130; say "the host walks to the doctor: $WALKED"
	rpress_e host "$d"; say "the host presses on '$ROLLOVER' at $PRESS_DIST"
	for h in 1 2 3 4 5 6; do h=$(rhud host); [[ $h == *"is talking to"* ]] && { hud=$h; break; }; sleep 0.4; done
	sleep 3
	ok "the host is told who talks to them" "$([ -n "$hud" ] && echo yes || echo no)"
	say "the host's log: $(rsince host talk | grep -E 'NpcSync: (not )?talking to' | tail -1 | cut -c1-200)"
	ok "the host's press is refused" "$(saw host talk "NpcSync: not talking to $d" && echo yes || echo no)"
	ok "no talk is open for the host" "$(in_talk host && echo no || echo yes)"
	ok "the friend's talk goes on" "$(in_talk vm && echo yes || echo no)"
	end
}
shows() {   # shows <who>: that player's own list (what the player list key does) shows on their screen
	local i h; dc "$1" "party list" >/dev/null
	for i in 1 2 3 4; do h=$(rhud "$1"); [ -n "$h" ] && return 0; done
	return 1
}
camera() { field "$(dc "$1" controls)" camera; }   # 1: the game's idle camera, which hides the HUD (two minutes without input)
nudge() { dc "$1" 'pad stick r 0.2 0 100' >/dev/null; sleep 1; dc "$1" 'pad unplug' >/dev/null; sleep 1.5; }
notices() {
	local t0 cam got odd=0 idle=0 hud
	say "the host, left alone since the refusal: camera $(camera host), a message shows: $(shows host && echo yes || echo no)"
	nudge host; cam=$(camera host); ok "the view moved a little (camera $cam): a message shows on the host's screen after the refused talk" "$(shows host && echo yes || echo no)"
	t0=$SECONDS
	while [ $((SECONDS - t0)) -lt 150 ]; do
		cam=$(camera host); hud=$(dc host 'net status' | grep -oE 'hud: .*hold=[a-z ]+' | cut -c1-120); got=$(shows host && echo yes || echo no)
		[ "$cam" = "$(camera host)" ] || continue
		say "$((SECONDS - t0)) s without input: camera $cam, a message shows: $got ($hud)"
		if [ "$cam" = 1 ]; then idle=$((idle + 1)); [ "$got" = no ] || odd=$((odd + 1)); else [ "$got" = yes ] || odd=$((odd + 1)); fi
		[ $idle -ge 2 ] && break; sleep 8
	done
	ok "messages are missing in the game's idle camera and only there" "$([ $odd = 0 ] && [ $idle -ge 1 ] && echo yes || echo "$odd odd, $idle idle")"
	nudge host; ok "and show again after a little move of the view" "$(shows host && echo yes || echo no)"
	end
}
treated() {
	local i was now caps paid
	was=$(get health); caps=$(get caps)
	ok "the answer 'Cure me' is taken after the other player was refused" "$(answer 'cure me' >&2 && echo yes || echo no)"
	ok "the answer 'Cure health' is taken" "$(answer 'cure health.*' >&2 && echo yes || echo no)"
	_paid() { paid=$(dc vm "count 00000014 $CAPS"); [ "$paid" != "$caps" ]; }
	wait_for 30 _paid; ok "the caps were paid" "$(_paid && echo yes || echo no)"
	_healed() { now=$(dc vm "av 00000014 $HEALTH"); awk -v a="$was" -v b="$now" 'BEGIN { exit !(b > a + 20) }'; }
	wait_for 25 _healed; ok "healed: health $was, then $now; caps $caps, then $paid" "$(_healed && echo yes || echo no)"
	# asked whether there is more: the answer on the right, no
	for i in $(seq 20); do
		now=$(dc vm dialogue); [[ $now == *dialogueMenu=false* && $now == *playerScene=00000000* ]] && break
		[[ $now == *allowInput=true* ]] && { dc vm "pad button b 120" >/dev/null; say "the friend answers no to more"; sleep 2; }; sleep 1
	done
	ok "the talk ended" "$(talk_over && echo yes || echo no)"
	end
}
case "$PART" in ramp | teleport | waiting | doctor | alone | refused | notices | treated) "$PART" ;; *) echo "down-and-talk.sh ramp|teleport|waiting|doctor|alone|refused|notices|treated"; exit 2 ;; esac
