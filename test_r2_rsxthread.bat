@echo off
rem A/B test for wip/r2-rsxthread (RSX thread trims), in one run.
rem Every 20 s the RSX thread switches: new (RSX_HK_ZCULL_FAST + RSX_GX_DIAG_FAST on) -> old (both off) -> t128 (new + RSX_HK_TICK=128).
rem Stand in one busy spot (or play normally) for about 3-4 minutes, then close the game.
rem In the log: "[rsxab] round N: <phase> -> fps, RSX busy ms/f ... | totals: ..." (compare the totals per phase),
rem and the "[r2rsx-prof]   fifo:" line (crit-flush checks skipped, unprotect split protect / discard).
setlocal
set "GAMEDIR=%~dp0"
set "RSX_THREAD_AB=2"
set "RSX_THREAD_AB_SEC=20"
set "R2_RSX_PROF=1"
cd /d "%GAMEDIR%"
call run.bat
