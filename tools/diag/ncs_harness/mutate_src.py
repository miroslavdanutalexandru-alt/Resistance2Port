"""Mutation runner for the misc token models (NATIVE_RE 13). Each mutation is one exact text replacement in a project
source; the harness (r2_native.obj + link only; lifted.obj from the last run_harness.ps1) is rebuilt, run, and judged
by word_oracle.py and strict_cover.py. Caught = any of them fails. Mutations are applied to a scratch copy of the project\r2_native*
sources (gen\mutsrc, compiled ahead of project\), never to the tree itself, so a build or an interrupted run is safe.
usage: mutate_src.py <mutations.txt> [oracle dir]
mutations.txt: blocks of 'file|label' / old line(s) / '=>' / new line(s) / '----'"""
import os
import shutil
import subprocess
import sys

here = os.path.dirname(os.path.abspath(__file__))
root = os.path.abspath(os.path.join(here, '..', '..', '..'))
gen, out = os.path.join(here, 'gen'), os.path.join(here, 'mut_out')
oracle = sys.argv[2] if len(sys.argv) > 2 else os.path.join(root, '..', 'r2-native-oracle', 'tools', 'diag')
msrc = os.path.join(gen, 'mutsrc')
shutil.rmtree(msrc, ignore_errors=True)
os.makedirs(msrc)
for fn in os.listdir(os.path.join(root, 'project')):
    if fn.startswith('r2_native'):
        shutil.copy2(os.path.join(root, 'project', fn), msrc)
inc = f'-I"{msrc}" -I"{root}\\recompiled" -I"{root}\\project" -I"{root}\\ps3recomp\\runtime\\ppu" -I"{root}\\ps3recomp\\include"'
flags = ('/nologo /O1 /EHsc -std:c++20 -MD -fno-strict-aliasing -fwrapv /GS- -w -DNDEBUG -DPPU_NO_INLINE_LOADS '
         '-DPPU_NO_INLINE_STORES')
bat = os.path.join(gen, 'mut_build.bat')
with open(bat, 'w') as f:
    f.write(f'@call "{root}\\tools\\toolchain_env.bat" >nul\ncd /d "{gen}"\n'
            f'clang-cl {flags} {inc} /c "{msrc}\\r2_native.cpp" /Fo"{gen}\\mut_r2n.obj" || exit /b 1\n'
            f'clang-cl /nologo "{gen}\\ncs_harness.obj" "{gen}\\mut_r2n.obj" "{gen}\\lifted.obj"'
            + ''.join(f' "{gen}\\{o}"' for o in ('r2_native_verify.obj', 'pixel_replay.obj')
                      if os.path.isfile(os.path.join(gen, o)))
            + f' /Fe"{gen}\\mut.exe" || exit /b 1\n')


def parse(path):
    muts, cur, side = [], None, None
    for line in open(path, encoding='utf-8').read().split('\n'):
        if cur is None:
            if line.strip():
                fn, label = line.split('|', 1)
                cur, side = {'file': fn.strip(), 'label': label.strip(), 'old': [], 'new': []}, 'old'
            continue
        if line == '=>':
            side = 'new'
        elif line == '----':
            muts.append(cur)
            cur = None
        else:
            cur[side].append(line)
    return muts


def run_once():
    if subprocess.run(['cmd', '/c', bat], capture_output=True, text=True).returncode:
        return 'build failed'
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    env = dict(os.environ, R2_NATIVE='shadow')
    env.pop('R2_NATIVE_EMIT', None)
    h = subprocess.run([os.path.join(gen, 'mut.exe'), out], capture_output=True, text=True, env=env).returncode
    emo = os.path.join(gen, 'mut_emit')
    shutil.rmtree(emo, ignore_errors=True)
    os.makedirs(emo)
    e = subprocess.run([os.path.join(gen, 'mut.exe'), emo], capture_output=True, text=True,
                       env=dict(env, R2_NATIVE_EMIT='1'))
    h |= e.returncode
    # run_harness.ps1's patched copy (UNP_SET 0x1840-0x187F, unk=seg) when it made one, as the harness judges with it
    wo = os.path.join(gen, 'word_oracle_local.py')
    wo = wo if os.path.exists(wo) else os.path.join(oracle, 'word_oracle.py')
    o = subprocess.run([sys.executable, wo, out], capture_output=True, text=True)
    s = subprocess.run([sys.executable, os.path.join(here, 'strict_cover.py'), out, oracle, '400'],
                       capture_output=True, text=True)
    why = [w for w, c in (('harness', h), ('oracle', o.returncode), ('strict', s.returncode)) if c]
    first = next((ln for ln in o.stdout.split('\n') if 'FAIL' in ln), '') or next(
        (ln for ln in s.stdout.split('\n') if 'untokened' in ln), '') or next(
        (ln for ln in e.stderr.split('\n') if ln.startswith('harness:')), '')
    return ('CAUGHT by ' + '+'.join(why) + ': ' + first.strip()[:160]) if why else 'SURVIVED'


muts = parse(sys.argv[1])
print('baseline:', run_once())
caught = 0
for m in muts:
    fn = m['file'].replace('/', '\\')
    path = os.path.join(msrc, fn[len('project\\'):]) if fn.startswith('project\\') else None
    if not path or not os.path.exists(path):
        print(f'{m["label"]}: SKIP (not a project\\r2_native* file)')
        continue
    src = open(path, encoding='utf-8', newline='').read()
    old, new = '\n'.join(m['old']), '\n'.join(m['new'])
    if src.count(old) != 1 and '\r\n' in src:
        old, new = old.replace('\n', '\r\n'), new.replace('\n', '\r\n')
    if src.count(old) != 1:
        print(f'{m["label"]}: SKIP (old text found {src.count(old)} times)')
        continue
    try:
        open(path, 'w', encoding='utf-8', newline='').write(src.replace(old, new))
        r = run_once()
    finally:
        open(path, 'w', encoding='utf-8', newline='').write(src)
    caught += r.startswith('CAUGHT')
    print(f'{m["label"]}: {r}', flush=True)
print(f'mutations caught: {caught}/{len(muts)}')
