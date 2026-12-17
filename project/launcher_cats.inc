// Launcher categories: which options each settings page lists, and under which heading.
//
// Options are looked up by their settings.ini key, so the same table serves Resistance 2 and Resistance 3:
// a key the port does not have is skipped, and a group with none of its keys is left out. "prefix*" matches
// every key that starts with prefix. The section an option was registered with (add_option) is unchanged
// and still decides what Auto-detect resets; only where it is shown comes from here. An option no visible group
// lists (P_HIDDEN groups: testing, diagnostics, experimental) is not shown: cat_mark_hidden() marks it hidden, so it
// keeps its default (see Setting::hidden).
#define P_HIDDEN (-1)
struct CatGroup { int page; const char* head; const char* keys; };
static const CatGroup g_cat[] = {
    { P_DISPLAY,  "SCREEN",                        "display window monitor winremember resizable altenter minpause altmenu accesskeys aspect hudfix gamma" },
    { P_DISPLAY,  "FRAME RATE",                    "fps vsync menufps present dsync refreshswitch" },
    { P_DISPLAY,  "HDR",                           "hdr hdr_paper hdr_peak hdr_sat" },
    { P_GRAPHICS, "RESOLUTION",                    "res dynres dynresfloor filter" },
    { P_GRAPHICS, "QUALITY",                       "aniso lodbias shadowscale fxfullres ssao aoquality waterssr shadowpcf fullres lodscale noloadshed" },
    { P_GRAPHICS, "VIEW",                          "fov" },
    { P_GRAPHICS, "EFFECTS AND ACCESSIBILITY",     "fx_* colorblind" },
    { P_GRAPHICS, "PC REMASTER (OFF = PS3 LOOK)",  "mblur lut lutmix texhd decals" },
    { P_UPSCALE,  "ANTI-ALIASING AND UPSCALING",   "fsr upscale dlsspreset sharpen objmv fsr_fxreactive" },
    { P_UPSCALE,  "FRAME GENERATION AND LATENCY",  "dlss_fg fg_backend reflex latency" },
    { P_PERF,     "PROCESSOR",                     "cpu governor helperthreads" },
    { P_PERF,     "SHADER CACHE",                  "shaders precompile shaderthreads shaderinterp" },
    { P_CONTROLS, "AIMING AND STICKS",             "msensy aimtoggle aimassist deadzone curve outerdz antidz trigdz turnboost modernaim moderncurve moderndz crouchmode sprintmode crosshair xhair_color xhair_size" },
    { P_CONTROLS, "CONTROLLER",                    "padbackend padglyphs nswap enterbtn rumble p1pad lightbar pad_disconnect_pause pad_southpaw" },
    { P_CONTROLS, "GYRO",                          "gyro gyrosens gyroinvy gyrospace gyrocal" },
    { P_CONTROLS, "LOCAL CO-OP",                   "coop p2pad p2kb" },
    { P_CONTROLS, "PC REMASTER (OFF = PS3 LOOK)",  "sixaxis adtrig wkeys" },
    { P_CONTROLS, "CONTROLLER BUTTONS",            "padmap_*" },
    { P_AUDIO,    "SOUND",                         "volume audio_mono speakers audio_channels audio_buffer" },
    { P_AUDIO,    "IN THE BACKGROUND",             "background padbg" },
    { P_AUDIO,    "PC REMASTER (OFF = PS3 LOOK)",  "spatial fullrange hfcut" },
    { P_UI,       "NOTIFICATIONS",                 "trophytoast trophystyle" },
    { P_UI,       "MOVIES",                        "cutscene_skip cutscene_skip_all skiphint" },
    { P_UI,       "OVERLAYS",                      "overlay ovgraph uiscale benchkey" },
    { P_UI,       "PHOTO MODE AND DISCORD",        "photo freecam discord" },
    { P_ADVANCED, "START-UP",                      "skipintro language" },
    { P_ADVANCED, "GAMEPLAY",                      "gore dyndiff diff_dmg" },
    { P_ADVANCED, "CHEATS (SINGLE PLAYER)",        "cheat_god cheat_ammo cheat_grenades cheat_keys cheat_unlock" },
    { P_ADVANCED, "MODS AND TEXTURES",             "mods texpack hdui" },
    { P_ADVANCED, "SAVES",                         "savedir savebackup" },
    { P_ADVANCED, "CPU THREADS",                   "pcores threadprio" },
    { P_ADVANCED, "UPDATES",                       "updates" },
    { P_HIDDEN,   "TESTING (NEW FIXES)",           "t_acc_buffers t_acc_strict t_acc_shaderprec t_acc_commitflush t_acc_adslate t_acc_avneighbour t_acc_avlazy t_gov_hostwait t_fov_lod t_pace_lock t_icall_fast t_icall_2way t_zcull_exactfast t_heli_pingpong t_occ_glare_slot t_occ_objpoint t_reflex_auto t_occ_precise_hot t_occ_cull_hold t_zcull_find t_zcull_retire t_pushdesc t_hk_zcull t_zcullhint t_gx_diag t_hk_tick t_tex_expiry t_ocean_native t_llpoll_park t_jobfill t_jobdelay t_jobc91a t_spu_crit_prio t_usleep_hold t_evq_destroy t_lockline_sleep t_spurs_poll t_ovlget_fast t_lwmutex t_levelpoll t_mmfast t_avmmexact t_occ_wake t_occ_await_poll t_holar_swarm t_occ_stall t_kbm_game_layout t_nj_check t_nj_check_all t_water_jobs t_occ_kick_ab t_pipe_norm t_pipe_save t_shader_record t_fifo_direct2 t_fifo_chain t_same_skip t_prog_mru t_offload_spin t_objmv_cache t_objmv_skin_xform t_objmv_guard_trust t_objmv_nearest_pair t_fgholdhist t_label_kick t_fx_mask_batch t_cond_batch t_pipe_dyn t_pipe_recent t_pipe_cold t_fxsmap t_fxsmap_all t_fxsmap_surf t_malikov_tex t_texrtreuse t_texhashfast t_pushdelta t_texflicker t_query_fresh t_pacing_tol t_aahookfast t_aavpmemo t_fpancache t_quiet_timers t_voteoffload t_nullfs t_rebar_rings t_objmv_vs_reset t_water_spike t_water_spike_nb t_vtx_cache_guard t_aniso_point t_crash_firstchance t_ssr_waves t_water_shader t_streak_ab t_zcull_mode t_zcull_20198 t_depth_dma_20181 t_fp_flowctrl_20173 t_tex_un3d t_depth_eq_lsb t_pgo_train t_vmx_nj t_fmadds_fused t_fmas_exact t_farith_exact t_vexplog t_spu_xfloat t_guest_text_ro t_waitflush t_texpool_lock t_caustic_bias t_mem_priority t_fg_base_gate t_fg_recreate_off t_fg_lowbase_notice t_pace_lock_fg t_spu_fpmode t_spu_dpnear t_tex_slot_memo t_pipe_memo_big t_cs_prewarm t_pass_prewarm t_subopt_keep t_occ_aa_samples t_lod_exact t_query_inpass t_padsteam t_audio_limit_smooth t_objmv_prewarm t_spu_dpdenorm t_movie_lfe t_mainprio t_keepawake t_lane_prio t_lane_steal t_omlane_inline t_omlane_spin t_split2steal t_vtxlayoutmemo t_pace_late" },
    { P_HIDDEN,   "TESTING (DIAGNOSTIC LOGS)",     "t_perf_diag t_water_needle t_frametime t_ft_exclude t_hitch_log t_log_keep_prev t_gpu_time t_gpu_pass t_pass_end t_vram_budget t_fg_diag t_rsx_ab t_rsx_prof t_phys_log t_nj_stats t_llpark_stats t_bloom_cap t_water_gpu t_offcpu t_r2_diag" },
    { P_HIDDEN,   "DIAGNOSTICS",                   "fifodiff" },
    { P_HIDDEN,   "EXPERIMENTAL",                  "native_r native_verify" },
};
static const char* g_page_title[P_COUNT] = { "Display", "Graphics", "Upscaling & Frame Generation", "Performance",
                                             "Controls", "Audio", "Interface & Notifications", "Advanced",
                                             "Trophies", "Saves & tools", "About", "Home" };
static const char* g_page_intro[P_COUNT] = {
    "How the game window looks and how fast it runs.",
    "Image quality. Higher settings look better and cost more GPU time.",
    "Anti-aliasing, DLSS / FSR / XeSS upscaling, sharpening and frame generation.",
    "How the game uses your processor and builds its shaders.",
    "",
    "Sound output, and what the game does while it is in the background.",
    "Notifications, hints and overlays the game shows while you play.",
    "Start-up, mods, saves and updates.",
    "", "", "", "" };

// calls f(index into g_set) for every option the space-separated key list names, in list order
template <class F> static void cat_each(const char* keys, F f)
{
    for (const char* p = keys; *p;) {
        while (*p == ' ') p++;
        const char* e = p; while (*e && *e != ' ') e++;
        if (e > p) {
            const bool pre = e[-1] == '*';
            const size_t n = (size_t)(e - p) - (pre ? 1 : 0);
            for (size_t i = 0; i < g_set.size(); i++) {
                const char* k = g_set[i].key;
                if (pre ? strncmp(k, p, n) == 0 : (strlen(k) == n && strncmp(k, p, n) == 0)) {
                    f((int)i);
                    if (!pre) break;
                }
            }
        }
        p = e;
    }
}
static void cat_group(float x, float& y, float w, const char* head, const std::vector<int>& rows, bool& first)
{
    if (rows.empty()) return;
    if (!first) y += SF(18);
    first = false;
    deco(D_H2, RectF(x, y, w, SF(22)), head); y += SF(26);
    for (int si : rows) layout_setting_row(x, y, w, si);
}
// the groups of one page
static void layout_cat_groups(float x, float& y, float w, int page, bool first = true)
{
    for (auto& g : g_cat) {
        if (g.page != page) continue;
        std::vector<int> rows;
        cat_each(g.keys, [&](int i) { rows.push_back(i); });
        if (page == P_GRAPHICS && !strncmp(g.head, "PC REMASTER", 11)) {
            // the handheld preset is a button, so this group is shown even when no remaster row exists
            if (rows.empty()) { if (!first) y += SF(18); first = false; deco(D_H2, RectF(x, y, w, SF(22)), g.head); y += SF(26); }
            else cat_group(x, y, w, g.head, rows, first);
            layout_remaster_graphics_buttons(x, y, w);
            continue;
        }
        cat_group(x, y, w, g.head, rows, first);
    }

}

// Setting::hidden for every option no visible group lists. Called once, after every option is registered.
static void cat_mark_hidden()
{
    for (auto& s : g_set) s.hidden = true;
    for (auto& g : g_cat)
        if (g.page != P_HIDDEN) cat_each(g.keys, [&](int i) { g_set[i].hidden = false; });
    cat_each(LX_TOOLS_KEYS, [&](int i) { g_set[i].hidden = false; });     // rows on the Saves & tools page
}
