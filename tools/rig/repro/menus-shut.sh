#!/bin/bash
# menus-shut.sh <host|vm>: says which windows are open in that game and shuts any that holds it, by the pad (a locked PC's keys do not reach its game).
# CLAIM    None: a set-up of a plan. A window left open stops the game: its player does not walk and its copies stand still.
# REPRO: NO the game runs on (exit 0). YES a window stayed open (exit 1).
cd "$(dirname "$0")" || exit 2
. ./lib.sh
REPRO_YES_EXIT=1; W=${1:-host}
open_() { dc "$W" menus | grep -oE 'open=[^ ]*' | grep -oE '[A-Za-z0-9]+Menu' | grep -vE '^(HUD|Fader|Cursor|F4MP|WorkshopMenu|PowerArmorHUD)' | sort -u | paste -sd' ' -; }
say "$W, as it is: $(dc "$W" menus | cut -c1-400)"
for b in a a b b a b; do
	m=$(open_); [ -z "$m" ] && verdict NO "$W: nothing holds the game"
	say "$W: open: $m; pad $b"; dc "$W" "pad button $b 150" >/dev/null; sleep 1.5; dc "$W" "pad unplug" >/dev/null
done
m=$(open_); [ -z "$m" ] && verdict NO "$W: nothing holds the game"
verdict YES "$W: still open: $m"
