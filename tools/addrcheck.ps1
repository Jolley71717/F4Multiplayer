# Checks the game addresses the plugin relies on against the installed game, without starting it: every
# Address Library ID the plugin names in src/ resolves in the installed version-1-11-240-0.bin, an ID inside
# the game's code is the start of a function there, and the code the plugin reads or lists by hand looks as it
# was read (the call from Main::Run into the message loop, the engine's pump the frame check looks for, the
# save anchor's test, the HUD menu's update slot). Run it before cutting a release candidate; it prints each
# check and exits 1 when one fails.
param(
	[string]$GamePath = 'F:\SteamLibrary\steamapps\common\Fallout 4'
)

$ErrorActionPreference = 'Stop'

$root = Split-Path $PSScriptRoot -Parent
$bin = Join-Path $GamePath 'Data\F4SE\Plugins\version-1-11-240-0.bin'
$exe = Join-Path $GamePath 'Fallout4.exe'
foreach ($file in $bin, $exe) {
	if (-not (Test-Path $file)) { throw "not found: $file" }
}

# The Address Library (format 0: a count, then id and offset pairs, both 64-bit).
$db = [IO.File]::ReadAllBytes($bin)
$count = [BitConverter]::ToUInt64($db, 0)
$offsets = @{}
for ($i = 0; $i -lt $count; $i++) {
	$at = 8 + $i * 16
	$offsets[[BitConverter]::ToUInt64($db, $at)] = [BitConverter]::ToUInt64($db, $at + 8)
}

# The game's sections and its unwind table (function begin and end, by offset from the image).
$image = [IO.File]::ReadAllBytes($exe)
$pe = [BitConverter]::ToInt32($image, 0x3C)
$sectionCount = [BitConverter]::ToUInt16($image, $pe + 6)
$optionalSize = [BitConverter]::ToUInt16($image, $pe + 20)
$sections = @()
for ($i = 0; $i -lt $sectionCount; $i++) {
	$at = $pe + 24 + $optionalSize + $i * 40
	$sections += [pscustomobject]@{
		Name = [Text.Encoding]::ASCII.GetString($image, $at, 8).TrimEnd([char]0)
		Va   = [BitConverter]::ToUInt32($image, $at + 12)
		Size = [BitConverter]::ToUInt32($image, $at + 8)
		Raw  = [BitConverter]::ToUInt32($image, $at + 20)
	}
}
$imageBase = [BitConverter]::ToUInt64($image, $pe + 24 + 24)

function SectionOf([uint64]$Offset) {
	foreach ($s in $sections) {
		if ($Offset -ge $s.Va -and $Offset -lt $s.Va + $s.Size) { return $s }
	}
	return $null
}

function BytesAt([uint64]$Offset, [int]$Length) {
	$s = SectionOf $Offset
	if (-not $s) { throw ('+{0:X} is in no section' -f $Offset) }
	$from = [int]($Offset - $s.Va + $s.Raw)
	return $image[$from..($from + $Length - 1)]
}

function FileOffset([uint64]$Rva) {
	$s = SectionOf $Rva
	if (-not $s) { throw ('+{0:X} is in no section' -f $Rva) }
	return [int]($Rva - $s.Va + $s.Raw)
}

# The unwind table: each function with a stack frame, [begin, end), sorted by begin.
$pdata = $sections | Where-Object Name -eq '.pdata'
$begins = New-Object 'System.Collections.Generic.List[uint32]'
$ends = New-Object 'System.Collections.Generic.List[uint32]'
for ($at = $pdata.Raw; $at + 12 -le $pdata.Raw + $pdata.Size; $at += 12) {
	$begin = [BitConverter]::ToUInt32($image, $at)
	if ($begin -eq 0) { break }
	$begins.Add($begin)
	$ends.Add([BitConverter]::ToUInt32($image, $at + 4))
}

# The unwind entry at or before an offset (its index), or -1.
function EntryAtOrBefore([uint64]$Offset) {
	$low = 0
	$high = $begins.Count - 1
	$found = -1
	while ($low -le $high) {
		$middle = [int](($low + $high) / 2)
		if ($begins[$middle] -le $Offset) { $found = $middle; $low = $middle + 1 } else { $high = $middle - 1 }
	}
	return $found
}

# A function begins here: an unwind entry begins here, or (a leaf function, which has none) the offset is in no
# other function's code and follows the padding or return that ends the code before it.
function IsFunctionStart([uint64]$Offset) {
	$entry = EntryAtOrBefore $Offset
	if ($entry -ge 0 -and $begins[$entry] -eq $Offset) { return $true }
	if ($entry -ge 0 -and $Offset -lt $ends[$entry]) { return $false }
	$at = FileOffset $Offset
	return $image[$at] -ne 0xCC -and ($image[$at - 1] -eq 0xCC -or $image[$at - 1] -eq 0xC3)
}

# The imports, by the address of their slot: 'USER32.dll!PeekMessageW'.
$imports = @{}
$importDirectory = [BitConverter]::ToUInt32($image, $pe + 24 + 112 + 8)
if ($importDirectory) {
	for ($at = FileOffset $importDirectory; [BitConverter]::ToUInt32($image, $at + 12) -ne 0; $at += 20) {
		$nameAt = FileOffset ([BitConverter]::ToUInt32($image, $at + 12))
		$dll = [Text.Encoding]::ASCII.GetString($image, $nameAt, [Array]::IndexOf($image, [byte]0, $nameAt) - $nameAt)
		$slots = [BitConverter]::ToUInt32($image, $at + 16)
		$names = [BitConverter]::ToUInt32($image, $at)
		if (-not $names) { $names = $slots }
		for ($i = 0; ; $i++) {
			$thunk = [BitConverter]::ToUInt64($image, (FileOffset ($names + $i * 8)))
			if ($thunk -eq 0) { break }
			if ($thunk -band 0x8000000000000000) { continue }
			$functionAt = (FileOffset $thunk) + 2
			$function = [Text.Encoding]::ASCII.GetString($image, $functionAt, [Array]::IndexOf($image, [byte]0, $functionAt) - $functionAt)
			$imports[[uint64]($slots + $i * 8)] = "$dll!$function"
		}
	}
}

# What a call through an import slot (FF 15 disp32) at an offset calls, or $null.
function ImportCalledAt([uint64]$Offset) {
	$call = BytesAt $Offset 6
	if ($call[0] -ne 0xFF -or $call[1] -ne 0x15) { return $null }
	return $imports[[uint64]($Offset + 6 + [BitConverter]::ToInt32($call, 2))]
}
$failed = 0
function Report([bool]$Ok, [string]$What) {
	if ($Ok) { "ok      $What" } else { "FAILED  $What"; $script:failed++ }
}

function Resolve([uint64]$Id) {
	if ($offsets.ContainsKey($Id)) { return $offsets[$Id] }
	return $null
}

function HexMatches([byte[]]$Bytes, [string]$Pattern) {
	$want = $Pattern -split ' '
	for ($i = 0; $i -lt $want.Count; $i++) {
		if ($want[$i] -ne '??' -and $Bytes[$i] -ne [Convert]::ToByte($want[$i], 16)) { return $false }
	}
	return $true
}

# Every ID the plugin names: REL::ID{ og, ng, ae } (src/Runtime.h), checked here by its last number, 1.11.240's, and
# REL::ID NAME{ n } / REL::ID(n), one number for every runtime (not given an old-gen number yet; counted below).
$ids = [ordered]@{}
$oneNumber = @{}
Get-ChildItem (Join-Path $root 'src') -Recurse -Include *.cpp, *.h | ForEach-Object {
	$file = $_
	$text = [IO.File]::ReadAllText($file.FullName)
	foreach ($m in [regex]::Matches($text, 'REL::ID\s*(\w*)\s*[\{\(]\s*(?:\d+\s*,\s*\d+\s*,\s*(\d+)|(\d+))\s*[\}\)]')) {
		$one = $m.Groups[3].Success
		$id = [uint64]$(if ($one) { $m.Groups[3].Value } else { $m.Groups[2].Value })
		if ($one) { $oneNumber[$id] = $true }
		if (-not $ids.Contains($id)) {
			$name = if ($m.Groups[1].Value) { $m.Groups[1].Value } else { 'REL::ID' }
			$ids[$id] = '{0} ({1})' -f $name, $file.Name
		}
	}
}
Report ($ids.Count -gt 0) ('{0} IDs of ours found in src, {1} of them with one number (no old-gen number yet)' -f $ids.Count, $oneNumber.Count)

foreach ($id in $ids.Keys) {
	$offset = Resolve $id
	if ($null -eq $offset) {
		Report $false ('{0} {1}: not in the Address Library' -f $id, $ids[$id])
		continue
	}
	$s = SectionOf $offset
	if (-not $s) {
		Report $false ('{0} {1}: +{2:X} is in no section' -f $id, $ids[$id], $offset)
	} elseif ($s.Name -eq '.text') {
		Report (IsFunctionStart $offset) ('{0} {1}: +{2:X}, the start of a function' -f $id, $ids[$id], $offset)
	} else {
		Report $true ('{0} {1}: +{2:X} in {3}' -f $id, $ids[$id], $offset, $s.Name)
	}
}

# The code read by hand (1.11.240).
$mainRun = Resolve 4484191
$loop = Resolve 2228915
$pump = Resolve 2228998
$anchor = Resolve 2228018
$hudVtable = Resolve 585176

if ($null -ne $mainRun -and $null -ne $loop) {
	$call = BytesAt ($mainRun + 0x2E) 5
	$target = $mainRun + 0x33 + [BitConverter]::ToInt32($call, 1)
	Report ($call[0] -eq 0xE8 -and $target -eq $loop) ('Main::Run+0x2E calls the message loop +{0:X}' -f $loop)
}
if ($null -ne $pump) {
	# PositionPlayerJob::Run: sub rsp,68, then a loop that peeks, translates and dispatches window messages.
	Report (HexMatches (BytesAt $pump 4) '48 83 EC 68') ('PositionPlayerJob::Run +{0:X} begins as read' -f $pump)
	Report ((ImportCalledAt ($pump + 0x85)) -match '!PeekMessage[AW]$') 'PositionPlayerJob::Run peeks for window messages at +0x85'
	Report ((ImportCalledAt ($pump + 0x95)) -eq 'USER32.dll!TranslateMessage') 'PositionPlayerJob::Run translates them at +0x95'
	Report ((ImportCalledAt ($pump + 0xA0)) -match '!DispatchMessage[AW]$') 'PositionPlayerJob::Run dispatches them at +0xA0'
	$entry = EntryAtOrBefore $pump
	Report ($entry -ge 0 -and $begins[$entry] -eq $pump -and $ends[$entry] -eq $pump + 0xEF) 'PositionPlayerJob::Run is 0xEF bytes long in the unwind table'
}
if ($null -ne $anchor) {
	# push rbx; sub rsp,20; mov rbx,rcx; test rcx,rcx; je; call GetWorldSpace; mov rcx,[rbx+B8] (the parent cell).
	Report (HexMatches (BytesAt $anchor 26) '40 53 48 83 EC 20 48 8B D9 48 85 C9 74 ?? E8 ?? ?? ?? ?? 48 8B 8B B8 00 00 00') ('the save anchor +{0:X} reads the worldspace, then the cell at +B8' -f $anchor)
}
if ($null -ne $hudVtable) {
	$slot = [BitConverter]::ToUInt64((BytesAt ($hudVtable + 4 * 8) 8), 0) - $imageBase
	Report (IsFunctionStart $slot) ('HUDMenu vtable slot 4 (AdvanceMovie, hooked by Compass) is a function, +{0:X}' -f $slot)
}
# The power armor HUD's vtable (RE::VTABLE::PowerArmorHUDMenu[0], hooked by Compass): its class's primary one (the
# RTTI locator before it names PowerArmorHUDMenu at offset 0), and slot 4 a function.
$armorHudVtable = Resolve 1009779
if ($null -eq $armorHudVtable) {
	Report $false 'PowerArmorHUDMenu vtable 1009779: not in the Address Library'
} else {
	$locator = [BitConverter]::ToUInt64((BytesAt ($armorHudVtable - 8) 8), 0) - $imageBase
	$locatorBytes = BytesAt $locator 24
	$type = [BitConverter]::ToUInt32($locatorBytes, 12)
	$name = [Text.Encoding]::ASCII.GetString((BytesAt ($type + 16) 26))
	Report ([BitConverter]::ToUInt32($locatorBytes, 4) -eq 0 -and $name.StartsWith('.?AVPowerArmorHUDMenu@@')) ('PowerArmorHUDMenu vtable +{0:X} is the primary one of PowerArmorHUDMenu' -f $armorHudVtable)
	$slot = [BitConverter]::ToUInt64((BytesAt ($armorHudVtable + 4 * 8) 8), 0) - $imageBase
	Report (IsFunctionStart $slot) ('PowerArmorHUDMenu vtable slot 4 (AdvanceMovie, hooked by Compass) is a function, +{0:X}' -f $slot)
}

# The texture update the position job waits on (TextureWait.cpp, docs/HANG-20261017.md): its state, the wait's loop on
# it, and the walk that hands a batch over when the streamer's pool runs out.
foreach ($pair in @(@(2698346, 0x32FF859), @(2698349, 0x32FF85C), @(2698350, 0x32FF860), @(2698351, 0x32FF868), @(2698352, 0x32FF870), @(2698354, 0x32FF878),
		@(2698358, 0x32FF8B8), @(2698359, 0x32FF8BC), @(2698368, 0x32FF8E8), @(2703490, 0x34485E0), @(2229488, 0xC54910), @(2275476, 0x17C66D0), @(2275477, 0x17C67C0),
		@(2228917, 0xC339D0), @(2228998, 0xC3B030), @(2698032, 0x32DD0FB))) {
	Report ((Resolve $pair[0]) -eq $pair[1]) ('texture update ID {0} is +{1:X}' -f $pair[0], $pair[1])
}
# Where a rip-relative operand points: the instruction at $Offset is $Length bytes long, its disp32 at $DispAt.
function RipTarget([uint64]$Offset, [int]$DispAt, [int]$Length) {
	return $Offset + $Length + [BitConverter]::ToInt32((BytesAt $Offset $Length), $DispAt)
}
$wait = Resolve 2229488
$submit = Resolve 2275477
$pendingAt = Resolve 2698346
$doneAt = Resolve 2698349
$totalAt = Resolve 2698352
$currentAt = Resolve 2698351
if ($null -ne $wait -and $null -ne $submit) {
	Report (HexMatches (BytesAt $wait 6) '41 56 48 83 EC 30') ('the texture wait +{0:X} begins as read' -f $wait)
	$call = BytesAt ($wait + 0x24B) 5
	Report ($call[0] -eq 0xE8 -and ($wait + 0x250 + [BitConverter]::ToInt32($call, 1)) -eq $submit) 'the texture wait hands its batch over (SubmitBatch) at +0x24B'
	# cmp byte [pending],bpl; je; mov eax,[done]; cmp eax,[total]; jae: the loop, at +0x260.
	Report ((HexMatches (BytesAt ($wait + 0x260) 3) '40 38 2D') -and (RipTarget ($wait + 0x260) 3 7) -eq $pendingAt -and
		(RipTarget ($wait + 0x269) 2 6) -eq $doneAt -and (RipTarget ($wait + 0x26F) 2 6) -eq $totalAt) 'the texture wait loops on pending and done < total at +0x260'
	Report ((BytesAt ($wait + 0x30F) 1)[0] -eq 0xC3) 'the texture wait ends at +0x30F (the length TextureWait.cpp looks for on a stack)'
	# The walk (+C53940, by offset: the plugin never calls it): no request from the pool, so mov rcx,[current]; call
	# SubmitBatch; or [pending],al, and it goes on adding to the same batch next frame.
	$handOver = 0xC53ADD
	$call = BytesAt ($handOver + 7) 5
	Report ((RipTarget $handOver 3 7) -eq $currentAt -and $call[0] -eq 0xE8 -and ($handOver + 12 + [BitConverter]::ToInt32($call, 1)) -eq $submit -and
		(HexMatches (BytesAt ($handOver + 12) 2) '08 05') -and (RipTarget ($handOver + 12) 2 6) -eq $pendingAt) 'the texture walk hands a batch over and sets pending when the pool runs out (+C53ADD)'
}
# The call TextureWait::Install patches: Main::OnIdle tests the position flag (cmp byte [flag],sil; je) and calls
# PositionPlayerJob::Run at +0x37F. The plugin checks the call itself at load; this checks the flag test before it too.
$onIdle = Resolve 2228917
$pump = Resolve 2228998
if ($null -ne $onIdle -and $null -ne $pump) {
	$call = BytesAt ($onIdle + 0x37F) 5
	Report ((HexMatches (BytesAt ($onIdle + 0x372) 3) '40 38 35') -and (RipTarget ($onIdle + 0x372) 3 7) -eq (Resolve 2698032) -and
		(HexMatches (BytesAt ($onIdle + 0x379) 2) '0F 84') -and $call[0] -eq 0xE8 -and ($onIdle + 0x384 + [BitConverter]::ToInt32($call, 1)) -eq $pump) 'Main::OnIdle tests the position flag and calls PositionPlayerJob::Run at +0x37F'
}

# The record signature to form type lookup FormTypeGuard::Install patches a byte of (src/game/FormTypeLookup.h): cmp
# ecx,[last signature]; mov edx,ecx; jne +7; mov eax,[last type]; ret; xor eax,eax: the search.
$formType = Resolve 2193107
if ($null -ne $formType) {
	Report ($formType -eq 0x312530) ('the form type lookup ID 2193107 is +{0:X}' -f $formType)
	Report (HexMatches (BytesAt $formType 19) '3B 0D ?? ?? ?? ?? 8B D1 75 07 8B 05 ?? ?? ?? ?? C3 33 C0') 'the form type lookup begins as read'
}

# Havok's angle loop HavokGuard::Install puts a detour on (HavokNan.h, docs/HANG-20261011.md): the constraint setup at
# +156F5C0, and its two copies of the exit test (cmpneqss xmm0,xmm5; movd eax,xmm0; bt eax,0; jb back 0x8B to the top).
$constraints = Resolve 2263389
Report ($constraints -eq 0x156F5C0) ('the constraint setup ID 2263389 is +{0:X}' -f $constraints)
if ($null -ne $constraints) {
	foreach ($at in @(0x2369, 0x3038)) {
		Report (HexMatches (BytesAt ($constraints + $at) 19) 'F3 0F C2 C5 04 66 0F 7E C0 0F BA E0 00 0F 82 75 FF FF FF') ('the constraint setup''s angle loop ends at +{0:X} as read' -f $at)
	}
}

# The six calls Face::Install patches (src/game/FaceHeads.h): each calls the prebuilt-head check UsesPreprocessedHead,
# and nothing else in the game calls it. The plugin checks the six itself at load and patches none unless all match.
$usesPreprocessed = Resolve 2209308
if ($null -ne $usesPreprocessed) {
	Report ($usesPreprocessed -eq 0x6DF3A0) ('the prebuilt-head check 2209308 is +{0:X}' -f $usesPreprocessed)
	foreach ($site in @(@(2192002, 0x191), @(2207435, 0x3B), @(2209307, 0xA7), @(2209326, 0x63), @(2209355, 0x62), @(2209355, 0x88))) {
		$fn = Resolve $site[0]
		if ($null -eq $fn) {
			Report $false ('face site {0}: not in the Address Library' -f $site[0])
			continue
		}
		$at = $fn + $site[1]
		$call = BytesAt $at 5
		Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $usesPreprocessed) ('{0}+0x{1:X} (+{2:X}) calls the prebuilt-head check' -f $site[0], $site[1], $at)
	}
}
# The strength a face's bone sculpt is drawn at (src/game/FaceHeads.h), which Face::MakeBase sets on a copy: a table by
# NPC. The write (2207415: the NPC in rcx, the strength in xmm1) takes the NPC out of the table for a strength of 1 and
# puts it in for any other; the read after it (TESNPC::GetFacialBoneMorphIntensity, 2207416) looks in the same table.
$strengthSet = Resolve 2207415
$strengthGet = Resolve 2207416
if ($null -ne $strengthSet -and $null -ne $strengthGet) {
	# movss [rsp+10],xmm1; sub rsp,28; ucomiss xmm1,[one]; jne; mov [rsp+40],rcx; lea rdx,[rsp+40]; lea rcx,[table]; call;
	# add rsp,28; ret; mov [rsp+48],rcx; lea r9,[rsp+40]; lea rcx,[table]; lea r8,[rsp+38]; lea rdx,[rsp+48]; call
	Report (HexMatches (BytesAt $strengthSet 0x4E) 'F3 0F 11 4C 24 10 48 83 EC 28 0F 2E 0D ?? ?? ?? ?? 75 1B 48 89 4C 24 40 48 8D 54 24 40 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 83 C4 28 C3 48 89 4C 24 48 4C 8D 4C 24 40 48 8D 0D ?? ?? ?? ?? 4C 8D 44 24 38 48 8D 54 24 48 E8 ?? ?? ?? ??') ('the bone strength write 2207415 (+{0:X}) takes the NPC and the strength, as read' -f $strengthSet)
	$one = RipTarget ($strengthSet + 0xA) 3 7
	Report ([BitConverter]::ToSingle((BytesAt $one 4), 0) -eq 1.0) 'the bone strength write takes an NPC out of the table for a strength of 1'
	$table = RipTarget ($strengthSet + 0x1D) 3 7
	# (the insert is handed the table 8 bytes in, as the engine's own copy of a look at +650FE0 hands it)
	Report ((RipTarget ($strengthSet + 0x38) 3 7) -eq $table + 8) ('the bone strength write puts any other strength in the same table (+{0:X})' -f $table)
	# The read: mov rcx,[the table's entries] at +0x26; the strength for an NPC not in it is the same 1 (movss xmm6,[one] at +0xE).
	Report ((HexMatches (BytesAt ($strengthGet + 0x26) 3) '48 8B 0D') -and (RipTarget ($strengthGet + 0x26) 3 7) -eq $table + 0x28 -and (RipTarget ($strengthGet + 0xE) 4 8) -eq $one) 'the bone strength read 2207416 looks in that table, and gives 1 for an NPC not in it'
}

# The two calls Equipment::InstallFrameUse patches (src/game/FrameUse.h): TESFurniture::Activate's call into the
# player's furniture use, and the player's furniture enter's HUD message. The plugin checks each itself at load.
# And WorkshopSync's: the crafting menus' gather asking Workshop::GetWorkshop (CraftingWorkshop.h), and the light maker
# asking Workshop::IsPowered (InstallLights). And Storage::InstallGather's: the two calls to Workshop::AddOtherContainers
# (the host's supply lines, SupplyLines.h). And WorkshopSync::InstallPicks' nineteen (SharedWorkshop.h): the general and the
# wire pick asking Workshop::IsInteractionBlocked, the store test and the store request asking Workshop::CanStoreRef, the
# scrap button and the scrap request asking Workshop::WorkshopCanScrapRef, the move button and the workshop menu's Accept (the
# grab) asking Workshop::WorkshopCanSelectRef, the menu's Cancel (the Store key) asking Workshop::CanStorePlacementItem, the
# scrap confirmation's Yes (RequestScrapCallback::OnAccept) calling Workshop::ScrapReference, and the store box's Yes
# (RequestStoreCallback's Run) calling Workshop::DestroyItem; and the picks' own eight (the pick watch, and a stand-in passed
# by): the foreground job calling each pick, both picks' casts' sort, both picks' hits' FindBodyIdRef, the general filter and
# the wire filter. And WorkshopSync::InstallNumbers' thirteen (WorkshopNumbers.h): the workshop bar's fill asking the
# engine's Workshop getters for the open workbench's figures and their ratings. And the settlement damage mirror's one
# (WorkshopDamage.h): Workshop::Repair calling BGSDestructibleObjectForm::ClearDestruction first, which is all a copy's
# mend runs. And WorkshopSync::InstallSettlers' one (SettlerRequests.h): the player's give-command sending the scripts'
# command-mode event.
foreach ($site in @(@(2198054, 0x384, 2232956, 'TESFurniture::Activate calls the player''s furniture use'), @(2233039, 0x25F, 2222440, 'the player''s furniture enter shows its message'),
		@(2224943, 0x10D, 2194973, 'the crafting menus'' gather asks Workshop::GetWorkshop'), @(2224943, 0x24F, 2194973, 'the gather asks it for a power armor frame''s station'), @(2198256, 0x1A9, 2194916, 'the light maker asks Workshop::IsPowered'), @(2194986, 0xBC, 2194916, 'the produce check asks Workshop::IsPowered'),
		@(2195116, 0x178, 2195029, 'Workshop::CollectLinkedWorkshopContainers calls Workshop::AddOtherContainers'), @(2224943, 0x426, 2195029, 'the crafting menus'' gather calls Workshop::AddOtherContainers'),
		@(2195314, 0x4FA, 2195179, 'the general pick asks Workshop::IsInteractionBlocked'), @(2195312, 0x4FA, 2195179, 'the wire pick asks Workshop::IsInteractionBlocked'),
		@(2194963, 0x80, 2195195, 'Workshop::CanStorePlacementItem asks Workshop::CanStoreRef'), @(4477212, 0x8E, 2195195, 'Workshop::RequestStorePlacementItem asks Workshop::CanStoreRef'),
		@(2195192, 0x188, 2194959, 'Workshop::CanScrapPlacementRef asks Workshop::WorkshopCanScrapRef'), @(2194966, 0x85, 2194959, 'Workshop::RequestScrapPlacementItem asks Workshop::WorkshopCanScrapRef'),
		@(2194964, 0x80, 2194958, 'Workshop::CanSelectPlacementRef asks Workshop::WorkshopCanSelectRef'), @(2224981, 0x148D, 2194958, 'the workshop menu''s Accept asks Workshop::WorkshopCanSelectRef'),
		@(2224981, 0xA5B, 2194963, 'the workshop menu''s Cancel asks Workshop::CanStorePlacementItem'),
		@(2224981, 0x14C5, 2195056, 'the workshop menu''s Accept asks Workshop::ItemNeedsRepair of the highlighted piece'),
		@(2224981, 0x14F7, 2195152, 'the workshop menu''s Accept grabs the highlighted piece (Workshop::UpdateActiveEdit)'),
		@(2224981, 0x124F, 2195152, 'the workshop menu''s Accept drops the held piece (Workshop::UpdateActiveEdit)'),
		@(2195152, 0x6E4, 2200898, 'Workshop::UpdateActiveEdit''s grab asks TESObjectREFR::CanBeMoved'),
		@(2195152, 0x716, 2195158, 'Workshop::UpdateActiveEdit''s grab calls Workshop::SetFurnitureUsed'), @(2195152, 0xB4D, 2195055, 'Workshop::UpdateActiveEdit''s drop calls Workshop::MakeReferenceStatic'),
		@(2195119, 0xCC, 2194804, 'Workshop::SetSelectedEditItem takes the old highlight off first'),
		@(2195055, 0x68, 2202888, 'Workshop::MakeReferenceStatic looks up the worldspace''s cell at the piece''s spot'),
		@(2195055, 0x83, 2201149, 'Workshop::MakeReferenceStatic hands a piece dropped in another cell over to it (TESObjectREFR::MoveRefToNewSpace)'),
		@(2229712, 0x205, 2201149, 'the engine''s move of an actor to a spot hands it over to the cell there (TESObjectREFR::MoveRefToNewSpace)'),
		@(2195152, 0x1165, 2195158, 'Workshop::UpdateActiveEdit''s drop calls Workshop::SetFurnitureUsed'), @(2195152, 0x1198, 2195288, 'Workshop::UpdateActiveEdit''s drop asks the moved event''s source'),
		@(2194932, 0x9, 2195288, 'Workshop::RegisterForItemMoved asks the moved event''s source'),
		@(2194899, 0x12, 2192700, 'Workshop::Repair clears the piece''s destruction first (BGSDestructibleObjectForm::ClearDestruction)'),
		@(2195603, 0x107, 2195125, 'the scrap confirmation''s Yes (Workshop::RequestScrapCallback::OnAccept) calls Workshop::ScrapReference'),
		@(2195501, 0xDE, 2195122, 'the store box''s Yes (Workshop::RequestStoreCallback''s Run) calls Workshop::DestroyItem'),
		@(2194909, 0x46, 2195314, 'Workshop::UpdateForegroundReferenceJob calls the general pick'), @(2195314, 0x469, 2208693, 'the general pick asks TESHavokUtilities::FindBodyIdRef'),
		@(2195312, 0x469, 2208693, 'the wire pick asks TESHavokUtilities::FindBodyIdRef'), @(2195314, 0x3ED, 2256236, 'the general pick sorts its cast''s hits'),
		@(2195314, 0x511, 2195585, 'the general pick calls its filter'), @(2194909, 0xCC, 2195312, 'Workshop::UpdateForegroundReferenceJob calls the wire pick'),
		@(2195312, 0x3ED, 2256236, 'the wire pick sorts its cast''s hits'), @(2195312, 0x511, 2195584, 'the wire pick calls its filter'),
		@(2225013, 0xCA, 2194882, 'the workshop bar asks Workshop::GetGeneratedPower'), @(2225013, 0xD8, 2194883, 'the workshop bar asks Workshop::GetFood'),
		@(2225013, 0xE6, 2194884, 'the workshop bar asks Workshop::GetWater'), @(2225013, 0xF4, 2194885, 'the workshop bar asks Workshop::GetBeds'),
		@(2225013, 0x100, 2194886, 'the workshop bar asks Workshop::GetSafety'), @(2225013, 0x10B, 2194887, 'the workshop bar asks Workshop::GetPopulation'),
		@(2225013, 0x116, 2194888, 'the workshop bar asks Workshop::GetHappiness'), @(2225013, 0x122, 2194893, 'the workshop bar asks Workshop::GetFoodRating'),
		@(2225013, 0x12D, 2194894, 'the workshop bar asks Workshop::GetWaterRating'), @(2225013, 0x13B, 2194895, 'the workshop bar asks Workshop::GetSafetyRating'),
		@(2225013, 0x147, 2194896, 'the workshop bar asks Workshop::GetBedsRating'), @(2225013, 0x153, 2194890, 'the workshop bar asks Workshop::GetHappinessTarget'),
		@(2225013, 0x6BC, 2194892, 'the workshop bar asks Workshop::GetPowerRating'),
		@(2233152, 0x153, 2201591, 'the player''s give-command sends the command-mode event'),
		@(2201147, 0x42B, 2201555, 'TESObjectREFR::ActivateRef sends the scripts'' activate event (a friend''s E at the host''s workbench, WorkshopSync::InstallBenchUse)'),
		@(2194879, 0x3E, 2201146, 'Workshop::FindNearbyWorkshop (the workshop key) asks TESObjectREFR::IsActivationBlocked (WorkshopSync::InstallBenchUse)'),
		@(2194880, 0x3C, 2195134, 'Workshop::StartNearbyWorkshop (the workshop key) calls Workshop::StartWorkshop (WorkshopSync::InstallBenchDoor)'),
		@(2194903, 0xC, 2195134, '+37E390 ends with a jump to Workshop::StartWorkshop (WorkshopSync::InstallBenchDoor)', 0xE9),
		@(2225003, 0x988, 2194878, 'the workshop card asks for a settler''s job (WorkshopSync::InstallJobs)'),
		@(2225003, 0x1040, 2190215, 'the workshop card asks for a piece''s owner before it warns that it has none (WorkshopSync::InstallTaken)'))) {
	$fn = Resolve $site[0]
	$target = Resolve $site[2]
	if ($null -eq $fn -or $null -eq $target) {
		Report $false ('frame use site {0}: not in the Address Library' -f $site[0])
		continue
	}
	$at = $fn + $site[1]
	$call = BytesAt $at 5
	# A call (E8), or the fifth entry's opcode: a tail jump is hooked as one (HookChain::AtJump).
	$opcode = if ($site.Count -gt 4) { $site[4] } else { 0xE8 }
	Report ($call[0] -eq $opcode -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $target) ('{0}+0x{1:X} (+{2:X}): {3}' -f $site[0], $site[1], $at, $site[3])
}

# The shared workshop's settlers offered Command (WorkshopSync::InstallSettlers, common/SettlerRoster.h): Actor's
# IKeywordFormBase vtable (48089, RE::VTABLE::Actor[6]) holds TESObjectREFR's HasKeyword thunk (2200857) in slot 1, which
# takes the reference 0x50 before its keyword base (add rcx,-50 at +0x11); TESObjectREFR::IsWorkshopNPC (2200856, the
# general pick's filter) asks it first for the command keyword (the data at 4798238: mov rdx,[rip+..] at +0xE), and so does
# the workshop menu's Command (2224973+0x3463) before Actor::SetCommandState.
$keywordVtable = Resolve 48089
$keywordThunk = Resolve 2200857
$commandKeyword = Resolve 4798238
if ($null -eq $keywordVtable -or $null -eq $keywordThunk -or $null -eq $commandKeyword) {
	Report $false 'the settlers'' keyword IDs (48089, 2200857, 4798238): not all in the Address Library'
} else {
	$slot = [BitConverter]::ToUInt64((BytesAt ($keywordVtable + 8) 8), 0) - $imageBase
	Report ($slot -eq $keywordThunk) ('Actor''s IKeywordFormBase vtable +{0:X} slot 1 is TESObjectREFR''s HasKeyword thunk +{1:X}' -f $keywordVtable, $keywordThunk)
	Report (HexMatches (BytesAt ($keywordThunk + 0x11) 4) '48 83 C1 B0') 'the HasKeyword thunk takes the reference 0x50 before its keyword base (+0x11)'
	foreach ($read in @(@(2200856, 0xE, 'IsWorkshopNPC asks for the command keyword first'), @(2224973, 0x3463, 'the workshop menu''s Command asks for the command keyword'))) {
		$fn = Resolve $read[0]
		$ok = $null -ne $fn -and (HexMatches (BytesAt ($fn + $read[1]) 3) '48 8B 15') -and (RipTarget ($fn + $read[1]) 3 7) -eq $commandKeyword
		Report $ok ('{0}+0x{1:X}: {2} (the data at +{3:X})' -f $read[0], $read[1], $read[2], $commandKeyword)
	}
}

# The shared workshop's supply lines and moves (WorkshopSync::InstallTransfers, src/game/SettlerTransfers.h). Workshop
# mode's menu (2224973) reads the caravan keyword (4798240) at +0x2E2B and the Local Leader perk (4798248) at +0x2E10 and
# asks Actor::GetPerkRank (2230125) at +0x2E54 before Supply Line, which opens the caravan menu with the supply line's
# action keyword (4798244, read at +0x2EC1); it reads the move keyword (4798242) at +0x2BC4 before Move, whose action
# keyword is 4798246 (read at +0x2C54). The caravan menu's Call (2225103) calls its list's filter (2225111) at +0x2F9 and
# TESObjectREFR_Events::SendWNPCTransferEvent (2201647) at +0xE7; the filter reads workshopPlayerOwned (the ActorValue
# singleton's +3A0) at +0x54 and asks the workbench's ActorValueOwner at +0x5B, whose vtable for a reference (1493042,
# RE::VTABLE::TESObjectREFR[7]) holds TESObjectREFR::GetActorValue (2201003) in slot 1.
foreach ($site in @(@(2224973, 0x2E54, 2230125, 'workshop mode''s Supply Line asks Actor::GetPerkRank'), @(2225103, 0x2F9, 2225111, 'the caravan menu''s list calls its filter'),
		@(2225103, 0xE7, 2201647, 'the caravan menu''s pick calls TESObjectREFR_Events::SendWNPCTransferEvent'))) {
	$fn = Resolve $site[0]
	$target = Resolve $site[2]
	if ($null -eq $fn -or $null -eq $target) {
		Report $false ('supply line site {0}: not in the Address Library' -f $site[0])
		continue
	}
	$at = $fn + $site[1]
	$call = BytesAt $at 5
	Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $target) ('{0}+0x{1:X} (+{2:X}): {3}' -f $site[0], $site[1], $at, $site[3])
}
foreach ($read in @(@(0x2E2B, '48 8B 15', 4798240, 'the caravan keyword'), @(0x2E10, '48 8B 3D', 4798248, 'the Local Leader perk'), @(0x2EC1, '48 8B 15', 4798244, 'the supply line''s action keyword'),
		@(0x2BC4, '48 8B 15', 4798242, 'the move keyword'), @(0x2C54, '48 8B 15', 4798246, 'the move''s action keyword'))) {
	$fn = Resolve 2224973
	$data = Resolve $read[2]
	$ok = $null -ne $fn -and $null -ne $data -and (HexMatches (BytesAt ($fn + $read[0]) 3) $read[1]) -and (RipTarget ($fn + $read[0]) 3 7) -eq $data
	Report $ok ('2224973+0x{0:X}: workshop mode''s menu reads {1} ({2})' -f $read[0], $read[3], $read[2])
}
$filter = Resolve 2225111
if ($null -ne $filter) {
	Report ((HexMatches (BytesAt ($filter + 0x54) 7) '48 8B 90 A0 03 00 00') -and (HexMatches (BytesAt ($filter + 0x5B) 4) '41 FF 50 08')) 'the caravan list''s filter reads workshopPlayerOwned (+0x54) and asks the workbench''s value slot 1 (+0x5B)'
	# lea rcx,[rdi+58h]: the filter hands the slot the workbench's ActorValueOwner (RefGetValueHook's VALUE_OWNER_OFFSET)
	Report (HexMatches (BytesAt ($filter + 0x50) 4) '48 8D 4F 58') 'the caravan list''s filter hands the value slot the workbench''s ActorValueOwner at +0x58 (+0x50: lea rcx,[rdi+58h])'
	# The host's own checks of a friend's supply line repeat these: BGSLocation::AreLocationsLinked (2199663, called at
	# +0x109) with the caravan link keyword (4797310, read at +0xFF), and the workshop keyword (4799854) workshop mode's
	# menu reads before it opens the caravan menu (+0x2BFD for Move, +0x2E6D for Supply Line) to pick the list's "one of" or
	# "none of", with the owned test on and the population and 2225114 tests off (the bytes it passes at +0x2EEC..+0x2F03).
	$linked = Resolve 2199663
	$linkKeyword = Resolve 4797310
	$call = BytesAt ($filter + 0x109) 5
	Report ($null -ne $linked -and $call[0] -eq 0xE8 -and ($filter + 0x109 + 5 + [BitConverter]::ToInt32($call, 1)) -eq $linked) '2225111+0x109: the caravan list''s filter calls BGSLocation::AreLocationsLinked (2199663)'
	Report ($null -ne $linkKeyword -and (HexMatches (BytesAt ($filter + 0xFF) 3) '4C 8B 05') -and (RipTarget ($filter + 0xFF) 3 7) -eq $linkKeyword) '2225111+0xFF: ... with the caravan link keyword (4797310)'
} else {
	Report $false 'the caravan list''s filter (2225111): not in the Address Library'
}
$menu = Resolve 2224973
$matchKeyword = Resolve 4799854
foreach ($read in @(@(0x2BFD, 'Move'), @(0x2E6D, 'Supply Line'))) {
	$ok = $null -ne $menu -and $null -ne $matchKeyword -and (HexMatches (BytesAt ($menu + $read[0]) 3) '48 8B 3D') -and (RipTarget ($menu + $read[0]) 3 7) -eq $matchKeyword
	Report $ok ('2224973+0x{0:X}: workshop mode''s {1} reads the workshop keyword the caravan list matches (4799854)' -f $read[0], $read[1])
}
if ($null -ne $menu) {
	$flags = (HexMatches (BytesAt ($menu + 0x2EEC) 5) '44 88 64 24 48') -and (HexMatches (BytesAt ($menu + 0x2EF1) 5) '44 88 64 24 40') -and
		(HexMatches (BytesAt ($menu + 0x2EFA) 5) 'C6 44 24 38 01') -and (HexMatches (BytesAt ($menu + 0x2F03) 5) '44 88 64 24 30')
	Report $flags '2224973+0x2EEC..+0x2F03: Supply Line opens the caravan list with the owned test on and the population and 2225114 tests off'
}
$valueVtable = Resolve 1493042
$refGetValue = Resolve 2201003
if ($null -eq $valueVtable -or $null -eq $refGetValue) {
	Report $false 'a reference''s value vtable or GetActorValue (1493042, 2201003): not in the Address Library'
} else {
	$slot = [BitConverter]::ToUInt64((BytesAt ($valueVtable + 8) 8), 0) - $imageBase
	Report ($slot -eq $refGetValue) ('a reference''s ActorValueOwner vtable +{0:X} slot 1 is TESObjectREFR::GetActorValue +{1:X}' -f $valueVtable, $refGetValue)
}

# Projectile::Launch, which InertShots::Install puts a jump on at its entry (src/game/InertShot.h): the function the
# projectile classes' constructors are called from. It begins by spilling its first argument (mov [rsp+8],rcx: the five
# bytes the jump takes, moved whole into the continuation), then reads the record's flags at +C0 and switches on the
# motion type. The plugin checks the entry itself at load.
$launch = Resolve 2236958
Report ($launch -eq 0xE421E0) ('Projectile::Launch ID 2236958 is +{0:X}' -f $launch)
if ($null -ne $launch) {
	Report (HexMatches (BytesAt $launch 15) '48 89 4C 24 08 55 53 56 57 41 54 41 55 41 57') 'Projectile::Launch begins by spilling rcx, then pushes its registers, as read'
	# mov rax,[rdx+18] (the record); test rax,rax; je; mov ecx,[rax+C0] (its flags); mov eax,ecx; and eax,7F0000 (the motion type).
	Report (HexMatches (BytesAt ($launch + 0x4F) 26) '48 8B 42 18 48 85 C0 0F 84 ?? ?? ?? ?? 8B 88 C0 00 00 00 8B C1 25 00 00 7F 00') 'Projectile::Launch reads the record''s flags and its motion type at +0x4F'
}

# The four calls InertShots::InstallImpacts patches (src/game/InertImpact.h): each calls Projectile::IsValidImpact +E4DE70,
# which saves rbx and r9d (the body id), pushes its registers and starts with its answer at yes (mov sil,1). The plugin
# checks the four calls itself at load and patches none unless all match.
$validImpact = Resolve 2237061
Report ($validImpact -eq 0xE4DE70) ('Projectile::IsValidImpact ID 2237061 is +{0:X}' -f $validImpact)
if ($null -ne $validImpact) {
	Report (HexMatches (BytesAt $validImpact 26) '48 89 5C 24 10 44 89 4C 24 20 55 56 57 41 55 41 56 48 83 EC 40 33 ED 49 8B F8') 'Projectile::IsValidImpact begins as read'
	foreach ($site in @(@(2237022, 0xCB8, 'the cast-hit loop'), @(2237063, 0x76C, 'Projectile::HandleHits'), @(2236559, 0x1E, 'BeamProjectile::AddImpact'), @(2236887, 0x115, 'MissileProjectile::AddImpact'))) {
		$fn = Resolve $site[0]
		if ($null -eq $fn) {
			Report $false ('impact site {0}: not in the Address Library' -f $site[0])
			continue
		}
		$at = $fn + $site[1]
		$call = BytesAt $at 5
		Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $validImpact) ('{0}+0x{1:X} (+{2:X}): {3} calls Projectile::IsValidImpact' -f $site[0], $site[1], $at, $site[2])
	}
}

# The victim's reaction to an attacker, whose queued call CombatReactions::Install hooks (src/game/CombatReaction.h): the
# task queue's unpack calls it at +0x2DAA (the plugin checks this call itself at load). The reaction reads the victim's
# AI process (mov rax,[rbx+300]) at +0xDA, and hands it unchecked as its this (mov rcx,[rsp+68]) to AIProcess::EnterCombat
# at +0x5D7; its other caller returns at its entry when the victim has none (cmp [rcx+300],r12; je), and calls it at +0x2298.
$react = Resolve 2231180
$enterCombat = Resolve 2231840
Report ($react -eq 0xCD6F70) ('the victim''s reaction to an attacker ID 2231180 is +{0:X}' -f $react)
Report ($enterCombat -eq 0xD00F80) ('AIProcess::EnterCombat ID 2231840 is +{0:X}' -f $enterCombat)
if ($null -ne $react -and $null -ne $enterCombat) {
	Report (HexMatches (BytesAt $react 12) '4C 89 4C 24 20 53 56 57 48 81 EC 90') 'the victim''s reaction begins as read'
	Report (HexMatches (BytesAt ($react + 0xDA) 7) '48 8B 83 00 03 00 00') 'the victim''s reaction reads the victim''s AI process at +0xDA'
	$call = BytesAt ($react + 0x5D7) 5
	Report ((HexMatches (BytesAt ($react + 0x5C9) 5) '48 8B 4C 24 68') -and $call[0] -eq 0xE8 -and ($react + 0x5DC + [BitConverter]::ToInt32($call, 1)) -eq $enterCombat) 'the victim''s reaction hands that process to AIProcess::EnterCombat at +0x5D7'
	foreach ($site in @(@(2229323, 0x2DAA, 'the task queue''s unpack calls the victim''s reaction'), @(2231148, 0x2298, 'the hit''s handling calls the victim''s reaction'))) {
		$fn = Resolve $site[0]
		if ($null -eq $fn) {
			Report $false ('reaction caller {0}: not in the Address Library' -f $site[0])
			continue
		}
		$at = $fn + $site[1]
		$call = BytesAt $at 5
		Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $react) ('{0}+0x{1:X} (+{2:X}): {3}' -f $site[0], $site[1], $at, $site[2])
	}
	$handling = Resolve 2231148
	if ($null -ne $handling) {
		Report ((HexMatches (BytesAt ($handling + 0x22) 3) '4C 8B F9') -and (HexMatches (BytesAt ($handling + 0x2C) 9) '4C 39 A1 00 03 00 00 0F 84')) 'the hit''s handling keeps the victim in r15 and returns at its entry when it has no AI process (+0x2C)'
	}
}

# The queued knock-down, whose call RiderStrikes::Install hooks (src/game/RiderStrike.h): the task queue's unpack calls it at +0x819.
$knock = Resolve 2232584
$knockUnpack = Resolve 2229323
Report ($knock -eq 0xD46AB0) ('the queued knock-down ID 2232584 is +{0:X}' -f $knock)
if ($null -ne $knock -and $null -ne $knockUnpack) {
	$at = $knockUnpack + 0x819
	$call = BytesAt $at 5
	Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $knock) ('2229323+0x819 (+{0:X}): the task queue''s unpack calls the knock-down' -f $at)
}

# The hit-effect refresh, whose queued call EffectTasks::Install hooks (src/game/EffectTask.h): the task queue's unpack calls
# it for message 0x0F at +0x92C (the plugin checks this call itself at load); the message's queueing (2229195) keeps the
# effect as a bare pointer (mov [rsp+28h],rbx with no lock inc); the refresh calls the controller at +0x10 (lea rcx,[r15+10h])
# at +0xF3. The controller's own vtable is CommonLibF4's RE::VTABLE::ActiveEffectReferenceEffectController (ID 336901, not checked here).
$refresh = Resolve 2226006
Report ($refresh -eq 0xB74950) ('the hit-effect refresh ID 2226006 is +{0:X}' -f $refresh)
$unpack = Resolve 2229323
if ($null -ne $refresh -and $null -ne $unpack) {
	$at = $unpack + 0x92C
	$call = BytesAt $at 5
	Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $refresh) ('2229323+0x92C (+{0:X}): the task queue''s unpack calls the hit-effect refresh' -f $at)
	Report (HexMatches (BytesAt ($refresh + 0xF3) 4) '49 8D 4F 10') 'the hit-effect refresh hands the controller at +0x10 to its update'
	$queue = Resolve 2229195
	if ($null -ne $queue) {
		Report (HexMatches (BytesAt ($queue + 0x35) 13) 'C7 44 24 20 0F 00 00 00 48 89 5C 24 28') 'message 0x0F is queued with the effect as a bare pointer'
	}
}

# Debris and effects in a cell that isn't loaded, whose attach to the cell's node CellEffects::Install guards
# (src/game/CellEffect.h): the two calls of the debris's constructor and the effect's call of QueueNodeAttach (the plugin
# checks these calls itself at load); QueueNodeAttach's unchecked reference on the node at +0x5C, where the game crashed;
# the constructor's way out with no cell at +0x17D; and the count and the array it reads the node from at +0x1EC.
$debris = Resolve 2212059
$attach = Resolve 2229188
Report ($debris -eq 0x76C390) ('the debris effect''s constructor ID 2212059 is +{0:X}' -f $debris)
Report ($attach -eq 0xC45970) ('QueueNodeAttach ID 2229188 is +{0:X}' -f $attach)
if ($null -ne $debris -and $null -ne $attach) {
	foreach ($site in @(@(2197355, 0x1C7, $debris, 'the debris''s spawn calls its constructor'), @(2198917, 0x447, $debris, 'a weapon''s shell casing calls the debris''s constructor'),
			@(2212112, 0x1C9, $attach, 'an effect''s attach calls QueueNodeAttach'))) {
		$fn = Resolve $site[0]
		if ($null -eq $fn) {
			Report $false ('cell effect caller {0}: not in the Address Library' -f $site[0])
			continue
		}
		$at = $fn + $site[1]
		$call = BytesAt $at 5
		Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $site[2]) ('{0}+0x{1:X} (+{2:X}): {3}' -f $site[0], $site[1], $at, $site[3])
	}
	Report (HexMatches (BytesAt ($attach + 0x58) 8) 'F0 FF 47 08 F0 FF 46 08') 'QueueNodeAttach takes its references on the model and the node with no test'
	Report (HexMatches (BytesAt ($debris + 0x17D) 9) '48 85 C0 0F 84 A6 02 00 00') 'the debris effect''s constructor has its way out with no cell'
	Report (HexMatches (BytesAt ($debris + 0x1EC) 20) '66 3B 88 32 01 00 00 73 0D 48 8B 80 28 01 00 00 4C 8B 40 20') 'the debris effect reads its node as child 4 of the cell''s 3D'
}
# An explosion's two passes over the cell's physics world, skipped where it has none (the same header): the one call of
# each, and the unchecked read of the world (+0x60) in each, at the first of which the game crashed.
foreach ($pass in @(@(2236648, 0x20B, 2236666, 0xD6, '48 8B 43 60', 'strike'), @(2236681, 0x57, 2236677, 0x666, '49 8B 7D 60', 'reach'))) {
	$fn = Resolve $pass[0]
	$to = Resolve $pass[2]
	if ($null -eq $fn -or $null -eq $to) {
		Report $false ('an explosion''s {0}: {1} or {2} is not in the Address Library' -f $pass[5], $pass[0], $pass[2])
		continue
	}
	$at = $fn + $pass[1]
	$call = BytesAt $at 5
	Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $to) ('{0}+0x{1:X} (+{2:X}) calls an explosion''s {3}' -f $pass[0], $pass[1], $at, $pass[5])
	Report (HexMatches (BytesAt ($to + $pass[3]) 4) $pass[4]) ('an explosion''s {0} reads the cell''s world with no test' -f $pass[5])
}

# The inventory list's destructor, whose one call of RemoveAllAgents ExitInventory::Install guards (src/game/ExitInventory.h):
# at +0x7C it loads the inventory interface's singleton (mov rcx,[rip+disp32]) and at +0x87 calls RemoveAllAgents with
# it; RemoveAllAgents takes its lock and then reads the agent array's size through this (+0xC8) at +0x27, where the
# shutdown crashed with the singleton null (the plugin checks the load and the call itself at load).
$listDestructor = Resolve 2194154
$removeAgents = Resolve 2194033
$inventoryInterface = Resolve 4796586
Report ($listDestructor -eq 0x34D730) ('~BGSInventoryList ID 2194154 is +{0:X}' -f $listDestructor)
Report ($removeAgents -eq 0x3486A0) ('BGSInventoryInterface::RemoveAllAgents ID 2194033 is +{0:X}' -f $removeAgents)
Report ($inventoryInterface -eq 0x30EC470) ('the inventory interface''s singleton ID 4796586 is +{0:X}' -f $inventoryInterface)
if ($null -ne $listDestructor -and $null -ne $removeAgents -and $null -ne $inventoryInterface) {
	$load = BytesAt ($listDestructor + 0x7C) 7
	Report ((HexMatches $load[0..2] '48 8B 0D') -and ($listDestructor + 0x83 + [BitConverter]::ToInt32($load, 3)) -eq $inventoryInterface) 'the inventory list''s destructor loads the inventory interface at +0x7C'
	$call = BytesAt ($listDestructor + 0x87) 5
	Report ((HexMatches (BytesAt ($listDestructor + 0x83) 4) '89 44 24 60') -and $call[0] -eq 0xE8 -and ($listDestructor + 0x8C + [BitConverter]::ToInt32($call, 1)) -eq $removeAgents) 'the inventory list''s destructor calls RemoveAllAgents with it at +0x87'
	Report ((HexMatches (BytesAt $removeAgents 16) '48 89 5C 24 18 55 56 41 56 48 83 EC 30 48 8B E9') -and (HexMatches (BytesAt ($removeAgents + 0x20) 9) '48 8D B5 C8 00 00 00 8B 1E')) 'RemoveAllAgents keeps this in rbp and reads its agent array''s size (+0xC8) at +0x27'
}

# The player camera's bleed-out start and its transition, as Downed.cpp reads them (DownRules::Camera): the start
# compares the current state with the bleed-out camera (+138) and the tween (+110); the transition's set-up keeps
# where it comes from at +0x38 and where it goes at +0x40.
$cameraStart = Resolve 2248380
$transitionSetUp = Resolve 2248448
if ($null -ne $cameraStart) {
	Report ((HexMatches (BytesAt ($cameraStart + 0x16) 7) '48 3B 81 38 01 00 00') -and (HexMatches (BytesAt ($cameraStart + 0x30) 7) '48 3B 81 10 01 00 00')) 'the camera''s bleed-out start compares the current state with the bleed-out camera and the tween'
}
if ($null -ne $transitionSetUp) {
	Report ((HexMatches (BytesAt ($transitionSetUp + 0x45) 4) '48 89 43 38') -and (HexMatches (BytesAt ($transitionSetUp + 0x77) 4) '48 89 43 40')) 'the camera transition''s set-up keeps its states at +0x38 (from) and +0x40 (to)'
}
# The bleed-out camera state, as Downed.cpp's look while down reads it: its update in slot 0x0B, which compares the
# rotation at +0x140 with none and steps back by the distance at +0x170, and its call to the world's stop.
$bleedUpdate = Resolve 2248253
$bleedTable = Resolve 1310826
$bleedStop = Resolve 2248392
if ($null -ne $bleedUpdate -and $null -ne $bleedTable -and $null -ne $bleedStop) {
	$slot = [BitConverter]::ToUInt64([byte[]](BytesAt ($bleedTable + 0x58) 8), 0) - $imageBase
	Report ($slot -eq $bleedUpdate) 'the bleed-out camera''s vtable has its update in slot 0x0B'
	$call = BytesAt ($bleedUpdate + 0x3C2) 5
	Report ((HexMatches (BytesAt ($bleedUpdate + 0xB1) 7) '0F 10 83 40 01 00 00') -and (HexMatches (BytesAt ($bleedUpdate + 0x340) 8) 'F3 0F 10 A3 70 01 00 00') -and $call[0] -eq 0xE8 -and
		($bleedUpdate + 0x3C7 + [BitConverter]::ToInt32([byte[]]$call, 1)) -eq $bleedStop) 'the bleed-out camera''s update reads its rotation (+0x140) and distance (+0x170) and stops at the world'
}
# The player's movement handler, as Downed.cpp's crawl reads its events: what it takes (slot 1), its stick (slot 4) and
# its buttons (slot 8), and the player's input step dropping everything while the life state is not alive.
$moveTable = Resolve 577025
$inputStep = Resolve 2234814
if ($null -ne $moveTable -and $null -ne $inputStep) {
	$slots = foreach ($slot in 1, 4, 8) { [BitConverter]::ToUInt64([byte[]](BytesAt ($moveTable + 8 * $slot) 8), 0) - $imageBase }
	Report ($slots[0] -eq (Resolve 2234920) -and $slots[1] -eq (Resolve 2234885) -and $slots[2] -eq (Resolve 2234884)) 'the movement handler''s vtable has its ShouldHandleEvent, stick and button in slots 1, 4 and 8'
	Report (HexMatches (BytesAt ($inputStep + 0x111) 10) 'F7 81 30 01 00 00 00 00 1E 00') 'the player''s input step tests the life state before any handler has the input'
}

# The game's own line for a down (Downed.cpp's GameLineHook): the change of life state calls ShowHUDMessage at +3A8, with
# sBleedingOutMessage's text (the setting's value, +8).
$lifeChange = Resolve 2230031
$showMessage = Resolve 2222440
$bleedLine = Resolve 209834
if ($null -ne $lifeChange -and $null -ne $showMessage -and $null -ne $bleedLine) {
	$call = BytesAt ($lifeChange + 0x3A8) 5
	$load = BytesAt ($lifeChange + 0x398) 7
	Report ($call[0] -eq 0xE8 -and ($lifeChange + 0x3AD + [BitConverter]::ToInt32([byte[]]$call, 1)) -eq $showMessage -and (HexMatches ($load[0..2]) '48 8B 0D') -and
		($lifeChange + 0x39F + [BitConverter]::ToInt32([byte[]]$load, 3)) -eq ($bleedLine + 8)) 'the change of life state shows sBleedingOutMessage at +3A8'
}

# The HUD's notices while down (Downed.cpp's ShownHook): HUDMessages asks whether it is shown in slot 7, which reads
# whether there is something to show (+F1) and the player's IsDead (slot 0xC0); slot 8 is the mode's answer (+E4).
$shown = Resolve 2220249
$notices = Resolve 724321
$inMode = Resolve 2220250
if ($null -ne $shown -and $null -ne $notices -and $null -ne $inMode) {
	Report ((([BitConverter]::ToUInt64([byte[]](BytesAt ($notices + 0x38) 8), 0) - $imageBase) -eq $shown) -and (([BitConverter]::ToUInt64([byte[]](BytesAt ($notices + 0x40) 8), 0) - $imageBase) -eq $inMode)) 'the HUD''s notices have "shown" in slot 7 and the mode''s answer in slot 8'
	Report ((HexMatches (BytesAt ($shown + 0x04) 7) '80 B9 F1 00 00 00 00') -and (HexMatches (BytesAt ($shown + 0x3C) 6) 'FF 90 00 06 00 00') -and (HexMatches (BytesAt $inMode 7) '0F B6 81 E4 00 00 00')) 'the HUD''s "shown" reads +F1, the mode (+E4) and IsDead'
}
# The player camera's push of a state onto its return stack (Downed.cpp's PushHook, DownRules::Camera::Pushed): the
# return stack's push (+102BCC0) and the ten calls to it Downed::Install hooks, each in the camera's code pushing its
# current state (+28) on its return stack (+68). The plugin checks each call itself at load and hooks those that match.
$cameraPush = Resolve 2248443
Report ($cameraPush -eq 0x102BCC0) ('the camera''s push 2248443 is +{0:X}' -f $cameraPush)
if ($null -ne $cameraPush) {
	foreach ($site in @(@(2248345, 0x44), @(2248360, 0xAD), @(2248365, 0xDD), @(2248370, 0x5E), @(2248373, 0xBC), @(2248380, 0x53), @(2248411, 0x4BF), @(2248411, 0x51E),
			@(2248422, 0x4A), @(2248423, 0x1F))) {
		$fn = Resolve $site[0]
		if ($null -eq $fn) {
			Report $false ('camera push site {0}: not in the Address Library' -f $site[0])
			continue
		}
		$at = $fn + $site[1]
		$call = BytesAt $at 5
		Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $cameraPush) ('{0}+0x{1:X} (+{2:X}) calls the camera''s push' -f $site[0], $site[1], $at)
	}
}
# The kill's look for the actor's ride (Downed.cpp's RideOfHook): it comes before the kill's question whether the actor may die,
# and the plugin checks the call itself at load.
$kill = Resolve 2230339
$rideOf = Resolve 2200870
$mayDie = Resolve 2229623
if (($null -ne $kill) -and ($null -ne $rideOf) -and ($null -ne $mayDie)) {
	foreach ($site in @(@(0x52F, $rideOf, 'looks for the actor''s ride'), @(0x9F9, $mayDie, 'asks whether the actor may die'))) {
		$call = BytesAt ($kill + $site[0]) 5
		Report ($call[0] -eq 0xE8 -and ($kill + $site[0] + 5 + [BitConverter]::ToInt32($call, 1)) -eq $site[1]) ('the kill {0} at +0x{1:X}' -f $site[2], $site[0])
	}
}
# The camera's SetState (Downed.cpp EndTransition): the current state (+28) told its End (vtable +50), then the new one
# stored there, as a transition's own end does it.
$setState = Resolve 2214742
if ($null -ne $setState) {
	Report ((HexMatches (BytesAt ($setState + 0x10) 4) '48 8B 49 28') -and (HexMatches (BytesAt ($setState + 0x1C) 3) 'FF 50 50') -and (HexMatches (BytesAt ($setState + 0x31) 4) '48 89 5F 28')) 'the camera''s SetState ends the current state (+28, vtable +50) and stores the new one'
}
# The four calls VatsTargets::Install patches (src/game/VatsTargetRules.h): each calls VATS's target check +B16220, which
# begins by resolving the actor's handle (movzx r14d,dl; ...; call GetSmartPointer) and asks IsChild (vtable +3F0) first.
# The plugin checks the four calls itself at load and patches none unless all match.
$vatsCheck = Resolve 2224729
Report ($vatsCheck -eq 0xB16220) ('VATS''s target check 2224729 is +{0:X}' -f $vatsCheck)
if ($null -ne $vatsCheck) {
	Report ((HexMatches (BytesAt $vatsCheck 21) '40 53 56 41 56 48 83 EC 20 44 0F B6 F2 40 32 F6 48 8B D1 48 8D') -and
		(HexMatches (BytesAt ($vatsCheck + 0x2B) 17) '48 8B 03 48 8B CB 48 89 6C 24 40 FF 90 F0 03 00 00')) 'VATS''s target check begins as read: the handle resolved, then IsChild (vtable +3F0)'
	foreach ($site in @(@(2224731, 0x18F, 'the gather of potential targets'), @(2224730, 0x69, 'the reference''s check'), @(2224716, 0xCB, 'VATSMenu::HandleMenuButton'), @(2224725, 0x58, 'the potential target list''s refill'))) {
		$fn = Resolve $site[0]
		if ($null -eq $fn) {
			Report $false ('VATS site {0}: not in the Address Library' -f $site[0])
			continue
		}
		$at = $fn + $site[1]
		$call = BytesAt $at 5
		Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $vatsCheck) ('{0}+0x{1:X} (+{2:X}): {3} calls VATS''s target check' -f $site[0], $site[1], $at, $site[2])
	}
}
# The eight calls BoneStrengths::Install patches (src/game/BoneStrengths.h), all or none: each calls the face strength
# table's insert, removal or reader.
$strengthCalls = @{ kInsert = Resolve 2207568; kRemove = Resolve 2207675; kRead = Resolve 2207416 }
$strengthSites = [regex]::Matches((Get-Content -Raw (Join-Path $PSScriptRoot '..\src\game\BoneStrengths.h')), '\{ (\d+), (0x[0-9A-F]+), Calls::(\w+) \}')
Report ($strengthSites.Count -eq 8) ('{0} calls of the face strength table are listed' -f $strengthSites.Count)
foreach ($site in $strengthSites) {
	$fn = Resolve ([int]$site.Groups[1].Value)
	if ($null -eq $fn) {
		Report $false ('face strength site {0}: not in the Address Library' -f $site.Groups[1].Value)
		continue
	}
	$at = $fn + [int]$site.Groups[2].Value
	$call = BytesAt $at 5
	Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $strengthCalls[$site.Groups[3].Value]) ('{0}+{1} (+{2:X}): calls the face strength table ({3})' -f $site.Groups[1].Value, $site.Groups[2].Value, $at, $site.Groups[3].Value)
}
# VATS's potential target list (VatsTargets::DescribeTargets, dev only): a BSTArray whose capacity (+8) and size (+10)
# have IDs of their own.
Report ((Resolve 4804507) -eq 0x328FE00 -and (Resolve 4804508) -eq 0x328FE08 -and (Resolve 4804509) -eq 0x328FE10) 'VATS''s potential target list 4804507 is +328FE00, its capacity and size at +8 and +10'
# The VATS menu's own targets (VatsTargets::DescribeTargets, dev only; src/game/VatsTargetRules.h): VATSMenu+E8 holds its
# VatsMenuObj, which the menu's AdvanceMovie reads, and the rebuild from the potential list keeps its targets at +220, their
# order at +238 and the current target's index into that order at +1230.
$vatsMenuUpdate = Resolve 2224723
$vatsMenuRebuild = Resolve 2224764
Report ($vatsMenuUpdate -eq 0xB15C70 -and (Resolve 853256) -eq 0x25418C0 -and (Resolve 1269934) -eq 0x2541A80) 'VATSMenu''s AdvanceMovie 2224723 is +B15C70, its vtable 853256 +25418C0, VatsMenuObj''s 1269934 +2541A80'
if ($null -ne $vatsMenuUpdate) {
	Report (HexMatches (BytesAt ($vatsMenuUpdate + 0x16) 7) '48 8B 9B E8 00 00 00') 'VATSMenu''s AdvanceMovie reads its VatsMenuObj at +E8 (+0x16)'
}
Report ($vatsMenuRebuild -eq 0xB1BAE0) ('the VATS menu''s targets'' rebuild 2224764 is +{0:X}' -f $vatsMenuRebuild)
if ($null -ne $vatsMenuRebuild) {
	Report (HexMatches (BytesAt ($vatsMenuRebuild + 0x4F) 43) '8B 81 30 12 00 00 4C 89 7C 24 30 3B 81 48 02 00 00 73 39 8B D0 48 8B 81 38 02 00 00 44 8B 04 D0 48 8B 81 20 02 00 00 4A 8B 14 C0') 'the VATS menu''s current target: +1230 indexes the order at +238, whose index picks a target of +220 (+0x4F)'
	Report (HexMatches (BytesAt ($vatsMenuRebuild + 0x38D) 7) '41 8B 9D 30 02 00 00') 'the VATS menu''s targets'' size is at +230 (+0x38D)'
}

# A notice's sound (Hud.cpp): the menu sound's lookup by name returns at once for a null name, before any hash.
$soundByName = Resolve 2214760
if ($null -ne $soundByName) {
	Report (HexMatches (BytesAt $soundByName 17) '48 83 EC 28 C7 44 24 30 00 00 00 00 48 85 C9 74 71') 'the menu sound''s lookup by name returns for a null name before hashing it'
}

# The engine's quest start (src/game/QuestStart.cpp, QuestStartRules.h): TESQuest::EnsureQuestStarted clears the caller's
# flag first, fills the aliases with no event (+0x4F) and hands the quest to the story teller (+0x62). The plugin checks
# the same bytes itself before its first start and starts nothing through it unless they match. The console's
# `startquest` (2204542) is why the plugin can't use the console: it returns for a quest with a story-manager event
# (eventID at +F8 not 0xFFFFFFFF) before it gets to the same function.
$ensureStarted = Resolve 2207742
$fillAliases = Resolve 2207786
$beginStartUp = Resolve 2214209
Report ($ensureStarted -eq 0x66B440 -and $fillAliases -eq 0x66EE80 -and $beginStartUp -eq 0x7FF280) ('TESQuest::EnsureQuestStarted 2207742 is +{0:X}, FillAliases 2207786 +{1:X}, BGSStoryTeller::BeginStartUpQuest 2214209 +{2:X}' -f $ensureStarted, $fillAliases, $beginStartUp)
if ($null -ne $ensureStarted -and $null -ne $fillAliases -and $null -ne $beginStartUp) {
	Report (HexMatches (BytesAt $ensureStarted 13) '48 89 74 24 18 57 48 83 EC 20 C6 02 00') 'EnsureQuestStarted begins as read: its frame, then the caller''s flag cleared'
	Report ((HexMatches (BytesAt ($ensureStarted + 0x10) 7) '0F B7 81 F4 00 00 00') -and (HexMatches (BytesAt ($ensureStarted + 0x1A) 2) 'A8 01') -and
		(HexMatches (BytesAt ($ensureStarted + 0x2F) 7) '80 B9 B6 02 00 00 00')) 'EnsureQuestStarted reads the quest''s flags (+F4), tests enabled (bit 0) and, for a run-once quest, alreadyRun (+2B6)'
	Report (HexMatches (BytesAt ($ensureStarted + 0x47) 8) '45 33 C9 45 33 C0 33 D2') 'EnsureQuestStarted passes FillAliases no event, no timer and no flag'
	foreach ($site in @(@(0x4F, $fillAliases, 'TESQuest::FillAliases'), @(0x62, $beginStartUp, 'BGSStoryTeller::BeginStartUpQuest'))) {
		$at = $ensureStarted + $site[0]
		$call = BytesAt $at 5
		Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $site[1]) ('EnsureQuestStarted+0x{0:X} (+{1:X}) calls {2}' -f $site[0], $at, $site[2])
	}
	$startQuest = Resolve 2204542
	Report ($startQuest -eq 0x5C6DD0) ('the console''s startquest 2204542 is +{0:X}' -f $startQuest)
	if ($null -ne $startQuest) {
		Report (HexMatches (BytesAt ($startQuest + 0x59) 9) '83 B9 F8 00 00 00 FF 75 ??') 'the console''s startquest returns for a quest with a story-manager event (eventID at +F8 not 0xFFFFFFFF)'
		$at = $startQuest + 0x6F
		$call = BytesAt $at 5
		Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $ensureStarted) ('the console''s startquest+0x6F (+{0:X}) calls EnsureQuestStarted for the rest' -f $at)
	}
}
# The engine's list of every workshop (WorkshopSync's OwnedFigures walks it for the host's settlement figures,
# WorkshopNumbers.h): a BSTArray of reference handles. Workshop::QAllWorkshopsArray is a lea of it and a ret (what the
# Pip-Boy's workshop page walks); the plugin reads the list itself.
$allWorkshops = Resolve 2194992
$workshopList = Resolve 4797403
Report ($null -ne $allWorkshops -and $null -ne $workshopList) 'Workshop::QAllWorkshopsArray 2194992 and the list of workshops 4797403 are in the Address Library'
if ($null -ne $allWorkshops -and $null -ne $workshopList) {
	$lea = BytesAt $allWorkshops 8
	Report ((HexMatches $lea '48 8D 05 ?? ?? ?? ?? C3') -and ($allWorkshops + 7 + [BitConverter]::ToInt32($lea, 3)) -eq $workshopList) ('Workshop::QAllWorkshopsArray 2194992 (+{0:X}) returns the list of workshops 4797403 (+{1:X})' -f $allWorkshops, $workshopList)
}

# A friend's explosion and the fire it leaves (src/game/FriendBlasts.cpp, FriendBlast.h): the explosion's update calls
# Explosion::ProcessTargets at +0x15E8, which passes by a target whose processed bit (ExplosionTarget +4, 0x4) is set
# (+0x10B) and sets it after its blow (+0x97A); a hazard's update (+0x2EB, +0x2FC) and its apply-now (+0x135, +0x146)
# hand the same few words to the high-process actors' function (which reads ProcessLists' list at +40 and its count at
# +50) and to our player's. The plugin checks the calls and these reads itself before it patches any.
$explosionUpdate = Resolve 2236666
$processTargets = Resolve 2236664
$hazardUpdate = Resolve 2236802
$hazardApply = Resolve 2236821
$hazardNpcs = Resolve 2236825
$hazardPlayer = Resolve 2236830
Report ($explosionUpdate -eq 0xE287D0 -and $processTargets -eq 0xE27B70) ('the explosion''s update 2236666 is +{0:X}, Explosion::ProcessTargets 2236664 +{1:X}' -f $explosionUpdate, $processTargets)
Report ($hazardUpdate -eq 0xE34960 -and $hazardApply -eq 0xE35890 -and $hazardNpcs -eq 0xE35BD0 -and $hazardPlayer -eq 0xE35F40) ('the hazard''s update 2236802 is +{0:X}, its apply-now 2236821 +{1:X}, its NPCs'' 2236825 +{2:X}, its player''s 2236830 +{3:X}' -f $hazardUpdate, $hazardApply, $hazardNpcs, $hazardPlayer)
if ($null -ne $explosionUpdate -and $null -ne $processTargets) {
	$at = $explosionUpdate + 0x15E8
	$call = BytesAt $at 5
	Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $processTargets) ('2236666+0x15E8 (+{0:X}): the explosion''s update calls ProcessTargets' -f $at)
	Report (HexMatches (BytesAt ($processTargets + 0x10B) 12) '41 8B 44 24 04 C1 E8 02 A8 01 0F 85') 'ProcessTargets passes by a target whose processed bit (+4, 0x4) is set'
	Report (HexMatches (BytesAt ($processTargets + 0x97A) 6) '41 83 4C 24 04 04') 'ProcessTargets sets the processed bit after the blow'
}
if ($null -ne $hazardUpdate -and $null -ne $hazardApply -and $null -ne $hazardNpcs -and $null -ne $hazardPlayer) {
	foreach ($site in @(@($hazardUpdate, 0x2EB, $hazardNpcs, '2236802', 'the NPCs'''), @($hazardUpdate, 0x2FC, $hazardPlayer, '2236802', 'our player''s'),
			@($hazardApply, 0x135, $hazardNpcs, '2236821', 'the NPCs'''), @($hazardApply, 0x146, $hazardPlayer, '2236821', 'our player''s'))) {
		$at = $site[0] + $site[1]
		$call = BytesAt $at 5
		Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $site[2]) ('{0}+0x{1:X} (+{2:X}) calls the hazard''s spell on {3}' -f $site[3], $site[1], $at, $site[4])
	}
	Report ((HexMatches (BytesAt ($hazardNpcs + 0x1C) 4) '44 39 61 50') -and (HexMatches (BytesAt ($hazardNpcs + 0x60) 4) '49 8B 47 40') -and
		(HexMatches (BytesAt ($hazardNpcs + 0x247) 4) '41 3B 6F 50')) 'the hazard''s NPCs'' function reads ProcessLists'' high-process list (+40) and its count (+50)'
}

# The save gate (AutoSave::Install, src/game/AutoSaveRules.h SaveGate): BGSSaveLoadManager::SaveGame (2228036) asks
# IsSavingAllowed (2228045) at +0x25 before anything else; the save manager's update (2228083) makes the autosave's,
# the quicksave's and save and quit's two saves by calling SaveGame at +0x154, +0x219, +0x2B3 and +0x335, after testing
# their task bits 0x200, 0x400, 0x4000 and 0x10000.
$saveGame = Resolve 2228036
$savingAllowed = Resolve 2228045
$saveTasks = Resolve 2228083
$quicksaveNow = Resolve 2228041
$autosaveNow = Resolve 2228043
$fixedAssign = Resolve 2268674
if ($null -eq $saveGame -or $null -eq $savingAllowed -or $null -eq $saveTasks -or $null -eq $quicksaveNow -or $null -eq $autosaveNow -or $null -eq $fixedAssign) {
	Report $false 'the save gate''s IDs (2228036, 2228045, 2228083, 2228041, 2228043, 2268674): not all in the Address Library'
} else {
	foreach ($site in @(@($saveGame, 0x25, $savingAllowed, '2228036', 'SaveGame asks IsSavingAllowed first'), @($saveTasks, 0x154, $saveGame, '2228083', 'the autosave''s commit calls SaveGame'),
			@($saveTasks, 0x219, $saveGame, '2228083', 'the quicksave''s commit calls SaveGame'), @($saveTasks, 0x2B3, $saveGame, '2228083', 'save and quit calls SaveGame'),
			@($saveTasks, 0x335, $saveGame, '2228083', 'save and quit to the desktop calls SaveGame'),
			@($saveTasks, 0x2D3, $fixedAssign, '2228083', 'save and quit records its name as the last exit save (BSFixedString assignment)'),
			@($saveTasks, 0x355, $fixedAssign, '2228083', 'save and quit to the desktop records its name as the last exit save'),
			@($quicksaveNow, 0x5E, $saveGame, '2228041', 'the quicksave made at once calls SaveGame'), @($autosaveNow, 0xE4, $saveGame, '2228043', 'the autosave made at once calls SaveGame'))) {
		$at = $site[0] + $site[1]
		$call = BytesAt $at 5
		Report ($call[0] -eq 0xE8 -and ($at + 5 + [BitConverter]::ToInt32($call, 1)) -eq $site[2]) ('{0}+0x{1:X} (+{2:X}): {3}' -f $site[3], $site[1], $at, $site[4])
	}
	Report ((HexMatches (BytesAt ($saveTasks + 0x66) 7) 'F7 47 40 00 02 00 00') -and (HexMatches (BytesAt ($saveTasks + 0x1C3) 7) 'F7 47 40 00 04 00 00') -and
		(HexMatches (BytesAt ($saveTasks + 0x270) 4) '0F BA E0 0E') -and (HexMatches (BytesAt ($saveTasks + 0x2F2) 4) '0F BA E0 10')) 'the save manager''s update tests the autosave''s, quicksave''s and two save and quit task bits before those calls'
	# The name to replace (+E0) and the last exit save's (+120), which AutoSave::ForgetReplaced and KeepExitName mind.
	Report ((HexMatches (BytesAt ($saveTasks + 0x2CC) 7) '48 8D 8F 20 01 00 00') -and (HexMatches (BytesAt ($saveTasks + 0x34E) 7) '48 8D 8F 20 01 00 00') -and
		(HexMatches (BytesAt ($saveGame + 0x102) 7) '48 8D 8F E0 00 00 00')) 'save and quit records the last exit save at +120, and SaveGame reads the name to replace at +E0'
}

if ($failed) {
	"$failed check(s) failed"
	exit 1
}
'all checks passed'
