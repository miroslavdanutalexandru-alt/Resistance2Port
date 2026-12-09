#!/usr/bin/env python3
"""R2 FIFO-diff analyser (Sprint 0 of the native-renderer research, NATIVE_RE.md §7.1).

Reads the capture written by the R2_FIFO_DIFF diagnostic (project/r2_fifodiff.cpp):
    <dir>/fifodiff_f<frame>.bin   records {u32 type, u32 len, payload}, little-endian container,
                                  guest bytes big-endian as in PS3 memory
    <dir>/fifodiff_index.csv      one line per bucket callback (not needed here; for spreadsheets)
and writes <dir>/fifodiff_report.md:
    1. draws per bucket and per callback (BEGIN_END != 0, JUMP/CALL targets included)
    2. per-view grouping (002C3054): job 029d kicks {table, index}, then the bucket dispatch
    3. struct field -> NV4097 method mappings per emitter: every method value is matched against
       the words of the memory the emitter's arguments point to (and one pointer level deeper)
       under a few transforms (identity, local/io offset, >>4, <<4, location bits); a mapping is
       reported when it holds for >= --min-ratio of >= --min-count occurrences
    4. copied runs: >= 16 bytes of argument memory that appear verbatim in the emitter's words
       (matrices, constant blocks)
    5. per-emitter state constancy (index type, topology, primitive restart) and the words the
       SPU patched after the callback returned (early vs late copy)

Usage:  python tools/diag/fifo_diff.py [logs/fifodiff] [--min-count 20] [--min-ratio 0.9]
        python tools/diag/fifo_diff.py --selftest
"""
import argparse, collections, glob, os, shutil, struct, sys

REC_CB, REC_ARGS, REC_BLOB, REC_FIFO, REC_JOB, REC_CBEND, REC_FOLLOW, REC_JOBPARAM, REC_JOBCMD, REC_NOTE, REC_VIEW = range(1, 12)
MAGIC = 0x44463252

EMITTERS = {
    0x00664B54: 'ties', 0x00ADEC40: 'shrubs', 0x0069B894: 'mobys', 0x006DC358: 'guppy A', 0x006DF158: 'guppy B',
    0x0064118C: 'post', 0x0071E54C: 'HUD', 0x00A92B90: 'RT setup', 0x006B8A58: 'WWS job submit',
}
METHOD_NAMES = {
    0x0100: 'NO_OPERATION', 0x0180: 'SET_CONTEXT_DMA_COLOR_A', 0x0194: 'SET_CONTEXT_DMA_COLOR_B', 0x0198: 'SET_CONTEXT_DMA_ZETA',
    0x0208: 'SET_SURFACE_FORMAT', 0x020C: 'SET_SURFACE_PITCH_A', 0x0210: 'SET_SURFACE_COLOR_AOFFSET', 0x0214: 'SET_SURFACE_ZETA_OFFSET',
    0x0218: 'SET_SURFACE_COLOR_BOFFSET', 0x021C: 'SET_SURFACE_PITCH_B', 0x022C: 'SET_SURFACE_PITCH_Z', 0x0304: 'SET_ALPHA_TEST_ENABLE',
    0x0374: 'SET_POLY_OFFSET_FILL_ENABLE', 0x08E4: 'SET_SHADER_PROGRAM', 0x1808: 'SET_BEGIN_END', 0x1810: 'SET_DRAW_ARRAYS_1810',
    0x1814: 'DRAW_ARRAYS', 0x1818: 'INLINE_ARRAY', 0x181C: 'SET_INDEX_ARRAY_ADDRESS', 0x1820: 'SET_INDEX_ARRAY_DMA', 0x1824: 'DRAW_INDEX_ARRAY',
    0x1D94: 'CLEAR_SURFACE', 0x1DAC: 'SET_RESTART_INDEX_ENABLE', 0x1DB0: 'SET_RESTART_INDEX', 0x1E5C: 'SET_POLYGON_OFFSET_SCALE_FACTOR',
    0x1E60: 'SET_POLYGON_OFFSET_BIAS', 0x1E94: 'SET_TRANSFORM_EXECUTION_MODE', 0x1E9C: 'SET_TRANSFORM_PROGRAM_LOAD',
    0x1EA0: 'SET_TRANSFORM_PROGRAM_START', 0x1EFC: 'SET_TRANSFORM_CONSTANT_LOAD',
}


def mname(m):
    if 0x1680 <= m < 0x16C0: return 'VERTEX_DATA_ARRAY_OFFSET[%d]' % ((m - 0x1680) // 4)
    if 0x1740 <= m < 0x1780: return 'VERTEX_DATA_ARRAY_FORMAT[%d]' % ((m - 0x1740) // 4)
    if 0x1A00 <= m < 0x1C00: return 'TEXTURE[%d]+0x%02X' % ((m - 0x1A00) // 0x20, (m - 0x1A00) % 0x20)
    if 0x1F00 <= m < 0x1F80: return 'TRANSFORM_CONSTANT+%d' % ((m - 0x1F00) // 4)
    if 0x0B00 <= m < 0x0B80: return 'TRANSFORM_PROGRAM+%d' % ((m - 0x0B00) // 4)
    return METHOD_NAMES.get(m, 'm%04X' % m)


def be32(b, o): return struct.unpack_from('>I', b, o)[0]


# ---------------------------------------------------------------- NV4097 walking
def is_jump(v): return (v & 0xE0000003) == 0x20000000 or (v & 3) == 1
def is_call(v): return (v & 3) == 2
def is_ret(v): return (v & 0xFFFF0003) == 0x00020000


def methods(data, base_off=0):
    """yield (byte offset of the data word, method, value) for every data word; control words skipped"""
    n = len(data) // 4
    i = 0
    while i < n:
        v = be32(data, 4 * i)
        if is_jump(v) or is_call(v) or is_ret(v):
            i += 1
            continue
        cnt, m, ni = (v >> 18) & 0x7FF, v & 0xFFFC, v & 0x40000000
        for j in range(cnt):
            if i + 1 + j >= n: break
            yield base_off + 4 * (i + 1 + j), (m if ni else m + 4 * j), be32(data, 4 * (i + 1 + j))
        i += 1 + cnt


def count_draws(data):
    return sum(1 for _, m, v in methods(data) if m == 0x1808 and v)


# ---------------------------------------------------------------- parsing
class Frame:
    def __init__(self, path):
        raw = open(path, 'rb').read()
        magic, ver, self.frame, self.r30, self.dump = struct.unpack_from('<5I', raw, 0)
        if magic != MAGIC: raise ValueError('%s: not an R2FD file' % path)
        self.path, self.ver = path, ver
        self.recs = []
        o = 20
        while o + 8 <= len(raw):
            t, ln = struct.unpack_from('<2I', raw, o)
            self.recs.append((t, raw[o + 8:o + 8 + ln]))
            o += 8 + ln
        self.mem = {}                              # ea -> bytes (largest dump seen this frame)
        for t, p in self.recs:
            if t == REC_BLOB:
                ea = struct.unpack_from('<I', p)[0]
                if len(p) - 16 > len(self.mem.get(ea, b'')): self.mem[ea] = p[16:]


def u32s(p, n): return struct.unpack_from('<%dI' % n, p)


def analyse_frame(fr, acc):
    """walks the record stream of one frame, filling acc"""
    vstack, cbs = [], {}
    for t, p in fr.recs:
        if t == REC_VIEW:
            vid, begin, lr, put, depth = u32s(p, 5)
            if begin:
                vstack.append(vid)
                acc['views'][(fr.frame, vid)] = {'lr': lr, 'put': put, 'kicks': [], 'cmds': [], 'cbs': 0, 'draws': 0}
            elif vstack:
                vstack.pop()
        elif t == REC_JOBPARAM:
            site, table, index, jb, entry, put, view, _ = u32s(p, 8)
            key = (fr.frame, view)
            if view == 0 or key not in acc['views']:
                acc['kicks_outside'].append((fr.frame, table, index, entry))
            else:
                acc['views'][key]['kicks'].append((table, index, entry))
        elif t == REC_JOBCMD:
            site, slot, put, view = u32s(p, 4)
            key = (fr.frame, view)
            if key in acc['views']: acc['views'][key]['cmds'].append(p[16:24].hex())
        elif t == REC_CB:
            kind, bucket, opd, func, r3, r4, put0, seq = u32s(p, 8)
            cbs[seq] = {'kind': kind, 'bucket': bucket, 'opd': opd, 'func': func, 'r3': r3, 'r4': r4, 'put0': put0,
                        'put1': None, 'early': None, 'late': None, 'follow_draws': 0, 'args': [],
                        'view': vstack[-1] if vstack else 0}
        elif t == REC_CBEND:
            kind, bucket, put1, seq = u32s(p, 4)
            if seq in cbs: cbs[seq]['put1'] = put1
        elif t == REC_ARGS:
            a = u32s(p, 12)
            acc['args_count'][a[0]] += 1
            if a[3] in cbs: cbs[a[3]]['args'].append({'id': a[0], 'lr': a[1], 'put': a[2], 'seq': a[3], 'regs': a[4:12]})
        elif t == REC_FIFO:
            put0, put1, flags, bucket, seq, _ = u32s(p, 6)
            if flags & 0x80:
                acc['wrapped'] += 1
            elif seq in cbs:
                cbs[seq]['early' if flags & 1 else 'late'] = p[24:]
        elif t == REC_FOLLOW:
            jea, tio, tea, flags, bucket, seq = u32s(p, 6)
            if seq in cbs and flags & 1:
                cbs[seq]['follow_draws'] += count_draws(p[24:])
                cbs[seq].setdefault('follows', {})[jea] = p[24:]
        elif t == REC_JOB:
            acc['jobs'] += 1
        elif t == REC_NOTE:
            acc['notes'].append('frame %u: %s' % (fr.frame, p.decode('latin-1')))

    for seq, cb in cbs.items():
        data = cb['early'] or b''
        d = count_draws(data) + cb['follow_draws']
        b = acc['buckets'][cb['bucket']]
        b['cbs'] += 1; b['draws'] += d; b['bytes'] += len(data); b['funcs'][cb['func']] += d
        key = (fr.frame, cb['view'])
        if key in acc['views']: acc['views'][key]['cbs'] += 1; acc['views'][key]['draws'] += d
        acc['total_draws'][fr.frame] += d
        if cb['early'] and cb['late'] and len(cb['early']) == len(cb['late']) and cb['early'] != cb['late']:
            acc['patched'][cb['bucket']] += sum(1 for i in range(0, len(data), 4) if cb['early'][i:i + 4] != cb['late'][i:i + 4])
        segment_and_correlate(fr, cb, acc)
        state_deltas(cb, acc)
        for a in cb['args']:
            acc['mesh_buckets'][(fr.frame, cb['view'], a['id'], a['regs'][0])].add(cb['bucket'])


# ---------------------------------------------------------------- correlation
TRIVIAL = {0, 1, 2, 3, 0xFFFFFFFF, 0x3F800000, 0xBF800000, 0x3F000000}

TRANSFORMS = [                                          # in order of preference when several match
    ('id',           lambda w: w),
    ('&0x0FFFFFFF',  lambda w: w & 0x0FFFFFFF),        # local-memory offset of a 0xC0000000 EA
    ('&0x1FFFFFFF',  lambda w: w & 0x1FFFFFFF),
    ('>>4',          lambda w: w >> 4),
    ('<<4',          lambda w: (w << 4) & 0xFFFFFFFF),
    ('|1',           lambda w: w | 1),                  # location / dma bits
    ('|2',           lambda w: w | 2),
    ('&~0x7F',       lambda w: w & 0xFFFFFF80),
    ('&0xFFFF',      lambda w: w & 0xFFFF),
    ('>>16',         lambda w: w >> 16),
]
T_RANK = {n: i for i, (n, _) in enumerate(TRANSFORMS)}


def blob_words(fr, ea):
    """[(path, word)] for the memory at ea and one pointer level below it"""
    out = []
    b = fr.mem.get(ea)
    if not b: return out
    for o in range(0, len(b) - 3, 4):
        w = be32(b, o)
        out.append(('+0x%02X' % o, w))
        c = fr.mem.get(w) if o < 0x40 and w != ea else None
        if c:
            for o2 in range(0, len(c) - 3, 4):
                out.append(('->[0x%02X]+0x%02X' % (o, o2), be32(c, o2)))
    return out


def segment_and_correlate(fr, cb, acc):
    """splits the callback's words at each emitter entry (ARGS put) and correlates each piece"""
    data = cb['early']
    if not data or not cb['args']: return
    put0, end = cb['put0'], cb['put0'] + len(data)
    args = sorted(cb['args'], key=lambda a: a['put'])
    for k, a in enumerate(args):
        if a['id'] not in EMITTERS or a['id'] == 0x006B8A58: continue
        s = max(a['put'], put0)
        e = min(args[k + 1]['put'] if k + 1 < len(args) else end, end)
        if e <= s: continue
        seg = data[s - put0:e - put0]
        em = a['id']
        acc['segments'][em] += 1
        index = collections.defaultdict(set)            # transformed value -> {(field path, transform)}
        for r in range(4):
            if r and a['regs'][r] == a['regs'][r - 1]: continue
            reg = 'r%d' % (3 + r)
            for path, w in blob_words(fr, a['regs'][r]):
                for tn, tf in TRANSFORMS:
                    v = tf(w)
                    if v not in TRIVIAL: index[v].add((reg + path, tn))
        occ = collections.Counter()
        hit = set()
        for off, m, v in methods(seg):
            acc['methods'][em][m] += 1
            if m == 0x1820: acc['idx_dma'][em][v] += 1
            if m == 0x1808: acc['prims'][em][v] += 1
            if m in (0x1DAC, 0x1DB0): acc['restart'][em][(m, v)] += 1
            n = occ[m]; occ[m] += 1
            if n >= 4 or v in TRIVIAL: continue
            key = (m, n)
            acc['occ'][(em, key)] += 1
            for cand in index.get(v, ()):
                if (key, cand) not in hit:
                    hit.add((key, cand))
                    acc['hits'][(em, key, cand)] += 1
        copied_runs(fr, a, seg, em, acc)


def copied_runs(fr, a, seg, em, acc):
    if len(seg) < 16: return
    starts = {off: m for off, m, v in methods(seg)}
    for r in range(4):
        ea = a['regs'][r]
        b0 = fr.mem.get(ea)
        if not b0: continue
        srcs = [('r%d' % (3 + r), b0)]
        for o in range(0, min(0x40, len(b0) - 3), 4):
            w = be32(b0, o)
            if w != ea and w in fr.mem: srcs.append(('r%d->[0x%02X]' % (3 + r, o), fr.mem[w]))
        for name, b in srcs:
            o = 0
            while o + 16 <= len(b):
                win = b[o:o + 16]
                p = -1 if win.count(0) >= 12 else seg.find(win)
                while p >= 0 and p & 3: p = seg.find(win, p + 1)
                if p < 0: o += 4; continue
                ln = 16
                while o + ln + 4 <= len(b) and p + ln + 4 <= len(seg) and b[o + ln:o + ln + 4] == seg[p + ln:p + ln + 4]: ln += 4
                acc['runs'][(em, '%s+0x%02X' % (name, o), ln, starts.get(p))] += 1
                o += ln


# ---------------------------------------------------------------- state deltas (M3 MDI input)
DRAW_TRIGGERS = {0x1808, 0x1810, 0x1814, 0x1824, 0x0100, 0x1710, 0x1714}


def packets(data, base):
    """yield ('jump', ea_of_word, word) or ('pkt', ea_of_header, method, non_incrementing, [values])"""
    n = len(data) // 4
    i = 0
    while i < n:
        v = be32(data, 4 * i)
        if is_jump(v) or is_call(v) or is_ret(v):
            yield ('jump', base + 4 * i, v)
            i += 1
            continue
        cnt = (v >> 18) & 0x7FF
        vals = [be32(data, 4 * (i + 1 + j)) for j in range(min(cnt, n - i - 1))]
        yield ('pkt', base + 4 * i, v & 0xFFFC, bool(v & 0x40000000), vals)
        i += 1 + cnt


def ranges(slots):
    out, run = [], None
    for x in sorted(slots):
        if run and x == run[1] + 1: run[1] = x
        else:
            if run: out.append(run)
            run = [x, x]
    if run: out.append(run)
    return ','.join(('c[%d]' % a) if a == b else ('c[%d..%d]' % (a, b)) for a, b in out) or '-'


def tc_writes(m, ni, vals, load, consts):
    """expand a packet in 0x1EFC..0x1F7C into its per-register writes: 0x1EFC sets the load slot, 0x1F00+4c
    writes component c of the 32-word window at c[load + c // 4]"""
    for j, v in enumerate(vals):
        r = m if ni else m + 4 * j
        if r == 0x1EFC:
            load[0] = v
        elif 0x1F00 <= r < 0x1F80:
            c = (r - 0x1F00) // 4
            consts[(load[0] + c // 4, c % 4)] = v


def state_deltas(cb, acc):
    """register/constant file walk over one callback run (JUMP/CALL targets inlined at the jump word); at each
    draw, records which c[] slots and which other registers differ from the previous draw of the same run"""
    data = cb['early'] or b''
    if not data: return
    put0, follows = cb['put0'], cb.get('follows', {})
    entries = sorted((a['put'], a['id']) for a in cb['args'])
    regs, consts, load = {}, {}, [0]
    last = None                                       # (regs, consts) snapshot at the previous draw

    def owner(ea):
        em = None
        for put, i in entries:
            if put <= ea: em = i
            else: break
        return em

    def feed(stream, attr_ea):
        nonlocal last
        for it in stream:
            if it[0] == 'jump':
                tgt = follows.get(it[1])
                if tgt is not None and attr_ea is None: feed(packets(tgt, 0), it[1])
                continue
            _, ea, m, ni, vals = it
            if 0x1EFC <= m < 0x1F80:
                # one packet may carry the load slot and the data: 0x1EFC count 5/9/13/17/33, word0 = slot,
                # words 1.. = 0x1F00+4j. The slot is not advanced by the writes (RPCS3 nv4097.cpp
                # set_transform_constant::compute_write_range uses the load register as written).
                tc_writes(m, ni, vals, load, consts)
                continue
            if m == 0x1808 and vals and vals[-1]:
                cur_r, cur_c = dict(regs), dict(consts)
                acc['bucket_depth'][cb['bucket']][(regs.get(0x0A6C), regs.get(0x0A70), regs.get(0x0A74))] += 1
                if last is not None:
                    em = owner(attr_ea if attr_ea is not None else ea)
                    pr, pc = last
                    cs = {k[0] for k in set(cur_c) | set(pc) if cur_c.get(k) != pc.get(k)}
                    rs = {k for k in set(cur_r) | set(pr) if cur_r.get(k) != pr.get(k)}
                    d = acc['deltas'][em]
                    d['draws'] += 1
                    d['const_sig'][ranges(cs)] += 1
                    for x in cs: d['slots'][x] += 1
                    for x in rs: d['regs'][x] += 1
                    if not rs: d['const_only'] += 1
                    d['max_slots'] = max(d['max_slots'], len(cs))
                last = (cur_r, cur_c)
                continue
            if m in DRAW_TRIGGERS: continue
            for j, v in enumerate(vals):
                regs[m if ni else m + 4 * j] = v

    feed(packets(data, put0), None)


# ---------------------------------------------------------------- report
def new_acc():
    dd = collections.defaultdict
    return {
        'buckets': dd(lambda: {'cbs': 0, 'draws': 0, 'bytes': 0, 'funcs': collections.Counter()}),
        'views': collections.OrderedDict(), 'kicks_outside': [], 'args_count': collections.Counter(),
        'total_draws': collections.Counter(), 'patched': collections.Counter(), 'segments': collections.Counter(),
        'occ': collections.Counter(), 'hits': collections.Counter(), 'runs': collections.Counter(),
        'methods': dd(collections.Counter), 'idx_dma': dd(collections.Counter), 'prims': dd(collections.Counter),
        'restart': dd(collections.Counter), 'wrapped': 0, 'jobs': 0, 'notes': [],
        'deltas': dd(lambda: {'draws': 0, 'const_only': 0, 'max_slots': 0, 'const_sig': collections.Counter(),
                              'slots': collections.Counter(), 'regs': collections.Counter()}),
        'mesh_buckets': dd(set), 'bucket_depth': dd(collections.Counter),
    }


def mappings(acc, min_count, min_ratio):
    best = {}
    for (em, key, cand), h in acc['hits'].items():
        n = acc['occ'][(em, key)]
        if n < min_count or h < min_ratio * n: continue
        path, tn = cand
        rank = (h / n, -T_RANK[tn], -path.count('->'), -len(path), path)
        prev = best.get((em, key))
        if not prev or rank > prev[0]: best[(em, key)] = (rank, path, tn, h, n)
    return best


def report(acc, frames, out, min_count, min_ratio):
    L = []
    nf = max(1, len(frames))
    L.append('# R2 FIFO-diff report\n')
    L.append('Frames: %s. Thresholds: count >= %d, ratio >= %.0f %%.\n' % (', '.join(str(f) for f in frames), min_count, min_ratio * 100))
    L.append('Draws per frame: %s (BEGIN_END != 0, JUMP/CALL targets included). WWS job submits seen: %d. Wrapped/invalid callback ranges: %d.\n'
             % (', '.join('%u: %u' % (f, acc['total_draws'][f]) for f in frames), acc['jobs'], acc['wrapped']))
    for n in acc['notes']: L.append('- note: %s' % n)

    L.append('\n## 1. Draws per bucket (mean per frame)\n')
    L.append('| bucket | callbacks | draws | share | bytes | top callback funcs (draws/frame) | SPU-patched words |')
    L.append('|---:|---:|---:|---:|---:|---|---:|')
    tot = sum(b['draws'] for b in acc['buckets'].values()) or 1
    for bk in sorted(acc['buckets'], key=lambda k: -acc['buckets'][k]['draws']):
        b = acc['buckets'][bk]
        funcs = ', '.join('%08X (%d)' % (f, d // nf) for f, d in b['funcs'].most_common(3))
        L.append('| 0x%02X | %.1f | %.1f | %.1f %% | %d | %s | %d |' % (bk, b['cbs'] / nf, b['draws'] / nf, 100.0 * b['draws'] / tot,
                                                                     b['bytes'] // nf, funcs, acc['patched'][bk] // nf))

    L.append('\n## 2. Views (002C3054) and job 029d kicks\n')
    L.append('| frame | view | caller lr | 029d kicks {table,index->entry} | job cmds | callbacks | draws |')
    L.append('|---:|---:|---|---|---|---:|---:|')
    for (f, v), w in acc['views'].items():
        kicks = '; '.join('%08X,%u->%08X' % k for k in w['kicks'][:6]) + (' ...' if len(w['kicks']) > 6 else '')
        L.append('| %u | %u | %08X | %s | %s | %d | %d |' % (f, v, w['lr'], kicks or '-', ' '.join(w['cmds'][:4]) or '-', w['cbs'], w['draws']))
    if acc['kicks_outside']:
        L.append('\nKicks outside any view (0026B73C, the non-rendering caller): %d, e.g. %s'
                 % (len(acc['kicks_outside']), '; '.join('f%u %08X,%u->%08X' % k for k in acc['kicks_outside'][:4])))

    L.append('\n## 3. Verified struct offsets (argument memory -> NV4097 method)\n')
    L.append('Field: register at emitter entry; `+off` = word in the memory it points to; `->[p]+off` = word behind the pointer at +p. '
             '`#n` = n-th write of that method inside one emitter call.\n')
    best = mappings(acc, min_count, min_ratio)
    for em in sorted({k[0] for k in best}):
        L.append('\n### %08X %s (%d calls)\n' % (em, EMITTERS.get(em, ''), acc['segments'][em]))
        L.append('| method | #n | field | transform | hits / occurrences |')
        L.append('|---|---:|---|---|---:|')
        for key in sorted(k[1] for k in best if k[0] == em):
            rank, path, tn, h, n = best[(em, key)]
            L.append('| %s (0x%04X) | %d | %s | %s | %d / %d (%.0f %%) |' % (mname(key[0]), key[0], key[1], path, tn, h, n, 100.0 * h / n))
    if not best: L.append('No mapping reached the thresholds.')

    L.append('\n## 4. Copied runs (>= 16 bytes of argument memory found verbatim in the emitter words)\n')
    L.append('| emitter | source | bytes | first method | calls |')
    L.append('|---|---|---:|---|---:|')
    for (em, src, ln, meth), c in acc['runs'].most_common(60):
        if c < min_count: continue
        L.append('| %08X %s | %s | %d | %s | %d |' % (em, EMITTERS.get(em, ''), src, ln, mname(meth) if meth is not None else '(inside a packet)', c))

    L.append('\n## 5. Per-emitter state constancy (index type, topology, primitive restart)\n')
    L.append('| emitter | INDEX_ARRAY_DMA values | BEGIN_END values | restart writes |')
    L.append('|---|---|---|---|')
    f = lambda c: ', '.join('0x%X x%d' % kv for kv in c.most_common(4)) or '-'
    for em in sorted(acc['methods']):
        rs = ', '.join('%04X=%X x%d' % (k[0], k[1], c) for k, c in acc['restart'][em].most_common(4)) or 'none'
        L.append('| %08X %s | %s | %s | %s |' % (em, EMITTERS.get(em, ''), f(acc['idx_dma'][em]), f(acc['prims'][em]), rs))

    L.append('\n## 7. State deltas between consecutive draws (input to the M3 MDI design)\n')
    L.append('Per callback run, JUMP/CALL targets inlined; the draw is attributed to the emitter entry before it. '
             '`c[]` = vertex-constant slots (0x1EFC load + 0x1F00 writes) whose value differs from the previous draw; '
             'registers = any other method whose value differs (draw triggers excluded).\n')
    L.append('| emitter | draw pairs | regs unchanged (consts only) | max slots changed | top c[] delta sets (share) | most changed c[] slots | most changed registers (share) |')
    L.append('|---|---:|---:|---:|---|---|---|')
    for em in sorted(acc['deltas'], key=lambda k: -acc['deltas'][k]['draws']):
        d = acc['deltas'][em]
        n = d['draws'] or 1
        sig = '; '.join('%s %.0f %%' % (k, 100.0 * c / n) for k, c in d['const_sig'].most_common(4))
        sl = ranges([k for k, c in d['slots'].items() if c >= 0.05 * n])
        rg = ', '.join('%s %.0f %%' % (mname(k), 100.0 * c / n) for k, c in d['regs'].most_common(6)) or '-'
        L.append('| %s %s | %d | %.0f %% | %d | %s | %s | %s |' % ('%08X' % em if em is not None else '(before entry)', EMITTERS.get(em, ''),
                 d['draws'], 100.0 * d['const_only'] / n, d['max_slots'], sig or '-', sl, rg))

    L.append('\n## 8. Meshes drawn in more than one bucket of the same view (pre-pass + EQUAL main pass check)\n')
    L.append('Key = emitter first argument (r3 = mesh record for 00664B54 / 0069B894, batch descriptor for 00ADEC40).\n')
    L.append('| emitter | bucket set | distinct meshes (all frames/views) |')
    L.append('|---|---|---:|')
    multi = collections.Counter()
    for (f, v, em, r3), bs in acc['mesh_buckets'].items():
        if len(bs) > 1: multi[(em, tuple(sorted(bs)))] += 1
    for (em, bs), c in multi.most_common(30):
        L.append('| %08X %s | %s | %d |' % (em, EMITTERS.get(em, ''), ', '.join('0x%02X' % b for b in bs), c))
    if not multi: L.append('| - | no mesh appeared in two buckets of one view | 0 |')
    L.append('\nDepth state seen at draws, per bucket (`?` = set before the callback, outside the captured range: read it from RSX_ENGINE_PASS_DUMP):\n')
    L.append('| bucket | DEPTH_FUNC 0x0A6C | DEPTH_MASK 0x0A70 | DEPTH_TEST 0x0A74 | draws |')
    L.append('|---|---|---|---|---:|')
    fx = lambda v: '?' if v is None else '0x%X' % v
    for b in sorted(acc['bucket_depth']):
        for (fn, mk, te), c in acc['bucket_depth'][b].most_common(3):
            L.append('| 0x%02X | %s | %s | %s | %d |' % (b, fx(fn), fx(mk), fx(te), c))

    L.append('\n## 6. Emitter entries seen\n')
    for em, c in acc['args_count'].most_common():
        L.append('- %08X %s: %d calls (%.1f / frame)' % (em, EMITTERS.get(em, ''), c, c / nf))
    open(out, 'w', encoding='utf-8', newline='\n').write('\n'.join(L) + '\n')
    return best


def run(d, min_count, min_ratio):
    files = sorted(glob.glob(os.path.join(d, 'fifodiff_f*.bin')))
    if not files: sys.exit('no fifodiff_f*.bin in %s' % d)
    acc, frames = new_acc(), []
    for p in files:
        fr = Frame(p)
        frames.append(fr.frame)
        analyse_frame(fr, acc)
        print('parsed %s: %d records, %d memory dumps' % (os.path.basename(p), len(fr.recs), len(fr.mem)))
    out = os.path.join(d, 'fifodiff_report.md')
    best = report(acc, frames, out, min_count, min_ratio)
    print('wrote %s (%d mappings, %d draws/frame mean)' % (out, len(best), sum(acc['total_draws'].values()) // max(1, len(frames))))
    return acc, best


# ---------------------------------------------------------------- synthetic self-test
class Writer:
    def __init__(self): self.b = bytearray()
    def rec(self, t, words, tail=b''):
        p = struct.pack('<%dI' % len(words), *words) + tail
        self.b += struct.pack('<2I', t, len(p)) + p


def hdr(m, n, ni=False): return (n << 18) | m | (0x40000000 if ni else 0)


def selftest():
    import random
    rnd = random.Random(7)
    cs, ld = {}, [0]
    tc_writes(0x1EFC, False, [0x12, 1, 2, 3, 4, 5, 6, 7, 8], ld, cs)      # combined packet: slot + 2 vec4
    assert ld[0] == 0x12 and cs == {(0x12 + k // 4, k % 4): k + 1 for k in range(8)}, cs
    tc_writes(0x1F00, False, [9] * 4, ld, cs)                            # no auto-increment after a write
    assert ld[0] == 0x12 and cs[(0x12, 0)] == 9
    tc_writes(0x1F00, True, [7, 8], ld, cs)                              # non-incrementing: all to x
    assert cs[(0x12, 0)] == 8 and cs[(0x12, 1)] == 9
    assert is_ret(0x00020000) and not is_ret(hdr(0x0100, 1)) and is_jump(0x20001000) and is_call(0x00001002)
    d = os.path.join(os.path.dirname(os.path.abspath(__file__)), '_fifodiff_selftest')
    shutil.rmtree(d, ignore_errors=True); os.makedirs(d)
    expect = {}
    mats = [0x30800000 + 0x400 * k for k in range(8)]
    for frame in (100, 101, 102):
        w = Writer()
        put, seq = 0xC0200000 + frame * 0x10000, 0
        w.rec(REC_VIEW, [1, 1, 0x002C3500, put, 1])
        w.rec(REC_JOBPARAM, [0x005EEB74, 0x00F00000, 3, 0x00E00000, 0x00F10000, put, 1, 0])
        w.rec(REC_JOBCMD, [0x005EEBA4, 5, put, 1], bytes(range(8)))
        for k, mat in enumerate(mats):                  # materials: texture EA +0x08, format word +0x0C
            mb = bytearray(0x100)
            struct.pack_into('>2I', mb, 0x08, 0xC3000000 + 0x80 * (k * 977 + frame), 0x8A000109 + 0x100 * k)
            w.rec(REC_BLOB, [mat, len(mb), 0, 0x4B54], bytes(mb))
        mem_tex = {mat: (0xC3000000 + 0x80 * (k * 977 + frame), 0x8A000109 + 0x100 * k) for k, mat in enumerate(mats)}
        total, pre = 0, {}
        for bucket, emitter, ncalls in ((2, 0x00664B54, 30), (0x10, 0x00ADEC40, 25), (0x13, 0x00664B54, 30)):
            seq += 1
            put0 = put
            w.rec(REC_CB, [2, bucket, 0x00D00000 + bucket, 0x00664000 + bucket, 0x30000000, ncalls, put0, seq])
            fifo = bytearray()
            for i in range(ncalls):
                obj = 0x30100000 + 0x1000 * i + 0x100 * (bucket if bucket != 0x13 else 2)
                if bucket == 0x13:                      # main pass after the pre-pass: same mesh record, same words
                    mat, vb, ib, mtx = pre[i]
                else:
                    mat = rnd.choice(mats)
                    vb, ib = 0xC1000000 + rnd.randrange(1 << 20) * 16, 0xC2000000 + rnd.randrange(1 << 20) * 4
                    mtx = [rnd.getrandbits(32) | 0x01010101 for _ in range(16)]
                    if bucket == 2: pre[i] = (mat, vb, ib, mtx)
                tex, fmt = mem_tex[mat]
                ob = bytearray(0x100)
                struct.pack_into('>3I', ob, 0x10, vb, ib, 0); struct.pack_into('>I', ob, 0x20, mat)
                struct.pack_into('>16I', ob, 0x40, *mtx)
                w.rec(REC_ARGS, [emitter, 0x00664000, put0 + len(fifo), seq, obj, 0x1234, 0, 0, 0, 0, 0, 0])
                w.rec(REC_BLOB, [obj, len(ob), 0, emitter & 0xFFFF], bytes(ob))
                words = [hdr(0x1680, 1), vb & 0x0FFFFFFF,
                         hdr(0x1A00, 2), tex & 0x0FFFFFFF, fmt,
                         hdr(0x1EFC, 1), 0x20 + i % 3,
                         hdr(0x1F00, 16)] + mtx + [
                         hdr(0x0A6C, 1), 0x0201 if bucket == 2 else 0x0202,
                         hdr(0x181C, 2), ib & 0x0FFFFFFF, 0x10 if bucket == 0x10 else 0,
                         hdr(0x1808, 1), 5, hdr(0x1824, 1, True), 0x02000000 + rnd.randrange(256), hdr(0x1808, 1), 0]
                fifo += struct.pack('>%dI' % len(words), *words)
            total += ncalls
            put1 = put0 + len(fifo)
            w.rec(REC_CBEND, [2, bucket, put1, seq])
            w.rec(REC_FIFO, [put0, put1, 1, bucket, seq, 0], bytes(fifo))
            late = bytearray(fifo); late[-4:] = b'\0\0\0\x01'      # the SPU patched one word later
            w.rec(REC_FIFO, [put0, put1, 2, bucket, seq, 0], bytes(late))
            put = put1
        # moby-like run with combined constant packets (0x1EFC count 9 / 13: slot word, then 0x1F00+4j):
        # c[16..17] fixed per run, c[24..26] per draw
        seq += 1
        put0, fifo = put, bytearray()
        w.rec(REC_CB, [2, 0x20, 0x00D00020, 0x00664020, 0x30000000, 10, put0, seq])
        for i in range(10):
            w.rec(REC_ARGS, [0x0069B894, 0x00664000, put0 + len(fifo), seq, 0x30900000 + 0x100 * i, 0, 0, 0, 0, 0, 0, 0])
            words = [hdr(0x1EFC, 9), 16] + [0x3F800000] * 8 + [hdr(0x1EFC, 13), 24] + [0x40000000 + 16 * i + k for k in range(12)] + [
                     hdr(0x1808, 1), 5, hdr(0x1824, 1, True), 0x02000000, hdr(0x1808, 1), 0]
            fifo += struct.pack('>%dI' % len(words), *words)
        put1 = put0 + len(fifo)
        w.rec(REC_CBEND, [2, 0x20, put1, seq])
        w.rec(REC_FIFO, [put0, put1, 1, 0x20, seq, 0], bytes(fifo))
        put, total = put1, total + 10
        w.rec(REC_VIEW, [1, 0, 0x002C3500, put, 0])
        w.rec(REC_JOBPARAM, [0x005EEB74, 0x00F00000, 4, 0x00E00000, 0x00F10010, put, 0, 0])
        open(os.path.join(d, 'fifodiff_f%06u.bin' % frame), 'wb').write(struct.pack('<5I', MAGIC, 1, frame, 0x00DE0000, 0x100) + w.b)
        expect[frame] = total

    acc, best = run(d, 20, 0.9)
    get = lambda em, m: best.get((em, (m, 0)), (None, None, None))[1:3]
    for em in (0x00664B54, 0x00ADEC40):
        assert get(em, 0x1680) == ('r3+0x10', '&0x0FFFFFFF'), get(em, 0x1680)
        assert get(em, 0x181C) == ('r3+0x14', '&0x0FFFFFFF'), get(em, 0x181C)
        assert get(em, 0x1A00) == ('r3->[0x20]+0x08', '&0x0FFFFFFF'), get(em, 0x1A00)
        assert get(em, 0x1A04) == ('r3->[0x20]+0x0C', 'id'), get(em, 0x1A04)
        assert get(em, 0x1F00) == ('r3+0x40', 'id'), get(em, 0x1F00)
        assert any(k[0] == em and k[1] == 'r3+0x40' and k[2] == 64 and k[3] == 0x1F00 for k in acc['runs']), 'matrix run not found'
    assert acc['buckets'][2]['draws'] == 90 and acc['buckets'][0x10]['draws'] == 75, dict(acc['buckets'])
    dt = acc['deltas'][0x00664B54]
    assert dt['draws'] == 2 * 29 * 3, dt['draws']                     # pairs inside each run, 2 tie runs x 3 frames
    assert set(dt['slots']) <= set(range(0x20, 0x26)) and dt['max_slots'] <= 6, dict(dt['slots'])
    assert dt['regs'][0x1680] > 0 and 0x1F00 not in dt['regs'] and 0x1824 not in dt['regs']
    assert acc['deltas'][0x00ADEC40]['draws'] == 24 * 3
    dm = acc['deltas'][0x0069B894]
    assert dm['draws'] == 9 * 3 and set(dm['slots']) == {24, 25, 26} and dm['const_sig']['c[24..26]'] == 27, (dict(dm['slots']), dict(dm['const_sig']))
    assert sum(1 for (f, v, em, r3), bs in acc['mesh_buckets'].items() if em == 0x00664B54 and bs == {2, 0x13}) == 30 * 3
    assert all(acc['total_draws'][f] == expect[f] for f in expect)
    assert acc['patched'][2] == 3 and acc['patched'][0x10] == 3
    assert acc['idx_dma'][0x00ADEC40][0x10] == 75 and acc['prims'][0x00664B54][5] == 180
    assert len(acc['views']) == 3 and all(v['kicks'] == [(0x00F00000, 3, 0x00F10000)] for v in acc['views'].values())
    assert len(acc['kicks_outside']) == 3
    rep = open(os.path.join(d, 'fifodiff_report.md'), encoding='utf-8').read()
    assert 'VERTEX_DATA_ARRAY_OFFSET[0]' in rep and '| 0x02 |' in rep and 'r3->[0x20]+0x08' in rep
    assert '| 0x13 | 0x202 | ? | ? | 90 |' in rep, rep[rep.find('Depth state'):]
    assert '## 7. State deltas' in rep and '| 00664B54 ties | 0x02, 0x13 | 90 |' in rep, rep[rep.find('## 7'):rep.find('## 6. Emitter')]
    shutil.rmtree(d)
    print('selftest OK')


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('dir', nargs='?', default=os.path.join('logs', 'fifodiff'))
    ap.add_argument('--min-count', type=int, default=20)
    ap.add_argument('--min-ratio', type=float, default=0.9)
    ap.add_argument('--selftest', action='store_true')
    a = ap.parse_args()
    if a.selftest: selftest()
    else: run(a.dir, a.min_count, a.min_ratio)


if __name__ == '__main__':
    main()
