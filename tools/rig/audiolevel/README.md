# audiolevel: did the game really make a sound?

For reports of missing voices: the plugin log says when a voice line was played (`Conversations: <speaker> says ...` at debug
level), but not whether anything came out. `audiolevel.exe` records how loud the machine's playback device is, every 100 ms,
so a rig step can line each logged voice line up with the sound the game made.

| File | What it is |
| --- | --- |
| `audiolevel.cs` | The recorder: a WASAPI loopback capture of the default playback device (COM interop, no packages). |
| `setdefault.cs` | Lists the playback devices, or makes one the default (console and multimedia roles), unmuted, at a given volume. |
| `match.sh` | Matches a recording against a plugin log: one verdict per voice line. |

## Build

No NuGet. The .NET Framework compiler on any Windows 10/11 machine (C# 5) is enough:

```
C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe /nologo /optimize /platform:x64 /out:audiolevel.exe audiolevel.cs
C:\Windows\Microsoft.NET\Framework64\v4.0.30319\csc.exe /nologo /optimize /platform:x64 /out:setdefault.exe setdefault.cs
```

Run it from PowerShell or cmd: Git Bash turns `/nologo` into a path. Never build on the host while Fallout 4 runs there.

## The recorder

```
audiolevel.exe <out file> [seconds]
```

Runs until killed, or for the given seconds. It appends one line per 100 ms window of the local clock, flushed as it goes:

```
# [10:39:19.073] audiolevel: loopback of the default render device 'CABLE Input (VB-Audio Virtual Cable)' (...), 48000 Hz, 2 ch, 32-bit float; ...
[10:41:31.900] rms=0.04677 peak=0.16788 rmsDb=-26.6 peakDb=-15.5 frames=4800
```

The time is the window's start, in the plugin log's format. `rms` and `peak` are linear (0..1 of full scale) over every
sample of every channel in the window; `rmsDb` and `peakDb` are the same in dBFS, -120.0 for silence. A loopback capture gets
no packets while nothing plays: such windows are still written, as zeros with `frames=0`. Exit codes: 1 bad arguments,
2 no playback device, 3 the capture failed (the reason is the file's last `#` line).

## The rig's VM

The VM has no sound card. It has VB-Audio's VB-CABLE driver (a virtual cable, WHQL-signed), whose `CABLE Input` is the
default playback device at 100%, unmuted; nothing is heard, but the recorder reads its mix. `audiolevel.exe` and
`setdefault.exe` are in `C:\F4MP`. A default device set again or lost is put back with, in the VM's desktop session:

```
C:\F4MP\setdefault.exe set "CABLE Input" 1.0
```

Fallout 4 opens the default device when it starts: set the device first, then start the game. The game's own master volume
(`fAudioMasterVolume` in `Fallout4Prefs.ini`, `[AudioMenu]`) scales everything; the VM keeps it at 0.2173, and the first
check raised it to 1.0 for its run (backed up and restored byte for byte), which put voices about 7 to 20 dB over the ambience.

## A rig step

1. Before the game run, start the recorder in the VM's desktop session (the programs must run there, not in the ssh session):

   ```
   vmssh "& C:\F4MP\in-vm-run.ps1 -Name F4MP-AudioLevel -Exe 'C:\F4MP\audiolevel.exe' -Arguments 'C:\F4MP\level.txt'"
   ```

2. Turn the plugin log to debug on the VM's game (dev `log level debug`, back to `info` after) and run the scene.
3. Stop it (`Stop-Process -Name audiolevel`, then `Unregister-ScheduledTask -TaskName F4MP-AudioLevel`), copy `level.txt` and
   the VM's `F4Multiplayer.log` over, and match them. Both come from the VM, so one clock:

   ```
   bash tools/rig/audiolevel/match.sh level.txt vm-F4Multiplayer.log 10:41:15 10:46:40
   [10:41:31.439] sound rise=11.7 maxRms=-26.6 maxPeak=-15.5 floor=-38.3 | 0001CA7D says 'As I live and breathe...' (reported)
      rms per 100 ms: -36 -44 -45 -46 -46 -34 -27 -27 -37 -39 -39 -36 -33
   [10:45:39.284] sound rise=15.5 maxRms=-21.5 maxPeak=-8.1 floor=-37.0 | 0001CA7D says 'Sound\Voice\Fallout4.esm\RobotMrHandy\00017AB5_1.fuz'
      rms per 100 ms: -25 -36 -28 -36 -36 -36 -34 -23 -22 -30 -33 -33 -30
   ```

A line with its subtitle in quotes is one our own engine said; a line naming a `.fuz` is a friend's line the plugin played.
The verdict is the rise of the loudest 100 ms rms, from 0.3 s before to 1 s after the line, over the median of the 3 s before:
`sound` 6 dB or more, `faint` 3 to 6, `none` under 3. Read the `none` and `faint` ones by hand: a line with a blank subtitle
(`' '`, a noise, not words) is quiet; a line that starts softly comes up later (`AFTER_MS=3000`); a conversation closed by a
test step right after a line started cuts it off; lines back to back raise each other's floor. In Sanctuary the ambience
alone reads about -37 to -45 dBFS rms with the master volume at 1.0.

The host's game is not recorded: its sound goes to the host's own speakers, which the rig leaves alone.
