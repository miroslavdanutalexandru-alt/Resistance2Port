/* ncs_harness cases: mobys / guppies (native-re, NATIVE_RE §9.15+). Included by ncs_harness.cpp before main(); frames 100-199 (ties 20-59, guppy 200-299, shrubs 300-399, misc 400-499). */

/* ------------------------------------------------------------------ mobys (0069C6C4 -> 0069B894, NATIVE_RE 9.15) */
enum : uint32_t {
    MT = 0xE8000,                       /* the moby TOC: [R2 - 0x6E18] */
    MOB = 0x120000, MV0 = MOB, MV1 = MOB + 0x400, MQ = MOB + 0x800, MP50 = MOB + 0x840, MFPH = MOB + 0x900,
    MMATP = MOB + 0xA00, MVA = MOB + 0xB00, MVPT = MOB + 0x1000, MQA = MOB + 0x1400, MQG = MOB + 0x1600,
    MHOLD = MOB + 0x1800, MQBUF = MOB + 0x2000, MGBUF = MOB + 0x20000, MMESH = MOB + 0x40000, MINST = MOB + 0x50000,
    MW = MOB + 0x58000, MBONE = MOB + 0x60000, MLIST = MOB + 0x70000, MCACHE = MOB + 0x78000,
    SEGTOP = 0x03000000, SEGPRE = 0x03100000,
};

static void moby_common(uint32_t qa, uint32_t qg, uint32_t emitter = 0x0069C6C4u)
{
    common(emitter, false);
    W32(R2 - 0x6E18, MT);
    W32(MT - 0x7FFC, GCTXP);
    W32(MT - 0x7F24, MFPH); W32(MFPH + 0x128, fpobj(2, 12)); W32(MFPH + 0x34, fpobj(3, 12));
    W32(MT - 0x7F20, MMATP); W32(MMATP, MAT);
    W32(MT - 0x7F1C, MVA);
    for (uint32_t t = 0; t < 2; t++) {   /* (n, tab) at +0x60/+0x64 (md 0) and +0x68/+0x6C */
        const uint32_t tab = MVA + 0x100 + t * 0x40, n = 2 + 2 * t;
        W32(MVA + 0x60 + 8 * t, n); W32(MVA + 0x64 + 8 * t, tab);
        for (uint32_t j = 0; j < n; j++) { W8(tab + 4 * j, j); W8(tab + 4 * j + 1, 2 + j + t); W8(tab + 4 * j + 2, 3); W8(tab + 4 * j + 3, 0x14 + 8 * t); }
    }
    static const uint32_t ids[3] = {9, 33, 60};
    W32(MT - 0x7F18, MVPT);
    for (uint32_t i = 0; i < 8; i++) W32(MVPT + (0x7C + i) * 4, vpobj(i < 4 ? 8 + i : i, 5 + i, 1 + i % 3, ids));
    W32(MT - 0x7F34, fbits(0.5f));
    /* views: [[T-0x7F50]] + 0x10 (restore) / + 0x14 (first-person swap) */
    W32(MT - 0x7F50, MP50); W32(MP50, MQ); W32(MQ + 0x10, MV0); W32(MQ + 0x14, MV1);
    const uint32_t vv[2][5] = {{0, 0, 1280, 720, fbits(0.75f)}, {100, 51, 641, 359, fbits(0.25f)}};
    for (uint32_t v = 0; v < 2; v++) {
        const uint32_t V = v ? MV1 : MV0;
        W32(V + 0x20, vv[v][0]); W32(V + 0x24, vv[v][1]); W32(V + 0x30, vv[v][2]); W32(V + 0x34, vv[v][3]); W32(V + 0x38, vv[v][4]);
        for (uint32_t w = 0; w < 16; w++) W32(V + 0x180 + 4 * w, fbits(0.5f * w - 3.0f + v));
    }
    /* igMobyConst queues {count, base}, the segment ring holder (grows down), io base (IOB+4 = 0), FIFO room */
    W32(MT - 0x7FF8, MQA); W32(MQA + 0x104, qa); W32(MQA + 0x108, MQBUF);
    W32(MT - 0x7F3C, MQG); W32(MQG + 0x58, qg); W32(MQG + 0x5C, MGBUF);
    W32(MT - 0x7F40, MHOLD); W32(MHOLD, SEGTOP);
    W32(MT - 0x7F38, IOB);
    W32(MT - 0x7F44, ROOM); W32(MT - 0x7F48, ROOM + 0x10); W32(MT - 0x7F4C, ROOM + 0x100);
    for (uint32_t b = 0; b < 16; b++)
        for (uint32_t w = 0; w < 12; w++) W32(MBONE + 0x30 * b + 4 * w, fbits(0.0625f * w + b));
}

/* moby mesh k: ib, vertex offset, material, bones (0: rigid), md, cache slot, LOD ranges */
static uint32_t mmesh(uint32_t k, uint32_t mat, uint32_t nb, uint32_t md, uint32_t slot, uint32_t cnt0)
{
    const uint32_t m = MMESH + k * 0x100;
    W32(m, IB + k * 0x8000); W32(m + 4, 0x1000u * k + 0x40);
    W16(m + 8, mat); W8(m + 0xC, nb); W8(m + 0xD, md); W8(m + 0xE, slot);
    for (uint32_t l = 0; l < 4; l++) { W16(m + 0x10 + 4 * l, 0x40 * l + k); W16(m + 0x12 + 4 * l, cnt0 + 3 * l); }
    if (nb) {
        const uint32_t list = MLIST + k * 0x40;
        for (uint32_t i = 0; i < nb; i++) W16(list + 2 * i, (i * 5 + k) % 16);
        W32(m + 0x20, list);
    } else W32(m + 0x20, 0);
    return m;
}

/* moby instance k (+ its W record word block): c18 words, bone base, vertex base (bit 31 location), index, cache table */
static uint32_t minst(uint32_t k, bool loc, bool cache, bool vpswap, uint32_t skin)
{
    const uint32_t a = MINST + k * 0x100, w = MW + k * 0x40;
    for (uint32_t i = 0; i < 4; i++) W32(a + 4 * i, fbits(2.0f * k + 0.5f * i));
    W32(a + 0x10, MBONE + 0x30 * (k % 3));
    W32(a + 0x14, (loc ? 0x80000000u : 0u) | (0x00200000u + k * 0x10000));
    W32(a + 0x18, (k & 1 ? 0x80000000u : 0u) | (k & 2 ? 0x60000000u : 0u) | (0x00380000u + k * 0x1000));
    W32(a + 0x1C, cache ? MCACHE + k * 0x40 : 0);
    W32(w, a); W16(w + 4, vpswap ? 0x8000 : 0x0123); W32(w + 0x18, skin);
    return w;
}

static void mrecs(uint32_t rec0, const std::vector<std::pair<uint32_t, uint32_t>>& v)   /* (mesh | lod, W) */
{
    for (size_t i = 0; i < v.size(); i++) {
        const uint32_t r = RECS + (uint32_t)i * 0x10;
        W16(r, i ? 0x55 : rec0); W32(r + 4, v[i].first); W32(r + 8, v[i].second);
    }
}

/* the igMobyConst SPU job's work, after the callback: every queued {n, list, src, dest} gets its 0x341EFC blocks */
static uint32_t g_mqa0 = 0;
static void moby_spu_fill()
{
    for (uint32_t e = g_mqa0; e < R32(MQA + 0x104); e++) {
        const uint32_t q = MQBUF + 0x10 * e, n = R32(q), list = R32(q + 4), src = R32(q + 8);
        uint32_t d = R32(q + 0xC);
        for (uint32_t i = 0; i < n; i++, d += 0x38) {
            W32(d, hdr(0x1EFC, 13)); W32(d + 4, 0x20 + 3 * i);
            const uint32_t b = src + 0x30 * (uint32_t)vm_read16(list + 2 * i);
            for (uint32_t w = 0; w < 12; w++) W32(d + 8 + 4 * w, R32(b + 4 * w));
        }
        for (; d & 0xF; d += 4) W32(d, 0);
    }
}
static bool moby_cases()
{
    bool ok = true;
    int k = 100;
    /* moby 0x30, SPU bone path (queue has room; the harness fills the blocks after the callback as igMobyConst):
       rigid, material / 183C / md / VP / location changes, the first-person viewport swap and restore, a skinned mesh
       with an odd bone count (pad words), an instance drawn twice (the second CALLs the slot built by the first), a
       cache slot prebuilt "earlier" (same words), a > 256-index LOD */
    {
        vm_reset(); moby_common(5, 0);
        g_mqa0 = 5; g_after = moby_spu_fill;
        const uint32_t M0 = mmesh(0, 1, 0, 0, 0, 0x24), M1 = mmesh(1, 1, 0, 1, 1, 0x30), M2 = mmesh(2, 2, 5, 1, 0, 0x60);
        const uint32_t M3 = mmesh(3, 3, 0, 0, 2, 600), M4 = mmesh(4, 0, 4, 0, 3, 0x18);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), W1 = minst(1, true, false, true, 0xFFFFFFFFu);
        const uint32_t W2 = minst(2, true, true, false, 0xFFFFFFFFu), W3 = minst(3, false, true, false, 0xFFFFFFFFu);
        const uint32_t W4 = minst(4, false, true, true, 0xFFFFFFFFu);
        /* slots built in an earlier bucket, with words a rebuild would not give (the CALL replays them as built):
           instance 3 slot 2, CPU path (rigid block); instance 0 slot 3, SPU path (zero pad, then igMobyConst's blocks:
           those may be in flight at callback time, so the model takes them from the source: M4's list, 4 bones) */
        {
            const uint32_t i3 = R32(W3), i0 = R32(W0);
            uint32_t a = SEGPRE;
            auto put = [&](uint32_t v) { W32(a, v); a += 4; };
            put(hdr(0x1EFC, 5)); put(0x12); for (uint32_t i = 0; i < 4; i++) put(fbits(99.0f + i));
            put(hdr(0x1EFC, 13)); put(0x20); for (uint32_t i = 0; i < 12; i++) put(0x40000000u + i * 0x1111);
            put(hdr(0x1738, 1)); put(0x00ABC040u);
            put(hdr(0x181C, 2)); put(0x00123400u); put(0x11u);
            put(0x00020000u);
            W32(R32(i3 + 0x1C) + 4 * 2, SEGPRE | 0x80000000u);
            a = SEGPRE + 0x400;
            put(hdr(0x1EFC, 5)); put(0x12); for (uint32_t i = 0; i < 4; i++) put(fbits(-5.0f - i));
            put(0); put(0);
            for (uint32_t b = 0; b < 4; b++) {
                put(hdr(0x1EFC, 13)); put(0x20 + 3 * b);
                const uint32_t s = R32(i0 + 0x10) + 0x30 * (uint32_t)vm_read16(R32(M4 + 0x20) + 2 * b);
                for (uint32_t i = 0; i < 12; i++) put(R32(s + 4 * i));
            }
            put(hdr(0x1738, 1)); put(0x00DEF040u);
            put(hdr(0x181C, 2)); put(0x00222200u); put(0x10u);
            put(0x00020000u);
            W32(R32(i0 + 0x1C) + 4 * 3, (SEGPRE + 0x400) | 0x80000000u);
        }
        mrecs(0x3, {{M0 | 0, W0}, {M1 | 1, W1}, {M2 | 0, W2}, {M0 | 2, W0}, {M3 | 3, W3}, {M3 | 0, W1}, {M4 | 1, W4},
                    {M2 | 1, W1}, {M4 | 0, W0}});
        ok &= run(k++, 0x0069C6C4u, 0x30, 9);
    }
    /* moby 0x30, CPU bone path (both queues full: the leaf writes the blocks itself), a guppy (skin != -1: on the CPU path
       its list is the mesh's), rec0 == 0xE (VP table + 2) */
    {
        vm_reset(); moby_common(0x1000, 0x1000);
        const uint32_t M0 = mmesh(0, 2, 3, 1, 0, 0x21), M1 = mmesh(1, 5, 6, 0, 1, 0x101), M2 = mmesh(2, 5, 0, 1, 0, 0x30);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), W1 = minst(1, true, false, true, 0x00000007u);
        const uint32_t W2 = minst(2, false, true, true, 0xFFFFFFFFu);
        mrecs(0xE, {{M0 | 1, W0}, {M1 | 0, W1}, {M2 | 2, W2}, {M0 | 0, W2}, {M1 | 3, W0}});
        ok &= run(k++, 0x0069C6C4u, 0x30, 5);
    }
    /* moby 0x48 depth prepass: phase 1 (no tex 0, masks 1 / 7, VP + 0x7C; material / 183C / md / location changes, vpswap),
       the switch at a mesh with +0x25 != 0 whose md equals the previous one (tracker reset: formats + VP again), then
       phase 2 (tex 0, masks 3 / 0xF, VP + 0x80) including a +0x25 == 0 mesh and a cached slot reuse */
    {
        vm_reset(); moby_common(7, 0, 0x0069C200u);
        g_mqa0 = 7; g_after = moby_spu_fill;
        const uint32_t M0 = mmesh(0, 1, 0, 0, 0, 0x24), M1 = mmesh(1, 2, 0, 1, 1, 0x30), M2 = mmesh(2, 2, 3, 0, 2, 0x60);
        const uint32_t M3 = mmesh(3, 3, 0, 1, 0, 0x2A), M4 = mmesh(4, 4, 5, 1, 3, 0x105);
        W8(M2 + 0x25, 1); W8(M4 + 0x25, 2);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), W1 = minst(1, true, false, true, 0xFFFFFFFFu);
        const uint32_t W2 = minst(2, true, true, false, 0xFFFFFFFFu), W3 = minst(3, false, true, true, 0xFFFFFFFFu);
        mrecs(0x0, {{M0 | 0, W0}, {M1 | 1, W1}, {M0 | 2, W2}, {M2 | 0, W0}, {M3 | 3, W3}, {M2 | 1, W0}, {M4 | 0, W2},
                    {M3 | 0, W1}});
        ok &= run(k++, 0x0069C200u, 0x48, 8);
    }
    /* 0x48 with the switch at record 0, skinned meshes on full queues (CPU bone path) */
    {
        vm_reset(); moby_common(0x1000, 0x1000, 0x0069C200u);
        const uint32_t M0 = mmesh(0, 5, 4, 1, 0, 0x33), M1 = mmesh(1, 6, 2, 0, 1, 0x21);
        W8(M0 + 0x25, 1);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), W1 = minst(1, true, true, true, 0xFFFFFFFFu);
        mrecs(0x0, {{M0 | 0, W0}, {M1 | 1, W1}, {M0 | 2, W1}, {M1 | 0, W0}});
        ok &= run(k++, 0x0069C200u, 0x48, 4);
    }
    return ok;
}
