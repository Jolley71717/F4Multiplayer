#!/bin/bash
# runplan.sh: run a pull request's rig test plan (tools/rig/plans/<pr>.plan, format in tools/rig/plans/README.md) on the rig
# from start to end with nobody at the keyboard, and print a pass/fail summary of about 20 lines.
#
#   bash tools/rig/runplan.sh <plan> [--build] [--pr <n> | --run <id> | --release <version>] [--owner <name>]
#                             [--restore <version>] [--out <dir>] [--held] [--fetch-only] [--extra <owner/repo>#<pr>]
#                             [--partner <dir> --commit <sha> --sha256 <dll sha256>] [--trace | --no-trace]
#      --pr: the build of that PR in place of the plan's own: a batch PR that merges several fixes runs each fix's plan
#      --run: that build.yml run's build; its commit must belong to one of the repository owner's own PRs (checked)
#      --partner: a build the owner's other PC made of a pushed commit (iteration only, never a release): the commit must be
#               in one of the owner's own PRs, and the DLL's sha256 the one its builder sent (--sha256); written to the lock
#      --release: a release in releases.lock is the build tested, its zip checked as the restore's is (baseline.sh's base run)
#      --out: the run folder, in place of $STAGE/checks/plan-<name>-<time>
#      --held: the caller holds rig.lock already, as $F4MP_RIG_OWNER (checked): not taken and not freed here (baseline.sh)
#      --fetch-only: the build and the release to put back checked and fetched (step 1), then exit 0; the rig is not touched
#      --extra: a second F4SE plugin beside it, from a pull request of another repository of the same owner that
#               $STAGE/extra-builds.conf names, under the same hash check (extra.sh); taken off both machines after
#      --no-trace: without the engine trace round each step (enginetrace.sh), which patches the game; a --release run has it
#               only with --trace, so a release's gate plays the game as players have it
#   bash tools/rig/runplan.sh --check <plan>...     read the plans and say what each would do; touches nothing
#   bash tools/rig/runplan.sh selftest              the log checks on made-up logs, then held-selftest.sh; no game, no VM
#
# A run, in order:
#   1. the build: the plan's `pr`, the newest successful build.yml run of the PR's head commit, its artifact downloaded with
#      gh (--build starts one when there is none). Refused: a PR not opened by the repository owner, one from a fork, and
#      files whose sha256 is not what that run printed in its own log (build.yml "BUILD-HASH"); a build that passes is
#      written to $STAGE/builds/dll.lock, and rigops.sh installs nothing that is in no lock. No file handed in by hand ever
#      goes on the rig. The release put back (step 6) must match tools/rig/releases.lock and GitHub's own digest of its zip,
#      checked before the rig is taken;
#   2. the rig: rigq.sh take <owner> (waits its turn; default owner runplan-<plan>), F4MP_RIG_OWNER exported;
#   3. backup.sh save, and a hash list of each machine's Fallout4*.ini; the host's dev channel on (bDevChannel = true);
#   4. the build on both machines (rigops.sh install: sha256 checked on each), both games started and joined in the plan's
#      cell (rigops.sh start, join), rig_start (guard.sh: the lock, the tunnel, the game's own autosaves off);
#   5. the plan's steps, each with its checks; each step's plugin log also checked for [E] lines, asserts and hangs (assert.sh
#      log_check); both machines' crash logs compared at the start and the end;
#   6. always, even after a failure or Ctrl-C: both games stopped, the release (default the newest in releases.lock, from
#      $STAGE/releases/<version>/F4Multiplayer-<version>.zip and its .pdb) put back on both machines and its hashes checked,
#      backup.sh restore and check, the Fallout4*.ini hashes compared, the rig freed;
#   7. the summary: the verdict, each step's count, the restore, and each failure with the log lines around it. The whole
#      record is in the run folder ($STAGE/checks/plan-<name>-<time>): results.tsv, summary-full.txt (assert.sh's), each
#      step's log window, and each `timeline` file (every line naming a reference, grouped by its id).
# Exit code: 0 PASS, 1 FAIL, 2 the run could not start (said), 3 RIG (the rig, not the mod, stopped a check).
RIG_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
EVAL="$RIG_DIR/planeval.awk"
WHO_RE='^(host|vm)$'
# a reference an aim or a press names: a form id, a $NAME (0 while a plan is read), or name:<text> (src/game/AimCheck.h)
AIM_RE='^([0-9A-Fa-f]{1,8}|name:.+)$'

# a bot's name in a plan, as the other players see it, and the flags that are the runner's alone
BOT_RE='^[A-Za-z][A-Za-z0-9]{1,15}$'
BOT_OURS_RE='^--(server|name|password|content-hash|identity|seconds|rejoin-loop|flood)$'
# the flags the bot has, read from its own source in this checkout, so a plan with another is refused before any game starts
BOT_FLAGS=" $(grep -oE 'key == "--[a-z-]+"' "$RIG_DIR/../../bot/main.cpp" 2>/dev/null | cut -d'"' -f2 | tr '\n' ' ')"
. "$RIG_DIR/held.sh"
. "$RIG_DIR/enginetrace.sh"
. "$RIG_DIR/talk.sh"
. "$RIG_DIR/quest.sh"

die() { echo "runplan: $*" >&2; exit 2; }

# ---- reading a plan ----------------------------------------------------------------------------------------------------------------
# tok <line>: TOK = its words. Blanks split words; '...' is one word, taken as it is ('' inside it is one ').
tok() {
	local s=$1 w="" q=0 have=0 c i
	TOK=()
	for ((i = 0; i < ${#s}; i++)); do
		c=${s:i:1}
		if ((q)); then
			if [ "$c" = "'" ]; then if [ "${s:i+1:1}" = "'" ]; then w+="'"; i=$((i + 1)); else q=0; fi; else w+=$c; fi
		elif [ "$c" = "'" ]; then q=1; have=1
		elif [[ $c == [[:blank:]] ]]; then ((have)) && TOK+=("$w"); w=""; have=0
		else w+=$c; have=1
		fi
	done
	((q)) && return 1
	((have)) && TOK+=("$w")
	return 0
}
# cut_label <line>: LINE_BODY, and LINE_LABEL, the rest of the line after a " -- " outside quotes, taken as it is (it may hold
# an apostrophe: "the borrower's cores")
cut_label() {
	local s=$1 q=0 c i
	LINE_BODY=$s; LINE_LABEL=""
	for ((i = 0; i < ${#s}; i++)); do
		c=${s:i:1}
		if [ "$c" = "'" ]; then q=$((1 - q))
		elif ((!q)) && [ "${s:i:2}" = "--" ] && { ((i == 0)) || [[ ${s:i-1:1} == [[:blank:]] ]]; } && { ((i + 2 == ${#s})) || [[ ${s:i+2:1} == [[:blank:]] ]]; }; then
			LINE_BODY=${s:0:i}; LINE_LABEL=${s:i+2}; LINE_LABEL=${LINE_LABEL#"${LINE_LABEL%%[![:blank:]]*}"}; return
		fi
	done
}
# Variables: `set NAME ...` and `log NAME ...` give one; $NAME or ${NAME} (capital letters, digits, _) in a later line is
# its value. VAR_RE finds one in a word.
VAR_RE='\$\{?([A-Z][A-Z0-9_]*)\}?'
declare -A VARS
# subst <declared names, space-padded, or "">: every $NAME in TOK replaced: by its value (a run), or by 0 (a plan read, where the
# name must be one a set or log line before gave; SUBST_BAD names one that wasn't). 1 if a name has no value.
subst() {
	local k w v n; SUBST_BAD=""
	for k in "${!TOK[@]}"; do
		w=${TOK[k]}; local guard=0
		while [[ $w =~ $VAR_RE ]] && ((guard++ < 20)); do
			n=${BASH_REMATCH[1]}
			if [ -n "$1" ]; then [[ $1 == *" $n "* ]] || { SUBST_BAD=$n; return 1; }; v=0
			else [ -n "${VARS[$n]+x}" ] || { SUBST_BAD=$n; return 1; }; v=${VARS[$n]}; fi
			w=${w/"${BASH_REMATCH[0]}"/"$v"}
		done
		TOK[k]=$w
	done
}
_soft() { [ "${TOK[${#TOK[@]}-1]}" = soft ] && { unset 'TOK[${#TOK[@]}-1]'; TOK=("${TOK[@]}"); return 0; }; return 1; }   # drops a last word "soft"
is_num() { [[ $1 =~ ^-?[0-9]+(\.[0-9]+)?$ ]]; }
is_op() { [[ $1 =~ ^(==|!=|<|<=|>|>=)$ ]]; }
# re_ok <regex>: gawk can compile it
re_ok() { RE="$1" awk 'BEGIN { x = ("" ~ ENVIRON["RE"]); exit 0 }' 2>/dev/null; }
_who_ok() { [[ $1 =~ $WHO_RE || $1 == both ]]; }

# walk_opts <i>: "" when TOK's speed, radius and timeout (from word i on, each may be left out) are ones the game's walkto takes, else
# why not. It refuses a speed over 1 at the walk itself: 1070.plan's 150 (2026-12-21) passed --check and nobody walked
walk_opts() {
	local s=${TOK[$1]} r=${TOK[$1 + 1]} t=${TOK[$1 + 2]}
	[ -z "$s" ] || { is_num "$s" && awk -v s="$s" 'BEGIN { exit !(s >= 0 && s <= 1) }'; } || { echo "${TOK[0]}'s speed is 0 to 1 (got '$s')"; return; }
	[[ -z $r || $r =~ ^[0-9]+$ ]] || { echo "${TOK[0]}'s radius is a whole number (got '$r')"; return; }
	[[ -z $t || $t =~ ^[0-9]+$ ]] || echo "${TOK[0]}'s timeout is a whole number of seconds (got '$t')"
}

# check_words: "" when TOK (one plan line, label cut off) is a well-formed directive, else why not
check_words() {
	local d=${TOK[0]} n=${#TOK[@]} r i
	case "$d" in
	title) [ $n -ge 2 ] || { echo "title wants text"; return; } ;;
	pr) [ $n = 2 ] && [[ ${TOK[1]} =~ ^[0-9]+$ ]] || { echo "pr wants a pull request number"; return; } ;;
	cell | restore) [ $n = 2 ] || { echo "$d wants one word"; return; } ;;
	testmod) [ $n = 1 ] || { echo "testmod takes nothing"; return; } ;;
	newsession) [ $n = 1 ] || { echo "newsession takes nothing"; return; } ;;
	hostini) [ $n = 3 ] && [[ ${TOK[1]} =~ ^[a-z][A-Za-z0-9]+$ ]] && [ "${TOK[1]}" != bDevChannel ] && [[ ${TOK[2]} =~ ^[A-Za-z0-9.]+$ ]] || { echo "hostini wants <key> <value> (one word; the dev channel is runplan's own)"; return; } ;;
	trace) [ $n -ge 2 ] || { echo "trace wants probes, or off"; return; }; [ "$n ${TOK[1]}" = "2 off" ] && return
		for r in "${TOK[@]:1}"; do trace_known "$r" || { echo "no probe $r (src/trace/Probes.h)"; return; }; done ;;
	timeline) [ $n = 3 ] && _who_ok "${TOK[1]}" || { echo "timeline wants <host|vm|both> <regex>"; return; }; re_ok "${TOK[2]}" || { echo "bad regex"; return; } ;;
	step) [ $n = 2 ] && [[ ${TOK[1]} =~ ^[A-Za-z0-9_.-]+$ ]] || { echo "step wants one name (letters, digits, . _ -)"; return; } ;;
	final) [ $n = 1 ] || { echo "final takes nothing"; return; } ;;
	dc) [ $n -ge 3 ] && [[ ${TOK[1]} =~ $WHO_RE ]] || { echo "dc wants <host|vm> <command...>"; return; } ;;
	need) [ $n -ge 4 ] && [ $n -le 5 ] && [[ ${TOK[1]} =~ $WHO_RE ]] || { echo "need wants <host|vm> <command> <regex> [rejoin]"; return; }
		re_ok "${TOK[3]}" || { echo "bad regex"; return; }; [ $n = 4 ] || [ "${TOK[4]}" = rejoin ] || { echo "need's last word can only be rejoin"; return; } ;;
	run) [ $n -ge 2 ] && [ -f "$RIG_DIR/${TOK[1]}" ] || { echo "run wants a script under tools/rig (no such file: ${TOK[1]})"; return; } ;;
	walk) _soft; n=${#TOK[@]}; [ $n -ge 4 ] && [ $n -le 7 ] && [[ ${TOK[1]} =~ $WHO_RE ]] && is_num "${TOK[2]}" && is_num "${TOK[3]}" || { echo "walk wants <host|vm> <x> <y> [speed] [radius] [timeout] [soft]"; return; }; walk_opts 4 ;;
	walkrel) _soft; n=${#TOK[@]}; [ $n -ge 5 ] && [ $n -le 6 ] && [[ ${TOK[1]} =~ $WHO_RE ]] && [[ ${TOK[2]} =~ $WHO_RE ]] && is_num "${TOK[3]}" && is_num "${TOK[4]}" || { echo "walkrel wants <who walks> <from whom> <distance> <bearing> [radius] [soft]"; return; }
		[[ -z ${TOK[5]} || ${TOK[5]} =~ ^[0-9]+$ ]] || { echo "walkrel's radius is a whole number (got '${TOK[5]}')"; return; } ;;
	wait) [ $n = 2 ] && is_num "${TOK[1]}" || { echo "wait wants seconds"; return; } ;;
	waitfor) [ $n = 4 ] && [[ ${TOK[1]} =~ $WHO_RE ]] && is_num "${TOK[3]}" || { echo "waitfor wants <host|vm> <regex> <seconds>"; return; }; re_ok "${TOK[2]}" || { echo "bad regex"; return; } ;;
	window) [[ ${TOK[1]} =~ $WHO_RE ]] && { { [ $n = 4 ] && [ "${TOK[2]}" = after ] && re_ok "${TOK[3]}"; } || { [ $n = 3 ] && [ "${TOK[2]}" = reset ]; }; } || { echo "window wants <host|vm> after <regex>, or <host|vm> reset"; return; } ;;
	coc) [ $n = 3 ] && [[ ${TOK[1]} =~ $WHO_RE ]] || { echo "coc wants <host|vm> <cell>"; return; } ;;
	load) [ $n = 3 ] && [[ ${TOK[1]} =~ $WHO_RE ]] && [[ ${TOK[2]} =~ ^[A-Za-z0-9_][A-Za-z0-9_-]*$ ]] || { echo "load wants <host|vm> <a save's name: letters, digits, _ and ->"; return; } ;;
	report) [ $n = 3 ] && _who_ok "${TOK[1]}" && re_ok "${TOK[2]}" || { echo "report wants <host|vm|both> <regex>"; return; } ;;
	set) [ $n = 5 ] && [[ ${TOK[1]} =~ ^[A-Z][A-Z0-9_]*$ ]] && [[ ${TOK[2]} =~ $WHO_RE ]] || { echo "set wants <NAME> <host|vm> <command> <regex with a (group)>"; return; }
		re_ok "${TOK[4]}" && [[ ${TOK[4]} == *"("* ]] || { echo "set's regex must compile and hold a (group): its value"; return; } ;;
	log) [ $n = 4 ] && [[ ${TOK[1]} =~ ^[A-Z][A-Z0-9_]*$ ]] && { [[ ${TOK[2]} =~ $WHO_RE ]] || { [[ ${TOK[2]} == bot:* ]] && [[ ${TOK[2]#bot:} =~ $BOT_RE ]]; }; } || { echo "log wants <NAME> <host|vm|bot:<name>> <regex with a (group)>"; return; }
		re_ok "${TOK[3]}" && [[ ${TOK[3]} == *"("* ]] || { echo "log's regex must compile and hold a (group): its value"; return; } ;;
	walkto) _soft; n=${#TOK[@]}; [ $n -ge 3 ] && [ $n -le 6 ] && [[ ${TOK[1]} =~ $WHO_RE ]] && [[ ${TOK[2]} =~ ^([0-9A-Fa-f]{1,8}|0)$ ]] || { echo "walkto wants <host|vm> <refHex|\$NAME> [speed] [radius] [timeout] [soft]"; return; }; walk_opts 3 ;;
	travelto) _soft; n=${#TOK[@]}; [ $n -ge 3 ] && [ $n -le 5 ] && [[ ${TOK[1]} =~ $WHO_RE ]] && [[ ${TOK[2]} =~ ^([0-9A-Fa-f]{1,8}|0)$ ]] || { echo "travelto wants <host|vm> <refHex|\$NAME> [radius] [timeout] [soft]"; return; }
		[[ -z ${TOK[3]} || ${TOK[3]} =~ ^[1-9][0-9]*$ ]] || { echo "travelto's radius is a whole number (got '${TOK[3]}')"; return; }
		[[ -z ${TOK[4]} || ${TOK[4]} =~ ^[1-9][0-9]*$ && ${TOK[4]} -le 3600 ]] || echo "travelto's timeout is a whole number of seconds up to 3600 (got '${TOK[4]}')" ;;
	aim) [ $n -ge 3 ] && [ $n -le 4 ] && [[ ${TOK[1]} =~ $WHO_RE ]] && [[ ${TOK[2]} =~ $AIM_RE ]] && { [ $n = 3 ] || [[ ${TOK[3]} =~ ^[1-9][0-9]*$ ]]; } || { echo "aim wants <host|vm> <refHex|\$NAME|name:text> [tries]"; return; } ;;
	press) [ $n -ge 4 ] && [[ ${TOK[1]} =~ $WHO_RE ]] && [[ ${TOK[2]} =~ $AIM_RE ]] || { echo "press wants <host|vm> <refHex|\$NAME|name:text> <command...>"; return; } ;;
	talk) [[ ${TOK[1]} =~ $WHO_RE ]] && case "${TOK[2]}" in pick) [ $n -ge 4 ] && [ $n -le 5 ] && re_ok "${TOK[3]}" && [[ -z ${TOK[4]} || ${TOK[4]} =~ ^[1-9][0-9]*$ ]] ;; over) [ $n -ge 3 ] && [ $n -le 4 ] && [[ -z ${TOK[3]} || ${TOK[3]} =~ ^[1-9][0-9]*$ ]] ;; *) false ;; esac || { echo "talk wants <host|vm> pick <regex on the answer> [seconds], or <host|vm> over [seconds]"; return; } ;;
	agree) [ $n -ge 2 ] && [ $n -le 4 ] && [[ ${TOK[1]} =~ ^([0-9A-Fa-f]{1,8}|0)$ ]] && [[ -z ${TOK[2]} || ${TOK[2]} =~ ^[1-9][0-9]*$ ]] && [[ -z ${TOK[3]} || ${TOK[3]} =~ ^except=[0-9]+(,[0-9]+)*$ ]] || { echo "agree wants <questHex|\$NAME> [seconds [except=<stage,stage>]]"; return; } ;;
	fight) _soft; n=${#TOK[@]}; [ $n -ge 3 ] && [ $n -le 4 ] && [[ ${TOK[1]} =~ $WHO_RE ]] && [[ ${TOK[2]} =~ ^[1-9][0-9]*$ ]] && [[ -z ${TOK[3]} || ${TOK[3]} =~ ^[1-9][0-9]*$ ]] || { echo "fight wants <host|vm> <radius> [seconds] [soft]"; return; } ;;
	until) [ $n = 5 ] && [[ ${TOK[1]} =~ $WHO_RE ]] && [[ ${TOK[4]} =~ ^[1-9][0-9]*$ ]] && re_ok "${TOK[3]}" || { echo "until wants <host|vm> <command> <regex> <tries>"; return; } ;;
	enduntil) [ $n = 1 ] || { echo "enduntil takes nothing"; return; } ;;
	bot) [ $n -ge 3 ] && [[ ${TOK[2]} =~ $BOT_RE ]] || { echo "bot wants start|stop and a name (letters and digits, 2 to 16)"; return; }
		case "${TOK[1]}" in
		stop) [ $n = 3 ] || { echo "bot stop wants only the name"; return; } ;;
		start) [ $((n % 2)) = 1 ] || { echo "a bot's flags go in pairs, --flag value"; return; }
			for ((i = 3; i < n; i += 2)); do
				[[ ${TOK[i]} =~ ^--[a-z-]+$ ]] || { echo "'${TOK[i]}' is no bot flag"; return; }
				[[ ${TOK[i]} =~ $BOT_OURS_RE ]] && { echo "${TOK[i]} is the runner's own: a bot joins this PC's game only, with the hash that game says"; return; }
				[[ $BOT_FLAGS == *" ${TOK[i]} "* ]] || { echo "the bot has no flag ${TOK[i]} (bot/main.cpp in this checkout)"; return; }
				[[ ${TOK[i+1]} =~ ^[A-Za-z0-9:.,|_/-]+$ ]] || { echo "${TOK[i]}'s value has a character a plan's bot may not be given"; return; }
			done ;;
		*) echo "bot wants start or stop (got '${TOK[1]}')"; return ;;
		esac ;;
	repeat) [ $n = 2 ] && [[ ${TOK[1]} =~ ^[1-9][0-9]*$ ]] || { echo "repeat wants a count"; return; } ;;
	endrepeat) [ $n = 1 ] || { echo "endrepeat takes nothing"; return; } ;;
	expect) check_expect; return ;;
	*) echo "unknown directive '$d'"; return ;;
	esac
}
check_expect() {
	local n=${#TOK[@]} w=${TOK[1]} m=${TOK[2]} i
	case "$w" in
	trace) trace_words; return ;;
	reply) [ $n = 3 ] && re_ok "${TOK[2]}" || echo "expect reply wants <regex>"; return ;;
	exit) [ $n = 3 ] && [[ ${TOK[2]} =~ ^[0-9]+$ ]] || echo "expect exit wants a number"; return ;;
	same | differ) [ $n = 4 ] && [[ ${TOK[2]} =~ ^[A-Z][A-Z0-9_]*$ ]] && [[ ${TOK[3]} =~ ^[A-Z][A-Z0-9_]*$ ]] || echo "expect $w wants two NAMEs (no \$)"; return ;;
	esac
	if [[ $w == bot:* ]]; then
		[[ ${w#bot:} =~ $BOT_RE ]] || { echo "expect $w: no bot's name"; return; }
		case "$m" in has | none | count | order) ;; *) echo "expect bot:<name> takes has, none, count or order"; return ;; esac
	else _who_ok "$w" || { echo "expect wants host, vm, both, bot:<name>, reply, exit, same or differ (got '$w')"; return; }; fi
	case "$m" in
	has | none | rising) [ $n = 4 ] || { echo "expect <who> $m wants one regex"; return; } ;;
	count) [ $n = 6 ] && is_op "${TOK[4]}" && is_num "${TOK[5]}" || { echo "expect <who> count wants <regex> <op> <n>"; return; } ;;
	order) [ $n -ge 5 ] || { echo "expect <who> order wants two regexes or more"; return; } ;;
	before | quiet | each) [ $n = 5 ] || { echo "expect <who> $m wants two regexes"; return; } ;;
	within) [ $n = 6 ] && is_num "${TOK[3]}" || { echo "expect <who> within wants <seconds> <regex> <regex>"; return; } ;;
	spacing) [ $n = 6 ] && is_num "${TOK[4]}" && is_num "${TOK[5]}" || { echo "expect <who> spacing wants <regex> <min s> <max s>"; return; } ;;
	counter) [ $n = 6 ] && [[ ${TOK[3]} =~ ^[A-Za-z][A-Za-z0-9]*(/[12])?$ ]] && is_op "${TOK[4]}" && is_num "${TOK[5]}" || { echo "expect <who> counter wants <name[/1|/2]> <op> <n>"; return; }; return ;;
	*) echo "unknown check '$m'"; return ;;
	esac
	case "$m" in within) i=4;; *) i=3;; esac
	for ((; i < n; i++)); do case "$m:$i" in count:4 | count:5 | spacing:4 | spacing:5) continue;; esac; re_ok "${TOK[i]}" || { echo "bad regex: ${TOK[i]}"; return; }; done
}

# plan_load <file>: PL_WORDS[i] (the words, split by \x1e, the label cut off), PL_LABEL[i], PL_AT[i] (file:line); repeat blocks
# laid out; the header in PLAN_* . Errors to stdout, one a line; returns 1 if any.
plan_load() {
	local f=$1 ln=0 line err bad=0 i j k t inrep=0 rep_n rep_from steps=0 final=0 label inuntil=0 declared=" "
	PL_WORDS=(); PL_LABEL=(); PL_AT=(); PLAN_TITLE=""; PLAN_PR=""; PLAN_CELL=SanctuaryExt; PLAN_RESTORE=latest; PLAN_TESTMOD=0; PLAN_TIMELINES=(); PLAN_INI=(); PLAN_NEWSESSION=""; PLAN_BOTS=" "; PLAN_TRACE=""; PLAN_COUNTED=""; PLAN_OWNTRACE=""
	PLAN_NAME=$(basename "$f" .plan)
	[ -f "$f" ] || { echo "$f: no such plan"; return 1; }
	while IFS= read -r line || [ -n "$line" ]; do
		ln=$((ln + 1)); line=${line%$'\r'}
		[[ $line =~ ^[[:blank:]]*(#|$) ]] && continue
		cut_label "$line"; label=$LINE_LABEL
		tok "$LINE_BODY" || { echo "$f:$ln: a quote is not closed"; bad=1; continue; }
		local raw=("${TOK[@]}")
		subst "$declared" || { echo "$f:$ln: \$$SUBST_BAD has no value here (no set or log of it before)"; bad=1; continue; }
		err=$(check_words)
		TOK=("${raw[@]}")
		[ -n "$err" ] && { echo "$f:$ln: $err"; bad=1; continue; }
		case "${TOK[0]}" in set | log) declared+="${TOK[1]} " ;; esac
		case "${TOK[0]} ${TOK[1]}" in
		"bot start") [[ $PLAN_BOTS == *" ${TOK[2]} "* ]] || PLAN_BOTS+="${TOK[2]} " ;;
		"bot stop") [[ $PLAN_BOTS == *" ${TOK[2]} "* ]] || { echo "$f:$ln: no 'bot start ${TOK[2]}' before this"; bad=1; } ;;
		"log "*) [[ ${TOK[2]} != bot:* ]] || [[ $PLAN_BOTS == *" ${TOK[2]#bot:} "* ]] || { echo "$f:$ln: no 'bot start ${TOK[2]#bot:}' before this"; bad=1; } ;;
		"expect bot:"*) [[ $PLAN_BOTS == *" ${TOK[1]#bot:} "* ]] || { echo "$f:$ln: no 'bot start ${TOK[1]#bot:}' before this"; bad=1; } ;;
		esac
		case "${TOK[0]}" in
		title | pr | cell | restore | timeline | testmod | hostini | newsession | trace)
			[ $steps = 0 ] || { echo "$f:$ln: ${TOK[0]} belongs before the first step"; bad=1; continue; }
			case "${TOK[0]}" in title) PLAN_TITLE="${TOK[*]:1}";; pr) PLAN_PR=${TOK[1]};; cell) PLAN_CELL=${TOK[1]};; restore) PLAN_RESTORE=${TOK[1]};; testmod) PLAN_TESTMOD=1;; hostini) PLAN_INI+=("${TOK[1]} ${TOK[2]}");; newsession) PLAN_NEWSESSION=1;; trace) PLAN_TRACE+=" ${TOK[*]:1}";;
			timeline) PLAN_TIMELINES+=("${TOK[1]}"$'\x1e'"${TOK[2]}");; esac
			continue ;;
		step | final)
			[ $final = 0 ] || { echo "$f:$ln: nothing may follow the final step"; bad=1; }
			[ $inrep = 0 ] || { echo "$f:$ln: a step inside a repeat"; bad=1; }
			[ $inuntil = 0 ] || { echo "$f:$ln: a step inside an until"; bad=1; }
			[ "${TOK[0]}" = step ] && [ "${TOK[1]}" = final ] && { echo "$f:$ln: 'step final' is a step named final; the whole run's step is a bare 'final'"; bad=1; }
			steps=$((steps + 1)); [ "${TOK[0]}" = final ] && final=1 ;;
		repeat) [ $inrep = 0 ] || { echo "$f:$ln: repeat inside a repeat"; bad=1; continue; }; [ $inuntil = 0 ] || { echo "$f:$ln: repeat inside an until"; bad=1; continue; }; [ $steps -gt 0 ] || { echo "$f:$ln: repeat before any step"; bad=1; continue; }
			inrep=1; rep_n=${TOK[1]}; rep_from=${#PL_WORDS[@]}; continue ;;
		endrepeat) [ $inrep = 1 ] || { echo "$f:$ln: endrepeat with no repeat"; bad=1; continue; }; [ $inuntil = 0 ] || { echo "$f:$ln: an until is not ended inside its repeat"; bad=1; continue; }
			inrep=0; t=${#PL_WORDS[@]}
			for ((j = 2; j <= rep_n; j++)); do for ((i = rep_from; i < t; i++)); do PL_WORDS+=("${PL_WORDS[i]}"); PL_LABEL+=("${PL_LABEL[i]}"); PL_AT+=("${PL_AT[i]} (repeat $j)"); done; done
			continue ;;
		until) [ $steps -gt 0 ] || { echo "$f:$ln: until before any step"; bad=1; continue; }
			[ $inuntil = 0 ] || { echo "$f:$ln: until inside an until"; bad=1; continue; }; inuntil=1 ;;
		enduntil) [ $inuntil = 1 ] || { echo "$f:$ln: enduntil with no until"; bad=1; continue; }; inuntil=0 ;;
		*) [ $steps -gt 0 ] || { echo "$f:$ln: '${TOK[0]}' before any step"; bad=1; continue; } ;;
		esac
		case "${TOK[*]}" in
		"expect trace "*) [ $final = 0 ] || { echo "$f:$ln: expect trace reads one step's calls: not in final"; bad=1; }
			[ "${TOK[3]}" = order ] && PLAN_TRACE+=" ${TOK[4]} ${TOK[5]}" || PLAN_COUNTED+=" ${TOK[3]}" ;;
		*enginetrace*) PLAN_OWNTRACE=1 ;;
		esac
		local IFS=$'\x1e'; PL_WORDS+=("${TOK[*]}"); unset IFS
		PL_LABEL+=("$label"); PL_AT+=("$(basename "$f"):$ln")
	done < "$f"
	[ $inrep = 0 ] || { echo "$f: a repeat is never ended"; bad=1; }
	[ $inuntil = 0 ] || { echo "$f: an until is never ended"; bad=1; }
	[ $steps -gt 0 ] || { echo "$f: no steps"; bad=1; }
	[ -z "$PLAN_OWNTRACE" ] || [ -z "$PLAN_TRACE$PLAN_COUNTED" ] || { echo "$f: it drives the engine trace itself (enginetrace ...) and with trace or expect trace lines too: one of the two"; bad=1; }
	[[ " $PLAN_TRACE " != *" off "* ]] || [ "$PLAN_TRACE$PLAN_COUNTED" = " off" ] || { echo "$f: trace off, and yet probes or expect trace lines"; bad=1; }
	return $bad
}
words() { IFS=$'\x1e' read -r -a TOK <<<"$1"; }

plan_trace() {  # what the plan has of the engine trace, in words
	if [ -n "$PLAN_OWNTRACE" ]; then echo "the plan's own (it sends enginetrace itself)"
	elif [ "$PLAN_TRACE" = " off" ]; then echo "off, by the plan"
	else echo "the light set$(tr -s ' ' '\n' <<<"$PLAN_TRACE$PLAN_COUNTED" | awk 'NF && !s[$0]++ { printf "%s %s", (n++ ? "," : " and"), $0 }')"; fi
}

plan_print() {  # what --check says
	local i ns=0 nc=0 na=0
	echo "plan $PLAN_NAME: ${PLAN_TITLE:-(no title)}"
	local b="none named (give --pr, --run or --release)"; [ -n "$PLAN_PR" ] && b="the CI build of PR #$PLAN_PR"
	echo "  build: $b; cell $PLAN_CELL; restores $PLAN_RESTORE after"
	[ ${#PLAN_INI[@]} = 0 ] || echo "  the host's F4Multiplayer.ini for this run: ${PLAN_INI[*]}"
	[ -z "$PLAN_NEWSESSION" ] || echo "  the host starts a new session, its saved one comes back after"
	echo "  engine trace: $(plan_trace)"
	[ "$PLAN_BOTS" = " " ] || echo "  bots:$PLAN_BOTS(needs --partner with an F4MPBot.exe that its BUILD.txt names)"
	for i in "${!PL_WORDS[@]}"; do
		words "${PL_WORDS[i]}"
		case "${TOK[0]}" in step | final) ns=$((ns + 1)); echo "  step ${TOK[1]:-final}";; expect) nc=$((nc + 1));; *) na=$((na + 1));; esac
	done
	echo "  $ns steps, $na actions, $nc checks${PLAN_TIMELINES:+, ${#PLAN_TIMELINES[@]} timeline(s)}"
}

# ---- the checks on a log window, with no game (selftest uses these too) ----------------------------------------------------------------
# evalw <window file> <mode> <words after the mode...>: sets EV_OK (0/1), EV_WHY, EV_CTX (the CTX lines)
evalw() {
	local f=$1 m=$2 out; shift 2
	local RE1="" RE2="" OP="" N="" LO="" HI="" RES=""
	case "$m" in
	has | none | rising | report) RE1=$1 ;;
	count) RE1=$1; OP=$2; N=$3 ;;
	order) local IFS=$'\x1f'; RES="$*"; unset IFS ;;
	before | quiet | each) RE1=$1; RE2=$2 ;;
	within) N=$1; RE1=$2; RE2=$3 ;;
	spacing) RE1=$1; LO=$2; HI=$3 ;;
	esac
	out=$(MODE=$m RE1=$RE1 RE2=$RE2 OP=$OP N=$N LO=$LO HI=$HI RES=$RES awk -f "$EVAL" "$f" 2>&1)
	EV_WHY=$(head -1 <<<"$out"); EV_CTX=$(grep '^CTX ' <<<"$out" | cut -c5-)
	case "$EV_WHY" in PASS\ *) EV_OK=1; EV_WHY=${EV_WHY#PASS };; FAIL\ *) EV_OK=0; EV_WHY=${EV_WHY#FAIL };; *) EV_OK=0; EV_WHY="the check itself failed: $EV_WHY";; esac
}

# load_log <run>: that build.yml run's log, read once a run and kept in memory (LOG_TEXT), never on disk, where it could be
# changed along with the build. Called outside $(...), so the subshells of log_hash see it.
LOG_RUN=""; LOG_TEXT=""
load_log() { [ "$LOG_RUN" = "$1" ] && return 0; LOG_TEXT=$(gh run view "$1" --log 2>/dev/null); LOG_RUN=$1; }
# log_hash <dll|pdb>: the sha256 the loaded run printed for that file ("BUILD-HASH", build.yml's "Print the plugin's hashes")
log_hash() { grep -oE "BUILD-HASH [0-9a-f]{64} [ *]?F4Multiplayer\\.$1" <<<"$LOG_TEXT" | tail -1 | cut -d' ' -f2; }

selftest() {
	local d ok=0 bad=0 f
	d=$(mktemp -d)
	cat > "$d/log" <<'EOF'
[23:58:00.000] [1] [W] RemotePlayers: player 2 is near us and not shown: its 3D is faded out; asked the engine to build its 3D again (FF00108E cell=00000FEE 3D=true culled=false fade=0.00 scale=1.00 away=226 rebuilt=false)
[23:58:00.900] [1] [I] RemotePlayers: player 2 stand-in FF00108E's rebuilt 3D came in (its tree and face node built again under the same root): root=1A2B, 900 ms after it was asked for
[23:58:05.000] [1] [W] RemotePlayers: player 2 is near us and still not shown: its 3D is faded out; placed again, fresh stand-ins this hour 1/10 (FF00108E cell=00000FEE away=226)
[23:58:06.100] [1] [I] RemotePlayers: FF00108E, marked for deletion, is gone
[23:58:20.000] [1] [W] RemotePlayers: player 2 is near us and not shown after 2 fresh stand-ins, the last one plain: its 3D is faded out; left as it is (FF0010A0 away=230)
[23:59:20.000] [1] [W] RemotePlayers: player 2 is near us and still not shown 60 s after the last try: its 3D is faded out; a fresh stand-in again, retry 1 since it was left, fresh stand-ins this hour 2/10 (FF0010A0 away=230)
[00:00:20.400] [1] [W] RemotePlayers: player 2 is near us and still not shown 60 s after the last try: its 3D is faded out; a fresh stand-in again, retry 2 since it was left, fresh stand-ins this hour 3/10 (FF0010B2 away=231)
[00:00:21.000] [1] [I] Drop3D: stand-in FF0010A0 of player 2 disabled on the main thread: root=1A2B
EOF
	cat > "$d/bad" <<'EOF'
[10:00:00.000] [1] [W] RemotePlayers: player 2 is near us and not shown: its 3D is faded out; asked the engine to build its 3D again (FF00200A away=100)
[10:00:09.000] [1] [W] RemotePlayers: player 2 is near us and still not shown: its 3D is faded out; placed again, fresh stand-ins this hour 4/10 (FF00200A away=100)
[10:00:30.000] [1] [W] RemotePlayers: player 2 is near us and still not shown: x; a fresh stand-in again, retry 1 since it was left, fresh stand-ins this hour 3/10 (FF00200B away=100)
[10:00:31.000] [1] [W] RemotePlayers: player 2 is near us and not shown: x; asked the engine to build its 3D again (FF00200B away=100)
[10:01:50.000] [1] [W] RemotePlayers: player 2 is near us and still not shown: x; a fresh stand-in again, retry 2 since it was left, fresh stand-ins this hour 5/10 (FF00200C away=100)
[10:01:51.000] [1] [I] Drop3D: stand-in FF00200A of player 2 disabled on ANOTHER THREAD (root only): root=1A2B
EOF
	: > "$d/empty"
	# t <want 1|0> <file> <mode> <args...>
	t() { local want=$1; shift; evalw "$d/$1" "${@:2}"; if [ "$EV_OK" = "$want" ]; then ok=$((ok + 1)); else bad=$((bad + 1)); echo "selftest BAD: $2 on $1 gave $EV_OK ($EV_WHY), want $want"; fi; }
	ASK='asked the engine to build its 3D again \((FF[0-9A-F]{6})'
	IN="stand-in \\1's rebuilt 3D came in"
	t 1 log has 'left as it is';                     t 0 bad has 'left as it is';            t 0 empty has 'x'
	t 1 log none 'ANOTHER THREAD';                   t 0 bad none 'ANOTHER THREAD';          t 0 empty none 'ANOTHER THREAD'
	t 1 log count 'retry [0-9]+' == 2;               t 0 log count 'retry [0-9]+' '>' 2;     t 1 bad count 'came in' == 0
	t 1 log order 'asked the engine' 'rebuilt 3D came in' 'placed again' 'left as it is' 'retry 1' 'retry 2'
	t 0 log order 'left as it is' 'asked the engine'
	t 1 log before 'asked the engine' 'placed again'; t 0 bad before 'retry 1' 'placed again'
	t 1 log within 2 "$ASK" "$IN";                   t 0 bad within 2 "$ASK" "$IN";          t 0 log within 0.5 "$ASK" "$IN"
	t 1 log spacing 'retry [0-9]+ since' 59 61;      t 0 bad spacing 'retry [0-9]+ since' 59 61   # the second crosses midnight in the good one
	t 0 log spacing 'left as it is' 0 99
	t 1 log quiet 'retry [0-9]+ since' 'asked the engine'; t 0 bad quiet 'retry [0-9]+ since' 'asked the engine'
	t 1 log rising 'fresh stand-ins this hour ([0-9]+)/'; t 0 bad rising 'fresh stand-ins this hour ([0-9]+)/'
	t 1 log each 'placed again, fresh stand-ins this hour [0-9]+/[0-9]+ \((FF[0-9A-F]{6})' '\1( of player [0-9]+ disabled|, marked for deletion, is gone)'
	t 0 log each 'fresh stand-ins this hour [0-9]+/[0-9]+ \((FF[0-9A-F]{6})' '\1( of player [0-9]+ disabled|, marked for deletion, is gone)'   # FF0010B2 never ends
	t 1 empty report 'x'
	# batch 4's own host log (0.29.10 with the stand-in PR), plans/fixtures/917-host.log, read with 917.plan's regexes
	cp "$RIG_DIR/plans/fixtures/917-host.log" "$d/real"; head -17 "$d/real" > "$d/real17"; sed -n '/is shown again, after none/,$p' "$d/real" | tail -n +2 > "$d/realback"
	END917='\1( of player [0-9]+ disabled|, marked for deletion, is gone|, its handle lost, marked for deletion by its id| disabled after waiting| went with its cell| lost its handle)'
	PLACED='fresh stand-ins this hour [0-9]+/[0-9]+ \((FF[0-9A-F]{6})'
	RETRY='a fresh stand-in again, retry [0-9]+ since it was left'
	t 1 real order 'asked the engine to build its 3D again' 'rebuilt 3D came in' 'placed again, fresh stand-ins this hour' 'is shown again, after' 'placed again plain' 'left as it is'
	t 1 real17 within 5 "$ASK" "$IN";  t 0 real within 5 "$ASK" "$IN"          # FF00108B's came in is past the excerpt
	t 1 real spacing "$RETRY" 59 61;    t 1 real quiet "$RETRY" 'asked the engine to build its 3D again'
	t 1 real rising 'fresh stand-ins this hour ([0-9]+)/'
	t 1 real has 'not shown: its 3D is faded out.*away=([0-9]{1,2}|[0-7][0-9]{2})[^0-9]'
	PAST600='moved on (600\.[1-9]|60[1-9]|6[1-9][0-9]|[7-9][0-9]{2}|[0-9]{4,})(\.[0-9])? units'   # 917.plan's: a whole number (0.29.10) or a tenth rounded up
	t 1 real has "$PAST600"
	printf '[W] RemotePlayers: player 2 moved on 600.1 units (more than 600)\n' > "$d/moved1"; printf '[W] RemotePlayers: player 2 moved on 600.0 units (more than 600)\n' > "$d/moved0"
	t 1 moved1 has "$PAST600"; t 0 moved0 has "$PAST600"; t 1 moved1 count 'moved on [0-9.]+ units' == 1
	t 1 real count 'a fresh stand-in is due, but [0-9]+ were placed' == 1
	t 1 realback before 'asked the engine to build its 3D again' 'placed again'
	t 1 real17 each "$PLACED" "$END917"; t 0 real each "$PLACED" "$END917"   # FF001089 and FF00108A end past the excerpt
	t 1 real none 'ANOTHER THREAD'
	# the hash lock: a build's hashes read from its run's log, and rigops.sh's locked() on made-up locks (no game is touched:
	# only locked and _refuse_unlocked are called, never an install)
	H1=$(printf 'a%.0s' {1..64}); H2=$(printf 'b%.0s' {1..64})
	LOG_TEXT=$(printf 'build\tPrint the plugin'"'"'s hashes\t2026-12-12T10:00:00Z sha256sum F4Multiplayer.dll | sed '"'"'s/^/BUILD-HASH /'"'"'\nbuild\tPrint\t2026Z BUILD-HASH %s *F4Multiplayer.dll\nbuild\tPrint\t2026Z BUILD-HASH %s  F4Multiplayer.pdb\n' "$H1" "$H2")
	tt() { if [ "$2" = "$3" ]; then ok=$((ok + 1)); else bad=$((bad + 1)); echo "selftest BAD: $1: got '$2', want '$3'"; fi; }
	tt "log_hash dll" "$(log_hash dll)" "$H1"; tt "log_hash pdb" "$(log_hash pdb)" "$H2"
	LOG_TEXT="no hashes here"; tt "log_hash with none" "$(log_hash dll)" ""
	f=$( export VM_SSH=selftest-no-vm F4MP_STAGE="$d/stage"; mkdir -p "$d/stage/builds"; . "$RIG_DIR/env.sh" >/dev/null 2>&1; . "$RIG_DIR/rigops.sh"
		echo good > "$d/good.dll"; echo bad > "$d/bad.dll"; echo rel > "$d/rel.dll"
		echo "$(sha_host "$d/good.dll") dll run=1 commit=x pr=1 t" > "$DLL_LOCK"
		REL_LOCK="$d/rel.lock"; printf '# a comment %s\r\n9.9.9 zip=%s pdb=%s dll=%s\r\n' "$(sha_host "$d/bad.dll")" "$H1" "$H2" "$(sha_host "$d/rel.dll")" > "$REL_LOCK"
		locked "$d/good.dll" && echo good; locked "$d/rel.dll" && echo rel; locked "$d/bad.dll" || echo bad-refused
		_refuse_unlocked "$d/bad.dll" >/dev/null || echo install-refused; locked "$d/none.dll" || echo missing-refused )
	tt "locked" "$(tr '\n' ' ' <<<"$f")" "good rel bad-refused install-refused missing-refused "
	# --extra (extra.sh): the refusals that need no gh, on a made-up conf; each one dies (exit 2) with its reason
	xf() { ( export VM_SSH=selftest-no-vm F4MP_STAGE="$d/xstage"; . "$RIG_DIR/env.sh" >/dev/null 2>&1; . "$RIG_DIR/rigops.sh"; . "$RIG_DIR/extra.sh"
		extra_fetch "$1" ) 2>&1 | grep -cE "$2"; }
	mkdir -p "$d/xstage"
	tt "extra spec" "$(xf 'nope' 'wants <owner/repo>#<pr>')" 1
	tt "extra no conf" "$(xf 'me/two#3' 'no .*extra-builds.conf')" 1
	printf '# a comment\r\nme/one One\r\nme/bad F4Multiplayer\r\nme/odd a.b\r\n' > "$d/xstage/extra-builds.conf"
	tt "extra not named" "$(xf 'me/two#3' 'me/two is not in')" 1
	tt "extra F4MP's name" "$(xf 'me/bad#3' 'no usable plugin name')" 1
	tt "extra bad name" "$(xf 'me/odd#3' 'no usable plugin name')" 1
	# the tokenizer and the plans
	tok "expect host has 'it''s here' -- a label"; [ "${#TOK[@]}" = 7 ] && [ "${TOK[3]}" = "it's here" ] && ok=$((ok + 1)) || { bad=$((bad + 1)); echo "selftest BAD: tok gave ${#TOK[@]} words: ${TOK[*]}"; }
	tok "expect host has 'open"; [ $? = 1 ] && ok=$((ok + 1)) || { bad=$((bad + 1)); echo "selftest BAD: an open quote was taken"; }
	# a label after -- taken as it is; variables; until; walkto; soft walks; expect same
	cut_label "expect vm has 'a -- b' -- the borrower's cores -- all"; tt "cut_label body" "$LINE_BODY" "expect vm has 'a -- b' "; tt "cut_label label" "$LINE_LABEL" "the borrower's cores -- all"
	cut_label "dc host x--y"; tt "cut_label no label" "$LINE_LABEL" ""
	VARS=([REF]=FF001234 [N]=3); TOK=(walkto vm '$REF' 'x${N}y'); subst ""; tt "subst" "${TOK[*]}" "walkto vm FF001234 x3y"
	TOK=(walkto vm '$NOPE'); subst "" || tt "subst unknown" "$SUBST_BAD" "NOPE"
	TOK=(walkto vm '$REF'); subst " REF " && tt "subst on reading" "${TOK[2]}" "0"
	cat > "$d/vars.plan" <<'PLAN'
step a
set REF vm 'pos' 'ref=([0-9A-F]{8})' -- the friend's crate
log COUNT host 'held ([0-9]+)'
walkto vm $REF 1 80 60 soft
walk host 10 20 1 60 120 soft
walkrel vm host 300 90 soft
until vm 'net status' 'status=joined' 5
wait 2
dc vm 'walkto $REF'
enduntil
expect same REF COUNT
expect differ REF COUNT -- they aren't the same
aim vm $REF
aim host 'name:Nick Valentine' 3 -- the friend's NPC
press vm $REF pad button a -- the talk press
talk host pick '^(yes|obviously)$' 40 -- the cores are handed over
talk host over
agree $REF 30 except=5,10 -- both games are at the same place
fight host 2500 90
fight vm 2500 60 soft
load vm F4MPRigStuck -- the save made while held
PLAN
	plan_load "$d/vars.plan" > "$d/plan.err" && ok=$((ok + 1)) || { bad=$((bad + 1)); echo "selftest BAD: vars.plan does not read:"; cat "$d/plan.err"; }
	tt "label with an apostrophe" "${PL_LABEL[1]}" "the friend's crate"
	tt "soft kept for the run" "$(words "${PL_WORDS[3]}"; echo "${TOK[*]}")" 'walkto vm $REF 1 80 60 soft'
	nobad() { printf 'step a\n%s\n' "$2" > "$d/no.plan"; if plan_load "$d/no.plan" > "$d/plan.err"; then bad=$((bad + 1)); echo "selftest BAD: '$2' was taken"; elif grep -q -- "$3" "$d/plan.err"; then ok=$((ok + 1)); else bad=$((bad + 1)); echo "selftest BAD: $1: $(cat "$d/plan.err")"; fi; }
	nobad "unknown name" 'walkto vm $REF' 'has no value here'
	nobad "set without a group" "set REF vm pos 'ref=x'" 'hold a (group)'
	nobad "an until not ended" "until vm 'net status' joined 3" 'never ended'
	nobad "an enduntil alone" 'enduntil' 'with no until'
	nobad "until inside until" "$(printf "until vm a b 2\nuntil vm a b 2\nenduntil\nenduntil")" 'until inside an until'
	nobad "expect same with \$" 'expect same $A $B' 'has no value here'
	nobad "a load without a name" 'load vm' 'load wants'
	nobad "a load of a path" 'load vm ../Save1' 'load wants'
	nobad "walkto to a name" 'walkto vm crate' 'walkto wants'
	nobad "a walk at speed 150" 'walk host 10 20 150 30 60 soft' "walk's speed is 0 to 1"
	nobad "a walkto at speed 150" 'walkto vm 0001CA7D 150 60' "walkto's speed is 0 to 1"
	nobad "a walk at speed 1.01" 'walk host 10 20 1.01' "walk's speed is 0 to 1"
	nobad "a walk at a negative speed" 'walk host 10 20 -0.5' "walk's speed is 0 to 1"
	nobad "a walk's radius in words" 'walk host 10 20 0.6 near' "walk's radius is a whole number"
	nobad "a walkto's timeout of 1.5" 'walkto vm 0001CA7D 0.6 60 1.5' "walkto's timeout is a whole number"
	nobad "a walkrel's radius of 1.5" 'walkrel vm host 300 90 1.5' "walkrel's radius is a whole number"
	nobad "aim at an editor id" 'aim vm NickValentineREF' 'aim wants'
	nobad "press with no command" 'press vm 00002F25' 'press wants'
	nobad "aim with no tries" 'aim vm 00002F25 0' 'aim wants'
	nobad "talk with no answer" 'talk vm pick' 'talk wants'
	nobad "talk with another word" 'talk vm say yes' 'talk wants'
	nobad "talk with a bad wait" 'talk vm over soon' 'talk wants'
	nobad "agree on no quest" 'agree Min00' 'agree wants'
	nobad "agree with a loose word" 'agree 0001CC2A 20 5,10' 'agree wants'
	nobad "fight with no radius" 'fight host' 'fight wants'
	local qs="stage=30 flags=A121 type=0 shared=full stages=9 done(3)=10,20,30 waiting=none" qo="stage=30 flags=A121; 10 state=3 'A'; 20 state=1 'Go; now'"
	tt "quest agreed" "$(quest_differs "$qs" "$qs" "$qo" "$qo"; echo $?)" "0"
	tt "quest behind" "$(quest_differs "$qs" "${qs/(3)=10,20,30 waiting=none/(1)=10 waiting=20}" "$qo" "${qo/20 state=1/20 state=0}"; echo $?)" "stages only the host has: 20,30; objectives (number state) in the host's game: 20 1; in the friend's: 20 0; the friend still waits for stages: 20"$'\n'1
	tt "quest except" "$(quest_differs "$qs" "${qs/10,20,30/10}" "$qo" "$qo" 20,30; echo $?)" "0"
	quest_differs "$qs" "" "$qo" "$qo" >/dev/null; tt "quest unread" $? 2
	local en="FF001001 'Raider' base=0001 hostile=true combat=true target=00000014 targetPlayer=1 los=false dist=120 x=1; FF001002 'Raider' base=0001 hostile=true combat=true target=00000014 targetPlayer=1 los=true dist=900 x=1"
	tt "fight one in sight" "$(fight_next "$en")" "FF001002 900 true"
	tt "fight behind a wall" "$(fight_next "$en" "FF001002")" "FF001001 120 false"
	tt "fight nobody" "$(fight_next none)" ""
	tt "fight not a calm one behind a wall" "$(fight_next "${en//combat=true target=00000014 targetPlayer=1 los=true/combat=false target=00000000 targetPlayer=0 los=false}" "FF001001")" ""
	tt "fight a calm one in sight" "$(fight_next "${en//combat=true/combat=false}")" "FF001002 900 true"
	# the wheel as the plugin log gives it (Vault 81s intercom), a hidden place left out, the pad button of each place
	local wl="" pl; g() { printf "[10:00:00.000] [1] [I] gfx: root.Menu_mc.FadeHolder_mc.%s x=0.0 visible=%s alpha=1.00%s\n" "$1" "$2" "$3"; }
	wl=$(for pl in "Question|VAULT 81?" "Neutral|NOT TELLING" "Negative|OPEN UP" "Positive|VAULT 111"; do g "${pl%%|*}" true; g "${pl%%|*}.Holder.Button_mc.textField_tf" true " text='${pl#*|}' color=FFFFFF embed=true"; done; g Negative false; g SpeechChallengeAnim_mc false)
	tt "talk wheel" "$(talk_wheel <<<"$wl" | talk_said)" "VAULT 81? | NOT TELLING | VAULT 111"
	tt "talk choose" "$(talk_wheel <<<"$wl" | talk_choose '^not tel' | tr "\t" /)" "x/NOT TELLING"
	talk_wheel <<<"$wl" | talk_choose "open up"; tt "talk not offered" $? 1
	talk_wheel <<<"$wl" | talk_choose vault; tt "talk two match" $? 2
	nobad "a bot told where to join" 'bot start Rig --server 192.0.2.1:7779' "is the runner's own"
	nobad "a bot told a password" 'bot start Rig --password x' "is the runner's own"
	nobad "a bot told a content hash" 'bot start Rig --quest 00022A02:310 --content-hash 1A2B3C4D' "is the runner's own"
	nobad "a bot told its identity" 'bot start Rig --identity 1' "is the runner's own"
	nobad "a flag the bot doesn't have" 'bot start Rig --quest-gab 8' 'the bot has no flag'
	nobad "a bot's flag without a value" 'bot start Rig --quest' 'go in pairs'
	nobad "a bot's value with a quote in it" "bot start Rig --quest 'a\"b'" 'may not be given'
	nobad "a bot's name with a space" "bot start 'Rig two'" 'bot wants'
	nobad "a bot stopped before it was started" 'bot stop Rig' "no 'bot start Rig'"
	nobad "a bot looked at before it was started" "expect bot:Rig has x" "no 'bot start Rig'"
	nobad "a value from a bot that was not started" "log S bot:Rig 'quest stage: ([0-9a-f]+) 510'" "no 'bot start Rig'"
	nobad "a set from a bot" "$(printf 'bot start Rig\nset S bot:Rig stages (x)')" 'set wants'
	nobad "travelto to a name" 'travelto vm crate' 'travelto wants'
	nobad "a travelto for two hours" 'travelto vm 0001CA7D 200 7200' "travelto's timeout is"
	nobad "walking a bot" "$(printf 'bot start Rig\nwalkto bot:Rig 0001CA7D')" 'walkto wants'
	nobad "hostini on the dev channel" 'hostini bDevChannel false' 'hostini wants'
	nobad "hostini after a step" 'hostini bSharedWorkshop false' 'belongs before the first step'
	nobad "newsession after a step" newsession "belongs before the first step"
	printf 'trace Actor_PerformAction\nstep a\nexpect trace both Actor_KillImpl == 1 -- one kill\nexpect trace vm order Actor_Disable Actor_Drop3D same\n' > "$d/tr.plan"
	plan_load "$d/tr.plan" > "$d/plan.err"; tt "a plan with trace lines reads" "$? $(plan_trace)" "0 the light set and Actor_PerformAction, Actor_Disable, Actor_Drop3D, Actor_KillImpl"
	nobad "a probe there is none of" 'expect trace host Actor_Kill == 1' 'no probe Actor_Kill '
	nobad "a trace count with no number" 'expect trace host Actor_KillImpl has' 'expect trace wants'
	nobad "trace after a step" 'trace Actor_KillImpl' 'belongs before the first step'
	nobad "a trace check in final" "$(printf 'final\nexpect trace host Actor_KillImpl == 1')" 'not in final'
	nobad "a plan with its own trace and ours" "$(printf 'dc host enginetrace dump\nexpect trace host Actor_KillImpl == 1')" 'one of the two'
	nobad "newsession with a word" "newsession now" "newsession takes nothing"
	printf 'hostini bSharedWorkshop false\nstep a\nset Q host quests '"'([0-9A-F]{8})'"'\nbot start Rig --quest $Q:110 --quest-gap 8\nexpect bot:Rig has quest\nbot stop Rig\n' > "$d/bot.plan"
	plan_load "$d/bot.plan" > "$d/plan.err"; tt "a plan with a bot and an ini line reads" "$? $PLAN_BOTS ${PLAN_INI[*]}" "0  Rig  bSharedWorkshop false"
	printf 'newsession\nstep a\nwait 1\n' > "$d/new.plan"; plan_load "$d/new.plan" > "$d/plan.err"; tt "a plan with a new session reads" "$? $PLAN_NEWSESSION" "0 1"
	for f in "$RIG_DIR"/plans/*.plan; do [ -e "$f" ] || continue; if plan_load "$f" >"$d/plan.err"; then ok=$((ok + 1)); else bad=$((bad + 1)); echo "selftest BAD: $(basename "$f") does not read:"; cat "$d/plan.err"; fi; done
	rm -rf "$d"
	bash "$RIG_DIR/enginetrace.sh" selftest || bad=$((bad + 1))
	bash "$RIG_DIR/held-selftest.sh" || bad=$((bad + 1))   # the runner itself, ended and killed with a bot and a changed ini
	echo "runplan selftest: $ok ok, $bad bad"; [ $bad = 0 ]
}

case "$1" in
selftest) selftest; exit $? ;;
--check)
	shift; [ $# -ge 1 ] || die "--check wants a plan"
	rc=0; for p in "$@"; do if plan_load "$p"; then plan_print; else rc=2; fi; done; exit $rc ;;
"" | -h | --help) sed -n '2,39p' "$0"; exit 2 ;;
esac

# ---- a run ------------------------------------------------------------------------------------------------------------------------------
PLAN=$1; shift
BUILD=0; OWNER=""; RESTORE=""; PR_OVER=""; RUN_ID=""; TEST_REL=""; OUT_DIR=""; HELD=0; FETCH_ONLY=0; EXTRA_SPEC=""; PARTNER_DIR=""; PARTNER_COMMIT=""; PARTNER_SHA=""; TRACE=""
while [ $# -gt 0 ]; do
	case "$1" in --owner | --restore | --pr | --run | --release | --out | --extra | --partner | --commit | --sha256) [ $# -ge 2 ] || die "$1 wants a value";; esac
	case "$1" in
	--owner) OWNER=$2; shift 2;; --restore) RESTORE=$2; shift 2;; --build) BUILD=1; shift;;
	--pr) [[ $2 =~ ^[0-9]+$ ]] || die "--pr wants a pull request number"; PR_OVER=$2; shift 2;;
	--run) [[ $2 =~ ^[0-9]+$ ]] || die "--run wants a build.yml run id"; RUN_ID=$2; shift 2;;
	--release) [[ $2 =~ ^v?[0-9]+(\.[0-9]+)+(-rc[0-9]+)?$ ]] || die "--release wants a version in releases.lock (0.29.10, 0.34.2-rc1)"; TEST_REL=${2#v}; shift 2;;
	--trace) TRACE=1; shift;; --no-trace) TRACE=0; shift;;
	--out) OUT_DIR=$2; shift 2;; --held) HELD=1; shift;; --fetch-only) FETCH_ONLY=1; shift;; --extra) EXTRA_SPEC=$2; shift 2;;
	--partner) PARTNER_DIR=$2; shift 2;; --commit) [[ $2 =~ ^[0-9a-f]{40}$ ]] || die "--commit wants a full 40-hex commit"; PARTNER_COMMIT=$2; shift 2;;
	--sha256) [[ ${2,,} =~ ^[0-9a-f]{64}$ ]] || die "--sha256 wants the DLL's 64-hex sha256"; PARTNER_SHA=${2,,}; shift 2;;
	--dll | --pdb) die "$1 is gone: the rig runs only DLLs this repository's own GitHub build made (a PR's build.yml run, or a release), or one the owner's other PC made of a pushed commit (--partner <dir> --commit <sha> --sha256 <dll sha256>)";;
	*) die "unknown option $1";;
	esac
done
[ -f "$PLAN" ] || [ ! -f "$RIG_DIR/plans/$PLAN.plan" ] || PLAN="$RIG_DIR/plans/$PLAN.plan"
[ -f "$PLAN" ] && PLAN="$(cd "$(dirname "$PLAN")" && pwd)/$(basename "$PLAN")"
cd "$RIG_DIR/../.." || die "no repository around $RIG_DIR"   # gh reads the repository from here
plan_load "$PLAN" || die "the plan does not read (above)"
RESTORE=${RESTORE:-$PLAN_RESTORE}
[ "$HELD" = 1 ] && [ -z "$OWNER" ] && OWNER=$F4MP_RIG_OWNER
OWNER=${OWNER:-runplan-$PLAN_NAME}
# "latest": the newest release releases.lock names (tools/promote.ps1 writes each release's line)
[ "$RESTORE" = latest ] && RESTORE=$(tr -d '\r' < "$RIG_DIR/releases.lock" | grep -vE '^[[:blank:]]*(#|$)' | awk '{print $1}' | grep -v -- '-rc' | sort -V | tail -1)   # an rc's line (its gate) is never the restore point
[ -n "$RESTORE" ] || die "tools/rig/releases.lock names no release to put back"
n=0; for x in "$PR_OVER" "$RUN_ID" "$TEST_REL" "$PARTNER_DIR"; do [ -n "$x" ] && n=$((n + 1)); done
[ $n -le 1 ] || die "--pr, --run, --release and --partner each name the build: give one at most"
[ -z "$PARTNER_DIR" ] || { [ -n "$PARTNER_COMMIT" ] && [ -n "$PARTNER_SHA" ]; } || die "--partner wants --commit <sha> and --sha256 <the DLL's sha256> with it"
[ -n "$PARTNER_DIR" ] || [ -z "$PARTNER_COMMIT$PARTNER_SHA" ] || die "--commit and --sha256 go with --partner <dir>: without it the plan's own build would be tested, not the one meant"
[ -z "$PR_OVER" ] || { echo "runplan: the build of PR #$PR_OVER, in place of the plan's own${PLAN_PR:+ (#$PLAN_PR)}"; PLAN_PR=$PR_OVER; }
[ -n "$PLAN_PR$RUN_ID$TEST_REL$PARTNER_DIR" ] || die "no build: the plan names no pr (give --pr, --run, --release or --partner)"
[ "$HELD" = 1 ] && { [ -n "$F4MP_RIG_OWNER" ] && [ "$OWNER" = "$F4MP_RIG_OWNER" ] || die "--held: export F4MP_RIG_OWNER as the name the rig was taken with (and --owner, if given, the same)"; }

. "$RIG_DIR/assert.sh"
. "$RIG_DIR/crashlib.sh"
. "$RIG_DIR/guard.sh"
. "$RIG_DIR/extra.sh"
. "$RIG_DIR/testmod.sh"
. "$RIG_DIR/rigops.sh"
[ "$HELD" = 1 ] || [ "$FETCH_ONLY" = 1 ] || [ -f "$STAGE/rigq.sh" ] || die "no rigq.sh in $STAGE: the rig can't be taken"

# rel_verify <version>: that release's zip (fetched from GitHub when the stage lacks it) checked against its releases.lock line and
# GitHub's own digest of the asset, and its PDB against the lock when the stage has one. Sets RV_ZIP, RV_PDB (empty: none locked
# here), RV_DLL_SHA, RV_PDB_SHA; dies on any mismatch. Before the rig is taken, for the release put back and for --release.
rel_verify() {
	local v=$1 dir line zs x
	dir="$STAGE/releases/$v"; RV_ZIP="$dir/F4Multiplayer-$v.zip"
	RV_PDB=$(ls "$dir"/F4Multiplayer-"$v"*.pdb 2>/dev/null | head -1)
	line=$(grep -E "^$v " "$RIG_DIR/releases.lock")
	[ -n "$line" ] || die "tools/rig/releases.lock has no line for $v: a release goes on the rig only by its line there"
	zs=$(grep -oE 'zip=[0-9a-f]{64}' <<<"$line" | cut -d= -f2); RV_DLL_SHA=$(grep -oE 'dll=[0-9a-f]{64}' <<<"$line" | cut -d= -f2)
	RV_PDB_SHA=$(grep -oE 'pdb=[0-9a-f]{64}' <<<"$line" | cut -d= -f2)
	if [ ! -f "$RV_ZIP" ]; then   # this repository's own release asset, checked against the lock and GitHub's digest below
		mkdir -p "$dir" && gh release download "v$v" -p "F4Multiplayer-$v.zip" -D "$dir" >/dev/null 2>&1
		[ -f "$RV_ZIP" ] || die "release $v is not in the stage and could not be fetched from GitHub: $RV_ZIP"
	fi
	[ "$(sha_host "$RV_ZIP")" = "$zs" ] || die "$RV_ZIP is not the locked $v zip (sha256 $(sha_host "$RV_ZIP"), want $zs)"
	x=$(gh api "repos/{owner}/{repo}/releases/tags/v$v" -q ".assets[] | select(.name == \"F4Multiplayer-$v.zip\") | .digest")
	[ "$x" = "sha256:$zs" ] || die "GitHub's digest of the v$v zip is '${x:-none}', not the locked sha256:$zs"
	if [ -n "$RV_PDB" ] && [ -n "$RV_PDB_SHA" ]; then
		[ "$(sha_host "$RV_PDB")" = "$RV_PDB_SHA" ] || die "$RV_PDB is not the locked $v PDB (want $RV_PDB_SHA)"
	else
		RV_PDB=""   # no locked PDB here (it is never published): the release goes on without one, said
	fi
}
# rel_extract <zip> <dir>: the zip unpacked there; prints the folder that holds its F4SE/Plugins (the zip's Data layout, at any depth)
rel_extract() {
	local x d=$2; mkdir -p "$d"
	/c/Windows/System32/tar.exe -xf "$(cygpath -w "$1")" -C "$(cygpath -w "$d")" 2>/dev/null
	x=$(find "$d" -path '*F4SE/Plugins/F4Multiplayer.dll' 2>/dev/null | head -1); [ -n "$x" ] && d=${x%/F4SE/Plugins/F4Multiplayer.dll}
	echo "$d"
}

# the release put back afterwards: checked here, before the rig is taken, against releases.lock and GitHub's own digest -------------------
rel_verify "$RESTORE"
REL_DIR="$STAGE/releases/$RESTORE"; REL_ZIP=$RV_ZIP; REL_PDB=$RV_PDB; REL_DLL_SHA=$RV_DLL_SHA; REL_PDB_SHA=$RV_PDB_SHA

# the build: only a build.yml run's, whose files have the hashes that run printed in its own log; or, with --release, a locked release ----
BUILD_SAID=""
get_build() {
	local cross sha branch author owner run dir t0 wd wp hd hp path concl event hrepo title
	# Only the repository owner's own pull requests run on the rig: a build from anyone else's is never fetched, whatever branch it is on
	owner=$(gh repo view --json owner -q .owner.login)
	[ -n "$owner" ] || die "gh could not read the repository's owner"
	if [ -n "$RUN_ID" ]; then
		read -r path concl event hrepo sha title < <(gh api "repos/{owner}/{repo}/actions/runs/$RUN_ID" -q '"\(.path) \(.conclusion) \(.event) \(.head_repository.full_name) \(.head_sha) \(.display_title)"')
		[ "$path" = .github/workflows/build.yml ] || die "run $RUN_ID is no build.yml run (${path:-gh could not read it})"
		[ "$concl" = success ] || die "run $RUN_ID did not succeed (conclusion '${concl:-none}')"
		[ "$hrepo" = "$(gh repo view --json nameWithOwner -q .nameWithOwner)" ] || die "run $RUN_ID ran on another repository's code ($hrepo)"
		# a --build run is dispatched from main with the commit as its ref: the commit it built is in its name, "Build <commit>"
		[ "$event" = workflow_dispatch ] && [[ $title =~ ^Build\ ([0-9a-f]{40})$ ]] && sha=${BASH_REMATCH[1]}
		[[ $sha =~ ^[0-9a-f]{40}$ ]] || die "run $RUN_ID: the commit it built could not be read"
		# the commit must be in a pull request the owner opened from this repository (no fork)
		PLAN_PR=$(gh api "repos/{owner}/{repo}/commits/$sha/pulls" -q ".[] | select(.user.login == \"$owner\" and .head.repo.full_name == .base.repo.full_name) | .number" | head -1)
		[ -n "$PLAN_PR" ] || die "run $RUN_ID built ${sha:0:10}, which is in no pull request the repository's owner opened from this repository: the rig runs only the owner's own pull requests"
		run=$RUN_ID; load_log "$run"; [ -n "$(log_hash dll)" ] || die "run $run printed no hashes (it predates that step)"
	else
		read -r cross sha branch author < <(gh pr view "$PLAN_PR" --json isCrossRepository,headRefOid,headRefName,author -q '"\(.isCrossRepository) \(.headRefOid) \(.headRefName) \(.author.login)"')
		[ -n "$sha" ] || die "gh could not read PR #$PLAN_PR"
		[ "$cross" = false ] || die "PR #$PLAN_PR comes from a fork: the rig runs only the owner's own pull requests"
		[ "$author" = "$owner" ] || die "PR #$PLAN_PR was opened by '${author:-?}', not by the repository's owner ('${owner:-?}'): the rig runs only the owner's own pull requests"
		run=$(gh run list --workflow build.yml --branch "$branch" --limit 40 --json databaseId,headSha,conclusion -q "[.[] | select(.headSha == \"$sha\" and .conclusion == \"success\")][0].databaseId // empty")
		[ -n "$run" ] && load_log "$run" && [ -z "$(log_hash dll)" ] && { echo "runplan: run $run printed no hashes (it predates that step)"; run=""; }
		# a --build run is dispatched from main with the commit as its ref: found by its name, "Build <commit>"
		[ -n "$run" ] || run=$(gh run list --workflow build.yml --event workflow_dispatch --limit 40 --json databaseId,displayTitle,conclusion -q "[.[] | select(.displayTitle == \"Build $sha\" and .conclusion == \"success\")][0].databaseId // empty")
		[ -n "$run" ] && load_log "$run" && [ -z "$(log_hash dll)" ] && { echo "runplan: run $run printed no hashes (it predates that step)"; run=""; }
		if [ -z "$run" ]; then
			[ "$BUILD" = 1 ] || die "no successful build of PR #$PLAN_PR's head ${sha:0:10} that printed its hashes: run again with --build, or: gh workflow run build.yml -f ref=$sha"
			t0=$(date -u +%Y-%m-%dT%H:%M:%SZ)
			gh workflow run build.yml -f ref="$sha" || die "gh could not start the build"
			for i in $(seq 1 20); do sleep 6; run=$(gh run list --workflow build.yml --event workflow_dispatch --limit 10 --json databaseId,displayTitle,createdAt -q "[.[] | select(.displayTitle == \"Build $sha\" and .createdAt >= \"$t0\")][0].databaseId // empty"); [ -n "$run" ] && break; done
			[ -n "$run" ] || die "the build started, but its run was not found"
			echo "runplan: building ${sha:0:10} (run $run), about 20 minutes"
			gh run watch "$run" --exit-status --interval 60 >/dev/null || die "the build failed: gh run view $run --log-failed"
		fi
	fi
	dir="$STAGE/builds/run$run"
	[ -n "$(find "$dir" -name F4Multiplayer.dll 2>/dev/null | head -1)" ] || gh run download "$run" -D "$dir" >/dev/null || die "the build's artifact could not be downloaded (run $run; artifacts are kept 7 days: --build makes a new one)"
	DLL=$(find "$dir" -name F4Multiplayer.dll | head -1); PDB=$(find "$dir" -name F4Multiplayer.pdb | head -1)
	[ -f "$DLL" ] && [ -f "$PDB" ] || die "run $run's artifact holds no F4Multiplayer.dll and .pdb"
	# the hash lock: the files must be the ones the build made, by the hashes it printed in its own log
	load_log "$run"; wd=$(log_hash dll); wp=$(log_hash pdb); hd=$(sha_host "$DLL"); hp=$(sha_host "$PDB")
	[ -n "$wd" ] && [ "$hd" = "$wd" ] || die "REFUSED: the downloaded DLL's sha256 $hd is not the $wd run $run printed for the DLL it built"
	[ -n "$wp" ] && [ "$hp" = "$wp" ] || die "REFUSED: the downloaded PDB's sha256 $hp is not the $wp run $run printed for the PDB it built"
	mkdir -p "$(dirname "$DLL_LOCK")"
	grep -qE "^$hd " "$DLL_LOCK" 2>/dev/null || echo "$hd dll run=$run commit=$sha pr=$PLAN_PR $(date -u +%FT%TZ)" >> "$DLL_LOCK"
	grep -qE "^$hp " "$DLL_LOCK" 2>/dev/null || echo "$hp pdb run=$run commit=$sha pr=$PLAN_PR $(date -u +%FT%TZ)" >> "$DLL_LOCK"
	BUILD_SAID="PR #$PLAN_PR at ${sha:0:10} (CI run $run, hashes as it printed them)"
	BUILD_SHA=$hd
}
[ "$PLAN_BOTS" = " " ] || [ -n "$PARTNER_DIR" ] || die "the plan has a bot: it needs --partner (a CI build prints no hash of its F4MPBot.exe, and a release has none)"
BOT_EXE=""
if [ -n "$TEST_REL" ]; then
	rel_verify "$TEST_REL"; TR_ZIP=$RV_ZIP; TR_PDB=$RV_PDB; BUILD_SHA=$RV_DLL_SHA
	[ -n "$BUILD_SHA" ] || die "tools/rig/releases.lock's line for $TEST_REL has no dll="
	BUILD_SAID="release $TEST_REL (its zip checked against releases.lock and GitHub's digest)"
elif [ -n "$PARTNER_DIR" ]; then
	# A build the owner's other PC made of a pushed commit (the owner's call, 2026-12-20: iteration without waiting on CI;
	# releases still come only from CI). The commit must be on GitHub in one of the owner's own PRs (no fork), and the DLL
	# must have the sha256 its builder sent with it; it is written to the lock as partner=, so rigops installs it.
	owner=$(gh repo view --json owner -q .owner.login); [ -n "$owner" ] || die "gh could not read the repository's owner"
	PLAN_PR=$(gh api "repos/{owner}/{repo}/commits/$PARTNER_COMMIT/pulls" -q ".[] | select(.user.login == \"$owner\" and .head.repo.full_name == .base.repo.full_name) | .number" | head -1)
	[ -n "$PLAN_PR" ] || die "--commit ${PARTNER_COMMIT:0:10} is in no pull request the repository's owner opened from this repository (pushed?)"
	DLL=$(find "$PARTNER_DIR" -name F4Multiplayer.dll | head -1); PDB=$(find "$PARTNER_DIR" -name F4Multiplayer.pdb | head -1)
	[ -f "$DLL" ] && [ -f "$PDB" ] || die "--partner $PARTNER_DIR holds no F4Multiplayer.dll and .pdb"
	hd=$(sha_host "$DLL"); hp=$(sha_host "$PDB")
	[ "$hd" = "$PARTNER_SHA" ] || die "REFUSED: the partner DLL's sha256 $hd is not the $PARTNER_SHA its builder sent"
	# only the DLL decides what is tested; another build's PDB would make this run's crash logs name wrong functions
	x=$(find "$PARTNER_DIR" -name BUILD.txt | head -1); [ -z "$x" ] || x=$(tr -d '\r' < "$x" | grep -i 'pdb' | grep -oiE '[0-9a-f]{64}' | head -1)
	[ -z "$x" ] || [ "${x,,}" = "$hp" ] || echo "runplan: WARNING: the PDB's sha256 $hp is not the one BUILD.txt names (${x,,}): a crash log of this run would be read wrong"
	mkdir -p "$(dirname "$DLL_LOCK")"
	grep -qE "^$hd " "$DLL_LOCK" 2>/dev/null || echo "$hd dll partner commit=$PARTNER_COMMIT pr=$PLAN_PR $(date -u +%FT%TZ)" >> "$DLL_LOCK"
	grep -qE "^$hp " "$DLL_LOCK" 2>/dev/null || echo "$hp pdb partner commit=$PARTNER_COMMIT pr=$PLAN_PR $(date -u +%FT%TZ)" >> "$DLL_LOCK"
	BUILD_SAID="PR #$PLAN_PR at ${PARTNER_COMMIT:0:10} (partner build, sha256 as its builder sent it)"
	if [ "$PLAN_BOTS" != " " ]; then
		BOT_EXE=$(find "$PARTNER_DIR" -name F4MPBot.exe | head -1); [ -f "$BOT_EXE" ] || die "the plan has a bot, and --partner $PARTNER_DIR holds no F4MPBot.exe"
		bot_named "$PARTNER_DIR" "$BOT_EXE" || die "REFUSED: BUILD.txt names no F4MPBot.exe with the sha256 of the one beside it"
	fi
	BUILD_SHA=$hd
else
	get_build
fi
[ -z "$EXTRA_SPEC" ] || { extra_fetch "$EXTRA_SPEC"; BUILD_SAID="$BUILD_SAID, with $EXTRA_SAID"; }
if [ "$FETCH_ONLY" = 1 ]; then echo "runplan: fetched and checked: $BUILD_SAID, DLL sha256 $BUILD_SHA; the release put back after, $RESTORE, checked"; exit 0; fi

# the rig ---------------------------------------------------------------------------------------------------------------------------------
if [ "$HELD" = 1 ]; then   # the caller took it (baseline.sh, for two runs in a row); it frees it too
	export F4MP_RIG_OWNER=$OWNER
	rig_guard || die "--held, but the rig is not held as '$OWNER' (above)"
	LOCKED=0; FREED="rig kept for its holder, $OWNER (--held)"
else
	bash "$STAGE/rigq.sh" take "$OWNER" || die "the rig could not be taken"
	export F4MP_RIG_OWNER=$OWNER
	LOCKED=1
fi
HELD_DIR=""; STARTED=0; INSTALLED=0; EXTRA_IN=0; TESTMOD_IN=0; BACKED=""; FINISHED=0; T_START=$SECONDS
if [ -n "$OUT_DIR" ]; then mkdir -p "$OUT_DIR" || die "--out: $OUT_DIR could not be made"; A_OUT=$(cd "$OUT_DIR" && pwd); fi
a_init "plan-$PLAN_NAME"
trap 'record FAIL "run interrupted" "stopped by a signal before the end: the checks after it were not made"; exit 130' INT TERM HUP
trap finish EXIT
mkdir -p "$A_OUT/ctx"; NOTES="$A_OUT/notes.txt"; : > "$NOTES"
echo "runplan: $PLAN_NAME, $BUILD_SAID, DLL sha256 $BUILD_SHA" | tee "$A_OUT/build.txt"

# (without the random id the game writes itself on its first start: nobody's setting)
ini_hashes() {  # each machine's Fallout4*.ini, "who name sha256"
	local f; for f in "$(dirname "$HOST_F4SE")"/Fallout4*.ini; do [ -f "$f" ] && echo "host $(basename "$f") $(grep -av '^uPersistentUuidData' "$f" | sha256sum | cut -d' ' -f1)"; done
	vmssh "Get-ChildItem -LiteralPath '$(_vm_win "$(dirname "$VM_F4SE")")' -Filter 'Fallout4*.ini' | ForEach-Object { 'vm ' + \$_.Name + ' ' + (Get-FileHash -Algorithm SHA256 -LiteralPath \$_.FullName).Hash.ToLower() }"
}

# ---- the steps' actions ---------------------------------------------------------------------------------------------------------------
declare -A WSTART WCUR RUN_SIZE RUN_FIRST
STEP=""; STOPPED=""; LAST_REPLY=""; LAST_RC=""
win() {  # win <who>: the step's window of that game's log now, to $A_OUT/win-<who>.txt (prints the path)
	dc "$1" "log flush" >/dev/null
	local f; f=$(log_delta_file "$1")
	tail -n +"$((${WSTART[$1]:-0} + 1))" "$f" > "$A_OUT/win-$1.txt"; echo "$A_OUT/win-$1.txt"
}
_ctx_keep() {  # the failure's log lines to ctx/<n>.txt; echoes " [ctx n]" (counted from the files: it runs in a subshell)
	[ -n "$EV_CTX" ] || return 0
	local n; n=$(( $(ls "$A_OUT/ctx" | wc -l) + 1 )); sed "s/^/$1 /" <<<"$EV_CTX" > "$A_OUT/ctx/$n.txt"; echo " [ctx $n]"
}
_label() { [ -n "$2" ] && { echo "$2"; return; }; local s="$1"; [ ${#s} -gt 70 ] && s="${s:0:67}..."; echo "$s"; }
check_log() {  # check_log <who> <label> <mode> <args...>
	local who=$1 label=$2 m=$3; shift 3
	local f; f=$(win "$who")
	evalw "$f" "$m" "$@"
	if [ "$EV_OK" = 1 ]; then pass "$who: $label" "$EV_WHY"; else fail_mod "$who: $label" "$EV_WHY$(_ctx_keep "$who")"; fi
}
check_counter() {  # check_counter <who> <label> <name[/k]> <op> <n>
	local who=$1 label=$2 name=${3%%/*} k="" v; [[ $3 == */* ]] && k=${3#*/}
	ns "$who"; v=$(nsf "$who" "$name"); [ -n "$k" ] && v=$(part "$v" "$k")
	echo "${NS[$who]}" > "$A_OUT/netstatus-$who-$STEP.txt"
	if [ -z "$v" ]; then fail "$who: $label" "no $name= in net status (some counters print only once the friend has moved this session)"; return; fi
	if ! is_num "$v"; then fail "$who: $label" "$name=$v is no number"; return; fi
	if awk -v a="$v" -v b="$5" "BEGIN{exit !(a $4 b)}"; then pass "$who: $label" "$name=$v"; else fail "$who: $label" "$name=$v, want $4 $5"; fi
}
_pos() { local p; p=$(dc "$1" pos); echo "$(field "$p" x) $(field "$p" y)"; }
walk_to() {  # walk_to <who> <x> <y> [speed] [radius] [timeout]: walkto.sh; when stuck, a side step of 500 units and on again (twice)
	local who=$1 x=$2 y=$3 sp=${4:-1} r=${5:-60} to=${6:-120} side out
	for side in 0 1 -1; do
		if [ "$side" != 0 ]; then
			out=$(awk -v a="$(_pos "$who")" -v x="$x" -v y="$y" -v s="$side" 'BEGIN{split(a,p," "); dx=x-p[1]; dy=y-p[2]; l=sqrt(dx*dx+dy*dy); if (l<1) l=1; printf "%d %d", p[1]-dy/l*500*s, p[2]+dx/l*500*s}')
			bash "$RIG_DIR/walkto.sh" "$who" $out "$sp" 80 60 >/dev/null 2>&1
		fi
		if bash "$RIG_DIR/walkto.sh" "$who" "$x" "$y" "$sp" "$r" "$to" > "$A_OUT/walk.txt" 2>&1; then dc "$who" "pad unplug" >/dev/null; return 0; fi
	done
	dc "$who" "pad unplug" >/dev/null; return 1
}
stop_step() { STOPPED=$1; echo "  (the rest of step $STEP is not run: $1)"; }
walk_failed() {  # walk_failed <who> <label> <soft 0|1>: a walk that never arrived stops the step, or with soft only says so
	if [ "$3" = 1 ]; then warn "$1: $2" "never arrived (soft: the step goes on from where it stopped): $(tail -1 "$A_OUT/walk.txt")"
	else setup_fault "$1: $2" "never arrived: $(tail -1 "$A_OUT/walk.txt")"; stop_step "a walk did not arrive"; fi
}
step_close() {
	[ -n "$STEP" ] || return 0
	[ "$STEP" = final ] && return 0   # its lines were each step's, already checked there
	bots_check
	trace_close "$STEP"
	local w; for w in host vm; do log_check "$w" "$STEP"; cp -f "$A_OUT/logdelta-$w.txt" "$A_OUT/step-$STEP-$w.log" 2>/dev/null; done   # each step's lines kept: the next step fetches over logdelta
}
step_open() {  # step_open <name> [final]
	step_close; STEP=$1; STOPPED=""; section "$1"
	WSTART[host]=0; WSTART[vm]=0; WCUR[host]=0; WCUR[vm]=0
	if [ "$2" = final ]; then MARK_SIZE[host]=${RUN_SIZE[host]}; MARK_FIRST[host]=${RUN_FIRST[host]}; MARK_SIZE[vm]=${RUN_SIZE[vm]}; MARK_FIRST[vm]=${RUN_FIRST[vm]}
	else trace_open; dc host "log flush" >/dev/null; dc vm "log flush" >/dev/null; log_mark host; log_mark vm; fi
}

LOAD_BEGINS=12   # seconds a console load gets to begin, before it is sent again
# talk_step <who> pick <regex> <seconds> <label>: waits till the conversation takes an answer, presses the pad's button of the one
# answer that matches, and checks the talk went on. <who> over <seconds>: waits till it has ended.
# A conversation that never takes an answer, or a press it does not take, is a FAIL. An answer that isn't offered is the plan's (RIG)
# The game shows the answers only while the speaker's face is in view (no answer is taken before): a speaker who walks on, or the idle
# camera, hides them. Then the player ends the idle camera with the look stick and turns to the speaker, as somebody with a mouse would
_talk_read() { local f n; f=$(win "$1"); n=$(wc -l < "$f"); dc "$1" "gfx DialogueMenu root.Menu_mc.FadeHolder_mc 5" >/dev/null; sleep 1; f=$(win "$1"); tail -n +$((n + 1)) "$f" | talk_wheel; }
_talk_face() {  # _talk_face <who> <the dialogue reply>: nobody talks and still no answer is asked for
	local sp; sp=$(sed -nE 's/.* speaker=([0-9A-F]{8}).*/\1/p' <<<"$2")
	dc "$1" controls | grep -q 'camera=1$' && { dc "$1" 'pad stick r 0.6 0 150' >/dev/null; sleep 0.5; }
	[ -n "$sp" ] && [ "$sp" != 00000000 ] && { dc "$1" "turnto $sp 250 3" >/dev/null; echo "  $1 turns to $sp: the answers were not shown"; sleep 0.5; }
}
talk_step() {
	local who=$1 what=$2 re=$3 s=$4 lab=$5 t got wheel one rc b hid=0
	if [ "$what" = over ]; then
		s=${3:-60}; t=$((SECONDS + s)); echo "  wait up to $s s for $who's conversation to end"
		while got=$(dc "$who" dialogue); do
			[[ $got == *dialogueMenu=false* && $got == *playerScene=00000000* ]] && { pass "$who: $(_label "the talk is over" "$lab")"; return; }
			[ $SECONDS -lt $t ] || break; sleep 1
		done
		fail_mod "$who: $(_label "the talk is over" "$lab")" "still in it after $s s: ${got:0:200}"; stop_step "a conversation did not end"; return
	fi
	s=${s:-60}; t=$((SECONDS + s)); echo "  $who picks /$re/"
	until got=$(dc "$who" dialogue); [[ $got == *allowInput=true* ]]; do
		[ $SECONDS -lt $t ] || { fail_mod "$who: $(_label "talk pick $re" "$lab")" "no answer was asked for in $s s: ${got:0:600}"; stop_step "a conversation never took an answer"; return; }
		[[ $got == *dialogueMenu=true* && ( $got == *" shown=false"* || $got == *" talking=false"* ) ]] && hid=$((hid + 1)) || hid=0
		[ $hid -gt 0 ] && [ $((hid % 3)) = 0 ] && _talk_face "$who" "$got"
		sleep 1
	done
	wheel=$(_talk_read "$who"); [ -n "$wheel" ] || { sleep 1; wheel=$(_talk_read "$who"); }
	one=$(talk_choose "$re" <<<"$wheel"); rc=$?
	[ $rc = 0 ] || { setup_fault "$who: $(_label "talk pick $re" "$lab")" "$([ $rc = 2 ] && echo "more than one answer matches" || echo "not offered"): $(talk_said <<<"$wheel")"; stop_step "the answer was not to be picked"; return; }
	b=${one%%$'\t'*}
	dc "$who" "pad button $b 120" >/dev/null
	for t in 1 2 3 4 5 6 7 8 9 10; do sleep 0.4; got=$(dc "$who" dialogue); [[ $got == *allowInput=true* ]] || break; done
	# still asking: the next answers may be up already
	if [[ $got != *allowInput=true* ]] || [ "$(_talk_read "$who")" != "$wheel" ]; then pass "$who: $(_label "talk pick $re" "$lab")" "'${one#*$'\t'}' with the pad's $b, of: $(talk_said <<<"$wheel")"
	else fail_mod "$who: $(_label "talk pick $re" "$lab")" "the pad's $b on '${one#*$'\t'}' was not taken: ${got:0:200}"; stop_step "a press was not taken"; fi
}
# agree_step <quest> <seconds> <except> <label>: both games have the same stages done and the same objectives, within that long
agree_step() {
	local q=$1 s=$2 ex=$3 lab=$4 t d rc; t=$((SECONDS + s)); echo "  up to $s s for both games to agree on $q"
	while :; do
		d=$(quest_differs "$(dc host "stages $q")" "$(dc vm "stages $q")" "$(dc host "objectives $q")" "$(dc vm "objectives $q")" "$ex"); rc=$?
		[ $rc = 0 ] && { pass "$(_label "both games agree on $q" "$lab")" "$(dc host "stages $q" | grep -oE 'done\([0-9]+\)=[^ ]*')"; return; }
		[ $SECONDS -lt $t ] || break; sleep 1
	done
	if [ $rc = 2 ]; then setup_fault "$(_label "both games agree on $q" "$lab")" "$d"; stop_step "a quest could not be read"
	else fail_mod "$(_label "both games agree on $q" "$lab")" "after $s s: $d"; fi
}
# fight_step <who> <radius> <seconds> <label>: the player shoots the enemies within the radius with the pad's trigger, the nearest in
# sight first, and walks up to one behind a wall, until none has been there for 4 s. One enemy gets 60 s, then it is passed over and
# named. Somebody left standing is RIG: a fight the script lost says nothing about the mod. With soft nobody to fight is fine, and
# somebody left is a WARN
fight_step() {
	local who=$1 r=$2 s=$3 lab=$4 soft=${5:-0} t clear=0 skip="" ref dist los got old="" since=0 shots=0; t=$((SECONDS + s)); echo "  $who fights what is within $r for up to $s s"
	while [ $SECONDS -lt $t ]; do
		got=$(dc "$who" "enemies $r"); [[ $got == error* || -z $got ]] && { sleep 1; continue; }
		read -r ref dist los <<<"$(fight_next "$got" "$skip")"
		if [ -z "$ref" ]; then
			clear=$((clear + 1)); [ $clear -ge 4 ] || { sleep 1; continue; }
			[ -n "$old" ] || { [ "$soft" = 1 ] && { echo "  nobody there fights or is in sight: ${got:0:160}"; return; }; setup_fault "$who: $(_label "somebody within $r to fight" "$lab")" "nobody was ever in sight or fighting: ${got:0:200}"; stop_step "there was no fight"; return; }
			[ -z "$skip" ] && { pass "$who: $(_label "nobody within $r is left to fight" "$lab")" "$shots shots$([[ $got == none* ]] || echo "; calm and out of sight, left alone: ${got:0:120}")"; return; }
			break
		fi
		clear=0; [ "$ref" = "$old" ] || { old=$ref; since=$SECONDS; echo "    $ref at $dist, in sight: $los"; }
		[ $((SECONDS - since)) -lt 60 ] || { skip+="${skip:+ }$ref"; echo "    $ref still stands after 60 s: passed over"; continue; }
		if [ "$los" = true ] && [ "$dist" -le 1800 ]; then
			dc "$who" "turnto $ref 150 aim" >/dev/null; sleep 0.25; dc "$who" "pad trigger r 1 150" >/dev/null; shots=$((shots + 1)); sleep 0.35
		else bash "$RIG_DIR/walkto.sh" "$who" "$ref" 1 250 6 >/dev/null 2>&1; fi
	done
	[ "$soft" = 1 ] && { warn "$who: $(_label "nobody within $r is left to fight" "$lab")" "after $shots shots${skip:+, passed over: $skip} (soft: the step goes on): $(dc "$who" "enemies $r" | cut -c1-200)"; return; }
	setup_fault "$who: $(_label "nobody within $r is left to fight" "$lab")" "after $shots shots${skip:+, passed over: $skip}: $(dc "$who" "enemies $r" | cut -c1-200)"; stop_step "a fight did not end"
}
do_line() {  # one plan line, the words in TOK, its label in $1, where it is in $2
	local lab=$1 at=$2 d=${TOK[0]} who=${TOK[1]} w f i t got from n box
	case "$d" in
	step) step_open "${TOK[1]}"; return ;;
	final) step_open final final; return ;;
	esac
	if [ -n "$STOPPED" ]; then echo "$STEP $at" >> "$A_OUT/skipped.txt"; return; fi
	case "$d" in
	bot)
		if [ "$who" = stop ]; then
			BOT_ON="${BOT_ON/ ${TOK[2]} / }"
			bot_kill "$HELD_DIR" "${TOK[2]}" && echo "  bot ${TOK[2]} stopped" || { setup_fault "$(_label "bot ${TOK[2]} stops" "$lab")" "it still runs"; stop_step "a bot"; }
		elif bot_start "${TOK[@]:2}"; then pass "$(_label "bot ${TOK[2]} is in the session" "$lab")" "$(grep -m1 '^welcomed as player ' "${BOT_LOG[${TOK[2]}]}" | cut -d' ' -f1-4)"
		else setup_fault "$(_label "bot ${TOK[2]} is in the session" "$lab")" "$BOT_WHY"; stop_step "a bot"; fi ;;
	dc) LAST_REPLY=$(dc "$who" "${TOK[*]:2}"); echo "  $who> ${TOK[*]:2}: ${LAST_REPLY:0:160}" ;;
	need)
		got=$(dc "$who" "${TOK[2]}")
		if ! [[ $got =~ ${TOK[3]} ]] && [ "${TOK[4]}" = rejoin ]; then
			echo "  need: '${TOK[2]}' said '${got:0:120}'; the VM joins again"
			# first the light way: the VM leaves the session (dev `net leave`) and joins again, its game left running; if that join
			# fails, its game is started again: a restarted game has its own autosaves on again (setini lives only in its memory),
			# so they are turned off before anything else
			{ dc vm "net leave"; for t in $(seq 1 10); do dc vm 'net status' | grep -q 'status=joined' || break; sleep 1; done; ops_vm_join; } >> "$A_OUT/rejoin.txt" 2>&1 ||
			{ _restart_one vm && rig_autosave_off vm && _load vm "$PLAN_CELL" && ops_vm_join; } >> "$A_OUT/rejoin.txt" 2>&1 ||
				{ setup_fault "vm: rejoin" "the VM's game could not be started again, its autosaves turned off and joined (rejoin.txt)"; stop_step "the rejoin failed"; return; }
			sleep 10
			got=$(dc "$who" "${TOK[2]}")
		fi
		if [[ $got =~ ${TOK[3]} ]]; then pass "$who: $(_label "need ${TOK[2]}" "$lab")" "${got:0:160}"
		else setup_fault "$who: $(_label "need ${TOK[2]}" "$lab")" "'${TOK[2]}' said '${got:0:160}', not /${TOK[3]}/"; stop_step "a need was not met"; fi ;;
	run)
		f="$A_OUT/run-$STEP-$(date +%H%M%S).txt"; echo "  run ${TOK[*]:1}"
		bash "$RIG_DIR/${TOK[1]}" "${TOK[@]:2}" > "$f" 2>&1; LAST_RC=$?; tail -2 "$f" | sed 's/^/    /' ;;
	walk | walkrel)
		local soft=0; _soft && soft=1
		if [ "$d" = walkrel ]; then
			got=$(awk -v a="$(_pos "${TOK[2]}")" -v d="${TOK[3]}" -v b="${TOK[4]}" 'BEGIN{split(a,p," "); if (p[1]=="") exit; r=b*3.14159265/180; printf "%d %d", p[1]+sin(r)*d, p[2]+cos(r)*d}')
			[ -n "$got" ] || { setup_fault "$who: $(_label "walkrel" "$lab")" "${TOK[2]}'s position could not be read"; stop_step "a walk could not start"; return; }
			set -- $got "1" "${TOK[5]:-60}"
		else set -- "${TOK[2]}" "${TOK[3]}" "${TOK[4]}" "${TOK[5]}" "${TOK[6]}"; fi
		echo "  $who walks to $1 $2"
		walk_to "$who" "$@" || walk_failed "$who" "$(_label "walk to $1 $2" "$lab")" "$soft" ;;
	set | log)
		local name=${TOK[1]} on=${TOK[2]} re
		if [ "$d" = set ]; then got=$(dc "$on" "${TOK[3]}"); LAST_REPLY=$got; re=${TOK[4]}
		else re=${TOK[3]}; if [[ $on == bot:* ]]; then f=${BOT_LOG[${on#bot:}]-/dev/null}; else f=$(win "$on"); fi   # a bot's output is the whole of it
			 got=$(RE="$re" awk '$0 ~ ENVIRON["RE"] { l = $0 } END { print l }' "$f"); fi
		if [[ $got =~ $re ]] && [ -n "${BASH_REMATCH[1]}" ]; then
			VARS[$name]=${BASH_REMATCH[1]}; echo "  $name = ${VARS[$name]} ($on)"; echo "$STEP: $name = ${VARS[$name]} ($on)" >> "$NOTES"
		elif [ "$d" = set ]; then setup_fault "$on: $(_label "set $name" "$lab")" "'${TOK[3]}' said '${got:0:160}', not /$re/"; stop_step "a value could not be read"
		else EV_CTX=$(tail -3 "$f"); fail_mod "$on: $(_label "log $name" "$lab")" "no line /$re/ in the step's window$(_ctx_keep "$on")"; stop_step "a value could not be read"; fi ;;
	travelto)
		local soft=0; _soft && soft=1; who=${TOK[1]}
		if bash "$RIG_DIR/travelto.sh" "$who" "${TOK[2]}" "${TOK[3]:-200}" "${TOK[4]:-600}" > "$A_OUT/walk.txt" 2>&1; then :
		else walk_failed "$who" "$(_label "travelto ${TOK[2]}" "$lab")" "$soft"; fi ;;
	walkto)
		local soft=0; _soft && soft=1
		echo "  $who walks to ${TOK[2]}"
		if bash "$RIG_DIR/walkto.sh" "$who" "${TOK[2]}" "${TOK[3]:-1}" "${TOK[4]:-60}" "${TOK[5]:-120}" > "$A_OUT/walk.txt" 2>&1 ||
			bash "$RIG_DIR/walkto.sh" "$who" "${TOK[2]}" "${TOK[3]:-1}" "${TOK[4]:-60}" "${TOK[5]:-120}" > "$A_OUT/walk.txt" 2>&1; then dc "$who" "pad unplug" >/dev/null
		else dc "$who" "pad unplug" >/dev/null; walk_failed "$who" "$(_label "walkto ${TOK[2]}" "$lab")" "$soft"; fi ;;
	aim)
		# the player turned to face the reference (dev aimat: the middle of its 3D from the eye, then a little off it each try),
		# until the activate pick names it (dev crosshair). Never on it: the plan's aim is wrong, not the mod (RIG), and the step
		# stops before a press that would hit something else (a talk press on the door beside the NPC)
		local tries=${TOK[3]:-6} n nudged=0
		echo "  $who aims at ${TOK[2]}"
		for ((n = 0; n < tries; n++)); do
			got=$(dc "$who" "aimat ${TOK[2]} 300 try $n"); [[ $got == error* ]] && break
			sleep 1; got=$(dc "$who" "crosshair ${TOK[2]}"); LAST_REPLY=$got
			[[ $got == ok* ]] && break
			# two minutes without input and the game's idle camera is on, where the pick names nothing: a nudge of the stick ends it,
			# and the same try is made again (once a step's aim)
			if [ $nudged = 0 ] && [[ $got == *"aimed at nothing"* ]]; then
				nudged=1; dc "$who" "pad stick r 0.2 0 100" >/dev/null; sleep 1; n=$((n - 1)); echo "    (nothing under the crosshair: a nudge of $who's stick, in case of the idle camera)"
			fi
		done
		if [[ $got == ok* ]]; then pass "$who: $(_label "aim ${TOK[2]}" "$lab")" "try $n: ${got:0:140}"
		else setup_fault "$who: $(_label "aim ${TOK[2]}" "$lab")" "${got:0:200}"; stop_step "the crosshair never came onto ${TOK[2]}"; fi ;;
	press)
		# a press made only with the crosshair on the reference it means (dev crosshair <ref>), else refused naming what it is on
		got=$(dc "$who" "crosshair ${TOK[2]}")
		if [[ $got == ok* ]]; then LAST_REPLY=$(dc "$who" "${TOK[*]:3}"); echo "  $who> ${TOK[*]:3} (on ${TOK[2]}): ${LAST_REPLY:0:160}"
		else LAST_REPLY=$got; setup_fault "$who: $(_label "press ${TOK[2]}" "$lab")" "refused: ${got:0:200}"; stop_step "a press was not on its reference"; fi ;;
	talk) talk_step "$who" "${TOK[2]}" "${TOK[3]}" "${TOK[4]}" "$lab" ;;
	agree) agree_step "${TOK[1]}" "${TOK[2]:-20}" "${TOK[3]#except=}" "$lab" ;;
	fight) local soft=0; _soft && soft=1; fight_step "$who" "${TOK[2]}" "${TOK[3]:-120}" "$lab" $soft ;;
	wait) echo "  wait ${TOK[1]} s"; sleep "${TOK[1]}" ;;
	waitfor)
		t=$((SECONDS + ${TOK[3]%.*})); echo "  wait up to ${TOK[3]} s for $who /${TOK[2]}/"
		while :; do
			f=$(win "$who"); i=$(RE="${TOK[2]}" awk -v from="${WCUR[$who]}" 'NR > from && $0 ~ ENVIRON["RE"] { print NR; exit }' "$f")
			[ -n "$i" ] && { WCUR[$who]=$i; pass "$who: $(_label "waitfor ${TOK[2]}" "$lab")" "$(sed -n "${i}p" "$f" | cut -c1-14)"; break; }
			[ $SECONDS -lt $t ] || { EV_CTX=$(tail -3 "$f"); fail_mod "$who: $(_label "waitfor ${TOK[2]}" "$lab")" "no such line in ${TOK[3]} s$(_ctx_keep "$who")"; stop_step "what it waited for never came"; break; }
			if [ "$who" = host ]; then sleep 1; else sleep 3; fi   # the host's log is a local file; the VM's comes over scp
		done ;;
	window)
		if [ "${TOK[2]}" = reset ]; then WSTART[$who]=0; WCUR[$who]=0; return; fi
		f=$(win "$who"); i=$(RE="${TOK[3]}" awk '$0 ~ ENVIRON["RE"] { print NR; exit }' "$f")
		if [ -n "$i" ]; then WSTART[$who]=$((${WSTART[$who]} + i)); WCUR[$who]=0
		else EV_CTX=$(tail -3 "$f"); fail_mod "$who: $(_label "window after ${TOK[3]}" "$lab")" "no such line, so the checks that follow read nothing$(_ctx_keep "$who")"; WSTART[$who]=999999999; fi ;;
	load)
		# the console's load, the window in front first. The rig has seen it do nothing though the channel said ok, and "ingame=true"
		# stays true then: so the mod's own line at F4SE's pre-load is waited for, and the load is sent once more without it.
		# One way it does nothing is the game's own question. With a mod's plugin loaded, a save whose file name lacks the game's mark
		# for a modded one (any name typed in the console lacks it) isn't loaded: LoadGame (+BF9980, ID 2228040) puts up a message box
		# and loads on its first answer (+C04CE0, ID 2228145). That box is answered as a player would, with Enter
		f=$(win "$who"); from=$(wc -l < "$f"); i=""
		for n in 1 2; do
			box=""
			dc "$who" focus >/dev/null; got=$(dc "$who" "console load ${TOK[2]}"); echo "  $who loads ${TOK[2]} (try $n): ${got:0:80}"
			t=$((SECONDS + LOAD_BEGINS))
			while :; do
				f=$(win "$who"); i=$(awk -v from="$from" 'NR > from && /\] Save: loading / { print NR; exit }' "$f")
				[ -n "$i" ] || [ $SECONDS -ge $t ] && break
				if [ -z "$box" ] && grep -qE '[=,]MessageBoxMenu:' <<<"$(dc "$who" menus)"; then
					box=" (its question answered)"; dc "$who" focus >/dev/null; dc "$who" "key 0x0D 60" >/dev/null; t=$((SECONDS + LOAD_BEGINS))
					echo "$STEP: $who: console load ${TOK[2]}, try $n: the game asked in a message box, answered with Enter" >> "$NOTES"
				fi
				sleep 2
			done
			[ -n "$i" ] && break
			echo "$STEP: $who: console load ${TOK[2]}, try $n: no load began in $LOAD_BEGINS s" >> "$NOTES"
		done
		if [ -z "$i" ]; then setup_fault "$who: $(_label "load ${TOK[2]}" "$lab")" "no load began, sent twice (no 'Save: loading' in the log)"; stop_step "a load never began"; return; fi
		WCUR[$who]=$i; sleep 10
		if wait_ingame "$who" 60; then pass "$who: $(_label "load ${TOK[2]}" "$lab")" "try $n$box: $(sed -n "${i}p" "$f" | cut -c1-14)"
		else setup_fault "$who: $(_label "load ${TOK[2]}" "$lab")" "the load began, but the game wasn't back 120 s after"; stop_step "a load"; fi ;;
	coc)
		dc "$who" "console coc ${TOK[2]}" >/dev/null; sleep 6
		wait_ingame "$who" 60 || { setup_fault "$who: coc ${TOK[2]}" "not in the game 120 s after"; stop_step "coc"; } ;;
	report)
		for w in $( [ "$who" = both ] && echo host vm || echo "$who"); do
			evalw "$(win "$w")" report "${TOK[2]}"; echo "$STEP: $w $(_label "${TOK[2]}" "$lab"): $EV_WHY" >> "$NOTES"
			[ -n "$EV_CTX" ] && sed "s/^/    $w /" <<<"$EV_CTX" >> "$NOTES"
		done ;;
	expect)
		case "$who" in
		trace)  # judged as the step ends, on all of its calls
			TRACE_WANT+=("$(IFS=$'\x1e'; echo "$(_label "trace ${TOK[*]:3}" "$lab")"$'\x1e'"${TOK[*]:2}")"); return ;;
		bot:*) w=${who#bot:}; f=${BOT_LOG[$w]}   # its output since it was started
			if [ ! -f "$f" ]; then setup_fault "$who: $(_label "${TOK[2]} ${TOK[*]:3}" "$lab")" "that bot was never started"; return; fi
			evalw "$f" "${TOK[2]}" "${TOK[@]:3}"
			if [ "$EV_OK" = 1 ]; then pass "$who: $(_label "${TOK[2]} ${TOK[*]:3}" "$lab")" "$EV_WHY"; else fail_mod "$who: $(_label "${TOK[2]} ${TOK[*]:3}" "$lab")" "$EV_WHY$(_ctx_keep "$who")"; fi
			return ;;
		reply) if [[ $LAST_REPLY =~ ${TOK[2]} ]]; then pass "$(_label "reply /${TOK[2]}/" "$lab")" "${LAST_REPLY:0:120}"; else fail "$(_label "reply /${TOK[2]}/" "$lab")" "got '${LAST_REPLY:0:160}'"; fi; return ;;
		exit) if [ "$LAST_RC" = "${TOK[2]}" ]; then pass "$(_label "exit ${TOK[2]}" "$lab")" "exit $LAST_RC"; else fail_mod "$(_label "exit ${TOK[2]}" "$lab")" "exit ${LAST_RC:-none}"; fi; return ;;
		same | differ)
			local a=${VARS[${TOK[2]}]-} b=${VARS[${TOK[3]}]-} l; l=$(_label "${TOK[2]} $who ${TOK[3]}" "$lab")
			if [ -z "${VARS[${TOK[2]}]+x}" ] || [ -z "${VARS[${TOK[3]}]+x}" ]; then setup_fault "$l" "${TOK[2]} or ${TOK[3]} has no value (its set or log did not run)"
			elif { [ "$who" = same ] && [ "$a" = "$b" ]; } || { [ "$who" = differ ] && [ "$a" != "$b" ]; }; then pass "$l" "${TOK[2]}=$a ${TOK[3]}=$b"
			else fail_mod "$l" "${TOK[2]}=$a ${TOK[3]}=$b"; fi; return ;;
		esac
		for w in $( [ "$who" = both ] && echo host vm || echo "$who"); do
			if [ "${TOK[2]}" = counter ]; then check_counter "$w" "$(_label "counter ${TOK[*]:3}" "$lab")" "${TOK[3]}" "${TOK[4]}" "${TOK[5]}"
			else check_log "$w" "$(_label "${TOK[2]} ${TOK[*]:3}" "$lab")" "${TOK[2]}" "${TOK[@]:3}"; fi
		done ;;
	esac
}

timelines() {  # each `timeline <who> <regex>`: the run's lines matching it, grouped by every FFxxxxxx id they name
	local e who re w f
	for e in "${PLAN_TIMELINES[@]}"; do
		who=${e%%$'\x1e'*}; re=${e#*$'\x1e'}
		for w in $( [ "$who" = both ] && echo host vm || echo "$who"); do
			MARK_SIZE[$w]=${RUN_SIZE[$w]}; MARK_FIRST[$w]=${RUN_FIRST[$w]}; f=$(log_delta_file "$w")
			RE=$re awk '$0 ~ ENVIRON["RE"] { s = $0; while (match(s, /FF[0-9A-F]{6}/)) { id = substr(s, RSTART, 8); if (!(id SUBSEP NR in seen)) { seen[id, NR]; L[id] = L[id] $0 "\n"; c[id]++ } s = substr(s, RSTART + 8) } }
				END { for (id in c) printf "== %s (%d lines)\n%s\n", id, c[id], L[id] }' "$f" > "$A_OUT/timeline-$w.txt"
		done
	done
}

# ---- the end: always ------------------------------------------------------------------------------------------------------------------
finish() {
	local rc=$? x d h v want wantp f
	[ "$FINISHED" = 1 ] && return; FINISHED=1
	trap - INT TERM HUP
	[ -z "$HELD_DIR" ] || { [ "$STARTED" = 1 ] && bots_check; BOT_ON=" "; held_bots_stop "$HELD_DIR"; }   # first of all: nobody left in a session that is about to end
	[ "$STARTED" = 1 ] && { step_close; STEP=""; }
	if [ -n "$A_OUT" ] && [ "$INSTALLED" = 1 ]; then
		section "end"
		[ "$STARTED" = 1 ] && timelines
		x=$( { crash_names "$(crash_new "$CR_H0" "$(crash_list_host)")" | sed 's/^/host /'; crash_names "$(crash_new "$CR_V0" "$(crash_list_vm)")" | sed 's/^/vm /'; } | paste -sd' ' -)
		if [ -n "$x" ]; then fail_mod "no crash" "new crash logs: $x"; else pass "no crash" "no new crash log on either machine"; fi
	fi
	if [ -n "$A_OUT" ]; then
		section "put back"
		if [ "$INSTALLED" = 1 ]; then
			d=$(rel_extract "$REL_ZIP" "$A_OUT/restore-$RESTORE")   # the zip's Data layout, at whatever depth
			want=$REL_DLL_SHA   # releases.lock's, checked against the zip at the start; ops_installdir refuses a DLL not in a lock
			ops_installdir "$d" > "$A_OUT/restore.txt" 2>&1
			[ -n "$REL_PDB" ] && _put "$REL_PDB" F4SE/Plugins/F4Multiplayer.pdb >> "$A_OUT/restore.txt" 2>&1
			h=$(sha_host "$HOST_PLUGINS/F4Multiplayer.dll"); v=$(sha_vm "$(_vm_win "$VM_PLUGINS/F4Multiplayer.dll")")
			if [ -n "$want" ] && [ "$h" = "$want" ] && [ "$v" = "$want" ]; then pass "restore $RESTORE DLL" "${want:0:16} on both"; RESTORE_SAID="$RESTORE DLL ${want:0:12} on both"
			else fail_mod "restore $RESTORE DLL" "want ${want:-?} host ${h:-none} vm ${v:-none} (restore.txt)"; RESTORE_SAID="$RESTORE NOT put back"; fi
			if [ -n "$REL_PDB" ]; then
				wantp=$REL_PDB_SHA; h=$(sha_host "$HOST_PLUGINS/F4Multiplayer.pdb"); v=$(sha_vm "$(_vm_win "$VM_PLUGINS/F4Multiplayer.pdb")")
				if [ "$h" = "$wantp" ] && [ "$v" = "$wantp" ]; then pass "restore $RESTORE PDB" "${wantp:0:16} on both"; else fail_mod "restore $RESTORE PDB" "want $wantp host ${h:-none} vm ${v:-none}"; fi
			else warn "restore $RESTORE PDB" "no F4Multiplayer-$RESTORE*.pdb in $REL_DIR: the tested build's PDB is left beside the release's DLL"; fi
		else ops_stop > /dev/null 2>&1; fi
		if [ "$EXTRA_IN" = 1 ]; then
			ops_stop > /dev/null 2>&1
			if x=$(extra_remove 2>&1); then pass "remove $EXTRA_NAME" "off both machines"; else fail_mod "remove $EXTRA_NAME" "$x"; fi
		fi
		if [ "$TESTMOD_IN" = 1 ]; then
			ops_stop > /dev/null 2>&1
			if x=$(testmod_remove 2>&1); then pass "remove the test plugin" "off both machines, load orders back"; else fail_mod "remove the test plugin" "$x"; fi
		fi
		if [ -n "$HELD_DIR" ]; then
			ops_stop > /dev/null 2>&1   # a running game may write its ini
			if held_close "$HELD_DIR"; then pass "bots and ini" "no bot of this run runs, the host's F4Multiplayer.ini is as it was"
			else fail_mod "bots and ini" "a bot still runs, or the ini could not be put back (held/; its keeper tries again)"; fi
		fi
		if [ -n "$BACKED" ]; then
			ops_stop > /dev/null 2>&1
			(cd "$RIG_DIR" && bash backup.sh restore "$BACKED") > "$A_OUT/backup-restore.txt" 2>&1 && pass "backup restore" "$BACKED" || fail_mod "backup restore" "see backup-restore.txt"
			(cd "$RIG_DIR" && bash backup.sh check "$BACKED") > "$A_OUT/backup-check.txt" 2>&1 && pass "backup check" "nothing changed or missing" || fail_mod "backup check" "$(grep -iE 'changed|missing' "$A_OUT/backup-check.txt" | head -2 | tr '\n' ' ')(backup-check.txt)"
			ini_hashes > "$A_OUT/inis-after.txt" 2>/dev/null
			if diff -q "$A_OUT/inis-before.txt" "$A_OUT/inis-after.txt" >/dev/null; then pass "Fallout4 inis" "$(wc -l < "$A_OUT/inis-after.txt") files as before"
			else fail_mod "Fallout4 inis" "changed: $(diff "$A_OUT/inis-before.txt" "$A_OUT/inis-after.txt" | grep '^>' | cut -d' ' -f2-3 | tr '\n' ' ')"; fi
		fi
	fi
	[ "$LOCKED" = 1 ] && bash "$STAGE/rigq.sh" free "$OWNER" > /dev/null 2>&1 && FREED="rig freed"
	[ -n "$A_OUT" ] && summary
	exit "${VERDICT_RC:-$rc}"
}

summary() {
	local full="$A_OUT/summary-full.txt" verdict code r s line np nf c
	( a_summary ) > "$full" 2>&1; code=$?
	verdict=$(grep -oE 'VERDICT:? *[A-Z]+' "$full" | tail -1 | grep -oE '[A-Z]+$')
	[ -n "$verdict" ] || { [ $code = 0 ] && verdict=PASS || verdict=FAIL; }
	case "$verdict" in PASS) VERDICT_RC=0;; RIG) VERDICT_RC=3;; *) VERDICT_RC=1;; esac
	r=$A_RESULTS
	{
		echo "== runplan $PLAN_NAME: ${PLAN_TITLE:0:90}"
		echo "build: $BUILD_SAID, DLL ${BUILD_SHA:0:12}"
		echo "VERDICT: $verdict   ($(awk -F'\t' '{c[$1]++} END{printf "%d pass, %d fail, %d rig, %d warn", c["PASS"], c["FAIL"], c["RIG"]+c["RIGFAULT"], c["WARN"]}' "$r")) in $(( (SECONDS - T_START) / 60 )) min"
		echo "steps: $(awk -F'\t' '$2 != "" && $2 != "put back" { s=$2; if (!(s in seen)) { seen[s]=1; o[++n]=s } t[s]++; if ($1=="FAIL") f[s]++; if ($1 ~ /^RIG/) g[s]++ }
			END { for (i=1;i<=n;i++) { s=o[i]; printf "%s%s %s", (i>1?" · ":""), s, (f[s] ? "FAIL " f[s] "/" t[s] : g[s] ? "RIG " g[s] "/" t[s] : "ok " t[s]) } }' "$r")"
		echo "engine trace: ${TRACE_SAID_AS:-not started}"
		echo "put back: ${RESTORE_SAID:-nothing installed}; $(awk -F'\t' '$2=="put back" && $3 ~ /^(backup|Fallout4)/ { printf "%s %s · ", $3, $1 }' "$r")${FREED:-rig NOT freed: bash \$STAGE/rigq.sh free $OWNER}"
		[ -s "$A_OUT/skipped.txt" ] && echo "not run: $(wc -l < "$A_OUT/skipped.txt") plan line(s) after a stop (skipped.txt)"
		# the failures: those with log lines first (a plan's check, an [E] line), at most 6, the log lines of the first 3
		awk -F'\t' -v OFS='\t' '$1 ~ /^(FAIL|RIG|RIGFAULT)$/ { print (($4 ~ /\[ctx [0-9]+\]|text in .*logdelta-/) ? 0 : 1), NR, $0 }' "$r" | sort -t$'\t' -k1,1n -k2,2n | cut -f3- > "$A_OUT/failures.tsv"
		n=0; k=0
		while IFS=$'\t' read -r s sec name why; do
			n=$((n + 1)); [ $n -le 6 ] || continue
			echo "$s $sec / $name: ${why:0:170}" | sed -E "s/ \[ctx [0-9]+\]//; s#$A_OUT/##g; s#logdelta-(host|vm)\.txt#step-$sec-\1.log#"
			[ $k -lt 3 ] || continue
			c=$(grep -oE '\[ctx [0-9]+\]' <<<"$why" | grep -oE '[0-9]+')
			if [ -n "$c" ]; then k=$((k + 1)); head -3 "$A_OUT/ctx/$c.txt" | cut -c1-190 | sed 's/^/    /'
			elif [[ $why =~ logdelta-(host|vm)\.txt ]] && [ -f "$A_OUT/step-$sec-${BASH_REMATCH[1]}.log" ]; then
				k=$((k + 1)); grep -E '^\[[^]]*\] \[[^]]*\] \[E\] ' "$A_OUT/step-$sec-${BASH_REMATCH[1]}.log" | head -2 | cut -c1-190 | sed "s/^/    ${BASH_REMATCH[1]} /"
			fi
		done < "$A_OUT/failures.tsv"
		[ $n -gt 6 ] && echo "... and $((n - 6)) more (results.tsv)"
		[ -s "$NOTES" ] && { echo "notes:"; grep -v '^    ' "$NOTES" | head -4 | cut -c1-180 | sed 's/^/  /'; }
		echo "folder: $A_OUT (results.tsv, summary-full.txt, notes.txt$( ls "$A_OUT"/timeline-*.txt >/dev/null 2>&1 && echo ", timeline-*.txt"))"
	} | tee "$A_OUT/summary.txt"
}

# ---- go ------------------------------------------------------------------------------------------------------------------------------------
BACKED="plan-$PLAN_NAME-$(date +%Y%m%d-%H%M%S)"
(cd "$RIG_DIR" && bash backup.sh save "$BACKED") > "$A_OUT/backup-save.txt" 2>&1 || { BACKED_FAILED=1; }
if [ -n "$BACKED_FAILED" ]; then BACKED=""; rig_fault setup "backup save" "backup.sh save failed (backup-save.txt): nothing was changed"; exit 3; fi
ini_hashes > "$A_OUT/inis-before.txt" 2>/dev/null
if [ "$PLAN_BOTS" != " " ] || [ ${#PLAN_INI[@]} -gt 0 ]; then
	HELD_DIR="$A_OUT/held"
	held_open "$HELD_DIR" && held_ini "$HELD_DIR" "$HOST_INI" && keeper_start "$HELD_DIR" || { rig_fault setup "keeper" "the ini could not be kept, or the keeper did not start: nothing was changed"; exit 3; }
fi
if ! grep -qiE '^[[:blank:]]*bDevChannel[[:blank:]]*=[[:blank:]]*true' "$HOST_INI"; then
	grep -qiE '^[[:blank:]]*bDevChannel[[:blank:]]*=' "$HOST_INI" || { rig_fault setup "dev channel" "the host's F4Multiplayer.ini has no bDevChannel line to turn on"; exit 3; }
	sed -i -E 's/^([[:blank:]]*bDevChannel[[:blank:]]*=[[:blank:]]*).*/\1true/I' "$HOST_INI"   # backup.sh restore puts the file back byte for byte
fi
# A host whose file still has sQuests = story is asked once about More quests, and hosting waits for the answer: answered already here.
if grep -qiE '^[[:blank:]]*bMoreQuestsAsked[[:blank:]]*=' "$HOST_INI"; then ini_set "$HOST_INI" bMoreQuestsAsked true; else printf "\nbMoreQuestsAsked = true\n" >> "$HOST_INI"; fi
# A file from before shared storage was the default has it turned on once at the first hosting: a run keeps what the ini or the plan says.
if grep -qiE '^[[:blank:]]*bSharedStorageChosen[[:blank:]]*=' "$HOST_INI"; then ini_set "$HOST_INI" bSharedStorageChosen true; else printf "\nbSharedStorageChosen = true\n" >> "$HOST_INI"; fi
# the plan's `hostini` lines: a setting only a new session reads, set before the game starts (the same restore puts it back)
for x in "${PLAN_INI[@]}"; do
	k=${x%% *}; v=${x#* }
	# a setting newer than the ini on this machine (a mod update never writes into it): added at the end for the run
	grep -qiE "^[[:blank:]]*$k[[:blank:]]*=" "$HOST_INI" || { printf "\n%s = %s\n" "$k" "$v" >> "$HOST_INI"; warn "hostini $k" "the host's F4Multiplayer.ini had no $k line: added for this run"; }
	ini_set "$HOST_INI" "$k" "$v" || { rig_fault setup "hostini $k" "the host's F4Multiplayer.ini has not exactly one $k line"; exit 3; }
done
# the plan's `newsession`: the host's saved sessions are put aside, so its game starts one with no quest, death or container in it.
# Only the dev channel's, the one a run hosts. backup.sh save has them already, and its restore puts them back
if [ -n "$PLAN_NEWSESSION" ]; then
	mkdir -p "$A_OUT/session-aside"
	for x in "$HOST_F4SE"/F4Multiplayer.dev.*.session "$HOST_F4SE"/F4Multiplayer.dev.*.session.bak; do
		[ -e "$x" ] || continue
		cmp -s "$x" "$STAGE/backup/$BACKED/host/$(basename "$x")" && mv -f "$x" "$A_OUT/session-aside/" || { rig_fault setup "newsession" "$(basename "$x") is not in the backup, or could not be put aside"; exit 3; }
	done
fi
CR_H0=$(crash_list_host); CR_V0=$(crash_list_vm)

section "install"
INSTALLED=1
# install_release: --release's zip, every file of it as the restore puts them (ops_installdir) and its locked PDB; its DLL's hash
# checked on both machines against releases.lock's
install_release() {
	local d h v
	d=$(rel_extract "$TR_ZIP" "$A_OUT/install-$TEST_REL")
	ops_installdir "$d" || return 1
	if [ -n "$TR_PDB" ]; then _put "$TR_PDB" F4SE/Plugins/F4Multiplayer.pdb || return 1; else echo "no locked PDB of $TEST_REL in the stage: installed without one"; fi
	h=$(sha_host "$HOST_PLUGINS/F4Multiplayer.dll"); v=$(sha_vm "$(_vm_win "$VM_PLUGINS/F4Multiplayer.dll")")
	[ "$h" = "$BUILD_SHA" ] && [ "$v" = "$BUILD_SHA" ] || { echo "HASH MISMATCH F4Multiplayer.dll: want $BUILD_SHA host ${h:-none} vm ${v:-none}"; return 1; }
}
if { if [ -n "$TEST_REL" ]; then install_release; else ops_install "$DLL" "$PDB"; fi; } > "$A_OUT/install.txt" 2>&1; then pass "install" "$(grep -c . "$A_OUT/install.txt") lines; ${BUILD_SHA:0:16} on both"
else rig_fault setup "install" "$(grep -E 'MISMATCH|failed|no such' "$A_OUT/install.txt" | head -1)"; exit 3; fi
if [ -n "$EXTRA_NAME" ]; then
	# never over a copy already there: the put back would take that one off too
	x=$(extra_absent) || { rig_fault setup "install $EXTRA_NAME" "$x before the run: not overwritten (take it out by hand first)"; exit 3; }
	EXTRA_IN=1   # from here the put back takes it off again, even after a half install
	if extra_install > "$A_OUT/install-extra.txt" 2>&1; then pass "install $EXTRA_NAME" "${EXTRA_SHA:0:16} on both"
	else rig_fault setup "install $EXTRA_NAME" "$(tail -1 "$A_OUT/install-extra.txt")"; exit 3; fi
fi
if [ "$PLAN_TESTMOD" = 1 ]; then
	x=$(testmod_absent) || { rig_fault setup "the test plugin" "$x before the run: not overwritten (take it out by hand first)"; exit 3; }
	testmod_find > "$A_OUT/testmod-find.txt" || { rig_fault setup "the test plugin" "$(tail -1 "$A_OUT/testmod-find.txt")"; exit 3; }
	TESTMOD_IN=1
	if testmod_install > "$A_OUT/install-testmod.txt" 2>&1; then pass "install the test plugin" "$(tail -1 "$A_OUT/install-testmod.txt")"
	else rig_fault setup "install the test plugin" "$(tail -1 "$A_OUT/install-testmod.txt")"; exit 3; fi
fi
ops_start > "$A_OUT/start.txt" 2>&1 || { rig_fault setup "start" "$(tail -1 "$A_OUT/start.txt")"; exit 3; }
ops_join "$PLAN_CELL" > "$A_OUT/join.txt" 2>&1 || { rig_fault setup "join" "$(tail -1 "$A_OUT/join.txt")"; exit 3; }
pass "start and join" "both in $PLAN_CELL, joined"
rig_start || { rig_fault setup "rig_start" "the guard, the tunnel or the autosaves (above)"; exit 3; }
dc host "log flush" >/dev/null; dc vm "log flush" >/dev/null
log_mark host; log_mark vm
RUN_SIZE[host]=${MARK_SIZE[host]}; RUN_FIRST[host]=${MARK_FIRST[host]}; RUN_SIZE[vm]=${MARK_SIZE[vm]}; RUN_FIRST[vm]=${MARK_FIRST[vm]}
STARTED=1
# the engine trace: on for a build under test unless --no-trace, off for a release's own zip (it patches the game) unless --trace
if [ "${TRACE:-$([ -z "$TEST_REL" ] && echo 1)}" = 1 ] && [ -z "$PLAN_OWNTRACE" ] && [ "$PLAN_TRACE" != " off" ]; then trace_setup "$PLAN_COUNTED" "$PLAN_TRACE"; TRACE_SAID_AS="$(plan_trace)"
else TRACE_SAID_AS="off$([ -n "$PLAN_OWNTRACE" ] && echo ": the plan drives its own")"; fi

export PLAN_OUT=$A_OUT   # a `run` script's own files go with the run's
# Each line: its $NAMEs replaced by their values, then run. An until block runs, then asks its question at its enduntil: the
# answer not yet right and tries left, the block again from its top.
declare -A UNTIL_LEFT
i=0; UNTIL_AT=""
while [ "$i" -lt "${#PL_WORDS[@]}" ]; do
	words "${PL_WORDS[i]}"
	case "${TOK[0]}" in
	until) UNTIL_AT=$i; UNTIL_LEFT[$i]=${TOK[4]}; i=$((i + 1)); continue ;;
	enduntil)
		u=$UNTIL_AT; UNTIL_AT=""
		if [ -z "$STOPPED" ] && [ -n "$u" ]; then
			words "${PL_WORDS[u]}"
			if subst ""; then
				got=$(dc "${TOK[1]}" "${TOK[2]}"); LAST_REPLY=$got; UNTIL_LEFT[$u]=$((UNTIL_LEFT[$u] - 1))
				if [[ $got =~ ${TOK[3]} ]]; then pass "${TOK[1]}: $(_label "until ${TOK[2]}" "${PL_LABEL[u]}")" "${got:0:160}"
				elif [ "${UNTIL_LEFT[$u]}" -gt 0 ]; then echo "  until: '${TOK[2]}' said '${got:0:100}'; again (${UNTIL_LEFT[$u]} left)"; UNTIL_AT=$u; i=$((u + 1)); continue
				else fail_mod "${TOK[1]}: $(_label "until ${TOK[2]}" "${PL_LABEL[u]}")" "'${TOK[2]}' said '${got:0:160}', not /${TOK[3]}/, after ${TOK[4]} tries"; stop_step "an until ran out of tries"; fi
			else setup_fault "$(_label "until" "${PL_LABEL[u]}")" "\$$SUBST_BAD has no value (its set or log did not run)"; stop_step "a value is missing"; fi
		fi
		i=$((i + 1)); continue ;;
	esac
	if [ -z "$STOPPED" ] && ! subst ""; then
		setup_fault "${PL_AT[i]}: $(_label "${TOK[*]}" "${PL_LABEL[i]}")" "\$$SUBST_BAD has no value (its set or log did not run)"; stop_step "a value is missing"
	fi
	do_line "${PL_LABEL[i]}" "${PL_AT[i]}"
	i=$((i + 1))
done
exit 0   # finish (the EXIT trap) closes the last step, puts everything back and prints the summary
