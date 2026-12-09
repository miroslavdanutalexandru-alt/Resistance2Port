# Offline NCS harness (NATIVE_RE 9.13): extract the lifted emitters, build ncs_harness.exe, run it, check with word_oracle.py.
# Nothing here boots the game or touches the build tree; outputs go to tools\diag\ncs_harness\gen\ and out\.
# usage: run_harness.ps1 [-Oracle <word_oracle.py>] [-NoExtract] [-Mutate] [-Verify] [-Pixels [-PixelsNegative]]  (-Mutate: mutate.py, every emitted field broken once per frame must fail the oracle;
#        -Verify: also the live checker R2_NATIVE_VERIFY=1 (project\r2_native_verify.cpp, NATIVE_RE 9.16) must pass every
#        frame, and with each frame's first SET_BEGIN_END value broken in guest memory must FAIL every run that draws;
#   -Pixels: R2_NATIVE_EMIT=1, pixel_replay.cpp renders the guest stream and the native records per frame and diffs (out\pixels.txt);
#   -PixelsNegative: the same with record 0 of every frame corrupted, every frame with a native draw must show a diff)
param(
    [string]$Oracle = "",
    [switch]$NoExtract,
    [switch]$Mutate,
    [switch]$Verify,
    [switch]$Pixels,
    [switch]$PixelsNegative
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path "$here\..\..\..").Path
$gen = Join-Path $here 'gen'
$out = Join-Path $here 'out'
New-Item -ItemType Directory -Force $gen, $out | Out-Null
Get-ChildItem $out -File | Remove-Item -Force
if (-not $Oracle) {
    $Oracle = @("$root\tools\diag\word_oracle.py", "$root\..\r2-native-oracle\tools\diag\word_oracle.py") |
        Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $Oracle) { throw 'word_oracle.py not found (pass -Oracle)' }
if (-not $NoExtract -or -not (Test-Path "$gen\lifted.cpp")) {
    python "$here\extract_lifted.py" "$root\recompiled" "$gen\lifted.cpp" 00670A78 0066E324 00671B88 0066D830 00693C00 00668E18 0066F764 0066CD88 0066B024 006703D0 0066DD88 006688AC 0065A480 0065AD24 0065A858 0065B15C 00658E08 0061C7B8 006A028C 0069C6C4 0069C200 0069CAEC 0069FAEC 00675F70 00679760 0067BB94 00677A6C 0067B5C4 00674D98 00675228 006773B4 0067AFC0 0067472C 00678F18 0067AA3C 00628A68
    if ($LASTEXITCODE) { throw 'extract failed' }
}
$inc = "-I`"$root\recompiled`" -I`"$root\project`" -I`"$root\ps3recomp\runtime\ppu`" -I`"$root\ps3recomp\include`""
$flags = '/nologo /O1 /EHsc -std:c++20 -MD -fno-strict-aliasing -fwrapv /GS- -w -DNDEBUG -DPPU_NO_INLINE_LOADS -DPPU_NO_INLINE_STORES'
$bat = Join-Path $gen 'build.bat'
@"
@call "$root\tools\toolchain_env.bat" >nul
cd /d "$gen"
clang-cl $flags $inc /c "$gen\lifted.cpp" /Fo"$gen\lifted.obj" || exit /b 1
clang-cl $flags $inc /c "$root\project\r2_native.cpp" /Fo"$gen\r2_native.obj" || exit /b 1
clang-cl $flags $inc /c "$root\project\r2_native_verify.cpp" /Fo"$gen\r2_native_verify.obj" || exit /b 1
clang-cl $flags $inc /c "$here\ncs_harness.cpp" /Fo"$gen\ncs_harness.obj" || exit /b 1
clang-cl $flags $inc /c "$here\pixel_replay.cpp" /Fo"$gen\pixel_replay.obj" || exit /b 1
clang-cl $flags $inc /c "$here\c2_check.cpp" /Fo"$gen\c2_check.obj" || exit /b 1
clang-cl /nologo "$gen\ncs_harness.obj" "$gen\r2_native.obj" "$gen\r2_native_verify.obj" "$gen\lifted.obj" "$gen\pixel_replay.obj" "$gen\c2_check.obj" /Fe"$gen\ncs_harness.exe" || exit /b 1
"@ | Set-Content -Encoding ascii $bat
& $env:ComSpec /c "`"$bat`"" 2>&1 | Tee-Object "$gen\build.log" | Select-Object -Last 30
if ($LASTEXITCODE) { throw "harness build failed ($gen\build.log)" }
$env:R2_NATIVE = 'shadow'
Remove-Item Env:R2_NATIVE_EMIT, Env:R2_NATIVE_RECORD, Env:R2_NATIVE_BUCKETS, Env:NCS_HARNESS_PIXELS -ErrorAction SilentlyContinue
if ($Pixels -or $PixelsNegative) { $env:R2_NATIVE_EMIT = '1'; $env:NCS_HARNESS_PIXELS = $(if ($PixelsNegative) { '2' } else { '1' }) }
& "$gen\ncs_harness.exe" $out
$hx = $LASTEXITCODE
# emit pass (records checked against the guest FIFO for frames 300+: draw count, 1738, FP ring hash); output discarded, no pixel replay
$env:R2_NATIVE_EMIT = '1'
Remove-Item Env:NCS_HARNESS_PIXELS -ErrorAction SilentlyContinue
$emo = Join-Path $gen 'emit_out'
New-Item -ItemType Directory -Force $emo | Out-Null
& "$gen\ncs_harness.exe" $emo | Select-Object -Last 1
$ex = $LASTEXITCODE
Remove-Item Env:R2_NATIVE_EMIT
"emit pass exit $ex"
$hx = $hx -bor $ex
# word_oracle.py before the TEXTURE_CONTROL3 units 8-15 fix: UNP_SET 0x1840-0x185F -> 0x1840-0x187F (local copy)
$src = Get-Content $Oracle -Raw
if ($src.Contains("(0x1840, 0x1860)")) {
    $Oracle = Join-Path $gen 'word_oracle_local.py'
    Set-Content -Encoding utf8 $Oracle $src.Replace("(0x1840, 0x1860)", "(0x1840, 0x1880)")
    'note: word_oracle.py UNP_SET patched locally to 0x1840-0x187F (TEXTURE_CONTROL3 of units 8-15)'
}
# word_oracle.py before the unk=seg token (moby segments the model cannot know, NATIVE_RE 9.15): at a draw carrying
# unk=seg, constants and 1738 / 181C / 1820 without a token are not cover failures (the native path skips the draw)
$src = Get-Content $Oracle -Raw
if (-not $src.Contains("unk=seg")) {
    $a1 = "        if tok.startswith('unp='):"
    $a2 = "            if m in SKIP or m == TC_LOAD or m in nd['regs']:"
    $a3 = "                if va != vb and (c not in nd['consts'] or nd['consts'][c][i] is None):"
    if (-not ($src.Contains($a1) -and $src.Contains($a2) -and $src.Contains($a3))) { throw 'word_oracle.py: unk=seg patch points not found' }
    $src = $src.Replace($a1, "        if tok == 'unk=seg':`n            out['unk'] = True`n        elif tok.startswith('unp='):")
    $src = $src.Replace($a2, "            if m in SKIP or m == TC_LOAD or m in nd['regs'] or (nd.get('unk') and m in (0x1738, 0x181C, 0x1820)):")
    $src = $src.Replace($a3, "                if va != vb and not nd.get('unk') and (c not in nd['consts'] or nd['consts'][c][i] is None):")
    $Oracle = Join-Path $gen 'word_oracle_local.py'
    Set-Content -Encoding utf8 $Oracle $src
    'note: word_oracle.py patched locally for the unk=seg token'
}
python $Oracle $out --out "$out\report.txt"
$ox = $LASTEXITCODE
"harness exit $hx, word_oracle exit $ox (report: $out\report.txt)"
$mx = 0
if ($Mutate) { python "$here\mutate.py" $Oracle $out (Join-Path $gen 'mut'); $mx = $LASTEXITCODE }
$vx = 0
if ($Verify) {
    # the live checker (R2_NATIVE_VERIFY=1) on the same frames: its summary lands in gen\r2native_verify.txt at exit
    $vlog = Join-Path $gen 'r2native_verify.txt'
    $vdir = Join-Path $gen 'vfy'
    New-Item -ItemType Directory -Force $vdir | Out-Null
    $env:R2_NATIVE_VERIFY = '1'
    foreach ($c in '0', '1') {
        $env:NCS_HARNESS_CORRUPT = $c
        Get-ChildItem $vdir -File | Remove-Item -Force
        if (Test-Path $vlog) { Remove-Item -Force $vlog }
        & $env:ComSpec /c "`"$gen\ncs_harness.exe`" `"$vdir`" >nul 2>nul"
        $lines = if (Test-Path $vlog) { Get-Content $vlog } else { @() }
        $ok = 0; $gate = 0; $trunc = 0; $fail = 0; $nopred = 0; $runs = 0
        foreach ($l in $lines) {
            if ($l -match '^\[r2nv-verify\] bucket .*runs (\d+), judged \d+: ok (\d+) \(gate closed (\d+)\), TRUNC (\d+), FAIL (\d+); no predictor (\d+)') {
                $runs += [int]$Matches[1]; $ok += [int]$Matches[2]; $gate += [int]$Matches[3]; $trunc += [int]$Matches[4]
                $fail += [int]$Matches[5]; $nopred += [int]$Matches[6]
            }
        }
        $lines | Where-Object { $_ -like '*total*' -or $_ -like '*first FAIL*' } | Select-Object -First 4
        if ($c -eq '0') { $good = $runs -gt 0 -and $fail -eq 0 -and $nopred -eq 0 }
        else { $good = $runs -gt 0 -and $fail -gt 0 -and $ok -eq $gate }   # every run that draws must FAIL on the broken word
        "live verify (corrupt=$c): runs $runs, ok $ok (gate closed $gate), TRUNC $trunc, FAIL $fail, no predictor $nopred -> $(if ($good) { 'PASS' } else { 'FAILED' })"
        if (-not $good) { $vx = 1 }
    }
    Remove-Item Env:R2_NATIVE_VERIFY, Env:NCS_HARNESS_CORRUPT -ErrorAction SilentlyContinue
}
exit ($hx -bor $ox -bor $mx -bor $vx)
