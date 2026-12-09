/*
 * R2_NATIVE=shadow token model of the screen-texture overlay buckets 0x57 / 0x58 (callback 006A028C; NATIVE_RE §18,
 * NCS_MAP_MISC.md §4). Not a translation unit of its own: r2_native.cpp includes it after r2_native_decal.cpp (the
 * moby helpers mob_run / m30_leaf / mob_leaf_rec of r2_native_moby.cpp are visible in the same anonymous namespace).
 *
 * 006A028C (q16\dec21.c:1559-1785, lifted ppu_recomp_003.cpp func_006A028C), moby TOC T = [r2 - 0x6E18]:
 *   prologue  00637B7C copies the colour target (00ADD31C transfers) into the stack texture descriptor r1-0xB0,
 *             bound as tex 0 unless [gctx+0x1C] already holds that address; CLEAR_SURFACE 1D94 = 1;
 *             c246 = (W * ([cfg+0x114] * K), 0, 0, 0); 0A20 / 0A24 = W*K - Z, H*K - Z (fmsubs); 0A68 = 1; 0310 = 1;
 *             00ADD95C: 0314 / 0318 = 0x8001 / 0x8002 (CONSTANT_COLOR, ONE_MINUS_CONSTANT_COLOR); 031C = 0xF0F0F0F0;
 *             1FF8 = [cfg+0x118]. W / H = [[T-0x7F48]] / +4, K = [T-0x7F34], Z = [T-0x7EF4], cfg = [T-0x7FF8].
 *   record    0A78 / 0A7C = (-1.0, -400.0); the moby segment at rec+0xC (bit 31: base [[T-0x7F38]+4], else [[T-0x7F38]])
 *             copied word by word into the segment ring up to 0x00020000 / 0x00041738 (not copied), the index word
 *             after a 0x141EFC / 0x341EFC header relocated (0x12 -> 0xF7, else + 0xD8: c18 -> c247, bones c32+ ->
 *             c248+), RETURN appended and CALLed; FP [[T-0x7F24]+0x1B4]; 00ADEEC0([inst+0x14] >> 31); formats of
 *             md = mesh[0xD] ((md + 0xC) * 8 in [T-0x7F1C], all); VP [[T-0x7F18] + md*4 + 0x290]; the moby leaf 0069B894.
 *   epilogue  (after the last draw: not part of any draw's state) 1828/182C, 0310 = 0, 183C = 1, formats, 0A68 /
 *             0A78 / 0A7C / 1738 = 0, 0A70 = 1, 0A38 = 1.0.
 * A segment whose bone area is the SPU's (zero pad after c18, m30_parse) is copied while igMobyConst may still be
 * filling it: its relocated bones (c248+) are unknown (R2NV_D_CINC, unk=seg).
 */
#include <cmath>

namespace {

/* fmsubs a * c - b rounded once to single, as the Cell (and the lifted ppu_fmas: round-to-odd double, then single) */
uint32_t ovl_fmsubs(float a, float c, float b)
{
    if (b != b) return fbits(b) | 0x00400000u;
    if (c != c) return fbits(c) | 0x00400000u;
    const double p = (double)a * (double)c, nb = -(double)b;   /* p exact: 24 x 24 bits */
    double r = p + nb;
    const double bv = r - p, err = (p - (r - bv)) + (nb - bv);   /* TwoSum: r + err == p - b exactly */
    if (err != 0 && r == r && std::isfinite(r)) {
        uint64_t u; memcpy(&u, &r, 8);
        if (!(u & 1)) r = std::nextafter(r, err > 0 ? HUGE_VAL : -HUGE_VAL);
    }
    return fbits((float)r);
}

/* the guest's segment copy (into the segment ring, [T-0x7F40]) and the RSX's CALL of it: the copy's words, 0 = no
   well-formed segment there (no terminator within the cap) */
uint32_t ovl_copy(S2& s, uint32_t ea)
{
    std::vector<uint32_t> w;
    uint32_t p = ea;
    for (;;) {
        if (!ea_ok(p) || !ea_ok(p + 4) || w.size() >= 0x4000) return 0;
        const uint32_t v = ld32(p);
        if (v == 0x00020000u || v == 0x00041738u) break;
        w.push_back(v);
        if (v == 0x00141EFCu || v == 0x00341EFCu) {
            const uint32_t x = ld32(p + 4);
            w.push_back(x == 0x12 ? 0xF7u : x + 0xD8u);
            p += 8;
        } else p += 4;
    }
    w.push_back(0x00020000u);
    s2_words_rd(s, [&w](uint32_t i) { return w[i]; }, (uint32_t)w.size(), true);
    return (uint32_t)w.size();
}

void ovl_body(S2& s, M30& m, ppu_context* ctx, uint32_t recs, uint32_t n)
{
    const uint32_t T = m.T, vw = ld32(T - 0x7F48), cfg = ld32(T - 0x7FF8);
    const uint32_t W = ld32(vw), H = ld32(vw + 4);
    m.used += 0x2000;   /* 00637B7C's transfers (<= 3 x 0x7FC-wide chunks) and the prologue words */
    s2_tex(s, 0, (uint32_t)ctx->gpr[1] - 0xB0);
    auto& g = s.st.reg;
    g[0x1D94] = 1;
    const float K = bitsf(m.K), Z = bitsf(ld32(T - 0x7EF4));
    const float kc = (float)((double)bitsf(ld32(cfg + 0x114)) * (double)K);
    s2_c(s, 246, fbits((float)((double)(float)W * (double)kc)), 0, 0, 0);
    g[0x0A20] = ovl_fmsubs((float)W, K, Z);
    g[0x0A24] = ovl_fmsubs((float)H, K, Z);
    g[0x0A68] = 1;
    g[0x0310] = 1;
    g[0x0314] = 0x80018001u; g[0x0318] = 0x80028002u;
    g[0x031C] = 0xF0F0F0F0u;
    g[0x1FF8] = ld32(cfg + 0x118);
    const uint32_t seg_tab = ld32(T - 0x7F38), fp = ld32(ld32(T - 0x7F24) + 0x1B4), vp_tab = ld32(T - 0x7F18);
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t rec = recs + 0x10 * i, sv = ld32(rec + 0xC);
        const uint32_t ea = (sv & 0x7FFFFFFFu) + ld32(seg_tab + (sv >> 31 ? 4u : 0u));
        m.used += 0x100 + (ld32(fp + 0x14) ? ((ld32(fp) + 0xFu) & ~0xFu) + 0x40 : 0u);   /* + a ring copy of the FP */
        g[0x0A78] = 0xBF800000u; g[0x0A7C] = 0xC3C80000u;
        const bool spu = ld32(ea) == m30_hdr(0x1EFC, 5) && ld32(ea + 4) == 0x12 && ld32(ea + 0x18) == 0 && ld32(ea + 0x1C) == 0;
        const uint32_t nw = ovl_copy(s, ea);
        m.used += 4 * nw + 0x20;
        if (!nw || spu) {
            if (!nw) s.unp = true;
            for (uint32_t c = 248; c < R2NV_MAX_C; c++) s.st.unkc(c);
        }
        s.st.c.erase(s.st.c.lower_bound(R2NV_MAX_C), s.st.c.end());   /* bones past the token range: not tracked */
        s2_fp(s, fp);
        const uint32_t inst = ld32(ld32(rec + 8)), l = ld32(inst + 0x14) >> 31;
        static const uint32_t o[6] = {0, 8, 0xC, 0x10, 0x14, 0x18};
        for (uint32_t j = 0; j < 6; j++) g[0x1680 + 4 * j] = l << 31 | o[j];
        const uint32_t mesh = ld32(rec + 4) & ~0xFu, md = ld8(mesh + 0xD);
        s2_formats(s, (md + 0xC) * 8 + 4, (md + 0xC) * 8, 0xFFFFFFFFu);
        s2_vp(s, ld32(vp_tab + md * 4 + 0x290));
        mob_leaf_rec(s, m, rec);
    }
}

void ovl_run(ppu_context* ctx, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
{
    mob_run(ctx, bucket, opd, seq, frame, seq_rec,
            [ctx](S2& s, M30& m, uint32_t recs, uint32_t n) { ovl_body(s, m, ctx, recs, n); });
}

} // namespace
