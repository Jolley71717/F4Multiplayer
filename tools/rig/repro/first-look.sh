#!/bin/bash
# first-look.sh <step>: a container at the host's settlement that the host's player has never opened, used by a friend.
#   listed  the host's game made the inventory of such containers and told the session of both, with nobody opening one
#   table   the friend opens a dresser with two things in it (0005DC4F: a rattle and a toy car), sees both, and takes the rattle:
#           it is out of the host's and the toy car isn't
#   box     the friend opens an empty mailbox (00086224) and puts ammo in: the host's holds it
# Up to 0.49.1 the host never listed them ("could not be listed 10 times in a row"), and the friend was shut out.
# Real: the friend's walk, look and key that opens each. By the dev channel: Sanctuary made the host's, the ammo, and the moves with the
# menu open (storage take/put, the call a menu makes). The host's side is read with `contents`, which makes no inventory itself.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 400
PART=${1:-}; BENCH=000250FE; TABLE=0005DC4F; BOX=00086224; RATTLE=00059A75; CAR=00059B1C; AMMO=0001F276
on_end dc vm "pad unplug"
holds() { dc "$1" "contents $2" | grep -qE " $3x$4( |$)"; }   # holds <who> <container> <item> <count>
lacks() { ! dc "$1" "contents $2" | grep -q "$3"; }
close_it() { local i; for i in 1 2 3; do menu_open vm ContainerMenu || return 0; rkey vm "$VK_TAB"; sleep 1.5; done; verdict VOID "the friend's menu stayed open"; }
open_it() { ropen vm "$1" || verdict VOID "the friend could not open $1: $OPEN_WHY"; sleep 2; }
need_session
case $PART in
listed)
	dc host "console $BENCH.cf \"WorkshopScript.SetOwnedByPlayer\" 1" >/dev/null; dc host 'rules set sharedStorage on' >/dev/null
	_told() { dc vm "storage rule $1" | grep -q "keeper=a friend's"; }; _shared() { _told $TABLE && _told $BOX; }
	_made() { [ "$(field "$(dc host storage)" firstLooks)" -gt 0 ] 2>/dev/null; }
	wait_for 40 _made || verdict YES "listed: the host's game made no inventory ($(dc host storage | grep -oE 'listed=[0-9]+ shorts=[0-9]+ listPutOff=[0-9]+( firstLooks=[0-9]+)?'))"
	sleep 25   # past the ten looks after which a container that can't be listed is logged
	say "the host: $(dc host storage | grep -oE 'listed=[0-9]+ shorts=[0-9]+ listPutOff=[0-9]+ firstLooks=[0-9]+')"
	for i in $TABLE $BOX; do say "$i: host '$(dc host "contents $i" | cut -c1-140)', the friend's rule '$(dc vm "storage rule $i" | cut -c1-140)'"; done
	_shared || verdict YES "listed: the friend's game isn't told of them"
	verdict NO "listed: made and told with nobody opening one" ;;
table)
	holds host $TABLE $RATTLE 1 && holds host $TABLE $CAR 1 || verdict YES "table: the host's doesn't hold the two things its base has: $(dc host "contents $TABLE" | cut -c1-160)"
	had=$(dc vm "count 00000014 $RATTLE" | grep -oE '[0-9]+$')
	open_it $TABLE
	say "open: the friend's shows $(dc vm "contents $TABLE" | cut -c1-160); HUD '$(rhud vm | cut -c1-120)'"
	holds vm $TABLE $RATTLE 1 && holds vm $TABLE $CAR 1 || verdict YES "table: the friend's view lacks something"
	dc vm "storage take $TABLE $RATTLE 1" >/dev/null; sleep 5; close_it; sleep 3
	say "after: host $(dc host "contents $TABLE" | cut -c1-160); the friend had '$had' rattles, has '$(dc vm "count 00000014 $RATTLE" | grep -oE '[0-9]+$')'"
	lacks host $TABLE $RATTLE && holds host $TABLE $CAR 1 || verdict YES "table: the host's wasn't changed by the friend's take, or by more than it"
	verdict NO "table: seen, one taken, and the host's holds the rest" ;;
box)
	dc vm "console player.additem $AMMO 7" >/dev/null; sleep 1
	open_it $BOX
	dc vm "storage put $BOX $AMMO 7" >/dev/null; sleep 5; close_it; sleep 3
	say "after: host $(dc host "contents $BOX" | cut -c1-160); HUD '$(rhud vm | cut -c1-120)'"
	holds host $BOX $AMMO 7 || verdict YES "box: what the friend put in isn't in the host's"
	verdict NO "box: the host's holds what the friend put in" ;;
*) verdict VOID "usage: first-look.sh listed|table|box" ;;
esac
