<#
F4Multiplayer-report.ps1: the bug report file, for a game that won't start (or never gets to the mod's menu).

The mod writes the bug report itself: the multiplayer menu (F1) > About > Write a bug report, and on its own at the
next start after a crash, or right after a hang. This script writes the same file from what is on disk when the game
can't: F4Multiplayer-report-<date>_<time>.txt, next to F4Multiplayer.log in Documents\My Games\Fallout4\F4SE. It holds
the mod's log and the one before it, the mod's newest crash and hang reports, a crash logger's newest crash log and
F4SE's own log (f4se.log, which says whether F4SE could load the mod), with Steam IDs, IP addresses, e-mail addresses, your Windows user name and your user folder taken out. Never a .dmp.

It can't know the Steam names of the players and friends your game saw (the mod knows them, the files on disk don't),
so it only takes out the names older versions of the mod wrote in their own lines. Read the file before you post it.

To run it: right-click this file > Run with PowerShell. If Windows says the file is blocked (it came from the
internet), right-click it > Properties > tick Unblock > OK, and run it again. It changes nothing on your PC except
writing that one file (and removing its own older ones past the newest three).

  -Folder <path>  the folder with F4Multiplayer.log, if not Documents\My Games\Fallout4\F4SE
  -NoPause        don't show the file in Explorer or wait for Enter at the end
  -SelfTest <file> run the scrub's test cases (tests/ReportScrubCases.txt) and say how many failed
  -F4seLog <file> only say what this f4se.log tells about the mod's load (tools/check-files.sh tests it on
                  tests/f4se-logs), and nothing when F4SE loaded it

The scrub is the plugin's (common/ReportScrub.cpp), step for step: the two are checked on the same cases.
#>
[CmdletBinding()]
param(
	[string]$Folder,
	[switch]$NoPause,
	[string]$SelfTest,
	[string]$F4seLog
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = 'Stop'

# --- The scrub (ReportScrub.cpp) ---------------------------------------------------------------------------------

$script:Utf8 = New-Object System.Text.UTF8Encoding($false)
$script:Word = 'A-Za-z0-9_\u0080-\uFFFF'  # a word's letters: ASCII ones, '_' and every other than ASCII (ReportScrub's IsWord)
$script:Options = [System.Text.RegularExpressions.RegexOptions]::CultureInvariant
$script:KeptFolders = @('public', 'default', 'default user', 'all users', '<user>', '%username%')
$script:CommonNames = @('user', 'users', 'admin', 'administrator', 'owner', 'pc', 'steamuser', 'default', 'public', 'guest', 'player', 'windows')
$script:SteamBase = [uint64]76561197960265728
$script:RegexLineMax = 2000

# Aliases: "~" and six hex digits for a Steam account, the same one all through the file, from a random salt (no two
# runs alike, and no way back to the account).
$script:AliasSalt = New-Object byte[] 16
[System.Security.Cryptography.RandomNumberGenerator]::Create().GetBytes($script:AliasSalt)
$script:Aliases = @{}

function Get-SteamAlias([uint64]$Id) {
	$key = $Id.ToString([System.Globalization.CultureInfo]::InvariantCulture)
	if (-not $script:Aliases.ContainsKey($key)) {
		$bytes = [byte[]]($script:AliasSalt + $script:Utf8.GetBytes($key))
		$hash = [System.Security.Cryptography.SHA256]::Create().ComputeHash($bytes)
		$script:Aliases[$key] = '~' + $hash[0].ToString('x2') + $hash[1].ToString('x2') + $hash[2].ToString('x2')
	}
	return $script:Aliases[$key]
}

function Test-WordChar([char]$C) {
	return ([int]$C -ge 0x80) -or ($C -match '[A-Za-z0-9_]')
}

function Test-CommonUserName([string]$Name) {
	return $script:CommonNames -contains $Name.ToLowerInvariant()
}

function New-Regex([string]$Pattern) {
	return New-Object System.Text.RegularExpressions.Regex($Pattern, $script:Options)
}

# The lines older builds wrote with a name or an address in them (ReportScrub.cpp's OldLines).
$script:OldLines = @(
	@{ Trigger = 'Steam: ready as '; Quoted = $false; Regex = (New-Regex '(Steam: ready as ).*?(?= \((?:[0-9]{17}|~[0-9a-f]{6})\))'); Replace = '$1<you>' },
	@{ Trigger = 'Steam: friend '; Quoted = $false; Regex = (New-Regex '(Steam: friend ).*?(?= \((?:[0-9]{17}|~[0-9a-f]{6})\) state=)'); Replace = '$1<friend>' },
	@{ Trigger = 'RemotePlayers: '; Quoted = $true; Regex = (New-Regex '(RemotePlayers: (?:spawned [0-9A-Fa-f]{8} for |failed to spawn puppet for |the player is in )?)''.*?''(?=s frame copy| stand-in| asked to look like|$)'); Replace = '$1''<player>''' },
	@{ Trigger = 'server: '; Quoted = $true; Regex = (New-Regex '(server: (?:dropping the old connection of )?)''.*?''(?= joined| came back| left| sends too many| joins with| \(|$)'); Replace = '$1''<player>''' },
	@{ Trigger = 'NetClient: '; Quoted = $false; Regex = (New-Regex '((?:NetClient: (?:cannot resolve|connecting to)) ''?)(?!steam:|~|127\.|localhost|\[::1\])[^''\s()]+'); Replace = '$1<address>' },
	@{ Trigger = 'Connection: connecting to '; Quoted = $false; Regex = (New-Regex '(Connection: connecting to ''?)(?!steam:|~|127\.|localhost|\[::1\])[^''\s()]+'); Replace = '$1<address>' },
	@{ Trigger = 'SteamClient: can''t connect to '; Quoted = $false; Regex = (New-Regex '(SteamClient: can''t connect to ''?)(?!steam:|~|that address)[^''\s()]+'); Replace = '$1<address>' }
)
$script:OldLineAny = New-Regex '(?m)^[^\n]*?(?:Steam: ready as |Steam: friend |RemotePlayers: |server: |NetClient: |Connection: connecting to |SteamClient: can''t connect to )[^\n]*'

$W = $script:Word
$script:UserFolderRegex = New-Regex '(?<=[\\/])(?<home>(?i:documents and settings|users|home))(?<seps>[\\/]+)(?<name>[^\\/"''<>|*?:;,()\[\]{}\t\r\n]*)(?:(?=(?<sep>[\\/]))|)'
$script:EmailRegex = New-Regex '[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]*'
$script:VanityRegex = New-Regex '((?i:steamcommunity\.com/id/))[^/\\ \t"''<>()\[\]{}|,;\r\n]+'
$script:Ipv4OrIdRegex = New-Regex '(?<![A-Za-z0-9.])(?:(?<a>[0-9]{1,3})\.(?<b>[0-9]{1,3})\.(?<c>[0-9]{1,3})\.(?<d>[0-9]{1,3})(?![0-9]|\.[0-9])|(?<id>7656[0-9]{13})(?![0-9]))'
$script:OtherIdRegex = New-Regex "(?<![$W])(?:U:1:(?<u>[0-9]{1,10})|STEAM_[0-9]:(?<y>[01]):(?<z>[0-9]{1,10})|(?:0[xX])?(?<h>01100001[0-9A-Fa-f]{8}))(?![$W])"
# Only runs with a "::" or eight groups can be an address; the rest is left to MaskedIpv6's rules as the plugin has them.
$script:Ipv6Regex = New-Regex "(?<![$W`:.])(?=[0-9A-Fa-f:]*::|(?:[0-9A-Fa-f]{1,4}:){7}[0-9A-Fa-f])(?>[0-9A-Fa-f:]+)(?![$W.])"

# A known folder as a pattern: any case, any run of slashes for one, ending where the folder's name ends (PathAt).
function Get-PathPattern([string]$Path) {
	$sb = New-Object System.Text.StringBuilder
	$i = 0
	while ($i -lt $Path.Length) {
		$c = $Path[$i]
		if ($c -eq '\' -or $c -eq '/') {
			while ($i + 1 -lt $Path.Length -and ($Path[$i + 1] -eq '\' -or $Path[$i + 1] -eq '/')) { $i++ }
			[void]$sb.Append('[\\/]+')
		} else {
			[void]$sb.Append([regex]::Escape([string]$c))
		}
		$i++
	}
	$before = ''
	if (Test-WordChar $Path[0]) { $before = "(?<![$W])" }
	return "$before(?i:$($sb.ToString()))(?![$W-]|\.[$W])"
}

# A known name as a pattern: a whole word, in any case when it is three bytes or more (NameAt).
function Get-NamePattern([string]$Name) {
	$p = [regex]::Escape($Name)
	if ($script:Utf8.GetByteCount($Name) -ge 3) { $p = "(?i:$p)" }
	if (Test-WordChar $Name[0]) { $p = "(?<![$W])$p" }
	if (Test-WordChar $Name[$Name.Length - 1]) { $p = "$p(?![$W])" }
	return $p
}

# Entries longest first (in bytes, as the plugin sorts them), the first of equal ones first; folders without their last slash.
function Get-Longest($Entries, [bool]$Paths) {
	$list = @()
	$index = 0
	foreach ($entry in $Entries) {
		$text = [string]$entry.Text
		if ($Paths) { $text = $text.TrimEnd('\', '/') }
		if ($text.Length -gt 0) {
			$list += , ([pscustomobject]@{ Text = $text; Label = [string]$entry.Label; Bytes = $script:Utf8.GetByteCount($text); Index = $index })
		}
		$index++
	}
	return @($list | Sort-Object -Property @{ Expression = 'Bytes'; Descending = $true }, @{ Expression = 'Index'; Descending = $false })
}

# One pattern for all of them, tried longest first at each place (KnownPaths and KnownNames).
function New-KnownSet($Entries, [bool]$Paths) {
	$sorted = @(Get-Longest $Entries $Paths)
	if ($sorted.Count -eq 0) { return $null }
	$parts = for ($i = 0; $i -lt $sorted.Count; $i++) {
		if ($Paths) { "(?<k$i>$(Get-PathPattern $sorted[$i].Text))" } else { "(?<k$i>$(Get-NamePattern $sorted[$i].Text))" }
	}
	return @{ Regex = (New-Regex ($parts -join '|')); Labels = @($sorted | ForEach-Object { $_.Label }) }
}

# What the scrub knows: @{ Text; Label } entries for folders and for names.
function New-ScrubKnown($Paths, $Names) {
	return @{ Paths = (New-KnownSet $Paths $true); Names = (New-KnownSet $Names $false) }
}

function Convert-KnownSet([string]$Text, $Set) {
	if ($null -eq $Set) { return $Text }
	$labels = $Set.Labels
	return $Set.Regex.Replace($Text, [System.Text.RegularExpressions.MatchEvaluator] {
			param($m)
			for ($i = 0; $i -lt $labels.Count; $i++) {
				if ($m.Groups["k$i"].Success) { return $labels[$i] }
			}
			return $m.Value
		})
}

# An IPv6 address masked past its first four groups ("2001:db8:85a3:8d3:x"), or '' when the run is none (MaskedIpv6).
function Get-MaskedIpv6([string]$Run) {
	$colons = $Run.Length - $Run.Replace(':', '').Length
	if ($colons -lt 2 -or $colons -gt 7 -or $Run -eq '::1' -or $Run.Contains(':::') -or $Run -notmatch '[0-9]') { return '' }
	$gap = $Run.IndexOf('::', [System.StringComparison]::Ordinal)
	if ($gap -ge 0 -and $Run.IndexOf('::', $gap + 1, [System.StringComparison]::Ordinal) -ge 0) { return '' }
	$pos = 0
	while ($pos -le $Run.Length) {
		$end = $Run.IndexOf(':', $pos)
		if ($end -lt 0) { $end = $Run.Length }
		$length = $end - $pos
		if ($length -gt 4) { return '' }
		if ($length -eq 0 -and ($gap -lt 0 -or $pos -lt $gap -or $pos -gt $gap + 2)) { return '' }
		$pos = $end + 1
	}
	if ($gap -lt 0 -and $colons -ne 7) { return '' }
	$kept = ''
	$groups = 0
	$pos = 0
	while ($groups -lt 4 -and $pos -lt $Run.Length) {
		$end = $Run.IndexOf(':', $pos)
		if ($end -lt 0) { $end = $Run.Length }
		if ($end -eq $pos) { break }
		$kept += $Run.Substring($pos, $end - $pos) + ':'
		$groups++
		$pos = $end + 1
	}
	return $kept + 'x'
}

# Text (any number of lines, "\n" or "\r\n") with everything the plugin's scrub takes out taken out, in its order.
function ConvertTo-ScrubbedText([string]$Text, $Known) {
	$t = $Text
	if ($script:OldLineAny.IsMatch($t)) {
		$t = $script:OldLineAny.Replace($t, [System.Text.RegularExpressions.MatchEvaluator] {
				param($m)
				$line = $m.Value
				$cr = ''
				if ($line.EndsWith("`r")) {
					$cr = "`r"
					$line = $line.Substring(0, $line.Length - 1)
				}
				if ($script:Utf8.GetByteCount($line) -gt $script:RegexLineMax) { return $m.Value }
				foreach ($old in $script:OldLines) {
					if ($line.Contains($old.Trigger) -and (-not $old.Quoted -or $line.Contains("'"))) {
						$line = $old.Regex.Replace($line, $old.Replace)
					}
				}
				return $line + $cr
			})
	}
	$t = Convert-KnownSet $t $Known.Paths
	$t = $script:UserFolderRegex.Replace($t, [System.Text.RegularExpressions.MatchEvaluator] {
			param($m)
			$name = $m.Groups['name'].Value
			$rest = ''
			# With no folder after it, the name ends at a space: "...\alice is missing" keeps "is missing".
			if (-not $m.Groups['sep'].Success) {
				$space = $name.IndexOf(' ')
				if ($space -ge 0) {
					$rest = $name.Substring($space)
					$name = $name.Substring(0, $space)
				}
			}
			if ($name.Length -eq 0 -or $name[0] -eq '%' -or $name[0] -eq '<' -or $script:KeptFolders -contains $name.ToLowerInvariant()) { return $m.Value }
			return $m.Groups['home'].Value + $m.Groups['seps'].Value + '<user>' + $rest
		})
	$t = Convert-KnownSet $t $Known.Names
	if ($t.Contains('@')) {
		$t = $script:EmailRegex.Replace($t, [System.Text.RegularExpressions.MatchEvaluator] {
				param($m)
				$v = $m.Value
				$at = $v.IndexOf('@')
				$local = $v.Substring(0, $at)
				$lead = $local.Length - $local.TrimStart('.').Length
				$domain = $v.Substring($at + 1)
				$trimmed = $domain.TrimEnd('.', '-')
				$tail = $domain.Substring($trimmed.Length)
				$dot = $trimmed.LastIndexOf('.')
				$ok = $lead -lt $local.Length -and $dot -gt 0 -and ($trimmed.Length - $dot - 1) -ge 2 -and $trimmed[0] -ne '-' -and
					($trimmed.Substring($dot + 1) -cmatch '^[A-Za-z]+$')
				if (-not $ok) { return $v }
				return $local.Substring(0, $lead) + '<email>' + $tail
			})
	}
	$t = $script:VanityRegex.Replace($t, '$1<vanity>')
	$t = $script:Ipv4OrIdRegex.Replace($t, [System.Text.RegularExpressions.MatchEvaluator] {
			param($m)
			if ($m.Groups['id'].Success) { return Get-SteamAlias ([uint64]::Parse($m.Value)) }
			foreach ($part in 'a', 'b', 'c', 'd') {
				if ([int]$m.Groups[$part].Value -gt 255) { return $m.Value }
			}
			if ([int]$m.Groups['a'].Value -eq 127) { return $m.Value }
			return $m.Value.Substring(0, $m.Value.LastIndexOf('.') + 1) + 'x'
		})
	$t = $script:OtherIdRegex.Replace($t, [System.Text.RegularExpressions.MatchEvaluator] {
			param($m)
			if ($m.Groups['u'].Success) {
				$account = [uint64]$m.Groups['u'].Value
				if ($account -gt [uint64]4294967295) { return $m.Value }
				return Get-SteamAlias ($script:SteamBase + $account)
			}
			if ($m.Groups['z'].Success) {
				$half = [uint64]$m.Groups['z'].Value
				if ($half -gt [uint64]2147483647) { return $m.Value }
				return Get-SteamAlias ($script:SteamBase + $half * [uint64]2 + [uint64]$m.Groups['y'].Value)
			}
			return Get-SteamAlias ([System.Convert]::ToUInt64($m.Groups['h'].Value, 16))
		})
	$t = $script:Ipv6Regex.Replace($t, [System.Text.RegularExpressions.MatchEvaluator] {
			param($m)
			$masked = Get-MaskedIpv6 $m.Value
			if ($masked) { return $masked }
			return $m.Value
		})
	return $t
}

# --- The self-test -----------------------------------------------------------------------------------------------

function Test-CaseLine([string]$Got, [string]$Want) {
	$pattern = '^' + [regex]::Escape($Want).Replace('~\?\?\?\?\?\?', '~[0-9a-f]{6}') + '$'
	return [regex]::IsMatch($Got, $pattern)
}

function Invoke-SelfTest([string]$CasesFile) {
	$paths = @()
	$names = @()
	$cases = @()
	$pending = $null
	$number = 0
	foreach ($line in [System.IO.File]::ReadAllLines($CasesFile, $script:Utf8)) {
		$number++
		if ($line -match '^(path|name): (.*) => (.*)$') {
			$entry = @{ Text = $Matches[2]; Label = $Matches[3] }
			if ($Matches[1] -eq 'path') { $paths += , $entry } else { $names += , $entry }
		} elseif ($line.StartsWith('in: ')) {
			$pending = @{ In = $line.Substring(4); Line = $number }
		} elseif ($line.StartsWith('out: ') -and $null -ne $pending) {
			$pending.Out = $line.Substring(5)
			$cases += , $pending
			$pending = $null
		}
	}
	$known = New-ScrubKnown $paths $names
	$failed = 0
	$single = @()
	foreach ($case in $cases) {
		$got = ConvertTo-ScrubbedText $case.In $known
		$single += , $got
		if (-not (Test-CaseLine $got $case.Out)) {
			$failed++
			Write-Output "FAIL line $($case.Line): $($case.In)"
			Write-Output "  got:  $got"
			Write-Output "  want: $($case.Out)"
		}
	}
	# All the lines at once, as a file is scrubbed, say what each says alone.
	$whole = (ConvertTo-ScrubbedText (($cases | ForEach-Object { $_.In }) -join "`r`n") $known) -split "`r`n"
	for ($i = 0; $i -lt $cases.Count; $i++) {
		if ($whole[$i] -cne $single[$i]) {
			$failed++
			Write-Output "FAIL line $($cases[$i].Line): scrubbed in a file it reads '$($whole[$i])', alone '$($single[$i])'"
		}
	}
	if ($cases.Count -eq 0) { $failed++ }
	Write-Output "self-test: $($cases.Count) cases, $failed failed"
}

# --- The report (src/ReportBundle.h) -----------------------------------------------------------------------------

$script:PartMax = [int64](3 * 1024 * 1024)
$script:PartHead = [int64](512 * 1024)
$script:ReportPrefix = 'F4Multiplayer-report-'
$script:Kinds = [ordered]@{
	Log         = "this launch's plugin log"
	PreviousLog = "the previous launch's plugin log"
	CrashReport = "the mod's newest crash report"
	HangReport  = "the mod's newest hang report"
	CrashLogger = "a crash logger's newest crash log"
	F4seLog     = "F4SE's log of the game's last start"
}

function Test-StampedName([string]$Name, [string]$Prefix) {
	return $Name -cmatch ('^' + [regex]::Escape($Prefix) + '[0-9]{4}-[0-9]{2}-[0-9]{2}_[0-9]{2}-[0-9]{2}-[0-9]{2}\.txt$')
}

function Get-ReportPart([string]$Dir) {
	$parts = @()
	foreach ($pair in @(@('Log', 'F4Multiplayer.log'), @('PreviousLog', 'F4Multiplayer.1.log'))) {
		$path = Join-Path $Dir $pair[1]
		if (Test-Path -LiteralPath $path -PathType Leaf) { $parts += , [pscustomobject]@{ Kind = $pair[0]; Path = $path; Shown = $pair[1] } }
	}
	$files = @(Get-ChildItem -LiteralPath $Dir -File -Force -ErrorAction SilentlyContinue)
	foreach ($pair in @(@('CrashReport', 'F4Multiplayer-crash-'), @('HangReport', 'F4Multiplayer-hang-'))) {
		$newest = @($files | Where-Object { Test-StampedName $_.Name $pair[1] } | Sort-Object -Property Name -Descending) | Select-Object -First 1
		if ($newest) { $parts += , [pscustomobject]@{ Kind = $pair[0]; Path = $newest.FullName; Shown = $newest.Name } }
	}
	# A crash logger's crash-<time>.log, in the folder or one below it (Buffout 4, Addictol, Crash Logger).
	$logs = @($files | ForEach-Object { [pscustomobject]@{ File = $_; Shown = $_.Name } })
	foreach ($sub in @(Get-ChildItem -LiteralPath $Dir -Directory -Force -ErrorAction SilentlyContinue)) {
		$logs += @(Get-ChildItem -LiteralPath $sub.FullName -File -Force -ErrorAction SilentlyContinue | ForEach-Object { [pscustomobject]@{ File = $_; Shown = "$($sub.Name)/$($_.Name)" } })
	}
	$logger = @($logs | Where-Object { $_.File.Name.Length -gt 10 -and $_.File.Name -match '^crash-.*\.log$' } | Sort-Object -Property { $_.File.LastWriteTimeUtc } -Descending) | Select-Object -First 1
	if ($logger) { $parts += , [pscustomobject]@{ Kind = 'CrashLogger'; Path = $logger.File.FullName; Shown = $logger.Shown } }
	$f4se = Join-Path $Dir 'f4se.log'
	if (Test-Path -LiteralPath $f4se -PathType Leaf) { $parts += , [pscustomobject]@{ Kind = 'F4seLog'; Path = $f4se; Shown = 'f4se.log' } }
	return $parts
}

function Read-Bytes($Stream, [int64]$At, [int64]$Count) {
	$buffer = New-Object byte[] $Count
	[void]$Stream.Seek($At, [System.IO.SeekOrigin]::Begin)
	$read = 0
	while ($read -lt $Count) {
		$n = $Stream.Read($buffer, $read, $Count - $read)
		if ($n -le 0) { break }
		$read += $n
	}
	if ($read -lt $Count) {
		$short = New-Object byte[] $read
		[System.Array]::Copy($buffer, $short, $read)
		$buffer = $short
	}
	return , $buffer
}

# A file's text: all of it up to 3 MB, or else its first 512 KB and its end, each cut at a line's end (Read, Joined).
function Read-ReportFile([string]$Path) {
	$stream = [System.IO.File]::Open($Path, [System.IO.FileMode]::Open, [System.IO.FileAccess]::Read, [System.IO.FileShare]'ReadWrite, Delete')
	try {
		$size = $stream.Length
		if ($size -le $script:PartMax) {
			$all = Read-Bytes $stream 0 $size
			return $script:Utf8.GetString($all)
		}
		$head = Read-Bytes $stream 0 $script:PartHead
		$tail = Read-Bytes $stream ($size - ($script:PartMax - $script:PartHead)) ($script:PartMax - $script:PartHead)
		$headLength = $head.Length
		$cut = [System.Array]::LastIndexOf($head, [byte]10)
		if ($cut -ge 0) { $headLength = $cut + 1 }
		$tailFrom = 0
		$start = [System.Array]::IndexOf($tail, [byte]10)
		if ($start -ge 0) { $tailFrom = $start + 1 }
		$tailLength = $tail.Length - $tailFrom
		$left = $size - $headLength - $tailLength
		$kb = [math]::Floor(($left + 1023) / 1024)
		return $script:Utf8.GetString($head, 0, $headLength) + "[... $kb KB of this file left out here: the report keeps a long file's start and end ...]`n" + $script:Utf8.GetString($tail, $tailFrom, $tailLength)
	} finally {
		$stream.Dispose()
	}
}

function Format-Size([int64]$Bytes) {
	if ($Bytes -lt 1024) { return "$Bytes bytes" }
	return "$([math]::Floor(($Bytes + 1023) / 1024)) KB"
}

function Format-Age([TimeSpan]$Age) {
	$minutes = [math]::Floor($Age.TotalMinutes)
	if ($minutes -lt 1) { return 'less than a minute before this report' }
	if ($minutes -lt 120) { return "$minutes min before this report" }
	if ($minutes -lt 48 * 60) { return "$([math]::Floor($minutes / 60)) hours before this report" }
	return "$([math]::Floor($minutes / (24 * 60))) days before this report"
}

function Test-Under([string]$Path, [string]$Folder) {
	return $Folder.Length -gt 0 -and $Path.StartsWith($Folder, [System.StringComparison]::OrdinalIgnoreCase)
}

# This PC's folders and names (BugReport.cpp's Install).
function Get-MachineKnown {
	$paths = @()
	$names = @()
	$userFolder = [Environment]::GetFolderPath([Environment+SpecialFolder]::UserProfile)
	if ($userFolder) { $paths += , @{ Text = $userFolder; Label = '%USERPROFILE%' } }
	if ($env:USERPROFILE -and -not (Test-Under $env:USERPROFILE $userFolder)) { $paths += , @{ Text = $env:USERPROFILE; Label = '%USERPROFILE%' } }
	foreach ($pair in @(@('MyDocuments', '%DOCUMENTS%'), @('LocalApplicationData', '%LOCALAPPDATA%'), @('ApplicationData', '%APPDATA%'))) {
		$path = [Environment]::GetFolderPath([Environment+SpecialFolder]$pair[0])
		if ($path -and -not (Test-Under $path $userFolder)) { $paths += , @{ Text = $path; Label = $pair[1] } }
	}
	$user = [Environment]::UserName
	if ($user -and -not (Test-CommonUserName $user)) { $names += , @{ Text = $user; Label = '%USERNAME%' } }
	$computer = [Environment]::MachineName
	if ($computer) { $names += , @{ Text = $computer; Label = '%COMPUTERNAME%' } }
	return New-ScrubKnown $paths $names
}

function Write-Report([string]$Dir) {
	$known = Get-MachineKnown
	$now = Get-Date
	$parts = @(Get-ReportPart $Dir)
	$gathered = @()
	foreach ($part in $parts) {
		$text = $null
		$size = [int64]0
		$age = [TimeSpan]::Zero
		try {
			$item = Get-Item -LiteralPath $part.Path -Force
			$size = $item.Length
			$age = $now - $item.LastWriteTime
			$text = Read-ReportFile $part.Path
		} catch {
			$text = $null
		}
		$gathered += , [pscustomobject]@{ Part = $part; Text = $text; Size = $size; Age = $age }
	}
	$out = New-Object System.Text.StringBuilder
	[void]$out.Append("F4Multiplayer bug report, $($now.ToString('yyyy-MM-dd HH:mm:ss', [System.Globalization.CultureInfo]::InvariantCulture)) (written by F4Multiplayer-report.ps1, outside the game)`n")
	[void]$out.Append("Attach this one file to your bug report: https://github.com/Jolley71717/F4Multiplayer/issues/new?template=bug_report.yml`n")
	[void]$out.Append("Taken out of every file below: any name an older build of the mod logged; Steam IDs (as ~ aliases: the same account has the same alias all through this file); the last part of IP addresses; e-mail addresses; your Windows user name, computer name and user folder (%USERNAME%, %COMPUTERNAME%, %USERPROFILE%). No .dmp file is ever in it. It is plain text: read it before you post it.`n")
	[void]$out.Append("This script can't know the Steam names of the players and friends your game saw (only the mod knows them): look for them in the file and take them out before you post it.`n")
	[void]$out.Append("It holds:`n")
	foreach ($kind in $script:Kinds.Keys) {
		$found = @($gathered | Where-Object { $_.Part.Kind -eq $kind }) | Select-Object -First 1
		$describe = $script:Kinds[$kind]
		if (-not $found) {
			[void]$out.Append("  ${describe}: none`n")
		} else {
			$shown = ConvertTo-ScrubbedText $found.Part.Shown $known
			if ($null -eq $found.Text) {
				[void]$out.Append("  ${describe}: $shown couldn't be read`n")
			} else {
				[void]$out.Append("  ${describe}: $shown ($(Format-Size $found.Size), written $(Format-Age $found.Age))`n")
			}
		}
	}
	$problem = ''
	$f4seLog = @($gathered | Where-Object { $_.Part.Kind -eq 'F4seLog' -and $null -ne $_.Text }) | Select-Object -First 1
	if ($f4seLog) { $problem = Get-PluginLoadProblem $f4seLog.Text }
	if ($problem) { [void]$out.Append("`nFound in f4se.log:`n$(ConvertTo-ScrubbedText $problem $known)`n") }
	foreach ($one in $gathered) {
		if ($null -eq $one.Text) { continue }
		$shown = ConvertTo-ScrubbedText $one.Part.Shown $known
		[void]$out.Append("`n===== ${shown}: $($script:Kinds[$one.Part.Kind]) =====`n")
		$scrubbed = ConvertTo-ScrubbedText $one.Text $known
		[void]$out.Append($scrubbed)
		if (-not $scrubbed.EndsWith("`n")) { [void]$out.Append("`n") }
		[void]$out.Append("===== end of $shown =====`n")
	}
	$name = $script:ReportPrefix + $now.ToString('yyyy-MM-dd_HH-mm-ss', [System.Globalization.CultureInfo]::InvariantCulture) + '.txt'
	$path = Join-Path $Dir $name
	$partial = "$path.tmp"
	[System.IO.File]::WriteAllText($partial, $out.ToString(), $script:Utf8)
	Move-Item -LiteralPath $partial -Destination $path -Force
	# The newest three stay, as the mod keeps them, and none half-written.
	$reports = @(Get-ChildItem -LiteralPath $Dir -File -Force | Where-Object { Test-StampedName $_.Name $script:ReportPrefix } | Sort-Object -Property Name -Descending)
	foreach ($old in ($reports | Select-Object -Skip 3)) { Remove-Item -LiteralPath $old.FullName -Force -ErrorAction SilentlyContinue }
	foreach ($tmp in @(Get-ChildItem -LiteralPath $Dir -File -Force -Filter "$($script:ReportPrefix)*.txt.tmp")) { Remove-Item -LiteralPath $tmp.FullName -Force -ErrorAction SilentlyContinue }
	return [pscustomobject]@{ Path = $path; Parts = $parts.Count; Problem = $problem }
}

function Wait-Enter {
	if ($NoPause) { return }
	try { [void](Read-Host 'Press Enter to close') } catch { }
}

# --- F4SE's log: did it load the mod? -----------------------------------------------------------------------------

# What f4se.log (F4SE writes it at every start of the game, next to the mod's log) says when F4SE couldn't load the mod,
# in plain words; '' when it loaded it, or the log says nothing either way. F4SE logs each plugin's result on one line:
#   plugin F4Multiplayer.dll (00000001 F4Multiplayer 001C0000) loaded correctly (handle 2)
#   plugin F4Multiplayer.dll (00000000  00000000) couldn't load plugin 126 (handle 0)
# the number after "couldn't load plugin" being Windows' error. A player sees that as F4SE's "couldn't load plugin"
# message at the game's start, and the mod, never having run, writes no log of its own.
function Get-PluginLoadProblem([string]$Text) {
	$lines = @($Text -split "`r?`n")
	$failed = @($lines | Where-Object { $_ -match 'F4Multiplayer\.dll' -and $_ -match "could(?:n't| ?not) load" }) | Select-Object -First 1
	if ($failed) {
		$code = ''
		if ($failed -match "could(?:n't| ?not) load(?: plugin)?\D{0,20}?(?<code>[0-9]+)") { $code = $Matches['code'] }
		$meaning = switch ($code) {
			'126' { ' (error 126: a file the mod needs is missing, or the mod''s own file is)' }
			'127' { ' (error 127: a file the mod needs is older than the one it was built with)' }
			'5' { ' (error 5: access denied, most often by an antivirus)' }
			'225' { ' (error 225: an antivirus says the file holds a virus)' }
			'193' { ' (error 193: the file is damaged)' }
			default { if ($code) { " (error $code)" } else { '' } }
		}
		return @(
			"F4SE couldn't load F4Multiplayer.dll the last time the game started$meaning. Windows refused the file, so the mod never ran and wrote no log of its own. The usual causes:"
			"  - An antivirus blocked or quarantined the file. Look in its quarantine or history, restore the file and allow it, then reinstall the mod."
			"  - A mod manager left a broken or missing file. Reinstall the mod. With Vortex, keep its staging folder on the same drive as the game."
			"  - With older versions of the mod (0.28 and before): no Microsoft Visual C++ runtime on the PC. Update the mod (newer versions need none), or install Microsoft's latest Visual C++ Redistributable for Visual Studio 2015-2022 (x64)."
			"F4SE's line: $($failed.Trim())"
		) -join "`n"
	}
	# F4SE looked for plugins and found no F4Multiplayer.dll among them.
	if (@($lines | Where-Object { $_ -match '^scanning plugin directory' }).Count -gt 0 -and @($lines | Where-Object { $_ -match 'F4Multiplayer' }).Count -eq 0) {
		return "F4SE didn't find F4Multiplayer.dll the last time the game started: it isn't in the game's Data\F4SE\Plugins folder. Install the mod again (INSTALL.md); with Mod Organizer 2, start the game from Mod Organizer 2."
	}
	return ''
}

# --- Run ---------------------------------------------------------------------------------------------------------

if ($SelfTest) {
	Invoke-SelfTest $SelfTest
	return
}
if ($F4seLog) {
	$problem = Get-PluginLoadProblem ([System.IO.File]::ReadAllText($F4seLog, $script:Utf8))
	if ($problem) { Write-Output $problem }
	return
}

if (-not $Folder) {
	$Folder = Join-Path ([Environment]::GetFolderPath([Environment+SpecialFolder]::MyDocuments)) 'My Games\Fallout4\F4SE'
}
if (-not (Test-Path -LiteralPath $Folder -PathType Container)) {
	Write-Host "There is no $Folder folder: has the game run with F4SE on this PC? (Run this script with -Folder <path> for another folder.)"
	Wait-Enter
	exit 1
}
try {
	$written = Write-Report $Folder
} catch {
	Write-Host "The bug report couldn't be written: $($_.Exception.Message)"
	Wait-Enter
	exit 1
}
Write-Host "Bug report written: $($written.Path)"
Write-Host "Attach that one file to your bug report: https://github.com/Jolley71717/F4Multiplayer/issues/new?template=bug_report.yml"
Write-Host "This script can't know the Steam names of the players and friends your game saw: open the file in Notepad and take out any you find before you post it."
if ($written.Parts -eq 0) { Write-Host "(No log or crash report was in that folder, so the file holds only its header.)" }
if ($written.Problem) {
	Write-Host ''
	Write-Host $written.Problem
}
if (-not $NoPause) {
	try { Start-Process -FilePath 'explorer.exe' -ArgumentList "/select,`"$($written.Path)`"" } catch { }
}
Wait-Enter
