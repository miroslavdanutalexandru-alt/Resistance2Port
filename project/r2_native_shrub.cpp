/* ---- shrubs / foliage (NATIVE_RE §12, q16\NCS_MAP_SHRUB.md): the record-run callbacks the registrar 00672BA0 installs
 * for buckets 3 / 5 (00675F70, the pre-pass), 0x11 00679760 (+ its flags&8 handoff 006780A4), 0x12 0067BB94,
 * 0x20 00677A6C, 0x21 0067B5C4, 0x26 00674D98, 0x2E 00675228, 0x32 006773B4, 0x33 0067AFC0, 0x42 0067472C,
 * 0x43 00678F18 and 0x44 0067AA3C. 0x2A (006729C0) stays on RSX by design (no dispatch: its runs stay unjudged):
 * each record calls a fn pointer that comes from either the runtime object at G+0x38 (fixed OPD 0xDC3870 -> 00612D18,
 * a separate ~400-line emitter) or the level asset's material +0x18 (data-driven), like tie 0x2B (§9.13c, §12).
 * Included by r2_native.cpp inside its anonymous namespace (S2 helpers). Same contract as s2_run: tokens for every
 * guest draw the callback will emit, from the guest data it reads, nothing written to guest memory.
 * Records (0x10): u16 +2 >> 12 flags, +4 instance, u16 +8 rep index, byte +0xA c20 byte, byte +0xB sel, float +0xC
 * distance (3 / 5: the first record's +0xC points at c25-c27). The instance carries everything a draw needs (c18 / c19
 * at +0x60, 1738 +0x44, 181C +0x40, count +0x48, material +0x50 / +0x52, ...): one draw per record, indices 0..count-1.
 * Wind (006745A8, 0x12 / 0x21 / 0x33 / 0x44): c24 / c25 and FP rows 6-10 from level-static data (no frame time).
 * RE: q16\dec_shrub1.c (callbacks, 00ADEC40), dec_shrub2.c (00636000, 0064D8F0, 006745A8, 0067582C, 006769A4,
 * 006780A4, 00679E7C, 00A92DD0). */
struct Sh {
    S2 s;
    uint32_t r2 = 0, stoc = 0, mats = 0, rep_base = 0, rep_n = 0, cnt = 0, lm_def = 0, k = 0;
};

inline float sh_f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
inline uint32_t sh_u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

/* 00652FBC(b): texture descriptor b of the table at [[[r2-0x6EA8]-0x8000]+0x90] */
uint32_t sh_tex652(const Sh& h, uint32_t b) { return ld32(ld32(ld32(h.r2 - 0x6EA8) - 0x8000) + 0x90) + b * 0x20; }

/* One draw (00ADEC40 / the inline tails): DRAW_INDEX_ARRAY of indices 0..count-1 in 256-index chunks */
void sh_draw(Sh& h, uint32_t inst, uint32_t rep)
{
    S2& s = h.s;
    const uint32_t cnt = ld16(inst + 0x48);
    std::string d;
    char hb[32];
    snprintf(hb, sizeof hb, "d %u", s.draws);
    d = hb;
    for (const auto& [m, v] : s.st.reg) tok(d, "%04X=%08X", m, v);
    if (s.st.has_vpw) tok(d, "vpw=%X:%08X", s.st.vpw_n, s.st.vpw_h);
    for (const auto& [id, v] : s.st.c) tok_c(d, id, v.data());
    std::string r = "draw=05:I:";
    if (!cnt) r += "-";
    for (uint32_t c = 0; c < cnt; c += 256) {
        snprintf(hb, sizeof hb, "%s%X+%X", c ? "," : "", c, cnt - c < 256 ? cnt - c : 256u);
        r += hb;
    }
    d += ' ';
    d += r;
    const uint32_t repw = ((rep << 4) + 0x1000u) | 0x1000000u;
    if (rep) tok(d, "clr=1");
    const bool unp = s.unp;
    if (unp) tok(d, "unp=flags");
    if (rep) tok(d, "rep=%08X", repw);
    s.unp = false;
    s.body += d;
    s.body += '\n';
    if (s.nd) {
        r2nv_ndraw& rd = s.nd->emplace_back();
        memset(&rd, 0, sizeof rd);
        auto has = [&](uint32_t m, uint32_t& out) { const auto it = s.st.reg.find(m); if (it == s.st.reg.end()) return false; out = it->second; return true; };
        uint32_t dummy = 0;
        rd.flags = (has(0x1738, rd.r1738) ? R2NV_D_HAS1738 : 0u) | (unp ? R2NV_D_UNP : 0u) | (rep ? R2NV_D_CLR | R2NV_D_REP : 0u) |
                   (has(0x1690, rd.r1690) ? R2NV_D_HAS1690 : 0u) |
                   (has(0x181C, rd.r181c) && has(0x1820, rd.r1820) ? R2NV_D_HAS181C : 0u) |
                   (has(0x1834, rd.r1834) ? R2NV_D_HAS1834 : 0u) | (has(0x183C, rd.r183c) ? R2NV_D_HAS183C : 0u) |
                   (has(0x1E98, dummy) ? R2NV_D_COND : 0u);
        rd.rep = repw;
        rd.first = 0;
        rd.count = cnt;
        for (const auto& [id, v] : s.st.c) {
            if (rd.nc == R2NV_MAX_C) { rd.flags |= R2NV_D_COVF; break; }
            rd.cid[rd.nc] = (uint16_t)id; memcpy(rd.cv[rd.nc], v.data(), 16); rd.nc++;
        }
        for (const auto& [m, v] : s.st.reg) {
            if (rd.nw == R2NV_MAX_W) { rd.flags |= R2NV_D_WOVF; break; }
            rd.wm[rd.nw] = (uint16_t)m; rd.wv[rd.nw] = v; rd.nw++;
        }
        if (s.fph && !s.st.reg.count(0x08E4)) { rd.flags |= R2NV_D_FPH; rd.fp_len = s.fph_len; rd.fp_hash = s.fph_hash; }
    }
    s.draws++;
}

/* c18 / c19 = inst[0x60..0x7F], 1738, 181C / 1820 (00ADEC40 and the inline tails) */
void sh_tail(Sh& h, uint32_t inst)
{
    S2& s = h.s;
    s2_c_ea(s, 18, inst + 0x60); s2_c_ea(s, 19, inst + 0x70);
    s.st.reg[0x1738] = ld32(inst + 0x44) & 0x7FFFFFFFu;
    const uint32_t w = ld32(inst + 0x40);
    s.st.reg[0x181C] = w & 0x1FFFFFFFu;
    s.st.reg[0x1820] = (w >> 31) | 0x10u;
}

uint32_t sh_1e98(const Sh& h, uint32_t rec) { return s2_1e98(h.rep_base, h.rep_n, ld16(rec + 8)); }

/* c4 of 0067582C / 006769A4 / 006780A4: (2f, -f, f, g), f / g = u16 inst+0x7C / +0x7E * K; 00679E7C: (0, -0, 0, g) */
void sh_c4(Sh& h, uint32_t inst, bool e7c)
{
    const float k = sh_f(h.k);
    const uint32_t f = sh_u((float)ld16(inst + 0x7C) * k), g = sh_u((float)ld16(inst + 0x7E) * k);
    if (e7c) s2_c(h.s, 4, 0, 0x80000000u, 0, g);
    else s2_c(h.s, 4, f32_dbl(f), f ^ 0x80000000u, f, g);
}

uint32_t sh_183c(uint32_t b) { return ((b ^ 2u) >> 1) & 1; }

void sh_1aec_sel(Sh& h, uint32_t inst, uint32_t sel, uint32_t mat)
{
    if (sel & 6) s2_1aec(h.s, sh_tex652(h, ld8(inst + 0x59)), mat);
    else s2_1aec_off(h.s);
}

void sh_lm(Sh& h, uint32_t inst)
{
    const uint32_t b = ld8(inst + 0x58);
    s2_tex(h.s, 12, b < 0xFF ? ld32(h.mats + 0x70) + b * 0x20 : h.lm_def);
}

/* 0067582C (e7c = false) / 00679E7C (true): material + optional second material (has2: u16 inst+0x52, the callers pass
   0 for none), FP [tab + (p << 5 | has2 << 6 | sel) * 4 + 0x1DC / 0x6DC] */
void sh_two(Sh& h, uint32_t inst, uint32_t sel, uint32_t p, bool has2, bool e7c)
{
    S2& s = h.s;
    const uint32_t idx = ld16(inst + 0x50), mat = s.mat_base + idx * 0x80;
    sh_c4(h, inst, e7c);
    const uint32_t fp = ld32(s.fp_tab + ((p << 5) | (has2 ? 0x40u : 0u) | sel) * 4 + (e7c ? 0x6DCu : 0x1DCu));
    const bool matc = idx != s.m1, fpc = fp != s.fpc;
    bool any = false;
    if (matc || fpc) {
        s.fpc = fp;
        s2_patch(s, fp, 1, ld8(h.cnt + sel), 0x1C, mat + 0x30);
        if (matc) {
            s.m1 = idx;
            for (uint32_t u = 0; u < 4; u++) s2_tex(s, u, ld32(mat + 4 * u));
            s2_c(s, 21, ld32(mat + 0x68), 0, 0, 0);
            s.st.reg[0x183C] = sh_183c(ld8(inst + 0x56));
        }
        any = true;
    }
    if (!has2) s.m2 = 0xFFFFFFFFu;
    else {
        const uint32_t idx2 = ld16(inst + 0x52), mat2 = s.mat_base + idx2 * 0x80;
        if (idx2 != s.m2 || fpc) {
            s2_patch(s, fp, 0xB, ld8(h.cnt + sel), 0x44, mat2 + 0x30);
            if (idx2 != s.m2) for (uint32_t u = 0; u < 4; u++) s2_tex(s, 8 + u, ld32(mat2 + 4 * u));
            any = true;
        }
        s.m2 = idx2;
        sh_lm(h, inst);
    }
    if (any) s2_fp(s, fp);
    if (!e7c) {
        const uint32_t t4 = ld32(h.mats + 0x48) + (uint32_t)ld16(inst + 0x4E) * 0x40;
        s2_tex(s, 4, t4); s2_tex(s, 14, t4 + 0x20);
    }
    sh_1aec_sel(h, inst, sel, mat);
}

/* 006769A4: one material, FP [tab + (p << 5 | sel) * 4 + 0x3DC] */
void sh_69a4(Sh& h, uint32_t inst, uint32_t sel, uint32_t p)
{
    S2& s = h.s;
    const uint32_t idx = ld16(inst + 0x50), mat = s.mat_base + idx * 0x80;
    sh_c4(h, inst, false);
    const uint32_t fp = ld32(s.fp_tab + ((p << 5) | sel) * 4 + 0x3DC);
    const bool matc = idx != s.m1, fpc = fp != s.fpc;
    if (matc || fpc) {
        s.fpc = fp;
        s2_patch(s, fp, 1, ld8(h.cnt + sel), 0x1C, mat + 0x30);
        s2_fp(s, fp);
        if (matc) {
            s.m1 = idx;
            for (uint32_t u = 0; u < 4; u++) s2_tex(s, u, ld32(mat + 4 * u));
            s2_c(s, 21, ld32(mat + 0x68), 0, 0, 0);
            s.st.reg[0x183C] = sh_183c(ld8(inst + 0x56));
        }
    }
    sh_1aec_sel(h, inst, sel, mat);
}

/* 006745A8 (wind): c24 / c25 = 8 words at [STOC-0x7F0C]; rows 6-10 of the 128 FPs at [STOC-0x7F10] from [STOC-0x7F14] */
void sh_wind(Sh& h)
{
    const uint32_t k = ld32(h.stoc - 0x7F0C);
    s2_c_ea(h.s, 24, k); s2_c_ea(h.s, 25, k + 16);
    const uint32_t fps = ld32(h.stoc - 0x7F10), src = ld32(h.stoc - 0x7F14);
    for (uint32_t e = 0; e < 128; e++) if (const uint32_t fp = ld32(fps + 4 * e)) s2_patch(h.s, fp, 6, 5, 0x30, src);
}

/* 0064D8F0(1, 1): tex 6 / 5 of the context at [[TOC3-0x7F34]] (TOC3 = [r2-0x6EB4]) */
void sh_64d8f0(Sh& h)
{
    const uint32_t t3 = ld32(h.r2 - 0x6EB4);
    if (ld32(ld32(t3 - 0x7F34)) != h.s.gctx) { h.s.unp = true; return; }
    s2_tex(h.s, 6, ld8(ld32(ld32(t3 - 0x7F38)) + 0xC80) ? ld32(t3 - 0x7F30) : ld32(t3 - 0x7F24));
    s2_tex(h.s, 5, ld32(ld32(t3 - 0x7F28) + 0x9BC));
}

/* 00636000(dist): 0A78 / 0A7C (POLYGON_OFFSET) from the clamped distance, into the context [[TOC6-0x7FF8]+0x340] */
void sh_636000(Sh& h, uint32_t dist)
{
    const uint32_t t6 = ld32(h.r2 - 0x6EE0);
    if (ld32(ld32(t6 - 0x7FF8) + 0x340) != h.s.gctx) return;
    const float mx = sh_f(ld32(t6 - 0x7FC4)), lo = sh_f(ld32(t6 - 0x7FBC));
    float x = sh_f(dist) * sh_f(ld32(t6 - 0x7FCC));
    if (x - lo < 0.0f) x = lo;
    const float y = (x - mx < 0.0f) ? x : mx;
    const float a = fmaf(y, sh_f(ld32(t6 - 0x7FB4)), -sh_f(ld32(t6 - 0x7FAC)));
    h.s.st.reg[0x0A78] = sh_u(fmaf(y, sh_f(ld32(t6 - 0x7FA4)), -mx));
    h.s.st.reg[0x0A7C] = f32_dbl(sh_u(a));
}

/* 00A92DD0: BLEND_FUNC_SFACTOR / DFACTOR */
void sh_blend(Sh& h, uint32_t sf, uint32_t df, uint32_t sa, uint32_t da)
{
    h.s.st.reg[0x0314] = sf | sa << 16;
    h.s.st.reg[0x0318] = df | da << 16;
}

void sh_c20(Sh& h, uint32_t w) { s2_c(h.s, 20, 0x40000000u, 0x40000000u, 0x40000000u, w); }
uint32_t sh_c20w(const Sh& h, uint32_t b) { return sh_u((float)b * sh_f(ld32(h.stoc - 0x7F04))); }

/* 0x20 / 0x21 / 0x26: c20.w from the record's byte (0: [STOC-0x7F48]) while it or the previous one is nonzero */
void sh_c20upd(Sh& h, uint32_t b, uint32_t& prev)
{
    if (!b && !prev) return;
    sh_c20(h, b ? sh_c20w(h, b) : ld32(h.stoc - 0x7F48));
    prev = b;
}

void sh_std(Sh& h, uint32_t n)
{
    static const uint32_t v[5] = {0x80000000u, 0x80000008u, 0x8000000Cu, 0x80000010u, 0x80000014u};
    for (uint32_t j = 0; j < n; j++) h.s.st.reg[0x1680 + 4 * j] = v[j];
}

void sh_formats(Sh& h, uint32_t mask) { s2_formats(h.s, 0x54, 0x50, mask); }

/* 006780A4 (0x11's flags&8 handoff): phase 1 until a flags change to a record with flags&4, then phase 2 */
void sh_handoff(Sh& h, uint32_t recs, uint32_t n)
{
    S2& s = h.s;
    sh_formats(h, 0xF);
    uint32_t prevf = 0xFFFFFFFFu, mp = 0, m2p = 0, fp = 0, i = 0;
    for (; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, inst = ld32(rec + 4);
        if (f != prevf) {
            if (f & 4) { mp = m2p = 0; break; }
            if (!(f & 2)) { s.st.reg[0x1748] = 0x1847; s2_vp(s, ld32(s.vp_tab + 0x164)); fp = ld32(s.fp_tab + 0x3EC); }
            else { s.st.reg[0x1748] = 0x1823; s2_vp(s, ld32(s.vp_tab + 0x144)); fp = ld32(s.fp_tab + ((f & 1) ? 0x2EC : 0x1EC)); }
            s2_fp(s, fp);
        }
        s2_c_ea(s, 18, inst + 0x60); s2_c_ea(s, 19, inst + 0x70);
        s.st.reg[0x1738] = ld32(inst + 0x44) & 0x7FFFFFFFu;
        sh_c4(h, inst, false);
        const uint32_t mat = s.mat_base + (uint32_t)ld16(inst + 0x50) * 0x80;
        s2_patch(s, fp, 1, 3, 0x1C, mat + 0x30);
        s2_tex(s, 0, ld32(mat)); s2_tex(s, 2, ld32(mat + 8));
        s.st.reg[0x183C] = sh_183c(ld8(inst + 0x56));
        mp = mat;
        s2_1aec(s, sh_tex652(h, ld8(inst + 0x59)), mat);
        m2p = 0;
        if (f & 2) {
            s2_tex(s, 4, ld32(h.mats + 0x48) + (uint32_t)ld16(inst + 0x4E) * 0x40);
            if (f & 1) {
                const uint32_t mat2 = s.mat_base + (uint32_t)ld16(inst + 0x52) * 0x80;
                s2_patch(s, fp, 0xB, 3, 0x44, mat2 + 0x30);
                s2_tex(s, 8, ld32(mat2)); s2_tex(s, 10, ld32(mat2 + 8));
                m2p = mat2;
                sh_lm(h, inst);
            }
        }
        s2_fp_ring(s, fp);
        const uint32_t w = ld32(inst + 0x40);
        s.st.reg[0x181C] = w & 0x1FFFFFFFu;
        s.st.reg[0x1820] = (w >> 31) | 0x10u;
        s.st.reg[0x1E98] = sh_1e98(h, rec);
        sh_draw(h, inst, 0);
        prevf = f;
    }
    s2_1aec_off(s);
    sh_formats(h, 7);
    for (; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, inst = ld32(rec + 4);
        if (f != prevf) {
            if (!(f & 2)) { s.st.reg[0x1748] = 0x1847; s2_vp(s, ld32(s.vp_tab + 0x160)); fp = ld32(s.fp_tab + 0x3DC); }
            else { s.st.reg[0x1748] = 0x1823; s2_vp(s, ld32(s.vp_tab + 0x140)); fp = ld32(s.fp_tab + ((f & 1) ? 0x2DC : 0x1DC)); }
            s2_fp(s, fp);
        }
        sh_c4(h, inst, false);
        const uint32_t mat = s.mat_base + (uint32_t)ld16(inst + 0x50) * 0x80;
        if (mat != mp) {
            s2_tex(s, 0, ld32(mat)); s2_tex(s, 2, ld32(mat + 8));
            s.st.reg[0x183C] = sh_183c(ld8(inst + 0x56));
        }
        if (f & 2) {
            s2_tex(s, 4, ld32(h.mats + 0x48) + (uint32_t)ld16(inst + 0x4E) * 0x40);
            if (f & 1) {
                const uint32_t mat2 = s.mat_base + (uint32_t)ld16(inst + 0x52) * 0x80;
                if (mat2 != m2p) { s2_tex(s, 8, ld32(mat2)); s2_tex(s, 10, ld32(mat2 + 8)); m2p = mat2; }
                sh_lm(h, inst);
            }
        }
        s.st.reg[0x1E98] = sh_1e98(h, rec);
        sh_tail(h, inst);
        sh_draw(h, inst, 0);
        mp = mat;
        prevf = f;
    }
}

/* 00675F70 (buckets 3 / 5) */
void sh_prepass(Sh& h, uint32_t recs, uint32_t n)
{
    S2& s = h.s;
    if (!ld8(ld32(ld32(h.stoc - 0x7EEC)) + 0xC80)) return;
    const uint32_t masks = ld32(h.stoc - 0x8000) + 0x10;
    sh_std(h, 5);
    s.st.reg[0x0310] = 0; s.st.reg[0x0304] = 0; s.st.reg[0x0A70] = 1; s.st.reg[0x0A74] = 1;
    s.st.reg[0x1E98] = 0x01001000u;
    sh_c20(h, 0x3F800000u);
    const uint32_t c25 = ld32(recs + 0xC);
    for (uint32_t j = 0; j < 3; j++) s2_c_ea(s, 25 + j, c25 + 16 * j);
    uint32_t prevf = 0xFFFFFFFFu, prevm = 0xFFFFFFFFu, lm = 0;
    const float kc24 = sh_f(ld32(h.stoc - 0x7EE8));
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, inst = ld32(rec + 4);
        const uint32_t idx = ld16(rec + 8), r = idx < h.rep_n ? h.rep_base + idx : 0;
        if (f != prevf) {
            sh_formats(h, ld32(masks + 4 * (f & 7)));
            s2_vp(s, ld32(s.vp_tab + (f & 7) * 4 + 0x1B0));
            s2_fp(s, ld32(s.fp_tab + f * 4 + 0x900));
            lm = f & 1;
        }
        const uint32_t mi = ld16(inst + 0x50);
        if (mi != prevm) {
            const uint32_t mat = s.mat_base + mi * 0x80;
            s2_c(s, 24, 0, 0, sh_u(sh_f(ld32(mat + 0x38)) * kc24), 0);
            s.st.reg[0x183C] = sh_183c(ld8(mat + 0x13));
            if (f & 8) s2_tex(s, 0, ld32(mat));
            if (!(f & 2)) s2_tex(s, 1, ld32(mat + 4));
            if (!(f & 4)) {
                s2_tex(s, 2, ld32(mat + 8)); s2_tex(s, 3, ld32(mat + 12));
                s2_c(s, 21, ld32(mat + 0x68), ld32(mat + 0x34), 0, 0);
            }
        }
        if (lm) {
            s2_tex(s, 12, ld32(h.mats + 0x70) + (uint32_t)ld8(inst + 0x58) * 0x20);
            const uint32_t m2 = s.mat_base + (uint32_t)ld16(inst + 0x52) * 0x80;
            if (!(f & 2)) s2_tex(s, 9, ld32(m2 + 4));
            if (!(f & 4)) s2_tex(s, 11, ld32(m2 + 12));
        }
        sh_tail(h, inst);
        sh_draw(h, inst, r);
        prevm = mi; prevf = f;
    }
}

void sh_run(ppu_context* ctx, uint32_t emitter, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
{
    const uint32_t r2 = ld32(opd + 4);
    const uint32_t recs = (uint32_t)ctx->gpr[3], n = (uint32_t)ctx->gpr[4];
    static std::mutex mu;
    std::lock_guard<std::mutex> lk(mu);
    if (seq) ncs_open(frame);
    static std::vector<r2nv_ndraw> nd;
    nd.clear();
    Sh h;
    S2& s = h.s;
    s.nd = g_r2nv_emit ? &nd : nullptr;
    h.r2 = r2;
    h.stoc = ld32(r2 - 0x6E84);   /* the shrub callbacks' r30 */
    s.tocp = ld32(r2 - 0x6DC0);
    const uint32_t t = h.stoc;
    s.gctx = ld32(ld32(t - 0x7F7C));
    const bool ok = n && ea_ok(s.gctx) && ld32(ld32(s.tocp - 0x7FFC)) == s.gctx;
    if (ok) {
        h.mats = ld32(t - 0x7FAC); s.mat_s = h.mats; s.mat_base = ld32(h.mats);
        h.rep_n = ld32(ld32(t - 0x7FD4) + 0x50); h.rep_base = ld32(ld32(t - 0x7FD4) + 0x54);
        s.fp_tab = ld32(t - 0x7F20); s.vp_tab = ld32(t - 0x7F18); s.va_cfg = ld32(t - 0x7F1C);
        h.cnt = ld32(t - 0x7EF4); h.lm_def = ld32(t - 0x7EF0); h.k = ld32(t - 0x7EFC);
        for (uint32_t u = 0; u < 15; u++) s.tex[u] = ld32(s.gctx + 0x1C + 4 * u);
        s.vp_cur = ld32(s.gctx + 0x60); s.fp_cur = ld32(s.gctx + 0x5C); s.va_mask = ld16(s.gctx + 0x18);
        s.pcache = ld32(ld32(s.tocp - 0x7FF4));
        s.m1 = s.m2 = 0xFFFFFFFFu; s.fpc = 0;
        const uint32_t a70 = ld8(ld32(ld32(t - 0x7EEC)) + 0xC80) == 0 ? 1u : 0u;
        const uint32_t c20one = 0x3F800000u;
        switch (emitter) {
        case 0x00675F70u: sh_prepass(h, recs, n); break;
        case 0x00679760u: {   /* 0x11 */
            s2_call(s, 3); sh_formats(h, 0xFFFFFFFFu); sh_std(h, 5); s.st.reg[0x0A70] = a70; sh_64d8f0(h); sh_c20(h, c20one);
            uint32_t prev = 0xFFFFFFFFu;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, inst = ld32(rec + 4), sel = ld8(rec + 0xB);
                if ((f & 0xE) != prev) {
                    if (f & 8) { sh_handoff(h, rec, n - i); break; }
                    s.st.reg[0x1748] = (f & 2) ? 0x1823 : 0x1847;
                }
                prev = f & 0xE;
                if (f & 2) { s2_packet(s, sel >> 2); sh_two(h, inst, sel, 0, ld16(inst + 0x52) != 0xFFFF, false); }
                else { s2_packet(s, (sel >> 2) + 8); sh_69a4(h, inst, sel, 0); }
                sh_tail(h, inst);
                s.st.reg[0x1E98] = sh_1e98(h, rec);
                sh_draw(h, inst, 0);
            }
            break;
        }
        case 0x0067BB94u: {   /* 0x12 */
            s2_call(s, 4); sh_formats(h, 0x1F); sh_std(h, 5); s.st.reg[0x0A70] = a70; sh_64d8f0(h); sh_c20(h, c20one); sh_wind(h);
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10, inst = ld32(rec + 4);
                uint32_t sel = ld8(rec + 0xB);
                const bool has2 = ld16(inst + 0x52) != 0xFFFF;
                if (!has2) s2_packet(s, sel >> 2);
                else { sel &= 0xEF; s2_packet(s, (sel >> 2) + 8); }
                sh_two(h, inst, sel, 0, has2, true);
                s.st.reg[0x1E98] = sh_1e98(h, rec);
                sh_tail(h, inst);
                sh_draw(h, inst, 0);
            }
            break;
        }
        case 0x00677A6Cu:     /* 0x20 */
        case 0x0067B5C4u: {   /* 0x21 */
            const bool b21 = emitter == 0x0067B5C4u;
            s.st.reg[0x0A70] = 0; s.st.reg[0x0310] = 1; s.st.reg[0x0304] = 1; s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 4;
            if (b21) s.st.reg[0x183C] = 1;
            s.st.reg[0x0A68] = 1;
            s2_call(s, b21 ? 4 : 3); sh_formats(h, b21 ? 0x1Fu : 0xFFFFFFFFu); sh_std(h, 5); sh_64d8f0(h);
            s2_c(s, 5, 0, 0, 0, 0); sh_c20(h, c20one);
            if (b21) sh_wind(h);
            uint32_t prevb = 0xFFFFFFFFu, prev2 = 0xFFFFFFFFu, c20p = 0;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, inst = ld32(rec + 4), sel = ld8(rec + 0xB);
                const uint32_t blend = ld8(inst + 0x55);
                if (!b21) {
                    if (blend != prevb) { const uint32_t d = blend == 2 ? 1u : 0x303u; sh_blend(h, 0x302, d, 0, d); }
                    sh_636000(h, ld32(rec + 0xC));
                    sh_c20upd(h, ld8(rec + 0xA), c20p);
                    if ((f & 2) != prev2) s.st.reg[0x1748] = (f & 2) ? 0x1823 : 0x1847;
                    if (f & 2) { s2_packet(s, sel >> 2); sh_two(h, inst, sel, 1, false, false); }
                    else { s2_packet(s, (sel >> 2) + 8); sh_69a4(h, inst, sel, 1); }
                    prev2 = f & 2;
                } else {
                    sh_c20upd(h, ld8(rec + 0xA), c20p);
                    if (blend != prevb) {
                        if (blend == 2) { sh_blend(h, 0x302, 1, 0, 1); s.st.reg[0x0A78] = 0; s.st.reg[0x0A7C] = 0; }
                        else sh_blend(h, 0x302, 0x303, 0, 0x303);
                    }
                    if (blend != 2) sh_636000(h, ld32(rec + 0xC));
                    s2_packet(s, sel >> 2);
                    sh_two(h, inst, sel, 1, false, true);
                }
                prevb = blend;
                sh_tail(h, inst);
                sh_draw(h, inst, 0);
            }
            break;
        }
        case 0x00674D98u: {   /* 0x26 */
            s2_vp(s, ld32(s.vp_tab + 0x13C)); s2_fp(s, ld32(s.fp_tab + 0x1D8));
            s.st.reg[0x0A70] = 0; s.st.reg[0x0310] = 1; sh_blend(h, 0x302, 0x303, 0, 0x303);
            s.st.reg[0x183C] = 1; s.st.reg[0x0A68] = 1;
            sh_formats(h, 3); sh_std(h, 2); s2_c(s, 5, 0, 0, 0, 0); sh_c20(h, c20one);
            uint32_t prevm = 0xFFFFFFFFu, c20p = 0;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10, inst = ld32(rec + 4);
                sh_c20upd(h, ld8(rec + 0xA), c20p);
                sh_636000(h, ld32(rec + 0xC));
                const uint32_t mi = ld16(inst + 0x50);
                if (mi != prevm) s2_tex(s, 0, ld32(s.mat_base + mi * 0x80));
                prevm = mi;
                sh_tail(h, inst);
                sh_draw(h, inst, 0);
            }
            break;
        }
        case 0x00675228u: {   /* 0x2E */
            s2_vp(s, ld32(s.vp_tab + 0x134 + (ld16(recs) == 0xE ? 4u : 0u))); s2_fp(s, ld32(s.fp_tab + 0x12C));
            s.st.reg[0x0324] = 0; s.st.reg[0x0370] = 0; s.st.reg[0x0304] = 1; s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 0x80;
            sh_formats(h, 3); sh_std(h, 2);
            uint32_t prevm = 0xFFFFFFFFu;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10, inst = ld32(rec + 4);
                const uint32_t mi = ld16(inst + 0x50);
                if (mi != prevm) {
                    s.st.reg[0x183C] = sh_183c(ld8(inst + 0x56));
                    s2_tex(s, 0, ld32(s.mat_base + mi * 0x80));
                }
                prevm = mi;
                sh_tail(h, inst);
                s.st.reg[0x1E98] = sh_1e98(h, rec);
                sh_draw(h, inst, 0);
            }
            break;
        }
        case 0x006773B4u:     /* 0x32 */
        case 0x0067AFC0u: {   /* 0x33 */
            const bool b33 = emitter == 0x0067AFC0u;
            s.st.reg[0x0310] = 1; s.st.reg[0x0304] = 1;
            s2_call(s, b33 ? 4 : 3); sh_formats(h, b33 ? 0x1Fu : 0xFFFFFFFFu); sh_std(h, 5); sh_64d8f0(h);
            s2_c(s, 5, 0, 0, 0, 0); sh_c20(h, c20one);
            if (b33) sh_wind(h);
            uint32_t prevb = 0xFFFFFFFFu, prev2 = 0xFFFFFFFFu;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, inst = ld32(rec + 4), sel = ld8(rec + 0xB);
                if (!b33 && (f & 2) != prev2) s.st.reg[0x1748] = (f & 2) ? 0x1823 : 0x1847;
                const uint32_t blend = ld8(inst + 0x55);
                if (blend != prevb) {
                    if (blend == 4) { sh_blend(h, 1, 0, 0, 0); s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 0x80; s.st.reg[0x0A70] = a70; }
                    else { sh_blend(h, 0x302, 0x303, 0, 0x303); s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 4; s.st.reg[0x0A70] = 0; }
                }
                if (b33) { s2_packet(s, sel >> 2); sh_two(h, inst, sel, 1, false, true); }
                else if (!(f & 2)) { s2_packet(s, (sel >> 2) + 8); sh_69a4(h, inst, sel, 1); }
                else { s2_packet(s, sel >> 2); sh_two(h, inst, sel, 1, false, false); }
                prevb = blend; prev2 = f & 2;
                s.st.reg[0x1E98] = sh_1e98(h, rec);
                sh_tail(h, inst);
                sh_draw(h, inst, 0);
            }
            break;
        }
        case 0x0067472Cu: {   /* 0x42 */
            s2_vp(s, ld32(s.vp_tab + 0x12C)); s2_fp(s, ld32(s.fp_tab + 0x34));
            s.st.reg[0x0324] = 0; s.st.reg[0x0370] = 0;
            sh_formats(h, 1); sh_std(h, 1);
            bool first = true;
            uint32_t t183 = 1, prevm = 0xFFFFFFFFu;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10, inst = ld32(rec + 4);
                if (first && ld8(inst + 0x55)) {
                    s2_vp(s, ld32(s.vp_tab + 0x134)); s2_fp(s, ld32(s.fp_tab + 0x12C));
                    s.st.reg[0x0304] = 1; s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 4;
                    sh_formats(h, 3); sh_std(h, 2);
                    first = false;
                }
                const uint32_t mi = ld16(inst + 0x50);
                if (mi != prevm) {
                    const uint32_t mat = s.mat_base + mi * 0x80, v = sh_183c(ld8(mat + 0x13));
                    if (v != t183) s.st.reg[0x183C] = v;
                    s2_tex(s, 0, ld32(mat));
                    t183 = v;
                }
                prevm = mi;
                sh_tail(h, inst);
                s.st.reg[0x1E98] = sh_1e98(h, rec);
                sh_draw(h, inst, 0);
            }
            break;
        }
        case 0x00678F18u:     /* 0x43 */
        case 0x0067AA3Cu: {   /* 0x44 */
            const bool b44 = emitter == 0x0067AA3Cu;
            s.st.reg[0x0A70] = 0; s.st.reg[0x0310] = 1; sh_blend(h, 0x302, 0x303, 0, 0x303);
            s.st.reg[0x0304] = 1; s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 2;
            s2_call(s, b44 ? 4 : 3); sh_formats(h, b44 ? 0x1Fu : 0xFFFFFFFFu); sh_std(h, 5); sh_64d8f0(h);
            s2_c(s, 5, 0, 0, 0, 0);
            if (b44) sh_wind(h);
            uint32_t prev = 0xFFFFFFFFu;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, inst = ld32(rec + 4), sel = ld8(rec + 0xB);
                if (b44) {
                    sh_c20(h, sh_c20w(h, ld8(rec + 0xA)));
                    s2_packet(s, sel >> 2);
                    sh_two(h, inst, sel, 1, false, true);
                } else {
                    if ((f & 0xE) != prev) s.st.reg[0x1748] = (f & 2) ? 0x1823 : 0x1847;
                    prev = f & 0xE;
                    if (f & 2) { s2_packet(s, sel >> 2); sh_two(h, inst, sel, 1, ld16(inst + 0x52) != 0xFFFF, false); }
                    else { s2_packet(s, (sel >> 2) + 8); sh_69a4(h, inst, sel, 1); }
                    sh_c20(h, sh_c20w(h, ld8(rec + 0xA)));
                }
                sh_tail(h, inst);
                s.st.reg[0x1E98] = sh_1e98(h, rec);
                sh_draw(h, inst, 0);
            }
            break;
        }
        default: break;
        }
    }
    if (g_r2nv_emit && seq_rec) r2nv_push_run(seq_rec, nd.data(), (uint32_t)nd.size());
    if (g_r2nv_vfy) r2nv_vfy_pred(ok, s.draws, s.body.data(), s.body.size());
    if (!seq || !g_ncs.f) return;
    fprintf(g_ncs.f, "run seq %u bucket 0x%02X emitter 0x%08X draws %u%s\n%s", seq, bucket & 0xFF, emitter, s.draws,
            ok ? "" : " unsupported", s.body.c_str());
    fflush(g_ncs.f);
}
