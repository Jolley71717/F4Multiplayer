# The fast lane: a feature tested on this one PC in minutes, with no rig. A local F4MPServer, the real game you have running
# (as one player), and F4MPBot as the friend (the other player), driven by a scenario in tools/fastlane/*.lane.
#
#   tools\fastlane.ps1 smoke                       # tools\fastlane\smoke.lane
#   tools\fastlane.ps1 tools\fastlane\frames.lane  # a scenario by its path
#   tools\fastlane.ps1 smoke -NoGame               # the bot and server checks only, even with a game up
#   tools\fastlane.ps1 smoke -Check                # read the scenario and say what it would do; starts nothing
#   [-Port N] [-Mode releasedbg] [-KeepLogs]
#
# What it does:
#   1. starts F4MPServer.exe on 127.0.0.1 (a free port unless -Port, --loopback-only, a session file in a temp folder);
#   2. looks for the game: its dev channel (bDevChannel = true in F4Multiplayer.ini, the token in
#      Documents\My Games\Fallout4\F4SE) answering `status` with ingame=true. Found, it points the game at the server with
#      the dev command `net connect 127.0.0.1:<port>` and waits for `net status` to say status=joined. The game must not
#      host a session of its own: bHost = false in F4Multiplayer.ini (a game hosting is told `net stophost` first, but with
#      bHost on it can't join anything else). Not found, every line that needs the game is SKIP and says so;
#   3. runs the scenario's steps, printing PASS, FAIL or SKIP for each check;
#   4. stops the bots and the server, and puts the game back on no session (`net leave`).
# The game is never started by this script: start it, load a save, then run the lane.
#
# Exit code: 0 when nothing failed (SKIPs allowed: the last line says how many game checks were skipped), 1 on a FAIL,
# 2 when the lane could not run (no build, a scenario that does not read, a server that did not start).
#
# The scenario format is the rig plan's (tools/rig/plans/README.md): one directive a line, '...' is one word ('' inside
# is one '), "-- <label>" ends a line with its name, $NAME is a value set before. docs/FASTLANE.md lists them.
[CmdletBinding(PositionalBinding = $false)]
param(
	[Parameter(Position = 0)][string]$Scenario = '',
	[int]$Port = 0,
	[string]$Mode = 'releasedbg',
	[switch]$NoGame,
	[switch]$KeepLogs,
	[switch]$Check
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$laneDir = Join-Path $PSScriptRoot 'fastlane'

if (-not $Scenario) {
	Write-Host 'Usage: tools\fastlane.ps1 <scenario> [-NoGame] [-Check] [-Port N] [-Mode releasedbg] [-KeepLogs]'
	Write-Host "Scenarios in $laneDir`:"
	Get-ChildItem $laneDir -Filter *.lane | ForEach-Object { Write-Host "  $($_.BaseName)" }
	exit 2
}
$path = $Scenario
if (-not (Test-Path $path)) { $path = Join-Path $laneDir "$Scenario.lane" }
if (-not (Test-Path $path)) { Write-Host "fastlane: no scenario $Scenario (looked for $path)"; exit 2 }

# ---- reading a scenario -----------------------------------------------------------------------------------------------------------------
# Words split on blanks, '...' one word taken as it is ('' inside it is one '): tools/rig/runplan.sh's tok. A ' opens a
# quote only at a word's start, so an apostrophe inside a word (a title's "player's") is a letter.
function Split-Words([string]$s) {
	$words = New-Object System.Collections.Generic.List[string]
	$w = ''; $q = $false; $have = $false
	for ($i = 0; $i -lt $s.Length; $i++) {
		$c = $s[$i]
		if ($q) {
			if ($c -eq "'") {
				if ($i + 1 -lt $s.Length -and $s[$i + 1] -eq "'") { $w += "'"; $i++ } else { $q = $false }
			} else { $w += $c }
		} elseif ($c -eq "'" -and -not $have) { $q = $true; $have = $true }
		elseif ($c -eq ' ' -or $c -eq "`t") { if ($have) { $words.Add($w) }; $w = ''; $have = $false }
		else { $w += $c; $have = $true }
	}
	if ($q) { return $null }
	if ($have) { $words.Add($w) }
	return , $words.ToArray()
}

# The rest of a line after a " -- " outside quotes is its label: runplan.sh's cut_label.
function Split-Label([string]$s) {
	$q = $false
	for ($i = 0; $i -lt $s.Length; $i++) {
		$c = $s[$i]
		# as Split-Words: a quote opens only at a word's start, and '' inside one is a letter
		if ($q -and $c -eq "'") { if ($i + 1 -lt $s.Length -and $s[$i + 1] -eq "'") { $i++ } else { $q = $false } }
		elseif (-not $q -and $c -eq "'" -and ($i -eq 0 -or $s[$i - 1] -match '\s')) { $q = $true }
		elseif (-not $q -and $i + 1 -lt $s.Length -and $s.Substring($i, 2) -eq '--' -and ($i -eq 0 -or $s[$i - 1] -match '\s') -and ($i + 2 -eq $s.Length -or $s[$i + 2] -match '\s')) {
			return @($s.Substring(0, $i), $s.Substring($i + 2).Trim())
		}
	}
	return @($s, '')
}

$SOURCE_RE = '^(game|server|bot:[A-Za-z0-9_-]+)$'
$AIM_RE = '^([0-9A-Fa-f]{1,8}|name:.+|\$\{?[A-Z][A-Z0-9_]*\}?)$'
# Why a line (its words) is not a well-formed directive, or ''.
function Test-Line([string[]]$t) {
	$n = $t.Count
	switch ($t[0]) {
		'title' { if ($n -lt 2) { return 'title wants text' } }
		'server' { if ($n -lt 2) { return 'server wants the server''s extra arguments' } }
		'host' { if ($n -ne 2 -or $t[1] -ne 'game') { return 'host wants game' } }
		'step' { if ($n -ne 2 -or $t[1] -notmatch '^[A-Za-z0-9_.-]+$') { return 'step wants one name (letters, digits, . _ -)' } }
		'need' { if ($n -ne 2 -or $t[1] -ne 'game') { return 'need wants game' } }
		'gate' { if ($n -ne 1) { return 'gate takes nothing' } }
		{ $_ -in 'dev', 'dc' } { if ($n -lt 2) { return 'dev wants a dev command' } }
		'set' { if ($n -ne 4 -or $t[1] -notmatch '^[A-Z][A-Z0-9_]*$' -or $t[3] -notmatch '\(') { return 'set wants <NAME> <dev command> <regex with a (group)>' } }
		'log' { if ($n -ne 4 -or $t[1] -notmatch '^[A-Z][A-Z0-9_]*$' -or $t[2] -notmatch $SOURCE_RE -or $t[3] -notmatch '\(') { return 'log wants <NAME> <game|server|bot:name> <regex with a (group)>' } }
		'bot' { if ($n -lt 2 -or $t[1] -notmatch '^[A-Za-z0-9_-]+$' -or ($n % 2) -ne 0) { return 'bot wants <name> [--flag value ...] (F4MPBot''s flags, in pairs)' } }
		'stop' { if ($n -ne 2 -or $t[1] -notmatch '^bot:[A-Za-z0-9_-]+$') { return 'stop wants bot:<name>' } }
		'wait' {
			if ($n -eq 5 -and $t[1] -eq 'until' -and $t[2] -match $SOURCE_RE -and $t[4] -match '^[0-9]+$') { return '' }
			if ($n -ne 2 -or $t[1] -notmatch '^[0-9]+(\.[0-9]+)?$') { return 'wait wants <seconds> or until <game|server|bot:name> <regex> <seconds>' }
		}
		'waitfor' { if ($n -ne 4 -or $t[1] -notmatch $SOURCE_RE -or $t[3] -notmatch '^[0-9]+$') { return 'waitfor wants <game|server|bot:name> <regex> <seconds>' } }
		'aim' { if ($n -lt 2 -or $n -gt 3 -or $t[1] -notmatch $AIM_RE -or ($n -eq 3 -and $t[2] -notmatch '^[1-9][0-9]*$')) { return 'aim wants <refHex|$NAME|name:text> [tries]' } }
		'press' { if ($n -lt 3 -or $t[1] -notmatch $AIM_RE) { return 'press wants <refHex|$NAME|name:text> <dev command...>' } }
		'expect' {
			if ($n -eq 3 -and $t[1] -eq 'reply') { return '' }
			if ($n -eq 4 -and $t[1] -eq 'log' -and $t[2] -match $SOURCE_RE) { return '' }
			if (($n -eq 6 -or $n -eq 7) -and $t[1] -eq 'engine' -and $t[2] -match $AIM_RE -and $t[3] -match '^[A-Za-z0-9_]+$' -and $t[4] -match '^(==|!=|<|<=|>|>=|~)$' -and ($n -eq 6 -or $t[6] -match '^[0-9]+$')) { return '' }
			if (($n -eq 4 -or $n -eq 5) -and $t[1] -eq 'smooth' -and $t[2] -match $AIM_RE -and $t[3] -match '^[0-9]+(\.[0-9]+)?$' -and ($n -eq 4 -or $t[4] -match '^[0-9]+$')) { return '' }
			if ($n -eq 4 -and $t[1] -eq 'exit' -and $t[2] -match '^bot:[A-Za-z0-9_-]+$' -and $t[3] -match '^[0-9]+$') { return '' }
			if ($n -eq 4 -and $t[1] -match $SOURCE_RE -and ($t[2] -eq 'has' -or $t[2] -eq 'none')) { return '' }
			if ($n -eq 6 -and $t[1] -match $SOURCE_RE -and $t[2] -eq 'count' -and $t[4] -match '^(==|!=|<|<=|>|>=)$' -and $t[5] -match '^[0-9]+$') { return '' }
			return 'expect wants reply <regex>, log <source> <regex>, engine <ref> <field> <op> <value> [seconds], smooth <ref> <max jitter> [seconds], exit bot:<name> <code>, or <source> has|none <regex>, or <source> count <regex> <op> <n>'
		}
		default { return "unknown directive '$($t[0])'" }
	}
	foreach ($w in $t) {
		try { if ($w -match '[\[\(]') { [void][regex]::new($w) } } catch { return "bad regex $w" }
	}
	return ''
}

$lines = New-Object System.Collections.ArrayList
$title = ''; $serverArgs = @(); $gameHosts = $false; $bad = 0; $steps = 0; $ln = 0
foreach ($raw in [IO.File]::ReadAllLines((Resolve-Path $path))) {
	$ln++
	if ($raw -match '^\s*(#|$)') { continue }
	$body, $label = Split-Label $raw
	$t = Split-Words $body
	if ($null -eq $t) { Write-Host "$path`:$ln`: a quote is not closed"; $bad++; continue }
	$why = Test-Line $t
	if ($why) { Write-Host "$path`:$ln`: $why"; $bad++; continue }
	if ($t[0] -in 'title', 'server', 'host') {
		if ($steps -gt 0) { Write-Host "$path`:$ln`: $($t[0]) belongs before the first step"; $bad++; continue }
		if ($t[0] -eq 'title') { $title = ($t[1..($t.Count - 1)] -join ' ') } elseif ($t[0] -eq 'host') { $gameHosts = $true } else { $serverArgs += $t[1..($t.Count - 1)] }
		continue
	}
	if ($t[0] -eq 'step') { $steps++ } elseif ($steps -eq 0) { Write-Host "$path`:$ln`: '$($t[0])' before any step"; $bad++; continue }
	# The shared format's words (docs/FASTLANE.md) on the ones run below: dev is dc, wait until is waitfor, expect log is has.
	if ($t[0] -eq 'dev') { $t[0] = 'dc' }
	if ($t[0] -eq 'wait' -and $t[1] -eq 'until') { $t = @('waitfor') + $t[2..4] }
	if ($t[0] -eq 'expect' -and $t[1] -eq 'log') { $t = @('expect', $t[2], 'has', $t[3]) }
	[void]$lines.Add([pscustomobject]@{ Words = $t; Label = $label; At = "$(Split-Path $path -Leaf):$ln" })
}
if ($steps -eq 0) { Write-Host "$path`: no steps"; $bad++ }
if ($bad) { Write-Host "fastlane: the scenario does not read ($bad above)"; exit 2 }
if ($Check) {
	Write-Host "lane $(Split-Path $path -Leaf): $title"
	foreach ($l in $lines) { if ($l.Words[0] -eq 'step') { Write-Host "  step $($l.Words[1])" } }
	Write-Host "  $steps steps, $($lines.Count - $steps) lines$(if ($serverArgs) { ', server ' + ($serverArgs -join ' ') })"
	exit 0
}

# ---- the processes ----------------------------------------------------------------------------------------------------------------------
$bin = Join-Path $root "build\windows\x64\$Mode"
$serverExe = Join-Path $bin 'F4MPServer.exe'
$botExe = Join-Path $bin 'F4MPBot.exe'
foreach ($exe in $serverExe, $botExe) {
	if (-not (Test-Path $exe)) { Write-Host "fastlane: $exe not found (build it first: xmake build -P .)"; exit 2 }
}
if ($Port -eq 7779) { Write-Host 'fastlane: port 7779 is for real sessions; pick another'; exit 2 }
if ($Port -eq 0) {
	$probe = New-Object Net.Sockets.UdpClient (New-Object Net.IPEndPoint ([Net.IPAddress]::Loopback, 0))
	$Port = $probe.Client.LocalEndPoint.Port
	$probe.Close()
}
$logDir = Join-Path ([IO.Path]::GetTempPath()) ("f4mp-fastlane-{0}-{1}" -f $Port, (Get-Date -Format 'yyyyMMdd-HHmmss'))
New-Item -ItemType Directory -Force $logDir | Out-Null

# A process with no window, its output going to a log file as it comes, in a job that kills it when this PowerShell ends
# (even killed before the finally below runs). As tools/botsoak.ps1's.
if (-not ('FastLaneChild' -as [type])) {
	Add-Type -Language CSharp -TypeDefinition @'
using System;
using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;

public class FastLaneChild
{
	public Process Process;
	StreamWriter writer;
	readonly object gate = new object();

	[StructLayout(LayoutKind.Sequential)]
	struct BasicLimits
	{
		public long PerProcessUserTimeLimit;
		public long PerJobUserTimeLimit;
		public uint LimitFlags;
		public UIntPtr MinimumWorkingSetSize;
		public UIntPtr MaximumWorkingSetSize;
		public uint ActiveProcessLimit;
		public UIntPtr Affinity;
		public uint PriorityClass;
		public uint SchedulingClass;
	}

	[StructLayout(LayoutKind.Sequential)]
	struct ExtendedLimits
	{
		public BasicLimits Basic;
		public ulong ReadOperationCount, WriteOperationCount, OtherOperationCount, ReadTransferCount, WriteTransferCount, OtherTransferCount;
		public UIntPtr ProcessMemoryLimit;
		public UIntPtr JobMemoryLimit;
		public UIntPtr PeakProcessMemoryUsed;
		public UIntPtr PeakJobMemoryUsed;
	}

	[DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)] static extern IntPtr CreateJobObject(IntPtr attributes, string name);
	[DllImport("kernel32.dll", SetLastError = true)] static extern bool SetInformationJobObject(IntPtr job, int infoClass, ref ExtendedLimits info, uint length);
	[DllImport("kernel32.dll", SetLastError = true)] static extern bool AssignProcessToJobObject(IntPtr job, IntPtr process);

	static readonly IntPtr job = CreateKillOnCloseJob();

	static IntPtr CreateKillOnCloseJob()
	{
		var handle = CreateJobObject(IntPtr.Zero, null);
		if (handle == IntPtr.Zero) return handle;
		var limits = new ExtendedLimits();
		limits.Basic.LimitFlags = 0x2000;  // JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE
		SetInformationJobObject(handle, 9, ref limits, (uint)Marshal.SizeOf(typeof(ExtendedLimits)));
		return handle;
	}

	public static FastLaneChild Start(string exe, string arguments, string log)
	{
		var run = new FastLaneChild();
		run.writer = new StreamWriter(new FileStream(log, FileMode.Append, FileAccess.Write, FileShare.ReadWrite | FileShare.Delete));
		run.writer.AutoFlush = true;
		var info = new ProcessStartInfo(exe, arguments);
		info.UseShellExecute = false;
		info.CreateNoWindow = true;
		info.RedirectStandardOutput = true;
		info.RedirectStandardError = true;
		run.Process = new Process();
		run.Process.StartInfo = info;
		run.Process.OutputDataReceived += (s, e) => run.Write(e.Data, "");
		run.Process.ErrorDataReceived += (s, e) => run.Write(e.Data, "stderr: ");
		run.Process.Start();
		if (job != IntPtr.Zero) AssignProcessToJobObject(job, run.Process.Handle);
		run.Process.BeginOutputReadLine();
		run.Process.BeginErrorReadLine();
		return run;
	}

	void Write(string line, string prefix)
	{
		if (line == null) return;
		lock (gate) { if (writer != null) writer.WriteLine(prefix + line); }
	}

	public void Close()
	{
		if (!Process.HasExited) { try { Process.Kill(); } catch (InvalidOperationException) { } }
		Process.WaitForExit();
		lock (gate) { if (writer != null) { writer.Dispose(); writer = null; } }
	}
}
'@
}

# From a byte offset when given (a log's length taken earlier), so the text before it is skipped by bytes, not by
# characters: a cut by characters went past the lines written while the game joined whenever the log held any
# non-ASCII text before. A file shorter than the offset (started again) is read whole.
function Read-Text([string]$p, [long]$fromByte = 0) {
	try {
		$fs = [IO.File]::Open($p, 'Open', 'Read', 'ReadWrite')
		if ($fromByte -gt 0 -and $fromByte -le $fs.Length) { [void]$fs.Seek($fromByte, 'Begin') }
		$reader = New-Object IO.StreamReader($fs, [Text.Encoding]::UTF8)
		$text = $reader.ReadToEnd()
		$reader.Close()
		return $text
	} catch { return '' }
}

# ---- the game's dev channel -------------------------------------------------------------------------------------------------------------
$devPort = if ($env:F4MP_DEV_PORT) { [int]$env:F4MP_DEV_PORT } else { 7790 }
$dev = $null
function Open-Dev {
	$tokenPath = Join-Path ([Environment]::GetFolderPath('MyDocuments')) 'My Games\Fallout4\F4SE\F4Multiplayer_dev.token'
	if (-not (Test-Path $tokenPath)) { return 'no dev channel token (is the game running with bDevChannel = true?)' }
	$client = New-Object Net.Sockets.TcpClient
	try {
		$connect = $client.BeginConnect('127.0.0.1', $devPort, $null, $null)
		if (-not $connect.AsyncWaitHandle.WaitOne(2000) -or -not $client.Connected) { $client.Close(); return "nothing answers on the dev channel's port $devPort (is the game running?)" }
		$client.EndConnect($connect)
	} catch { $client.Close(); return "nothing answers on the dev channel's port $devPort (is the game running?)" }
	$stream = $client.GetStream()
	$stream.ReadTimeout = 15000
	$writer = New-Object IO.StreamWriter($stream)
	$writer.NewLine = "`n"
	$writer.AutoFlush = $true
	$reader = New-Object IO.StreamReader($stream)
	$writer.WriteLine("auth $((Get-Content $tokenPath -Raw).Trim())")
	if ($reader.ReadLine() -ne 'ok') { $client.Close(); return 'the dev channel refused the token (an old token file from another run?)' }
	$script:dev = [pscustomobject]@{ Client = $client; Writer = $writer; Reader = $reader }
	$script:devUsed = Get-Date
	return ''
}
# The channel hangs up on a client that says nothing for 15 s (src/DevChannel.cpp), as in a long wait on the server or a bot.
# So a connection idle for 10 s is opened again before the command, never after it: a command must not run twice.
function Dev([string]$command) {
	if (-not $script:dev) { return 'error: no game' }
	if (((Get-Date) - $script:devUsed).TotalSeconds -gt 10) {
		$script:dev.Client.Close()
		$why = Open-Dev
		if ($why) { return "error: $why" }
	}
	try {
		$script:dev.Writer.WriteLine($command)
		$reply = $script:dev.Reader.ReadLine()
		$script:devUsed = Get-Date
		if ($null -eq $reply) { return 'error: the dev channel closed' }
		return $reply
	} catch { return "error: the dev channel did not answer ($($_.Exception.Message))" }
}
function Field([string]$text, [string]$name) {
	if ($text -match "(^|\s)$([regex]::Escape($name))=([^\s]+)") { return $Matches[2] }
	return ''
}
# A field's value against the one wanted: as numbers when both are, else as text (case ignored); ~ is a regex.
function Test-Value([string]$have, [string]$op, [string]$want) {
	if ($op -eq '~') { return $have -match $want }
	$h = 0.0; $w = 0.0
	$numbers = [double]::TryParse($have, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$h) -and
		[double]::TryParse($want, [Globalization.NumberStyles]::Float, [Globalization.CultureInfo]::InvariantCulture, [ref]$w)
	if (-not $numbers) {
		if ($op -eq '==') { return $have -eq $want }
		if ($op -eq '!=') { return $have -ne $want }
		return $false
	}
	switch ($op) { '==' { return $h -eq $w } '!=' { return $h -ne $w } '<' { return $h -lt $w } '<=' { return $h -le $w } '>' { return $h -gt $w } '>=' { return $h -ge $w } }
	return $false
}

# ---- results ----------------------------------------------------------------------------------------------------------------------------
$counts = @{ PASS = 0; FAIL = 0; SKIP = 0 }
$fails = New-Object System.Collections.ArrayList
$step = ''
function Say([string]$verdict, [string]$what, [string]$why) {
	$counts[$verdict]++
	$color = @{ PASS = 'Green'; FAIL = 'Red'; SKIP = 'Yellow' }[$verdict]
	Write-Host ("  {0,-4}  {1}{2}" -f $verdict, $what, $(if ($why) { ": $why" } else { '' })) -ForegroundColor $color
	if ($verdict -eq 'FAIL') { [void]$fails.Add("$step`: $what`: $why") }
}
function Name-Of($line, [string]$fallback) { if ($line.Label) { return $line.Label }; if ($fallback.Length -gt 90) { return $fallback.Substring(0, 87) + '...' }; return $fallback }

# ---- start ------------------------------------------------------------------------------------------------------------------------------
$server = $null
$bots = @{}
$gameUp = $false
$gameLog = ''
$gameLogFrom = 0
$joined = $false
$directWasOff = $false
$vars = @{ PORT = "$Port" }
$failedToRun = $false
$laneOver = $false  # a bot that should be in the session isn't: nothing after it means anything
$gate = if (@($lines | Where-Object { $_.Words[0] -eq 'gate' })) { 'ahead' } else { 'none' }
$GATE_SHUT = 'fastlane: stopped at the gate, and with it every lane after this one'
try {
	$serverLog = Join-Path $logDir 'server.log'
	$arguments = (@('--port', "$Port", '--max-players', '8', '--loopback-only', '--session-file', "`"$(Join-Path $logDir 'lane.session')`"") + $serverArgs) -join ' '
	$server = [FastLaneChild]::Start($serverExe, $arguments, $serverLog)
	$deadline = (Get-Date).AddSeconds(15)
	while ((Get-Date) -lt $deadline -and -not $server.Process.HasExited -and (Read-Text $serverLog) -notmatch 'listening on UDP port') { Start-Sleep -Milliseconds 100 }
	if ((Read-Text $serverLog) -notmatch 'listening on UDP port') { Write-Host "fastlane: the server did not start (see $serverLog)"; $failedToRun = $true; exit 2 }
	Write-Host "lane $(Split-Path $path -Leaf): $title"
	Write-Host "  server on 127.0.0.1:$Port, logs in $logDir"

	# The game, if it is up: in a save, then joined to our server.
	$why = 'not looked for (-NoGame)'
	if (-not $NoGame) { $why = Open-Dev }
	if (-not $why) {
		$status = Dev 'status'
		if ((Field $status 'ingame') -ne 'true') { $why = "the game is not in a save yet ($status)"; $script:dev.Client.Close(); $script:dev = $null }
	}
	if (-not $why) {
		$net = Dev 'net status'
		if ((Field $net 'hosting') -eq 'true') { [void](Dev 'net stophost'); Start-Sleep -Seconds 2 }
		$gameLog = Dev 'log path'
		[void](Dev 'log flush')
		$gameLogFrom = if (Test-Path $gameLog) { (Get-Item $gameLog).Length } else { 0 }
		if ($gameHosts) {
			# host game: the game's own server, joins by address on, and the bots go there. 'net direct on' writes bDirectJoin to
			# the player's ini, so what it was is asked first and put back in the end, after Ctrl+C too.
			$was = Dev 'net direct'
			if ($was -ne 'direct=on' -and $was -ne 'direct=off') { Write-Host "fastlane: the game doesn't say what bDirectJoin is ($was), so it is left alone"; $failedToRun = $true; exit 2 }
			[void](Dev 'net host')
			$directWasOff = $was -eq 'direct=off'
			[void](Dev 'net direct on')
		} else {
			[void](Dev "net connect 127.0.0.1:$Port")
		}
		$deadline = (Get-Date).AddSeconds(30)
		do { Start-Sleep -Milliseconds 500; $net = Dev 'net status' } while ((Get-Date) -lt $deadline -and (Field $net 'status') -ne 'joined')
		if ((Field $net 'status') -ne 'joined') {
			$why = "the game did not join the lane's server in 30 s (status=$(Field $net 'status'), reject='$(if ($net -match "reject='([^']*)'") { $Matches[1] })'; with bHost = true in F4Multiplayer.ini it can't join another server)"
		} else {
			$joined = $true
			$gameUp = $true
			if ($gameHosts) {
				# net status says only server='own'. The port is in the line the game writes as it opens.
				$own = $null
				$deadline = (Get-Date).AddSeconds(20)
				do {
					[void](Dev 'log flush')
					$own = [regex]::Matches((Read-Text $gameLog $gameLogFrom), 'server: joins by address open on UDP port (\d+)') | Select-Object -Last 1
					if (-not $own) { Start-Sleep -Milliseconds 500 }
				} while (-not $own -and (Get-Date) -lt $deadline)
				if (-not $own) { Write-Host 'fastlane: the game hosts, but opened no port for the bots in 20 s'; $failedToRun = $true; if ($gate -ne 'none') { throw $GATE_SHUT }; exit 2 }
				$Port = [int]$own.Groups[1].Value
				$vars['PORT'] = "$Port"
				Write-Host "  the bots join the game's own server, port $Port"
			}
			$vars['HASH'] = Field $net 'hash'
			$pos = Dev 'pos'
			$status = Dev 'status'
			foreach ($k in 'x', 'y', 'z') { $vars[$k.ToUpper()] = [string][int][double](Field $pos $k) }
			$interior = (Field $status 'interior') -eq 'true'
			$vars['CELL'] = if ($interior) { Field $status 'cell' } else { '0' }
			$vars['WS'] = if ($interior) { '0' } else { Field $status 'worldspace' }
			Write-Host "  the game joined: content hash $($vars['HASH']), at $($vars['X']) $($vars['Y']) $($vars['Z']) (cell $($vars['CELL']), worldspace $($vars['WS']))"
		}
	}
	if (-not $gameUp) {
		Write-Host "  no game: $why. Every line that needs it is SKIP." -ForegroundColor Yellow
		# Sanctuary, as tools/botsoak.ps1 places its bots, and its hash
		$vars['HASH'] = '2C42CB18'; $vars['X'] = '-80352'; $vars['Y'] = '89600'; $vars['Z'] = '7790'; $vars['CELL'] = '0'; $vars['WS'] = '0000003C'
	}

	# The buttons of the game's multiplayer menu, as `mpmenu` says them; one of them pressed by its label, waited for up to 4 s.
	function Get-MenuButtons { if ((Dev 'mpmenu') -match "buttons='(.*)' body='") { return , $Matches[1].Split('|') }; return , @() }
	function Push-MenuButton([string]$label) {
		for ($try = 0; $try -lt 8; $try++) {
			$labels = Get-MenuButtons
			for ($i = 0; $i -lt $labels.Count; $i++) {
				if ($labels[$i] -match $label) { [void](Dev "mpmenu press $i"); Start-Sleep -Milliseconds 800; return $true }
			}
			Start-Sleep -Milliseconds 500
		}
		return $false
	}
	# A game that hosts asks its player before anyone who joins by address gets in. For a bot of this lane that is answered in the
	# game's own menu, as tools/rig does it. Only the row with that bot's name is pressed: anyone else who waits goes on waiting.
	function Approve-Bot([string]$name) {
		[void](Dev 'mpmenu close'); Start-Sleep -Milliseconds 500
		[void](Dev 'mpmenu panel'); Start-Sleep -Milliseconds 800
		$n = [regex]::Escape($name)
		$ok = (Push-MenuButton '^Host controls$') -and (Push-MenuButton '^Waiting to join: [0-9]+$') -and (Push-MenuButton "^$n`$") -and (Push-MenuButton "^Let $n in`$")
		[void](Dev 'mpmenu close')
		return $ok
	}

	# Each source's text since the lane began, as lines.
	function Lines-Of([string]$src) {
		if ($src -eq 'server') { $text = Read-Text $serverLog }
		elseif ($src -eq 'game') {
			if (-not $gameUp) { return $null }
			[void](Dev 'log flush')
			$text = Read-Text $gameLog $gameLogFrom
		} else {
			$b = $bots[$src.Substring(4)]
			if (-not $b) { return @() }
			$text = Read-Text $b.Log
		}
		return , ($text -split "`r?`n")
	}

	# ---- the steps ----------------------------------------------------------------------------------------------------------------------
	$windowFrom = @{}   # each source's first line in this step's window
	$firstStep = $true
	$cursor = @{}       # each source's line after the last waitfor's find
	$lastReply = $null  # $null after a dc that was skipped
	$stopped = ''
	foreach ($line in $lines) {
		$t = [string[]]$line.Words.Clone()
		if ($t[0] -eq 'gate') {
			# Whatever failed up to here makes the rest worthless: the lane ends, and so do those a script would play after it.
			if (-not $gameUp) { Say 'FAIL' 'gate' "no game: $why" }
			if ($counts.FAIL) { $gate = 'shut'; Write-Host '        the gate is shut: the whole run stops here'; break }
			$gate = 'passed'
			continue
		}
		if ($laneOver) { continue }
		if ($t[0] -eq 'step') {
			$step = $t[1]; $stopped = ''
			Write-Host "step $step"
			foreach ($src in @('server', 'game') + @($bots.Keys | ForEach-Object { "bot:$_" })) {
				$ls = Lines-Of $src
				# The first step's window holds the join too: what the server and the game wrote as the game joined.
				$windowFrom[$src] = if ($ls -and -not $firstStep) { [Math]::Max(0, $ls.Count - 1) } else { 0 }
				$cursor[$src] = $windowFrom[$src]
			}
			$firstStep = $false
			continue
		}
		if ($stopped) { continue }
		# $NAME: its value. One with none (its set was skipped or failed) skips the line.
		$missing = ''
		for ($i = 0; $i -lt $t.Count; $i++) {
			$t[$i] = [regex]::Replace($t[$i], '\$\{?([A-Z][A-Z0-9_]*)\}?', { param($m) $n = $m.Groups[1].Value; if ($vars.ContainsKey($n)) { $vars[$n] } else { $script:missing = $n; $m.Value } })
		}
		$text = $t -join ' '
		if ($missing) { Say 'SKIP' (Name-Of $line $text) "`$$missing has no value"; continue }
		$needsGame = $t[0] -in 'need', 'dc', 'set', 'aim', 'press' -or ($t[0] -in 'waitfor', 'expect', 'log' -and $t[1] -eq 'game') -or ($t[0] -eq 'expect' -and $t[1] -eq 'reply' -and $null -eq $lastReply) -or ($t[0] -eq 'expect' -and $t[1] -in 'engine', 'smooth')
		if ($needsGame -and -not $gameUp) {
			if ($t[0] -eq 'need') { Say 'SKIP' "step $step" 'no game: the rest of the step needs one'; $stopped = 'no game'; continue }
			if ($t[0] -eq 'dc') { $lastReply = $null }
			Say 'SKIP' (Name-Of $line $text) 'no game'
			continue
		}
		switch ($t[0]) {
			'need' { }
			'dc' {
				$lastReply = Dev ($t[1..($t.Count - 1)] -join ' ')
				Write-Host "        game> $($t[1..($t.Count - 1)] -join ' '): $(if ($lastReply.Length -gt 160) { $lastReply.Substring(0, 160) } else { $lastReply })"
			}
			'set' {
				$got = Dev $t[2]; $lastReply = $got
				if ($got -match $t[3] -and $Matches[1]) { $vars[$t[1]] = $Matches[1]; Write-Host "        $($t[1]) = $($Matches[1])" }
				else { Say 'FAIL' (Name-Of $line "set $($t[1])") "'$($t[2])' said '$got'"; $stopped = 'a value could not be read' }
			}
			'log' {
				$ls = Lines-Of $t[2]
				$found = @($ls | Select-Object -Skip $windowFrom[$t[2]] | Where-Object { $_ -match $t[3] }) | Select-Object -Last 1
				if ($found -and $found -match $t[3]) { $vars[$t[1]] = $Matches[1]; Write-Host "        $($t[1]) = $($Matches[1]) ($($t[2]))" }
				else { Say 'FAIL' (Name-Of $line "log $($t[1])") "no line /$($t[3])/ in $($t[2])'s window"; $stopped = 'a value could not be read' }
			}
			'bot' {
				$name = $t[1]
				$given = @($t | Select-Object -Skip 2)  # not $t[2..1]: with no flags that range counts down and gives the name again
				$defaults = [ordered]@{ '--server' = "127.0.0.1:$Port"; '--name' = $name; '--content-hash' = $vars['HASH']; '--seconds' = '300';
					'--cell' = $vars['CELL']; '--worldspace' = $vars['WS']; '--x' = $vars['X']; '--y' = $vars['Y']; '--z' = $vars['Z'] }
				$argv = @()
				foreach ($k in $defaults.Keys) { if ($given -notcontains $k) { $argv += $k, $defaults[$k] } }
				$argv += $given
				if ($bots[$name] -and -not $bots[$name].Run.Process.HasExited) { $bots[$name].Run.Close() }
				$log = Join-Path $logDir "bot-$name.log"
				$logFrom = if (Test-Path $log) { (Get-Item $log).Length } else { 0 }
				if ($gameHosts -and $gameUp) { [void](Dev 'log flush') }
				$gameBefore = if ($gameUp -and (Test-Path $gameLog)) { (Get-Item $gameLog).Length } else { 0 }
				$bots[$name] = [pscustomobject]@{ Run = [FastLaneChild]::Start($botExe, (($argv | ForEach-Object { if ($_ -match '\s') { '"' + $_ + '"' } else { $_ } }) -join ' '), $log); Log = $log }
				$windowFrom["bot:$name"] = 0; $cursor["bot:$name"] = 0
				Write-Host "        bot $name`: F4MPBot $($argv -join ' ')"
				if ($gameHosts -and $gameUp) {
					# In the session by its own word, and a player in the host's game by that game's: `Session: player N joined`.
					$deadline = (Get-Date).AddSeconds(60); $in = $false; $next = (Get-Date).AddSeconds(1); $as = ''
					while (-not $in -and (Get-Date) -lt $deadline -and -not $bots[$name].Run.Process.HasExited) {
						if (-not $as -and (Get-Date) -ge $next) { [void](Approve-Bot $name); $next = (Get-Date).AddSeconds(8) }
						Start-Sleep -Milliseconds 500
						if (-not $as) { if ((Read-Text $log $logFrom) -match '(?m)^welcomed as player ([0-9]+) ') { $as = $Matches[1] } else { continue } }
						[void](Dev 'log flush')
						$in = (Read-Text $gameLog $gameBefore) -match "Session: player $as joined"
					}
					if ($in) { Say 'PASS' "bot $name is player $as in the host's game" }
					else {
						Say 'FAIL' "bot $name is a player in the host's game" "not in 60 s; its last word: $(((Read-Text $log $logFrom).Trim() -split '\r?\n')[-1])"
						$stopped = "the bot isn't in the session"; $laneOver = $true
						Write-Host '        the rest of the lane is not run'
					}
				}
			}
			'stop' {
				$b = $bots[$t[1].Substring(4)]
				if ($b) { $b.Run.Close(); Write-Host "        $($t[1]) stopped (exit $($b.Run.Process.ExitCode))" }
			}
			'wait' { Start-Sleep -Milliseconds ([int]([double]$t[1] * 1000)) }
			'waitfor' {
				$src = $t[1]; $deadline = (Get-Date).AddSeconds([int]$t[3]); $hit = $null
				do {
					$ls = Lines-Of $src
					for ($i = [Math]::Max($cursor[$src], $windowFrom[$src]); $ls -and $i -lt $ls.Count; $i++) { if ($ls[$i] -match $t[2]) { $hit = $i; break } }
					if ($null -eq $hit) { Start-Sleep -Milliseconds 500 }
				} while ($null -eq $hit -and (Get-Date) -lt $deadline)
				if ($null -ne $hit) { $cursor[$src] = $hit + 1; Say 'PASS' (Name-Of $line "waitfor $src /$($t[2])/") '' }
				else { Say 'FAIL' (Name-Of $line "waitfor $src /$($t[2])/") "no such line in $($t[3]) s"; $stopped = 'what it waited for never came' }
			}
			'aim' {
				# As tools/rig/runplan.sh's aim: turn to face the reference, then the crosshair must be on it; each try aims a
				# little off the middle of its 3D (src/game/AimCheck.h). Never on it: the scenario's aim is wrong.
				$tries = if ($t.Count -gt 2) { [int]$t[2] } else { 6 }
				for ($n = 0; $n -lt $tries; $n++) {
					$got = Dev "aimat $($t[1]) 300 try $n"
					if ($got -like 'error*') { break }
					Start-Sleep -Seconds 1
					$got = Dev "crosshair $($t[1])"; $lastReply = $got
					if ($got -like 'ok*') { break }
				}
				if ($got -like 'ok*') { Say 'PASS' (Name-Of $line "aim $($t[1])") "try $n`: $got" }
				else { Say 'FAIL' (Name-Of $line "aim $($t[1])") "$got (the scenario's aim, not the mod)"; $stopped = 'the crosshair never came onto its reference' }
			}
			'press' {
				$got = Dev "crosshair $($t[1])"
				if ($got -like 'ok*') {
					$lastReply = Dev ($t[2..($t.Count - 1)] -join ' ')
					Write-Host "        game> $($t[2..($t.Count - 1)] -join ' ') (on $($t[1])): $lastReply"
				} else { $lastReply = $got; Say 'FAIL' (Name-Of $line "press $($t[1])") "refused: $got"; $stopped = 'a press was not on its reference' }
			}
			'expect' {
				if ($t[1] -eq 'reply') {
					if ($lastReply -match $t[2]) { Say 'PASS' (Name-Of $line "reply /$($t[2])/") '' } else { Say 'FAIL' (Name-Of $line "reply /$($t[2])/") "got '$lastReply'" }
				} elseif ($t[1] -eq 'engine') {
					# The engine's own state of the reference (dev describe: its place, its 3D, its inventory list), read again
					# each half second for up to [seconds] until it holds, so a step need not guess how long the game takes.
					$ref = $t[2]; $field = $t[3]; $op = $t[4]; $want = $t[5]
					$deadline = (Get-Date).AddSeconds($(if ($t.Count -gt 6) { [int]$t[6] } else { 0 }))
					$what = Name-Of $line "engine $ref $field $op $want"
					do {
						$got = Dev "describe $ref"; $lastReply = $got
						$have = Field $got $field
						$ok = Test-Value $have $op $want
						if (-not $ok -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 500 }
					} while (-not $ok -and (Get-Date) -lt $deadline)
					if ($ok) { Say 'PASS' $what "$field=$have" }
					elseif ($got -like 'error*') { Say 'FAIL' $what $got }
					else { Say 'FAIL' $what "$field=$(if ($have) { $have } else { '(none)' }) in: $(if ($got.Length -gt 200) { $got.Substring(0, 200) } else { $got })" }
				} elseif ($t[1] -eq 'smooth') {
					# How smoothly the reference's 3D moves, from where the engine draws it (describe's 3dx 3dy) read as fast as
					# the dev channel answers over [seconds] (default 3). Its jitter is the farthest one reading went back
					# against the way it went over the whole span: a body that only goes forward is 0. Coarse (a reading is
					# not one per frame): tools/rig/jitter.awk on an engine trace is the exact measure.
					$ref = $t[2]; $max = [double]$t[3]
					$until = (Get-Date).AddSeconds($(if ($t.Count -gt 4) { [int]$t[4] } else { 3 }))
					$pts = New-Object System.Collections.ArrayList
					do {
						$got = Dev "describe $ref"
						if ($got -like 'error*') { break }
						$x = Field $got '3dx'; $y = Field $got '3dy'
						if (-not $x) { $x = Field $got 'x'; $y = Field $got 'y' }
						[void]$pts.Add(@([double]$x, [double]$y))
						Start-Sleep -Milliseconds 30
					} while ((Get-Date) -lt $until)
					$what = Name-Of $line "smooth $ref <= $max"
					if ($pts.Count -lt 3) { Say 'FAIL' $what "too few readings ($($pts.Count)): $got" }
					else {
						$dx = $pts[$pts.Count - 1][0] - $pts[0][0]; $dy = $pts[$pts.Count - 1][1] - $pts[0][1]
						$len = [Math]::Sqrt($dx * $dx + $dy * $dy)
						if ($len -lt 1) { Say 'FAIL' $what "it did not move ($([Math]::Round($len, 1)) units in $($pts.Count) readings): nothing to judge" }
						else {
							$worst = 0.0
							for ($i = 1; $i -lt $pts.Count; $i++) {
								$along = (($pts[$i][0] - $pts[$i - 1][0]) * $dx + ($pts[$i][1] - $pts[$i - 1][1]) * $dy) / $len
								if (-$along -gt $worst) { $worst = -$along }
							}
							$msg = "worst step back $([Math]::Round($worst, 1)) u over $($pts.Count) readings, $([Math]::Round($len)) u travelled"
							if ($worst -le $max) { Say 'PASS' $what $msg } else { Say 'FAIL' $what $msg }
						}
					}
				} elseif ($t[1] -eq 'exit') {
					$b = $bots[$t[2].Substring(4)]
					if (-not $b) { Say 'FAIL' (Name-Of $line $text) 'no such bot' }
					else {
						if (-not $b.Run.Process.WaitForExit(60000)) { $b.Run.Close() }
						$code = $b.Run.Process.ExitCode
						if ("$code" -eq $t[3]) { Say 'PASS' (Name-Of $line $text) '' } else { Say 'FAIL' (Name-Of $line $text) "exit $code" }
					}
				} else {
					$src = $t[1]
					$all = Lines-Of $src  # held first: piped as it comes it is one object (an array), and a -Skip drops the whole of it
					$ls = @($all | Select-Object -Skip $windowFrom[$src])
					$n = @($ls | Where-Object { $_ -match $t[3] }).Count
					$what = Name-Of $line "$src $($t[2]) /$($t[3])/"
					switch ($t[2]) {
						'has' { if ($n -gt 0) { Say 'PASS' $what '' } else { Say 'FAIL' $what "no line matches ($($ls.Count) lines in the step's window)" } }
						'none' { if ($n -eq 0) { Say 'PASS' $what '' } else { Say 'FAIL' $what "$n lines match, the first: $(@($ls | Where-Object { $_ -match $t[3] })[0])" } }
						'count' {
							$want = [int]$t[5]
							$ok = switch ($t[4]) { '==' { $n -eq $want } '!=' { $n -ne $want } '<' { $n -lt $want } '<=' { $n -le $want } '>' { $n -gt $want } '>=' { $n -ge $want } }
							if ($ok) { Say 'PASS' $what "$n" } else { Say 'FAIL' $what "$n lines, want $($t[4]) $want" }
						}
					}
				}
			}
		}
		if ($stopped) { Write-Host "        (the rest of step $step is not run: $stopped)" }
	}
} finally {
	if ($directWasOff) {
		$script:devUsed = [DateTime]::MinValue  # a new connection: a stopped run may have left an answer unread on this one
		$back = Dev 'net direct off'
		if ($back -ne 'direct=off') { Write-Host "fastlane: bDirectJoin could not be put back ($back): set it to false in F4Multiplayer.ini" -ForegroundColor Red }
	}
	foreach ($b in $bots.Values) { $b.Run.Close() }
	if ($joined) { [void](Dev $(if ($gameHosts) { 'net stophost' } else { 'net leave' })) }
	if ($script:dev) { $script:dev.Client.Close() }
	if ($server) { $server.Close() }
	if (-not $failedToRun) {
		$verdict = if ($counts.FAIL) { 'FAIL' } else { 'PASS' }
		$skipped = if ($counts.SKIP) { ", $($counts.SKIP) SKIP$(if (-not $gameUp) { ' (no game: run it again with the game up for those)' })" } else { '' }
		Write-Host ''
		foreach ($f in $fails) { Write-Host "  failed: $f" -ForegroundColor Red }
		Write-Host "FASTLANE: $verdict $($counts.PASS) PASS, $($counts.FAIL) FAIL$skipped" -ForegroundColor $(if ($counts.FAIL) { 'Red' } else { 'Green' })
		if ($counts.FAIL -or $KeepLogs) { Write-Host "  logs: $logDir" } else { Remove-Item -Recurse -Force $logDir -ErrorAction SilentlyContinue }
	}
}
if ($gate -eq 'shut') { throw $GATE_SHUT }
if ($counts.FAIL) { exit 1 }
exit 0
