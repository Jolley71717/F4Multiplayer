# Makes the release from a release candidate that held, without building anything: the release zips
# hold the rc's own files, byte for byte, so what was soaked is what ships (its plugin log still says
# "build rcN <commit>"; the notes say the release is identical to rcN). One file differs: the About page's
# release-notes.md becomes the release's own notes, dist\RELEASE-X.Y.Z.md, in place of the rc's tester notes.
#
#   tools\promote.ps1 -Rc v0.8.6-rc3
#
# At its end it closes the issues the release ships (tools\close-shipped-issues.ps1) once the GitHub release is
# published; -NoIssueClose skips that.
#
# Needs, in dist\out: the rc's zip and manifest from tools\package.ps1 -Label rc3, and the rc's soak
# verdict (soak-verdict.txt, see docs\RELEASING.md) naming the same commit and DLL with verdict=PASS.
# The tag v0.8.6-rc3 must point at the manifest's commit. Writes F4Multiplayer-0.8.6.zip and
# F4Multiplayer-0.8.6-nexus.zip, then prints the commands that publish them.
param(
	[Parameter(Mandatory = $true)][string]$Rc,
	[string]$OutDir = '',  # where the rc's files are and the release's go (dist\out)
	[string]$Verdict = '',  # the soak verdict (<OutDir>\soak-verdict.txt)
	[switch]$NoIssueClose  # skip the closing of the issues the release ships (tools\close-shipped-issues.ps1)
)

$ErrorActionPreference = 'Stop'

$root = Split-Path $PSScriptRoot -Parent
Set-Location $root
. (Join-Path $PSScriptRoot 'release-lib.ps1')

$env:Path = "C:\Program Files\Git\cmd;" + $env:Path
if (-not $OutDir) { $OutDir = Join-Path $root 'dist\out' }
$OutDir = (Resolve-Path -LiteralPath $OutDir).ProviderPath
if (-not $Verdict) { $Verdict = Join-Path $OutDir 'soak-verdict.txt' }

if ($Rc -notmatch '^v(\d+\.\d+\.\d+)-(rc\d+)$') { throw "-Rc takes an rc tag such as v0.8.6-rc3, not '$Rc'" }
$version = $Matches[1]
$label = $Matches[2]
$rcName = "F4Multiplayer-$version-$label"
$rcZip = Join-Path $OutDir "$rcName.zip"
$manifestPath = Join-Path $OutDir "$rcName.manifest.txt"
$releaseNotes = Join-Path $root "dist\RELEASE-$version.md"
foreach ($path in $rcZip, $manifestPath, $Verdict, $releaseNotes) {
	if (-not (Test-Path -LiteralPath $path)) { throw "Missing $path" }
}
if (-not (Test-CodeSigningPolicyLink $releaseNotes)) { throw "$releaseNotes has no '$CodeSigningPolicyLink' line (the notes become the release page, docs\RELEASING.md)" }

# The rc is the one that was packaged, from a commit, and that commit is the tag.
$manifest = Read-KeyValues $manifestPath
if ($manifest['dirty'] -ne 'false') { throw "$rcName was packaged from uncommitted changes (-AllowDirty); it can't be released" }
if ($manifest['version'] -ne $version) { throw "The manifest is for version $($manifest['version']), not $version" }
if ((Get-Sha256 $rcZip) -ne $manifest['zip_sha256']) { throw "$rcName.zip is not the zip its manifest describes" }
$commit = $manifest['commit']
$tagged = git rev-parse --verify --quiet "$Rc^{commit}"
if (-not $tagged) { throw "There is no tag $Rc (tag the rc's commit first: git tag $Rc $commit)" }
if ($tagged.Trim() -ne $commit) { throw "$Rc points at $($tagged.Trim()), but $rcName was built from $commit" }

# What was soaked: the verdict must be for this commit and this DLL, and a pass.
$soak = Read-KeyValues $Verdict
$soakCommit = "$($soak['commit'])"
if ($soak['verdict'] -ne 'PASS') { throw "The soak verdict in $Verdict is '$($soak['verdict'])', not PASS" }
if ($soakCommit.Length -lt 7 -or -not $commit.StartsWith($soakCommit)) { throw "The soak verdict is for commit '$soakCommit', not $commit" }
if ($soak['dll_sha256'] -ne $manifest['dll_sha256']) { throw "The soak verdict is for a different DLL ($($soak['dll_sha256'])) than $rcName.zip holds" }

$stage = Join-Path $OutDir 'promote-stage'
Expand-Zip $rcZip $stage
try {
	$dll = Join-Path $stage 'F4SE\Plugins\F4Multiplayer.dll'
	if ((Get-Sha256 $dll) -ne $manifest['dll_sha256']) { throw "The DLL in $rcName.zip is not the one its manifest names" }
	# The About page's notes: the release's, not the rc's ("A test build of ...").
	Copy-Item -LiteralPath $releaseNotes (Join-Path $stage 'F4SE\Plugins\F4Multiplayer\release-notes.md') -Force

	$name = "F4Multiplayer-$version"
	$zip = Join-Path $OutDir "$name.zip"
	New-Zip $stage $zip
	# The Nexus upload leaves out the dedicated server, as tools\package.ps1 -Nexus does.
	Remove-Item -LiteralPath (Join-Path $stage 'F4Multiplayer\F4MPServer.exe')
	$nexusZip = Join-Path $OutDir "$name-nexus.zip"
	New-Zip $stage $nexusZip
} finally {
	Remove-Item -Recurse -Force -LiteralPath $stage
}

# Crash logs from the release are read with the rc's .pdb, under the release's name too.
$rcPdb = Join-Path $OutDir $manifest['pdb']
$pdb = "symbols/$name-$($commit.Substring(0, 7)).pdb"
if (Test-Path -LiteralPath $rcPdb) {
	Copy-Item -LiteralPath $rcPdb (Join-Path $OutDir $pdb)
} else {
	Write-Warning "No $rcPdb on this PC: crash logs from the release can't be symbolized here"
}

@(
	"version=$version"
	"label=$($manifest['label'])"
	"commit=$commit"
	'dirty=false'
	"zip=$name.zip"
	"zip_sha256=$(Get-Sha256 $zip)"
	"dll_sha256=$($manifest['dll_sha256'])"
	"pdb=$pdb"
	"enet=$($manifest['enet'])"
	if ($manifest['libsodium']) { "libsodium=$($manifest['libsodium'])" }
	if ($manifest['movies_sha256']) { "movies_sha256=$($manifest['movies_sha256'])" }  # the rc's own movies, byte for byte
	"promoted_from=$Rc"
) | Set-Content -LiteralPath (Join-Path $OutDir "$name.manifest.txt") -Encoding ASCII

# The rig's restore point (tools\rig\releases.lock): this release's line, written here so nobody has to. Its zip is the
# one published below, so its hash is the one GitHub's digest of the asset will show; the PDB is the rc's, never published.
# runplan.sh puts back the newest release that file names, so until the line reaches main the rig keeps putting back the
# release before this one: nothing breaks in between. A PDB this PC doesn't have leaves the line without one.
$lockPath = Join-Path $root 'tools\rig\releases.lock'
$pdbPath = Join-Path $OutDir $pdb
$lockLine = "$version zip=$(Get-Sha256 $zip) dll=$($manifest['dll_sha256'])"
if (Test-Path -LiteralPath $pdbPath) { $lockLine += " pdb=$(Get-Sha256 $pdbPath)" }
$lockLines = @(Get-Content -LiteralPath $lockPath | Where-Object { $_ -notmatch "^$([regex]::Escape($version)) " })
# LF, as the file is kept in git (Set-Content would write CRLF, and the next lock PR would show every line changed)
[System.IO.File]::WriteAllText($lockPath, ((@($lockLines + $lockLine) -join "`n") + "`n"), [System.Text.Encoding]::ASCII)
# The rig's stage keeps the PDB beside the zip (runplan.sh fetches the zip itself from the release once it is published).
$rigStage = Join-Path $env:USERPROFILE "F4MP-VM\stage\releases\$version"
if ((Test-Path -LiteralPath (Join-Path $env:USERPROFILE 'F4MP-VM\stage')) -and (Test-Path -LiteralPath $pdbPath)) {
	New-Item -ItemType Directory -Force -Path $rigStage | Out-Null
	Copy-Item -LiteralPath $pdbPath (Join-Path $rigStage (Split-Path $pdb -Leaf)) -Force
}

"Promoted $Rc to $zip (and $nexusZip)"
"tools\rig\releases.lock has $version's line now: commit it on a branch and open a PR once the release is published"
"  (the rig keeps putting back the release before it until that PR is merged)"
"Publish it:"
"  git tag v$version $commit"
"  git push origin v$version"
"  gh release create v$version `"$zip`" `"$nexusZip`" --title $version --notes-file dist/RELEASE-$version.md"
"Nexus, when you decide (dist/NEXUS-$version.txt holds its changelog, one line per entry):"
"  gh workflow run nexus-upload.yml -f tag=v$version"

# Closes the issues this release ships (tools\close-shipped-issues.ps1), once the GitHub release exists: an issue closes
# when its fix ships, not when it merges. A failure here warns and never fails the promotion; run it by hand later.
if ($NoIssueClose) {
	"Issues: skipped (-NoIssueClose)"
} else {
	$releaseTag = "v$version"
	try {
		# Windows PowerShell 5.1 turns a native command's stderr into a terminating error under 'Stop', and gh writes
		# "release not found" there: asked under 'Continue', so an unpublished release is told apart from a failure.
		$published = $false
		$eap = $ErrorActionPreference
		$ErrorActionPreference = 'Continue'
		try {
			gh release view $releaseTag --json tagName 2>$null | Out-Null
			$published = ($LASTEXITCODE -eq 0)
		} finally {
			$ErrorActionPreference = $eap
		}
		if (-not $published) {
			Write-Warning "$releaseTag is not published yet, so no issue is closed. After publishing: tools\close-shipped-issues.ps1 -Tag $releaseTag -Apply"
		} else {
			& (Join-Path $PSScriptRoot 'close-shipped-issues.ps1') -Tag $releaseTag -Apply
		}
	} catch {
		Write-Warning "Closing the shipped issues failed: $($_.Exception.Message). Run tools\close-shipped-issues.ps1 -Tag $releaseTag -Apply by hand."
	}
}
