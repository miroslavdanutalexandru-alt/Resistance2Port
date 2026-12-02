@echo off
rem Offline bit-exact harness for the dd413 0x42E0 cull kernel: the generated
rem lifted module (project\spu\jobmod_dd413431e518_e1970, run tools\..\build.bat
rem once to generate it) vs project\r2_native_jobs_kern.c, built with the game's
rem lifted-SPU flags. Output goes to scratch\native_jobs (gitignored).
rem   test_cull.exe [cases=20000] [seed] [mutate: 1 = flip r7 for native only]
rem   set CULL_BENCH=1 for a warm cycle benchmark.
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul 2>nul
set S=%~dp0
set ROOT=%~dp0..\..
set O=%ROOT%\scratch\native_jobs
if not exist "%O%" mkdir "%O%"
set R=%ROOT%\ps3recomp\runtime
set CC="C:\Program Files\LLVM\bin\clang-cl.exe"
set FL=-nologo -O2 /arch:AVX2 /GS- /clang:-ffp-contract=off -DSPU_USE_DISPATCH_MT -DSPU_LS_NO_DBG -DSPU_XF_NO_EXACT -DSPU_INLINE_CH -DSPU_XF_RZ_TRUST -I"%R%\spu" -I"%R%" -I"%ROOT%\ps3recomp\include" -I"%ROOT%\project" -I"%ROOT%\project\spu\jobmod_dd413431e518_e1970" -Wno-everything
%CC% %FL% -c "%ROOT%\project\spu\jobmod_dd413431e518_e1970\spu_recomp.c" -Fo:"%O%\dd413.obj" || exit /b 1
%CC% %FL% -c "%ROOT%\project\r2_native_jobs_kern.c" -Fo:"%O%\kern.obj" || exit /b 1
%CC% %FL% -c "%S%test_cull.c" -Fo:"%O%\test_cull.obj" || exit /b 1
rem only the 0x42E0 path runs; the rest of the module's runtime calls stay unresolved
link -nologo /FORCE:UNRESOLVED /OUT:"%O%\test_cull.exe" "%O%\test_cull.obj" "%O%\dd413.obj" "%O%\kern.obj" >"%O%\link.log" 2>&1
if not exist "%O%\test_cull.exe" (type "%O%\link.log" & exit /b 1)
echo built %O%\test_cull.exe
