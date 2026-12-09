"""Decode the FIFO words of a harness frame (out\\fifodiff_f<k>.bin), optionally an EA window, plus its ncs draw lines.
usage: dump_fifo.py <out dir> <frame> [lo_ea hi_ea]"""
import struct
import sys

d, k = sys.argv[1], int(sys.argv[2])
lo, hi = (int(sys.argv[3], 16), int(sys.argv[4], 16)) if len(sys.argv) > 4 else (0, 1 << 32)
raw = open(f'{d}\\fifodiff_f{k:06d}.bin', 'rb').read()
o, data, put0 = 20, b'', 0
while o < len(raw):
    t, ln = struct.unpack_from('<2I', raw, o)
    p = raw[o + 8:o + 8 + ln]
    o += 8 + ln
    if t == 4 and struct.unpack_from('<6I', p)[2] == 2:
        put0, data = struct.unpack_from('<I', p)[0], p[24:]
w = struct.unpack('>%dI' % (len(data) // 4), data)
i, nd = 0, 0
while i < len(w):
    h, ea = w[i], put0 + 4 * i
    if h & 3 or (h & 0xE0000003) == 0x20000000 or (h & 0xFFFF0003) == 0x20000:
        if lo <= ea < hi:
            print('%08X  CTL %08X' % (ea, h))
        i += 1
        continue
    m, n = h & 0x1FFC, (h >> 18) & 0x7FF
    if m == 0x1808 and n == 1 and i + 1 < len(w) and w[i + 1]:
        if lo <= ea < hi:
            print('---- fifo draw %d' % nd)
        nd += 1
    if lo <= ea < hi:
        print('%08X  %04X x%d: %s' % (ea, m, n, ' '.join('%08X' % x for x in w[i + 1:i + 1 + n][:8])))
    i += 1 + n
