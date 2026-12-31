<#
.SYNOPSIS
  Puts CommonLibF4's class layouts on a copy of the analyzed Ghidra project of Fallout4.exe, so its decompiled code
  names fields instead of offsets (tools/engine-audit/README.md, "Typed").

.DESCRIPTION
  1. Build: MSVC compiles CommonLibF4's headers twice. First with /d1reportAllClassLayout, for every class it lays out
     and its size; then a file that names each of them, with debug info, linked into a PDB of nothing but types. Every
     offset in it is the compiler's own, from the headers. A class is trusted when its header static_asserts its size
     and that size is the compiled one (classes.tsv: name, size, trusted).
  2. Apply: copies the analyzed project (fo4full) to fo4typed once, then runs ApplyTypes.java on the copy.
  Then DumpAll.java on fo4typed writes the typed text (README).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File tools/engine-audit/types.ps1             # both
  powershell -ExecutionPolicy Bypass -File tools/engine-audit/types.ps1 -Build      # the PDB only (no Ghidra)
  powershell -ExecutionPolicy Bypass -File tools/engine-audit/types.ps1 -Apply      # on the PDB already built
#>
[CmdletBinding()]
param(
	[switch]$Build,
	[switch]$Apply,
	[string]$Repo = '',
	[string]$CommonLib = '',
	[string]$Out = "$env:USERPROFILE\tools\engine-types",
	[string]$Ghidra = "$env:USERPROFILE\tools\ghidra_12.2_PUBLIC",
	[string]$Jdk = "$env:USERPROFILE\tools\jdk-25.0.5.1+2",
	[string]$Project = "$env:USERPROFILE\tools\ghidra-full",
	[string]$From = 'fo4full',
	[string]$To = 'fo4typed',
	[string]$MaxMem = '18G',
	[int]$MaxCpu = 16,
	[string]$Game = 'C:\Program Files (x86)\Steam\steamapps\common\Fallout 4'
)
$ErrorActionPreference = 'Stop'
if (-not $Build -and -not $Apply) { $Build = $true; $Apply = $true }
# (Windows PowerShell has no $PSScriptRoot in a default value)
if (-not $Repo) { $Repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path }
if (-not $CommonLib) { $CommonLib = Join-Path $Repo 'lib\commonlibf4' }
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$pdb = Join-Path $Out 'CommonLibF4.pdb'
$classes = Join-Path $Out 'classes.tsv'
$basesTsv = Join-Path $Out 'bases.tsv'

function Get-VcVars {
	$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
	if (Test-Path -LiteralPath $vswhere) {
		$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
		if ($vs) { return Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat' }
	}
	$found = Get-ChildItem -Path "${env:ProgramFiles(x86)}\Microsoft Visual Studio", "$env:ProgramFiles\Microsoft Visual Studio" -Recurse -Filter vcvars64.bat -ErrorAction SilentlyContinue | Select-Object -First 1
	if (-not $found) { throw 'types: no MSVC (vcvars64.bat) found' }
	return $found.FullName
}

# Runs one command line in MSVC's environment, its output to a file; returns the exit code.
function Invoke-Msvc([string]$Line, [string]$Log) {
	$cmd = Join-Path $Out 'msvc.cmd'
	Set-Content -LiteralPath $cmd -Encoding ascii -Value "@echo off`r`ncall `"$script:vcvars`" >nul 2>nul`r`ncd /d `"$Out`"`r`n$Line > `"$Log`" 2>&1 < nul`r`nexit /b %ERRORLEVEL%"
	& cmd /c $cmd
	return $LASTEXITCODE
}

if ($Build) {
	$script:vcvars = Get-VcVars
	# spdlog is the one outside header CommonLibF4's headers include: xmake's copy (the plugin's own build fetches it).
	$spdlog = Get-ChildItem -Path "$env:LOCALAPPDATA\.xmake\packages\s\spdlog" -Recurse -Filter spdlog.h -ErrorAction SilentlyContinue |
		Where-Object { $_.Directory.Name -eq 'spdlog' } | Select-Object -First 1
	if (-not $spdlog) { throw 'types: spdlog not found in xmake''s packages (build the plugin once: xmake build)' }
	$inc = "/I`"$CommonLib\include`" /I`"$CommonLib\lib\commonlib-shared\include`" /I`"$($spdlog.Directory.Parent.FullName)`""
	$flags = '/nologo /c /std:c++latest /EHsc /utf-8 /MT /Zc:preprocessor /permissive- /DSPDLOG_COMPILED_LIB /DSPDLOG_USE_STD_FORMAT /DSPDLOG_WCHAR_TO_UTF8_SUPPORT /DWIN32_LEAN_AND_MEAN /DNOMINMAX'
	$headers = "#include `"F4SE/Impl/PCH.h`"`r`n#include `"RE/Fallout.h`"`r`n"
	# Then the plugin's own mapped structures (types\F4MPTypes.h): the habit in the README, "Adding a structure".
	$ours = Join-Path $PSScriptRoot 'types'
	if (Test-Path (Join-Path $ours 'F4MPTypes.h')) { $headers += "#include `"$ours\F4MPTypes.h`"`r`n" }

	# Pass 1: every class the headers define, as the compiler lays it out.
	Set-Content -LiteralPath (Join-Path $Out 'all.cpp') -Encoding ascii -Value $headers
	Write-Host 'types: laying out the headers (about 2 minutes)'
	$rc = Invoke-Msvc "cl $flags $inc /d1reportAllClassLayout all.cpp" (Join-Path $Out 'layout.txt')
	if ($rc -ne 0) { throw "types: the headers don't compile: see $Out\layout.txt" }
	# And, per class, its direct bases and its own vtable pointer, with their offsets (bases.tsv: class, base|vfptr|
	# vbase, offset, base): ApplyTypes lays each base's members into the class, so this->formID reads on an Actor.
	$sizes = [ordered]@{}
	$bases = New-Object System.Collections.Generic.List[string]
	$cur = $null
	foreach ($l in [IO.File]::ReadLines((Join-Path $Out 'layout.txt'))) {
		if ($l -match '^(?:class|struct|union) (.+?)\tsize\((\d+)\):$') {
			$n = $Matches[1]
			$size = [int]$Matches[2]
			$cur = $null
			if ($n -notmatch '^(RE|Scaleform)::' -or $n -match '<lambda|<unnamed|anonymous|`|\$' -or $sizes.Contains($n)) { continue }
			$sizes[$n] = $size
			$cur = $n
		} elseif ($cur -and $l -match '^\s*(\d+)\t\| \+--- \(base class (.+)\)$') {
			$bases.Add("$cur`tbase`t$($Matches[1])`t$($Matches[2])")
		} elseif ($cur -and $l -match '^\s*(\d+)\t\| \{vfptr\}$') {
			$bases.Add("$cur`tvfptr`t$($Matches[1])`t")
		} elseif ($cur -and $l -match 'virtual base|\{vbptr\}') {
			$bases.Add("$cur`tvbase`t0`t")
		}
	}
	[IO.File]::WriteAllLines((Join-Path $Out 'bases.tsv'), $bases)

	# Trusted: a header's static_assert(sizeof(X) == N) names it and N is its compiled size.
	function Get-Norm([string]$s) { (($s -replace 'RE::', '') -replace '\b(class|struct|union|enum)\s+', '') -replace '\s', '' }
	$bySuffix = @{}
	foreach ($n in $sizes.Keys) {
		$parts = (Get-Norm $n) -split '::(?![^<]*>)'
		for ($i = 0; $i -lt $parts.Count; ++$i) {
			$suffix = $parts[$i..($parts.Count - 1)] -join '::'
			if (-not $bySuffix.ContainsKey($suffix)) { $bySuffix[$suffix] = New-Object System.Collections.Generic.List[string] }
			$bySuffix[$suffix].Add($n)
		}
	}
	$trusted = @{}
	$asserts = 0
	foreach ($h in Get-ChildItem -Path (Join-Path $CommonLib 'include\RE'), (Join-Path $CommonLib 'include\Scaleform'), (Join-Path $PSScriptRoot 'types') -Recurse -Filter *.h) {
		$ns = 'RE'
		foreach ($l in [IO.File]::ReadLines($h.FullName)) {
			if ($l -match '^\s*namespace\s+([A-Za-z_][A-Za-z_0-9:]*)') { $ns = $Matches[1] }
			if ($l -notmatch 'static_assert\(\s*sizeof\(\s*([^()]+?)\s*\)\s*==\s*(0x[0-9A-Fa-f]+|\d+)\s*\)') { continue }
			$asserts++
			$x = Get-Norm $Matches[1]
			$size = [Convert]::ToInt32($Matches[2], $(if ($Matches[2] -like '0x*') { 16 } else { 10 }))
			$cands = @($bySuffix[$x] | Where-Object { $_ -and $sizes[$_] -eq $size })
			if ($cands.Count -gt 1) {
				$inNs = Get-Norm ("$ns::" -replace '^RE::?', '')
				$cands = @($cands | Where-Object { (Get-Norm $_) -eq "$inNs$x" })
			}
			if ($cands.Count -eq 1) { $trusted[$cands[0]] = $true }
		}
	}
	$sizes.Keys | ForEach-Object { "$_`t$($sizes[$_])`t$(if ($trusted[$_]) { 1 } else { 0 })" } | Set-Content -LiteralPath $classes -Encoding utf8
	Write-Host "types: $($sizes.Count) classes, $($trusted.Count) trusted ($asserts size asserts)"

	# Pass 2: each class named in an explicit instantiation (which skips access checks, so private nested classes too),
	# so its full layout goes into the debug info; a line the compiler refuses is dropped and the rest compiled again.
	$touch = New-Object System.Collections.Generic.List[string]
	$touch.Add($headers + 'template <class T> void F4MPTouch(T*) {}')
	$head = ($touch[0] -split "`n").Count
	# (the report's "class RE::X" in a template's arguments is not C++ for a template template argument: names are
	# written without the keywords, all of them qualified)
	foreach ($n in $sizes.Keys) {
		$c = $n -replace '\b(class|struct|union|enum) ', ''
		$touch.Add("template void F4MPTouch<$c>($c*);")
	}
	for ($try = 1; ; ++$try) {
		[IO.File]::WriteAllLines((Join-Path $Out 'touch.cpp'), $touch)
		Write-Host "types: compiling the types ($($touch.Count - 1) classes, try $try)"
		$rc = Invoke-Msvc "cl $flags $inc /Z7 /Od touch.cpp" (Join-Path $Out 'touch.txt')
		if ($rc -eq 0) { break }
		$bad = Select-String -LiteralPath (Join-Path $Out 'touch.txt') -Pattern 'touch\.cpp\((\d+)\)' -AllMatches |
			ForEach-Object { $_.Matches } | ForEach-Object { [int]$_.Groups[1].Value } | Where-Object { $_ -gt $head } | Sort-Object -Unique -Descending
		if (-not $bad -or $try -ge 8) { throw "types: touch.cpp doesn't compile: see $Out\touch.txt" }
		# (the includes and the template are all in $touch[0], $head lines: line n is $touch[n - $head])
		foreach ($b in $bad) { $touch.RemoveAt($b - $head) }
	}
	$rc = Invoke-Msvc "link /nologo /DLL /NOENTRY /DEBUG:FULL /OPT:NOREF /FORCE:UNRESOLVED /OUT:CommonLibF4.dll /PDB:CommonLibF4.pdb touch.obj" (Join-Path $Out 'link.txt')
	if (-not (Test-Path -LiteralPath $pdb)) { throw "types: no PDB: see $Out\link.txt" }
	Write-Host "types: $pdb ($([math]::Round((Get-Item $pdb).Length / 1MB)) MB)"
}

if ($Apply) {
	foreach ($p in @($Ghidra, $Jdk, $pdb, $classes, $basesTsv, (Join-Path $Project "$From.gpr"))) { if (-not (Test-Path -LiteralPath $p)) { throw "not found: $p" } }
	if (Get-Process java -ErrorAction SilentlyContinue) { throw 'types: a Java process is running (another Ghidra?): wait for it, two of them do not fit in memory' }
	if (-not (Test-Path -LiteralPath (Join-Path $Project "$To.gpr"))) {
		Write-Host "types: copying $From to $To"
		Copy-Item -LiteralPath (Join-Path $Project "$From.gpr") -Destination (Join-Path $Project "$To.gpr")
		Copy-Item -LiteralPath (Join-Path $Project "$From.rep") -Destination (Join-Path $Project "$To.rep") -Recurse
	}
	$bin = Join-Path $Game 'Data\F4SE\Plugins\version-1-11-240-0.bin'
	# Ghidra's batch file breaks on a path with parentheses: the game's files by their 8.3 short names.
	$binShort = (New-Object -ComObject Scripting.FileSystemObject).GetFile($bin).ShortPath
	$env:JAVA_HOME = $Jdk
	$env:PATH = "$Jdk\bin;$env:PATH"
	$env:GHIDRA_MAXMEM = $MaxMem
	$headless = Join-Path $Ghidra 'support\analyzeHeadless.bat'
	$log = Join-Path $Out 'apply.log'
	$line = "call `"$headless`" `"$Project`" $To -process Fallout4.exe -noanalysis -max-cpu $MaxCpu -scriptPath `"$PSScriptRoot`" -postScript ApplyTypes.java `"$pdb`" `"$classes`" $binShort `"$CommonLib\include`" `"$basesTsv`""
	$bat = Join-Path $Out 'apply.cmd'
	Set-Content -LiteralPath $bat -Encoding ascii -Value "@echo off`r`n$line > `"$log`" 2>&1 < nul"
	Write-Host "types: applying (log: $log)"
	& cmd /c $bat
	Select-String -LiteralPath $log -Pattern 'ApplyTypes:|ERROR|Exception' | Select-Object -First 40 | ForEach-Object { $_.Line }
}
