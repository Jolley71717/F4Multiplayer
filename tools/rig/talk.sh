#!/bin/bash
# talk.sh: a conversation played with the pad, for the plans' `talk` step (runplan.sh sources it). Reads the answers off the
# dialogue menu's own text fields (dev gfx, whose lines land in the plugin log) and names the pad's button for each.
#
# The menu has four places, each with its own button, seen on the rig with Vault 81's intercom: Question on top is Y, Neutral on
# the left is X, Negative on the right is B, Positive below is A. It takes a press only while allowInput=true (dev dialogue):
# that comes when the speaker's line has ended.

# talk_wheel: the answers in the log lines on stdin, "<place><tab><text>" each, those shown only. The last reading of a place counts
talk_wheel() {
	tr -d '\r' | awk '
		/gfx: root\.Menu_mc\.FadeHolder_mc\./ {
			l = $0; sub(/^.*gfx: root\.Menu_mc\.FadeHolder_mc\./, "", l)
			p = l; sub(/[. ].*/, "", p)
			if (p !~ /^(Question|Neutral|Negative|Positive)$/) next
			if (l ~ "^" p " ") { shown[p] = (l ~ / visible=true /); text[p] = ""; next }
			if (l ~ "^" p "[^ ]*textField_tf " && l ~ / visible=true / && match(l, /text=\x27.*\x27 color=/)) text[p] = substr(l, RSTART + 6, RLENGTH - 14)
		}
		END { n = split("Question Neutral Negative Positive", o, " "); for (i = 1; i <= n; i++) if (shown[o[i]] && text[o[i]] != "") print o[i] "\t" text[o[i]] }'
}
talk_button() { case "$1" in Question) echo y ;; Neutral) echo x ;; Negative) echo b ;; Positive) echo a ;; esac; }
# talk_choose <regex>: the wheel's (stdin) one answer that matches, in any case, as "<button><tab><text>". 1: none does. 2: more than one
talk_choose() {
	local re=$1 place text n=0 got="" LC=${BASHOPTS}
	shopt -s nocasematch
	while IFS=$'\t' read -r place text; do [[ $text =~ $re ]] && { n=$((n + 1)); got="$(talk_button "$place")"$'\t'"$text"; }; done
	[[ :$LC: == *:nocasematch:* ]] || shopt -u nocasematch
	[ $n = 0 ] && return 1
	[ $n = 1 ] || return 2
	echo "$got"
}
# talk_said: the wheel (stdin) in a line, for a report
talk_said() { awk -F'\t' '{ printf "%s%s", (NR > 1 ? " | " : ""), $2 }'; }
