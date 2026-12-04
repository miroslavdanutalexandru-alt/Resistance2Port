@echo off
rem Water streak test (SRPA Station Igloo / iceland): native water kernels ON,
rem every call self-checked (lifted result kept, kernels never disabled),
rem mismatches logged with offsets + MXCSR, first mismatch input dumped.
rem Look in logs\run.log for: "[native-jobs] a thread ran a native kernel with MXCSR",
rem "[native-jobs] ... mismatch call", "MXCSR fixups=", and the stats lines.
cd /d "%~dp0"
if not exist logs\r2nj mkdir logs\r2nj
set "R2_NATIVE_JOBS=1"
set "R2_NATIVE_JOBS_WATER=1"
set "R2_NATIVE_JOBS_CHECK_ALL=1"
set "R2_NATIVE_JOBS_DUMP=%~dp0logs\r2nj"
set "R2_NATIVE_JOBS_STATS=1"
rem show the streaks if they still occur (no shader band-aid)
set "R2_WATER_SPIKE_GUARD=0"
call run.bat
