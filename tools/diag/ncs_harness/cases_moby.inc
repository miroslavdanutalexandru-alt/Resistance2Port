/* ncs_harness cases: mobys / guppies (native-re, NATIVE_RE §9.15+). Included by ncs_harness.cpp before main(); frames 100-199 (ties 20-59, guppy 200-299, shrubs 300-399, misc 400-499). */
#include <array>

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
/* occurrences of a token in frame k's ncs file */
static int moby_tok(uint32_t k, const char* t)
{
    char path[600];
    snprintf(path, sizeof path, "%s\\ncs_f%06u.txt", g_dir, k);
    FILE* f = fopen(path, "rb");
    if (!f) return -1;
    std::string s;
    char b[4096];
    for (size_t r; (r = fread(b, 1, sizeof b, f)) > 0;) s.append(b, r);
    fclose(f);
    int n = 0;
    for (size_t p = s.find(t); p != std::string::npos; p = s.find(t, p + 1)) n++;
    return n;
}
static bool moby_expect(uint32_t k, const char* t, int want)
{
    const int n = moby_tok(k, t);
    if (n == want) return true;
    fprintf(stderr, "harness: frame %u: %d x '%s', expected %d\n", k, n, t, want);
    return false;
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
    /* moby 0x06 main (0069CAEC): 005A3264 prologue, c25..27 from rec0+0xC, f changes (VP / FP / formats with the mask of
       f&7; an md change without an f change keeps the formats), material changes gated by the record's f (tex 0 on f&8,
       tex 1 on !(f&2), tex 2 / 3 + c21 on !(f&4)), the same material under a new f (no tex / c24 work), c24 = mat+0x38 *
       [T-0x7F14], 183C, c16 = mesh+0x30 per record, vpswap, locations */
    auto m06_setup = [&](uint32_t qa) {
        vm_reset(); moby_common(qa, 0, 0x0069CAECu);
        W32(R2 - 0x6FF0, TOC);   /* 005A3264: gctx = [[[R2-0x6FF0] - 0x8000]] */
        const uint32_t MMASK = MOB + 0x1700, MC25 = MOB + 0x1780;
        W32(MT - 0x8000, MMASK);
        static const uint32_t mk[8] = {3, 1, 0xF, 7, 5, 0xB, 2, 0xD};
        for (uint32_t i = 0; i < 8; i++) W32(MMASK + 0x10 + 4 * i, mk[i]);
        for (uint32_t w = 0; w < 12; w++) W32(MC25 + 4 * w, fbits(0.375f * w - 1.0f));
        W32(MT - 0x7F14, fbits(1.5f));
        static const uint32_t ids[3] = {9, 33, 60};
        for (uint32_t i = 0; i < 8; i++) W32(MVPT + 0x298 + 4 * i, vpobj(12 + i, 4 + i % 3, 1 + i % 3, ids));
        for (uint32_t i = 0; i < 8; i++) W32(MFPH + 0x900 + 8 * i, fpobj(4 + i % 3, i == 5 ? 0 : 12));
        return MC25;
    };
    auto m06_mesh = [&](uint32_t kk, uint32_t mat, uint32_t nb, uint32_t md, uint32_t slot, uint32_t cnt0) {
        const uint32_t m = mmesh(kk, mat, nb, md, slot, cnt0);
        for (uint32_t w = 0; w < 4; w++) W32(m + 0x30 + 4 * w, fbits(0.25f * w + kk));
        return m;
    };
    auto m06_recs = [&](uint32_t c25, const std::vector<std::array<uint32_t, 3>>& v) {   /* (f, mesh | lod, W) */
        for (size_t i = 0; i < v.size(); i++) {
            const uint32_t r = RECS + (uint32_t)i * 0x10;
            W16(r, 0x55); W16(r + 2, v[i][0] << 12 | 0x123); W32(r + 4, v[i][1]); W32(r + 8, v[i][2]);
            W32(r + 0xC, i ? 0xDEAD0000u : c25);
        }
    };
    {
        const uint32_t C25 = m06_setup(9);
        g_mqa0 = 9; g_after = moby_spu_fill;
        const uint32_t M0 = m06_mesh(0, 1, 0, 0, 0, 0x24), M1 = m06_mesh(1, 2, 0, 1, 1, 0x30), M2 = m06_mesh(2, 2, 3, 0, 2, 0x60);
        const uint32_t M3 = m06_mesh(3, 3, 0, 1, 0, 0x2A), M4 = m06_mesh(4, 5, 5, 0, 3, 0x105);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), W1 = minst(1, true, false, true, 0xFFFFFFFFu);
        const uint32_t W2 = minst(2, true, true, false, 0xFFFFFFFFu), W3 = minst(3, false, true, true, 0xFFFFFFFFu);
        m06_recs(C25, {{8, M0 | 0, W0}, {8, M1 | 1, W1}, {0, M2 | 0, W2}, {0, M2 | 2, W0}, {0xE, M3 | 3, W3},
                       {6, M4 | 0, W1}, {9, M4 | 1, W2}, {4, M0 | 0, W0}, {2, M1 | 0, W3}, {0xD, M3 | 1, W1}});
        ok &= run(k++, 0x0069CAECu, 0x06, 10);
    }
    /* TRUNC: the per-record room check (end [[T-0x7F44]+4] - live put [[[T-0x7F4C] + 4*[[T-0x7F48]+0x70]]+8] < 0x8000)
       stops the callback early; the prediction is not cut, the guest's draws must be an exact prefix (word_oracle TRUNC) */
    auto trunc_room = [&](uint32_t slack) { W32(ROOM + 0x100, GCTX); W32(ROOM + 4, R32(GCTX + 8) + 0x8000 + slack); };
    {   /* 0x06, stops mid-run after a material / f change */
        const uint32_t C25 = m06_setup(0x1000);
        const uint32_t M0 = m06_mesh(0, 1, 2, 0, 0, 0x24), M1 = m06_mesh(1, 4, 0, 1, 1, 0x30);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), W1 = minst(1, true, true, true, 0xFFFFFFFFu);
        m06_recs(C25, {{8, M0 | 0, W0}, {0, M1 | 1, W1}, {4, M0 | 2, W1}, {8, M1 | 0, W0}, {2, M0 | 1, W0}});
        trunc_room(0x300);
        ok &= run(k++, 0x0069CAECu, 0x06, 5);
    }
    {   /* 0x30, no room at record 0: no draws */
        vm_reset(); moby_common(0x1000, 0x1000);
        const uint32_t M0 = mmesh(0, 2, 3, 1, 0, 0x21), M1 = mmesh(1, 5, 0, 0, 1, 0x30);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), W1 = minst(1, true, false, true, 0xFFFFFFFFu);
        mrecs(0x3, {{M0 | 1, W0}, {M1 | 0, W1}, {M0 | 0, W1}});
        trunc_room(0);
        ok &= run(k++, 0x0069C6C4u, 0x30, 3);
    }
    for (uint32_t f = 100; f < 105; f++) ok &= moby_expect(f, "unk=seg", 0);
    /* review 885e8d8: an SPU-path slot built earlier whose bone area (still in flight at callback time) holds a stale
       1738 / 181C / RETURN tail from old ring memory: the tail is taken only at ea + 0x20 + align16(n * 0x38) (n of the
       mesh drawn); the harness's igMobyConst stand-in overwrites the area after the callback. The same slot reused by
       a mesh with fewer bones: no tail at its position, the draw is unknown (unk=seg, R2NV_D_CINC), not rebuilt */
    {
        vm_reset(); moby_common(1, 0);
        g_mqa0 = 0; g_after = moby_spu_fill;
        const uint32_t M0 = mmesh(0, 1, 3, 0, 0, 0x24), M1 = mmesh(1, 2, 2, 1, 0, 0x30);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), i0 = R32(W0);
        const uint32_t ea = SEGPRE + 0x800;
        uint32_t a = ea;
        auto put = [&](uint32_t v) { W32(a, v); a += 4; };
        put(hdr(0x1EFC, 5)); put(0x12); for (uint32_t i = 0; i < 4; i++) put(fbits(7.0f + i));
        put(0); put(0);
        put(hdr(0x1738, 1)); put(0x00BAD040u); put(hdr(0x181C, 2)); put(0x00BAD000u); put(0x10u); put(0x00020000u);
        a = ea + 0x20 + 0xB0;   /* align16(3 * 0x38) */
        put(hdr(0x1738, 1)); put(0x00F00040u);
        put(hdr(0x181C, 2)); put(0x00333300u); put(0x11u);
        put(0x00020000u);
        W32(MQBUF, 3); W32(MQBUF + 4, R32(M0 + 0x20)); W32(MQBUF + 8, R32(i0 + 0x10)); W32(MQBUF + 0xC, ea + 0x20);
        W32(R32(i0 + 0x1C), ea | 0x80000000u);
        mrecs(0x3, {{M0 | 0, W0}, {M1 | 1, W0}, {M0 | 2, W0}});
        ok &= run(k, 0x0069C6C4u, 0x30, 3);
        ok &= moby_expect(k, "1738=00F00040", 2) && moby_expect(k, "unk=seg", 2) && moby_expect(k, "BAD", 0);   /* 2: c41+ of the rejected CALL stay unknown */
        k++;
    }
    /* the leaf's own room check (dec22.c:94-103): room <= size + 0x8440 skips the segment build and the CALL, leaves the
       slot 0, and still draws. Room at callback start just above the limit: the model cannot tell build from skip
       (uncertain: unk=seg; a later reuse of the slot stays unknown), the guest's draws a prefix */
    {
        vm_reset(); moby_common(0x1000, 0x1000);
        const uint32_t M0 = mmesh(0, 2, 0, 1, 0, 0x21), M1 = mmesh(1, 5, 0, 0, 1, 0x30);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), W1 = minst(1, true, true, true, 0xFFFFFFFFu);
        mrecs(0x3, {{M0 | 1, W0}, {M1 | 0, W1}, {M0 | 0, W0}});
        trunc_room(0x480 + 0x100);
        ok &= run(k, 0x0069C6C4u, 0x30, 3);
        ok &= moby_expect(k, "unk=seg", 3);
        k++;
    }
    {   /* the same window resolved the other way by the guest (enough room left at the leaf: it builds and CALLs) */
        vm_reset(); moby_common(0x1000, 0x1000);
        const uint32_t M0 = mmesh(0, 2, 0, 1, 0, 0x21), M1 = mmesh(1, 5, 0, 0, 1, 0x30);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), W1 = minst(1, true, true, true, 0xFFFFFFFFu);
        mrecs(0x3, {{M0 | 1, W0}, {M1 | 0, W1}, {M0 | 0, W0}});
        trunc_room(0x480 + 0x700);
        ok &= run(k, 0x0069C6C4u, 0x30, 3);
        ok &= moby_expect(k, "unk=seg", 3);
        k++;
    }
    /* room at or under the limit: a certain skip, modelled exactly (no CALL, no segment words; a rigid mesh) */
    {
        vm_reset(); moby_common(0x1000, 0x1000);
        const uint32_t M0 = mmesh(0, 2, 0, 1, 0, 0x21);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu);
        mrecs(0x3, {{M0 | 1, W0}, {M0 | 0, W0}});
        trunc_room(0x480);
        ok &= run(k, 0x0069C6C4u, 0x30, 2);
        ok &= moby_expect(k, "unk=seg", 0) && moby_expect(k, "1738=", 0);
        k++;
    }
    /* moby 0x16 (0069FAEC, its 0069D4C0 per-instance FP and the 0069F128 handoff, NATIVE_RE 9.15c). Prebuilt blocks
       6-9 away from RING / ROOM (block(p) for p >= 6 overlaps them); W blocks with stride 0x100 (0x16 reads W+8 .. +0x7B,
       minst's stride is 0x40): the first 0x20 bytes are minst's, then the u64 key, the c24 / c25 source, the tint */
    auto m16_block = [&](uint32_t p) {
        const uint32_t base = MOB + 0x80000 + p * 0x1000;
        W32(CALLTAB + 8 * p, base); W16(CALLTAB + 8 * p + 4, 0x100);
        for (uint32_t sel = 0; sel < 16; sel++) {
            const uint32_t a = base + sel * 0x20;
            const uint32_t w[7] = {hdr(0x0304, 3), 0x1000u + sel + p * 0x100, 0x2000u + sel, 0x3000u + p,
                                   hdr(0x0A60, 2), 0x4000u + sel, 0x5000u + p};
            for (int i = 0; i < 7; i++) W32(a + 4 * i, w[i]);
        }
        uint32_t a = base + 0x400;
        auto put = [&](uint32_t v) { W32(a, v); a += 4; };
        put(hdr(0x0A78, 2)); put(fbits(1.0f + p)); put(fbits(2.0f));
        put(hdr(0x1EFC, 5)); put(5 + p); for (int i = 0; i < 4; i++) put(fbits(0.25f * i + p));
        put(0x00020000u);
    };
    auto m16_setup = [&](uint32_t qa, uint32_t a70) {
        vm_reset(); moby_common(qa, 0, 0x0069FAECu);
        for (uint32_t p = 6; p < 10; p++) m16_block(p);
        W8(MQ + 0xC80, a70);
        const uint32_t CNTB = MOB + 0x1900;
        W32(MT - 0x7F0C, CNTB);
        for (uint32_t i = 0; i < 0x80; i++) W8(CNTB + i, i % 4);
        W32(MT - 0x7F68, fbits(0.05f));
        for (uint32_t i = 0; i < 0x80; i++) W32(MFPH + 0x4DC + 4 * i, fpobj(8 + i % 5, (i % 5) == 4 ? 0 : (i % 5) == 0 ? 11 : 4 + i % 9));   /* fpobj(8) (every i%5 == 0, one object): the 0069F128 phase-B fp, lim 11: slots 6-10 live, 11 not */
        W32(MFPH + 0x4EC, fpobj(13, 11));
        static const uint32_t ids[3] = {9, 33, 60};
        for (uint32_t i = 0; i < 4; i++) W32(MVPT + 0x210 + 4 * i, vpobj(20 + i, 3 + i, 1 + i % 3, ids));
        for (uint32_t m = 0; m < 8; m++) {
            const uint32_t a = MAT + m * 0x80;
            W32(a + 0x20, fbits(0.5f + 0.125f * m)); W32(a + 0x24, fbits(1.0f - 0.0625f * m)); W32(a + 0x28, fbits(0.25f * m));
            if (m == 3 || m == 6) W8(a + 0x13, R32(a + 0x10) & 0xFF | 0x10);
        }
    };
    auto m16_mesh = [&](uint32_t kk, uint32_t mat, uint32_t nb, uint32_t slot, uint32_t cnt0) {
        const uint32_t m = mmesh(kk, mat, nb, 0, slot, cnt0);
        for (uint32_t w = 0; w < 4; w++) W32(m + 0x30 + 4 * w, fbits(0.25f * w + kk));
        return m;
    };
    /* W: minst k, key (u64 at +8), tint scale */
    auto m16_w = [&](uint32_t k2, uint32_t wi, bool loc, uint32_t key, float sc) {
        const uint32_t w0 = minst(k2, loc, true, (k2 & 1) != 0, 0xFFFFFFFFu), w = MOB + 0x90000 + wi * 0x100;
        for (uint32_t i = 0; i < 0x20; i += 4) W32(w + i, R32(w0 + i));
        W32(w + 8, 0x1234u); W32(w + 0xC, key);
        for (uint32_t i = 0; i < 20; i++) W32(w + 0x20 + 4 * i, fbits(0.03125f * i + key));
        W32(w + 0x70, fbits(sc)); W32(w + 0x74, fbits(sc * 0.5f)); W32(w + 0x78, fbits(1.0f));
        return w;
    };
    auto m16_recs = [&](const std::vector<std::array<uint32_t, 4>>& v) {   /* (f, mesh | lod, W, p4) */
        for (size_t i = 0; i < v.size(); i++) {
            const uint32_t r = RECS + (uint32_t)i * 0x10;
            W16(r, 0x55); W16(r + 2, v[i][0] << 12 | 0x123); W32(r + 4, v[i][1]); W32(r + 8, v[i][2]);
            W32(r + 0xC, 0xDEAD0000u | v[i][3]);
        }
    };
    /* loop 1 (blocks 8 / 9) -> loop 2 (blocks 7 / 6) -> handoff phase A -> phase B: packets (same / new sel, the cache
       reset by a CALL), p4&8 (3 W slots), material / key / fp changes and none, a tint change under the threshold (no
       c20), mat+0x13&0x10 (no W scale), locations, CPU bone path */
    {
        m16_setup(0x1000, 0);
        const uint32_t M0 = m16_mesh(0, 1, 0, 0, 0x24), M1 = m16_mesh(1, 2, 3, 1, 0x30), M2 = m16_mesh(2, 3, 0, 2, 0x60);
        const uint32_t M3 = m16_mesh(3, 6, 2, 3, 0x2A), M4 = m16_mesh(4, 2, 0, 0, 0x105);
        const uint32_t W0 = m16_w(0, 0, false, 1, 1.0f), W1 = m16_w(1, 1, true, 2, 1.5f), W2 = m16_w(2, 2, true, 3, 1.53f);
        const uint32_t W2b = m16_w(3, 3, false, 3, 1.52f), W3 = m16_w(4, 4, false, 4, 0.75f);
        m16_recs({{0, M0 | 0, W0, 0x01}, {0, M1 | 1, W1, 0x09}, {2, M1 | 0, W1, 0x09}, {1, M4 | 2, W2, 0x09},
                  {0, M2 | 2, W2, 0x12}, {4, M0 | 0, W2b, 0x12}, {6, M3 | 3, W0, 0x20}, {6, M3 | 1, W3, 0x2B},
                  {8, M0 | 1, W1, 0x00}, {8, M1 | 0, W1, 0x00}, {0xA, M1 | 0, W0, 0x05}, {0xA, M4 | 2, W2, 0x05},
                  {0xC, M2 | 1, W2, 0x00}, {0xC, M2 | 0, W2b, 0x00}, {4, M3 | 2, W1, 0x00}, {6, M0 | 0, W3, 0x00}});
        ok &= run(k++, 0x0069FAECu, 0x16, 16);
    }
    /* the handoff at record 0 (f&8: loop 2 at once), 0A70 = 0, phase B at once after one record, an fp without patch
       slots; SPU bone path */
    {
        m16_setup(9, 1);
        g_mqa0 = 9; g_after = moby_spu_fill;
        const uint32_t M0 = m16_mesh(0, 5, 4, 0, 0x24), M1 = m16_mesh(1, 6, 0, 1, 0x30), M2 = m16_mesh(2, 5, 3, 2, 0x21);
        const uint32_t W0 = m16_w(0, 0, false, 7, 2.0f), W1 = m16_w(1, 1, true, 8, 0.5f);
        W32(MFPH + 0x4EC, fpobj(12, 0));
        m16_recs({{8, M0 | 0, W0, 0}, {0xC, M1 | 1, W1, 0}, {0xC, M2 | 0, W1, 0}, {0xE, M0 | 2, W0, 0}, {0xE, M0 | 1, W0, 0}});
        ok &= run(k++, 0x0069FAECu, 0x16, 5);
    }
    {   /* loop 1 / loop 2 only (no handoff), fp-only changes (same material and key, p4 change), TRUNC mid-run */
        m16_setup(0x1000, 0);
        const uint32_t M0 = m16_mesh(0, 1, 2, 0, 0x24), M1 = m16_mesh(1, 4, 0, 1, 0x30);
        const uint32_t W0 = m16_w(0, 0, false, 5, 1.0f), W1 = m16_w(1, 1, true, 6, 1.25f);
        m16_recs({{0, M0 | 0, W0, 0x03}, {0, M0 | 1, W0, 0x04}, {2, M1 | 1, W1, 0x0C}, {4, M1 | 0, W1, 0x0C},
                  {6, M0 | 2, W0, 0x31}, {4, M0 | 0, W1, 0x7F}});
        trunc_room(0x300);
        ok &= run(k++, 0x0069FAECu, 0x16, 6);
    }
    {   /* the same without TRUNC */
        m16_setup(0x1000, 0);
        const uint32_t M0 = m16_mesh(0, 1, 2, 0, 0x24), M1 = m16_mesh(1, 4, 0, 1, 0x30);
        const uint32_t W0 = m16_w(0, 0, false, 5, 1.0f), W1 = m16_w(1, 1, true, 6, 1.25f);
        m16_recs({{0, M0 | 0, W0, 0x03}, {0, M0 | 1, W0, 0x04}, {2, M1 | 1, W1, 0x0C}, {4, M1 | 0, W1, 0x0C},
                  {6, M0 | 2, W0, 0x31}, {4, M0 | 0, W1, 0x7F}});
        ok &= run(k++, 0x0069FAECu, 0x16, 6);
    }
    /* c20 sources: record 0's tint within the threshold of 1.0 (material 4 x W (1, 0.5, 1) = (1, 1, 1.01): only the
       prologue's c20 = 1), material 5 (sent), material 7 = 5 with z + 0.2 (the z term alone over the threshold), then the
       handoff with material 4 again (no tint against its fresh 1.0 tracker: only its c20 = 1 reset) */
    {
        m16_setup(0x1000, 0);
        const uint32_t m4 = MAT + 4 * 0x80, m5 = MAT + 5 * 0x80, m7 = MAT + 7 * 0x80;
        W32(m4 + 0x20, fbits(1.0f)); W32(m4 + 0x24, fbits(2.0f)); W32(m4 + 0x28, fbits(1.01f));
        W32(m7 + 0x20, R32(m5 + 0x20)); W32(m7 + 0x24, R32(m5 + 0x24)); W32(m7 + 0x28, fbits(1.25f + 0.2f));
        const uint32_t M0 = m16_mesh(0, 4, 0, 0, 0x24), M1 = m16_mesh(1, 5, 0, 1, 0x30), M2 = m16_mesh(2, 7, 0, 2, 0x21);
        const uint32_t W0 = m16_w(0, 0, false, 5, 1.0f);
        m16_recs({{0, M0 | 0, W0, 0x03}, {0, M1 | 1, W0, 0x03}, {0, M2 | 1, W0, 0x03}, {8, M0 | 2, W0, 0x03}});
        ok &= run(k, 0x0069FAECu, 0x16, 4);
        ok &= moby_expect(k, "c20=3F800000,3F800000,3F800000,3F800000", 2);
        k++;
    }
    /* review moby2: a cached slot built earlier that m30_parse rejects (here a 1714 word between the 1738 and 181C of its
       tail) is CALLed with whatever blocks it holds (2 here, the drawing mesh is rigid: nb 1), so every bone constant
       becomes unknown, not just c32..34: the next draw (a fresh rigid build: c18 / c32..34 known) must stay unknown
       instead of recording record 0's c35..37 */
    {
        vm_reset(); moby_common(0x1000, 0x1000);
        const uint32_t M0 = mmesh(0, 2, 0, 1, 0, 0x21), M2 = mmesh(2, 2, 2, 1, 1, 0x30);
        const uint32_t W0 = minst(0, false, true, false, 0xFFFFFFFFu), W1 = minst(1, true, false, false, 0xFFFFFFFFu);
        const uint32_t W2 = minst(2, false, true, false, 0xFFFFFFFFu), i0 = R32(W0);
        const uint32_t ea = SEGPRE + 0xC00;
        uint32_t a = ea;
        auto put = [&](uint32_t v) { W32(a, v); a += 4; };
        put(hdr(0x1EFC, 5)); put(0x12); for (uint32_t i = 0; i < 4; i++) put(fbits(3.0f + i));
        for (uint32_t b = 0; b < 2; b++) {
            put(hdr(0x1EFC, 13)); put(0x20 + 3 * b);
            for (uint32_t i = 0; i < 12; i++) put(0x41000000u + b * 0x100 + i);
        }
        put(hdr(0x1738, 1)); put(0x00C0C040u);
        put(hdr(0x1714, 1)); put(0);
        put(hdr(0x181C, 2)); put(0x00444400u); put(0x10u);
        put(0x00020000u);
        W32(R32(i0 + 0x1C), ea | 0x80000000u);
        mrecs(0x3, {{M2 | 0, W1}, {M0 | 0, W0}, {M0 | 1, W2}});
        ok &= run(k, 0x0069C6C4u, 0x30, 3);
        ok &= moby_expect(k, "unk=seg", 2);
        k++;
    }
    return ok;
}
