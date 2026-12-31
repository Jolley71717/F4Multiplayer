#!/bin/bash
# quest.sh: what a story quest's plan needs beside walking and talking (runplan.sh sources it): whether both games stand at the
# same place in a quest, for the `agree` step, and which enemy to fight next, for the `fight` step. Text in, text out: no game here.

# quest_stages <dev stages reply> [except]: its done stages, one a line, without those in the comma list `except`
quest_stages() { sed -nE 's/.* done\([0-9]+\)=([0-9,]+|none).*/\1/p' <<<"$1" | tr ',' '\n' | grep -vx none | grep -vxF -e "${2//,/$'\n'}" | sort -n; }
# quest_objectives <dev objectives reply>: "<index> <state>" of each, one a line
quest_objectives() { tr ';' '\n' <<<"$1" | sed -nE 's/^ ?([0-9]+) state=([0-9]+) .*/\1 \2/p' | sort -n; }
# quest_differs <host stages> <vm stages> <host objectives> <vm objectives> [except]: what the two games don't agree on, in a line.
# Nothing, exit 0: they agree. Exit 2: a reply can't be read, so nothing is known
quest_differs() {
	local out="" h v x
	[[ $1 == *" done("* && $2 == *" done("* && $3 == stage=* && $4 == stage=* ]] || { echo "a reply can't be read: ${1:0:80} | ${2:0:80} | ${3:0:80} | ${4:0:80}"; return 2; }
	h=$(quest_stages "$1" "$5"); v=$(quest_stages "$2" "$5")
	x=$(comm -23 <(sort <<<"$h") <(sort <<<"$v") | sort -n | paste -sd,); [ -n "$x" ] && out+="; stages only the host has: $x"
	x=$(comm -13 <(sort <<<"$h") <(sort <<<"$v") | sort -n | paste -sd,); [ -n "$x" ] && out+="; stages only the friend has: $x"
	h=$(quest_objectives "$3"); v=$(quest_objectives "$4")
	x=$(comm -23 <(sort <<<"$h") <(sort <<<"$v") | sort -n | paste -sd,); [ -n "$x" ] && out+="; objectives (number state) in the host's game: $x"
	x=$(comm -13 <(sort <<<"$h") <(sort <<<"$v") | sort -n | paste -sd,); [ -n "$x" ] && out+="; in the friend's: $x"
	[[ $2 == *" waiting=none"* ]] || out+="; the friend still waits for stages: $(sed -nE 's/.* waiting=([^ ]*).*/\1/p' <<<"$2")"
	[ -z "$out" ] && return 0
	echo "${out#; }"; return 1
}
# fight_next <dev enemies reply> [skip]: "<ref> <distance> <true|false: in sight>" of the nearest enemy not in the space list `skip`,
# one in sight before one behind a wall. One that is neither in sight nor fighting is left alone (a turret behind a shut door is no part
# of the fight, and nobody walks to it). Nothing: nobody is left
fight_next() {
	tr ';' '\n' <<<"$1" | grep -E ' combat=true | los=true ' | sed -nE 's/^ ?([0-9A-F]{8}) .* los=(true|false) dist=([0-9]+) .*/\1 \3 \2/p' |
		awk -v skip=" $2 " 'index(skip, " " $1 " ") { next } $3 == "true" { print; got = 1; exit } first == "" { first = $0 } END { if (!got && first != "") print first }'
}
