@echo off
rem R2 CHXPERF: boots Chicxulub (same fast boot as CHX2, god mode) with the new occlusion-queue speed-ups,
rem R2_OCC_NOWAIT off, and an automatic A/B of RSX_OCC_KICK: every 30 s it switches 384 -> 0 -> 2048 -> 384 + profiler.
rem Your saves are backed up first and restored when the game closes.
echo.
echo Go to Hut A and stay there (look around, fight normally) for about 3-4 minutes,
echo then close the game. The log will show the fps for each setting.
echo.
powershell -NoProfile -ExecutionPolicy Bypass -Command "& 'D:\Games\wt\r2-chicx\tools\chx_run.ps1' -Exe 'D:\Games\wt\r2-chicx\build\Resistance2.exe' -Log 'D:\Games\Resistance2Port\logs\run_chxperf.log' -Owner 'chxperf' -Env @{ R2_OCC_NOWAIT='0'; RSX_OCC_KICK_AB='384,0,2048,384c'; RSX_OCC_KICK_AB_SEC='30'; R2_RSX_PROF='1' }"
echo.
echo Done. Log: D:\Games\Resistance2Port\logs\run_chxperf.log
pause
