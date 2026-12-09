/* Tie buckets 2 / 4 (0066B024, the depth pre-pass both share) and the remaining tie families (native-re2): scenarios
   included from ncs_harness.cpp main() with one line, frames from 40 on. */
{
auto pre_pass_common = [&](uint32_t emitter, bool deferral, bool on) {
    common(emitter, deferral);
    W8(A70 + 0x10 + 0xC80, on ? 1 : 0);
    /* [TOC-0x7ED4]: the 8 vertex-array masks indexed by flags & 7 */
    const uint32_t vam = 0x68E00;
    W32(TOC - 0x7ED4, vam);
    for (uint32_t j = 0; j < 8; j++) W32(vam + 4 * j, j == 5 ? 0 : (0x3u | j << 2) & 0x1F);
    W32(VACFG + 0x44, VACFG + 0x200); W32(VACFG + 0x40, 5);
    for (uint32_t j = 0; j < 5; j++) { W8(VACFG + 0x200 + 4 * j, j); W8(VACFG + 0x201 + 4 * j, 2 + j); W8(VACFG + 0x202 + 4 * j, 4 - j % 2); W8(VACFG + 0x203 + 4 * j, 0x20 + 4 * j); }
    /* VP [vp_tab + (flags & 7) * 4 + 0x10C] (two of them the same program: no re-upload), FP [fp_tab + flags * 4 + 0x900] */
    static const uint32_t ids[4] = {20, 5, 44, 60};
    for (uint32_t j = 0; j < 8; j++) W32(VPTAB + 0x10C + 4 * j, j == 3 ? R32(VPTAB + 0x10C) : vpobj(4 + j % 3, 5 + j % 2, 2 + j % 3, ids));
    for (uint32_t j = 0; j < 16; j++) W32(FPTAB + 0x900 + 4 * j, fpobj(5 + j % 4, j % 4 == 1 ? 0 : 10 + j % 3));
    W32(TOC - 0x7EDC, fbits(0.375f));
    for (uint32_t m = 0; m < 8; m++) W32(MAT + m * 0x80 + 0x34, fbits(-0.5f * m));
    /* [inst + 0xB0]: the 00693C00 matrix source (non-zero gates the run on record 0) */
    for (uint32_t q = 0; q < 4; q++) {
        const uint32_t mx = 0x6A000 + q * 0x100;
        for (uint32_t w = 0; w < 16; w++) W32(mx + 4 * w, fbits((w % 5 == 0 ? 1.0f : 0.0625f * w) + 0.5f * q));
        W32(POOL + q * 0x100 + 0xB0, mx);
    }
};
    k = 40;
    /* bucket 2: every flag bit (vertex masks, VP / FP per flags, flags&1 leaf 00668194 with tex 12/9/0xB, flags&2/4/8
       texture and c21 gates), material + cull changes, reports on / off, deferral */
    {
        vm_reset(); pre_pass_common(0x0066B024u, true, true);
        const uint32_t A = mesh(0, 1, 2, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x40), C = mesh(2, 3, 0, 3, 0x18);
        const uint32_t D = mesh(3, 4, 1, 0xFFFF, 600);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 0xFFFF);
        for (uint32_t q = 0; q < 4; q++) W32(POOL + q * 0x100 + 0xB0, 0x6A000 + q * 0x100);
        recs({{0, A, 0, 0, 0, 0, 0}, {0, B, 1, 1, 1, 0, 1}, {1, C, 0, 2, 5, 0, 2}, {1, D, 2, 3, 2, 0, 0},
              {2, A, 1, 0, 3, 0, 3}, {3, B, 0, 2, 0, 0, 1}, {4, C, 0, 1, 9, 0, 0}, {5, D, 1, 3, 1, 0, 0},
              {8, A, 0, 2, 2, 0, 0}, {9, B, 2, 0, 3, 0, 2}, {0xC, C, 0, 3, 7, 0, 1}, {0xF, D, 0, 1, 0, 0, 3},
              {0xF, A, 3, 1, 1, 0, 0}, {0, A, 0, 0, 2, 0, 0}});
        ok &= run(k++, 0x0066B024u, 2, 14);
    }
    /* bucket 4 (the same callback): no deferral, reports off (rep_n 0), starting on flags&1 */
    {
        vm_reset(); pre_pass_common(0x0066B024u, false, true);
        W32(CFG + 0x68, 0);
        const uint32_t A = mesh(0, 5, 6, 1, 0x30), B = mesh(1, 6, 7, 0xFFFF, 0x120);
        inst(0, false, 0xFFFF); inst(1, false, 2); inst(2, true, 0xFFFF);
        for (uint32_t q = 0; q < 3; q++) W32(POOL + q * 0x100 + 0xB0, 0x6A000 + q * 0x100);
        recs({{1, A, 0, 0, 0, 0, 1}, {1, B, 1, 1, 1, 0, 0}, {6, B, 0, 2, 2, 0, 3}, {7, A, 2, 0, 3, 0, 0}, {0xE, A, 0, 1, 0, 0, 1}});
        ok &= run(k++, 0x0066B024u, 4, 5);
    }
    /* gates: pre-pass off, then record 0's instance without a matrix: no draws, nothing emitted */
    {
        vm_reset(); pre_pass_common(0x0066B024u, false, false);
        const uint32_t A = mesh(0, 1, 2, 2, 0x24);
        inst(0, false, 0xFFFF);
        W32(POOL + 0xB0, 0x6A000);
        recs({{0, A, 0, 0, 0, 0, 0}});
        ok &= run(k++, 0x0066B024u, 2, 1);
    }
    {
        vm_reset(); pre_pass_common(0x0066B024u, false, true);
        const uint32_t A = mesh(0, 1, 2, 2, 0x24);
        inst(0, false, 0xFFFF); inst(1, false, 0xFFFF);
        W32(POOL + 0xB0, 0); W32(POOL + 0x100 + 0xB0, 0x6A100);
        recs({{0, A, 0, 0, 0, 0, 0}, {0, A, 0, 1, 0, 0, 0}});
        ok &= run(k++, 0x0066B024u, 4, 2);
    }
    /* ---- remaining ties 0x22 (006703D0 + handoff 0066A1E4), 0x23 (0066DD88), 0x27 (006688AC), frames 44+ */
    /* 00636000's own TOC ([r2-0x6EE0]) with its context and constants, and per instance x = +0xEC. odd = the
       round-to-odd case of fmsubs (f2 = 1-2^-24, c = 1+2^-23, b = -2^-47(1+2^-23): exact 1+2^-24+2^-70 rounds up to
       single, a double rounding would tie to 1.0) */
    auto tie_common = [&](bool odd, float thr) {
        const uint32_t T4 = 0xE8000, C4 = 0xE1000;
        W32(R2 - 0x6EE0, T4); W32(T4 - 0x7FF8, C4); W32(C4 + 0x340, GCTX);
        W32(T4 - 0x7FCC, fbits(odd ? 1.0f : 0.01f)); W32(T4 - 0x7FBC, fbits(0.0f)); W32(T4 - 0x7FC4, fbits(1.0f));
        W32(T4 - 0x7FB4, odd ? 0x3F800001u : fbits(124.0f)); W32(T4 - 0x7FAC, odd ? 0xA8000001u : fbits(128.0f));
        W32(T4 - 0x7FA4, odd ? 0x3F800001u : fbits(0.96875f));
        static const uint32_t xs[4] = {0, 0xC0400000u /* -3 */, 0x437A0000u /* 250 */, 0x7FC00000u /* NaN */};
        for (uint32_t q = 0; q < 4; q++) W32(POOL + q * 0x100 + 0xEC, q ? xs[q] : (odd ? 0x3F7FFFFFu : fbits(50.0f)));
        shadow_common();
        W32(TOC - 0x7F04, fbits(thr)); W32(TOC - 0x7EE8, fbits(0.5f)); W32(TOC - 0x7F6C, fbits(0.0625f));
    };
    /* 0x22: main loop flags 0/1/2/3 (CALL 1 / 0, 0066F3A4 vs 006692E8 with mat2 forced -1), blend 2 / other changes,
       fade on / off (rec+0xC & 0x100), then the handoff: phase 1 (8 / 9 / 0xB / 0xA, mat2 changes, its first record
       with 0x901-[inst+0xEA] == -1: no 1834), phase 2 (0xC / 0xD / 0xF / 0xE), deferral */
    {
        vm_reset(); common(0x006703D0u, true);
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x40), C = mesh(2, 3, 4, 5, 0x18);
        const uint32_t D = mesh(3, 4, 5, 0xFFFF, 600), E = mesh(4, 5, 6, 7, 0x60);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 2, 300); shadow_mesh(C, 1, 333); shadow_mesh(D, 2, 1000); shadow_mesh(E, 0, 300);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 0xFFFF);
        tie_common(false, 1.0f / 255.0f);
        W16(POOL + 3 * 0x100 + 0xEA, 0x902);
        recs({{0, A, 0, 0, 0, 0x101, 0}, {0, A, 1, 3, 1, 0x102, 0}, {1, B, 1, 1, 2, 0x006, 1}, {2, C, 0, 2, 5, 0x104, 0},
              {3, D, 2, 0, 3, 0x111, 0}, {2, E, 0, 3, 1, 0x013, 2}, {0, C, 0, 1, 0, 0x11E, 0},
              {8, D, 0, 3, 0, 0x101, 0}, {9, E, 1, 2, 1, 0x102, 1}, {9, D, 0, 0, 1, 0x002, 0}, {0xB, D, 0, 1, 2, 0x103, 0},
              {0xA, A, 0, 3, 2, 0x103, 0}, {0xB, B, 0, 2, 2, 0x100, 0},
              {0xC, B, 0, 1, 3, 0x100, 0}, {0xD, C, 1, 2, 3, 0x000, 1}, {0xF, E, 2, 0, 0, 0x101, 1}, {0xE, D, 0, 2, 9, 0x102, 0},
              {0xE, A, 0, 3, 1, 0x100, 0}});
        ok &= run(k++, 0x006703D0u, 0x22, 18);
    }
    /* 0x22 with Q37 depth state from the CALL blocks (0A68 / 0A70 / 0A74 non-zero; 00636000 rewrites 0A78 / 0A7C per
       record), the fmsubs round-to-odd constants, a coarse fade threshold (writes skipped), into the handoff */
    {
        vm_reset(); common(0x006703D0u, false);
        bias_blocks();
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x80), C = mesh(2, 3, 4, 6, 0x30);
        shadow_mesh(A, 2, 300); shadow_mesh(B, 0, 333); shadow_mesh(C, 2, 300);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 1);
        tie_common(true, 0.3f);
        recs({{0, A, 0, 0, 0, 0x101, 0}, {2, B, 1, 1, 1, 0x105, 1}, {0, C, 0, 2, 2, 0x100, 0}, {0, A, 0, 3, 3, 0x101, 0},
              {9, A, 0, 3, 0, 0x101, 0}, {0xB, C, 1, 0, 1, 0x100, 1}, {0xD, B, 0, 1, 2, 0x101, 0}, {0xD, A, 0, 2, 0, 0x100, 0}});
        ok &= run(k++, 0x006703D0u, 0x22, 8);
    }
    /* 0x22 straight into handoff phase 2 (phase 1 breaks on record 0): FP +0x35C, full 4-bit flag compare */
    {
        vm_reset(); common(0x006703D0u, false);
        const uint32_t A = mesh(0, 1, 2, 4, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x140), C = mesh(2, 3, 5, 0xFFFF, 0x50);
        shadow_mesh(A, 1, 300); shadow_mesh(B, 2, 300); shadow_mesh(C, 0, 333);
        inst(0, false, 0xFFFF); inst(1, false, 2); inst(2, false, 4); inst(3, false, 0xFFFF);
        tie_common(false, 1.0f / 255.0f);
        recs({{0xC, A, 0, 0, 0, 0x100, 1}, {0xE, B, 1, 1, 1, 0x101, 0}, {0xF, C, 0, 2, 2, 0x100, 0}, {0xD, C, 0, 3, 0, 0x100, 1},
              {0xD, A, 0, 0, 1, 0x000, 0}});
        ok &= run(k++, 0x006703D0u, 0x22, 5);
    }
    /* 0x23: blend 2 (with 0A78 / 0A7C = 0, no 00636000) / other, mat2 -1 / set, FP fallback (sel & ~0x10), fade
       on / off, deferral */
    {
        vm_reset(); common(0x0066DD88u, true);
        k14_tables();
        for (uint32_t i = 0x6DC / 4; i < 0x6DC / 4 + 0x80; i++) if ((i - 0x6DC / 4) & 0x10) W32(FPTAB + 4 * i, (i & 1) ? 0 : fpobj(4, 13));
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x80), C = mesh(2, 4, 5, 6, 0x110);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 2, 300); shadow_mesh(C, 1, 333);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 1);
        tie_common(false, 1.0f / 255.0f);
        recs({{0, A, 0, 0, 0, 0x111, 0}, {0, A, 1, 2, 1, 0x105, 1}, {0, B, 0, 1, 2, 0x013, 0}, {0, B, 1, 0, 3, 0x10A, 1},
              {0, C, 0, 2, 7, 0x11F, 0}, {0, C, 2, 3, 0, 0x002, 0}, {0, B, 0, 3, 1, 0x116, 2}, {0, A, 1, 1, 2, 0x107, 0}});
        ok &= run(k++, 0x0066DD88u, 0x23, 8);
    }
    /* 0x23 with Q37 depth state from the CALL block, round-to-odd constants, coarse threshold */
    {
        vm_reset(); common(0x0066DD88u, false);
        bias_blocks(); k14_tables();
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x80);
        shadow_mesh(A, 1, 300); shadow_mesh(B, 2, 333);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 1);
        tie_common(true, 0.3f);
        recs({{0, A, 0, 0, 0, 0x111, 0}, {0, B, 1, 2, 1, 0x105, 1}, {0, A, 1, 1, 2, 0x113, 0}, {0, A, 0, 3, 3, 0x10A, 1},
              {0, B, 0, 0, 3, 0x00A, 0}});
        ok &= run(k++, 0x0066DD88u, 0x23, 5);
    }
    /* 0x27: material index / cull changes (cull 0 first: no 1834), fade on / off, deferral */
    {
        vm_reset(); common(0x006688ACu, true);
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x80), C = mesh(2, 1, 5, 6, 0x110);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 1, 300); shadow_mesh(C, 2, 333);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 1);
        tie_common(false, 1.0f / 255.0f);
        recs({{0, A, 0, 0, 0, 0x100, 0}, {0, A, 1, 0, 1, 0x101, 1}, {0, B, 0, 1, 2, 0x000, 0}, {0, C, 1, 2, 3, 0x100, 1},
              {0, C, 0, 3, 7, 0x100, 0}, {0, A, 2, 3, 0, 0x000, 0}, {0, B, 0, 1, 1, 0x100, 2}});
        ok &= run(k++, 0x006688ACu, 0x27, 7);
    }
    {
        vm_reset(); common(0x006688ACu, false);
        const uint32_t A = mesh(0, 3, 0xFFFF, 2, 0x24), B = mesh(1, 4, 3, 0xFFFF, 0x80);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 0, 1000);
        inst(0, false, 0xFFFF); inst(1, false, 3); inst(2, false, 4); inst(3, false, 1);
        tie_common(true, 0.3f);
        recs({{0, A, 0, 3, 0, 0x100, 0}, {0, B, 1, 0, 1, 0x100, 1}, {0, B, 0, 2, 2, 0x100, 0}, {0, A, 0, 1, 3, 0x000, 1}});
        ok &= run(k++, 0x006688ACu, 0x27, 4);
    }
    /* TRUNC (frames 51+): the per-record room check reads the live put (GCTX+8) against an end just past 0x8000, so
       the callback stops early. The prediction is not cut: the guest's draws must be an exact prefix of it (word_oracle
       TRUNC), which is what the VK side relies on (records are consumed by guest draw index, the tail is never used) */
    auto trunc_room = [&](uint32_t slack) { W32(ROOM + 0x100, GCTX); W32(ROOM + 4, R32(GCTX + 8) + 0x8000 + slack); };
    {   /* 0x22: stops mid main loop, before the handoff */
        vm_reset(); common(0x006703D0u, false);
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x40), C = mesh(2, 3, 4, 5, 0x18);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 2, 300); shadow_mesh(C, 1, 333);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 0xFFFF);
        tie_common(false, 1.0f / 255.0f);
        recs({{0, A, 0, 0, 0, 0x101, 0}, {0, A, 1, 3, 1, 0x102, 0}, {1, B, 1, 1, 2, 0x006, 1}, {2, C, 0, 2, 3, 0x104, 0},
              {2, A, 0, 1, 1, 0x100, 0}, {0, B, 1, 3, 2, 0x101, 0}, {9, C, 0, 0, 1, 0x101, 0}, {0xD, A, 0, 2, 0, 0x100, 0}});
        trunc_room(0x900);
        ok &= run(k++, 0x006703D0u, 0x22, 8);
    }
    {   /* 0x27: no room on record 0, no draws */
        vm_reset(); common(0x006688ACu, false);
        const uint32_t A = mesh(0, 3, 0xFFFF, 2, 0x24), B = mesh(1, 4, 3, 0xFFFF, 0x80);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 0, 1000);
        inst(0, false, 0xFFFF); inst(1, false, 3); inst(2, false, 4); inst(3, false, 1);
        tie_common(false, 1.0f / 255.0f);
        recs({{0, A, 0, 3, 0, 0x100, 0}, {0, B, 1, 0, 1, 0x100, 1}, {0, B, 0, 2, 2, 0x100, 0}});
        trunc_room(0);
        ok &= run(k++, 0x006688ACu, 0x27, 3);
    }
    {   /* 0x45: stops mid-run after the alpha switch */
        vm_reset(); common(0x00668E18u, false);
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x80);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 2, 300);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 1);
        shadow_common();
        recs({{0, A, 0, 0, 0, 0x100, 0}, {0, A, 1, 1, 1, 0x100, 0}, {0, B, 0, 2, 2, 0x100, 0}, {0, B, 1, 3, 3, 0x100, 0},
              {0, A, 0, 0, 1, 0x100, 0}, {0, B, 2, 1, 2, 0x100, 0}});
        trunc_room(0x380);
        ok &= run(k++, 0x00668E18u, 0x45, 6);
    }
}
