/* Tie buckets 2 / 4 (0066B024, the depth pre-pass both share) and the remaining tie families (native-re2): scenarios
   included from ncs_harness.cpp main() with one line, frames from 20 on. */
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
    k = 20;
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
}
