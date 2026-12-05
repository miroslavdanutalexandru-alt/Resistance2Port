<#
Turns recorded play sessions into the shared shader list (tools\pipeline_seed.bin) that ships with the port.

Testers play with launcher > Advanced > Testing (new fixes) > "Record shaders built during play (for the shared
list)" (PORT_SHADER_RECORD=1): every pipeline the game uses in play that a new player's start-up preload does not
have is appended once to shadercache\recorded_pipelines.txt (one line per pipeline: name, level, flags, record as
hex). This script merges any number of those files into the seed, deduplicated by name, keeping the records already
in it. The game merges the seed into the start-up preload in memory (PORT_SHADER_SEED, port_r2seed.h).

No game data: a record is the fixed-size pipelines\vulkan\<ver>\*.bin entry (two shader hashes and the render state,
no shader code). On a player's PC the shaders come from shaderscan (their own game files), so by default only records
whose two shaders shaderscan finds are taken (flag 'S'; with -Cache the shaderscan manifest of that cache decides
instead). The others cannot be rebuilt from identifiers alone: they are counted and reported, and -All takes them too
(they are harmless, the preload skips an entry whose shaders are missing).

Usage:
  powershell -NoProfile -File scripts\make_shader_seed.ps1 [-Recorded <file or folder>[,...]] [-Out <file>]
             [-Cache <shaders_cache>] [-All] [-New] [-WhatIf]
  -Recorded  recorded_pipelines.txt files, or folders searched for *recorded_pipelines*.txt
             (default: shadercache\recorded_pipelines.txt of this checkout)
  -Out       default tools\pipeline_seed.bin
  -New       start a new seed instead of adding to -Out
  -WhatIf    report only, write nothing
#>
param(
    [string[]]$Recorded = @(),
    [string]$Out = '',
    [string]$Cache = '',
    [switch]$All,
    [switch]$New,
    [switch]$WhatIf
)
$ErrorActionPreference = 'Stop'
$Repo = Split-Path -Parent $PSScriptRoot
if (-not $Recorded.Count) { $Recorded = @(Join-Path $Repo 'shadercache\recorded_pipelines.txt') }
if (-not $Out) { $Out = Join-Path $Repo 'tools\pipeline_seed.bin' }

$files = @()
foreach ($r in $Recorded) {
    if (Test-Path -LiteralPath $r -PathType Container) {
        $files += @(Get-ChildItem -LiteralPath $r -Recurse -File -Filter '*recorded_pipelines*.txt' | ForEach-Object { $_.FullName })
    } elseif (Test-Path -LiteralPath $r -PathType Leaf) { $files += (Resolve-Path -LiteralPath $r).Path }
    else { throw "$r not found" }
}
if (-not $files.Count) { throw "no recorded_pipelines.txt found in $($Recorded -join ', ')" }

# Optional: the shaderscan manifest decides which records are rebuildable (else the recorder's 'S' flag)
$scanRaw = $null
if ($Cache) {
    $manifest = Join-Path $Cache 'shaderscan_manifest.txt'
    if (-not (Test-Path -LiteralPath $manifest)) { throw "$manifest not found" }
    $scanRaw = @{}
    foreach ($l in [IO.File]::ReadAllLines($manifest)) {
        if ($l -match '^R raw/([0-9A-Fa-f]+\.(vp|fp))\s*$') { $scanRaw[$matches[1].ToUpperInvariant()] = 1 }
    }
}

# Existing seed
$records = [ordered]@{}   # name -> byte[]
$recSize = 0; $subdir = 'pipelines/vulkan/v1.95'
if (-not $New -and (Test-Path -LiteralPath $Out)) {
    $br = New-Object IO.BinaryReader([IO.File]::OpenRead($Out))
    try {
        if ([Text.Encoding]::ASCII.GetString($br.ReadBytes(8)) -ne 'PORTPSD1') { throw "$Out is not a pipeline seed" }
        $recSize = [int]$br.ReadUInt32(); $n = $br.ReadUInt32()
        $subdir = [Text.Encoding]::ASCII.GetString($br.ReadBytes(32)).TrimEnd([char]0)
        for ($i = 0; $i -lt $n; $i++) {
            $nm = [Text.Encoding]::ASCII.GetString($br.ReadBytes(80)).TrimEnd([char]0)
            $data = $br.ReadBytes($recSize)
            if ($data.Length -ne $recSize) { throw "$Out is truncated" }
            if (-not $records.Contains($nm)) { $records[$nm] = $data }
        }
    } finally { $br.Close() }
}
$kept = $records.Count

$nameRe = '^([0-9A-F]{1,16})\+([0-9A-F]{1,16})\+[0-9A-F]{1,16}\+[0-9A-F]{1,16}\.bin$'
$seen = @{}               # unique recorded names (all files)
$levels = [ordered]@{}    # level -> @(unique, rebuildable)
$lines = 0; $bad = 0; $dupes = 0; $added = 0; $inSeed = 0; $notRebuild = 0; $wrongSize = 0; $rebuild = 0
foreach ($file in $files) {
    foreach ($l in [IO.File]::ReadAllLines($file)) {
        if (-not $l.Trim()) { continue }
        $lines++
        $f = $l.TrimEnd("`r", ' ').Split("`t")
        if ($f.Count -ne 4 -or ($f[3].Length % 2) -or $f[3] -notmatch '^[0-9A-Fa-f]+$' -or $f[0] -notmatch $nameRe) { $bad++; continue }
        $name = $f[0]; $vp = $matches[1]; $fp = $matches[2]
        if ($seen.ContainsKey($name)) { $dupes++; continue }
        $seen[$name] = 1
        $ok = if ($scanRaw) { $scanRaw.ContainsKey("$vp.VP") -and $scanRaw.ContainsKey("$fp.FP") } else { $f[2].Contains('S') }
        $lv = $f[1]
        if (-not $levels.Contains($lv)) { $levels[$lv] = @(0, 0) }
        $levels[$lv][0]++
        if ($ok) { $levels[$lv][1]++; $rebuild++ }
        if ($records.Contains($name)) { $inSeed++; continue }
        if (-not $ok -and -not $All) { $notRebuild++; continue }
        $hex = $f[3]
        $data = New-Object byte[] ($hex.Length / 2)
        for ($i = 0; $i -lt $data.Length; $i++) { $data[$i] = [Convert]::ToByte($hex.Substring($i * 2, 2), 16) }
        if (-not $recSize) { $recSize = $data.Length }
        if ($data.Length -ne $recSize -or $recSize -gt 4096) { $wrongSize++; continue }
        $records[$name] = $data; $added++
    }
}

Write-Host ("Read {0} file(s): {1} lines, {2} unique pipelines ({3} duplicates, {4} malformed lines)" -f $files.Count, $lines, $seen.Count, $dupes, $bad)
Write-Host 'Per level (unique pipelines / rebuildable from shader hashes alone):'
foreach ($k in $levels.Keys) { Write-Host ("  {0,-32} {1,6} / {2,6}" -f $k, $levels[$k][0], $levels[$k][1]) }
if ($seen.Count) {
    Write-Host ("Identifier-only coverage: {0} of {1} recorded pipelines ({2:N1}%) can be rebuilt on any PC from the shader hashes and render state; {3} need shaders shaderscan does not find{4}" -f
        $rebuild, $seen.Count, (100.0 * $rebuild / $seen.Count), ($seen.Count - $rebuild), $(if ($All) { ' (taken anyway: -All)' } else { ' (not taken; -All takes them)' }))
}
Write-Host ("Seed: {0} kept, {1} added, {2} already in it, {3} not rebuildable skipped, {4} wrong size" -f $kept, $added, $inSeed, $notRebuild, $wrongSize)
if (-not $records.Count) { throw 'nothing to write' }
if ($WhatIf) { Write-Host "-WhatIf: $Out not written"; return }

$tmp = "$Out.tmp"
$bw = New-Object IO.BinaryWriter([IO.File]::Create($tmp))
try {
    $pad = { param([string]$s, [int]$len) $b = New-Object byte[] $len; $a = [Text.Encoding]::ASCII.GetBytes($s); [Array]::Copy($a, $b, $a.Length); , $b }
    $bw.Write([Text.Encoding]::ASCII.GetBytes('PORTPSD1'))
    $bw.Write([uint32]$recSize)
    $bw.Write([uint32]$records.Count)
    $bw.Write((& $pad $subdir 32))
    foreach ($k in $records.Keys) { $bw.Write((& $pad $k 80)); $bw.Write([byte[]]$records[$k]) }
} finally { $bw.Close() }
Move-Item -LiteralPath $tmp -Destination $Out -Force
Write-Host ("{0}: {1} pipelines, {2}, {3} bytes each, {4:N0} KB" -f $Out, $records.Count, $subdir, $recSize, ((Get-Item -LiteralPath $Out).Length / 1KB))
