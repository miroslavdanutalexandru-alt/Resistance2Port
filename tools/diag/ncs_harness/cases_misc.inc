/* ncs_harness cases for NATIVE_RE §13 (wip/r2-native-misc): sky 0x1A-0x1F (frames 400-410), bucket 9 00658E08
 * (frames 411-416), decals 0061C7B8 (frames 420+). Included from
 * ncs_harness.cpp before run(); misc_call() runs the lifted callback of a misc emitter, misc_cases() the scenarios. */
static bool run(uint32_t k, uint32_t emitter, uint32_t bucket, uint32_t n);

/* 00A56E30 (memcpy, decals): the lifted entry tries the host hook first; 0 = run the guest code */
extern "C" int r2_hot_memcpy(ppu_context*) { return 0; }

static bool misc_call(uint32_t emitter, ppu_context* g)
{
    switch (emitter) {
    case 0x0065A480u: func_0065A480(g); return true;
    case 0x0065AD24u: func_0065AD24(g); return true;
    case 0x0065A858u: func_0065A858(g); return true;
    case 0x0065B15Cu: func_0065B15C(g); return true;
    case 0x00658E08u: func_00658E08(g); return true;
    case 0x0061C7B8u: func_0061C7B8(g); return true;
    default: return false;
    }
}

enum : uint32_t {
    SKYT = 0x410000, SKY = 0x420000, SKYD = 0x421000, SKYI = 0x422000, SKYM = 0x423000, MVPT = 0x424000, MFPT = 0x425000,
    SKYVA = 0x426000,
};

static void put_f(uint32_t a, float f) { W32(a, fbits(f)); }
static void put_d(uint32_t a, double d) { uint64_t u; memcpy(&u, &d, 8); W32(a, (uint32_t)(u >> 32)); W32(a + 4, (uint32_t)u); }

/* the EBOOT's data segment (file bytes at 0xD00000..): 00659AC0's sincos / fmod (00695900 / 00786C58) read their
   constants there by absolute address (0xE18700.., 0xDE6708..); the synthetic world stays below 0x430000.
   R2_ELF overrides the default path. */
static void elf_data()
{
    static std::string seg;
    static bool tried = false;
    if (!tried) {
        tried = true;
        const char* p = getenv("R2_ELF");
        FILE* f = fopen(p && *p ? p : "D:\\Games\\Resistance2Port\\game\\EBOOT.elf", "rb");
        if (f) {
            std::string d;
            char buf[65536];
            for (size_t r; (r = fread(buf, 1, sizeof buf, f)) > 0;) d.append(buf, r);
            fclose(f);
            auto be = [&](size_t o, int n) { uint64_t v = 0; for (int i = 0; i < n; i++) v = v << 8 | (uint8_t)d[o + i]; return v; };
            const uint64_t ph = be(0x20, 8), phs = be(0x36, 2), phn = be(0x38, 2);
            for (uint64_t i = 0; i < phn; i++) {
                const size_t e = (size_t)(ph + i * phs);
                if (be(e, 4) == 1 && be(e + 0x10, 8) == 0xD00000u) seg = d.substr((size_t)be(e + 8, 8), (size_t)be(e + 0x20, 8));
            }
        }
        if (seg.empty()) { fprintf(stderr, "harness: EBOOT.elf data segment not found (set R2_ELF)\n"); g_bad++; }
    }
    if (!seg.empty()) memcpy(vm_base + 0xD00000u, seg.data(), seg.size());
}

/* the sky callbacks' world: r30 = [r2 - 0x6E98], sky object, its data object, VP / FP tables, vertex formats */
static void sky_common(uint32_t emitter, uint32_t fp_slots)
{
    common(emitter, false);
    elf_data();
    W32(R2 - 0x6E98, SKYT);
    W32(SKYT - 0x7F58, GCTXP); W32(SKYT - 0x7F54, SKYVA); W32(SKYT - 0x7F50, MVPT); W32(SKYT - 0x7F4C, MFPT);
    W32(SKYT - 0x7FD8, SKY);
    put_f(SKYT - 0x7FA8, 0.1f); put_d(SKYT - 0x7F88, 6.283185307179586); put_f(SKYT - 0x7FA0, 1.5f);
    put_f(SKYT - 0x7F98, 0.75f); put_f(SKYT - 0x7F90, 0.5f);
    /* vertex formats: (n, tab) at +0x28/+0x2C (dome) and +0x30/+0x34 (items); entries {index, type, size, stride} */
    for (uint32_t t = 0; t < 2; t++) {
        const uint32_t tab = SKYVA + 0x100 + t * 0x40, n = 4 - t;
        W32(SKYVA + 0x28 + 8 * t, n); W32(SKYVA + 0x2C + 8 * t, tab);
        for (uint32_t j = 0; j < n; j++) { W8(tab + 4 * j, j * (2 + t) + t); W8(tab + 4 * j + 1, 2 + j); W8(tab + 4 * j + 2, 3 + t); W8(tab + 4 * j + 3, 0x0C + 4 * j); }
    }
    static const uint32_t ids[3] = {33, 37, 60};
    for (uint32_t i = 0; i < 3; i++) W32(MVPT + 0x60 + 4 * i, vpobj(8 + i, 3 + i, 3, ids));
    for (uint32_t i = 0; i < 5; i++) W32(MFPT + 0x114 + 4 * i, fpobj(8 + i, fp_slots));
    W32(SKY, SKYD);
    W32(SKY + 4, 0x00123400u);
    put_d(SKY + 0x10, 1234.5678);
    put_d(SKY + 0x28, 0.25); put_d(SKY + 0x30, -3.5); put_d(SKY + 0x40, 17.0); put_d(SKY + 0x48, 0.125);
    for (uint32_t w = 0; w < 0x18; w++) put_f(SKY + 0x90 + 4 * w, 0.5f * w - 2.0f);   /* c42, slot 0, slots 1-4 */
    for (uint32_t w = 0; w < 6; w++) { put_f(SKYD + 0x60 + 4 * w, 0.3f + w); put_f(SKYD + 0x7C + 4 * w, 1.7f - 0.4f * w); }
    W32(SKYD + 0xE8, texd(60)); W32(SKYD + 0xEC, texd(61)); W32(SKYD + 0xF0, texd(62));
    W32(SKYD + 0xF8, 0x00456700u); W32(SKYD + 0xFC, 0xE0789000u);
    for (uint32_t m = 0; m < 4; m++) {
        for (uint32_t w = 0; w < 16; w++) put_f(SKYM + m * 0x80 + 4 * w, 0.0625f * w + m);
        W32(SKYM + m * 0x80 + 0x40, m & 1);
    }
}

static void sky_item(uint32_t k, uint32_t base, uint32_t cnt, uint32_t tex)
{
    const uint32_t it = SKYI + 0x10 * k;
    W32(it, base); W16(it + 4, cnt); W32(it + 8, tex);
}

static void sky_recs(const std::vector<std::pair<uint32_t, uint32_t>>& v)   /* {item, mtx} */
{
    for (size_t i = 0; i < v.size(); i++) {
        const uint32_t r = RECS + (uint32_t)i * 0x10;
        W16(r, 0x1B); W16(r + 2, 0); W32(r + 4, SKYI + 0x10 * v[i].first); W32(r + 8, SKYM + 0x80 * v[i].second); W32(r + 0xC, 0);
    }
}

/* R2_NATIVE_EMIT=1, frames 400+: the records the model handed over against the guest's FIFO: one per SET_BEGIN_END
   (non-zero), and an R2NV_D_FPH record's fp_len / fp_hash = FNV-1a 32 of the ring copy at the draw's 08E4 */
static void misc_recs(uint32_t k, uint32_t put0, uint32_t put1)
{
    uint32_t j = 0, fp = 0;
    for (uint32_t a = put0; a < put1;) {
        const uint32_t w = R32(a);
        if ((w & 3) || (w & 0xE0000003u) == 0x20000000u || (w & 0xFFFF0003u) == 0x00020000u) { a += 4; continue; }
        const uint32_t m0 = w & 0xFFFC, cnt = (w >> 18) & 0x7FF;
        for (uint32_t i = 0; i < cnt; i++) {
            const uint32_t m = (w & 0x40000000u) ? m0 : m0 + 4 * i, v = R32(a + 4 + 4 * i);
            if (m == 0x08E4) fp = v;
            if (m != 0x1808 || !v) continue;
            if (j >= g_recs.size()) { fprintf(stderr, "harness: frame %u: draw %u has no record\n", k, j); g_bad++; return; }
            const r2nv_ndraw& r = g_recs[j++];
            if (!(r.flags & R2NV_D_FPH)) continue;
            uint32_t h = 2166136261u;
            for (uint32_t b = 0; b < r.fp_len; b++) { h ^= vm_base[(fp & ~3u) + b]; h *= 16777619u; }
            if (h != r.fp_hash) { fprintf(stderr, "harness: frame %u: draw %u FP hash %08X, ring %08X at %08X\n", k, j - 1, r.fp_hash, h, fp); g_bad++; }
        }
        a += 4 + 4 * cnt;
    }
    if (j != g_recs.size()) { fprintf(stderr, "harness: frame %u: %u draws, %zu records\n", k, j, g_recs.size()); g_bad++; }
}

/* ---- bucket 9 (00658E08 / 00658A40): r30 = [r2 - 0x6EA0] */
enum : uint32_t {
    FIXT = 0x438000, FX = 0x439000, FPB = 0x43A000, FCFG = 0x43B000, FFPP = 0x43B800, FVPP = 0x43C000, FMATP = 0x43C800,
    FMAT = 0x43D000, FROOM = 0x43E000, FINST = 0x43F000, FMTX = 0x440000, FREC0 = 0x442000,
};

static void fix_common(uint32_t lim, uint32_t base, uint32_t fp_slots)
{
    common(0x00658E08u, false);
    W32(R2 - 0x6EA0, FIXT);
    W32(FIXT - 0x7FF4, GCTXP); W32(FIXT - 0x8000, FX); W32(FIXT - 0x7F78, FCFG); W32(FIXT - 0x7F74, FFPP);
    W32(FIXT - 0x7F70, FVPP); W32(FIXT - 0x7F6C, FMATP); W32(FMATP, FMAT);
    /* room: end [[T-0x7FE8]+4], put [[[T-0x7FE4] + 4*[[T-0x7FE0]+0x70]] + 8] = the live gcm context */
    W32(FIXT - 0x7FE8, FROOM); W32(FROOM + 4, FIFO_END);
    W32(FIXT - 0x7FE0, FROOM + 0x100); W32(FROOM + 0x100 + 0x70, 1);
    W32(FIXT - 0x7FE4, FROOM + 0x200); W32(FROOM + 0x204, GCTX);
    W32(FX, FPB); W32(FX + 0x8C, lim); W32(FX + 0x90, base);
    for (uint32_t w = 0; w < 0x80; w++) put_f(FX + 0xA0 + 4 * w, 0.25f * w - 9.0f);
    /* vertex formats: n at +0xB0, tab at +0xB4 (5 entries, indices 0-4: mask 3 keeps 0 and 1) */
    W32(FCFG + 0xB0, 5); W32(FCFG + 0xB4, FCFG + 0x100);
    for (uint32_t j = 0; j < 5; j++) { W8(FCFG + 0x100 + 4 * j, j); W8(FCFG + 0x101 + 4 * j, 2 + j); W8(FCFG + 0x102 + 4 * j, 3); W8(FCFG + 0x103 + 4 * j, 0x10 + 4 * j); }
    W32(FFPP + 0x954, fpobj(9, fp_slots));
    static const uint32_t ids[2] = {46, 50};
    W32(FVPP + 0x1D8, vpobj(12, 4, 2, ids)); W32(FVPP + 0x1DC, vpobj(13, 5, 2, ids));
    for (uint32_t m = 0; m < 4; m++) { W32(FMAT + 0x80 * m, texd(70 + m)); W8(FMAT + 0x80 * m + 0x13, m); }
    for (uint32_t w = 0; w < 12; w++) put_f(FREC0 + 4 * w, 1.0f + 0.5f * w);
    for (uint32_t i = 0; i < 16; i++) for (uint32_t w = 0; w < 16; w++) put_f(FMTX + 0x40 * i + 4 * w, i + w / 16.0f);
}

/* geometry p: vertex offset, index offset (bit 31: location), index count, material, f1 bits */
static void fix_geo(uint32_t k, uint32_t vo, uint32_t io, uint32_t cnt, uint32_t mat, uint32_t f1)
{
    const uint32_t p = FPB + 0x80 * k;
    W32(p, vo); W32(p + 4, io); W32(p + 8, cnt); W16(p + 0xE, mat); W32(p + 0x10, f1);
}

struct FixRec { uint32_t r, inst0, ni; };
static void fix_recs(const std::vector<FixRec>& v, const std::vector<uint32_t>& w)
{
    for (size_t i = 0; i < v.size(); i++) {
        const uint32_t a = RECS + 0x10 * (uint32_t)i;
        W16(a, 9); W16(a + 2, v[i].r); W32(a + 4, FINST + 8 * v[i].inst0); W32(a + 8, v[i].ni); W32(a + 0xC, i ? 0 : FREC0);
    }
    for (size_t j = 0; j < w.size(); j++) { W32(FINST + 8 * (uint32_t)j, FMTX + 0x40 * (uint32_t)(j % 16)); W32(FINST + 8 * (uint32_t)j + 4, w[j]); }
}

static bool fix_cases(uint32_t& k)
{
    bool ok = true;
    const uint32_t F = fbits(1.5f);
    /* reports on (lim 0x100, base 5); VP 0 upload / same r&0xF00 (no check) / VP 1 / r&0xF00 0x200 -> VP 0 again;
       counts 0x24 (remainder only), 0x200 (full only), 0x1F3; tex hit then misses; mat flags 0-3 (183C);
       FP with ring copy, old format mask 0xFB (bits 3-7 reset) */
    {
        vm_reset(); fix_common(0x100, 5, 2); W16(GCTX + 0x18, 0x00FB); W32(GCTX + 0x1C, texd(70));
        fix_geo(0, 0x00010000u, 0x00020000u, 0x24, 0, F); fix_geo(1, 0x00030000u, 0xE0040000u, 0x200, 1, fbits(-2.0f));
        fix_geo(2, 0x00050000u, 0x80060000u, 0x1F3, 2, fbits(0.75f)); fix_geo(3, 0x00070000u, 0x00080000u, 0x101, 3, F);
        fix_recs({{0x000, 0, 1}, {0x001, 1, 3}, {0x102, 4, 2}, {0x203, 6, 1}, {0x300, 7, 2}},
                 {fbits(1.0f), fbits(2.0f), fbits(3.0f), fbits(4.0f), fbits(5.0f), fbits(6.0f), fbits(7.0f), fbits(8.0f), fbits(9.0f)});
        ok &= run(k++, 0x00658E08u, 0x09, 5);
    }
    /* reports: k + base == 0 at k 0 (base 0), lim 2 (k >= 2 none); VP / FP current; count 0 (empty draw);
       signalling NaN f1 / w (quieted by the lfs / stfs round trip), denormal, -0 */
    {
        vm_reset(); fix_common(2, 0, 0); W32(GCTX + 0x60, R32(FVPP + 0x1D8)); W32(GCTX + 0x5C, R32(FFPP + 0x954));
        fix_geo(0, 0x00011000u, 0x00021000u, 0x40, 1, 0x7F800001u); fix_geo(1, 0x00012000u, 0x00022000u, 0, 2, 0x00000003u);
        fix_geo(2, 0x00014000u, 0x00024000u, 0x10, 3, 0xFF800000u);
        fix_recs({{0x000, 0, 3}, {0x001, 3, 1}, {0x002, 4, 1}}, {0xFF812345u, 0x80000000u, 0x7FC00001u, 0x00400000u, 0x7F800000u});
        ok &= run(k++, 0x00658E08u, 0x09, 3);
    }
    /* report index wrap: base 0xFFFFFFFF (k 0 -> idx -1, k 1 -> 0: no report), lim 0xFFFFFFFF; geometry 0xFF (r & 0xFF) */
    {
        vm_reset(); fix_common(0xFFFFFFFFu, 0xFFFFFFFFu, 1);
        fix_geo(0xFF, 0x00013000u, 0x00023000u, 0x100, 3, F);
        fix_recs({{0x0FF, 0, 3}}, {fbits(1.0f), fbits(2.0f), fbits(3.0f)});
        ok &= run(k++, 0x00658E08u, 0x09, 1);
    }
    /* the FIFO room check fails at the first record: prologue only */
    {
        vm_reset(); fix_common(0x100, 5, 2); W32(FROOM + 4, FIFO + 0x7F00);
        fix_geo(0, 0x00010000u, 0x00020000u, 0x24, 0, F);
        fix_recs({{0x000, 0, 2}}, {fbits(1.0f), fbits(2.0f)});
        ok &= run(k++, 0x00658E08u, 0x09, 1);
    }
    /* + the put past the end (negative room, clamped to 0) */
    {
        vm_reset(); fix_common(0x100, 5, 2); W32(FROOM + 4, FIFO - 0x100);
        fix_geo(0, 0x00010000u, 0x00020000u, 0x24, 0, F);
        fix_recs({{0x000, 0, 2}}, {fbits(1.0f), fbits(2.0f)});
        ok &= run(k++, 0x00658E08u, 0x09, 1);
    }
    /* n = 0: prologue only (c25..27 still from rec0) */
    {
        vm_reset(); fix_common(0x100, 5, 0);
        fix_recs({{0x000, 0, 1}}, {fbits(1.0f)});
        ok &= run(k++, 0x00658E08u, 0x09, 0);
    }
    return ok;
}

static bool misc_cases()
{
    bool ok = true;
    uint32_t k = 400;
    /* 0x1A dome: VP upload, FP with 3 patch slots (slots 1-2 patched, ring), formats mask 3 with old mask 0xFB */
    {
        vm_reset(); sky_common(0x0065A480u, 3); W16(GCTX + 0x18, 0x00FB);
        sky_recs({{0, 0}, {1, 1}});
        ok &= run(k++, 0x0065A480u, 0x1A, 2);
    }
    /* 0x1A dome: VP and FP already current, FP without patch slots (08E4 fixed) */
    {
        vm_reset(); sky_common(0x0065A480u, 0);
        W32(GCTX + 0x60, R32(MVPT + 0x60)); W32(GCTX + 0x5C, R32(MFPT + 0x114));
        sky_recs({{0, 2}});
        ok &= run(k++, 0x0065A480u, 0x1A, 1);
    }
    /* 0x1B items: counts 0x24 / 0x100 / 0x1F3 / 0 / a base that carries into the count byte; tex hit and miss */
    {
        vm_reset(); sky_common(0x0065AD24u, 5);
        sky_item(0, 0x00001000u, 0x24, texd(63)); sky_item(1, 0x00002000u, 0x100, texd(63)); sky_item(2, 0x00003000u, 0x1F3, texd(64));
        sky_item(3, 0x00004000u, 0, texd(64)); sky_item(4, 0x00FFFF80u, 0x180, texd(65));
        W32(GCTX + 0x1C, texd(63));
        sky_recs({{0, 0}, {1, 1}, {2, 2}, {3, 3}, {4, 0}, {0, 1}});
        ok &= run(k++, 0x0065AD24u, 0x1B, 6);
    }
    /* 0x1C items: FP slot 0 patched from sky+0xA0, VP current */
    {
        vm_reset(); sky_common(0x0065A858u, 2);
        W32(GCTX + 0x60, R32(MVPT + 0x68)); W32(SKYD + 0xFC, 0x00789000u);
        sky_item(0, 0x00000000u, 0x30, texd(66)); sky_item(1, 0x00000300u, 0x201, texd(67)); sky_item(2, 0x00000500u, 0x200, texd(67));
        sky_recs({{0, 3}, {1, 2}, {1, 1}, {2, 0}});
        ok &= run(k++, 0x0065A858u, 0x1C, 4);
    }
    /* 0x1F items: FP without patch slots, FP current */
    {
        vm_reset(); sky_common(0x0065A858u, 0);
        W32(GCTX + 0x5C, R32(MFPT + 0x124));
        sky_item(0, 0x00000040u, 0x1FF, texd(68));
        sky_recs({{0, 0}});
        ok &= run(k++, 0x0065A858u, 0x1F, 1);
    }
    /* 0x1D clouds: [mtx+0x40] != 0 (blend, FP +0x118), tex 4-6 miss */
    {
        vm_reset(); sky_common(0x0065B15Cu, 4);
        sky_recs({{0, 1}});
        ok &= run(k++, 0x0065B15Cu, 0x1D, 1);
    }
    /* 0x1D clouds: [mtx+0x40] == 0 (no blend, FP +0x11C), tex 4-6 hit, VP current, old mask 0x3F */
    {
        vm_reset(); sky_common(0x0065B15Cu, 1);
        W32(GCTX + 0x2C, texd(60)); W32(GCTX + 0x30, texd(61)); W32(GCTX + 0x34, texd(62));
        W32(GCTX + 0x60, R32(MVPT + 0x64)); W16(GCTX + 0x18, 0x003F);
        sky_recs({{0, 2}, {1, 1}});
        ok &= run(k++, 0x0065B15Cu, 0x1D, 2);
    }
    /* 0x1E items: VP current, counts 0x2FF (two full words + remainder) and 0x300 (no remainder) */
    {
        vm_reset(); sky_common(0x0065AD24u, 2);
        W32(GCTX + 0x60, R32(MVPT + 0x68));
        sky_item(0, 0x00010000u, 0x2FF, texd(63)); sky_item(1, 0x00020000u, 0x300, texd(63));
        sky_recs({{0, 0}, {1, 1}});
        ok &= run(k++, 0x0065AD24u, 0x1E, 2);
    }
    /* n = 0: the item loop draws nothing; the dome still draws rec0 */
    {
        vm_reset(); sky_common(0x0065AD24u, 1);
        sky_recs({{0, 0}});
        ok &= run(k++, 0x0065AD24u, 0x1B, 0);
    }
    {   /* + FP without patch slots uploaded (08E4 = fp+0xC tokened, no ring) */
        vm_reset(); sky_common(0x0065A480u, 0);
        sky_recs({{0, 3}});
        ok &= run(k++, 0x0065A480u, 0x1A, 0);
    }
    {   /* + all four dome patch slots 1-4 inside the FP's 5 */
        vm_reset(); sky_common(0x0065A480u, 5);
        sky_recs({{0, 1}});
        ok &= run(k++, 0x0065A480u, 0x1A, 1);
    }
    k = 411;
    ok &= fix_cases(k);
    return ok;
}
