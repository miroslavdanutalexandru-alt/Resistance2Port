"""Mutation check for the offline NCS harness (NATIVE_PUSH): break one emitted token field at a time in out\\ncs_f*.txt
and require word_oracle.py to reject the frame. Per frame and per field key (register, constant, vpw, draw range), the
mutated draw is the last one where that key's value changed (draw 0 if it never did), so per-record and on-change
emission are both exercised.
usage: mutate.py <word_oracle.py> <out dir> <scratch dir> [--frames 3,4,...]"""
import os, re, shutil, subprocess, sys

def flip(key, val):
    if key == 'draw':        # draw=PP:I:first+count[,...]: shift the first range's count
        m = re.match(r'(.*?\+)(\d+)(.*)', val)
        if not m:            # no index range (zero-count draw, "PP:I:-"): add one
            return val[:val.rindex(':') + 1] + '0+1'
        return m.group(1) + str(int(m.group(2)) + 1) + m.group(3)
    if key == 'vpw':
        n, h = val.split(':')
        return n + ':' + '%08X' % (int(h, 16) ^ 1)
    parts = val.split(',')
    parts[0] = '%08X' % (int(parts[0], 16) ^ 0x10)
    return ','.join(parts)

def main():
    oracle, out, scratch = sys.argv[1:4]
    if not os.path.isfile(oracle):
        sys.exit('oracle not found: ' + oracle)
    frames = None
    if '--frames' in sys.argv:
        frames = {int(x) for x in sys.argv[sys.argv.index('--frames') + 1].split(',')}
    os.makedirs(scratch, exist_ok=True)
    total = caught = 0
    missed = []

    def judge(k, name, text):
        for f in os.listdir(scratch):
            os.remove(os.path.join(scratch, f))
        shutil.copy(os.path.join(out, 'fifodiff_f%s.bin' % k), scratch)
        open(os.path.join(scratch, name), 'w').write(text)
        return subprocess.run([sys.executable, oracle, scratch, '--out', os.path.join(scratch, 'r.txt')],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode
    for name in sorted(os.listdir(out)):
        m = re.match(r'ncs_f(\d+)\.txt$', name)
        if not m or (frames is not None and int(m.group(1)) not in frames):
            continue
        k = m.group(1)
        lines = open(os.path.join(out, name)).read().splitlines()
        if judge(k, name, '\n'.join(lines) + '\n'):
            sys.exit('baseline frame %s does not pass the oracle' % k)
        dl = [i for i, l in enumerate(lines) if l.startswith('d ')]
        # TRUNC (the callback stopped early): only the draws present in the FIFO are judged, mutate within those
        t = re.search(r'\| (\d+)/(\d+) \|.*TRUNC', open(os.path.join(scratch, 'r.txt')).read())
        if t:
            dl = dl[:int(t.group(2))]
        last = {}
        prev = {}
        for i in dl:
            for t in lines[i].split()[2:]:
                if '=' not in t:
                    continue
                key, val = t.split('=', 1)
                if key in ('unp', 'unk'):
                    continue
                if prev.get(key) != val or key not in last:
                    last[key] = i
                prev[key] = val
        for key, i in sorted(last.items()):
            toks = lines[i].split(' ')
            for j, t in enumerate(toks):
                if t.startswith(key + '='):
                    toks[j] = key + '=' + flip(key, t.split('=', 1)[1])
            mut = list(lines); mut[i] = ' '.join(toks)
            total += 1
            if judge(k, name, '\n'.join(mut) + '\n'):
                caught += 1
            else:
                missed.append('f%s %s (draw line %d)' % (k, key, dl.index(i)))
    for x in missed:
        print('MISSED', x)
    print('mutations caught %d / %d' % (caught, total))
    return 0 if caught == total else 1

if __name__ == '__main__':
    sys.exit(main())
