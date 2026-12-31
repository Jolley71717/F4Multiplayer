# Helpers for package.ps1 and promote.ps1 (dot-sourced). Windows PowerShell 5.1.

Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem

# PowerShell does not stop when a program fails; this does.
function Assert-Native([string]$What) {
	if ($LASTEXITCODE) { throw "$What failed (exit code $LASTEXITCODE)" }
}

function Get-Sha256([string]$Path) {
	(Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash.ToLowerInvariant()
}

# Zips the contents of $Stage, folders first, with '/' between the parts of every name. Compress-Archive
# in Windows PowerShell 5.1 writes '\', which unzip on Linux or a Steam Deck keeps as part of a file
# name instead of making folders.
function New-Zip([string]$Stage, [string]$Zip) {
	if (Test-Path -LiteralPath $Zip) { Remove-Item -Force -LiteralPath $Zip }
	$prefix = (Resolve-Path -LiteralPath $Stage).ProviderPath.TrimEnd('\').Length + 1
	$archive = [IO.Compression.ZipFile]::Open($Zip, [IO.Compression.ZipArchiveMode]::Create)
	try {
		foreach ($dir in Get-ChildItem -LiteralPath $Stage -Recurse -Directory | Sort-Object FullName) {
			[void]$archive.CreateEntry($dir.FullName.Substring($prefix).Replace('\', '/') + '/')
		}
		foreach ($file in Get-ChildItem -LiteralPath $Stage -Recurse -File | Sort-Object FullName) {
			$name = $file.FullName.Substring($prefix).Replace('\', '/')
			[void][IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $name, [IO.Compression.CompressionLevel]::Optimal)
		}
	} finally {
		$archive.Dispose()
	}
	$bad = @(Get-ZipEntryNames $Zip | Where-Object { $_.Contains('\') })
	if ($bad) { throw "Zip entries named with '\' in ${Zip}: $($bad -join ', ')" }
}

function Get-ZipEntryNames([string]$Zip) {
	$archive = [IO.Compression.ZipFile]::OpenRead($Zip)
	try { $archive.Entries | ForEach-Object { $_.FullName } } finally { $archive.Dispose() }
}

function Expand-Zip([string]$Zip, [string]$Destination) {
	if (Test-Path -LiteralPath $Destination) { Remove-Item -Recurse -Force -LiteralPath $Destination }
	[IO.Compression.ZipFile]::ExtractToDirectory($Zip, $Destination)
}

# What no shipped file may contain: a Windows profile path, or this PC's user name, profile folder or
# computer name. (Not the git author: xmake.lua puts it in the DLL's version block on purpose.) A
# short user name or one that is a common word ("dev", "game") can turn up in a binary by chance; the
# scan then refuses the package, and the fix is to package from an account with a distinctive name.
function Get-LeakPatterns {
	@('Users\', 'Users/', $env:USERNAME, (Split-Path $env:USERPROFILE -Leaf), $env:COMPUTERNAME) |
		Where-Object { $_ -and $_.Length -ge 3 } | Select-Object -Unique
}

# The patterns found in $Bytes as 8-bit text or as UTF-16LE (at either byte alignment), ignoring case.
function Find-Leaks([byte[]]$Bytes, [string[]]$Patterns) {
	$latin1 = [Text.Encoding]::GetEncoding(28591)  # one char per byte, so binaries search as text
	$text = $latin1.GetString($Bytes)
	foreach ($pattern in $Patterns) {
		$wide = $latin1.GetString([Text.Encoding]::Unicode.GetBytes($pattern))
		if ($text.IndexOf($pattern, [StringComparison]::OrdinalIgnoreCase) -ge 0 -or
			$text.IndexOf($wide, [StringComparison]::OrdinalIgnoreCase) -ge 0) {
			$pattern
		}
	}
}

# The scan must see a profile path in both encodings, or it would pass anything.
function Assert-LeakScanWorks {
	foreach ($probe in @([Text.Encoding]::Unicode.GetBytes("MZ`0C:\Users\x\src"), [Text.Encoding]::ASCII.GetBytes("MZ`0C:\Users\x\src"))) {
		if (-not (Find-Leaks $probe @('Users\'))) { throw 'The leak scan missed a profile path in its own self-test' }
	}
}

# No game plugin, archive or script goes into a release: we ship none, and the test plugin (tools\rig\testmod) is for the rig
# alone. Gives the offending files' names.
function Find-GamePlugins([string]$Folder) {
	@(Get-ChildItem -LiteralPath $Folder -Recurse -File | Where-Object { $_.Extension -in '.esp', '.esm', '.esl', '.ba2', '.bsa', '.pex', '.psc' -or $_.Name -like 'F4MPTest*' } | ForEach-Object Name)
}

function Assert-GamePluginScanWorks {
	$probe = Join-Path ([IO.Path]::GetTempPath()) ('f4mp-plugin-scan-' + [guid]::NewGuid())
	try {
		New-Item -ItemType Directory -Force (Join-Path $probe 'Scripts\F4MPTest') | Out-Null
		foreach ($f in 'F4MPTest.esp', 'F4MPTest - Main.ba2', 'Scripts\F4MPTest\StoryQuest.pex', 'fine.txt') { [IO.File]::WriteAllText((Join-Path $probe $f), 'x') }
		if (@(Find-GamePlugins $probe).Count -ne 3) { throw 'The scan for game plugins missed one in its own self-test' }
	} finally { Remove-Item -Recurse -Force $probe -ErrorAction SilentlyContinue }
}

# A version as xmake.lua, the tags and dist\RELEASE-*.md name it ("0.8.9" or "0.8.9-rc2") as four
# numbers to compare, or $null for anything else. A release counts as the rc after all of its rcs.
function ConvertTo-ReleaseVersion([string]$Text) {
	if (-not ($Text -match '^(\d+)\.(\d+)\.(\d+)(-rc(\d+))?$')) { return $null }
	$rc = [int]::MaxValue
	if ($Matches[5]) { $rc = [int]$Matches[5] }
	return ,@([int]$Matches[1], [int]$Matches[2], [int]$Matches[3], $rc)
}

# -1, 0 or 1 as version $A is older than, the same as or newer than $B, by number and not as text:
# 0.8.10 is newer than 0.8.9, and 0.8.9-rc2 is newer than 0.8.9-rc1 and older than 0.8.9.
function Compare-ReleaseVersion([string]$A, [string]$B) {
	$left = ConvertTo-ReleaseVersion $A
	$right = ConvertTo-ReleaseVersion $B
	if ($null -eq $left) { throw "'$A' is not a version like 0.8.9 or 0.8.9-rc2" }
	if ($null -eq $right) { throw "'$B' is not a version like 0.8.9 or 0.8.9-rc2" }
	for ($i = 0; $i -lt 4; $i++) {
		if ($left[$i] -lt $right[$i]) { return -1 }
		if ($left[$i] -gt $right[$i]) { return 1 }
	}
	return 0
}

# The names of the notes in $Dir (RELEASE-<version>.md) for versions newer than $Version. Files there
# named for no version are left out.
function Get-NewerReleaseNotes([string]$Dir, [string]$Version) {
	foreach ($note in Get-ChildItem -LiteralPath $Dir -Filter 'RELEASE-*.md' -File) {
		$noteVersion = $note.BaseName.Substring('RELEASE-'.Length)
		if ($null -ne (ConvertTo-ReleaseVersion $noteVersion) -and (Compare-ReleaseVersion $noteVersion $Version) -gt 0) {
			$note.Name
		}
	}
}

# Every release page links the code signing policy (SignPath Foundation's terms name the download page). The notes file
# is the page, so packaging an rc and promoting a release both refuse notes without this line.
$CodeSigningPolicyLink = '[Code signing policy](https://github.com/Jolley71717/F4Multiplayer#code-signing-policy)'
function Test-CodeSigningPolicyLink([string]$Path) {
	(Test-Path -LiteralPath $Path) -and (Get-Content -LiteralPath $Path -Raw).Contains($CodeSigningPolicyLink)
}

# Where the Visual Studio in $Versions (vswhere's range: '[17.0,18.0)' is 2022) with the x64 C++ tools
# is installed, the Build Tools included, or $null. xmake can't say: with --vs naming one that isn't
# installed, xmake config succeeds with whichever is, and the build then fails on its packages.
function Find-VisualStudio([string]$Versions) {
	$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
	if (-not (Test-Path -LiteralPath $vswhere)) { return $null }
	$found = @(& $vswhere -products * -version $Versions -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -latest -property installationPath)
	if ($LASTEXITCODE -or -not $found -or -not $found[0]) { return $null }
	return "$($found[0])".Trim()
}

# The plugin's own menu movies to package: <Name>.swf for every ui\<Name>\<Name>.as (ui\shared holds only
# code they share), compiled from source. $Movies is the folder package.yml compiles them into on GitHub; without it,
# each is read from dist\movies, where tools\flash\build.ps1 builds it on this PC, and one that git tracks is
# refused: what ships is built from source, never a committed binary. No ui\ folder, no movies.
function Get-MenuMovies([string]$Root, [string]$Movies) {
	$ui = Join-Path $Root 'ui'
	$names = @()
	if (Test-Path -LiteralPath $ui -PathType Container) {
		$names = @(Get-ChildItem -LiteralPath $ui -Directory | Where-Object {
				$_.Name -ne 'shared' -and (Test-Path -LiteralPath (Join-Path $_.FullName "$($_.Name).as") -PathType Leaf)
			} | ForEach-Object { $_.Name } | Sort-Object)
	}
	if (-not $names) {
		if ($Movies) { throw "-Movies $Movies was given, but there is no ui\<Name>\<Name>.as that needs a movie" }
		return
	}
	foreach ($name in $names) {
		if ($Movies) {
			$file = Join-Path $Movies "$name.swf"
		} else {
			$file = Join-Path $Root "dist\movies\$name.swf"
			if (git -C $Root ls-files -- "dist/movies/$name.swf" "ui/$name/$name.swf") {
				throw "$name.swf is committed: a package holds only movies built from source (tools\flash\build.ps1, or package.yml)"
			}
		}
		if (-not (Test-Path -LiteralPath $file -PathType Leaf)) {
			throw "There is no $file to package: compile ui\ first (tools\flash\build.ps1 here, or package on GitHub with package.yml)"
		}
		(Resolve-Path -LiteralPath $file).ProviderPath
	}
}

# Runs every unit test once, in four parts side by side as build.yml does (tools\tests.sh, by Git for Windows' bash), and throws
# unless all of them passed. With a time limit: a server test that deadlocks would otherwise hang packaging for good. The parts
# take about 5 minutes on a hosted runner, so the limit leaves room for a slow one.
function Invoke-UnitTests([string]$Tests, [string]$Root, [double]$LimitMinutes) {
	$core = "$(git --exec-path)"  # <Git>/mingw64/libexec/git-core
	Assert-Native 'git --exec-path'
	$bash = [IO.Path]::GetFullPath((Join-Path $core '..\..\..\bin\bash.exe'))  # never System32's, which is WSL
	if (-not (Test-Path -LiteralPath $bash)) { throw "There is no $bash to run tools\tests.sh with" }
	$out = Join-Path ([IO.Path]::GetTempPath()) ('f4mp-tests-' + [guid]::NewGuid())
	New-Item -ItemType Directory -Force $out | Out-Null
	$said = Join-Path $out 'said.log'
	$before = $env:TESTS, $env:TESTS_OUT
	try {
		$env:TESTS = $Tests.Replace('\', '/')
		$env:TESTS_OUT = $out.Replace('\', '/')
		$run = Start-Process -FilePath $bash -ArgumentList 'tools/tests.sh', '4' -WorkingDirectory $Root -NoNewWindow -PassThru -RedirectStandardOutput $said
	} finally {
		$env:TESTS, $env:TESTS_OUT = $before
	}
	$null = $run.Handle  # Windows PowerShell 5.1 loses the exit code of a process whose handle was never read
	$ended = $run.WaitForExit([int]($LimitMinutes * 60 * 1000))
	if (-not $ended) {
		Get-Process | Where-Object { $_.Path -eq $Tests } | Stop-Process -Force  # each part; the script then ends by itself
		if (-not $run.WaitForExit(30000)) { $run.Kill() }
	}
	Get-Content -LiteralPath $said
	if (-not $ended -or $run.ExitCode) {
		# The last lines say how far each part got: the test after the last one listed is the one that was running.
		foreach ($log in Get-ChildItem -LiteralPath $out -Filter 'part-*.log' | Sort-Object Name) {
			"$($log.Name), its last lines:"
			Get-Content -LiteralPath $log.FullName -Tail 15
		}
		if (-not $ended) { throw "F4MPTests did not finish within $LimitMinutes minutes (a test is stuck or the machine is slow; its output so far is in $out)" }
		throw "F4MPTests failed (tools\tests.sh gave $($run.ExitCode); its output is in $out)"
	}
	Remove-Item -Recurse -Force -LiteralPath $out
}

# Runs the one unit test that reads the plugin's DLL (tests\EngineIdsTests.cpp) on the DLL in a zip, and throws unless it ran and
# passed. It skips itself without a DLL beside it, as in package.yml's tests job, which has none.
function Assert-EngineIdsOf([string]$Zip, [string]$Tests, [string]$Root) {
	$folder = Join-Path ([IO.Path]::GetTempPath()) ('f4mp-ids-' + [guid]::NewGuid())
	New-Item -ItemType Directory -Force $folder | Out-Null
	Expand-Zip $Zip $folder
	Copy-Item -LiteralPath (Join-Path $folder 'F4SE\Plugins\F4Multiplayer.dll') $folder
	Copy-Item -LiteralPath $Tests (Join-Path $folder 'F4MPTests.exe')
	Push-Location $Root  # the test finds the sources from here
	try {
		$said = @(& (Join-Path $folder 'F4MPTests.exe') 'every ID CommonLibF4 brings into the plugin')
		$failed = $LASTEXITCODE
	} finally {
		Pop-Location
	}
	$said
	if ($failed -or -not ($said -match '^1 tests, 0 failed') -or ($said -match 'skipped')) { throw "The engine ids test did not pass on the DLL in $Zip" }
	Remove-Item -Recurse -Force -LiteralPath $folder
}

# Reads a file of key=value lines (a manifest, a soak verdict) into a hashtable.
function Read-KeyValues([string]$Path) {
	$values = @{}
	foreach ($line in Get-Content -LiteralPath $Path) {
		if ($line -match '^\s*([A-Za-z0-9_]+)\s*=\s*(.*?)\s*$') { $values[$Matches[1]] = $Matches[2] }
	}
	$values
}

# Where in a PE file's bytes an address of the loaded image is.
function Get-PeOffset([byte[]]$Bytes, [uint32]$Rva) {
	$pe = [BitConverter]::ToInt32($Bytes, 0x3C)
	$sectionTable = $pe + 24 + [BitConverter]::ToUInt16($Bytes, $pe + 20)
	for ($i = 0; $i -lt [BitConverter]::ToUInt16($Bytes, $pe + 6); $i++) {
		$s = $sectionTable + 40 * $i
		$va = [BitConverter]::ToUInt32($Bytes, $s + 12)
		if ($Rva -ge $va -and $Rva -lt $va + [BitConverter]::ToUInt32($Bytes, $s + 16)) { return [int]($Rva - $va + [BitConverter]::ToUInt32($Bytes, $s + 20)) }
	}
	throw "address $Rva is not in the file"
}

# Where in a 64-bit DLL's bytes an export of this name points, or -1. Read from the export table: the name alone is in
# the plugin's DLL anyway, as it looks its own version block up by it.
function Find-PeExport([byte[]]$Bytes, [string]$Name) {
	$table = [BitConverter]::ToUInt32($Bytes, [BitConverter]::ToInt32($Bytes, 0x3C) + 24 + 112)
	if ($table -eq 0) { return -1 }
	$t = Get-PeOffset $Bytes $table
	$functions = Get-PeOffset $Bytes ([BitConverter]::ToUInt32($Bytes, $t + 28))
	$names = Get-PeOffset $Bytes ([BitConverter]::ToUInt32($Bytes, $t + 32))
	$ordinals = Get-PeOffset $Bytes ([BitConverter]::ToUInt32($Bytes, $t + 36))
	for ($i = 0; $i -lt [BitConverter]::ToUInt32($Bytes, $t + 24); $i++) {
		$at = Get-PeOffset $Bytes ([BitConverter]::ToUInt32($Bytes, $names + 4 * $i))
		if ([Text.Encoding]::ASCII.GetString($Bytes, $at, [Array]::IndexOf($Bytes, [byte]0, $at) - $at) -ceq $Name) {
			return Get-PeOffset $Bytes ([BitConverter]::ToUInt32($Bytes, $functions + 4 * [BitConverter]::ToUInt16($Bytes, $ordinals + 2 * $i)))
		}
	}
	-1
}

# What F4SE reads of the plugin before it loads it (F4SEPlugin_Version, src/commonlibf4-plugin.cpp.in). A DLL without it
# links all the same, and F4SE then leaves it out. The places are F4SE's PluginVersionData.
function Assert-VersionBlock([string]$Path, [string]$Version) {
	$b = [IO.File]::ReadAllBytes($Path)
	foreach ($name in 'F4SEPlugin_Load', 'F4SEPlugin_Version') {
		if ((Find-PeExport $b $name) -lt 0) { throw "$Path does not export ${name}: F4SE won't load it" }
	}
	$at = Find-PeExport $b 'F4SEPlugin_Version'
	$number = { param($Offset) [BitConverter]::ToUInt32($b, $at + $Offset) }
	$pack = { param([string]$Text) $p = [int[]]$Text.Split('.'); [uint32]($p[0] * 0x1000000 + $p[1] * 0x10000 + $p[2] * 0x10) }
	$name = [Text.Encoding]::ASCII.GetString($b, $at + 8, 256).Split([char]0)[0]
	$wrong = @(
		if ((& $number 0) -ne 1) { "data version $(& $number 0), not 1" }
		if ((& $number 4) -ne (& $pack $Version)) { "plugin version 0x$((& $number 4).ToString('X8')), not $Version" }
		if ($name -cne 'F4Multiplayer') { "name '$name'" }
		if ((& $number 0x208) -ne 6) { "address independence $(& $number 0x208), not 6 (the Address Library of 1.10.980 and of 1.11.137 on)" }
		if ((& $number 0x20C) -ne 6) { "structure independence $(& $number 0x20C), not 6 (the layouts of 1.10.980 and of 1.11.137 on)" }
		if ((& $number 0x210) -ne (& $pack '1.11.240')) { "game version 0x$((& $number 0x210).ToString('X8')), not 1.11.240" }
		if ((& $number 0x214) -ne 0) { 'a second game version' }
		if ((& $number 0x254) -ne 0 -or (& $number 0x258) -ne 0) { 'a reserved field that is not 0' }
	)
	if ($wrong) { throw "$Path has a wrong F4SE version block: $($wrong -join '; ')" }
	"F4SE version block: $name $Version for 1.11.240, as it should be"
}

# The DLLs a PE file (.exe, .dll) imports, from its import directory and its delay-load one, read from the file itself
# (no dumpbin needed).
function Get-PeImports([string]$Path) {
	$b = [IO.File]::ReadAllBytes($Path)
	$pe = [BitConverter]::ToInt32($b, 0x3C)
	if ([BitConverter]::ToUInt32($b, $pe) -ne 0x4550) { throw "$Path is no PE file" }
	$sectionCount = [BitConverter]::ToUInt16($b, $pe + 6)
	$optional = $pe + 24
	$directories = $optional + $(if ([BitConverter]::ToUInt16($b, $optional) -eq 0x20B) { 112 } else { 96 })
	$sectionTable = $optional + [BitConverter]::ToUInt16($b, $pe + 20)
	$toOffset = {
		param([uint32]$Rva)
		for ($i = 0; $i -lt $sectionCount; $i++) {
			$s = $sectionTable + 40 * $i
			$va = [BitConverter]::ToUInt32($b, $s + 12)
			$size = [Math]::Max([BitConverter]::ToUInt32($b, $s + 8), [BitConverter]::ToUInt32($b, $s + 16))
			if ($Rva -ge $va -and $Rva -lt $va + $size) { return [int]($Rva - $va + [BitConverter]::ToUInt32($b, $s + 20)) }
		}
		throw "$Path has an address outside its sections"
	}
	$readName = {
		param([uint32]$Rva)
		$at = & $toOffset $Rva
		$end = [Array]::IndexOf($b, [byte]0, $at)
		[Text.Encoding]::ASCII.GetString($b, $at, $end - $at)
	}
	# directory 1: imports (20-byte entries, the name at +12); 13: delay-load imports (32-byte entries, the name at +4)
	foreach ($directory in @(@(1, 20, 12), @(13, 32, 4))) {
		$rva = [BitConverter]::ToUInt32($b, $directories + 8 * $directory[0])
		if ($rva -eq 0) { continue }
		$entry = & $toOffset $rva
		while ($true) {
			$name = [BitConverter]::ToUInt32($b, $entry + $directory[2])
			if ($name -eq 0) { break }
			& $readName $name
			$entry += $directory[1]
		}
	}
}

# The Visual C++ runtime DLLs among a binary's imports: none for one that links the runtime in (xmake.lua).
function Get-RuntimeImports([string]$Path) {
	@(Get-PeImports $Path | Where-Object { $_ -match '^(msvcp|vcruntime|concrt|vcomp|vccorlib|ucrtbase)[0-9d_]*\.dll$|^api-ms-win-crt-' })
}
