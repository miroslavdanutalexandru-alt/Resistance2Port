#!/usr/bin/env python3
"""R2_NATIVE=shadow accuracy oracle checker (NATIVE_RE.md section 10).

Compares the native renderer's output with RPCS3's for the same frame, per run ("pass"), per target, with per-format
tolerances, and names the first diverging draw.

Input: an R2_NATIVE_DUMP directory with the v2 (lossless) layout of section 10.3:
  <dump>/rsx/  <dump>/priv/        RPCS3 result / native result (Sprint 1: the before-snapshot)
    passes.txt                     one line per pass: "pass NNN: ... | run RRRR bucket 0xBB emitter 0xEEEEEEEE frame F
                                   [draw0 D] [hashes h,h,...]"
    passNNN_tK.img                 colour target K, raw texels of the sample grid
    passNNN_z.img / passNNN_s.img  depth / stencil aspect
    stepNNN_kKKKK_<tgt>.img        R2_NATIVE_STEP: the same targets after guest draw KKKK of pass NNN
  .img = 32-byte header (little endian): 'R2IM', version 1, VkFormat, width, height, bytes per texel, aspect
  (1 colour, 2 depth, 4 stencil), reserved 0; then width * height * bpp bytes.

Default tolerances are zero: both paths use the same SPIR-V, pipeline state, samplers, targets and GPU, so equal
inputs give bit-equal output. Raise them only with a reason recorded in the report (e.g. --tol-u8 1 for a reordered
additive light pass).

Usage:
  python tools/diag/native_oracle.py <dump> [--tol-u8 N] [--tol-ulp N] [--edge N] [--fifodiff <fifodiff dir>] [--out report.md]
  python tools/diag/native_oracle.py --selftest
"""
import argparse
import csv
import os
import re
import struct
import sys
import tempfile

MAGIC = b'R2IM'
HDR = struct.Struct('<4s7I')

# VkFormat values of RPCS3's surface_store targets (VKFormats.cpp) and the pass-dump readback
VK_R5G6B5 = 4
VK_A1R5G5B5 = 8
VK_R8_UNORM = 9
VK_R8G8_UNORM = 16
VK_R8G8B8A8_UNORM = 37
VK_B8G8R8A8_UNORM = 44
VK_R16_SFLOAT = 76
VK_R16G16B16A16_SFLOAT = 97
VK_R32_SFLOAT = 100
VK_R32G32B32A32_SFLOAT = 109
VK_D16_UNORM = 124
VK_D32_SFLOAT = 126
VK_S8_UINT = 127
VK_D24_UNORM_S8_UINT = 129
VK_D32_SFLOAT_S8_UINT = 130

ASPECT_COLOR, ASPECT_DEPTH, ASPECT_STENCIL = 1, 2, 4

# how a texel is compared: (kind, lanes, lane bytes)
#   u8: unsigned bytes, |delta| <= tol_u8;  f16/f32: ordered-ULP distance <= tol_ulp
#   d24: low 24 bits of the 32-bit word exact (the readback's top byte is undefined);  exact: raw bytes equal
KIND = {
    VK_R8_UNORM: ('u8', 1, 1), VK_R8G8_UNORM: ('u8', 2, 1), VK_R8G8B8A8_UNORM: ('u8', 4, 1),
    VK_B8G8R8A8_UNORM: ('u8', 4, 1), VK_R5G6B5: ('exact', 1, 2), VK_A1R5G5B5: ('exact', 1, 2),
    VK_R16_SFLOAT: ('f16', 1, 2), VK_R16G16B16A16_SFLOAT: ('f16', 4, 2),
    VK_R32_SFLOAT: ('f32', 1, 4), VK_R32G32B32A32_SFLOAT: ('f32', 4, 4),
    VK_D16_UNORM: ('exact', 1, 2), VK_D32_SFLOAT: ('exact', 1, 4), VK_D32_SFLOAT_S8_UINT: ('exact', 1, 4),
    VK_D24_UNORM_S8_UINT: ('d24', 1, 4), VK_S8_UINT: ('exact', 1, 1),
}


class Img:
    __slots__ = ('fmt', 'w', 'h', 'bpp', 'aspect', 'data', 'path')

    @staticmethod
    def load(path):
        with open(path, 'rb') as f:
            raw = f.read()
        if len(raw) < HDR.size:
            raise ValueError(f'{path}: short file')
        magic, ver, fmt, w, h, bpp, aspect, _ = HDR.unpack_from(raw)
        if magic != MAGIC or ver != 1:
            raise ValueError(f'{path}: not an R2IM v1 image')
        if len(raw) - HDR.size < w * h * bpp:
            raise ValueError(f'{path}: truncated ({len(raw) - HDR.size} of {w * h * bpp} bytes)')
        i = Img()
        i.fmt, i.w, i.h, i.bpp, i.aspect, i.path = fmt, w, h, bpp, aspect, path
        i.data = bytes(raw[HDR.size:HDR.size + w * h * bpp])
        return i

    def texel(self, x, y):
        o = (y * self.w + x) * self.bpp
        return self.data[o:o + self.bpp]


def write_img(path, fmt, w, h, bpp, aspect, data):
    with open(path, 'wb') as f:
        f.write(HDR.pack(MAGIC, 1, fmt, w, h, bpp, aspect, 0))
        f.write(bytes(data))


def _ord(v, bits):
    sign = 1 << (bits - 1)
    # -0.0 sits one step below +0.0, so a sign-of-zero difference counts as 1 ULP
    return (sign - 1 - (v & (sign - 1))) if v & sign else (sign + v)


def _nan(v, bits):
    if bits == 16:
        return (v & 0x7C00) == 0x7C00 and (v & 0x03FF) != 0
    return (v & 0x7F800000) == 0x7F800000 and (v & 0x007FFFFF) != 0


def texel_delta(kind, lanes, lb, a, b):
    """0 if equal; otherwise the largest lane distance (u8 delta, ULPs, or 1 for the exact kinds)."""
    if kind == 'u8':
        return max(abs(a[c] - b[c]) for c in range(lanes))
    if kind == 'd24':
        return 0 if (int.from_bytes(a[:4], 'little') ^ int.from_bytes(b[:4], 'little')) & 0xFFFFFF == 0 else 1
    if kind == 'exact':
        return 0 if a == b else 1
    bits = 8 * lb
    m = 0
    for c in range(lanes):
        x = int.from_bytes(a[c * lb:(c + 1) * lb], 'little')
        y = int.from_bytes(b[c * lb:(c + 1) * lb], 'little')
        if x == y or (_nan(x, bits) and _nan(y, bits)):
            continue
        m = max(m, 1 << bits if (_nan(x, bits) or _nan(y, bits)) else abs(_ord(x, bits) - _ord(y, bits)))
    return m


class Diff:
    __slots__ = ('n', 'over', 'bbox', 'maxd', 'first', 'note')

    def __init__(self):
        self.n = self.over = self.maxd = 0
        self.bbox = None
        self.first = None
        self.note = ''


def _on_edge(a, x, y, edge):
    """True if a texel within `edge` px of (x, y) in the reference image differs from (x, y): a geometry edge."""
    t = a.texel(x, y)
    for yy in range(max(0, y - edge), min(a.h, y + edge + 1)):
        for xx in range(max(0, x - edge), min(a.w, x + edge + 1)):
            if a.texel(xx, yy) != t:
                return True
    return False


def diff_img(a, b, tol_u8=0, tol_ulp=0, edge=0):
    """Compare RSX image a with native image b. .over counts texels beyond tolerance (outside the edge mask)."""
    d = Diff()
    if (a.fmt, a.w, a.h, a.bpp) != (b.fmt, b.w, b.h, b.bpp):
        d.note = f'fmt {a.fmt}/{b.fmt} {a.w}x{a.h}/{b.w}x{b.h} bpp {a.bpp}/{b.bpp}'
        d.over = 1
        return d
    kind, lanes, lb = KIND.get(a.fmt, ('exact', 1, a.bpp))
    if a.aspect == ASPECT_STENCIL:
        kind, lanes, lb = 'exact', 1, a.bpp
    tol = tol_u8 if kind == 'u8' else tol_ulp if kind in ('f16', 'f32') else 0
    row = a.w * a.bpp
    for y in range(a.h):
        ra = a.data[y * row:(y + 1) * row]
        rb = b.data[y * row:(y + 1) * row]
        if ra == rb:
            continue
        for x in range(a.w):
            ta = ra[x * a.bpp:(x + 1) * a.bpp]
            tb = rb[x * a.bpp:(x + 1) * a.bpp]
            if ta == tb:
                continue
            dd = texel_delta(kind, lanes, lb, ta, tb)
            if not dd:
                continue
            d.n += 1
            d.maxd = max(d.maxd, dd)
            if dd <= tol or (edge and _on_edge(a, x, y, edge)):
                continue
            d.over += 1
            if d.first is None:
                d.first = (x, y, dd)
            d.bbox = (x, y, x, y) if d.bbox is None else \
                (min(d.bbox[0], x), min(d.bbox[1], y), max(d.bbox[2], x), max(d.bbox[3], y))
    return d


PASS_RE = re.compile(r'^pass (\d+):')
FIELD_RE = {
    'run': re.compile(r'\brun ([0-9a-fA-F]+)'), 'bucket': re.compile(r'\bbucket (0x[0-9a-fA-F]+)'),
    'emitter': re.compile(r'\bemitter (0x[0-9a-fA-F]+)'), 'frame': re.compile(r'\bframe (\d+)'),
    'draw0': re.compile(r'\bdraw0 (\d+)'), 'draws': re.compile(r'\bdraws (\d+)'), 'seq': re.compile(r'\bseq (\d+)'),
    'hashes': re.compile(r'\bhashes ([0-9a-fA-F,]+)'),
}
REP_RE = re.compile(r'\brep=([0-9a-fA-F]+):(\d+|\?)')   # occlusion report offset (hex) : value ('?' unmapped), write order


def read_passes(d):
    out = {}
    p = os.path.join(d, 'passes.txt')
    if not os.path.isfile(p):
        return out
    with open(p, encoding='utf-8', errors='replace') as f:
        for line in f:
            m = PASS_RE.match(line)
            if not m:
                continue
            info = {}
            for k, r in FIELD_RE.items():
                mm = r.search(line)
                if mm:
                    info[k] = mm.group(1)
            info['reps'] = REP_RE.findall(line)
            out[int(m.group(1))] = info
    return out


IMG_RE = re.compile(r'^pass(\d+)_(t\d+|z|s)\.img$')
STEP_RE = re.compile(r'^step(\d+)_k(\d+)_(t\d+|z|s)\.img$')


def list_imgs(d):
    passes, steps = {}, {}
    for n in sorted(os.listdir(d)) if os.path.isdir(d) else []:
        m = IMG_RE.match(n)
        if m:
            passes.setdefault(int(m.group(1)), {})[m.group(2)] = os.path.join(d, n)
            continue
        m = STEP_RE.match(n)
        if m:
            steps.setdefault(int(m.group(1)), {}).setdefault(int(m.group(2)), {})[m.group(3)] = os.path.join(d, n)
    return passes, steps


def first_hash_mismatch(ha, hb):
    """Index of the first draw whose state hash differs (None if both lists are absent or equal)."""
    if not ha or not hb:
        return None
    a, b = ha.split(','), hb.split(',')
    for k in range(min(len(a), len(b))):
        if a[k] != b[k]:
            return k
    return None if len(a) == len(b) else min(len(a), len(b))


def load_fifodiff(d):
    """fifodiff_index.csv -> {frame: [(first draw, end draw, row)]}, callbacks in seq (= guest FIFO) order."""
    p = os.path.join(d, 'fifodiff_index.csv')
    out = {}
    if not os.path.isfile(p):
        return out
    with open(p, newline='', encoding='utf-8', errors='replace') as f:
        rows = list(csv.DictReader(f))
    rows.sort(key=lambda r: (int(r.get('frame') or 0), int(r.get('seq') or 0)))
    cum = {}
    for r in rows:
        fr = int(r.get('frame') or 0)
        n = int(r.get('draws') or 0)
        s = cum.get(fr, 0)
        out.setdefault(fr, []).append((s, s + n, r))
        cum[fr] = s + n
    return out


def _fd_row(r, extra):
    return (f"fifodiff seq {r.get('seq')} kind {r.get('kind')} bucket {r.get('bucket')} func {r.get('func')} "
            f"put 0x{int(r.get('put0') or '0', 16):08X}..0x{int(r.get('put1') or '0', 16):08X}, {extra}")


def fifodiff_by_seq(fd, frame, seq, k):
    """Join used by VKR2Native.cpp dumps: passes.txt `seq` = fifodiff_index.csv seq of the same callback."""
    for (s, e, r) in fd.get(frame, []):
        if int(r.get('seq') or -1) == seq:
            n = e - s
            return _fd_row(r, f'draw {k} of {n} in it' + ('' if k < n else ' (BEYOND the row: pairing or draw count mismatch)'))
    return (f'no fifodiff row with seq {seq} in frame {frame} (frame is the fifodiff frame only when R2_FIFO_DIFF '
            'was on for the oracle run)')


def fifodiff_lookup(fd, frame, draw):
    """Fallback for dumps without `seq`: cumulative fifodiff draws (counts callback draws only)."""
    for (s, e, r) in fd.get(frame, []):
        if s <= draw < e:
            return _fd_row(r, f'draw {draw - s} of {e - s} in it')
    return 'no fifodiff record covers it (the oracle frame must be the fifo-diff capture frame, section 10.2)'


def tname(t):
    return {'z': 'depth', 's': 'stencil'}.get(t, 'colour ' + t[1:])


def check(dump, tol_u8=0, tol_ulp=0, edge=0, fifodiff=None, out=None):
    rsx_d, nat_d = os.path.join(dump, 'rsx'), os.path.join(dump, 'priv')
    pa, sa = list_imgs(rsx_d)
    pb, sb = list_imgs(nat_d)
    info_a, info_b = read_passes(rsx_d), read_passes(nat_d)
    fd = load_fifodiff(fifodiff) if fifodiff else {}
    lines = [f'# Native oracle report: {dump}', '',
             f'Tolerances: unorm8 {tol_u8}, float {tol_ulp} ULP, depth / stencil / packed exact, edge mask {edge} px.', '',
             '| pass | run | bucket | emitter | draws | target | differ | over tol | max | bbox | verdict |',
             '|---|---|---|---|---|---|---|---|---|---|---|']
    first_bad = None
    bad = 0
    all_passes = sorted(set(pa) | set(pb))
    for p in all_passes:
        ia = info_a.get(p, {})
        head = f"| {p:03d} | {ia.get('run', '?')} | {ia.get('bucket', '?')} | {ia.get('emitter', '?')} | {ia.get('draws', '?')} |"
        ok = True
        for t in sorted(set(pa.get(p, {})) | set(pb.get(p, {}))):
            if t not in pa.get(p, {}) or t not in pb.get(p, {}):
                lines.append(f'{head} {tname(t)} | - | - | - | - | MISSING on one side |')
                ok = False
                continue
            d = diff_img(Img.load(pa[p][t]), Img.load(pb[p][t]), tol_u8, tol_ulp, edge)
            verdict = 'ok' if not d.over else ('LAYOUT ' + d.note if d.note else f'DIVERGES, first texel {d.first}')
            ok &= not d.over
            bb = '-' if d.bbox is None else f'({d.bbox[0]},{d.bbox[1]})-({d.bbox[2]},{d.bbox[3]})'
            lines.append(f'{head} {tname(t)} | {d.n} | {d.over} | {d.maxd} | {bb} | {verdict} |')
        hm = first_hash_mismatch(ia.get('hashes'), info_b.get(p, {}).get('hashes'))
        if hm is not None:
            ok = False
            lines.append(f'{head} state hash | | | | | first differing draw state: draw {hm} |')
        ra, rb = ia.get('reps', []), info_b.get(p, {}).get('reps', [])
        if ra and not rb:
            # Sprint 1 writes report values on the rsx side only (native issues no draws yet): shown, not judged
            lines.append(f'{head} reports | {len(ra)} vs - | | | | native side logged no report values (not compared) |')
        elif ra != rb:
            ok = False
            k = next((i for i in range(min(len(ra), len(rb))) if ra[i] != rb[i]), min(len(ra), len(rb)))
            va = ':'.join(ra[k]) if k < len(ra) else 'none'
            vb = ':'.join(rb[k]) if k < len(rb) else 'none'
            lines.append(f'{head} reports | {len(ra)} vs {len(rb)} | | | | report {k}: rsx {va}, native {vb} |')
        if not ok:
            bad += 1
            if first_bad is None:
                first_bad = (p, hm)
    lines.append('')
    if first_bad is None:
        lines.append(f'Result: all {len(all_passes)} passes equal within tolerance.')
    else:
        p, hm = first_bad
        ia = info_a.get(p, {})
        lines.append(f"Result: {bad} diverging pass(es). First: pass {p:03d} (run {ia.get('run', '?')}, bucket "
                     f"{ia.get('bucket', '?')}, emitter {ia.get('emitter', '?')}, frame {ia.get('frame', '?')}).")
        k, how = hm, ('state hash' if hm is not None else None)
        # step dumps: the first guest draw after which the targets differ
        for kk in sorted(set(sa.get(p, {})) & set(sb.get(p, {}))):
            tg = sorted(set(sa[p][kk]) & set(sb[p][kk]))
            if any(diff_img(Img.load(sa[p][kk][t]), Img.load(sb[p][kk][t]), tol_u8, tol_ulp, edge).over for t in tg):
                if k is None or kk < k:
                    k, how = kk, 'pixels (step dumps)'
                break
        if k is None:
            if sa.get(p) and not sb.get(p):
                lines.append('First diverging draw: unknown (step dumps exist on the rsx side only; the native side must '
                             'dump stepNNN_kKKKK too, section 10.2 step 3).')
            else:
                lines.append('First diverging draw: unknown (no step dumps for this pass; rerun with R2_NATIVE_STEP='
                             f"{ia.get('bucket', '?')}:{ia.get('run', '?')}).")
        else:
            msg = f'First diverging draw: draw {k} of the run (by {how})'
            if 'draw0' in ia:
                msg += f', frame draw index {int(ia["draw0"]) + k}'
            if fd and 'frame' in ia:
                if 'seq' in ia:
                    # the pass's callback is fifodiff row `seq`; draw k of the pass is draw k inside that row
                    msg += '; ' + fifodiff_by_seq(fd, int(ia['frame']), int(ia['seq']), k)
                elif 'draw0' in ia:
                    msg += '; ' + fifodiff_lookup(fd, int(ia['frame']), int(ia['draw0']) + k)
            lines.append(msg + '.')
    text = '\n'.join(lines) + '\n'
    if out:
        with open(out, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
    sys.stdout.write(text)
    return 0 if first_bad is None else 1


def selftest():
    import contextlib
    import io
    import random
    rnd = random.Random(7)
    with tempfile.TemporaryDirectory(dir=os.getcwd()) as root:
        for sub in ('rsx', 'priv'):
            os.makedirs(os.path.join(root, sub))
        w, h = 16, 8
        base = bytes(rnd.randrange(256) for _ in range(w * h * 4))
        line = ('pass {p:03d}: draws 4 clears 0 | A 0x00100000 fmt 44 16x8 p64 | run 000{p} bucket 0x02 '
                'emitter 0x0066B024 frame 9 draw0 {d} hashes a,b,c,d\n')
        for sub in ('rsx', 'priv'):
            nat = sub == 'priv'
            # pass 0: equal
            write_img(os.path.join(root, sub, 'pass000_t0.img'), VK_B8G8R8A8_UNORM, w, h, 4, ASPECT_COLOR, base)
            # pass 1: one alpha LSB differs; the D24S8 words differ only in the undefined top byte
            c = bytearray(base)
            z = bytearray(struct.pack('<I', 0x00ABCDEF) * (w * h))
            if nat:
                c[(3 * w + 5) * 4 + 3] ^= 1
                struct.pack_into('<I', z, 0, 0x11ABCDEF)
            write_img(os.path.join(root, sub, 'pass001_t0.img'), VK_B8G8R8A8_UNORM, w, h, 4, ASPECT_COLOR, c)
            write_img(os.path.join(root, sub, 'pass001_z.img'), VK_D24_UNORM_S8_UINT, w, h, 4, ASPECT_DEPTH, z)
            # pass 2: diverges from guest draw 2 on
            write_img(os.path.join(root, sub, 'pass002_t0.img'), VK_B8G8R8A8_UNORM, w, h, 4, ASPECT_COLOR,
                      bytes(255 - x for x in base) if nat else base)
            for k in range(4):
                s = bytearray(base)
                if nat and k >= 2:
                    s[0] ^= 0x80
                write_img(os.path.join(root, sub, f'step002_k{k:04d}_t0.img'), VK_B8G8R8A8_UNORM, w, h, 4, ASPECT_COLOR, s)
            with open(os.path.join(root, sub, 'passes.txt'), 'w') as f:
                f.writelines(line.format(p=p, d=d) for p, d in ((0, 100), (1, 104), (2, 108)))
        fdd = os.path.join(root, 'fd')
        os.makedirs(fdd)
        with open(os.path.join(fdd, 'fifodiff_index.csv'), 'w') as f:
            f.write('frame,seq,kind,bucket,opd,func,put0,put1,bytes,draws,args,blobs\n'
                    '9,1,2,2,00A1B2C0,0066B024,0040A000,0040B000,4096,105,0,0\n9,2,2,2,00A1B2C0,0066B024,0040B000,0040BE28,3624,10,0,0\n')
        r = []
        txt = []
        for tol in (0, 1):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                r.append(check(root, tol_u8=tol, fifodiff=fdd))
            txt.append(buf.getvalue())
        assert r == [1, 1], r
        assert 'First: pass 001' in txt[0], txt[0]
        assert 'First: pass 002' in txt[1], txt[1]          # tolerance 1 hides the alpha LSB; depth top byte ignored
        assert 'draw 2 of the run (by pixels (step dumps)), frame draw index 110' in txt[1], txt[1]
        assert 'fifodiff seq 2' in txt[1] and 'draw 5 of 10' in txt[1], txt[1]
        assert 'put 0x0040B000..0x0040BE28' in txt[1], txt[1]       # fifodiff_index.csv writes put0/put1 as bare hex
        fdl = load_fifodiff(fdd)
        assert 'fifodiff seq 2' in fifodiff_by_seq(fdl, 9, 2, 3) and 'draw 3 of 10 in it' in fifodiff_by_seq(fdl, 9, 2, 3)
        assert 'BEYOND' in fifodiff_by_seq(fdl, 9, 2, 10) and 'no fifodiff row with seq 7' in fifodiff_by_seq(fdl, 9, 7, 0)
        # dumps with `seq` (VKR2Native.cpp) join on it, not on draw0
        for sub in ('rsx', 'priv'):
            with open(os.path.join(root, sub, 'passes.txt'), 'w') as f:
                f.writelines(line.replace('draw0 {d}', 'draw0 {d} seq {s}').format(p=p, d=d, s=s)
                             for p, d, s in ((0, 100, 1), (1, 104, 1), (2, 900, 2)))
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            check(root, tol_u8=1, fifodiff=fdd)
        assert 'frame draw index 902; fifodiff seq 2' in buf.getvalue() and 'draw 2 of 10 in it' in buf.getvalue(), buf.getvalue()
        one = struct.pack('<f', 1.0)
        assert texel_delta('f32', 1, 4, one, struct.pack('<I', struct.unpack('<I', one)[0] + 1)) == 1
        assert texel_delta('f32', 1, 4, struct.pack('<f', 0.0), struct.pack('<f', -0.0)) == 1
        assert texel_delta('f16', 1, 2, struct.pack('<H', 0x3C00), struct.pack('<H', 0x3C02)) == 2
        assert texel_delta('d24', 1, 4, struct.pack('<I', 0xABCDEF), struct.pack('<I', 0xABCDEE)) == 1
        # edge mask: a one-texel shift of a hard edge is ignored with --edge 1, reported without
        ea = bytes(255 if x >= 8 else 0 for y in range(h) for x in range(w) for _ in range(4))
        eb = bytes(255 if x >= 7 else 0 for y in range(h) for x in range(w) for _ in range(4))
        pa_, pb_ = os.path.join(root, 'ea.img'), os.path.join(root, 'eb.img')
        write_img(pa_, VK_B8G8R8A8_UNORM, w, h, 4, ASPECT_COLOR, ea)
        write_img(pb_, VK_B8G8R8A8_UNORM, w, h, 4, ASPECT_COLOR, eb)
        assert diff_img(Img.load(pa_), Img.load(pb_)).over == h
        assert diff_img(Img.load(pa_), Img.load(pb_), edge=1).over == 0
        # occlusion reports, in VKR2Native.cpp's exact line format: equal pixels, native wrote a different count
        rr = os.path.join(root, 'rep')
        fmt_ = ('pass 000: draws 2 backend 1 | t0 0x00100000 | run 000a bucket 0x02 emitter 0x0066B024 frame 9 '
                'draw0 0 seq 3 wire 000a hashes -{r}\n')
        for sub, r_ in (('rsx', ' rep=000010:5 rep=000020:37'), ('priv', ' rep=000010:5 rep=000020:36')):
            os.makedirs(os.path.join(rr, sub))
            write_img(os.path.join(rr, sub, 'pass000_t0.img'), VK_B8G8R8A8_UNORM, w, h, 4, ASPECT_COLOR, base)
            with open(os.path.join(rr, sub, 'passes.txt'), 'w') as f:
                f.write(fmt_.format(r=r_))
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            assert check(rr) == 1
        assert 'report 1: rsx 000020:37, native 000020:36' in buf.getvalue(), buf.getvalue()
        assert '| 000 | 000a | 0x02 |' in buf.getvalue(), buf.getvalue()
        # Sprint 1: reports only on the rsx side -> shown, not a failure
        with open(os.path.join(rr, 'priv', 'passes.txt'), 'w') as f:
            f.write(fmt_.format(r=''))
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            assert check(rr) == 0
        assert 'not compared' in buf.getvalue(), buf.getvalue()
    print('selftest ok')
    return 0


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dump', nargs='?')
    ap.add_argument('--tol-u8', type=int, default=0, help='unorm8 per-channel tolerance (default 0)')
    ap.add_argument('--tol-ulp', type=int, default=0, help='fp16 / fp32 tolerance in ULPs (default 0)')
    ap.add_argument('--edge', type=int, default=0, help='ignore differences within N px of an RSX-image edge (default 0)')
    ap.add_argument('--fifodiff', help='R2_FIFO_DIFF directory of the same frame (fifodiff_index.csv)')
    ap.add_argument('--out', help='also write the report here')
    ap.add_argument('--selftest', action='store_true')
    a = ap.parse_args()
    if a.selftest:
        return selftest()
    if not a.dump:
        ap.error('dump directory required')
    return check(a.dump, a.tol_u8, a.tol_ulp, a.edge, a.fifodiff, a.out)


if __name__ == '__main__':
    sys.exit(main())
