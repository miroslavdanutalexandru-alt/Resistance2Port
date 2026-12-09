/* ncs_harness cases: shrubs / foliage (native-re, NATIVE_RE §12, NCS_MAP_SHRUB.md). Included by ncs_harness.cpp before main(); frames 300-399 (ties 20-59, mobys 100-199, guppy 200-299, misc 400-499). */

/* ------------------------------------------------------------------ shrubs / foliage (NATIVE_RE §12) */
enum : uint32_t {
    STOC = 0xB8000, TOCX = 0xBC000, TX = 0xB5000, TEX652 = 0xB6000, SMASK = 0xB7000, SREP = 0xB7100, SK = 0xB7200,
    SFPS = 0xB7400, SSRC = 0xB7800, SC25 = 0xB7A00, TOC6 = 0xD8000, T6C = 0xD1000, T3A = 0xC2000, T3B = 0xC3000,
    T3C = 0xC4000, SINST = 0xE0000,
};

/* the shrub TOC ([r2-0x6E84], NCS_MAP_SHRUB.md) on top of common(); a70: the byte [[[STOC-0x7EEC]]+0xC80] */
static void shrub_common(uint32_t emitter, uint32_t a70)
{
    common(emitter, false);
    W32(R2 - 0x6E84, STOC);
    W32(STOC - 0x7F7C, GCTXP);
    W32(STOC - 0x8000, SMASK);
    static const uint32_t masks[8] = {0x7, 0xF, 0x3, 0x1F, 0xB, 0x5, 0x1, 0xFF};
    for (uint32_t j = 0; j < 8; j++) W32(SMASK + 0x10 + 4 * j, masks[j]);
    W32(STOC - 0x7FAC, MATS);
    W32(STOC - 0x7FD4, SREP); W32(SREP + 0x50, 5); W32(SREP + 0x54, 0x40);
    W32(STOC - 0x7F20, FPTAB); W32(STOC - 0x7F18, VPTAB); W32(STOC - 0x7F1C, VACFG);
    for (uint32_t i = 0; i < 0x260; i++) W32(FPTAB + 4 * i, fpobj(i % 5, (i % 5) == 3 ? 0 : 12 + i % 3));
    W32(STOC - 0x7EFC, fbits(0.0625f));
    W32(STOC - 0x7EF4, CNT); W32(STOC - 0x7EF0, texd(31));
    W32(STOC - 0x7EEC, A70); W8(A70 + 0x10 + 0xC80, a70);
    W32(STOC - 0x7EE8, fbits(0.375f)); W32(STOC - 0x7F48, fbits(0.8125f)); W32(STOC - 0x7F04, fbits(1.0f / 256.0f));
    /* wind (006745A8): c24 / c25 words, 128 FPs (rows 6-10 patched), the patch source */
    W32(STOC - 0x7F0C, SK); for (uint32_t w = 0; w < 8; w++) W32(SK + 4 * w, fbits(7.0f + w));
    W32(STOC - 0x7F10, SFPS); for (uint32_t e = 0; e < 128; e++) W32(SFPS + 4 * e, e < 6 ? fpobj(e % 5, 12) : 0);
    W32(STOC - 0x7F14, SSRC); for (uint32_t w = 0; w < 20; w++) W32(SSRC + 4 * w, 0x11110000u + w);
    /* room check */
    W32(STOC - 0x7FE8, ROOM); W32(STOC - 0x7FE4, ROOM + 0x100); W32(STOC - 0x7FE0, ROOM + 0x10);
    /* 00652FBC table */
    W32(R2 - 0x6EA8, TOCX); W32(TOCX - 0x8000, TX); W32(TX + 0x90, TEX652);
    for (uint32_t b = 0; b < 16; b++) for (uint32_t w = 0; w < 8; w++) W32(TEX652 + b * 0x20 + 4 * w, 0x0C000000u + b * 0x100 + w * 0x11111);
    /* 0064D8F0 */
    W32(TOC3 - 0x7F34, GCTXP); W32(TOC3 - 0x7F38, T3A); W32(T3A, T3B); W8(T3B + 0xC80, 1);
    W32(TOC3 - 0x7F30, texd(61)); W32(TOC3 - 0x7F24, texd(62)); W32(TOC3 - 0x7F28, T3C); W32(T3C + 0x9BC, texd(63));
    /* 00636000 */
    W32(R2 - 0x6EE0, TOC6); W32(TOC6 - 0x7FF8, T6C); W32(T6C + 0x340, GCTX);
    W32(TOC6 - 0x7FCC, fbits(0.5f)); W32(TOC6 - 0x7FBC, fbits(1.0f)); W32(TOC6 - 0x7FC4, fbits(8.0f));
    W32(TOC6 - 0x7FA4, fbits(1.5f)); W32(TOC6 - 0x7FB4, fbits(3.0f)); W32(TOC6 - 0x7FAC, fbits(4.0f));
    block(3, true); block(4, true);
    static const uint32_t ids_a[3] = {5, 20, 44}, ids_b[2] = {48, 49};
    for (uint32_t i = 0x40; i < 0x80; i++) W32(VPTAB + 4 * i, vpobj(4 + i % 4, 4 + i % 3, (i & 1) ? 3 : 2, (i & 1) ? ids_a : ids_b));
    for (uint32_t m = 0; m < 8; m++) W32(MAT + m * 0x80 + 0x38, fbits(1.75f + 3.0f * m));   /* the 3 / 5 c24.z factor */
    for (uint32_t m = 0; m < 8; m++) W32(MAT + m * 0x80 + 0x34, fbits(-0.5f * m));
    for (uint32_t w = 0; w < 12; w++) W32(SC25 + 4 * w, fbits(20.0f + w));
}

struct SI { uint32_t mat, mat2, blend, b56, lm, t59, cnt, t4; };
static uint32_t sinst(uint32_t k, const SI& v)
{
    const uint32_t a = SINST + k * 0x100;
    W32(a + 0x40, (k & 1 ? 0x80000000u : 0u) | (0x00300000u + k * 0x1000));
    W32(a + 0x44, 0x80400000u + k * 0x100);
    W16(a + 0x48, v.cnt); W16(a + 0x4E, v.t4); W16(a + 0x50, v.mat); W16(a + 0x52, v.mat2);
    W8(a + 0x55, v.blend); W8(a + 0x56, v.b56); W8(a + 0x58, v.lm); W8(a + 0x59, v.t59);
    for (uint32_t w = 0; w < 8; w++) W32(a + 0x60 + 4 * w, fbits(0.25f * w + k));
    W16(a + 0x7C, 3 + k * 7); W16(a + 0x7E, 11 + k);
    return a;
}

struct SR { uint32_t f, inst, rep, c20, sel; float dist; };
static void srecs(const std::vector<SR>& v)
{
    for (size_t i = 0; i < v.size(); i++) {
        const uint32_t r = RECS + (uint32_t)i * 0x10;
        W16(r, i == 0 ? 0 : 0x55); W16(r + 2, v[i].f << 12 | 0x321);
        W32(r + 4, SINST + v[i].inst * 0x100);
        W16(r + 8, v[i].rep); W8(r + 0xA, v[i].c20); W8(r + 0xB, v[i].sel);
        W32(r + 0xC, fbits(v[i].dist));
    }
}

static bool shrub_cases()
{
    bool ok = true;
    uint32_t k = 300;
    /* shrubs (§12): instances shared by the scenarios */
    auto sh_insts = [] {
        sinst(0, {1, 0xFFFF, 0, 2, 3, 2, 0x24, 1});
        sinst(1, {2, 3, 2, 0, 0xFF, 5, 0x140, 2});
        sinst(2, {2, 4, 0, 3, 7, 0, 0, 3});
        sinst(3, {0, 0xFFFF, 4, 1, 1, 9, 600, 0});
        sinst(4, {5, 6, 1, 2, 0xFF, 1, 0x18, 4});
        sinst(5, {5, 2, 2, 2, 4, 3, 0x100, 5});
        sinst(6, {5, 0xFFFF, 0, 0, 2, 4, 0x30, 6});
    };
    /* 3 / 5 pre-pass: f changes (f&8 tex0, f&2 / f&4 skips, f&1 lightmap + mat2 tex 9 / 11), rep in / out of range */
    {
        vm_reset(); shrub_common(0x00675F70u, 1); sh_insts();
        srecs({{0, 0, 1, 0, 0, 0}, {0, 0, 7, 0, 0, 0}, {1, 1, 2, 0, 0, 0}, {9, 2, 0, 0, 0, 0}, {9, 4, 4, 0, 0, 0},
               {6, 3, 3, 0, 0, 0}, {0xF, 5, 0, 0, 0, 0}, {0xF, 1, 2, 0, 0, 0}, {3, 1, 6, 0, 0, 0}});
        W32(RECS + 0xC, SC25);
        ok &= run(k++, 0x00675F70u, 3, 9);
    }
    /* 3 / 5 gate off (byte 0): no draws */
    {
        vm_reset(); shrub_common(0x00675F70u, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0, 0}, {1, 1, 2, 0, 0, 0}});
        W32(RECS + 0xC, SC25);
        ok &= run(k++, 0x00675F70u, 5, 2);
    }
    /* 0x11: f&2 off / on, mat2 none / set, sel&6, then the f&8 handoff (phase 1 f&2 / f&1, phase 2 after f&4) */
    {
        vm_reset(); shrub_common(0x00679760u, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0x01, 0}, {0, 2, 2, 0, 0x06, 0}, {2, 0, 0, 0, 0x13, 0}, {3, 1, 4, 0, 0x0A, 0},
               {2, 4, 9, 0, 0x02, 0}, {2, 5, 3, 0, 0x1C, 0}, {1, 3, 1, 0, 0x05, 0},
               {8, 0, 0, 0, 1, 0}, {0xA, 1, 1, 0, 2, 0}, {0xB, 5, 2, 0, 3, 0}, {0xB, 4, 0, 0, 0, 0},
               {0xC, 6, 3, 0, 0, 0}, {0xE, 1, 1, 0, 1, 0}, {0xF, 5, 0, 0, 0, 0}, {0xF, 4, 7, 0, 2, 0}, {0xD, 0, 2, 0, 0, 0}});
        ok &= run(k++, 0x00679760u, 0x11, 16);
    }
    /* 0x11 starting in the handoff, phase 2 straight away; a70 byte set */
    {
        vm_reset(); shrub_common(0x00679760u, 1); sh_insts();
        srecs({{0xC, 0, 0, 0, 1, 0}, {0xF, 1, 1, 0, 0, 0}, {0xF, 5, 2, 0, 0, 0}, {0xE, 2, 0, 0, 0, 0}});
        ok &= run(k++, 0x00679760u, 0x11, 4);
    }
    /* 0x12: mat2 none (packets 0-7) / set (sel & 0xEF, packets 8+), wind */
    {
        vm_reset(); shrub_common(0x0067BB94u, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0x11, 0}, {0, 0, 2, 0, 0x05, 0}, {0, 1, 0, 0, 0x13, 0}, {0, 4, 3, 0, 0x0A, 0},
               {0, 3, 7, 0, 0x1F, 0}, {0, 5, 0, 0, 0x02, 0}, {0, 5, 1, 0, 0x02, 0}});
        ok &= run(k++, 0x0067BB94u, 0x12, 7);
    }
    /* 0x20 / 0x21: blend 2 / other, c20 byte 0 / set / 0 / 0, distance below / inside / above the clamp */
    for (uint32_t e : {0x00677A6Cu, 0x0067B5C4u}) {
        vm_reset(); shrub_common(e, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0x01, 0.5f}, {0, 1, 2, 0x40, 0x06, 6.0f}, {2, 4, 0, 0x80, 0x13, 40.0f}, {2, 5, 3, 0, 0x0A, 9.0f},
               {2, 3, 4, 0, 0x02, 3.0f}, {0, 2, 1, 0x10, 0x1C, 12.0f}, {3, 0, 2, 0, 0x05, 1.0f}});
        ok &= run(k++, e, e == 0x00677A6Cu ? 0x20 : 0x21, 7);
    }
    /* 0x26 */
    {
        vm_reset(); shrub_common(0x00674D98u, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0, 0.5f}, {0, 0, 2, 0x40, 0, 6.0f}, {0, 1, 0, 0x80, 0, 40.0f}, {0, 3, 3, 0, 0, 9.0f},
               {0, 3, 4, 0, 0, 3.0f}, {0, 2, 1, 0x10, 0, 12.0f}});
        ok &= run(k++, 0x00674D98u, 0x26, 6);
    }
    /* 0x2E: first record's u16 +0 == 0xE (VP +4), then != 0xE */
    for (uint32_t first : {0xEu, 0x5u}) {
        vm_reset(); shrub_common(0x00675228u, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0, 0}, {0, 0, 2, 0, 0, 0}, {0, 1, 7, 0, 0, 0}, {0, 3, 3, 0, 0, 0}, {0, 2, 4, 0, 0, 0}});
        W16(RECS, first);
        ok &= run(k++, 0x00675228u, 0x2E, 5);
    }
    /* 0x32 / 0x33: blend 4 / other, f&2 on / off */
    for (uint32_t e : {0x006773B4u, 0x0067AFC0u}) {
        vm_reset(); shrub_common(e, 0); sh_insts();
        srecs({{0, 3, 1, 0, 0x01, 0}, {0, 0, 2, 0, 0x06, 0}, {2, 3, 0, 0, 0x13, 0}, {2, 5, 3, 0, 0x0A, 0},
               {2, 1, 4, 0, 0x02, 0}, {0, 3, 1, 0, 0x1C, 0}});
        ok &= run(k++, e, e == 0x006773B4u ? 0x32 : 0x33, 6);
    }
    /* 0x42: first records blend 0, then the first nonzero switches the setup; 183C changes */
    {
        vm_reset(); shrub_common(0x0067472Cu, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0, 0}, {0, 2, 2, 0, 0, 0}, {0, 3, 0, 0, 0, 0}, {0, 1, 3, 0, 0, 0}, {0, 4, 4, 0, 0, 0},
               {0, 0, 9, 0, 0, 0}, {0, 5, 1, 0, 0, 0}});
        ok &= run(k++, 0x0067472Cu, 0x42, 7);
    }
    /* 0x43 / 0x44: f&2 on / off, mat2 none / set, c20 from the byte */
    for (uint32_t e : {0x00678F18u, 0x0067AA3Cu}) {
        vm_reset(); shrub_common(e, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0x01, 0}, {0, 2, 2, 0x40, 0x06, 0}, {2, 0, 0, 0x80, 0x13, 0}, {3, 1, 4, 0xFF, 0x0A, 0},
               {2, 4, 9, 0, 0x02, 0}, {2, 5, 3, 0x20, 0x1C, 0}, {1, 3, 1, 0, 0x05, 0}});
        ok &= run(k++, e, e == 0x00678F18u ? 0x43 : 0x44, 7);
    }
    return ok;
}
