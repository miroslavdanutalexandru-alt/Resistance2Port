@echo off
setlocal
cd /d "%~dp0"
if not exist logs mkdir logs
rem settings and controls are also kept in Saved Games\Resistance 2\config, so they survive a reinstall or update:
rem missing files are restored from there before the game starts and saved back after it closes. portable.txt turns this off.
set "CFG_USER=%USERPROFILE%\Saved Games\Resistance 2\config"
set "CFG_FILES=settings.ini settings.bat controls.txt mouselook.cfg"
if not exist portable.txt if exist "%CFG_USER%" robocopy "%CFG_USER%" . %CFG_FILES% /XO /XN /XC /R:0 /W:0 /NJH /NJS /NFL /NDL /NP >nul
rem missing files: the message goes to the console and logs\run.log; no pause when the launcher started this file hidden
rem (it sets PORT_NOPAUSE=1 and checks these files itself first)
if not exist build\Resistance2.exe (set "RUNERR=The game is not built yet - run Setup.bat first." & goto missing)
if not exist game\EBOOT.elf (set "RUNERR=The game program game\EBOOT.elf is missing - run Setup.bat again to decrypt it from your copy." & goto missing)
rem ---- settings the port needs (Launcher.exe's choices come after, from settings.bat) ----
set "SPURS_PM_YIELD=0"
set "SPURS_IDLE_POLL=0"
set "FREEZE_RELAUNCH=900"
rem your copy of the game: gamefiles\ (Setup.bat put it there), or the folder set in the launcher (Saves and tools,
rem Game files folder: settings.bat PORT_GAMEFILES). A PS3_VFS_ROOT set before this line (in the environment, or by
rem hand right here, like set "PS3_VFS_ROOT=E:\Games\gamefiles") wins over both. Updates replace run.bat, so prefer
rem the launcher setting.
rem Launcher.exe writes settings.bat (display mode, frame limit, vsync, filtering, keys)
if exist settings.bat call settings.bat
rem user.bat (optional, yours; the launcher and updates never change it): set any switch from docs\SETTINGS.md here
rem to override the launcher, for example to turn a fix off for a test. Delete it to go back to the defaults.
if exist user.bat call user.bat
if not defined PS3_VFS_ROOT if defined PORT_GAMEFILES set "PS3_VFS_ROOT=%PORT_GAMEFILES%"
if not defined PS3_VFS_ROOT set "PS3_VFS_ROOT=%~dp0gamefiles"
if not exist "%PS3_VFS_ROOT%\PS3_GAME\USRDIR\" (set "RUNERR=Your game files were not found - run Setup.bat, or check the game files folder in the launcher, Saves and tools page." & goto missing)
rem the game opens the multiplayer lobby archive at boot: a copy without it stays on a black screen
if not exist "%PS3_VFS_ROOT%\PS3_GAME\USRDIR\packed\levels\lobby\level_cached.psarc" (set "RUNERR=Your copy of the game is incomplete: PS3_GAME\USRDIR\packed\levels\lobby\level_cached.psarc is missing. Copy or dump the whole game again." & goto missing)
rem crash dumps are opt-in: set R2_DUMPS=1 to have Windows write minidumps to logs\dumps (newest 3 kept)
set "R2_WER=HKCU\SOFTWARE\Microsoft\Windows\Windows Error Reporting\LocalDumps\Resistance2.exe"
if "%R2_DUMPS%"=="1" (
  if not exist logs\dumps mkdir logs\dumps
  reg add "%R2_WER%" /v DumpFolder /t REG_EXPAND_SZ /d "%~dp0logs\dumps" /f >nul
  reg add "%R2_WER%" /v DumpType /t REG_DWORD /d 1 /f >nul
  reg add "%R2_WER%" /v DumpCount /t REG_DWORD /d 3 /f >nul
) else (
  reg delete "%R2_WER%" /f >nul 2>&1
)
rem shader cache backup (outside the game folder, so Setup/updates can't wipe it): restore missing files before, save new ones after
set "SHC_BACKUP=%LOCALAPPDATA%\Resistance2Port\shadercache"
if exist "%SHC_BACKUP%" robocopy "%SHC_BACKUP%" shadercache /E /XO /XN /XC /R:0 /W:0 /NJH /NJS /NFL /NDL /NP >nul
echo Running... (log: %~dp0logs\run.log). Close the game window to stop.
rem which build: PORT_GAME_EXE (e.g. build_cpu\Resistance2.exe) wins; on a CPU without AVX2 (the launcher
rem sets PORT_CPU_V3=0) the build_baseline one when it has been built (build_cpu.bat baseline)
if not defined PORT_GAME_EXE (
  set "PORT_GAME_EXE=build\Resistance2.exe"
  if "%PORT_CPU_V3%"=="0" if exist build_baseline\Resistance2.exe set "PORT_GAME_EXE=build_baseline\Resistance2.exe"
)
rem the last game's log becomes logs\run_prev.log (PORT_LOG_KEEP_PREV=0: overwrite it, as before)
if not "%PORT_LOG_KEEP_PREV%"=="0" if exist logs\run.log move /y logs\run.log logs\run_prev.log >nul 2>&1
rem output goes to logs\run.log only (Launcher.exe starts this file hidden, so there is no console window)
"%PORT_GAME_EXE%" "%~dp0game\EBOOT.elf" > logs\run.log 2>&1
rem the game can hand over to a new process (level loads, freeze restart): wait until none is left
:waitgame
for %%E in (Resistance2.exe) do tasklist /FI "IMAGENAME eq %%E" 2>nul | find /i "%%E" >nul && (ping -n 3 127.0.0.1 >nul & goto waitgame)
if exist shadercache robocopy shadercache "%SHC_BACKUP%" /E /XO /R:0 /W:0 /NJH /NJS /NFL /NDL /NP >nul
if not exist portable.txt robocopy . "%CFG_USER%" %CFG_FILES% /R:0 /W:0 /NJH /NJS /NFL /NDL /NP >nul
exit /b 0
:missing
echo %RUNERR%
>logs\run.log echo %RUNERR%
if not defined PORT_NOPAUSE pause
exit /b 1
