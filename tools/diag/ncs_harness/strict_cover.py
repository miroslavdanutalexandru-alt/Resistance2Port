"""Strict coverage for harness frames (NATIVE_RE 13): every NV4097 register / constant component the guest wrote
inside a callback range before draw k must be tokened by descriptor draw k (word_oracle only judges tokens that are
present, and catches missing ones only when they change against draw 0 of the same run).
Exempt: SKIP methods, 0x1EFC, the VP program words when vpw= is present, and the UNP_SET registers once a draw at
or before k carried unp=flags.
usage: strict_cover.py <out dir> <oracle dir> [min frame]"""
import importlib.util
import os
import sys

# run_harness.ps1's patched oracle copy (unk=seg, UNP_SET 0x1840-0x187F) when it made one, as the harness judges with it
_loc = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'gen', 'word_oracle_local.py')
if os.path.exists(_loc):
    _spec = importlib.util.spec_from_file_location('word_oracle', _loc)
    wo = importlib.util.module_from_spec(_spec)
    _spec.loader.exec_module(wo)
else:
    sys.path.insert(0, sys.argv[2])
    import word_oracle as wo  # noqa: E402

d, lo = sys.argv[1], int(sys.argv[3]) if len(sys.argv) > 3 else 400
bad = total = 0
for frame, cbs in sorted(wo.read_frames(d).items()):
    if frame < lo:
        continue
    runs = wo.read_ncs(os.path.join(d, f'ncs_f{frame:06d}.txt'))
    for seq, cb in sorted(cbs.items()):
        draws, _ = wo.fifo_draws(cb)
        nd_all = runs[seq]['d']
        unp = False
        for k, fd in enumerate(draws):
            total += 1
            nd = nd_all.get(k)
            unp = unp or (nd is not None and nd['unp'])
            miss = []
            for m in sorted(fd.regs):
                if m in wo.SKIP or m == wo.TC_LOAD or m in nd['regs']:
                    continue
                if nd['vpw'] is not None and wo.VP_BASE <= m < wo.VP_END:
                    continue
                if unp and wo.unpredicted_reg(m):
                    continue
                miss.append(f'{m:04X}')
            for c, vec in sorted(fd.consts.items()):
                if nd.get('unk'):  # unk=seg: the draw's constants come from a segment the model cannot know
                    break
                for i, x in enumerate(vec):
                    if x is not None and (c not in nd['consts'] or nd['consts'][c][i] is None):
                        miss.append(f'c{c}.{"xyzw"[i]}')
            if fd.vp is not None and nd['vpw'] is None:
                miss.append('vpw')
            if miss:
                bad += 1
                print(f'frame {frame} seq {seq} draw {k}: untokened {" ".join(miss)}')
print(f'strict cover: {total - bad}/{total} draws fully tokened (frames >= {lo})')
sys.exit(1 if bad else 0)
