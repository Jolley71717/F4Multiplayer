#!/bin/bash
# memory-blur-friend.sh [host|vm] [near|far]: a friend's screen stays blurred after the other player goes into Kellogg's memory
# (GitHub #874). MQ203 100 starts Dr. Amari's voice-over, which sets 120; 120's IntroDone calls PauseMemoryScenes, which
# applies PausedImod (Fallout4.esm 000D51B8), the blur. Only walking into a memory or the way out (1000, FinishQuest) takes it
# off. Both stages were shared, so the friend who never sat in the lounger ran them too; 1000 is skipped in a game whose
# player isn't in the memory, so that friend stayed blurred. The fix makes 100 and 120 the memory's own (SOLO rows).
#   <sitter> (host, the default, or vm) goes into the memory; the other player is the friend.
#   near: the friend stands in the Memory Den beside the lounger; far: the friend is at Sanctuary.
# Set-up, said so where it happens:
#   - both games coc to the Memory Den (the friend to SanctuaryExt when far): console placement to reach the scene;
#   - the sitter's way in is the lounger's own stage, MQ202 300 (console setstage on the rig's test character, which never
#     did MQ202): it sets MQ203 10, whose MQ203Script.StartQuest fades out and moves the sitter into the memory, as sitting
#     in the lounger does. The memory then runs by itself (20 ... 100, 120).
# With CLIP=<seconds> the VM's screen is recorded (the friend's or the sitter's, whichever the VM is) (ffmpeg on the VM under conhost --headless, so
# no console window covers the game; no PowerShell) from the setstage on and fetched to $REPRO_OUT/clip.mp4: the blur is to be seen there, frame by frame.
# Read: the sitter's `stages 000229EA` (the memory reached 120), and the friend's QuestSync lines for MQ203 100 and 120:
# "set ... stage 100/120" is the bug's path, "not setting ... stage 100/120: ..." the fix's.
# REPRO: YES when the friend's game set MQ203 100 or 120; NO when the sitter reached 120 and the friend set neither;
# VOID when the sitter's memory never reached 120 in time.
cd "$(dirname "$0")" || exit 2
. ./lib.sh
SITTER=${1:-host}; WHERE=${2:-near}; FRIEND=$(other_game "$SITTER")
MQ202=000229E9; MQ203=000229EA; DEN=${DEN:-GoodneighborTheMemoryDen}; WAIT=${WAIT:-150}
FFMPEG=${FFMPEG:-}   # the VM's ffmpeg.exe; found there when CLIP is set (Get-Command, else the winget package's)
case "$SITTER" in host|vm) ;; *) verdict VOID "usage: memory-blur-friend.sh [host|vm] [near|far]";; esac
case "$WHERE" in near|far) ;; *) verdict VOID "usage: memory-blur-friend.sh [host|vm] [near|far]";; esac
need_session

done_of() { dc "$1" "stages $MQ203" | grep -oE 'done\([0-9]+\)=[^ ]*' | cut -d= -f2; }   # the stages done, comma separated ("none")
has_stage() { tr ',' '\n' <<<"$(done_of "$1")" | grep -qx "$2"; }
cell() { field "$(dc "$1" status)" cell; }

say "set-up: coc $DEN for the sitter ($SITTER)$([ "$WHERE" = near ] && echo " and the friend ($FRIEND)" || echo "; the friend ($FRIEND) to SanctuaryExt") (console placement)"
c0=$(cell "$SITTER")
dc "$SITTER" "console coc $DEN" >/dev/null
if [ "$WHERE" = near ]; then dc "$FRIEND" "console coc $DEN" >/dev/null; else dc "$FRIEND" "console coc SanctuaryExt" >/dev/null; fi
sleep 16; wait_ingame host 40; wait_ingame vm 40
c1=$(cell "$SITTER")
[ -n "$c1" ] && [ "$c1" != "$c0" ] || verdict VOID "coc $DEN did not move the sitter (cell '$c0' -> '$c1'): set DEN= to the Memory Den's editor ID"
say "sitter in cell $c1; friend in cell $(cell "$FRIEND"); MQ203 done before: sitter '$(done_of "$SITTER")', friend '$(done_of "$FRIEND")'"
rmark "$SITTER" blur; rmark "$FRIEND" blur

if [ -n "$CLIP" ]; then
	[ -n "$FFMPEG" ] || FFMPEG=$(vmssh '$c = Get-Command ffmpeg -ErrorAction SilentlyContinue; if ($c) { $c.Source } else { (Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Gyan.FFmpeg*\*\bin\ffmpeg.exe" -ErrorAction SilentlyContinue | Select-Object -First 1).FullName }' | tr -d '\r')
	[ -n "$FFMPEG" ] || verdict VOID "CLIP is set but the VM has no ffmpeg (winget install Gyan.FFmpeg there, or set FFMPEG=)"
	vmssh "Remove-Item C:\F4MP\rec.mp4 -ErrorAction SilentlyContinue; & C:\F4MP\in-vm-run.ps1 -Name \"F4MP-Rec-\$(Get-Date -Format HHmmssfff)\" -Exe 'C:\Windows\System32\conhost.exe' -Arguments '--headless \"$FFMPEG\" -y -loglevel error -f gdigrab -framerate 30 -i desktop -t $CLIP -c:v libx264 -preset ultrafast -crf 22 -pix_fmt yuv420p C:\F4MP\rec.mp4'" >/dev/null
	say "recording the VM's screen for $CLIP s"; sleep 3
fi

say "set-up: the sitter's console setstage $MQ202 300 (the lounger's stage: sets MQ203 10, into the memory)"
dc "$SITTER" "console setstage $MQ202 300" >/dev/null
end=$((SECONDS + WAIT)); reached=""
while [ $SECONDS -lt $end ]; do
	has_stage "$SITTER" 120 && { reached=1; break; }
	sleep 5
done
say "after $((WAIT - (end - SECONDS))) s: MQ203 done, sitter '$(done_of "$SITTER")', friend '$(done_of "$FRIEND")'"
sleep 15   # what the friend's game does with 120 comes after the sitter's
friend_set=$(rsince "$FRIEND" blur | grep -E "QuestSync: set $MQ203 '[^']*' stage (100|120) " | cut -c1-220)
friend_skip=$(rsince "$FRIEND" blur | grep -E "QuestSync: not setting $MQ203 '[^']*' stage (100|120):" | cut -c1-220)
friend_any=$(rsince "$FRIEND" blur | grep -E "$MQ203" | tail -12 | cut -c1-220)
say "friend's MQ203 lines (last 12):"; while IFS= read -r l; do [ -n "$l" ] && say "  $l"; done <<<"$friend_any"
for g in "$SITTER" "$FRIEND"; do   # the paused look's clean-up after a load (a build that has it): never while the sitter is inside
	look=$(rsince "$g" blur | grep -E "MemoryLounger: Kellogg's memory's paused look" | tail -3 | cut -c1-220)
	[ -n "$look" ] && { say "$g's paused-look lines:"; while IFS= read -r l; do [ -n "$l" ] && say "  $l"; done <<<"$look"; }
done
rkeep "$SITTER" blur-sitter; rkeep "$FRIEND" blur-friend

if [ -n "$CLIP" ]; then
	for i in $(seq 1 60); do vmssh 'if ((Test-Path C:\F4MP\rec.mp4) -and -not (Get-Process ffmpeg -ErrorAction SilentlyContinue)) { "done" }' | grep -q done && break; sleep 3; done
	scp -q -i "$VM_KEY" -o LogLevel=ERROR "$VM_SSH:C:/F4MP/rec.mp4" "$REPRO_OUT/clip.mp4" 2>/dev/null && say "clip: $REPRO_OUT/clip.mp4" || say "clip: not fetched"
fi

[ -n "$friend_set" ] && verdict YES "the friend's game ($FRIEND, $WHERE) set the memory's own stage: $(head -1 <<<"$friend_set")"
[ -n "$reached" ] || verdict VOID "the sitter's memory never reached MQ203 120 in $WAIT s (done: '$(done_of "$SITTER")')"
verdict NO "the sitter reached MQ203 120 and the friend's game ($FRIEND, $WHERE) set neither 100 nor 120${friend_skip:+: $(head -1 <<<"$friend_skip")}"
