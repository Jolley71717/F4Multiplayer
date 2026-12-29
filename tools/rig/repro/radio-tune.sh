#!/bin/bash
# radio-tune.sh [who] [station's name, a pattern]: tunes a game's Pip-Boy radio by the pad, as a player does (default: vm, Diamond City
# Radio). The tab whose list holds the station, its row, A. A on the station that is on switches it off, so then once more.
# Exit 0: the radio is on, on that station's row. 2: VOID, with the rows the Pip-Boy drew.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
WHO=${1:-vm}; NAME=${2:-Diamond City Radio}; PIP=root.Menu_mc.CurrentPage.List_mc
pad() { dc "$WHO" "pad $1" >/dev/null; sleep 1.2; }
rows() { rrows "$WHO" PipboyMenu "$PIP" | cut -d' ' -f2- | paste -sd'|' -; }
row_now() { rrows "$WHO" PipboyMenu "$PIP" | sed -n 's/^000000 //p' | head -1; }
shut() { local i; for i in 1 2 3; do menu_open "$WHO" PipboyMenu || return 0; pad "button b 120"; sleep 1.5; done; ! menu_open "$WHO" PipboyMenu; }
is_on() { grep -q ' on=true ' <<<"$(dc "$WHO" radio)"; }
on_end eval 'dc $WHO "pad unplug"'
run_cap 240
say "before: $(dc "$WHO" radio | cut -c1-120)"
pad "button b 120"; wait_for 6 menu_open "$WHO" PipboyMenu || { say "VOID: the Pip-Boy did not open"; exit 2; }
sleep 1.5; SEEN=""
for t in 1 2 3 4 5 6; do R=$(rows); SEEN="$SEEN [$R]"; grep -qiE "$NAME" <<<"$R" && break; pad "trigger r 1 150"; sleep 1; done
grep -qiE "$NAME" <<<"$R" || { shut; say "VOID: no tab shows '$NAME':$(cut -c1-900 <<<"$SEEN")"; exit 2; }
say "stations: $R"
for n in $(seq 1 20); do row_now | grep -qiE "$NAME" && break; pad "button down 120"; done
row_now | grep -qiE "$NAME" || { for n in $(seq 1 20); do row_now | grep -qiE "$NAME" && break; pad "button up 120"; done; }
row_now | grep -qiE "$NAME" || { shut; say "VOID: '$NAME' was never the selected row"; exit 2; }
pad "button a 120"; sleep 1; is_on || { say "A switched it off: once more"; pad "button a 120"; sleep 1; }
shut || { say "VOID: the Pip-Boy did not close"; exit 2; }
sleep 3; R=$(dc "$WHO" radio); say "after: $(cut -c1-400 <<<"$R")"; is_on || { say "VOID: the radio is off"; exit 2; }
exit 0
