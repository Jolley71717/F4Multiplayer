# Builds a release from a committed tree, runs the unit tests and packages it for players.
#
# Produces dist\out\F4Multiplayer-<version>[-<label>].zip, laid out like a Data folder so Vortex or
# Mod Organizer 2 can install it directly, plus the standalone server. Beside it go a manifest (the
# commit, the build label and the DLL's SHA-256, which tools\promote.ps1 checks) and, under symbols\,
# the .pdb for reading crash logs from exactly this build. docs\RELEASING.md has the order: package,
# then tag the commit the manifest names, then publish.
param(
	[string]$Mode = 'releasedbg',
	[string]$Label = '',  # "rc3" for a release candidate: named in the zip, and with the commit in the plugin log
	[switch]$Nexus,  # the Nexus upload: without F4MPServer.exe (only dedicated servers need it, and it is one more compiled file for their scanner); the GitHub release carries the full zip
	[string]$OutDir = '',  # where the zip goes (dist\out); a scratch folder for trying the script out
	[string]$Movies = '',  # the compiled menu movies (ui\<Name>\<Name>.as), as package.yml builds them; without it, from dist\movies
	[switch]$AllowDirty  # local experiments only: packages uncommitted changes, the build calls itself "-dirty" and promote.ps1 refuses it
)

$ErrorActionPreference = 'Stop'

# A dirty build packaged under an rc's name in dist\out would replace that rc's zip and manifest, the
# ones its soak verdict was given for.
if ($AllowDirty -and $Label -and -not $OutDir) { throw "-AllowDirty with -Label needs -OutDir (a scratch folder), so it can't replace a real rc's package" }

if ($Movies) { $Movies = (Resolve-Path -LiteralPath $Movies).ProviderPath }
$root = Split-Path $PSScriptRoot -Parent
Set-Location $root
. (Join-Path $PSScriptRoot 'release-lib.ps1')

$env:Path = "C:\Program Files\xmake;C:\Program Files\Git\cmd;" + $env:Path
if (-not $OutDir) { $OutDir = Join-Path $root 'dist\out' }
New-Item -ItemType Directory -Force $OutDir | Out-Null
$OutDir = (Resolve-Path -LiteralPath $OutDir).ProviderPath

# The label goes into a C++ string literal and into file names.
if ($Label -notmatch '^[A-Za-z0-9.-]*$') { throw "Label '$Label' may hold only letters, digits, '.' and '-'" }
$version = (Select-String -Path xmake.lua -Pattern 'set_version\("([^"]+)"\)').Matches[0].Groups[1].Value
if ($version -notmatch '^\d+\.\d+\.\d+$') { throw "xmake.lua's set_version is '$version', not a version like 0.8.9" }

# What is packaged is a commit: no changes to tracked files, and an rc's notes are part of it.
$changed = @(git status --porcelain --untracked-files=no)
Assert-Native 'git status'
$untracked = @(git status --porcelain | Where-Object { $_.StartsWith('?? ') } | ForEach-Object { $_.Substring(3).Trim('"') } |
	Where-Object { -not $_.StartsWith('.claude/') -and -not $_.StartsWith('dist/out/') -and $_ -notmatch '^ui/[^/]+/[^/]+\.swf$' })
# xmake.lua compiles every source file under these folders by pattern, so an untracked one would be
# built into the package although the commit doesn't have it.
$compiled = @($untracked | Where-Object { $_ -match '^(src|common|bot|tests)/' })
$untracked = @($untracked | Where-Object { $compiled -notcontains $_ })
if ($untracked) { Write-Warning "Untracked files (not packaged, but check they belong nowhere): $($untracked -join ', ')" }
$problems = @()
if ($changed) { $problems += "uncommitted changes:`n  $($changed -join "`n  ")" }
if ($compiled) { $problems += "untracked files that would be compiled in:`n  $($compiled -join "`n  ")" }
if ($Label) {
	$notes = "dist/RELEASE-$version-$Label.md"
	if (-not (git ls-files -- $notes)) { $problems += "$notes is not committed (the rc's commit carries its notes)" }
	if (-not (Test-CodeSigningPolicyLink (Join-Path $root $notes))) { $problems += "$notes has no '$CodeSigningPolicyLink' line (the notes become the release page, docs\RELEASING.md)" }
}
# set_version is bumped by hand, so notes for a newer version mean it was missed: an rc was once
# packaged as 0.8.7-rc1 that way. A release's own notes are written alongside its rcs, so they don't
# count against one.
$packaged = $version
if ($Label -match '^rc\d+$') { $packaged = "$version-$Label" }
$newer = @(Get-NewerReleaseNotes (Join-Path $root 'dist') $packaged | Where-Object { $_ -ne "RELEASE-$version.md" })
if ($newer) { $problems += "dist has notes for a newer version than $packaged ($($newer -join ', ')): bump set_version in xmake.lua, or check -Label" }
if ($problems) {
	if (-not $AllowDirty) { throw "Not packaging: $($problems -join '; ')" }
	Write-Warning "Packaging anyway (-AllowDirty): $($problems -join '; ')"
}

# Text that has gone stale in what players read before.
foreach ($doc in 'dist\INSTALL.md', 'dist\NEXUS.md') {
	if (Select-String -LiteralPath $doc -Pattern 'F9 point' -SimpleMatch -Quiet) { throw "$doc still says the emotes are on F9 (F9 is the game's quickload)" }
	if (Select-String -LiteralPath $doc -Pattern "face and hair aren't copied" -SimpleMatch -Quiet) { throw "$doc still says friends' faces aren't copied (they are since 0.8.9)" }
	if (Select-String -LiteralPath $doc -Pattern 'Cyrillic or CJK' -SimpleMatch -Quiet) { throw "$doc still says Cyrillic needs the game in that language (only Japanese and Chinese do)" }
}

# Looked for before the build, which takes minutes. None while there is no ui\.
$menuMovies = @(Get-MenuMovies $root $Movies)

# The plugin's first log lines name the build: "F4Multiplayer build rc3 1a2b3c4".
$commit = (git rev-parse HEAD).Trim()
Assert-Native 'git rev-parse'
$sha = $commit.Substring(0, 7)
if ($problems) { $sha += '-dirty' }
$env:F4MP_LABEL = "$Label $sha".Trim()

# -P .: in a worktree nested inside another checkout, xmake would otherwise build the outer one.
# --tracy= and --runmap=n: never with Tracy's client or the run map, whatever the worktree was configured with.
# -p windows -a x64: the folder the build is read from below, whatever xmake would pick by itself (a
# shell from Git for Windows makes it guess another platform) or the worktree was configured with.
# --vs=2022: the Visual Studio CONTRIBUTING.md names, not whichever newer one is also installed. xmake
# doesn't refuse one that is missing (it configures with another), so it is looked for first.
# Its output is kept for a failure; Windows PowerShell 5.1 would stop at xmake's first line on stderr.
if (-not (Find-VisualStudio '[17.0,18.0)')) {
	throw ("Visual Studio 2022 with its C++ tools is not installed. Install Visual Studio 2022 (or its Build Tools) " +
		"with the 'Desktop development with C++' workload; releases are built with that one.")
}
$preference = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
try {
	$configOutput = @(xmake config -P . -p windows -a x64 --vs=2022 -m $Mode --tracy= --runmap=n -y 2>&1 | ForEach-Object { "$_" })
	$configFailed = $LASTEXITCODE
} finally {
	$ErrorActionPreference = $preference
}
if ($configFailed) {
	$configOutput
	if ($configOutput -match 'cannot get program for') {
		throw ("xmake config found no C++ compiler although Visual Studio 2022 is installed. If it was just updated, " +
			"clear xmake's remembered toolchain: xmake config -c -P . -p windows -a x64 --vs=2022 -m $Mode")
	}
	throw "xmake config failed (exit code $configFailed)"
}
xmake build -P . -y  # every default target, the unit tests included
Assert-Native 'xmake build'

$build = Join-Path $root "build\windows\x64\$Mode"
# With a time limit: a server test that deadlocks would otherwise hang packaging for good. The whole run takes about
# 7 minutes on a developer's PC and has taken over 10 on a hosted runner, so the limit leaves room for a slow one.
$testLimitMinutes = 25
$testLog = [IO.Path]::GetTempFileName()
$tests = Start-Process -FilePath (Join-Path $build 'F4MPTests.exe') -WorkingDirectory $root -NoNewWindow -PassThru -RedirectStandardOutput $testLog
$null = $tests.Handle  # Windows PowerShell 5.1 loses the exit code of a process whose handle was never read
if (-not $tests.WaitForExit($testLimitMinutes * 60 * 1000)) {
	$tests.Kill()
	$tests.WaitForExit()
	# The last lines say how far it got: the test after the last one listed is the one that was running.
	$done = @(Get-Content -LiteralPath $testLog)
	"F4MPTests: $($done.Count) lines of output before the limit; the last of them:"
	$done | Select-Object -Last 15
	throw "F4MPTests did not finish within $testLimitMinutes minutes (a test is stuck or the machine is slow; its output so far is in $testLog)"
}
$testsFailed = $tests.ExitCode
Get-Content -LiteralPath $testLog | Where-Object { -not $_.StartsWith('ok ') }
Remove-Item -LiteralPath $testLog
if ($testsFailed) { throw "F4MPTests: $testsFailed test(s) failed" }

$suffix = ''
if ($Label) { $suffix += "-$Label" }
if ($Nexus) { $suffix += '-nexus' }
$name = "F4Multiplayer-$version$suffix"
$zip = Join-Path $OutDir "$name.zip"
$stage = Join-Path $OutDir 'stage'

if (Test-Path $stage) { Remove-Item -Recurse -Force $stage }
New-Item -ItemType Directory -Force (Join-Path $stage 'F4SE\Plugins') | Out-Null
New-Item -ItemType Directory -Force (Join-Path $stage 'F4Multiplayer') | Out-Null

Copy-Item (Join-Path $build 'F4Multiplayer.dll') (Join-Path $stage 'F4SE\Plugins')
if ([Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes((Join-Path $build 'F4Multiplayer.dll'))).Contains('TRACY_')) {
	throw 'F4Multiplayer.dll was built with Tracy (xmake f --tracy=...): a profiling build is never packaged'
}
if ([Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes((Join-Path $build 'F4Multiplayer.dll'))).Contains('runmap 1 blocks')) {
	throw 'F4Multiplayer.dll was built with the run map (xmake f --runmap=y): a test build is never packaged'
}
Assert-VersionBlock (Join-Path $build 'F4Multiplayer.dll') $version | Write-Host
# The C++ runtime is linked in (xmake.lua): a binary that imports the Visual C++ runtime DLLs doesn't load on a PC
# without a recent Visual C++ Redistributable (F4SE's "couldn't load plugin").
foreach ($binary in 'F4Multiplayer.dll', 'F4MPServer.exe') {
	$runtime = @(Get-RuntimeImports (Join-Path $build $binary))
	if ($runtime) { throw "$binary imports the Visual C++ runtime ($($runtime -join ', ')): it must link it in (xmake.lua, build.c++.msvc.runtime)" }
}
# No F4Multiplayer.ini: the plugin writes it from the defaults compiled in (dist\F4Multiplayer.ini, xmake.lua) when
# there is none and adds the keys an older file lacks (src\Config.cpp). Shipped, a mod manager or an extract over Data
# replaced a player's settings with it on every update.
# The mod's texts in every language (Text.cpp reads Data\F4SE\Plugins\F4Multiplayer\lang\<code>.txt).
$lang = Join-Path $stage 'F4SE\Plugins\F4Multiplayer\lang'
New-Item -ItemType Directory -Force $lang | Out-Null
$langFiles = @(Get-ChildItem (Join-Path $root 'dist\lang') -Filter '*.txt' -File)
if (-not ($langFiles | Where-Object { $_.Name -eq 'en.txt' })) { throw 'dist\lang has no en.txt' }
Copy-Item $langFiles.FullName $lang
# Our co-op rules for quest mods (docs\COOP-RULES.md), one file a plugin.
$rules = Join-Path $stage 'F4SE\Plugins\F4Multiplayer\CoopRules'
New-Item -ItemType Directory -Force $rules | Out-Null
Get-ChildItem (Join-Path $root 'dist\CoopRules') -Filter '*.txt' -File | Copy-Item -Destination $rules
# The multiplayer menu's About page (UiPages.cpp).
Copy-Item (Join-Path $root 'dist\about.txt') (Join-Path $stage 'F4SE\Plugins\F4Multiplayer')
# This version's release notes, for the About page's link: an rc's own (promote.ps1 puts the release's in the release).
$releaseNotes = Join-Path $root "dist\RELEASE-$version$(if ($Label) { "-$Label" }).md"
if (Test-Path $releaseNotes) {
	Copy-Item $releaseNotes (Join-Path $stage 'F4SE\Plugins\F4Multiplayer\release-notes.md')
}
# The menu movies, where the game looks for menus: Data\Interface, in a folder of ours.
if ($menuMovies) {
	$interface = Join-Path $stage 'Interface\F4Multiplayer'
	New-Item -ItemType Directory -Force $interface | Out-Null
	Copy-Item -LiteralPath $menuMovies $interface
}
if (-not $Nexus) { Copy-Item (Join-Path $build 'F4MPServer.exe') (Join-Path $stage 'F4Multiplayer') }
Copy-Item (Join-Path $root 'dist\INSTALL.md') (Join-Path $stage 'F4Multiplayer')
# The bug report for a game that won't start (INSTALL.md, "Problems"): plain text players run and can read.
Copy-Item (Join-Path $root 'dist\F4Multiplayer-report.ps1') (Join-Path $stage 'F4Multiplayer')
Copy-Item (Join-Path $root 'LICENSE') (Join-Path $stage 'F4Multiplayer')
if (Get-ChildItem $stage -Recurse -File -Filter 'F4Multiplayer.ini') {
	Remove-Item -Recurse -Force $stage
	throw 'The package holds an F4Multiplayer.ini: it would replace a player''s settings on every update (the plugin writes the file itself)'
}

# Players' text files get CRLF, as they always had: the checkout has LF (.gitattributes).
$latin1 = [Text.Encoding]::GetEncoding(28591)  # byte for byte: nothing but the line ends changes
foreach ($file in Get-ChildItem $stage -Recurse -File | Where-Object { $_.Extension -in '.txt', '.md', '.ps1' -or $_.Name -eq 'LICENSE' }) {
	$text = $latin1.GetString([IO.File]::ReadAllBytes($file.FullName))
	[IO.File]::WriteAllBytes($file.FullName, $latin1.GetBytes(($text -replace '\r?\n', "`r`n")))
}

# No game plugin, archive or script: the test plugin (tools\rig\testmod) never ships.
Assert-GamePluginScanWorks
$plugins = @(Find-GamePlugins $stage)
if ($plugins) {
	Remove-Item -Recurse -Force $stage
	throw "The package holds game plugins, archives or scripts: $($plugins -join ', ')"
}

# Nothing in the zip may name this PC or its user.
Assert-LeakScanWorks
$patterns = @(Get-LeakPatterns)
$leaks = foreach ($file in Get-ChildItem $stage -Recurse -File) {
	$found = @(Find-Leaks ([IO.File]::ReadAllBytes($file.FullName)) $patterns)
	if ($found) { "$($file.Name) ($($found.Count) pattern(s))" }
}
if ($leaks) {
	Remove-Item -Recurse -Force $stage
	throw "Build paths or this PC's names leaked into: $($leaks -join ', ')"
}

New-Zip $stage $zip
$dllHash = Get-Sha256 (Join-Path $stage 'F4SE\Plugins\F4Multiplayer.dll')
Remove-Item -Recurse -Force $stage

# The .pdb stays out of the zip (it is full of build paths, so it is never uploaded anywhere); it is
# kept here, named for this exact build, for reading crash logs from it.
$symbols = Join-Path $OutDir 'symbols'
New-Item -ItemType Directory -Force $symbols | Out-Null
$pdb = "$name-$sha.pdb"
Copy-Item (Join-Path $build 'F4Multiplayer.pdb') (Join-Path $symbols $pdb)

$enet = (Select-String -Path xmake.lua -Pattern 'add_requires\("enet ([^"]+)"\)').Matches[0].Groups[1].Value
$libsodium = (Select-String -Path xmake.lua -Pattern 'add_requires\("libsodium ([^"]+)"').Matches[0].Groups[1].Value
$manifest = Join-Path $OutDir "$name.manifest.txt"
@(
	"version=$version"
	"label=$env:F4MP_LABEL"
	"commit=$commit"
	"dirty=$([bool]$problems)".ToLowerInvariant()
	"zip=$name.zip"
	"zip_sha256=$(Get-Sha256 $zip)"
	"dll_sha256=$dllHash"
	"pdb=symbols/$pdb"
	"enet=$enet"
	"libsodium=$libsodium"
	# The menu movies are built with their build dates cleared, so these match a vet.yml run on the same sources.
	if ($menuMovies) { "movies_sha256=$(@($menuMovies | ForEach-Object { "$(Split-Path $_ -Leaf):$(Get-Sha256 $_)" }) -join ' ')" }
) | Set-Content -LiteralPath $manifest -Encoding ASCII

"Packaged $zip"
"  build $env:F4MP_LABEL, DLL sha256 $dllHash"
"  manifest $manifest"
if ($Label -and -not $problems) { "Next: git tag v$version-$Label $commit, then the release (docs\RELEASING.md)." }
