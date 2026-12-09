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
    case 0x006A028Cu: func_006A028C(g); return true;   /* §18 overlay: cases_overlay.inc */
    case 0x00628A68u: func_00628A68(g); return true;   /* §19 bucket 8: cases_list8.inc */
    default: return false;
    }
}

enum : uint32_t {
    SKYT = 0x410000, SKY = 0x420000, SKYD = 0x421000, SKYI = 0x422000, SKYM = 0x423000, SKVPT = 0x424000, SKFPT = 0x425000,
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
    W32(SKYT - 0x7F58, GCTXP); W32(SKYT - 0x7F54, SKYVA); W32(SKYT - 0x7F50, SKVPT); W32(SKYT - 0x7F4C, SKFPT);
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
    for (uint32_t i = 0; i < 3; i++) W32(SKVPT + 0x60 + 4 * i, vpobj(8 + i, 3 + i, 3, ids));
    for (uint32_t i = 0; i < 5; i++) W32(SKFPT + 0x114 + 4 * i, fpobj(8 + i, fp_slots));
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
   (non-zero), an R2NV_D_FPH record's fp_len / fp_hash = FNV-1a 32 of the ring copy at the draw's 08E4, and R2NV_D_HAS1738 /
   r1738 = whether / what the run wrote to 1738 before the draw (sky items and bucket 9 never write it). CALLs are followed
   to their RETURN (io offset == EA; the overlay's segment copies, the moby leaf's slots) */
static void misc_recs(uint32_t k, uint32_t put0, uint32_t put1, int depth = 0)
{
    static uint32_t j, fp, v1738;
    static bool has1738;
    if (!depth) { j = 0; fp = 0; v1738 = 0; has1738 = false; }
    for (uint32_t a = put0; a < put1;) {
        const uint32_t w = R32(a);
        if ((w & 3) == 2 && depth < 4) {
            uint32_t e = w & ~3u;
            /* jump / call / other subchannel: 4 bytes (s2_words_rd's test); every method header, 0x40000000
               non-incrementing included, skips its data words */
            for (uint32_t i = 0; i < 0x4000 && (R32(e) & 0xFFFF0003u) != 0x00020000u; i++) {
                const uint32_t h = R32(e);
                e += ((h & 3) || (h & 0xA003E000u)) ? 4 : 4 + 4 * ((h >> 18) & 0x7FF);
            }
            misc_recs(k, w & ~3u, e, depth + 1);
            if (j == 0xFFFFFFFFu) return;
        }
        if ((w & 3) || (w & 0xE0000003u) == 0x20000000u || (w & 0xFFFF0003u) == 0x00020000u) { a += 4; continue; }
        const uint32_t m0 = w & 0xFFFC, cnt = (w >> 18) & 0x7FF;
        for (uint32_t i = 0; i < cnt; i++) {
            const uint32_t m = (w & 0x40000000u) ? m0 : m0 + 4 * i, v = R32(a + 4 + 4 * i);
            if (m == 0x08E4) fp = v;
            if (m == 0x1738) { has1738 = true; v1738 = v; }
            if (m != 0x1808 || !v) continue;
            if (j >= g_recs.size()) { fprintf(stderr, "harness: frame %u: draw %u has no record\n", k, j); g_bad++; j = 0xFFFFFFFFu; return; }
            const r2nv_ndraw& r = g_recs[j++];
            if (!(r.flags & R2NV_D_HAS1738) != !has1738 || (has1738 && r.r1738 != v1738)) {
                fprintf(stderr, "harness: frame %u: draw %u 1738 record %d:%08X, FIFO %d:%08X\n", k, j - 1, !!(r.flags & R2NV_D_HAS1738), r.r1738, has1738, v1738);
                g_bad++;
            }
            if (!(r.flags & R2NV_D_FPH)) continue;
            uint32_t h = 2166136261u;
            for (uint32_t b = 0; b < r.fp_len; b++) { h ^= vm_base[(fp & ~3u) + b]; h *= 16777619u; }
            if (h != r.fp_hash) { fprintf(stderr, "harness: frame %u: draw %u FP hash %08X, ring %08X at %08X\n", k, j - 1, r.fp_hash, h, fp); g_bad++; }
        }
        a += 4 + 4 * cnt;
    }
    if (!depth && j != 0xFFFFFFFFu && j != g_recs.size()) { fprintf(stderr, "harness: frame %u: %u draws, %zu records\n", k, j, g_recs.size()); g_bad++; }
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

/* ---- decals (0061C7B8, bucket 0x38): T = [r2 - 0x6F04], T2 = [r2 - 0x6EB4] (0064D8F0), T3 = [r2 - 0x6ED4] (00643568) */
enum : uint32_t {
    DECT = 0x450000, DECT2 = 0x458000 + 0x8000, DECT3 = 0x468000 + 0x8000, DQ = 0x471000, DBASEP = 0x472000,
    DITEMS = 0x473000, DFADE = 0x478000, DPT = 0x479000, DPTAB = 0x479100, DP = 0x47A000, DLUT = 0x47C000,
    DMATP = 0x47D000, DMATS = 0x47D100, DR3 = 0x47E000, DVPT = 0x47F000, DFPT = 0x480000, DSLOT = 0x481000,
    DVA = 0x482000, DROOM = 0x483000, DLIST = 0x484000, DH20 = 0x486000, DMISC = 0x488000,
};

/* fp_slots: FP objects' patch slot count ([fp+0x14]); slots: the per-block slot bytes (T-0x7F14 +0 / +0xD) */
static void dec_common(uint32_t fp_slots, uint32_t slots0, uint32_t slotsD, uint32_t c80)
{
    common(0x0061C7B8u, false);
    const uint32_t T = DECT;
    W32(R2 - 0x6F04, T); W32(R2 - 0x6EB4, DECT2); W32(R2 - 0x6ED4, DECT3);
    W32(T - 0x7FEC, GCTXP);
    /* 0064D8F0: gate byte [[T2-0x7F38]]+0xC80, gcm ctx [T2-0x7F34], tex 6 = T2-0x7F24 / -0x7F30, tex 5 = [[T2-0x7F28]+0x9BC] */
    W32(DECT2 - 0x7F38, DMISC); W32(DMISC, DMISC + 0x100); W8(DMISC + 0x100 + 0xC80, c80);
    W32(DECT2 - 0x7F34, GCTXP); W32(DECT2 - 0x7F24, texd(80)); W32(DECT2 - 0x7F30, texd(81));
    W32(DECT2 - 0x7F2C, texd(82)); W32(DECT2 - 0x7F28, DMISC + 0x40); W32(DMISC + 0x40 + 0x9BC, texd(83));
    /* 00643568's constants */
    put_f(DECT3 - 0x8000, 0.0f); W32(DECT3 - 0x7FB0, DMISC + 0x1000); W32(DECT3 - 0x7FB4, DMISC + 0x1100);
    for (uint32_t w = 0; w < 0x80; w++) put_f(DMISC + 0x1000 + 4 * w, 0.03125f * w - 1.0f);
    for (uint32_t w = 0; w < 0x40; w++) put_f(DR3 + 4 * w, 1.0f + 0.25f * (w % 7) - 0.125f * (w % 3));
    W32(T - 0x7F0C, DR3);
    /* the camera block q = [[[T-0x7F30]] + 0x10] */
    W32(T - 0x7F30, DMISC + 0x200); W32(DMISC + 0x200, DMISC + 0x300); W32(DMISC + 0x300 + 0x10, DQ);
    put_f(DQ, 2.5f); put_f(T - 0x7F2C, 0.75f);
    for (uint32_t w = 0; w < 0x90; w++) put_f(DQ + 0x100 + 4 * w, 0.0625f * (w % 23) - 0.5f);
    put_f(DQ + 0x1B8, 3.0f);
    /* constants: K (clamp 1), K8C (1/255 style), KFFC (the no-fade f30), K50, KEF8 (min distance), K1, K0 */
    put_f(T - 0x7FB8, 1.0f); put_f(T - 0x7F8C, 1.0f / 256.0f); put_f(T - 0x7FFC, 0.0f); put_f(T - 0x7F50, 0.5f);
    put_f(T - 0x7EF8, 0.25f); put_f(T - 0x7F08, 0.375f); put_f(T - 0x7F00, 1.25f);
    for (uint32_t i = 0; i < 256; i++) put_f(DLUT + 4 * i, i / 255.0f);
    W32(T - 0x7F10, DLUT);
    W32(T - 0x8000, DBASEP); W32(DBASEP, DITEMS); W32(DBASEP + 0x20, DFADE);
    W32(T - 0x7F24, DPT); W32(DPT + 0x80, DPTAB);
    W32(T - 0x7F78, DMATP); W32(DMATP, DMATS);
    for (uint32_t m = 0; m < 6; m++) {
        const uint32_t a = DMATS + 0x80 * m;
        W32(a, texd(84 + m)); W32(a + 4, texd(90 + m)); W32(a + 8, texd(96 + m));
        W8(a + 0x11, m == 2 || m == 4 ? 2 : m);
        for (uint32_t w = 0; w < 16; w++) put_f(a + 0x30 + 4 * w, m + 0.0625f * w);
    }
    /* fade entries: +0 / +0xC divisors, +4 / +8 f10 lerp, +0x10.. lo, +0x20.. hi, +0x30 f30 scale */
    for (uint32_t f = 0; f < 4; f++) {
        const uint32_t a = DFADE + 0x40 * f;
        put_f(a, 100.0f + 50.0f * f); put_f(a + 4, 0.25f); put_f(a + 8, 0.75f + f); put_f(a + 0xC, 40.0f + 30.0f * f);
        for (uint32_t w = 0; w < 4; w++) { put_f(a + 0x10 + 4 * w, 0.1f * w + f); put_f(a + 0x20 + 4 * w, 1.0f - 0.2f * w); }
        put_f(a + 0x30, 2.0f + f);
    }
    W32(T - 0x7F20, DVPT); W32(T - 0x7F18, DFPT); W32(T - 0x7F14, DSLOT); W32(T - 0x7F1C, DVA);
    static const uint32_t ids[3] = {10, 24, 31};
    for (uint32_t i = 0; i < 4; i++) W32(DVPT + 0x2EC + 4 * i, vpobj(14 + i, 3 + i, i & 1 ? 3 : 2, ids));
    W32(DFPT + 0x55C, fpobj(14, fp_slots)); W32(DFPT + 0x590, fpobj(15, fp_slots));
    W8(DSLOT, slots0); W8(DSLOT + 0xD, slotsD);
    for (uint32_t t = 0; t < 2; t++) {
        const uint32_t tab = DVA + 0x100 + t * 0x40, n = 3 + t;
        W32(DVA + 0x70 + 8 * t, n); W32(DVA + 0x74 + 8 * t, tab);
        for (uint32_t j = 0; j < n; j++) { W8(tab + 4 * j, j * 3 + t); W8(tab + 4 * j + 1, 2 + j); W8(tab + 4 * j + 2, 3 + t); W8(tab + 4 * j + 3, 0x10 + 4 * j); }
    }
    /* FIFO room: end [[T-0x7FDC]+4], put [[[T-0x7FD8] + 4*[[T-0x7FD4]+0x70]] + 8] = the live gcm context */
    W32(T - 0x7FDC, DROOM); W32(DROOM + 4, FIFO_END);
    W32(T - 0x7FD4, DROOM + 0x100); W32(DROOM + 0x100 + 0x70, 1);
    W32(T - 0x7FD8, DROOM + 0x200); W32(DROOM + 0x204, GCTX);
    /* blocks 3 / 4: p objects {[p] = q (c18 words, [q+0x10] rows), +0x1C M, +0x20.. 0x50 bytes of FP source} */
    for (uint32_t i = 0; i < 4; i++) {
        const uint32_t p = DP + 0x200 * i;
        W32(p, p + 0x100); W32(p + 0x1C, p + 0x180);
        for (uint32_t w = 0; w < 4; w++) put_f(p + 0x100 + 4 * w, 0.5f * w + i);
        W32(p + 0x110, DMISC + 0x2000 + 0x400 * i);
        for (uint32_t w = 0; w < 0x14; w++) put_f(p + 0x20 + 4 * w, 0.75f * w - 3.0f + i);
        for (uint32_t w = 0; w < 12; w++) put_f(p + 0x180 + 4 * w, (w % 5) - 1.5f + 0.125f * i);
        for (uint32_t w = 0; w < 0x100; w++) put_f(DMISC + 0x2000 + 0x400 * i + 4 * w, 0.01f * w + i);
    }
    W32(DPTAB + 4 * 1, DP); W32(DPTAB + 4 * 2, DP + 0x200); W32(DPTAB + 4 * 3, DP + 0x400); W32(DPTAB + 4 * 0x1234, DP + 0x600);
    for (uint32_t h = 0; h < 4; h++) for (uint32_t w = 0; w < 8; w++) W16(DH20 + 0x40 * h + 2 * w, (w * 3 + h) % 5);
}

/* item idx: mat, flags (u16 +0x12), fade index (s16 +0x3A, < 0: LUT key), key (+0x14), index count, h20 (+0x20), key2 */
static void dec_item(uint32_t i, uint32_t mat, uint32_t flags, int32_t fi, uint32_t key, uint32_t cnt, uint32_t h20, uint32_t key2)
{
    const uint32_t it = DITEMS + 0x80 * i;
    W16(it + 2, cnt); W32(it + 4, (i & 1 ? 0x80000000u : 0) | (0x00100000u + 0x1000 * i)); W32(it + 8, 0x80000000u | (0x2000u * i + 0x40));
    W16(it + 0xE, mat); W16(it + 0x12, flags); W32(it + 0x14, key); W32(it + 0x18, key2);
    W32(it + 0x20, h20); put_f(it + 0x24, 0.5f + i); W16(it + 0x24, (i & 3) == 1 ? 0 : 2 + (i & 1));
    put_f(it + 0x28, 1.5f - 0.25f * i); put_f(it + 0x2C, 0.75f + 0.125f * i);
    W32(it + 0x30, 60 + 17 * i); W16(it + 0x3A, (uint32_t)fi); put_f(it + 0x3C, 0.3f + 0.05f * i);
    for (uint32_t w = 0; w < 3; w++) put_f(it + 0x40 + 4 * w, 4.0f * w - 2.0f + i);
    for (uint32_t w = 0; w < 12; w++) put_f(it + 0x50 + 4 * w, 0.5f * ((w + i) % 7) - 1.0f);
}

/* records {type, entry list, count}; entries {item, b, b3} */
struct DecRec { uint32_t type; std::vector<uint32_t> e; };
static void dec_recs(const std::vector<DecRec>& v)
{
    uint32_t l = DLIST;
    for (size_t i = 0; i < v.size(); i++) {
        const uint32_t r = RECS + 0x10 * (uint32_t)i;
        W16(r, 0x38); W16(r + 2, v[i].type); W32(r + 4, l); W32(r + 8, (uint32_t)v[i].e.size()); W32(r + 0xC, 0);
        for (uint32_t e : v[i].e) { W32(l, e); l += 4; }
    }
}
static uint32_t de(uint32_t item, uint32_t b, uint32_t b3) { return item << 16 | b << 8 | b3; }

static bool dec_cases(uint32_t& k)
{
    bool ok = true;
    const uint32_t KEY = 0x40808080u, KEY2 = 0x10C02080u;
    /* block 1 (types 0 / 1): fade (b 0 / b 0x80) and LUT items (key repeated / changed, b scaling the key),
       material change / same / additive, u64 change / same, flags 0x20 / 0x40, counts 0x123 / 0x200 / 0x24 / 0 */
    {
        vm_reset(); dec_common(12, 4, 3, 0);
        dec_item(0, 0, 0x0000, 1, KEY, 0x123, DH20, 0);
        dec_item(1, 0, 0x0020, -1, KEY, 0x200, DH20, 0);
        dec_item(2, 2, 0x0040, -1, KEY, 0x24, DH20, 0);
        dec_item(3, 2, 0x0060, -1, KEY2, 0, DH20 + 0x40, 0);
        dec_item(4, 1, 0x0000, 2, KEY2, 0x80, DH20 + 0x40, 0);
        W32(DITEMS + 0x80 * 2 + 0x20, DH20); W32(DITEMS + 0x80 * 2 + 0x24, R32(DITEMS + 0x80 * 1 + 0x24));
        dec_recs({{0, {de(0, 0, 0), de(1, 0, 0), de(2, 0, 0), de(2, 0x80, 0), de(3, 0, 0)}}, {1, {de(4, 0x80, 0), de(1, 0, 0)}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 2);
    }
    /* all four blocks then a type 8 record (stops with records left); block 2 b3 change / same, type 0 after 2 stays in
       block 2; block 3 / 4: p == 0 skipped, flags 8 (byte 0x28 zero -> [[k2+4]+0x44], non-zero -> 0), fade and LUT;
       ADDA70 counts 0 / 2 / 3 */
    {
        vm_reset(); dec_common(14, 5, 4, 1);
        dec_item(0, 0, 0x0000, 1, KEY, 0x30, DH20, 1);
        dec_item(1, 1, 0x0020, -1, KEY, 0x101, DH20 + 0x40, 2);
        dec_item(2, 3, 0x0008, -1, KEY2, 0x40, DH20 + 0x80, DMISC + 0x500);
        dec_item(3, 3, 0x0048, 0, KEY2, 0x60, DH20 + 0xC0, DMISC + 0x600);
        dec_item(4, 4, 0x0000, -1, KEY, 0x10, DH20, 0x00051234u);
        dec_item(5, 5, 0x0000, 3, KEY, 0x20, DH20, 7);
        dec_item(6, 2, 0x0000, -1, KEY, 0x22, DH20 + 0x40, 3);
        W8(DMISC + 0x500 + 0x28, 0); W32(DMISC + 0x504, DMISC + 0x700); W32(DMISC + 0x700 + 0x44, 3);
        W8(DMISC + 0x600 + 0x28, 1); W32(DMISC + 0x604, DMISC + 0x700);
        dec_recs({{0, {de(0, 0, 0)}},
                  {2, {de(1, 0, 5), de(0, 0, 5), de(1, 0x40, 9)}}, {0, {de(6, 0, 9)}},
                  {4, {de(5, 0, 0), de(2, 0, 0), de(4, 0x20, 0), de(1, 0, 0), de(0, 0, 0)}},
                  {6, {de(3, 0, 1), de(2, 0, 1), de(5, 0, 7), de(4, 0, 7), de(6, 0x10, 2)}},
                  {8, {de(0, 0, 0)}}, {6, {de(0, 0, 0)}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 7);
    }
    /* FP without patch slots ([fp+0x14] 0) / slot bytes beyond them; tex 6 from T2-0x7F30 (gate byte set); types 5 / 7 */
    {
        vm_reset(); dec_common(0, 7, 2, 1);
        dec_item(0, 0, 0x0000, 1, KEY, 0x30, DH20, 1);
        dec_item(1, 2, 0x0000, -1, KEY, 0x30, DH20 + 0x40, 2);
        dec_recs({{1, {de(0, 0, 0), de(1, 0, 0)}}, {3, {de(1, 0, 3)}}, {5, {de(0, 0, 0), de(1, 0, 0)}}, {7, {de(1, 0, 4), de(0, 0, 4)}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 4);
    }
    {   /* + fp slots 3 < the block's 4 / 5 patches */
        vm_reset(); dec_common(3, 2, 6, 0);
        dec_item(0, 1, 0x0000, 1, KEY, 0x30, DH20, 1);
        dec_item(1, 4, 0x0000, -1, KEY, 0x30, DH20 + 0x40, 2);
        dec_recs({{1, {de(0, 0, 0), de(1, 0, 0)}}, {3, {de(1, 0, 3)}}, {5, {de(0, 0, 0)}}, {7, {de(1, 0, 4)}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 4);
    }
    /* FIFO room fails in block 2 (after a block 1 record) */
    {
        vm_reset(); dec_common(12, 4, 3, 0); W32(DROOM + 4, FIFO + 0x7F00);
        dec_item(0, 0, 0x0000, 1, KEY, 0x30, DH20, 1);
        dec_recs({{0, {de(0, 0, 0)}}, {2, {de(0, 0, 0)}}, {4, {de(0, 0, 0)}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 3);
    }
    /* block 4 has no room check: it runs with the room short */
    {
        vm_reset(); dec_common(12, 4, 3, 0); W32(DROOM + 4, FIFO + 0x7F00);
        dec_item(0, 0, 0x0000, -1, KEY, 0x30, DH20, 1);
        dec_recs({{4, {de(0, 0, 0)}}, {6, {de(0, 0, 0)}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 2);
    }
    /* block 2 with the put past the end (negative room, clamped to 0) */
    {
        vm_reset(); dec_common(12, 4, 3, 0); W32(DROOM + 4, FIFO - 0x100);
        dec_item(0, 0, 0x0000, -1, KEY, 0x30, DH20, 1);
        dec_recs({{2, {de(0, 0, 0)}}, {6, {de(0, 0, 0)}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 2);
    }
    /* every block (two records each: the second finds its VP bound) over one entry list: fade b 0 / b 0x80 with the
       same u64 and material, LUT key repeated, flags 8 with byte 0x28 zero / set (p 0 in blocks 3 / 4), flags
       0x60, an item at the eye (distance below KEF8), ending on material 0 so the next record's textures are bound */
    {
        vm_reset(); dec_common(14, 5, 4, 0);
        W32(GCTX + 0x1C, texd(84)); W32(GCTX + 0x20, texd(90)); W32(GCTX + 0x24, texd(96));
        dec_item(8, 0, 0x0000, 1, KEY, 0x30, DH20, 1);
        dec_item(9, 1, 0x0008, -1, KEY, 0x31, DH20 + 0x40, DMISC + 0x500);
        dec_item(10, 1, 0x0008, -1, KEY2, 0x32, DH20 + 0x80, DMISC + 0x600);
        dec_item(11, 2, 0x0060, 2, KEY2, 0x33, DH20, 2);
        dec_item(12, 3, 0x0000, -1, KEY2, 0x34, DH20 + 0xC0, 0x1234);
        dec_item(13, 0, 0x0000, -1, KEY, 0x35, DH20 + 0x40, 3);
        for (uint32_t w = 0; w < 3; w++) W32(DITEMS + 0x80 * 12 + 0x40 + 4 * w, R32(DQ + 0x200 + 4 * w));
        W32(DITEMS + 0x80 * 11 + 0x30, 20);   /* fade below saturation: f30 != KFFC (the scaled copy) */
        W8(DMISC + 0x500 + 0x28, 0); W32(DMISC + 0x504, DMISC + 0x700); W32(DMISC + 0x700 + 0x44, 3);
        W8(DMISC + 0x600 + 0x28, 1); W32(DMISC + 0x604, DMISC + 0x700);
        const std::vector<uint32_t> E = {de(8, 0, 1), de(8, 0x80, 1), de(9, 0, 2), de(9, 0, 2), de(10, 0x40, 3),
                                         de(11, 0, 3), de(12, 0, 4), de(12, 0, 4), de(13, 0, 5)};
        dec_recs({{0, E}, {1, E}, {2, E}, {3, E}, {4, E}, {5, E}, {6, E}, {7, E}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 8);
    }
    {   /* block 2 / block 3 records last (no next record to prefetch) */
        vm_reset(); dec_common(14, 5, 4, 0);
        dec_item(8, 0, 0x0000, 1, KEY, 0x30, DH20, 1);
        dec_recs({{2, {de(8, 0, 1)}}, {3, {de(8, 0, 1)}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 2);
    }
    {
        vm_reset(); dec_common(14, 5, 4, 0);
        dec_item(8, 0, 0x0000, 1, KEY, 0x30, DH20, 1);
        dec_recs({{4, {de(8, 0, 1)}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 1);
    }
    /* n = 0 / a type 8 record first: prologue only */
    {
        vm_reset(); dec_common(12, 4, 3, 0);
        dec_recs({{0, {}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 0);
    }
    {
        vm_reset(); dec_common(12, 4, 3, 0);
        dec_recs({{9, {}}, {0, {}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 2);
    }
    /* LUT key 0xFFFFFFFF first (no c20 write: the record's c20 stays), a fade item (f30 != KFFC) with the previous u64
       (the fade path forces 00643568), then a u64 changing only in its high word */
    {
        vm_reset(); dec_common(14, 5, 4, 0);
        dec_item(0, 0, 0x0000, -1, 0xFFFFFFFFu, 0x30, DH20, 1);
        dec_item(1, 0, 0x0000, 1, KEY, 0x31, DH20, 1);
        dec_item(2, 0, 0x0000, -1, KEY, 0x32, DH20 + 0x40, 1);
        W32(DITEMS + 0x80 * 1 + 0x30, 20);
        W32(DITEMS + 0x80 * 1 + 0x24, R32(DITEMS + 0x24)); W32(DITEMS + 0x80 * 2 + 0x24, R32(DITEMS + 0x24));
        dec_recs({{0, {de(0, 0, 0), de(1, 0, 0), de(2, 0, 0)}}, {4, {de(0, 0, 0)}}});
        ok &= run(k++, 0x0061C7B8u, 0x38, 2);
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
        W32(GCTX + 0x60, R32(SKVPT + 0x60)); W32(GCTX + 0x5C, R32(SKFPT + 0x114));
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
        W32(GCTX + 0x60, R32(SKVPT + 0x68)); W32(SKYD + 0xFC, 0x00789000u);
        sky_item(0, 0x00000000u, 0x30, texd(66)); sky_item(1, 0x00000300u, 0x201, texd(67)); sky_item(2, 0x00000500u, 0x200, texd(67));
        sky_recs({{0, 3}, {1, 2}, {1, 1}, {2, 0}});
        ok &= run(k++, 0x0065A858u, 0x1C, 4);
    }
    /* 0x1F items: FP without patch slots, FP current */
    {
        vm_reset(); sky_common(0x0065A858u, 0);
        W32(GCTX + 0x5C, R32(SKFPT + 0x124));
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
        W32(GCTX + 0x60, R32(SKVPT + 0x64)); W16(GCTX + 0x18, 0x003F);
        sky_recs({{0, 2}, {1, 1}});
        ok &= run(k++, 0x0065B15Cu, 0x1D, 2);
    }
    /* 0x1E items: VP current, counts 0x2FF (two full words + remainder) and 0x300 (no remainder) */
    {
        vm_reset(); sky_common(0x0065AD24u, 2);
        W32(GCTX + 0x60, R32(SKVPT + 0x68));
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
    k = 420;
    ok &= dec_cases(k);
    return ok;
}
