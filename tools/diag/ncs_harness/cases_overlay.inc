/* ncs_harness cases for NATIVE_RE §18: the screen-texture overlay 0x57 / 0x58 (006A028C), frames 440-459. Included
 * by ncs_harness.cpp after cases_moby.inc (the moby world: moby_common / mmesh / minst / mrecs) */

enum : uint32_t {
    OVT = 0x0E9000,                     /* [T-0x7F38]: segment bases {bit31 clear, bit31 set} */
    OVSRC = 0x0E9100, OVALLOC = 0x0E9200, OVJT = 0x0E9300, OVT3 = 0x0F2000, OVT4 = 0x0FA000, OVIO = 0x0FB000,
    OVSEG = 0x02400000, OVBASE = 0x02300000, OVSEG31 = 0x02600000,
};

/* the overlay world on top of moby_common: viewport W / H, the blit (source descriptor, stack allocator, the format
   jump table of 00637B7C, 006B58D8's EA -> io map), the config scalars, FP +0x1B4, VP table + 0x290 */
static void ovl_common(uint32_t qa, uint32_t W, uint32_t H)
{
    moby_common(qa, qa, 0x006A028Cu);
    W32(ROOM + 0x10, W); W32(ROOM + 0x14, H);
    W32(MT - 0x7F38, OVT); W32(OVT, OVBASE); W32(OVT + 4, 0);
    put_f(MT - 0x7F34, 0.5f); put_f(MT - 0x7EF4, 0.375f);
    put_f(MQA + 0x114, 1.3f); W32(MQA + 0x118, 0x00012345u);
    W32(MFPH + 0x1B4, fpobj(4, 12));
    static const uint32_t ids[3] = {11, 40, 61};
    for (uint32_t d = 0; d < 2; d++) W32(MVPT + 0x290 + 4 * d, vpobj(12 + d, 4 + d, 2 + d, ids));
    /* source colour target: format 0x85 (& 0x1F = 5: jump table entry 2), pitch, offset, location */
    W32(MT - 0x7EF8, OVSRC);
    W32(OVSRC + 0x0C, 0x00000085u); W32(OVSRC + 0x10, W * 4); W32(OVSRC + 0x20, 0x00400000u); W32(OVSRC + 0x30, 0xFEED0001u);
    W32(OVSRC + 0x4C, 0);
    W32(MT - 0x7EFC, OVALLOC); W32(OVALLOC, 0x04000000u); W32(OVALLOC + 4, 0x00400000u); W32(OVALLOC + 8, 0); W32(OVALLOC + 0xC, 0);
    W32(R2 - 0x6EE0, OVT3); W32(OVT3 - 0x7F3C, OVJT);
    static const uint32_t tgt[6] = {0x00637D84u, 0x00637D8Cu, 0x00637D94u, 0x00637D9Cu, 0x00637DA4u, 0x00637DACu};
    for (uint32_t i = 0; i < 14; i++) W32(OVJT + 4 * i, tgt[i % 6] - OVJT);
    W32(R2 - 0x6DD0, OVT4); W32(OVT4 - 0x8000, OVIO);
    W32(OVIO + 0x30, 0); W32(OVIO + 0x38, 0x0E000000u); W32(OVIO + 0x34, 0xF0000000u); W32(OVIO + 0x3C, 0);
}

/* a moby segment at ea: c18 (+ CPU bone blocks from bone base b, or the SPU zero pad and blocks), 1738 / 181C, RETURN;
   extra: words between c18 and the bones (a method the copy passes through) */
static uint32_t ovl_seg(uint32_t ea, uint32_t k, uint32_t nb, bool spu, const std::vector<uint32_t>& extra = {})
{
    uint32_t a = ea;
    auto put = [&](uint32_t v) { W32(a, v); a += 4; };
    put(hdr(0x1EFC, 5)); put(0x12); for (uint32_t i = 0; i < 4; i++) put(fbits(1.5f * k + 0.25f * i));
    if (spu) { put(0); put(0); }
    for (uint32_t v : extra) put(v);
    for (uint32_t b = 0; b < nb; b++) {
        put(hdr(0x1EFC, 13)); put(0x20 + 3 * b);
        for (uint32_t i = 0; i < 12; i++) put(fbits(0.125f * i - b + k));
    }
    put(hdr(0x1738, 1)); put(0x00ABC040u + k);
    put(hdr(0x181C, 2)); put(0x00123400u + k * 0x100); put(0x11u);
    put(0x00020000u);
    return ea;
}

static void ovl_recs(const std::vector<std::pair<uint32_t, uint32_t>>& v, const std::vector<uint32_t>& seg)
{
    mrecs(0x57, v);
    for (size_t i = 0; i < seg.size(); i++) W32(RECS + (uint32_t)i * 0x10 + 0xC, seg[i]);
}

static bool ovl_cases()
{
    bool ok = true;
    uint32_t k = 440;
    /* CPU segments (bit 31 clear: base [OVT]; set: base [OVT+4]), 1 / 3 bone blocks (c248.. / bone 0x23 -> c251),
       a pass-through method in the copy, md / location / vpswap changes, rigid and skinned leaves (full queues: CPU
       bone path), tex 0 miss (the stack descriptor) */
    {
        vm_reset(); ovl_common(0x1000, 320, 180);
        const uint32_t M0 = mmesh(0, 1, 0, 0, 0, 0x24), M1 = mmesh(1, 2, 3, 1, 1, 0x30), M2 = mmesh(2, 1, 0, 1, 2, 0x105);
        const uint32_t W0 = minst(0, false, false, false, 0xFFFFFFFFu), W1 = minst(1, true, true, true, 0xFFFFFFFFu);
        const uint32_t W2 = minst(2, false, true, false, 0xFFFFFFFFu);
        const uint32_t s0 = ovl_seg(OVSEG, 0, 1, false) - OVBASE;
        const uint32_t s1 = ovl_seg(OVSEG31, 1, 3, false, {hdr(0x0A70, 1), 1, 0x40000000u | hdr(0x1714, 2), 0, 0}) | 0x80000000u;
        const uint32_t s2 = ovl_seg(OVSEG + 0x1000, 2, 0, false) - OVBASE;
        ovl_recs({{M0 | 0, W0}, {M1 | 1, W1}, {M2 | 2, W2}, {M0 | 3, W1}}, {s0, s1, s2, s0});
        ok &= run(k++, 0x006A028Cu, 0x57, 4);
    }
    /* SPU-path segment (zero pad after c18: the copy races igMobyConst, c248.. unknown: unk=seg), then a CPU one;
       tex 0 hit (the stack descriptor already bound), VP current, odd W / H for the fmsubs words, bucket 0x58 */
    {
        vm_reset(); ovl_common(0x1000, 641, 359);
        W32(GCTX + 0x1C, STACK - 0xB0); W32(GCTX + 0x60, R32(MVPT + 0x294));
        const uint32_t M0 = mmesh(0, 1, 2, 1, 0, 0x33), M1 = mmesh(1, 1, 0, 0, 1, 0x21);
        const uint32_t W0 = minst(0, false, false, true, 0xFFFFFFFFu), W1 = minst(1, true, false, false, 0xFFFFFFFFu);
        const uint32_t s0 = ovl_seg(OVSEG, 3, 2, true) - OVBASE, s1 = ovl_seg(OVSEG + 0x800, 4, 1, false) - OVBASE;
        ovl_recs({{M0 | 0, W0}, {M1 | 1, W1}, {M0 | 1, W1}}, {s0, s1, s1});
        ok &= run(k, 0x006A028Cu, 0x58, 3);
        ok &= moby_expect(k++, "unk=seg", 3);   /* c251.. stay unknown after the race: the CPU segments rewrite c247..250 */
    }
    /* a guppy (skin != -1) on the SPU bone path (queues with room: its bones unknown), a segment whose index word
       after a header is 0x00020000 (copied and relocated, not a terminator), no terminator-free cap hit */
    {
        vm_reset(); ovl_common(3, 1280, 720);
        W32(OVALLOC + 4, 0x01000000u);
        g_mqa0 = 3; g_after = moby_spu_fill;
        const uint32_t M0 = mmesh(0, 1, 4, 0, 0, 0x18), M1 = mmesh(1, 1, 0, 1, 1, 0x40);
        const uint32_t W0 = minst(0, false, false, false, 0x00000005u), W1 = minst(1, false, false, false, 0xFFFFFFFFu);
        const uint32_t s0 = ovl_seg(OVSEG, 5, 1, false, {hdr(0x1EFC, 5), 0x00020000u, 1, 2, 3, 4}) - OVBASE;
        const uint32_t s1 = ovl_seg(OVSEG + 0x400, 6, 0, false) - OVBASE;
        ovl_recs({{M0 | 0, W0}, {M1 | 0, W1}}, {s0, s1});
        ok &= run(k++, 0x006A028Cu, 0x57, 2);
    }
    /* fmsubs single rounding: W * K lands exactly on a single-precision tie (3 * (1 + 2^-23) = 3 + 1.5 ulp), Z = 2^-60
       moves it just below: one rounding gives 3 + 1 ulp, rounding to double first would give the tie's even 3 + 2 ulp */
    {
        vm_reset(); ovl_common(0x1000, 3, 5);
        W32(MT - 0x7F34, 0x3F800001u); W32(MT - 0x7EF4, 0x21800000u);
        W32(MVA + 0x60, 3); W8(MVA + 0x108, 5); W8(MVA + 0x109, 2); W8(MVA + 0x10A, 3); W8(MVA + 0x10B, 0x14); /* array 5: mask all */
        const uint32_t M0 = mmesh(0, 1, 0, 0, 0, 0x24);
        const uint32_t W0 = minst(0, false, false, false, 0xFFFFFFFFu);
        ovl_recs({{M0 | 0, W0}}, {ovl_seg(OVSEG, 7, 1, false) - OVBASE});
        /* the 1738 header ends the copy: a method after it (here in 181C's place) must never reach the ring
           (0A68 = 0 against the prologue's 1) */
        W32(OVSEG + 88, hdr(0x0A68, 1)); W32(OVSEG + 92, 0); W32(OVSEG + 96, 0x00020000u);
        ok &= run(k++, 0x006A028Cu, 0x57, 1);
    }
    return ok;
}
