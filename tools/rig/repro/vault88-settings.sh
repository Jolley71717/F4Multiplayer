#!/bin/bash
# vault88-settings.sh <part>: two players and the setting of one Vault 88 experiment, the soda fountain's (DLC06E02, stages 510, 520 and
# 530; docs/DESIGN.md "Story choices that shut each other out"; common/StoryChoices.h).
#
# Parts:
#   together  The host picks the first setting and the friend the second in the same second. One of them stands in both games, the other
#             is done in neither, and the recipe's value is that setting's in both.
#   late      A setting is made, and the other player picks the third: refused, as for one who had the terminal's entries on the screen all
#             along (it takes them away after a pick). Without `together` before it, the host picks the first setting to begin with.
#
# Set-up by console, said so: the quest started in both games. A pick is the call the terminal's entry makes, by console (cqf DLC06E02 SetStage).
# The host never saves. One run for a game's start: the quest is used up.
#
# Exit 0 when all held (REPRO: NO), 1 when something did not (REPRO: YES, each one named), 2 when the scene was not reached (VOID).
cd "$(dirname "$0")" || exit 2
REPRO_NAME=vault88-settings
REPRO_OUT=${REPRO_OUT:-${PLAN_OUT:+$PLAN_OUT/vault88-settings-$1}}
. ./lib.sh
REPRO_YES_EXIT=1
run_cap 600
PART=$1
QUEST=DLC06E02
VALUE=004BF8  # DLC06RecipeUnlockSodaStationExperimental, in the quest's own plugin

BAD=""
bad() { BAD="$BAD [$1]"; say "FAIL: $1"; }
# the plugin's place in each game's load order: read, as the two can differ
_quest() { dc "$1" "quests edid:$QUEST" | grep -oE "[0-9A-F]{8} $QUEST " | head -1 | cut -c1-8; }
QH=$(_quest host); QV=$(_quest vm)
[ -n "$QH" ] && [ -n "$QV" ] || verdict VOID "Vault-Tec Workshop is not in both games (host '$QH', friend '$QV')"
quest() { if [ "$1" = host ]; then echo "$QH"; else echo "$QV"; fi; }
is_done() { dc "$1" "stages $(quest "$1")" | grep -qE "done\([0-9]+\)=([0-9]+,)*$2(,| |$)"; }
runs() { dc "$1" "quests edid:$QUEST" | grep -qE " $QUEST .*running=(true|yes|1)"; }
settings() { local s o=""; for s in 510 520 530; do is_done "$1" "$s" && o="$o$s "; done; echo "${o:-none}"; }
# the recipe's global: by its id, as the quest's stage script, which names it, isn't there to read until a stage has run
_value_id() { local q; q=$(quest "$1"); echo "${q:0:2}$VALUE"; }
value() { local id=$VH; [ "$1" = host ] || id=$VV; dc "$1" "global $id" | awk '{ print int($2) }'; }
both_have() { is_done host "$1" && is_done vm "$1"; }
same_value() { [ "$(value host)" = "$1" ] && [ "$(value vm)" = "$1" ]; }
pick() { dc "$1" "console cqf $QUEST \"Quest.SetStage\" $2" >/dev/null; }  # the script is named, or the console calls nothing
facts() { say "settings done: host $(settings host), friend $(settings vm); the recipe's value: host $(value host), friend $(value vm)"; }
# called <who> <mark>: that game saw the pick as a script's call. Without it nothing was tested
called() { rsince "$1" "$2" | grep -qE 'ChoiceAsk: .* is called for by'; }
log_of() { local g; for g in host vm; do rsince "$g" "$1" | grep 'ChoiceAsk: ' | cut -c1-220 | sed "s/^/  $g: /" | while read -r l; do say "  $l"; done; done; }

need_session
for g in host vm; do
	runs "$g" || { say "set-up: $QUEST started in the $g's game (queststart)"; dc "$g" "queststart $(quest "$g")" >/dev/null; }
	wait_for 30 runs "$g" || verdict VOID "$QUEST does not run in the $g's game"
done
VH=$(_value_id host); VV=$(_value_id vm)
for g in host vm; do value "$g" | grep -qE '^-?[0-9]+$' || verdict VOID "the recipe's value is not read in the $g's game: $(dc "$g" "global $(_value_id "$g")" | cut -c1-200)"; done

together() {
	local one two
	[ "$(settings host)$(settings vm)" = nonenone ] || verdict VOID "a setting is made already: host $(settings host), friend $(settings vm)"
	rmark host together; rmark vm together
	say "both pick: the host 510, the friend 520"
	pick host 510 & one=$!; pick vm 520 & two=$!; wait $one $two   # these two: a bare wait waits for the time cap too
	sleep 1; say "what the HUD says: host '$(rhud host)', friend '$(rhud vm)'"
	sleep 12; log_of together; facts
	for g in host vm; do
		called "$g" together || verdict VOID "the $g's pick was not seen as a script's call"
		rsince "$g" together | grep -q 'ChoiceAsk: asks (#' || verdict VOID "the $g's game never asked: the other's pick had reached it first"
	done
	case "$(settings host)/$(settings vm)" in
		"510 /510 ") same_value 1 || bad "510 is done and the recipe's value is not 1 in both games" ;;
		"520 /520 ") same_value 2 || bad "520 is done and the recipe's value is not 2 in both games" ;;
		*) bad "not one setting in both games and the other in neither" ;;
	esac
	[ -z "$BAD" ] || verdict YES "$PART:$BAD"
	verdict NO "together: $(settings host)stands in both games, the other in neither"
}

late() {
	local who other h v
	if [ "$(settings host)$(settings vm)" = nonenone ]; then
		say "set-up: the host picks 510 first"; pick host 510; wait_for 20 both_have 510 || verdict VOID "the host's 510 is not in both games"
	fi
	h=$(settings host); v=$(settings vm)
	case "$h/$v" in
		"510 /510 ") who=host ;;
		"520 /520 ") who=vm ;;
		*) verdict VOID "not one setting to begin with: host $h, friend $v" ;;
	esac
	other=$(other_game "$who"); sleep 12   # past the time the other game still counts the stage as just set for a friend
	rmark host late; rmark vm late
	say "$h is the $who's; the $other picks 530"; pick "$other" 530
	sleep 1; say "what the HUD says: host '$(rhud host)', friend '$(rhud vm)'"
	sleep 9; log_of late; facts
	called "$other" late || verdict VOID "the $other's pick was not seen as a script's call"
	[ "$(settings host)" = "$h" ] && [ "$(settings vm)" = "$h" ] || bad "the late pick changed what is done"
	same_value $(((${h%% *} - 500) / 10)) || bad "the recipe's value is not that of ${h}in both games any more"
	[ -z "$BAD" ] || verdict YES "$PART:$BAD"
	verdict NO "late: ${h}stands in both games, and the $other's 530 was refused"
}

case "$PART" in
	together | late) "$PART" ;;
	*) verdict VOID "usage: vault88-settings.sh together|late" ;;
esac
