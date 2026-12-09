# Branch coverage of the harness (NATIVE_RE 13): rebuilds ncs_harness.exe with clang source-based coverage into
# gen\cov\, runs it once, and reports branch coverage of the given lifted guest functions and model source files.
# Run run_harness.ps1 first (it makes gen\lifted.cpp). Nothing here touches the build tree.
# usage: branch_cover.ps1 -Funcs 0065A480,0065AD24 -Files r2_native_sky.cpp
param(
    [string[]]$Funcs = @('0065A480', '0065AD24', '0065A858', '0065B15C'),
    [string[]]$Files = @('r2_native_sky.cpp')
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path "$here\..\..\..").Path
$gen = Join-Path $here 'gen'
$cov = Join-Path $gen 'cov'
New-Item -ItemType Directory -Force $cov, "$cov\out" | Out-Null
Get-ChildItem "$cov\out" -File | Remove-Item -Force
$inc = "-I`"$root\recompiled`" -I`"$root\project`" -I`"$root\ps3recomp\runtime\ppu`" -I`"$root\ps3recomp\include`""
$flags = '/nologo /O0 /Od /EHsc -std:c++20 -MD -fno-strict-aliasing -fwrapv /GS- -w -DNDEBUG -DPPU_NO_INLINE_LOADS -DPPU_NO_INLINE_STORES -fprofile-instr-generate -fcoverage-mapping'
$bat = Join-Path $cov 'build.bat'
@"
@call "$root\tools\toolchain_env.bat" >nul
cd /d "$cov"
clang-cl $flags $inc /c "$gen\lifted.cpp" /Fo"$cov\lifted.obj" || exit /b 1
clang-cl $flags $inc /c "$root\project\r2_native.cpp" /Fo"$cov\r2_native.obj" || exit /b 1
clang-cl $flags $inc /c "$here\ncs_harness.cpp" /Fo"$cov\ncs_harness.obj" || exit /b 1
clang-cl /nologo -fprofile-instr-generate "$cov\ncs_harness.obj" "$cov\r2_native.obj" "$cov\lifted.obj" /Fe"$cov\ncs_cov.exe" || exit /b 1
"@ | Set-Content -Encoding ascii $bat
& $env:ComSpec /c "`"$bat`"" 2>&1 | Select-Object -Last 10
if ($LASTEXITCODE) { throw 'coverage build failed' }
$env:R2_NATIVE = 'shadow'
# two passes: tokens only, then R2_NATIVE_EMIT=1 (the r2nv_ndraw record path as well)
Remove-Item "$cov\h*.profraw" -ErrorAction SilentlyContinue
foreach ($e in '0', '1') {
    $env:R2_NATIVE_EMIT = $e
    $env:LLVM_PROFILE_FILE = "$cov\h$e.profraw"
    & "$cov\ncs_cov.exe" "$cov\out" | Out-Null
}
Remove-Item Env:LLVM_PROFILE_FILE, Env:R2_NATIVE_EMIT
$llvm = 'C:\Program Files\LLVM\bin'
& "$llvm\llvm-profdata.exe" merge -sparse "$cov\h0.profraw" "$cov\h1.profraw" -o "$cov\h.profdata"
Start-Process -FilePath "$llvm\llvm-cov.exe" -ArgumentList @('export', "`"$cov\ncs_cov.exe`"", "`"-instr-profile=$cov\h.profdata`"") -RedirectStandardOutput "$cov\cov.json" -NoNewWindow -Wait
@"
import json, re, sys
funcs = sys.argv[2].split(',')
files = sys.argv[3].split(',')
lifted = open(sys.argv[4], encoding='utf-8', errors='replace').read().split('\n')
GUEST = re.compile(r'^\s*if \(.*\)\s*(goto|return|\{)')
d = json.load(open(sys.argv[1]))['data'][0]
bad = 0
def rep(name, br, text=None):
    global bad
    # branch region: [l0,c0,l1,c1,true count,false count,file id,exp file id,kind]
    miss = [(b[0], 'T' if not b[4] else 'F') for b in br if not b[4] or not b[5]]
    tot = 2 * len(br)
    print(f'{name}: branches {tot - len(miss)}/{tot}' + ('' if not miss else '  missed (line, side): ' + ' '.join(f'{l}{s}' for l, s in miss[:40])))
    if text:
        for l, s in miss:
            print(f'    {l}{s}: {text[l - 1].strip()[:140]}')
    bad += bool(miss)
for fn in d['functions']:
    for a in funcs:
        if fn['name'].endswith('func_' + a) or ('func_' + a + '@') in fn['name'] or fn['name'] == 'func_' + a:
            li = [i for i, f in enumerate(fn['filenames']) if f.replace('/', '\\').endswith('lifted.cpp')]
            br = [b for b in fn['branches'] if b[6] in li and b[0] == b[2] and GUEST.match(lifted[b[0] - 1])]
            # one guest branch = one if line (a macro-free line has exactly one branch region)
            seen = {}
            for b in br:
                seen.setdefault(b[0], b)
            rep('lifted func_' + a + ' (guest conditional branches)', list(seen.values()), lifted)
for f in d['files']:
    for a in files:
        if f['filename'].replace('/', '\\').endswith('\\' + a):
            src = open(f['filename'], encoding='utf-8', errors='replace').read().split('\n')
            rep(a, f['branches'], src)
sys.exit(1 if bad else 0)
"@ | Set-Content -Encoding ascii "$cov\sum.py"
python "$cov\sum.py" "$cov\cov.json" ($Funcs -join ',') ($Files -join ',') "$gen\lifted.cpp"
exit $LASTEXITCODE
