/* ---- slice 3 (NATIVE_RE §9.13b, native-re2): tie SHADOW buckets 0x45 (00668E18), 0x46 (0066F764, its flags&8
 * handoff 0066E7E4) and 0x47 (0066CD88). Included into r2_native.cpp's anonymous namespace after s2_run: same S2 state
 * and helpers, same contract (tokens for every guest draw, nothing written to guest memory, records with R2_NATIVE_EMIT).
 * All three end in 00664B54 per mesh (s2_draw). RE: q16\dec16.c (00668E18 455, 0066F764 609, 0066CD88 1419), dec14.c
 * (0066C6CC, 006686E0), dec13.c (0066F3A4, 006692E8), dec15.c (00ADE858), dec19.c (00668328), lifted
 * ppu_recomp_003.cpp (0066E7E4, the fade maths). Proven offline by tools\diag\ncs_harness. */

/* the c20.w fade of 0066F764 / 0066CD88 / 0066E7E4: t = (d - [inst+0xFC]) / (d * K), d = (float)u16 [mesh+0x20],
   clamped to [lo, hi] with the guest's fsub + fsel order. Every op has float operands, so double maths rounded to float
   is the PPU's single-precision result (p = 53 >= 2*24 + 2); NaN t falls to lo as on the PPU (fsel). */
uint32_t s3_fade(uint32_t toc, uint32_t mesh, uint32_t inst)
{
    auto fl = [](uint32_t u) { float x; memcpy(&x, &u, 4); return (double)x; };
    const double d = (double)(float)(double)ld16(mesh + 0x20);
    const double f6 = fl(ld32(inst + 0xFC)), k = fl(ld32(toc - 0x7EF8));
    const double lo = fl(ld32(toc - 0x7F6C)), hi = fl(ld32(toc - 0x7F74));
    const double den = (double)(float)(d * k), num = (double)(float)(d - f6);
    const double t = (double)(float)(num / den);
    const double a = (t - lo >= 0.0) ? t : lo;
    const double w = (a - hi >= 0.0) ? hi : a;
    const float r = (float)w;
    uint32_t u;
    memcpy(&u, &r, 4);
    return u;
}

/* 0066F3A4 with param_4 = 1 (0066F764, !(flags&2)): FP [tab + (0x20 | sel) * 4 + 0x3DC], otherwise as s2_f3a4 */
void s3_f3a4(S2& s, uint32_t mat1, uint32_t sel, uint32_t tex7)
{
    const uint32_t fp = ld32(s.fp_tab + (0x20u | sel) * 4 + 0x3DC), mat = s.mat_base + mat1 * 0x80;
    const bool matc = mat1 != s.m1, fpc = fp != s.fpc;
    if (matc || fpc) {
        s.fpc = fp;
        s2_patch(s, fp, 1, ld8(s.cnt_tab + sel), 0x1C, mat + 0x30);
        s2_fp(s, fp);
        if (matc) { s.m1 = mat1; s2_mat1_state(s, mat); }
    }
    s2_1aec_sel(s, sel, tex7, mat);
}

inline uint32_t s3_alpha(uint32_t mesh) { return ld8(mesh + 0x2D) != 0 ? 1u : 0u; }
inline uint32_t s3_183c(uint32_t mat) { return ((ld8(mat + 0x13) ^ 2u) >> 1) & 1; }

/* 0066E7E4 (0066F764's flags&8 handoff): phase 1 until a record with flags&4, then phase 2. No 1E98. */
void s3_e7e4(S2& s, uint32_t recs, uint32_t n, uint32_t pool)
{
    uint32_t prevf = 0xFFFFFFFFu, m1p = 0, m2p = 0, fp = 0, i = 0;
    for (; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12;
        const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
        if (f != prevf) {
            if (f & 4) break;
            if (f & 2) { s2_formats(s, 0x44, 0x40, 0x17); s2_vp(s, ld32(s.vp_tab + 0xA0)); fp = ld32(s.fp_tab + ((f & 1) ? 0x36C : 0x26C)); }
            else { s2_formats(s, 0x4C, 0x48, 0x17); s2_vp(s, ld32(s.vp_tab + 0xC0)); fp = ld32(s.fp_tab + 0x46C); }
            m1p = m2p = 0;
            s2_fp(s, fp);
        }
        s2_inst_rows(s, inst, 11);
        s2_c(s, 16, ld32(mesh + 0x30), ld32(mesh + 0x34), ld32(mesh + 0x38), ld32(s.toc - 0x7F6C));
        s2_c_ea(s, 17, inst + 0xC0);
        s.st.reg[0x1834] = 0x901u - ld16(inst + 0xEA);
        s2_c(s, 20, 0x40000000u, 0x40000000u, 0x40000000u, s3_fade(s.toc, mesh, inst));
        bool b = false;
        const uint32_t mat1 = s.mat_base + (uint32_t)ld16(mesh + 0x28) * 0x80;
        if (mat1 != m1p) {
            s2_patch(s, fp, 1, 3, 0x1C, mat1 + 0x30);
            s2_tex(s, 0, ld32(mat1)); s2_tex(s, 2, ld32(mat1 + 8));
            s.st.reg[0x183C] = s3_183c(mat1);
            s.st.reg[0x0304] = s3_alpha(mesh);
            b = true;
        }
        if (f & 1) {
            const uint32_t mat2 = s.mat_base + (uint32_t)ld16(mesh + 0x2A) * 0x80;
            if (mat2 != m2p) {
                s2_patch(s, fp, 0xB, 3, 0x44, mat2 + 0x30);
                s2_tex(s, 8, ld32(mat2)); s2_tex(s, 10, ld32(mat2 + 8));   /* the second material's (unlike 0066B9D4) */
                b = true;
                m2p = mat2;
            }
            s2_tex12(s, ld16(mesh + 0xA));
        }
        s2_1aec(s, ld32(inst + 0xE0), mat1);
        if (b) s2_fp_ring(s, fp);
        s2_c4(s, mesh, inst);   /* 00ADE858 */
        s2_meshes(s, mesh, inst, lod, ld32(rec + 0xC) >> 16, (f & 2) ? L1690_D8 : L1690_D0, (f & 2) != 0);
        m1p = mat1; prevf = f;
    }
    s2_1aec_off(s);
    prevf = 0xFFFFFFFFu; m1p = 0;
    for (; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12;
        const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
        if ((f & 0xE) != prevf) {
            if (f & 2) { s2_formats(s, 0x44, 0x40, 0x13); s2_vp(s, ld32(s.vp_tab + 0x9C)); fp = ld32(s.fp_tab + 0x25C); }
            else { s2_formats(s, 0x4C, 0x48, 0x13); s2_vp(s, ld32(s.vp_tab + 0xBC)); fp = ld32(s.fp_tab + 0x45C); }
            s2_fp(s, fp);
            m1p = 0;
        }
        s2_inst_rows(s, inst, 4);
        s2_c_ea(s, 17, inst + 0xC0);
        s.st.reg[0x1834] = 0x901u - ld16(inst + 0xEA);
        s2_c(s, 20, 0x40000000u, 0x40000000u, 0x40000000u, s3_fade(s.toc, mesh, inst));
        const uint32_t mat1 = s.mat_base + (uint32_t)ld16(mesh + 0x28) * 0x80;
        if (mat1 != m1p) {
            s2_tex(s, 0, ld32(mat1)); s2_tex(s, 2, ld32(mat1 + 8));
            s.st.reg[0x183C] = s3_183c(mat1);
            s.st.reg[0x0304] = s3_alpha(mesh);
        }
        s2_c4(s, mesh, inst);   /* 00ADE858 */
        s2_meshes(s, mesh, inst, lod, ld32(rec + 0xC) >> 16, (f & 2) ? L1690_D8 : L1690_D0, (f & 2) != 0);
        prevf = f & 0xE; m1p = mat1;
    }
}

/* kind 0x45 / 0x46 / 0x47: the emitters by bucket (the dispatch keys on the emitter) */
void s3_run(ppu_context* ctx, uint32_t kind, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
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
    s.toc = ld32(r2 - 0x6E88);
    s.tocp = ld32(r2 - 0x6DC0);
    const uint32_t toc = s.toc;
    s.gctx = ld32(ld32(toc - 0x8000));
    const bool ok = n && ea_ok(s.gctx) && ld32(ld32(s.tocp - 0x7FFC)) == s.gctx;
    if (ok) {
        const uint32_t cfg = ld32(toc - 0x7FF8), pool = ld32(cfg + 0x60);
        const uint32_t rep_base = ld32(cfg + 0x6C), rep_n = ld32(cfg + 0x68);
        s.mat_s = ld32(toc - 0x7F90); s.mat_base = ld32(s.mat_s);
        s.fp_tab = ld32(toc - 0x7F0C); s.vp_tab = ld32(toc - 0x7F10); s.va_cfg = ld32(toc - 0x7F08);
        s.cnt_tab = ld32(toc - 0x7EF0); s.lm_def = ld32(toc - 0x7EEC);
        for (uint32_t u = 0; u < 15; u++) s.tex[u] = ld32(s.gctx + 0x1C + 4 * u);
        s.vp_cur = ld32(s.gctx + 0x60); s.fp_cur = ld32(s.gctx + 0x5C); s.va_mask = ld16(s.gctx + 0x18);
        s.pcache = ld32(ld32(s.tocp - 0x7FF4));
        const uint32_t pl = ld32(toc - 0x7FFC);
        s.pl_cur = ld32(pl + 0x18); s.pl_end = ld32(pl + 0x1C);

        if (kind == 0x45) {
            /* 00668E18: colour mask / MRT off, depth-only FP + VP, one vertex array; the first record with an alpha
               material switches (once) to the alpha-tested VP / FP with texcoords and binds tex 0 per material */
            s.st.reg[0x0324] = 0; s.st.reg[0x0370] = 0;
            s2_fp(s, ld32(s.fp_tab + 0x34));
            s2_vp(s, ld32(s.vp_tab + 0x88));
            s.st.reg[0x1680] = 0x80000000u;
            s2_formats(s, 0x3C, 0x38, 1);
            bool sw = false;
            uint32_t p183c = 1, pcull = 0, pmat = 0xFFFFFFFFu;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10;
                const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
                const uint32_t midx = ld16(mesh + 0x28), mat = s.mat_base + midx * 0x80;
                if (!sw && ld8(mesh + 0x2D) != 0) {
                    s.st.reg[0x0304] = 1; s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 0x80;
                    s2_vp(s, ld32(s.vp_tab + 0x90));
                    sw = true;
                    s2_fp(s, ld32(s.fp_tab + 0x12C));
                    s.st.reg[0x1680] = 0x80000000u; s.st.reg[0x1684] = 0x80000008u;
                    s2_formats(s, 0x3C, 0x38, 3);
                }
                s2_inst_rows(s, inst, 4);
                const uint32_t v = s3_183c(mat);
                if (v != p183c) s.st.reg[0x183C] = v;
                p183c = v;
                const uint32_t cull = ld16(inst + 0xEA);
                if (cull != pcull) s.st.reg[0x1834] = 0x901u - cull;
                pcull = cull;
                if (sw) {
                    if (midx != pmat) s2_tex(s, 0, ld32(mat));
                    pmat = midx;
                }
                s2_c16_c17(s, mesh, inst);   /* 00668328 */
                s2_meshes(s, mesh, inst, lod, ld32(rec + 0xC) >> 16, L1690_NONE, false);
            }
        } else {
            /* 0066F764 / 0066CD88 prologue: 0A70 = 0, 0310 = 1, 00A92DD0(0x302, 0x303, 0, 0x303), alpha func, 00ADE680,
               0064D8F0(1,1) (tex 6 / 5, not tracked), c5 = 0 */
            s.st.reg[0x0A70] = 0; s.st.reg[0x0310] = 1;
            s.st.reg[0x0314] = 0x00000302u; s.st.reg[0x0318] = 0x03030303u;
            s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 0x80;
            if (kind == 0x47) { s2_formats(s, 0x3C, 0x38, 0xFFFFFFFFu); s2_call(s, 2); }
            s.st.reg[0x1680] = 0x80000000u; s.st.reg[0x1684] = 0x80000008u; s.st.reg[0x1688] = 0x8000000Cu; s.st.reg[0x168C] = 0x80000010u;
            s.unp = true;
            s2_c(s, 5, 0, 0, 0, 0);
            if (kind == 0x47) {
                /* 00668010, as 0066E324 */
                const uint32_t k = ld32(toc - 0x7F14);
                s2_c_ea(s, 24, k); s2_c_ea(s, 25, k + 16);
                const uint32_t fps = ld32(toc - 0x7F18), src = ld32(toc - 0x7F1C);
                for (uint32_t e = 0; e < 128; e++) if (const uint32_t fp = ld32(fps + 4 * e)) s2_patch(s, fp, 6, 5, 0x30, src);
                for (uint32_t i = 0; i < n; i++) {
                    const uint32_t rec = recs + i * 0x10;
                    const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
                    const uint32_t w = ld32(rec + 0xC), mask = w >> 16;
                    uint32_t sel = w & 0x1F;
                    s.st.reg[0x1834] = 0x901u - ld16(inst + 0xEA);
                    s2_inst_rows(s, inst, 11);
                    s2_packet(s, sel >> 2);
                    s2_c(s, 20, 0x40000000u, 0x40000000u, 0x40000000u, s3_fade(toc, mesh, inst));
                    s.st.reg[0x0304] = s3_alpha(mesh);
                    /* 0066C6CC, param_5 = 1: FP [tab + (0x20 | (mat2 != -1) << 6 | sel) * 4 + 0x6DC], 0 -> sel & ~0x10 */
                    const uint32_t mat2 = ld16(mesh + 0x2A), hi = (mat2 != 0xFFFF ? 0x40u : 0u) | 0x20u;
                    uint32_t fp = ld32(s.fp_tab + (hi | sel) * 4 + 0x6DC);
                    if (!fp) { sel &= ~0x10u; fp = ld32(s.fp_tab + (hi | sel) * 4 + 0x6DC); }
                    s2_two_mat(s, fp, ld16(mesh + 0x28), mat2, sel, ld16(mesh + 0xA), ld32(inst + 0xE0), true);
                    s.st.reg[0x1E98] = s2_1e98(rep_base, rep_n, ld16(rec + 0xA));
                    /* 006686E0 (also with a second material): c4 = (0, -0, 0, [inst+0xF8]), c16, c17, 1738 */
                    s2_c(s, 4, 0, 0x80000000u, 0, ld32(inst + 0xF8));
                    s2_c16_c17(s, mesh, inst);
                    s2_meshes(s, mesh, inst, lod, mask, L1690_NONE, false);
                }
            } else {
                uint32_t prev = 0xFFFFFFFFu;
                for (uint32_t i = 0; i < n; i++) {
                    const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12;
                    const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
                    const uint32_t sel = ld32(rec + 0xC) & 0x1F, mask = ld32(rec + 0xC) >> 16;
                    if ((f & 0xE) != prev) {
                        if (f & 8) { s3_e7e4(s, rec, n - i, pool); break; }
                        if (!(f & 2)) s2_formats(s, 0x4C, 0x48, 0xFFFFFFFFu); else s2_formats(s, 0x44, 0x40, 0xFFFFFFFFu);
                        s2_call(s, (f & 2) ? 0 : 1);
                    }
                    prev = f & 0xE;
                    s.st.reg[0x1834] = 0x901u - ld16(inst + 0xEA);
                    s2_inst_rows(s, inst, 11);
                    s2_packet(s, sel >> 2);
                    s2_c4(s, mesh, inst);
                    s2_c(s, 20, 0x40000000u, 0x40000000u, 0x40000000u, s3_fade(toc, mesh, inst));
                    s.st.reg[0x0304] = s3_alpha(mesh);
                    const uint32_t tex7 = ld32(inst + 0xE0);
                    if (!(f & 2)) {
                        s3_f3a4(s, ld16(mesh + 0x28), sel, tex7);
                        s2_c16_c17(s, mesh, inst);
                        s2_meshes(s, mesh, inst, lod, mask, L1690_D0, false);
                    } else {
                        /* 006692E8, param_5 = 1 */
                        const uint32_t mat2 = ld16(mesh + 0x2A);
                        const uint32_t fp = ld32(s.fp_tab + (0x20u | ((mat2 != 0xFFFF) ? 0x40u : 0u) | sel) * 4 + 0x1DC);
                        s2_two_mat(s, fp, ld16(mesh + 0x28), mat2, sel, ld16(mesh + 0xA), tex7, false);
                        s2_tex(s, 4, ld32(s.mat_s + 0x48) + (uint32_t)ld16(inst + 0xE8) * 0x40);
                        s2_tex(s, 14, ld32(s.mat_s + 0x48) + (uint32_t)ld16(inst + 0xE8) * 0x40 + 0x20);
                        s2_c16_c17(s, mesh, inst);
                        s2_meshes(s, mesh, inst, lod, mask, L1690_D8, false);
                    }
                }
            }
        }
    }
    if (g_r2nv_emit && seq_rec) r2nv_push_run(seq_rec, nd.data(), (uint32_t)nd.size());
    if (g_r2nv_vfy) r2nv_vfy_pred(ok, s.draws, s.body.data(), s.body.size());
    if (!seq || !g_ncs.f) return;
    fprintf(g_ncs.f, "run seq %u bucket 0x%02X emitter 0x%08X draws %u%s\n%s", seq, bucket & 0xFF, emitter, s.draws,
            ok ? "" : " unsupported", s.body.c_str());
    fflush(g_ncs.f);
}
