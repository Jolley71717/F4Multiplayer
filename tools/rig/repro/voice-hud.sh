#!/bin/bash
# voice-hud.sh page <host|vm> | save | talk | suit | mictest: the voice chat Settings page, talk icon and mic test, on two games in one session
# (tools/rig/plans/1051.plan). One part a call, so the plan's steps each have their own verdict:
#   page <who>  Settings > Voice opens in that game; with Voice chat off, its other rows take no press; on again
#   save        the VM's volume and output device, picked on the page, are in the VM's ini
#   talk        the VM's player talks (dev `voice talk on`, in place of the held key): the host's heard and played counters rise,
#               the VM's talk icon is open while it transmits and stops with it; a picture of it
#   suit        the same picture in power armor (a frame placed by console, into it by a real E: steps.sh pa_get_in)
#   mictest     the VM's mic test on, the VM talking all the while: the host hears nothing more, and hears again after it
# What the VM's microphone hears is a spoken text played in the VM's own desktop session into its virtual cable (VB-CABLE,
# audiolevel/README.md), whose other end is the VM's only microphone. The HOST's microphone is never opened: that is the
# maintainer's own, so no talk, open mic or mic test is ever turned on in the host's game.
# FAIL lines are the mod's; REPRO: YES when there is one, VOID when the VM's microphone gives no sound or the menu can't be read.
# The exit code is the plan's: 0 every check passed, 1 a check failed, 2 VOID. The ini files are put back by the rig's backup.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
run_cap 600
need_session
. "$RIG/assert.sh" >/dev/null 2>&1
. "$RIG/state.sh"
. "$RIG/steps.sh"
VM_INI=${VM_INI:-$VM_GAME/Data/F4SE/Plugins/F4Multiplayer.ini}   # as backup.sh's; env.sh has none, and an empty path read as "not saved" (2026-12-21)
BAD=0
ok() { say "PASS $*"; }
bad() { say "FAIL $*"; BAD=$((BAD + 1)); }
void() { say "VOID $*"; _repro_finish; say "REPRO: VOID - $*"; exit 2; }
done_with() { _repro_finish; if [ $BAD = 0 ]; then say "REPRO: NO - every check passed"; exit 0; else say "REPRO: YES - $BAD check(s) failed"; exit 1; fi; }
quiet() { dc vm "voice talk off" >/dev/null; dc vm "mpmenu close" >/dev/null; dc host "mpmenu close" >/dev/null; speak off; }
VMS='C:\Windows\System32\WindowsPowerShell\v1.0\powershell.exe'
# speak on|off: a text spoken over and over in the VM's desktop session (the sound its microphone hears)
speak() {
	if [ "$1" = on ]; then
		cat > "$REPRO_OUT/speak.ps1" <<'PS'
Add-Type -AssemblyName System.Speech
$voice = New-Object System.Speech.Synthesis.SpeechSynthesizer
$voice.Volume = 100
$until = (Get-Date).AddSeconds(240)
while ((Get-Date) -lt $until) { $voice.Speak('This is a test of the voice chat. One, two, three, four, five, six, seven, eight, nine, ten.') }
PS
		scp -q -i "$VM_KEY" -o LogLevel=ERROR "$REPRO_OUT/speak.ps1" "$VM_SSH:C:/F4MP/voice-speak.ps1" || return 1
		vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-Speak -Exe '$VMS' -Arguments '-NoProfile -WindowStyle Hidden -File C:\\F4MP\\voice-speak.ps1'" >/dev/null
		sleep 3
	else
		vmssh "Stop-ScheduledTask -TaskName F4MP-Speak -EA 0; Unregister-ScheduledTask -TaskName F4MP-Speak -Confirm:\$false -EA 0; Remove-Item C:\\F4MP\\voice-speak.ps1 -EA 0" >/dev/null
	fi
}
# picture <name>: the VM's screen, kept in the run folder for a person to look at (nothing is judged or steered by it)
picture() {
	vmssh "& C:\\F4MP\\in-vm-run.ps1 -Name F4MP-VoiceShot -Exe '$VMS' -Arguments '-WindowStyle Hidden -NoProfile -File C:\\F4MP\\vmshot.ps1 -Out C:\\F4MP\\voice-shot.png'" >/dev/null; sleep 3
	scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/voice-shot.png" "$REPRO_OUT/$1.png" 2>/dev/null
	vmssh "Remove-Item C:\\F4MP\\voice-shot.png -EA 0; Unregister-ScheduledTask -TaskName F4MP-VoiceShot -Confirm:\$false -EA 0" >/dev/null
	[ -s "$REPRO_OUT/$1.png" ] && say "picture: $REPRO_OUT/$1.png" || say "WARN no picture $1"
}
v() { local n; n=$(field "$(dc "$1" voice)" "$2"); echo "${n:-0}"; }
# to_voice <who>: that game's menu open at Settings > Voice, or VOID
to_voice() {
	local why; _mp_fresh "$1"
	why=$(_mp_go "$1" '^Settings$' '^Voice$') || void "the $1's menu: $why; rows: $(_mp_labels "$1")"
	wait_for 5 _mp_has "$1" '^Voice chat: ' || void "the $1's Voice page has no Voice chat row: $(_mp_labels "$1")"
}
label() { _mp_labels "$1" | tr '|' '\n' | grep -E "$2" | head -1; }
vm_ini() { vmssh "Select-String -Path '$VM_INI' -Pattern '^\s*$1\s*=' | Select-Object -Last 1 | ForEach-Object { \$_.Line }" | sed -E 's/^[^=]*=[[:space:]]*//; s/[[:space:]]*$//'; }

part_page() {
	local w=$1 r a b; to_voice "$w"
	say "the $w's Voice page: $(_mp_labels "$w")"
	for r in 'Voice chat' 'Open mic' 'Hearing range' 'Voice volume' 'Talk icon' 'Spoken lines' 'Output device' 'Mic test'; do
		[ -n "$(label "$w" "^$r: ")" ] && ok "the $w's Voice page has the row '$r'" || bad "the $w's Voice page has no row '$r'"
	done
	[[ $(label "$w" '^Voice chat: ') == *On ]] || { _mp_press "$w" '^Voice chat: '; }
	_mp_press "$w" '^Voice chat: '
	wait_for 5 _mp_has "$w" '^Voice chat: Off$' && ok "the $w's Voice chat is off by its row" || { bad "the $w's Voice chat row did not turn it off: $(label "$w" '^Voice chat: ')"; return; }
	[ "$w" = vm ] && picture voice-off-greyed
	# not the Mic test and not Open mic in the host's game, in case a greyed row does take a press: its microphone stays shut
	for r in 'Talk icon' 'Spoken lines'; do
		a=$(label "$w" "^$r: "); _mp_press "$w" "^$r: "; b=$(label "$w" "^$r: ")
		[ -n "$a" ] && [ "$a" = "$b" ] && ok "the $w's greyed row takes no press: '$a'" || bad "the $w's row '$r' changed with Voice chat off: '$a' -> '$b'"
	done
	_mp_press "$w" '^Voice chat: '
	wait_for 5 _mp_has "$w" '^Voice chat: On$' && ok "the $w's Voice chat is on again" || bad "the $w's Voice chat did not come on again"
	dc "$w" "mpmenu close" >/dev/null
}
part_save() {
	local a b i
	[ "$(vmssh "Test-Path -LiteralPath '$VM_INI'")" = True ] || void "the VM's ini is not at '$VM_INI'"
	to_voice vm
	a=$(vm_ini iVoiceVolume); _mp_press vm '^Voice volume: '
	wait_for 5 _mp_has vm '^50' || void "no 50 among the volumes: $(_mp_labels vm)"
	_mp_press vm '^50'; sleep 1; b=$(vm_ini iVoiceVolume)
	[ "$b" = 50 ] && ok "the volume picked is in the VM's ini: '$a' -> '$b'" || bad "the VM's ini has iVoiceVolume='$b' after 50 was picked (before: '$a')"
	to_voice vm; [[ $(label vm '^Voice volume: ') == *50* ]] && ok "the page shows it: $(label vm '^Voice volume: ')" || bad "the page shows $(label vm '^Voice volume: ')"
	a=$(vm_ini sVoiceOutput); _mp_press vm '^Output device: '; sleep 1; b=$(vm_ini sVoiceOutput)
	[ -n "$b" ] && [ "$a" != "$b" ] && ok "the output device picked is in the VM's ini: '$a' -> '$b'" || bad "the VM's ini has sVoiceOutput='$b' after the row was pressed (before: '$a'); the row: $(label vm '^Output device: ')"
	for i in 1 2 3 4 5 6; do _mp_has vm '^Output device: System default$' && break; _mp_press vm '^Output device: '; done
	_mp_has vm '^Output device: System default$' && ok "pressed on, it comes round to the system's default" || bad "the output row never came round to the system's default: $(label vm '^Output device: ')"
	dc vm "mpmenu close" >/dev/null
}
# talking: the VM talks with its microphone hearing the text; VOID when nothing is sent
talking() {
	local s0; speak on || void "the text could not be put on the VM"
	s0=$(v vm sent); dc vm "voice talk on" >/dev/null
	_sends() { [ "$(v vm sent)" -gt "$s0" ]; }
	wait_for 20 _sends || void "the VM's microphone gives no sound (sent stays $s0): $(dc vm voice)"
}
icon() { local t; t=$(dc vm talkhud); [[ $t == *talking=true* && $t == *open=true* && $t == *noMovie=false* ]]; }
part_talk() {
	local h0 p0 h1 p1; h0=$(v host heard); p0=$(v host played); talking
	wait_for 10 icon && ok "the VM's talk icon while it talks: $(dc vm talkhud)" || bad "the VM's talk icon while it talks: $(dc vm talkhud)"
	sleep 5; picture talk-icon
	h1=$(v host heard); p1=$(v host played)
	[ "$h1" -gt "$h0" ] && ok "the host heard the VM: $h0 -> $h1 bytes" || bad "the host heard nothing: $h0 -> $h1; $(dc host voice)"
	[ "$p1" -gt "$p0" ] && ok "the host played it: $p0 -> $p1 pieces" || bad "the host played nothing: $p0 -> $p1; $(dc host voice)"
	[ "$(v host decodeErrors)" = 0 ] && ok "the host decoded all of it" || bad "decode errors on the host: $(dc host voice)"
	dc vm "voice talk off" >/dev/null
	_silent() { [[ $(dc vm talkhud) == *talking=false* ]]; }
	wait_for 5 _silent && ok "talking stopped, and the icon with it: $(dc vm talkhud)" || bad "still talking after talk off: $(dc vm talkhud)"
	h0=$(sleep 2; v host heard); sleep 4; h1=$(v host heard)
	[ "$h1" = "$h0" ] && ok "nothing more is sent after it" || bad "the host still hears the VM: $h0 -> $h1"
}
part_suit() {
	pa_in vm || pa_get_in vm "talk icon in power armor"
	pa_in vm || void "the VM's player did not get into power armor:$PA_WHY"
	sleep 4; talking
	wait_for 10 icon && ok "the VM's talk icon in power armor: $(dc vm talkhud)" || bad "the VM's talk icon in power armor: $(dc vm talkhud)"
	picture talk-icon-power-armor
}
part_mictest() {
	local h0 h1; to_voice vm; h0=$(v host heard); talking
	_mp_press vm '^Mic test: '; wait_for 5 _mp_has vm '^Mic test: On$' || { bad "the mic test did not turn on: $(label vm '^Mic test: ')"; return; }
	sleep 3; h0=$(v host heard); sleep 6; h1=$(v host heard)   # what was on its way when it turned on has come
	[ "$(field "$(dc vm voice)" recording)" = true ] && ok "the VM's microphone is open through the mic test" || bad "the VM's microphone is shut in the mic test: $(dc vm voice)"
	[ "$h1" = "$h0" ] && ok "the host hears nothing of the mic test: heard stays $h1" || bad "the host hears the VM's mic test: $h0 -> $h1"
	say "the VM's page: $(_mp_body vm)"
	[[ $(_mp_body vm) == *"Mic level:"* ]] && ok "the page shows the level" || bad "the page shows no level: $(_mp_body vm)"
	picture mic-test
	_mp_press vm '^Mic test: '; h0=$(v host heard); _heard() { [ "$(v host heard)" -gt "$h0" ]; }
	wait_for 10 _heard && ok "with the mic test off the host hears the VM again" || bad "the host hears nothing after the mic test: $(dc host voice)"
}
out_of_suit() { pa_in vm && pa_force_out vm; _pa_frames_off vm; }
on_end quiet
[ "$1" = suit ] && on_end out_of_suit
case "$1" in
page) [ "$2" = host ] || [ "$2" = vm ] || { echo "usage: voice-hud.sh page host|vm"; exit 2; }; part_page "$2" ;;
save | talk | suit | mictest) "part_$1" ;;
*) echo "usage: voice-hud.sh page host|vm, save, talk, suit or mictest"; exit 2 ;;
esac
done_with
