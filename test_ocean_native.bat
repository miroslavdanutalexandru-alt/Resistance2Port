@echo off
rem wip/r2-ocean test run: this worktree's build with the settings and game files of the main install
rem (D:\Games\Resistance2Port). Load a level with open water / ocean visible (the opening Iceland coast works),
rem look at the water for ~1 minute, walk around, then close the game.
rem   R2_NATIVE_JOBS_VERIFY=1  every native call is checked against the translated SPU code (slow, test only)
rem   R2_NATIVE_JOBS_STATS=1   per-kernel counters (native / declined / checked ok / bad) on the log
rem   R2_NATIVE_JOBS_PROF=1    per-routine timings, translated vs native
rem Look for: the 4154_fft_* and 4154_compact lines say "native ON", stats show native > 0 and bad=0,
rem and NO "MISMATCH" line. Water should look the same as before.
setlocal
set "MAIN=D:\Games\Resistance2Port"
set "WT=%~dp0"
if not exist "%WT%build\Resistance2.exe" (echo %WT%build\Resistance2.exe missing - build this worktree first. & pause & exit /b 1)
set "PORT_GAME_EXE=%WT%build\Resistance2.exe"
set "R2_NATIVE_JOBS=1"
set "R2_NATIVE_JOBS_VERIFY=1"
set "R2_NATIVE_JOBS_STATS=1"
set "R2_NATIVE_JOBS_PROF=1"
set "PORT_NOPAUSE=1"
call "%MAIN%\run.bat"
if not exist "%WT%logs" mkdir "%WT%logs"
copy /y "%MAIN%\logs\run.log" "%WT%logs\ocean_native_test.log" >nul
echo.
echo Log: %WT%logs\ocean_native_test.log
findstr /c:"native-jobs" "%WT%logs\ocean_native_test.log" | findstr /i /c:"4154" /c:"MISMATCH" /c:"DISABLED"
pause
