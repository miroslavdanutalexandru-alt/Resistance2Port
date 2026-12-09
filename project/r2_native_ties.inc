/* ---- remaining ties (NATIVE_RE §9.14, native-re2): buckets 0x22 (006703D0, its flags&8 handoff 0066A1E4), 0x23
 * (0066DD88) and 0x27 (006688AC). Included into r2_native.cpp's anonymous namespace after r2_native_shadow.inc: same
 * S2 state and helpers, same contract (tokens for every guest draw, nothing written to guest memory). 0x2B (00665834)
 * calls a per-record function pointer ([rec+0xC]) and stays on the RSX path. RE: q16\dec16.c (006703D0 1, 006688AC 824,
 * 0066DD88 1072), logs\dec\d_6a1e4.c (0066A1E4), lifted ppu_recomp_003.cpp (00636000, the fade threshold). Proven
 * offline by tools\diag\ncs_harness (ncs_harness_ties.inc). */

namespace tfp {
#include "r2_native_ppufp.inc"
}

inline double t_f(uint32_t u) { float x; memcpy(&x, &u, 4); return (double)x; }
inline uint32_t t_u(double d) { const float x = (float)d; uint32_t u; memcpy(&u, &x, 4); return u; }

/* 00636000's TOC (r30 = [r2 - 0x6EE0]) and the context it writes through ([[toc4 - 0x7FF8] + 0x340]) */
inline uint32_t t_toc4(uint32_t r2) { return ld32(r2 - 0x6EE0); }
inline bool t_toc4_ok(const S2& s, uint32_t toc4)
{
    return ea_ok(toc4) && ea_ok(ld32(toc4 - 0x7FF8)) && ld32(ld32(toc4 - 0x7FF8) + 0x340) == s.gctx;
}

/* 00636000: 0A78 / 0A7C (POLYGON_OFFSET scale / bias) from x = [inst+0xEC]: c = clamp(x * k, 0, 1) by fsub + fsel,
   scale = fmsubs(c, K96875, 1), bias = 2 * fmsubs(c, 124, 128). Evaluated with the lift's own exact helpers. */
void t_636000(S2& s, uint32_t toc4, uint32_t inst)
{
    using namespace tfp;
    const double x = t_f(ld32(inst + 0xEC));
    const double k = t_f(ld32(toc4 - 0x7FCC)), c124 = t_f(ld32(toc4 - 0x7FB4)), c128 = t_f(ld32(toc4 - 0x7FAC));
    const double one = t_f(ld32(toc4 - 0x7FC4)), zero = t_f(ld32(toc4 - 0x7FBC)), c968 = t_f(ld32(toc4 - 0x7FA4));
    const double f8 = ppu_fmuls(x, k);
    const double f6 = (ppu_fsub(f8, zero) >= 0.0) ? f8 : zero;
    const double f2 = (ppu_fsub(f6, one) >= 0.0) ? one : f6;
    const double f1 = ppu_fmas(f2, c124, c128, 1, 0);
    const double f13 = ppu_fmas(f2, c968, one, 1, 0);
    s.st.reg[0x0A78] = t_u(f13);
    s.st.reg[0x0A7C] = t_u(ppu_fadds(f1, f1));
}

/* 00A92DD0(ctx, 0x302, b, 0, b): 0314 = 0x302, 0318 = b | b << 16; b = 1 (additive) for alpha byte 2, else 0x303 */
inline void t_blend(S2& s, uint32_t a2d)
{
    s.st.reg[0x0314] = 0x302u;
    s.st.reg[0x0318] = a2d == 2 ? 0x00010001u : 0x03030303u;
}

/* the thresholded c20 fade of 006703D0 / 0066DD88 / 006688AC / 0066A1E4: v = (rec+0xC & 0x100) ? s3_fade : hi,
   c20 = (2, 2, 2, v) only when |fsubs(v, last)| > [toc-0x7F04] (unordered: no write), then last = v */
void t_fade(S2& s, uint32_t toc, uint32_t w, uint32_t mesh, uint32_t inst, double& last)
{
    const double v = t_f((w & 0x100) ? s3_fade(toc, mesh, inst) : ld32(toc - 0x7F74));
    if (fabs(tfp::ppu_fsubs(v, last)) > t_f(ld32(toc - 0x7F04))) {
        s2_c(s, 20, 0x40000000u, 0x40000000u, 0x40000000u, t_u(v));
        last = v;
    }
}

/* 0066A1E4 (006703D0's flags&8 handoff): phase 1 until a record with flags&4, then phase 2. Own blend tracker, own
   fade `last` ([toc-0x7EE8]), 1834 on change (int, prev -1) across both phases, full 4-bit flag compare. */
void t_a1e4(S2& s, uint32_t toc4, uint32_t recs, uint32_t n, uint32_t pool)
{
    const uint32_t toc = s.toc;
    double last = t_f(ld32(toc - 0x7EE8));
    uint32_t prevf = 0xFFFFFFFFu, pblend = 0xFFFFFFFFu, m1p = 0, m2p = 0, fp = 0, i = 0;
    int32_t p1834 = -1;
    for (; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, w = ld32(rec + 0xC);
        const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
        if (f != prevf) {
            if (f & 4) break;
            if (!(f & 2)) { s2_formats(s, 0x4C, 0x48, 0x17); s2_vp(s, ld32(s.vp_tab + 0xC0)); fp = ld32(s.fp_tab + 0x46C); }
            else { s2_formats(s, 0x44, 0x40, 0x17); s2_vp(s, ld32(s.vp_tab + 0xA0)); fp = ld32(s.fp_tab + ((f & 1) ? 0x36C : 0x26C)); }
            m1p = m2p = 0;
            s2_fp(s, fp);
        }
        const uint32_t a2d = ld8(mesh + 0x2D);
        if (a2d != pblend) t_blend(s, a2d);
        t_636000(s, toc4, inst);
        s2_inst_rows(s, inst, 11);
        const int32_t v1834 = (int32_t)(0x901u - ld16(inst + 0xEA));
        s2_c(s, 16, ld32(mesh + 0x30), ld32(mesh + 0x34), ld32(mesh + 0x38), 0);
        s2_c_ea(s, 17, inst + 0xC0);
        if (v1834 != p1834) s.st.reg[0x1834] = (uint32_t)v1834;
        bool b = false;
        const uint32_t mat1 = s.mat_base + (uint32_t)ld16(mesh + 0x28) * 0x80;
        if (mat1 != m1p) {
            s2_patch(s, fp, 1, 3, 0x1C, mat1 + 0x30);
            s2_tex(s, 0, ld32(mat1)); s2_tex(s, 2, ld32(mat1 + 8));
            s.st.reg[0x183C] = s3_183c(mat1);
            b = true;
        }
        if (f & 1) {
            const uint32_t mat2 = s.mat_base + (uint32_t)ld16(mesh + 0x2A) * 0x80;
            if (mat2 != m2p) {
                s2_patch(s, fp, 0xB, 3, 0x44, mat2 + 0x30);
                s2_tex(s, 8, ld32(mat1)); s2_tex(s, 10, ld32(mat1 + 8));   /* the first material's, as the guest does */
                b = true;
                m2p = mat2;
            }
            s2_tex12(s, ld16(mesh + 0xA));
        }
        s2_1aec(s, ld32(inst + 0xE0), mat1);
        if (b) s2_fp_ring(s, fp);
        t_fade(s, toc, w, mesh, inst, last);
        s2_c4(s, mesh, inst);   /* 00ADE858 */
        s2_meshes(s, mesh, inst, lod, w >> 16, (f & 2) ? L1690_D8 : L1690_D0, (f & 2) != 0);
        pblend = a2d; p1834 = v1834; m1p = mat1; prevf = f;
    }
    s2_1aec_off(s);
    for (; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, w = ld32(rec + 0xC);
        const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
        if (f != prevf) {
            if (!(f & 2)) { s2_formats(s, 0x4C, 0x48, 0x13); s2_vp(s, ld32(s.vp_tab + 0xBC)); fp = ld32(s.fp_tab + 0x45C); }
            else { s2_formats(s, 0x44, 0x40, 0x13); s2_vp(s, ld32(s.vp_tab + 0x9C)); fp = ld32(s.fp_tab + ((f & 1) ? 0x35C : 0x25C)); }
            m1p = m2p = 0;
            s2_fp(s, fp);
        }
        const uint32_t a2d = ld8(mesh + 0x2D);
        if (a2d != pblend) t_blend(s, a2d);
        t_636000(s, toc4, inst);
        s2_inst_rows(s, inst, 4);   /* 00AD74F4(0x20) */
        const int32_t v1834 = (int32_t)(0x901u - ld16(inst + 0xEA));
        s2_c_ea(s, 17, inst + 0xC0);
        if (v1834 != p1834) s.st.reg[0x1834] = (uint32_t)v1834;
        const uint32_t mat1 = s.mat_base + (uint32_t)ld16(mesh + 0x28) * 0x80;
        if (mat1 != m1p) {
            s2_tex(s, 0, ld32(mat1)); s2_tex(s, 2, ld32(mat1 + 8));
            s.st.reg[0x183C] = s3_183c(mat1);
        }
        if (f & 1) {
            const uint32_t mat2 = s.mat_base + (uint32_t)ld16(mesh + 0x2A) * 0x80;
            if (mat2 != m2p) { s2_tex(s, 8, ld32(mat2)); s2_tex(s, 10, ld32(mat2 + 8)); m2p = mat2; }
            s2_tex12(s, ld16(mesh + 0xA));
        }
        t_fade(s, toc, w, mesh, inst, last);
        s2_c4(s, mesh, inst);   /* 00ADE858 */
        s2_meshes(s, mesh, inst, lod, w >> 16, (f & 2) ? L1690_D8 : L1690_D0, (f & 2) != 0);
        pblend = a2d; p1834 = v1834; m1p = mat1; prevf = f;
    }
}

/* kind 0x22 / 0x23 / 0x27: the emitters by bucket (the dispatch keys on the emitter) */
void t_run(ppu_context* ctx, uint32_t kind, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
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
    const uint32_t toc = s.toc, toc4 = t_toc4(r2);
    s.gctx = ld32(ld32(toc - 0x8000));
    const bool ok = n && ea_ok(s.gctx) && ld32(ld32(s.tocp - 0x7FFC)) == s.gctx && t_toc4_ok(s, toc4);
    if (ok) {
        const uint32_t cfg = ld32(toc - 0x7FF8), pool = ld32(cfg + 0x60);
        s.mat_s = ld32(toc - 0x7F90); s.mat_base = ld32(s.mat_s);
        s.fp_tab = ld32(toc - 0x7F0C); s.vp_tab = ld32(toc - 0x7F10); s.va_cfg = ld32(toc - 0x7F08);
        s.cnt_tab = ld32(toc - 0x7EF0); s.lm_def = ld32(toc - 0x7EEC);
        for (uint32_t u = 0; u < 15; u++) s.tex[u] = ld32(s.gctx + 0x1C + 4 * u);
        s.vp_cur = ld32(s.gctx + 0x60); s.fp_cur = ld32(s.gctx + 0x5C); s.va_mask = ld16(s.gctx + 0x18);
        s.pcache = ld32(ld32(s.tocp - 0x7FF4));
        const uint32_t pl = ld32(toc - 0x7FFC);
        s.pl_cur = ld32(pl + 0x18); s.pl_end = ld32(pl + 0x1C);
        double last = 1.0;

        if (kind == 0x27) {
            /* 006688AC: VP [vp+0x98], FP [fp+0x1D8], 0A70 = 0, 0310 = 1, blend 0x302 / 0x303, 0A68 = 1, two arrays */
            s2_vp(s, ld32(s.vp_tab + 0x98));
            s2_fp(s, ld32(s.fp_tab + 0x1D8));
            s.st.reg[0x0A70] = 0; s.st.reg[0x0310] = 1;
            t_blend(s, 0);
            s.st.reg[0x0A68] = 1;
            s.st.reg[0x1680] = 0x80000000u; s.st.reg[0x1684] = 0x80000008u;
            s2_formats(s, 0x3C, 0x38, 3);
            s2_c(s, 5, 0, 0, 0, 0);
            s2_c(s, 20, 0x40000000u, 0x40000000u, 0x40000000u, 0x3F800000u);
            uint32_t pmat = 0xFFFFFFFFu, pcull = 0;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10, w = ld32(rec + 0xC);
                const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
                t_636000(s, toc4, inst);
                const uint32_t cull = ld16(inst + 0xEA);
                if (cull != pcull) s.st.reg[0x1834] = 0x901u - cull;
                s2_inst_rows(s, inst, 11);
                const uint32_t midx = ld16(mesh + 0x28);
                if (midx != pmat) s2_tex(s, 0, ld32(s.mat_base + midx * 0x80));
                t_fade(s, toc, w, mesh, inst, last);
                s2_c16_c17(s, mesh, inst);   /* 00668328 */
                s2_meshes(s, mesh, inst, lod, w >> 16, L1690_NONE, false);
                pmat = midx; pcull = cull;
            }
        } else {
            /* 006703D0 / 0066DD88: 0A70 = 0, 0310 = 1, 0A68 = 1, (0x23: arrays + CALL 2), 00ADE680, 0064D8F0(1,1)
               (tex 6 / 5, not tracked), c5 = 0, c20 = (2, 2, 2, 1) */
            s.st.reg[0x0A70] = 0; s.st.reg[0x0310] = 1; s.st.reg[0x0A68] = 1;
            if (kind == 0x23) { s2_formats(s, 0x3C, 0x38, 0xFFFFFFFFu); s2_call(s, 2); }
            s.st.reg[0x1680] = 0x80000000u; s.st.reg[0x1684] = 0x80000008u; s.st.reg[0x1688] = 0x8000000Cu; s.st.reg[0x168C] = 0x80000010u;
            s.unp = true;
            s2_c(s, 5, 0, 0, 0, 0);
            s2_c(s, 20, 0x40000000u, 0x40000000u, 0x40000000u, 0x3F800000u);
            uint32_t pblend = 0xFFFFFFFFu;
            if (kind == 0x23) {
                /* 00668010, as 0066E324 / 0066CD88 */
                const uint32_t k = ld32(toc - 0x7F14);
                s2_c_ea(s, 24, k); s2_c_ea(s, 25, k + 16);
                const uint32_t fps = ld32(toc - 0x7F18), src = ld32(toc - 0x7F1C);
                for (uint32_t e = 0; e < 128; e++) if (const uint32_t fp = ld32(fps + 4 * e)) s2_patch(s, fp, 6, 5, 0x30, src);
                for (uint32_t i = 0; i < n; i++) {
                    const uint32_t rec = recs + i * 0x10, w = ld32(rec + 0xC);
                    const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
                    uint32_t sel = w & 0x1F;
                    const uint32_t a2d = ld8(mesh + 0x2D);
                    if (a2d != pblend) {
                        t_blend(s, a2d);
                        if (a2d == 2) { s.st.reg[0x0A78] = 0; s.st.reg[0x0A7C] = 0; }
                    }
                    if (a2d != 2) t_636000(s, toc4, inst);
                    s.st.reg[0x1834] = 0x901u - ld16(inst + 0xEA);
                    s2_inst_rows(s, inst, 11);
                    s2_packet(s, sel >> 2);
                    t_fade(s, toc, w, mesh, inst, last);
                    /* 0066C6CC, param_5 = 1 (as 0066CD88) */
                    const uint32_t mat2 = ld16(mesh + 0x2A), hi = (mat2 != 0xFFFF ? 0x40u : 0u) | 0x20u;
                    uint32_t fp = ld32(s.fp_tab + (hi | sel) * 4 + 0x6DC);
                    if (!fp) { sel &= ~0x10u; fp = ld32(s.fp_tab + (hi | sel) * 4 + 0x6DC); }
                    s2_two_mat(s, fp, ld16(mesh + 0x28), mat2, sel, ld16(mesh + 0xA), ld32(inst + 0xE0), true);
                    /* 006686E0: c4 = (0, -0, 0, [inst+0xF8]), c16, c17, 1738 */
                    s2_c(s, 4, 0, 0x80000000u, 0, ld32(inst + 0xF8));
                    s2_c16_c17(s, mesh, inst);
                    s2_meshes(s, mesh, inst, lod, w >> 16, L1690_NONE, false);
                    pblend = a2d;
                }
            } else {
                uint32_t prev = 0xFFFFFFFFu;
                for (uint32_t i = 0; i < n; i++) {
                    const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, w = ld32(rec + 0xC);
                    const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
                    const uint32_t sel = w & 0x1F, mask = w >> 16;
                    if ((f & 0xE) != prev) {
                        if (f & 8) { t_a1e4(s, toc4, rec, n - i, pool); break; }
                        if (!(f & 2)) s2_formats(s, 0x4C, 0x48, 0xFFFFFFFFu); else s2_formats(s, 0x44, 0x40, 0xFFFFFFFFu);
                        s2_call(s, (f & 2) ? 0 : 1);
                    }
                    const uint32_t a2d = ld8(mesh + 0x2D);
                    if (a2d != pblend) t_blend(s, a2d);
                    t_636000(s, toc4, inst);
                    s.st.reg[0x1834] = 0x901u - ld16(inst + 0xEA);
                    s2_inst_rows(s, inst, 11);
                    s2_packet(s, sel >> 2);
                    s2_c4(s, mesh, inst);
                    t_fade(s, toc, w, mesh, inst, last);
                    const uint32_t tex7 = ld32(inst + 0xE0);
                    if (!(f & 2)) {
                        s3_f3a4(s, ld16(mesh + 0x28), sel, tex7);   /* 0066F3A4, param_4 = 1 */
                        s2_c16_c17(s, mesh, inst);                   /* 00667D98 */
                        s2_meshes(s, mesh, inst, lod, mask, L1690_D0, false);
                    } else {
                        /* 006692E8 (mat2 = 0xFFFF, param_5 = 1) */
                        const uint32_t fp = ld32(s.fp_tab + (0x20u | sel) * 4 + 0x1DC);
                        s2_two_mat(s, fp, ld16(mesh + 0x28), 0xFFFF, sel, ld16(mesh + 0xA), tex7, false);
                        s2_tex(s, 4, ld32(s.mat_s + 0x48) + (uint32_t)ld16(inst + 0xE8) * 0x40);
                        s2_tex(s, 14, ld32(s.mat_s + 0x48) + (uint32_t)ld16(inst + 0xE8) * 0x40 + 0x20);
                        s2_c16_c17(s, mesh, inst);                   /* 00668194 */
                        s2_meshes(s, mesh, inst, lod, mask, L1690_D8, false);
                    }
                    pblend = a2d; prev = f & 0xE;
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
