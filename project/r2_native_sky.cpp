/*
 * R2_NATIVE=shadow token model of the SKY record-run callbacks (buckets 0x1A-0x1F; NATIVE_RE §13, NCS_MAP_MISC.md §1).
 * Not a translation unit of its own: r2_native.cpp includes it after its anonymous namespace (S2 helpers visible),
 * then r2_native_fixed.cpp / r2_native_decal.cpp, which reuse misc_draw / misc_out below.
 *
 * Callbacks (registered per view by 0065B6E8 and in the reflection sub-view 00649EA4), r30 = [r2 - 0x6E98]:
 *   0065A480  0x1A dome         rec0 only: c32..35 = 16 words at [rec+8], one DRAW_ARRAYS triangle strip
 *   0065AD24  0x1B / 0x1E items per record: c32..35, tex 0 = item[2], DRAW_INDEX_ARRAY (item[0], u16 item[4]); blend
 *   0065A858  0x1C / 0x1F items 0065AD24 with blend (0, 1, 0x302, 0x303), FP +0x124 (slot 0 patched from sky+0xA0)
 *   0065B15C  0x1D clouds       rec0 only: the dome draw with c36..41 from 00659AC0 (lifted, called here), tex 4-6
 * RE: q16\dec28.c (0065A480 / 0065AD24 / 0065B15C), q16\misc\dec_sky.c (0065A858, 00659AC0, 00ADD730), dec10.c
 * (00A92DD0, 00A92CDC), dec11.c (00AD74F4). Nothing is written to guest memory except free stack below r1 (00659AC0).
 */
namespace {

/* One guest draw: the run's register / constant state, then SET_BEGIN_END(prim) and the raw 0x1814 / 0x1824 words
   (first = w & 0xFFFFFF, count = (w >> 24) + 1, exactly what the guest stores). Tokens + an RSX record.
   rep != 0: the draw is bracketed by a report (17C8 = 1 before, 1800 = rep after: clr=1 / rep=). */
void misc_draw(S2& s, uint32_t prim, bool arrays, const uint32_t* w, uint32_t nw, uint32_t rep = 0)
{
    std::string d;
    char hb[48];
    snprintf(hb, sizeof hb, "d %u", s.draws);
    d = hb;
    for (const auto& [m, v] : s.st.reg) tok(d, "%04X=%08X", m, v);
    if (s.st.has_vpw) tok(d, "vpw=%X:%08X", s.st.vpw_n, s.st.vpw_h);
    for (const auto& [id, v] : s.st.c) tok_c(d, id, v.data());
    snprintf(hb, sizeof hb, " draw=%02X:%c:", prim, arrays ? 'A' : 'I');
    d += hb;
    if (!nw) d += '-';
    for (uint32_t i = 0; i < nw; i++) {
        snprintf(hb, sizeof hb, "%s%X+%X", i ? "," : "", w[i] & 0xFFFFFFu, (w[i] >> 24) + 1);
        d += hb;
    }
    const bool unp = s.unp;
    if (rep) tok(d, "clr=1");
    if (unp) tok(d, "unp=flags");
    if (rep) tok(d, "rep=%08X", rep);
    s.unp = false;
    s.body += d;
    s.body += '\n';
    if (s.nd) {
        r2nv_ndraw& r = s.nd->emplace_back();
        memset(&r, 0, sizeof r);
        auto has = [&](uint32_t m, uint32_t& out) { const auto it = s.st.reg.find(m); if (it == s.st.reg.end()) return false; out = it->second; return true; };
        /* the RSX side draws indexed triangles only: array draws (no 181C) and anything but prim 5 are skipped there */
        bool contiguous = !arrays && prim == 5;
        for (uint32_t i = 1; i < nw && contiguous; i++) contiguous = (w[i] & 0xFFFFFFu) == ((w[0] & 0xFFFFFFu) + 0x100 * i);
        r.flags = (has(0x1738, r.r1738) ? R2NV_D_HAS1738 : 0u) | (contiguous ? 0u : R2NV_D_DEFERRED) | (unp ? R2NV_D_UNP : 0u) |
                  (has(0x1690, r.r1690) ? R2NV_D_HAS1690 : 0u) |
                  (!arrays && has(0x181C, r.r181c) && has(0x1820, r.r1820) ? R2NV_D_HAS181C : 0u) |
                  (has(0x1834, r.r1834) ? R2NV_D_HAS1834 : 0u) | (has(0x183C, r.r183c) ? R2NV_D_HAS183C : 0u) |
                  (rep ? R2NV_D_CLR | R2NV_D_REP : 0u);
        r.rep = rep;
        r.first = nw ? w[0] & 0xFFFFFFu : 0;
        for (uint32_t i = 0; i < nw; i++) r.count += (w[i] >> 24) + 1;
        for (const auto& [id, v] : s.st.c) {
            if (r.nc == R2NV_MAX_C) { r.flags |= R2NV_D_COVF; break; }
            r.cid[r.nc] = (uint16_t)id; memcpy(r.cv[r.nc], v.data(), 16); r.nc++;
        }
        for (const auto& [m, v] : s.st.reg) {
            if (r.nw == R2NV_MAX_W) { r.flags |= R2NV_D_WOVF; break; }
            r.wm[r.nw] = (uint16_t)m; r.wv[r.nw] = v; r.nw++;
        }
        if (s.fph && !s.st.reg.count(0x08E4)) { r.flags |= R2NV_D_FPH; r.fp_len = s.fph_len; r.fp_hash = s.fph_hash; }
    }
    s.draws++;
}

void misc_out(S2& s, bool ok, uint32_t bucket, uint32_t emitter, uint32_t seq, uint32_t seq_rec, std::vector<r2nv_ndraw>& nd)
{
    if (g_r2nv_emit && seq_rec) r2nv_push_run(seq_rec, nd.data(), (uint32_t)nd.size());
    if (g_r2nv_vfy) r2nv_vfy_pred(ok, s.draws, s.body.data(), s.body.size());
    if (!seq || !g_ncs.f) return;
    fprintf(g_ncs.f, "run seq %u bucket 0x%02X emitter 0x%08X draws %u%s\n%s", seq, bucket & 0xFF, emitter, s.draws,
            ok ? "" : " unsupported", s.body.c_str());
    fflush(g_ncs.f);
}

/* 00AD74F4(gctx, 0x20, m): c32..35 = the 16 words at m */
void misc_c32(S2& s, uint32_t m)
{
    for (uint32_t j = 0; j < 4; j++) s2_c_ea(s, 32 + j, m + 16 * j);
}

/* 00A92DD0(gctx, a, b, c, d): BLEND_FUNC_SFACTOR = a | c << 16, BLEND_FUNC_DFACTOR = b | d << 16 */
void misc_blend(S2& s, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    s.st.reg[0x0314] = a | c << 16;
    s.st.reg[0x0318] = b | d << 16;
}

/* the dome / cloud draw of 0065A480 / 0065B15C: 1714 x3 = 0, TRIANGLE_STRIP, DRAW_ARRAYS 0+100, 100+100, 200+58 */
void sky_dome_draw(S2& s)
{
    s.st.reg[0x1714] = 0;
    static const uint32_t w[3] = {0xFF000000u, 0xFF000100u, 0x57000200u};
    misc_draw(s, 6, true, w, 3);
}

/* 0065AD24 / 0065A858 per record: c32..35, tex 0 = item[2] (cache gctx+0x1C), 1714 = 0, TRIANGLES with the
   DRAW_INDEX_ARRAY words of u16 count item[4] from item[0] (256-index words, then the remainder) */
void sky_items(S2& s, uint32_t recs, uint32_t n)
{
    std::vector<uint32_t> w;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t rec = recs + 0x10 * i, item = ld32(rec + 4);
        misc_c32(s, ld32(rec + 8));
        s2_tex(s, 0, ld32(item + 8));
        s.st.reg[0x1714] = 0;
        const uint32_t cnt = ld16(item + 4), full = cnt >> 8, rem = cnt & 0xFF;
        uint32_t base = ld32(item) | 0xFF000000u;
        w.clear();
        for (uint32_t k = 0; k < full; k++) w.push_back(base + 0x100 * k);
        base += full * 0x100;
        if (rem) w.push_back((rem - 1) << 24 | (base & 0xFFFFFFu));
        misc_draw(s, 5, false, w.data(), (uint32_t)w.size());
    }
}

/* FP slots s0.. of fp patched from src (rows of 4 words, rotl16), then 00A931B4 */
void sky_fp(S2& s, uint32_t fp, uint32_t s0, uint32_t n, uint32_t src)
{
    if (n) s2_patch(s, fp, s0, n, 0x18 + 4 * s0, src);
    s2_fp(s, fp);
}

void sky_run(ppu_context* ctx, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
{
    const uint32_t emitter = ld32(opd), r2 = ld32(opd + 4);
    const uint32_t recs = (uint32_t)ctx->gpr[3], n = (uint32_t)ctx->gpr[4];
    static std::mutex mu;
    std::lock_guard<std::mutex> lk(mu);
    if (seq) ncs_open(frame);
    static std::vector<r2nv_ndraw> nd;
    nd.clear();
    S2 s;
    s.nd = g_r2nv_emit ? &nd : nullptr;
    const uint32_t t = ld32(r2 - 0x6E98);   /* the sky callbacks' r30 */
    const uint32_t gp = ld32(t - 0x7F58);
    s.gctx = ea_ok(gp) ? ld32(gp) : 0;
    const uint32_t sky = ld32(t - 0x7FD8);
    /* n is not checked: the dome / clouds read rec0 whatever n is, the item loops are while (i != n) */
    const bool ok = ea_ok(s.gctx) && ea_ok(sky);
    if (ok) {
        const uint32_t vptab = ld32(t - 0x7F50), fptab = ld32(t - 0x7F4C), dat = ld32(sky);
        s.va_cfg = ld32(t - 0x7F54);
        for (uint32_t u = 0; u < 15; u++) s.tex[u] = ld32(s.gctx + 0x1C + 4 * u);
        s.vp_cur = ld32(s.gctx + 0x60); s.fp_cur = ld32(s.gctx + 0x5C); s.va_mask = ld16(s.gctx + 0x18);
        s.st.reg[0x183C] = 0;
        s.st.reg[0x0A70] = 0;
        if (emitter == 0x0065A480u) {
            s2_formats(s, 0x2C, 0x28, 3);
            s.st.reg[0x1680] = ld32(sky + 4); s.st.reg[0x1684] = ld32(sky + 4) + 0x10;
            s2_vp(s, ld32(vptab + 0x60));
            misc_c32(s, ld32(recs + 8));
            s2_c_ea(s, 42, sky + 0x90);
            sky_fp(s, ld32(fptab + 0x114), 1, 4, sky + 0xB0);
            sky_dome_draw(s);
        } else if (emitter == 0x0065B15Cu) {
            const uint32_t m = ld32(recs + 8);
            uint32_t fp;
            if (ld32(m + 0x40) == 0) { s.st.reg[0x0310] = 0; fp = ld32(fptab + 0x11C); }
            else { s.st.reg[0x0310] = 1; misc_blend(s, 0x302, 0x303, 0, 0x303); fp = ld32(fptab + 0x118); }
            s2_formats(s, 0x2C, 0x28, 0xFFFFFFFFu);
            s.st.reg[0x1680] = ld32(sky + 4); s.st.reg[0x1684] = ld32(sky + 4) + 0x10; s.st.reg[0x1688] = ld32(sky + 4) + 0x14;
            s2_vp(s, ld32(vptab + 0x64));
            misc_c32(s, m);
            /* 00659AC0 x2 into r1+0x70 / r1+0xA0 of its frame, then 00ADD730(0x24, 6 rows): c36..41 */
            const uint32_t r1 = (uint32_t)ctx->gpr[1], out = (r1 - 0x1000) & ~0xFu;
            for (uint32_t h = 0; h < 2; h++) {
                ppu_context c2 = *ctx;
                c2.gpr[1] = (r1 - 0x800) & ~0xFu;
                c2.gpr[2] = r2;
                c2.gpr[3] = out + 0x30 * h;
                c2.gpr[5] = sky + (h ? 0x40 : 0x28);
                c2.gpr[6] = dat + (h ? 0x7C : 0x60);
                const uint64_t f1 = ((uint64_t)ld32(sky + 0x10) << 32) | ld32(sky + 0x14);
                memcpy(&c2.fpr[1], &f1, 8);
                func_00659AC0(&c2);
            }
            for (uint32_t j = 0; j < 6; j++) s2_c_ea(s, 36 + j, out + 16 * j);
            s2_c_ea(s, 42, sky + 0x90);
            sky_fp(s, fp, 1, 4, sky + 0xB0);
            s2_tex(s, 4, ld32(dat + 0xE8));
            s2_tex(s, 5, ld32(dat + 0xEC));
            s2_tex(s, 6, ld32(dat + 0xF0));
            sky_dome_draw(s);
        } else {
            const bool c = emitter == 0x0065A858u;
            s.st.reg[0x0310] = 1;
            if (c) misc_blend(s, 0, 1, 0x302, 0x303); else misc_blend(s, 0x302, 0x303, 0, 0x303);
            s2_formats(s, 0x34, 0x30, 0xFFFFFFFFu);
            const uint32_t v = ld32(dat + 0xF8), ib = ld32(dat + 0xFC);
            s.st.reg[0x1680] = v; s.st.reg[0x1684] = v + 8; s.st.reg[0x1688] = v + 0xC;
            s2_vp(s, ld32(vptab + 0x68));
            s.st.reg[0x181C] = ib & 0x1FFFFFFFu;
            s.st.reg[0x1820] = (ib >> 31) | 0x10u;
            if (c) sky_fp(s, ld32(fptab + 0x124), 0, 1, sky + 0xA0);
            else sky_fp(s, ld32(fptab + 0x120), 0, 0, 0);
            sky_items(s, recs, n);
        }
    }
    misc_out(s, ok, bucket, emitter, seq, seq_rec, nd);
}

} // namespace
