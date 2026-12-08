#!/usr/bin/env python3
"""passdiff: compare two RSX_ENGINE_PASS_DUMP captures pass by pass (NATIVE_RE.md §9, M1 oracle).

Each capture directory is what VKR2PassDump.cpp (or the native path, in the same format) writes:
    passes.txt                one line per pass:
                              "pass NNN: draws D clears C [A 0x<off> fmt F WxH pP ...] [| zeta 0x<off> pP depth lo..hi (...)] | ..."
    passNNN_tK.ppm            colour target K (P6, 8-bit RGB)
    passNNN_z.pgm             depth (P5), stretched from lo to hi of that pass (lo/hi in passes.txt)
    passNNN_z.f32 (optional)  raw little-endian float32 depth, W*H; compared exactly when both sides have it

Usage:
    python scratch/passdiff.py <rsx_dir> <native_dir> [--align index|surface] [--tol 1] [--edge 1]
                               [--out <file.md>] [--masks <dir>]
    python scratch/passdiff.py --selftest

For each pass and target it reports whether the surface sets agree, the max and mean absolute
difference, the PSNR and the number of pixels over tolerance. Tolerance is --tol 8-bit levels for
colour. For stretched depth it is one quantisation step of either side; raw f32 depth must match
exactly. --edge N ignores pixels within N px of a depth discontinuity of the first capture
(rasterisation-rule noise at edges). --masks writes passNNN_<target>_diff.pgm (white = over tolerance).
Exit status: 0 = all compared targets within tolerance, 1 = differences, 2 = nothing comparable.
"""
import argparse, os, re, shutil, sys

try:
    import numpy as np
except ImportError:                                      # pragma: no cover
    sys.exit('passdiff needs numpy (pip install numpy)')

PASS_RE = re.compile(r'^pass (\d+): draws (\d+) clears (\d+)(.*)$')
TGT_RE = re.compile(r' ([A-D]) 0x([0-9A-Fa-f]+) fmt (-?\d+) (\d+)x(\d+) p(\d+)')
ZETA_RE = re.compile(r'\| zeta 0x([0-9A-Fa-f]+) p(\d+) depth (\S+?)\.\.(\S+)')


# ------------------------------------------------------------------ files
def read_pnm(path):
    with open(path, 'rb') as f:
        data = f.read()
    tok, pos = [], 0
    while len(tok) < 4:                                  # magic, width, height, maxval (comments allowed)
        while data[pos:pos + 1].isspace(): pos += 1
        if data[pos:pos + 1] == b'#':
            pos = data.index(b'\n', pos) + 1
            continue
        end = pos
        while not data[end:end + 1].isspace(): end += 1
        tok.append(data[pos:end]); pos = end
    pos += 1
    magic, w, h, mx = tok[0], int(tok[1]), int(tok[2]), int(tok[3])
    if mx != 255 or magic not in (b'P5', b'P6'): raise ValueError('%s: unsupported PNM' % path)
    ch = 3 if magic == b'P6' else 1
    a = np.frombuffer(data, np.uint8, w * h * ch, pos)
    return a.reshape(h, w, ch) if ch == 3 else a.reshape(h, w)


def write_pnm(path, a):
    h, w = a.shape[:2]
    with open(path, 'wb') as f:
        f.write(b'%s\n%d %d\n255\n' % (b'P6' if a.ndim == 3 else b'P5', w, h))
        f.write(np.ascontiguousarray(a, np.uint8).tobytes())


def parse_passes(d):
    passes = {}
    p = os.path.join(d, 'passes.txt')
    if not os.path.exists(p): return passes
    for line in open(p, encoding='utf-8', errors='replace'):
        m = PASS_RE.match(line.rstrip('\n'))
        if not m: continue
        rest = m.group(4)
        info = {'draws': int(m.group(2)), 'clears': int(m.group(3)), 'targets': {}, 'zeta': None, 'depth': None}
        for t in TGT_RE.finditer(rest.split('| zeta')[0]):
            info['targets'][ord(t.group(1)) - 65] = (int(t.group(2), 16), int(t.group(3)), int(t.group(4)), int(t.group(5)))
        z = ZETA_RE.search(rest)
        if z:
            info['zeta'] = int(z.group(1), 16)
            try:
                lo, hi = float(z.group(3)), float(z.group(4))
                if lo >= 0 and hi >= 0: info['depth'] = (lo, hi)      # -1..-1 = no readback values
            except ValueError:
                pass
        passes[int(m.group(1))] = info
    return passes


def list_dump(d):
    """{pass number: {'t': {k: path}, 'z': path, 'zraw': path}} from the file names"""
    out = {}
    for name in os.listdir(d):
        m = re.match(r'^pass(\d+)_(?:t(\d)|z)\.(ppm|pgm|f32)$', name)
        if not m: continue
        e = out.setdefault(int(m.group(1)), {'t': {}, 'z': None, 'zraw': None})
        if m.group(2) is not None: e['t'][int(m.group(2))] = os.path.join(d, name)
        elif m.group(3) == 'f32': e['zraw'] = os.path.join(d, name)
        else: e['z'] = os.path.join(d, name)
    return out


def signature(info):
    if not info: return None
    return (tuple(sorted((k, v[0], v[1]) for k, v in info['targets'].items())), info['zeta'])


def align(pa, pb, fa, fb, mode):
    na, nb = sorted(set(fa) | set(pa)), sorted(set(fb) | set(pb))
    if mode == 'index':
        return [(n, n) for n in na if n in set(nb)]
    pairs, j = [], 0                                     # surface: in-order match of equal surface sets
    for n in na:
        s, k = signature(pa.get(n)), j
        while k < len(nb) and signature(pb.get(nb[k])) != s: k += 1
        if k < len(nb):
            pairs.append((n, nb[k])); j = k + 1
    return pairs


# ------------------------------------------------------------------ compare
def edge_mask(depth, n):
    """True within n px of a depth discontinuity"""
    if depth is None or n <= 0 or not depth.size: return None
    thr = (depth.max() - depth.min()) / 64.0
    e = np.zeros(depth.shape, bool)
    e[:, 1:] |= np.abs(np.diff(depth, axis=1)) > thr
    e[1:, :] |= np.abs(np.diff(depth, axis=0)) > thr
    for _ in range(n):
        g = e.copy()
        g[1:, :] |= e[:-1, :]; g[:-1, :] |= e[1:, :]; g[:, 1:] |= e[:, :-1]; g[:, :-1] |= e[:, 1:]
        e = g
    return e


def result(diff, tol, ignore, psnr_scale):
    px = diff.max(axis=2) if diff.ndim == 3 else diff
    bad = px > tol
    if ignore is not None and ignore.shape == bad.shape: bad &= ~ignore
    mse = float(np.mean(diff ** 2)) if diff.size else 0.0
    psnr = None if psnr_scale is None else (float('inf') if mse == 0 else 10 * np.log10(psnr_scale ** 2 / mse))
    return {'ok': not bad.any(), 'max': float(px.max()) if px.size else 0.0, 'mean': float(diff.mean()) if diff.size else 0.0,
            'psnr': psnr, 'bad': int(bad.sum()), 'n': int(px.size), 'mask': bad}


def depth_values(path, rng):
    img = read_pnm(path).astype(np.float64)
    if not rng: return img / 255.0, 1.0 / 255.0
    lo, hi = rng
    span = hi - lo if hi > lo else 0.0
    return lo + img / 255.0 * span, span / 255.0


def raw_depth(path, shape):
    if not path: return None
    a = np.fromfile(path, '<f4')
    return a.reshape(shape) if a.size == shape[0] * shape[1] else None


def compare_pass(ea, eb, ia, ib, tol, edge):
    out, ignore = [], None
    if ea['z'] and eb['z']:
        zA, qa = depth_values(ea['z'], ia and ia['depth'])
        zB, qb = depth_values(eb['z'], ib and ib['depth'])
        ignore = edge_mask(zA, edge)
        ra, rb = raw_depth(ea['zraw'], zA.shape), raw_depth(eb['zraw'], zB.shape)
        if ra is not None and rb is not None and ra.shape == rb.shape:
            r = result(np.abs(ra.astype(np.float64) - rb.astype(np.float64)), 0.0, ignore, None); r['what'] = 'z raw f32 (exact)'
        elif zA.shape == zB.shape:
            step = max(qa, qb) or 1.0                    # one quantisation step of the coarser side
            r = result(np.abs(zA - zB) / step, 1.0001, ignore, None); r['what'] = 'z stretched (in steps)'
        else:
            r = {'ok': False, 'note': 'depth size %s vs %s' % (zA.shape, zB.shape), 'what': 'z'}
        out.append(('z', r))
    for k in sorted(set(ea['t']) | set(eb['t'])):
        if k not in ea['t'] or k not in eb['t']:
            out.append(('t%d' % k, {'ok': False, 'note': 'only in %s' % ('A' if k in ea['t'] else 'B')}))
            continue
        a, b = read_pnm(ea['t'][k]), read_pnm(eb['t'][k])
        if a.shape != b.shape:
            out.append(('t%d' % k, {'ok': False, 'note': 'size %s vs %s' % (a.shape, b.shape)}))
            continue
        out.append(('t%d' % k, result(np.abs(a.astype(np.float64) - b.astype(np.float64)), tol, ignore, 255.0)))
    return out


def run(da, db, align_mode='index', tol=1.0, edge=0, out=None, masks=None, quiet=False):
    pa, pb, fa, fb = parse_passes(da), parse_passes(db), list_dump(da), list_dump(db)
    empty = {'t': {}, 'z': None, 'zraw': None}
    rows = []
    if masks: os.makedirs(masks, exist_ok=True)
    for na, nb in align(pa, pb, fa, fb, align_mode):
        ia, ib = pa.get(na), pb.get(nb)
        same = (signature(ia) == signature(ib)) if ia and ib else None
        for what, r in compare_pass(fa.get(na, empty), fb.get(nb, empty), ia, ib, tol, edge):
            rows.append((na, nb, what, r, same))
            if masks and r.get('bad'):
                write_pnm(os.path.join(masks, 'pass%03u_%s_diff.pgm' % (na, what)), r['mask'].astype(np.uint8) * 255)
    L = ['# passdiff', '', 'A = `%s`, B = `%s`, align = %s, colour tolerance = %g levels, edge = %d px' % (da, db, align_mode, tol, edge), '',
         '| pass A | pass B | target | surfaces same | result | max | mean | PSNR dB | pixels over tol |',
         '|---:|---:|---|---|---|---:|---:|---:|---:|']
    for na, nb, what, r, same in rows:
        if 'note' in r:
            L.append('| %d | %d | %s | %s | **%s** | | | | |' % (na, nb, r.get('what', what), same, r['note'])); continue
        ps = '-' if r['psnr'] is None else ('inf' if r['psnr'] == float('inf') else '%.1f' % r['psnr'])
        L.append('| %d | %d | %s | %s | %s | %.3g | %.3g | %s | %d / %d |' % (na, nb, r.get('what', what), same, 'ok' if r['ok'] else '**DIFF**',
                                                                    r['max'], r['mean'], ps, r['bad'], r['n']))
    paired_a, paired_b = {a for a, _, _, _, _ in rows}, {b for _, b, _, _, _ in rows}
    ua, ub = sorted(set(fa) - paired_a), sorted(set(fb) - paired_b)
    if ua or ub: L.append('\nUnmatched passes with images: A %s, B %s' % (ua, ub))
    text = '\n'.join(L) + '\n'
    if out: open(out, 'w', encoding='utf-8', newline='\n').write(text)
    if not quiet: print(text)
    code = 2 if not rows else (0 if all(r['ok'] for _, _, _, r, _ in rows) else 1)
    return code, rows


# ------------------------------------------------------------------ self-test
def selftest():
    rng = np.random.default_rng(3)
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '_passdiff_selftest')
    shutil.rmtree(root, ignore_errors=True)
    A, B, M = (os.path.join(root, x) for x in ('rsx', 'native', 'masks'))
    os.makedirs(A); os.makedirs(B)
    W, H = 64, 48
    z = np.tile(np.linspace(0.2, 0.6, W), (H, 1)); z[:, 32:] += 0.3       # a depth edge at x = 32
    pgm = lambda zz, lo, hi: np.clip((zz - lo) / (hi - lo) * 255, 0, 255).astype(np.uint8)
    line = lambda n, lo, hi, a=None: ('pass %03u: draws %d clears 0 A 0x%08X fmt 8 %dx%d p%d | zeta 0x00400000 p256 depth %.9g..%.9g (%dx%d, written %dx%d) | first'
                                      % (n, 10 + n, a or 0x100000 * (n + 1), W, H, W * 4, lo, hi, W, H, W, H))
    for n in range(3):
        col = rng.integers(0, 256, (H, W, 3), dtype=np.uint8)
        colb = col.copy()
        if n == 1: colb[10, 5] = (col[10, 5].astype(int) + 40) % 256       # a real difference
        if n == 2: colb[20, 32] = (col[20, 32].astype(int) + 90) % 256      # on the depth edge only
        write_pnm(os.path.join(A, 'pass%03u_t0.ppm' % n), col); write_pnm(os.path.join(B, 'pass%03u_t0.ppm' % n), colb)
        write_pnm(os.path.join(A, 'pass%03u_z.pgm' % n), pgm(z, 0.2, 0.9)); write_pnm(os.path.join(B, 'pass%03u_z.pgm' % n), pgm(z, 0.2, 0.9))
    lines_a = [line(n, 0.2, 0.9) for n in range(3)]
    # B has an extra pass 3 (another surface) before the others in its numbering for the surface-alignment case
    lines_b = [line(n, 0.2, 0.9) for n in range(3)]
    open(os.path.join(A, 'passes.txt'), 'w').write('frame 1 (after a frame of 31 guest draws)\n' + '\n'.join(lines_a) + '\n')
    open(os.path.join(B, 'passes.txt'), 'w').write('\n'.join(lines_b) + '\n')

    def table(code_rows): return {(na, what): r for na, nb, what, r, _ in code_rows[1]}

    cr = run(A, B, 'index', 1.0, 0, os.path.join(root, 'r1.md'), M, quiet=True); res = table(cr)
    assert cr[0] == 1
    assert res[(0, 't0')]['ok'] and res[(0, 'z')]['ok']
    assert not res[(1, 't0')]['ok'] and res[(1, 't0')]['bad'] == 1 and res[(1, 't0')]['max'] >= 40
    assert not res[(2, 't0')]['ok'] and res[(2, 't0')]['bad'] == 1
    m = read_pnm(os.path.join(M, 'pass001_t0_diff.pgm')); assert m[10, 5] == 255 and int(m.sum()) == 255
    assert '**DIFF**' in open(os.path.join(root, 'r1.md'), encoding='utf-8').read()
    res = table(run(A, B, 'index', 1.0, 1, quiet=True))                   # the edge pixel of pass 2 is ignored
    assert res[(2, 't0')]['ok'] and not res[(1, 't0')]['ok']
    # depth: same values stretched over another range -> within one step; shifted depth -> DIFF
    write_pnm(os.path.join(B, 'pass000_z.pgm'), pgm(z, 0.1, 1.0)); lines_b[0] = line(0, 0.1, 1.0)
    write_pnm(os.path.join(B, 'pass001_z.pgm'), pgm(z + 0.05, 0.2, 0.9))
    open(os.path.join(B, 'passes.txt'), 'w').write('\n'.join(lines_b) + '\n')
    res = table(run(A, B, 'index', 1.0, 0, quiet=True))
    assert res[(0, 'z')]['ok'], res[(0, 'z')]
    assert not res[(1, 'z')]['ok']
    # raw f32 depth is compared exactly
    z.astype('<f4').tofile(os.path.join(A, 'pass002_z.f32')); (z + 1e-6).astype('<f4').tofile(os.path.join(B, 'pass002_z.f32'))
    res = table(run(A, B, 'index', 1.0, 0, quiet=True))
    assert not res[(2, 'z')]['ok'] and res[(2, 'z')]['what'].startswith('z raw')
    # surface alignment: B renumbered with an extra pass first -> A n pairs with B n+1
    for n in (2, 1, 0):
        for suf in ('_t0.ppm', '_z.pgm', '_z.f32'):
            src = os.path.join(B, 'pass%03u%s' % (n, suf))
            if os.path.exists(src): os.replace(src, os.path.join(B, 'pass%03u%s' % (n + 1, suf)))
    write_pnm(os.path.join(B, 'pass000_t0.ppm'), np.zeros((H, W, 3), np.uint8))
    nb_lines = [line(0, 0.2, 0.9, 0x0F000000)] + [l.replace('pass %03u:' % n, 'pass %03u:' % (n + 1)) for n, l in enumerate(lines_b)]
    open(os.path.join(B, 'passes.txt'), 'w').write('\n'.join(nb_lines) + '\n')
    code, rows = run(A, B, 'surface', 1.0, 0, quiet=True)
    assert {(na, nb) for na, nb, _, _, _ in rows} == {(0, 1), (1, 2), (2, 3)}, {(na, nb) for na, nb, _, _, _ in rows}
    assert all(s for _, _, _, _, s in rows)
    assert table((code, rows))[(0, 't0')]['ok']
    assert run(A, os.path.join(root, 'masks'), quiet=True)[0] == 2
    shutil.rmtree(root)
    print('selftest OK')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('a', nargs='?'); ap.add_argument('b', nargs='?')
    ap.add_argument('--align', choices=('index', 'surface'), default='index')
    ap.add_argument('--tol', type=float, default=1.0)
    ap.add_argument('--edge', type=int, default=0)
    ap.add_argument('--out'); ap.add_argument('--masks')
    ap.add_argument('--selftest', action='store_true')
    o = ap.parse_args()
    if o.selftest: return selftest()
    if not (o.a and o.b): ap.error('two capture directories are needed')
    sys.exit(run(o.a, o.b, o.align, o.tol, o.edge, o.out, o.masks)[0])


if __name__ == '__main__':
    main()
