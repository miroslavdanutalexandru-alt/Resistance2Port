"""Generate project/r2_native_jobs_fft.inc: native AVX2 versions of the 4154
ocean-FFT stage routines (jobmod_41541a94f5a5_e6848 0x4D88 / 0x4430 / 0x4030 /
0x47B0) by mechanically transliterating their lifted loop bodies
(project/spu/jobmod_41541a94f5a5_e6848/spu_recomp.c, made by the regen).

Each stage is one counted loop over independent "lines" (a column at +16 or a
row at +256 per iteration): ~30 quad loads, SPU float butterflies
(fa/fs/fm/fma/fms/fnms), shufb with a loop-invariant control, rotqbyi by
whole words, ~30 quad stores. The native version runs two consecutive
iterations per ymm (iteration i in the low 128-bit lane, i+1 in the high one)
with the exact op sequence of the lifted code, so every lane computes the
same bits (same rounding, same FMA, same xf_in/xf_out as spu_helpers.h with
SPU_XF_NO_EXACT + SPU_XF_RZ_TRUST). The generator proves the preconditions
it relies on and refuses otherwise:
  * the body reads no register value carried over from the previous
    iteration (other than loop-invariant preamble constants),
  * the iteration's LS footprint O satisfies (O + inc) & O = {} (iteration
    i+1 never touches a quad iteration i touches), so running a pair's loads
    before the pair's stores is the lifted order's result,
  * shufb controls are preamble constants (checked word-granular at run
    time, else the kernel declines), rotqbyi amounts are whole words.
Registers: the lifted return write-back (_SWB) set gets exactly the lifted
values (last iteration = high lane of the last pair, r3/r4 advanced).

The 7db0 water job (jobmod_7db0447de77b_eD748, img 216) links the same FFT
stages at the same LS addresses (constant tables 0x6F00 / 0x7130 higher), so
both modules are generated: r2nj_4154_fft_* and r2nj_7db0_fft_*.

Usage: python gen_fft.py [out.inc]
"""
import re
import sys
import os

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..', '..'))
MODS = [('4154', 'jobmod_41541a94f5a5_e6848', 'R2NJ_FFT_'), ('7db0', 'jobmod_7db0447de77b_eD748', 'R2NJ_7DB0_FFT_')]
OUT = os.path.join(ROOT, 'project', 'r2_native_jobs_fft.inc')
FUNCS = ['4D88', '4430', '4030', '47B0']

FOPS = {
    # njf_* (r2_native_jobs_kern.c): fast op + 0, then the
    # PS3_SPU_ACCURATE_XFLOAT rare-lane guard
    'fa': (2, 'njf_fa({0}, {1})'),
    'fs': (2, 'njf_fs({0}, {1})'),
    'fm': (2, 'njf_fm({0}, {1})'),
    'fma': (3, 'njf_fma({0}, {1}, {2})'),
    'fms': (3, 'njf_fms({0}, {1}, {2})'),
    'fnms': (3, 'njf_fnms({0}, {1}, {2})'),
}


class GenError(Exception):
    pass


def extract(lines, addr, mod):
    sig = 'void %s_spu_func_0000%s(spu_context* ctx) {' % (mod, addr)
    start = next(i for i, l in enumerate(lines) if l.strip() == sig)
    end = next(i for i in range(start + 1, len(lines)) if lines[i].rstrip() == '}')
    swb = {}
    for i in range(start - 1, -1, -1):
        m = re.match(r'#define (_SWB\d*) do \{(.*)\} while \(0\)', lines[i])
        if m:
            swb.setdefault(m.group(1), [int(x) for x in re.findall(r'ctx->gpr\[(\d+)\] = S_\d+', m.group(2))])
        if lines[i].startswith('#undef _SRC_RL') or lines[i].startswith('void '):
            break
    return lines[start + 1:end], swb


def stmts(body):
    out = []
    for l in body:
        s = l.strip()
        if not s or re.match(r'u128 S_\d+( = ctx->gpr\[\d+\])?;$', s):
            continue
        if s in ('/* nop */;', '/* branch hint (ignored) */;'):
            continue
        if s.endswith('/* R2_NATIVE_JOBS hook */'):
            continue
        out.append(s)
    return out


def gen(lines, addr, tag, mod):
    body, swb = extract(lines, addr, mod)
    st = stmts(body)
    if not st[0].startswith('if (__builtin_expect(g_spu_grp_entry'):
        raise GenError('no group-entry line')
    st = st[1:]
    li = next(i for i, s in enumerate(st) if re.match(r'loc_[0-9A-F]+:$', s))
    loop_lbl = st[li][:-1]
    pre, rest = st[:li], st[li + 1:]
    if not rest[0].startswith('if (ctx->int_enable && (ctx->event_status & ctx->event_mask))'):
        raise GenError('no interrupt check at loop head')
    rest = rest[1:]
    bi = next(i for i, s in enumerate(rest) if s.startswith('if (SPU_W0(S_4) != 0) goto '))
    if rest[bi] != 'if (SPU_W0(S_4) != 0) goto %s;' % loop_lbl:
        raise GenError('unexpected back-edge')
    loop, tail = rest[:bi], rest[bi + 1:]
    m = re.match(r'\{ (_SWB\d*); SPU_RET\(ctx\); \}$', tail[0]) if len(tail) == 1 else None
    if not m:
        raise GenError('unexpected loop exit: %r' % tail)
    wb = swb[m.group(1)]

    # ---- preamble: constants
    pconst = {}      # reg -> C expression of a __m128i (host form)
    porder = []
    for s in pre:
        m = re.match(r'S_(\d+) = spu_ls_read128\(ctx, 0x([0-9A-F]+)\);$', s)
        if m:
            pconst[int(m.group(1))] = 'nj_ldq(ls, 0x%sU)' % m.group(2); porder.append(int(m.group(1))); continue
        m = re.match(r'S_(\d+) = spu_ilhu\(0x([0-9A-F]+)\);$', s)
        if m:
            pconst[int(m.group(1))] = '_mm_set1_epi32((int)0x%08XU)' % ((int(m.group(2), 16) & 0xFFFF) << 16); porder.append(int(m.group(1))); continue
        m = re.match(r'S_(\d+) = spu_andc\(S_(\d+), S_(\d+)\);$', s)
        if m:
            d, a, b = map(int, m.groups())
            pconst[d] = '_mm_andnot_si128(P_%d, P_%d)' % (b, a); porder.append(d); continue
        raise GenError('preamble: %s' % s)

    # ---- loop body
    step = inc = None
    ops = []
    for s in loop:
        m = re.match(r'S_4 = spu_ai\(S_4, (-?\d+)\);$', s)
        if m:
            if step is not None:
                raise GenError('two counter updates')
            step = -int(m.group(1)); continue
        m = re.match(r'S_3 = spu_ai\(S_3, (-?\d+)\);$', s)
        if m:
            if inc is not None:
                raise GenError('two pointer updates')
            inc = int(m.group(1)); continue
        if inc is not None:
            raise GenError('statement after pointer update: %s' % s)
        m = re.match(r'S_(\d+) = spu_ls_read128\(ctx, SPU_W0\(S_3\) \+ (0x[0-9A-F]+)\);$', s)
        if m:
            ops.append(('ld', int(m.group(1)), int(m.group(2), 16))); continue
        m = re.match(r'spu_ls_write128\(ctx, SPU_W0\(S_3\) \+ (0x[0-9A-F]+), S_(\d+)\);$', s)
        if m:
            ops.append(('st', int(m.group(2)), int(m.group(1), 16))); continue
        m = re.match(r'S_(\d+) = spu_(fa|fs|fm|fma|fms|fnms)\(([^)]*)\);$', s)
        if m:
            args = [int(x) for x in re.findall(r'S_(\d+)', m.group(3))]
            if len(args) != FOPS[m.group(2)][0]:
                raise GenError(s)
            ops.append(('f', int(m.group(1)), m.group(2), args)); continue
        m = re.match(r'S_(\d+) = spu_shufb\(S_(\d+), S_(\d+), S_(\d+)\);$', s)
        if m:
            ops.append(('shuf', int(m.group(1)), int(m.group(2)), int(m.group(3)), int(m.group(4)))); continue
        m = re.match(r'S_(\d+) = spu_rotqbyi\(S_(\d+), (\d+)\);$', s)
        if m:
            n = int(m.group(3)) & 15
            if n % 4:
                raise GenError('rotqbyi by %d bytes' % n)
            ops.append(('rot', int(m.group(1)), int(m.group(2)), n // 4)); continue
        if re.match(r'loc_[0-9A-F]+:$', s):
            # a jump-in target (7db0 0x4D88: 0x5000): reached only through the
            # group-entry switch, which never runs with the native hook
            continue
        raise GenError('body: %s' % s)
    if step is None or inc is None or step <= 0 or inc <= 0 or inc % 16:
        raise GenError('loop control')

    body_regs = set()
    for op in ops:
        if op[0] != 'st':
            body_regs.add(op[1])
    for r in (3, 4):
        if r in pconst:
            raise GenError('r%d set in preamble' % r)
    # loop-carried / invariant check
    defined = set()
    used_consts = set()
    shuf_ctrls = set()

    def use(r):
        if r in (3, 4):
            raise GenError('body reads r%d' % r)
        if r in defined:
            return
        if r in pconst and r not in body_regs:
            used_consts.add(r); return
        raise GenError('loop-carried or undefined S_%d' % r)
    for op in ops:
        if op[0] == 'ld':
            defined.add(op[1])
        elif op[0] == 'st':
            use(op[1])
        elif op[0] == 'f':
            for a in op[3]:
                use(a)
            defined.add(op[1])
        elif op[0] == 'shuf':
            use(op[2]); use(op[3])
            if op[4] in defined or op[4] not in pconst or op[4] in body_regs:
                raise GenError('shufb control not a preamble constant')
            shuf_ctrls.add(op[4]); defined.add(op[1])
        elif op[0] == 'rot':
            use(op[2]); defined.add(op[1])
    # footprint check: (O + inc) & O empty
    offs = sorted({op[2] for op in ops if op[0] in ('ld', 'st')})
    if any(o % 16 for o in offs):
        raise GenError('unaligned offset')
    oset = set(offs)
    if any(o + inc in oset for o in offs):
        raise GenError('iteration i+1 touches iteration i quads')
    maxoff = max(offs) + 16

    # ---- emit
    fn = 'r2nj_%s_fft_%s' % (tag, addr.lower())
    o = []
    w = o.append
    w('/* ' + mod + ' 0x%s: %d loads, %d stores, %d float ops, %d shufb, %d rotqbyi per line;'
      % (addr, sum(1 for x in ops if x[0] == 'ld'), sum(1 for x in ops if x[0] == 'st'),
         sum(1 for x in ops if x[0] == 'f'), sum(1 for x in ops if x[0] == 'shuf'), sum(1 for x in ops if x[0] == 'rot')))
    w(' * line i at $r3 + %d*i, $r4 -= %d per line (lines = $r4 / %d). */' % (inc, step, step))
    w('int %s(uint8_t* ls, u128* gpr)' % fn)
    w('{')
    w('    const uint32_t p0 = gpr[3]._u32[0], c0 = gpr[4]._u32[0];')
    w('    if (c0 == 0 || c0 %% %du) return 0;' % step)
    w('    const uint32_t n = c0 / %du;' % step)
    w('    if ((n & 1u) || (p0 & 15u)) return 0;')
    w('    if ((uint64_t)p0 + (uint64_t)(n - 1u) * %du + %du > R2NJ_LS_SIZE) return 0;' % (inc, maxoff))
    for r in porder:
        w('    const __m128i P_%d = %s;' % (r, pconst[r]))
    for r in sorted(shuf_ctrls):
        w('    nj_wperm K_%d;' % r)
        w('    if (!nj_wperm_mk(&K_%d, P_%d)) return 0;' % (r, r))
    for r in sorted(used_consts):
        w('    const __m256 C_%d = nj_in(_mm256_broadcastsi128_si256(P_%d));' % (r, r))
    w('    const __m256 z = _mm256_setzero_ps();')
    w('    for (uint32_t i = 0; i < n; i += 2) {')
    w('        const uint32_t a = p0 + i * %du;' % inc)
    # SSA
    cur = {}       # reg -> ssa name
    fin = {}       # ssa name -> finite (xf_in identity)
    inname = {}    # ssa -> name of its xf_in'd form
    cnt = [0]

    def new(r):
        cnt[0] += 1
        nm = 'v%d' % cnt[0]
        cur[r] = nm
        return nm

    def val(r):
        if r in cur:
            return cur[r]
        return None

    def fval(r):
        """float operand: xf_in'd value"""
        if r not in cur:
            return 'C_%d' % r
        nm = cur[r]
        if fin[nm]:
            return nm
        if nm not in inname:
            inname[nm] = nm + 'i'
            w('        const __m256 %si = nj_in(_mm256_castps_si256(%s));' % (nm, nm))
        return inname[nm]

    def rawval(r):
        if r in cur:
            return cur[r]
        return '_mm256_castsi256_ps(_mm256_broadcastsi128_si256(P_%d))' % r

    ld = 'nj_ld32(ls, a + 0x%X)' if inc == 16 else 'nj_ld2(ls, a + 0x%X, a + 0x%X + %du)'
    for op in ops:
        if op[0] == 'ld':
            e = (ld % op[2]) if inc == 16 else (ld % (op[2], op[2], inc))
            nm = new(op[1]); fin[nm] = False
            w('        const __m256 %s = _mm256_castsi256_ps(%s);' % (nm, e))
        elif op[0] == 'st':
            v = rawval(op[1])
            if inc == 16:
                w('        nj_st32(ls, a + 0x%X, _mm256_castps_si256(%s));' % (op[2], v))
            else:
                w('        nj_st2(ls, a + 0x%X, a + 0x%X + %du, _mm256_castps_si256(%s));' % (op[2], op[2], inc, v))
        elif op[0] == 'f':
            args = [fval(a) for a in op[3]]
            nm = new(op[1]); fin[nm] = True
            w('        const __m256 %s = %s;' % (nm, FOPS[op[2]][1].format(*args)))
        elif op[0] == 'shuf':
            a, b = rawval(op[2]), rawval(op[3])
            fa = fin.get(cur.get(op[2]), False) if op[2] in cur else False
            fb = fin.get(cur.get(op[3]), False) if op[3] in cur else False
            nm = new(op[1]); fin[nm] = fa and fb
            if a == b:
                w('        const __m256 %s = _mm256_permutevar_ps(%s, K_%d.idx);' % (nm, a, op[4]))
            else:
                w('        const __m256 %s = nj_wperm_ap(&K_%d, %s, %s);' % (nm, op[4], a, b))
        elif op[0] == 'rot':
            a = rawval(op[2])
            f = fin.get(cur.get(op[2]), False) if op[2] in cur else False
            k = op[3]
            imm = ((0 + k) & 3) | (((1 + k) & 3) << 2) | (((2 + k) & 3) << 4) | (((3 + k) & 3) << 6)
            nm = new(op[1]); fin[nm] = f
            w('        const __m256 %s = _mm256_permute_ps(%s, 0x%02X);' % (nm, a, imm))
    # register write-back after the last pair
    w('        if (i + 2u == n) {')
    for r in wb:
        if r in (3, 4):
            continue
        if r in cur:
            w('            _mm_storeu_si128((__m128i*)gpr[%d]._u32, _mm256_extracti128_si256(_mm256_castps_si256(%s), 1));' % (r, cur[r]))
    w('        }')
    w('    }')
    for r in wb:
        if r in (3, 4):
            continue
        if r not in cur and r in pconst:
            w('    _mm_storeu_si128((__m128i*)gpr[%d]._u32, P_%d);' % (r, r))
    if 3 in wb:
        w('    for (int k = 0; k < 4; k++) gpr[3]._u32[k] += n * %du;' % inc)
    if 4 in wb:
        w('    for (int k = 0; k < 4; k++) gpr[4]._u32[k] -= n * %du;' % step)
    w('    return 1;')
    w('}')
    outmask = 0
    for r in wb:
        if 2 <= r < 64:
            outmask |= 1 << r
    return o, fn, outmask


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else OUT
    res = ['/* Generated by tools/native_jobs_test/gen_fft.py from the lifted',
           ' * jobmod_41541a94f5a5_e6848 (4154 ocean FFT) and jobmod_7db0447de77b_eD748',
           ' * (7db0 water, same FFT code) stages -- do not edit by hand.',
           ' * Included by r2_native_jobs_kern.c (AVX2+FMA build). */']
    masks = []
    for tag, mod, pfx in MODS:
        src = os.path.join(ROOT, 'project', 'spu', mod, 'spu_recomp.c')
        with open(src, 'r', encoding='utf-8') as f:
            lines = f.read().split('\n')
        for a in FUNCS:
            code, fn, m = gen(lines, a, tag, mod)
            res += code + ['']
            masks.append((pfx, a, m))
    for pfx, a, m in masks:
        res.append('#define %s%s_OUTREGS 0x%016XULL' % (pfx, a, m))
    with open(out, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(res) + '\n')
    print('wrote', out)


if __name__ == '__main__':
    main()