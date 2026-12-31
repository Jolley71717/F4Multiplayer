#!/bin/bash
# down-and-talk.sh <ramp|teleport|waiting|doctor|refused|treated>: one part of tools/rig/plans/down-and-talk.plan, both games in one
# session in Sanctuary. Exit 0: right, 1: wrong, 2: VOID (the scene was not reached).
#   ramp      the friend walks up a flight of stairs and goes down there: "You're down!" on their screen, the notice on the host's, the
#             camera over the feet while they look round (real mouse), and the host walks over and helps them up.
#   teleport  the friend holds the real teleport key once, far from the host, and arrives beside them.
#   waiting   the host's Multiplayer menu is open and untouched while a bot (RIG_BOT) joins by 127.0.0.1: the count shows by itself on
#             the main page and on Host controls, and Let in lets that one in.
#   doctor    set-up: a settler of the host's as the beacon's recruit is made, given a first aid station.
#   refused   the friend talks to that doctor (a real E); the host's press on the same doctor is refused, with the name.
#   treated   in that talk the friend picks the answer about their wounds: health back, caps paid, the closing scene not stopped.
# Said as set-up: the stairs (console PlaceAtMe, in the friend's game alone), the down (console damageav), caps and wounds (console), the
# station (wsreport place, wsfinish), the job (the workshop's own AssignActorToObjectPUBLIC), the time of day, and where the host
# stands before the teleport (console coc). The bot's session password is read from the host's settings file and never shown.
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/down-and-talk-$1}}
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 600
PART=$1; BENCH=000250FE; STAIRS=000E0BB1; STATION=0018AF95; CLINIC=0010C047; CAPS=0000000F; HEALTH=000002D4; CLOSING=0005FD41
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
	local p x y z z2 side i stand hud_vm="" hud_host="" h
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
	PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh start 60 >/dev/null
	dc vm 'console player.damageav health 10000' >/dev/null
	wait_for 8 down true || void "the friend did not go down"
	for i in 1 2 3 4 5 6; do
		h=$(rhud vm); [[ $h == *"You're down"* ]] && hud_vm=$h; [ $i = 1 ] && say "the friend's messages: $h"
		h=$(rhud host); [[ $h == *"is down!"* ]] && hud_host=yes
		dc vm focus >/dev/null; dc vm "mouse 250 $((i % 2 ? 40 : -40))" >/dev/null; sleep 0.5
	done
	for i in 1 2 3; do dc vm "mouse 300 0" >/dev/null; sleep 0.4; done
	ok "\"You're down!\" showed to the friend" "$([ -n "$hud_vm" ] && echo yes || echo no)"
	ok "the host was told that the friend is down" "$([ -n "$hud_host" ] && echo yes || echo no)"
	ok "the friend can look round while down" "$(saw vm down 'Downed: looking around while down' && echo yes || echo no)"
	say "$(rsince vm down | grep -E 'the camera circles over' | cut -c1-260 | paste -sd'|' -)"
	ok "the camera circles over the feet, the stairs being over the torso" "$(saw vm down 'circles over the feet .*something between true' && echo yes || echo no)"
	down true || void "the friend was up before the host came"
	p=$(dc host "refinfo $(dc host 'net status' | grep -oE 'puppet=FF[0-9A-F]+' | head -1 | cut -d= -f2)")
	rwalk host "$(whole "$(field "$p" x)")" "$(whole "$(field "$p" y)")" 200; say "the host walks over: $WALKED"
	wait_for 25 down false; ok "helped up" "$(saw vm down 'Downed: helped up by player' && echo yes || echo no)"
	sleep 4; h=$(rhud vm)
	ok "no \"You're down!\" is left on the friend's screen" "$([[ $h == *"You're down"* ]] && echo no || echo yes)"
	ok "the game's own line was left out" "$(saw vm down "the game's own line for a down is left out" && echo yes || echo no)"
	say "$(rsince vm down | grep "notices are over" | tail -1 | cut -c1-200)"
	PLAN_OUT=$REPRO_OUT bash ./vm-burst.sh fetch ramp | tail -2 | while read -r l; do say "$l"; done
	dc vm 'god on' >/dev/null; end
}

teleport() {
	local a b n
	dc host "console coc RedRocketExt" >/dev/null; sleep 4; wait_ingame host 60 || void "the host's game is not back"
	sleep 6; say "set-up: the host in $(field "$(dc host status)" cell), the friend in Sanctuary"
	rmark vm go; rkey vm 0x4C 1200; say "the friend holds the teleport key: $KEY_SAID"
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
	local st pos hash port pw bot log=$REPRO_OUT/bot.log ini="$HOST_PLUGINS/F4Multiplayer.ini"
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
refused() {
	local d c hud="" h
	d=$(get doctor); c=$(get copy); [ -n "$c" ] || void "no doctor was made"
	dc vm "god off" | grep -q 'god=true' && dc vm 'god off' >/dev/null
	dc vm "console player.additem $CAPS 500" >/dev/null; dc vm "console player.damageav health 40" >/dev/null; sleep 1
	put health "$(dc vm "av 00000014 $HEALTH")"; put caps "$(dc vm "count 00000014 $CAPS")"
	rmark vm talk; rmark host talk
	start_talk vm "$c" || void "the friend's talk did not open"
	sleep 2; say "the friend talks: $(field "$(dc vm 'net status')" talkingTo)"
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
treated() {
	local c i was now caps paid
	c=$(get copy); [ -n "$c" ] || void "no doctor was made"
	in_talk vm || start_talk vm "$c" || void "the friend's talk did not open"
	rmark vm treat; rmark host treat; was=$(get health); caps=$(get caps)
	_treated() { [ "$(dc vm "count 00000014 $CAPS")" != "$caps" ]; }
	for i in $(seq 1 25); do   # the answer about the wounds is the lower one, the pad's A
		_treated && break
		dc vm 'dialogue menu' | grep -q 'buttonsShown=true' && { dc vm 'pad button a 100' >/dev/null; say "the friend picks the lower answer"; }
		sleep 1.5
	done
	_treated || void "no treatment began (health $was, caps $caps)"
	say "paid; the doctor's scene is on: $(dc vm dialogue | grep -oE 'playerScene=[0-9A-F]+')"
	sleep 14; now=$(dc vm "av 00000014 $HEALTH"); paid=$(dc vm "count 00000014 $CAPS")
	say "health: $was, then $now; caps: $caps, then $paid"
	ok "healed" "$(awk -v a="$was" -v b="$now" 'BEGIN { print (b > a + 20) ? "yes" : "no" }')"
	ok "scene $CLOSING was not stopped" "$(saw vm treat "stopping scene $CLOSING" && echo no || echo yes)"
	for i in $(seq 1 12); do   # "we're done" is the answer on the right
		in_talk vm || break; dc vm 'dialogue menu' | grep -q 'buttonsShown=true' && dc vm 'pad button b 100' >/dev/null; sleep 1.5
	done
	ok "the talk ends" "$(in_talk vm && echo no || echo yes)"
	ok "the host did not get the scene" "$(saw host treat "scene $CLOSING" && echo no || echo yes)"
	dc vm 'pad unplug' >/dev/null; dc host "console $(get doctor).setrestrained 0" >/dev/null
	end
}
case "$PART" in ramp | teleport | waiting | doctor | refused | treated) "$PART" ;; *) echo "down-and-talk.sh ramp|teleport|waiting|doctor|refused|treated"; exit 2 ;; esac
