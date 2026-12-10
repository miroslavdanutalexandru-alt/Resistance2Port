"""Minimal linear AVM1 (Flash ActionScript 2) emulator: recovers literal arrays/objects assigned to
variables/members in a Scaleform .swf/.gfx (enough for Insomniac menu data tables)."""
import struct
from common import swf_body


def _tags(d, o, end):
    while o + 2 <= end:
        h = d[o] | (d[o + 1] << 8)
        o += 2
        tag, ln = h >> 6, h & 63
        if ln == 63:
            ln = struct.unpack_from("<I", d, o)[0]
            o += 4
        yield tag, o, ln
        if tag == 0:
            break
        o += ln


def action_blocks(swf):
    d = swf_body(swf)
    nb = d[8] >> 3
    start = 8 + (5 + 4 * nb + 7) // 8 + 4

    def walk(o, end):
        for tag, p, ln in _tags(d, o, end):
            if tag == 12:
                yield d[p:p + ln]
            elif tag == 59:
                yield d[p + 2:p + ln]
            elif tag == 39:
                yield from walk(p + 4, p + ln)
    yield from walk(start, len(d))


def run(code, assigns):
    pool, st = [], []
    o = 0

    def pop():
        return st.pop() if st else None
    while o < len(code):
        op = code[o]
        o += 1
        ln = 0
        if op >= 0x80:
            ln = struct.unpack_from("<H", code, o)[0]
            o += 2
        a = code[o:o + ln]
        if op == 0x88:
            n = struct.unpack_from("<H", a, 0)[0]
            pool, q = [], 2
            for _ in range(n):
                e = a.index(0, q)
                pool.append(a[q:e].decode("latin-1"))
                q = e + 1
        elif op == 0x96:
            q = 0
            while q < len(a):
                t = a[q]
                q += 1
                if t == 0:
                    e = a.index(0, q)
                    st.append(a[q:e].decode("latin-1"))
                    q = e + 1
                elif t == 1:
                    st.append(struct.unpack_from("<f", a, q)[0]); q += 4
                elif t in (2, 3):
                    st.append(None)
                elif t == 4:
                    st.append(("reg", a[q])); q += 1
                elif t == 5:
                    st.append(bool(a[q])); q += 1
                elif t == 6:
                    hi, lo = struct.unpack_from("<II", a, q)
                    st.append(struct.unpack("<d", struct.pack("<II", lo, hi))[0]); q += 8
                elif t == 7:
                    st.append(struct.unpack_from("<i", a, q)[0]); q += 4
                elif t == 8:
                    st.append(pool[a[q]] if a[q] < len(pool) else None); q += 1
                elif t == 9:
                    k = struct.unpack_from("<H", a, q)[0]
                    st.append(pool[k] if k < len(pool) else None); q += 2
                else:
                    break
        elif op == 0x42:
            n = pop()
            n = int(n) if isinstance(n, (int, float)) else 0
            st.append([pop() for _ in range(n)])
        elif op == 0x43:
            n = pop()
            n = int(n) if isinstance(n, (int, float)) else 0
            obj = {}
            for _ in range(n):
                v = pop()
                obj[str(pop())] = v
            st.append(obj)
        elif op in (0x1D, 0x3C):
            v = pop()
            k = pop()
            assigns.append((str(k), v))
        elif op == 0x4F:
            v = pop()
            k = pop()
            obj = pop()
            assigns.append((f"{obj}.{k}" if isinstance(obj, str) else str(k), v))
        elif op == 0x1C:
            st.append(str(pop()))
        elif op == 0x4E:
            k = pop()
            obj = pop()
            st.append(f"{obj}.{k}")
        elif op == 0x17:
            pop()
        elif op == 0x4C:
            if st:
                st.append(st[-1])
        o += ln


def swf_assignments(swf):
    out = []
    for code in action_blocks(swf):
        try:
            run(code, out)
        except Exception:
            pass
    return out
