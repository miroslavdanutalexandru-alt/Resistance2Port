# Offline NCS harness (NATIVE_RE 9.13): extract the lifted emitters, build ncs_harness.exe, run it, check with word_oracle.py.
# Nothing here boots the game or touches the build tree; outputs go to tools\diag\ncs_harness\gen\ and out\.
# usage: run_harness.ps1 [-Oracle <word_oracle.py>] [-NoExtract] [-Mutate] [-Pixels [-PixelsNegative]]  (-Mutate: mutate.py, every emitted field broken once per frame must fail the oracle;
#   -Pixels: R2_NATIVE_EMIT=1, pixel_replay.cpp renders the guest stream and the native records per frame and diffs (out\pixels.txt);
#   -PixelsNegative: the same with record 0 of every frame corrupted, every frame with a native draw must show a diff)
param(
    [string]$Oracle = "",
    [switch]$NoExtract,
    [switch]$Mutate,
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
    python "$here\extract_lifted.py" "$root\recompiled" "$gen\lifted.cpp" 00670A78 0066E324 00671B88 0066D830 00693C00 00668E18 0066F764 0066CD88 0066B024 0069C6C4 0069C200 006703D0 0066DD88 006688AC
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
clang-cl $flags $inc /c "$here\ncs_harness.cpp" /Fo"$gen\ncs_harness.obj" || exit /b 1
clang-cl $flags $inc /c "$here\pixel_replay.cpp" /Fo"$gen\pixel_replay.obj" || exit /b 1
clang-cl /nologo "$gen\ncs_harness.obj" "$gen\r2_native.obj" "$gen\lifted.obj" "$gen\pixel_replay.obj" /Fe"$gen\ncs_harness.exe" || exit /b 1
"@ | Set-Content -Encoding ascii $bat
& $env:ComSpec /c "`"$bat`"" 2>&1 | Tee-Object "$gen\build.log" | Select-Object -Last 30
if ($LASTEXITCODE) { throw "harness build failed ($gen\build.log)" }
$env:R2_NATIVE = 'shadow'
Remove-Item Env:R2_NATIVE_EMIT, Env:R2_NATIVE_RECORD, Env:R2_NATIVE_BUCKETS, Env:NCS_HARNESS_PIXELS -ErrorAction SilentlyContinue
if ($Pixels -or $PixelsNegative) { $env:R2_NATIVE_EMIT = '1'; $env:NCS_HARNESS_PIXELS = $(if ($PixelsNegative) { '2' } else { '1' }) }
& "$gen\ncs_harness.exe" $out
$hx = $LASTEXITCODE
# word_oracle.py before the TEXTURE_CONTROL3 units 8-15 fix: UNP_SET 0x1840-0x185F -> 0x1840-0x187F (local copy)
$src = Get-Content $Oracle -Raw
if ($src.Contains("(0x1840, 0x1860)")) {
    $Oracle = Join-Path $gen 'word_oracle_local.py'
    Set-Content -Encoding utf8 $Oracle $src.Replace("(0x1840, 0x1860)", "(0x1840, 0x1880)")
    'note: word_oracle.py UNP_SET patched locally to 0x1840-0x187F (TEXTURE_CONTROL3 of units 8-15)'
}
python $Oracle $out --out "$out\report.txt"
$ox = $LASTEXITCODE
"harness exit $hx, word_oracle exit $ox (report: $out\report.txt)"
$mx = 0
if ($Mutate) { python "$here\mutate.py" $Oracle $out (Join-Path $gen 'mut'); $mx = $LASTEXITCODE }
exit ($hx -bor $ox -bor $mx)
