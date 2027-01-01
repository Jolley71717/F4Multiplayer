#!/bin/bash
# seat-proof.sh: our player in a chair that moves (see plans/seat-proof.plan). The host's game alone; nothing is saved.
. "$(dirname "${BASH_SOURCE[0]}")/../env.sh"; . "$(dirname "${BASH_SOURCE[0]}")/../rigops.sh"
bad=0
state() { dc host "seatproof state" | tr -d '\r'; }
wait_for() { local i s; for i in $(seq 1 "$2"); do s=$(state); [[ $s =~ $1 ]] && return 0; sleep 1; done; echo "look: not $1 after $2 s: $s"; return 1; }
sit() {
	dc host "seatproof sit"; sleep 2; dc host "seatproof sit"
	wait_for 'sit=3 ' 15 || { bad=1; return 1; }
	echo "look: seated: $(state)"
}
go() {   # <speed> <seconds> <turn> <way>
	sit || return
	dc host "seatproof go $1 $2 $3 $4"
	local i; for ((i = 0; i < $2; i += 2)); do sleep 2; echo "look: $4 $1: $(state)"; done
	sleep 3; echo "look: $4 $1 over: $(state)"
	dc host "seatproof up"; sleep 4; echo "look: $4 $1 up: $(state)"
	dc host "seatproof end"; dc host "console coc SanctuaryExt"; sleep 12
}
dc host "console tgm"   # it gets up high in the air
go 900 90 4 put      # most of a round, far out of the cells it began in
echo "look: last: $(state)"
exit $bad
