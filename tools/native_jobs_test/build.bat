@echo off
rem Offline harness for the R2 native SPU job kernels (project\r2_native_jobs_kern.c):
rem compiles the lifted 4154 / 7db0 / c91a job modules (generated project\spu\..., run the
rem regen first) and the kernels with the lifted SPU sources' flags, links
rem njtest.exe. Usage: build.bat, then njtest.exe [iterations] [--bench].
setlocal
cd /d "%~dp0"
call ..\toolchain_env.bat >nul || exit /b 1
set "R=..\.."
set "FL=/nologo -O2 /arch:AVX2 /GS- /clang:-ffp-contract=off -w"
set "DF=-DSPU_USE_DISPATCH_MT -DSPU_LS_NO_DBG -DSPU_XF_NO_EXACT -DSPU_INLINE_CH -DSPU_XF_RZ_TRUST"
set "INC=/I%R%\ps3recomp\runtime\spu /I%R%\ps3recomp\runtime /I%R%\ps3recomp\include /I%R%\project"
if not exist obj mkdir obj
for %%M in (jobmod_41541a94f5a5_e6848 jobmod_7db0447de77b_eD748 jobmod_c91a4ce8a816_e8260) do (
  if not exist obj\%%M.obj (
    clang-cl %FL% %DF% %INC% /c %R%\project\spu\%%M\spu_recomp.c /Foobj\%%M.obj || exit /b 1
  )
)
clang-cl %FL% %DF% %INC% /c %R%\project\r2_native_jobs_kern.c /Foobj\kern.obj || exit /b 1
clang-cl %FL% %DF% %INC% /c %R%\ps3recomp\runtime\spu\native_edge_zlib.c /Foobj\zlib.obj || exit /b 1
clang-cl %FL% %DF% %INC% /c njtest.c /Foobj\njtest.obj || exit /b 1
clang-cl /nologo obj\njtest.obj obj\kern.obj obj\zlib.obj obj\jobmod_41541a94f5a5_e6848.obj obj\jobmod_7db0447de77b_eD748.obj obj\jobmod_c91a4ce8a816_e8260.obj /Fenjtest.exe /link /STACK:16777216 || exit /b 1
echo HARNESS BUILT
