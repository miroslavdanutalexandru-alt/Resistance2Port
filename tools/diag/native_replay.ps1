<#
R2_NATIVE offline oracle (NATIVE_RE.md §9.10): replay one R2_NATIVE_RECORD capture through RPCS3's path and the
native path, then compare them with native_oracle.py. The game itself never runs: the exe starts, brings up the
renderer and replays the captured FIFO (cpu-replay, PORT_RSX_REPLAY), then exits.

  Capture (any live run):  set R2_NATIVE=shadow and R2_NATIVE_RECORD=<dir> (optional R2_NATIVE_RECORD_AT=<flip>,
                           default 3600; or Ctrl+Shift+F8 / create <dir>\rsx_capture.rprx.go) ->
                           <dir>\rsx_capture.rprx + <dir>\r2nv_records.bin
  Replay:                  powershell -File tools\diag\native_replay.ps1 -Capture <dir> [-Out <dumpdir>]

Exit code: native_oracle.py's (0 = every compared run matched).
#>
param(
    [Parameter(Mandatory = $true)][string]$Capture,   # folder with rsx_capture.rprx and r2nv_records.bin
    [string]$Out = '',                                 # dump folder (default <Capture>\replay_dump)
    [string]$Root = (Resolve-Path "$PSScriptRoot\..\..").Path,  # port folder with run.bat / build\Resistance2.exe
    [int]$Loops = 1,
    [int]$TimeoutSec = 900,
    [switch]$Step,                                     # also per-draw step dumps: -StepRun <bucket>:<run>
    [string]$StepRun = ''
)
$ErrorActionPreference = 'Stop'
$rprx = Join-Path $Capture 'rsx_capture.rprx'
$recs = Join-Path $Capture 'r2nv_records.bin'
if (-not (Test-Path $rprx)) { throw "missing $rprx" }
if (-not (Test-Path $recs)) { throw "missing $recs (R2_NATIVE_RECORD was not set for this capture?)" }
# header 'R2NR' (16 bytes), then per run u32 seq, bucket, emitter, n and n records: header only = no tie run recorded
$rb = [System.IO.File]::ReadAllBytes((Resolve-Path $recs))
if ($rb.Length -lt 16 -or [BitConverter]::ToUInt32($rb, 0) -ne 0x524E3252) { throw "$recs is not an r2nv_records.bin (bad header)" }
if ($rb.Length -le 16) { throw "$recs has no runs: the capture frame had no recorded tie run (nothing to compare)" }
if (-not $Out) { $Out = Join-Path $Capture 'replay_dump' }
if (Test-Path $Out) {
    # never delete recursively (worktrees hold a gamefiles junction): move the old dump aside
    Rename-Item -LiteralPath $Out -NewName ((Split-Path $Out -Leaf) + '.old_' + (Get-Date -Format 'yyyyMMdd_HHmmss'))
}
New-Item -ItemType Directory -Force $Out | Out-Null

$envs = @{
    PORT_RSX_REPLAY = $rprx; PORT_RSX_REPLAY_MEM = 'exact'; PORT_RSX_REPLAY_LOOPS = "$Loops"
    R2_NATIVE = 'shadow'; R2_NATIVE_EMIT = '1'; R2_NATIVE_DUMP = $Out; R2_NATIVE_SAMPLERS = '1'
    R2_NATIVE_REPLAY_RECORDS = $recs; R2_NATIVE_LOG = (Join-Path $Out 'r2native_shadow.log'); PORT_NOPAUSE = '1'
}
if ($Step -and $StepRun) { $envs['R2_NATIVE_STEP'] = $StepRun }
foreach ($k in 'R2_FIFO_DIFF', 'R2_NATIVE_RECORD', 'PORT_RSX_CAPTURE') { Remove-Item "Env:$k" -ErrorAction SilentlyContinue }
foreach ($k in $envs.Keys) { Set-Item "Env:$k" $envs[$k] }

$p = Start-Process -FilePath $env:ComSpec -ArgumentList '/c', "`"$Root\run.bat`"" -WorkingDirectory $Root -WindowStyle Hidden -PassThru
if (-not $p.WaitForExit($TimeoutSec * 1000)) { throw "replay did not finish in $TimeoutSec s (pid $($p.Id) left running; check $Root\logs\run.log)" }
Write-Host "replay exited ($($p.ExitCode)); log: $($envs.R2_NATIVE_LOG)"
Select-String -Path $envs.R2_NATIVE_LOG -Pattern 'NATIVE-(MATCH|DIFF)|REPLAY' -ErrorAction SilentlyContinue | Select-Object -First 40 | ForEach-Object { $_.Line }

python "$PSScriptRoot\native_oracle.py" $Out --out (Join-Path $Out 'oracle_report.txt')
exit $LASTEXITCODE
