/* Resistance 2 PC port: PC extras (r2_pcport.cpp's "More PC Options" page and
 * everything behind it). Runs on the game window's thread from r2_pcport.cpp
 * ui_tick (r2x_ui_tick) plus the frame limiter (r2x_frame_tick, stubs.cpp).
 *
 *   Extras menu      F10 -> More PC Options (or F9 directly): post effects,
 *                    colour-blind filter, crosshair, HDR / Reflex (next start),
 *                    cutscene skip, intro skip, Discord, key bindings, controller
 *                    layout. Changes go to settings.ini + settings.bat (launcher).
 *   Key bindings     controls.txt rows (KEY = ACTION # Label); Enter = press a new
 *                    key, Esc cancels; cellPad re-reads the file at once.
 *   Controller       PAD_MAP_<button>=<button>, PAD_SOUTHPAW=1 (cellPad XInput hook).
 *   Post effects     R2_FX_SCREEN_BLUR / R2_FX_CAMERA_SHAKE / R2_FX_LETTERBOX (1 = as
 *                    the game, 0 = off): the game's Lua script functions are pointed
 *                    at a no-op function (their OPD words in the Lua binding table).
 *                    R2_FX_SCREEN_BLUR unset = auto: off while frame generation runs
 *                    (generated frames smear the scripted full-screen blur), else on.
 *   Cutscene skip    R2_CUTSCENE_SKIP=1: hold Space / Enter / A / Start for 1 s
 *                    while a pre-rendered movie (.bik) plays. R2_CUTSCENE_SKIP_ALL
 *                    (default 1; 0 = off): unwatched movies too (r2x_movie_seen).
 *   Photo mode       R2_PHOTO (default on; 0 = off), F7: pause, hide the port's
 *                    overlays, F12 = shot. R2_PHOTO_HIDE_HUD (default 1; 0 = off):
 *                    game's HUD too (the last frame's scene from before its first
 *                    HUD draw, VKR2FrameGen.cpp; one display-buffer copy a frame).
 *   Crosshair        R2_CROSSHAIR=0|dot|cross: a small marker at the centre while
 *                    on foot (for when the game's reticle is hard to see).
 *   Pause on pad loss R2_PAD_DISCONNECT_PAUSE=1.
 *   Discord          R2_DISCORD=1 (+ R2_DISCORD_APPID or discord_appid.txt): Rich Presence over the
 *                    local IPC pipe (\\.\pipe\discord-ipc-N); silent if not running.
 *   Benchmark        R2_BENCH=1: scripted boot into the first level, measure
 *                    R2_BENCH_SECONDS, write logs\bench\R2_bench_<date>.txt, quit.
 *   Script log       R2_LUA_LOG (default 0; 1 = on, a diagnostic): the level scripts' prt() messages
 *                    as [lua] lines (r2x_lua_prt).
 *
 * The menu, the photo-mode note, the controller-lost dialog and the crosshair are
 * drawn into the game's swapchain image (port_osd.h), so they show in exclusive
 * fullscreen too; layered windows only with PORT_OSD=layered or before the renderer's
 * first present. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xinput.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>
#include <time.h>
#include <vector>
#include <string>
#include <algorithm>
#include <mutex>
#include <set>
#include "port_osd.h"
#include "port_fastboot.h"
#include "ps3emu/port_pc_extras2.h"
#include "../ps3recomp/runtime/syscalls/ps3_waitstat.h"   /* R2_REFLEX_SLEEP_AUTO: the game thread's guest waits */
#pragma comment(lib, "xinput.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

#ifndef PCX_PREFIX
#define PCX_PREFIX "R2"
#define PCX_GAME_NAME "Resistance 2"
#define PCX_TAG "r2x"
#endif

extern "C" {
extern volatile int g_port_ui_modal;                         /* cellPad.c */
extern volatile int g_port_input_kbm;                        /* cellPad.c: port 0 is the keyboard */
extern volatile int g_port_front_end;
extern volatile unsigned long long g_pad_inj_until;          /* cellPad.c: injected presses on port 0 */
extern volatile uint32_t g_pad_inj_btn, g_pad_inj_sticks, g_pad_inj_clear;
void cellpad_reload_controls(void);                          /* cellPad.c */
extern void (*volatile g_port_xi_hook)(int port, void* gamepad);
extern void (*volatile g_port_file_open_cb)(int slot, const char* path);   /* sys_fs.c */
extern void (*volatile g_port_file_close_cb)(int slot);
extern volatile unsigned long long g_r2_look_ms;             /* stubs.cpp: on-foot look code last ran */
extern uint8_t* vm_base;
void r2pf_toast(const char* title, const char* text, char badge);
void r2pf_hint(const char* title, const char* text, unsigned ms);
int r2_cheat_set(int which, int on);                         /* r2_cheats.cpp: new state, -1 bench / -2 online */
void r2_cheats_init_env(void);
extern volatile int g_r2_cheat_ammo;                         /* r2_cheats.cpp */
int r2pf_overlay_get(void);
void r2pf_overlay_set(int on);
void r2rsx_prof_enable(int on);
int r2rsx_prof_sample(double* frames, double* draws_per_frame, double* us_per_draw);
/* RPCS3 side (VKR2PcExtras.cpp): live post-process parameters */
extern volatile int g_pc_cvd_mode;                           /* 0 off, 1 protan, 2 deutan, 3 tritan */
extern volatile int g_pc_hdr_active;                         /* the swapchain is HDR */
extern volatile int g_pc_reflex_active;
void r2pc_reflex_sleep(void);
extern volatile int g_r2_frame_guest_wait_us;   /* VKR2PcExtras.cpp: R2_REFLEX_SLEEP_AUTO */
/* cellPad.c: called on the first pad read of a game frame (Reflex INPUT_SAMPLE) */
extern void (*volatile g_pad_input_hook)(void);
/* rsx_d3d12_engine.c: Direct3D 12 renderer latency reduction (no-op on the other renderers) */
int  rsx_d3d12_engine_latency_frame(void);
void rsx_d3d12_engine_latency_input(void);
}

/* ---- small helpers (same file formats as r2_pcport.cpp / the launcher) ---- */
static std::string ltrim(const std::string& s) { size_t i = 0; while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++; return s.substr(i); }
static bool starts_ci(const std::string& s, const std::string& p) { return s.size() >= p.size() && !_strnicmp(s.c_str(), p.c_str(), p.size()); }
static bool read_lines(const char* path, std::vector<std::string>& out)
{
    FILE* f = fopen(path, "r");
    if (!f) return false;
    char line[1024];
    while (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; out.push_back(line); }
    fclose(f);
    return true;
}
static bool write_lines(const char* path, const std::vector<std::string>& out)
{
    char tmp[MAX_PATH]; snprintf(tmp, sizeof tmp, "%s.pcx.tmp", path);
    FILE* f = fopen(tmp, "w");
    if (!f) return false;
    for (auto& l : out) fprintf(f, "%s\n", l.c_str());
    const bool ok = fclose(f) == 0;
    if (!ok || !MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) { DeleteFileA(tmp); return false; }
    return true;
}
static bool file_set(const char* path, const std::string& prefix, const std::string& line, const char* header)
{
    std::vector<std::string> in, out;
    const bool had = read_lines(path, in);
    if (!had && line.empty()) return true;
    bool done = false;
    for (auto& l : in) {
        if (starts_ci(ltrim(l), prefix)) { if (!done && !line.empty()) out.push_back(line); done = true; continue; }
        out.push_back(l);
    }
    if (!done && !line.empty()) { if (!had && header) out.push_back(header); out.push_back(line); }
    return write_lines(path, out);
}
static void ini_set(const char* key, const std::string& v) { file_set("settings.ini", std::string(key) + "=", std::string(key) + "=" + v, NULL); }
static void bat_set(const char* env, const std::string& v)
{
    file_set("settings.bat", std::string("set \"") + env + "=", v.empty() ? std::string() : std::string("set \"") + env + "=" + v + "\"", "@echo off");
}
static std::string envs(const char* name, const char* def)
{
    char full[96]; snprintf(full, sizeof full, "%s_%s", PCX_PREFIX, name);
    const char* e = getenv(full); return (e && *e) ? e : def;
}
static int envi(const char* name, int def) { std::string v = envs(name, ""); return v.empty() ? def : atoi(v.c_str()); }
/* the "Hold Space / A to skip" hint when a movie starts. PORT_SKIP_HINT (or <prefix>_SKIP_HINT; launcher
   "Show cutscene skip hint") unset/empty = auto: shown while Hold to skip movies and Skip unwatched movies
   are both on (checked live), since every story movie can then be skipped. 0/off = never, 1/on = always. */
static int skip_hint_auto(void);
static int skip_hint_on(void)
{
    static int mode = -2;  /* -1 auto, 0 never, 1 always; only the explicit env value is cached */
    if (mode == -2) {
        const char* e = getenv("PORT_SKIP_HINT");
        const std::string v = (e && *e) ? std::string(e) : envs("SKIP_HINT", "");
        const char* s = v.c_str();
        mode = (v == "1" || _stricmp(s, "on") == 0 || _stricmp(s, "true") == 0) ? 1
             : (v == "0" || _stricmp(s, "off") == 0 || _stricmp(s, "false") == 0) ? 0 : -1;
    }
    return mode < 0 ? skip_hint_auto() : mode;
}
static int skip_test_unseen(void)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("PORT_SKIP_TEST_UNSEEN"); on = e && atoi(e) == 1; }
    return on;
}
static double now_s(void)
{
    static LARGE_INTEGER f = {}; if (!f.QuadPart) QueryPerformanceFrequency(&f);
    LARGE_INTEGER c; QueryPerformanceCounter(&c); return (double)c.QuadPart / (double)f.QuadPart;
}
static int host_focused(HWND game)
{
    HWND fg = GetForegroundWindow();
    if (!fg) return 0;
    DWORD pid = 0; GetWindowThreadProcessId(fg, &pid);
    return pid == GetCurrentProcessId() && !IsIconic(game);
}
#define LOG(...) do { fprintf(stderr, "[" PCX_TAG "] " __VA_ARGS__); fputc('\n', stderr); } while (0)

/* ======================================================================
 * Post effects: the game's Lua script functions, pointed at a no-op.
 * Each entry is the big-endian code address in the function's OPD (the
 * Lua binding table keeps the OPD address; only the code word changes).
 * Patched only while the word still holds the original or the no-op. */
struct FxPatch { const char* env; const char* name; uint32_t ea, orig; int on; };
static const uint32_t FX_NOOP = 0x0002C650u;
static FxPatch s_fx[] = {
    { "FX_SCREEN_BLUR",   "screen blur (motion / damage blur)", 0x00D748D0u, 0x000CBF84u, 1 },
    { "FX_SCREEN_BLUR",   "node blur",                          0x00D748B0u, 0x000CBD20u, 1 },
    { "FX_CAMERA_SHAKE",  "screen shake",                       0x00D74768u, 0x000C9AD4u, 1 },
    { "FX_CAMERA_SHAKE",  "camera shake",                       0x00D74760u, 0x000C99BCu, 1 },
    { "FX_LETTERBOX",     "cinematic letterbox",                0x00D74798u, 0x000C9F1Cu, 1 },
};
static void fx_apply(void)
{
    if (!vm_base) return;
    for (auto& p : s_fx) {
        volatile uint32_t* w = (volatile uint32_t*)(vm_base + p.ea);
        const uint32_t cur = _byteswap_ulong(*w), want = p.on ? p.orig : FX_NOOP;
        if (cur == want) continue;
        if (cur != p.orig && cur != FX_NOOP) continue;   /* not what we expect: leave it */
        *w = _byteswap_ulong(want);
        LOG("%s %s", p.name, p.on ? "restored" : "off");
    }
}
static void fx_set(const char* env, int on) { for (auto& p : s_fx) if (!strcmp(p.env, env)) p.on = on; fx_apply(); }
/* R2_FX_SCREEN_BLUR: "" = auto (off while frame generation shows generated frames, NVIDIA's DLSS-G guidance for
 * motion blur; R2's blur is a scripted full-screen pulse with no strength to scale), "1" = always on, "0" = off.
 * Frame generation counts as running until ~10 s (600 game frames) after it last presented, so menus, cuts and loads
 * do not flip the blur back and forth. */
extern "C" volatile int g_r2fg_active;           /* VKR2FrameGen.cpp: frames shown per present, 0 = FG off */
extern "C" volatile int g_r2fg_active_default = 0;
#pragma comment(linker, "/alternatename:g_r2fg_active=g_r2fg_active_default")
static int s_blur_mode = 0;                       /* 0 auto, 1 on, 2 off */
static int s_fg_idle = 1 << 30;                   /* game frames since frame generation last ran */
static void fx_blur_update(void)
{
    const int on = s_blur_mode == 1 || (s_blur_mode == 0 && s_fg_idle >= 600);
    for (auto& p : s_fx) if (!strcmp(p.env, "FX_SCREEN_BLUR")) p.on = on;
}

/* ======================================================================
 * Controller layout (XInput hook in cellPad.c pad_poll_xinput) */
enum { XB_A, XB_B, XB_X, XB_Y, XB_LB, XB_RB, XB_LT, XB_RT, XB_LS, XB_RS, XB_BACK, XB_START, XB_COUNT };
static const char* s_xb_key[XB_COUNT] = { "A", "B", "X", "Y", "LB", "RB", "LT", "RT", "LS", "RS", "BACK", "START" };
static const wchar_t* s_xb_name[XB_COUNT] = { L"A", L"B", L"X", L"Y", L"LB", L"RB", L"LT", L"RT", L"Left stick click",
                                              L"Right stick click", L"View", L"Menu" };
static const WORD s_xb_bit[XB_COUNT] = { XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
    XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, 0, 0, XINPUT_GAMEPAD_LEFT_THUMB,
    XINPUT_GAMEPAD_RIGHT_THUMB, XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_START };
static volatile int s_xmap[XB_COUNT];   /* physical -> acts as */
static volatile int s_southpaw = 0, s_xmap_ident = 1;
static void xmap_load(void)
{
    s_xmap_ident = 1;
    for (int i = 0; i < XB_COUNT; i++) {
        char k[32]; snprintf(k, sizeof k, "PAD_MAP_%s", s_xb_key[i]);
        const char* e = getenv(k); s_xmap[i] = i;
        if (e && *e) for (int j = 0; j < XB_COUNT; j++) if (!_stricmp(e, s_xb_key[j])) s_xmap[i] = j;
        if (s_xmap[i] != i) s_xmap_ident = 0;
    }
    const char* sp = getenv("PAD_SOUTHPAW"); s_southpaw = sp && *sp && *sp != '0';
}
static void xi_hook(int port, void* gp_)
{
    (void)port;
    XINPUT_GAMEPAD* gp = (XINPUT_GAMEPAD*)gp_;
    if (s_southpaw) {
        std::swap(gp->sThumbLX, gp->sThumbRX);
        std::swap(gp->sThumbLY, gp->sThumbRY);
    }
    if (s_xmap_ident) return;
    int down[XB_COUNT];
    for (int i = 0; i < XB_COUNT; i++) down[i] = s_xb_bit[i] ? (gp->wButtons & s_xb_bit[i]) != 0 : 0;
    down[XB_LT] = gp->bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
    down[XB_RT] = gp->bRightTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
    const BYTE lt = gp->bLeftTrigger, rt = gp->bRightTrigger;
    WORD b = gp->wButtons;
    for (int i = 0; i < XB_COUNT; i++) b &= ~s_xb_bit[i];
    BYTE olt = 0, ort = 0;
    for (int i = 0; i < XB_COUNT; i++) {
        if (!down[i]) continue;
        const int t = s_xmap[i];
        const BYTE analog = i == XB_LT ? lt : i == XB_RT ? rt : 255;   /* trigger to trigger keeps its travel */
        if (t == XB_LT) olt = std::max(olt, analog);
        else if (t == XB_RT) ort = std::max(ort, analog);
        else b |= s_xb_bit[t];
    }
    gp->wButtons = b; gp->bLeftTrigger = olt; gp->bRightTrigger = ort;
}

/* ======================================================================
 * Movies (cutscene skip) and level names (Discord) from the file hooks */
static volatile int s_movie_slot = -1;          /* >= 0 while a movie handle is open */
static volatile ULONGLONG s_movie_t0 = 0;
/* issue #6: every open movie handle is tracked, so a second open (or a probe handle closed
 * while the stream plays) no longer turns the skip off mid-movie. PORT_MOVIE_TRACK=0: the old
 * single slot (the newest open; its close ends the movie). */
static std::mutex s_mv_mu;
static std::set<int> s_mv_slots;
/* how the current movie is being skipped (logged when it closes): 0 = not skipped (natural end),
 * 1 = the game's own skip of a watched movie, 2 = the game's skip with its "watched" check
 * overridden (Skip unwatched movies, r2x_movie_seen) */
static volatile int s_skip_mech = 0;
static volatile ULONGLONG s_skip_fire_ms = 0;   /* the hold is pulsing Start / Cross (window thread) */
static const char* skip_mech_name(int m)
{
    return m == 2 ? "skipped: game skip, watched-check overridden (unwatched movie)"
         : m == 1 ? "skipped: game skip (already watched)"
         : m == -1 ? "not skipped: unwatched, Skip unwatched movies off" : "played to the end";
}
static int movie_track(void)
{
    static int t = -1;
    if (t < 0) { const char* e = getenv("PORT_MOVIE_TRACK"); t = (e && *e) ? atoi(e) != 0 : 1; }
    return t;
}
static std::mutex s_lvl_mu;
static std::string s_level;                /* "" = not known yet */
static volatile int s_level_gen = 0;
/* PORT_SHADER_RECORD: tags recorded pipelines with the level (VKR2Preload.cpp; no-op without the Vulkan renderer) */
extern "C" void port_shader_record_level(const char* level);
extern "C" void port_shader_record_level_default(const char*) {}
#pragma comment(linker, "/alternatename:port_shader_record_level=port_shader_record_level_default")
static void file_open_cb(int slot, const char* path)
{
    if (!path) return;
    std::string p(path);
    for (auto& c : p) { if (c == '\\') c = '/'; c = (char)tolower((unsigned char)c); }
    if (slot >= 0 && p.size() > 4 && p.compare(p.size() - 4, 4, ".bik") == 0) {
        if (p.find("c00_insom") == std::string::npos) {
            if (movie_track()) {
                std::lock_guard<std::mutex> g(s_mv_mu);
                if (s_mv_slots.empty()) { s_movie_t0 = GetTickCount64(); s_skip_mech = 0; }
                s_mv_slots.insert(slot);
                s_movie_slot = slot;
                LOG("movie open: %s (slot %d, %u open)", p.c_str(), slot, (unsigned)s_mv_slots.size());
            } else { s_movie_slot = slot; s_movie_t0 = GetTickCount64(); s_skip_mech = 0; }
        }
        return;
    }
    if (slot >= 0 && movie_track()) {
        /* the slot was reused for another file: its movie close was not seen */
        std::lock_guard<std::mutex> g(s_mv_mu);
        if (s_mv_slots.erase(slot)) s_movie_slot = s_mv_slots.empty() ? -1 : *s_mv_slots.begin();
    }
    const size_t k = p.find("/levels/");
    if (k == std::string::npos || p.find("level_uncached") == std::string::npos) return;
    const size_t e = p.find('/', k + 8);
    if (e == std::string::npos) return;
    std::string lv = p.substr(k + 8, e - (k + 8));
    std::lock_guard<std::mutex> g(s_lvl_mu);
    if (lv != s_level) { s_level = lv; s_level_gen++; LOG("level: %s", lv.c_str()); port_shader_record_level(lv.c_str()); }
    g_port_front_end = lv == "lobby";
}
/* A skip pulse (80 ms of Start) still running when the movie closes reached the first gameplay frames as a
 * Start press: the pause menu opened right after a skipped movie (Badlands s19_cp_titan_battle_2, func_001A956C
 * pause check at 0x001AACE4 -> state stack 8). On close: drop the pulse and hold Start released for 300 ms.
 * PORT_SKIP_END_CLEAR=0: old behaviour. */
static void skip_end_clear(void)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("PORT_SKIP_END_CLEAR"); on = (e && *e) ? atoi(e) != 0 : 1; }
    const ULONGLONG now = GetTickCount64();
    if (!on || !s_skip_fire_ms || now - s_skip_fire_ms > 2000) return;
    g_pad_inj_btn = 0; g_pad_inj_clear = 0x0008u /* START */;
    g_pad_inj_sticks = 0x80808080u; g_pad_inj_until = now + 300;
    s_skip_fire_ms = 0;
    LOG("movie skip: movie closed, Start held released for 300 ms (no pause press in play)");
}
static void file_close_cb(int slot)
{
    if (movie_track()) {
        std::lock_guard<std::mutex> g(s_mv_mu);
        if (s_mv_slots.erase(slot)) {
            s_movie_slot = s_mv_slots.empty() ? -1 : *s_mv_slots.begin();
            if (s_movie_slot < 0) { LOG("movie closed (%s)", skip_mech_name(s_skip_mech)); s_skip_mech = 0; skip_end_clear(); }
        }
    } else if (slot == s_movie_slot) { s_movie_slot = -1; LOG("movie closed (%s)", skip_mech_name(s_skip_mech)); s_skip_mech = 0; skip_end_clear(); }
}
/* The campaign difficulty: the int at 0x00DEF0F4 (BCES00226 1.00; .data, initial value 2). The menus' StartGame
 * (New Game, func_00271BB4) and LoadCheckpoint (Load Level, func_00272D04) store their difficulty row r as
 * r ? r + 1 : 0; Lua get_difficulty_level (func_0002C6D4) returns it, is_hard tests 3, is_superhuman 4.
 * Read only; anything else (1 is never written by the menus) gives null. */
static const char* r2_difficulty_name(uint32_t* raw)
{
    *raw = 0xFFFFFFFFu;
    if (!vm_base) return nullptr;
    *raw = _byteswap_ulong(*(const volatile uint32_t*)(vm_base + 0x00DEF0F4u));
    switch (*raw) {
    case 0: return "Casual";
    case 2: return "Normal";
    case 3: return "Hard";
    case 4: return "Superhuman";
    default: return nullptr;
    }
}
/* discord: the Rich Presence text (chapter title, " - <difficulty>" in campaign levels); else the folder name
 * (benchmark reports / bench_history.csv: no commas) */
static std::string level_pretty(bool discord = false)
{
    std::string lv; { std::lock_guard<std::mutex> g(s_lvl_mu); lv = s_level; }
    if (lv.empty()) return "Starting up";
    if (lv == "lobby" || lv == "frontend" || lv == "mainmenu") return "In the menus";
    const bool campaign = lv.find("_coop") == std::string::npos && lv.find("multiplayer") == std::string::npos;
    /* place names from the game's own chapter title cards (core_text_tags: "Orick, California\r\nMarch 16, 1953") */
    if (discord && (lv == "iceland" || lv == "iceland2")) lv = "Holar, Iceland";
    else if (discord && lv == "chicxulub") lv = "Chicxulub Crater, Mexico";
    else if (discord && lv == "twin falls") lv = "Twin Falls, Idaho";
    else if (discord && (lv == "chicago" || lv == "downtown_chicago")) lv = "Chicago, Illinois";
    else if (discord && lv == "bay area") lv = "San Francisco, California";
    else if (discord && lv == "bayou") lv = "Cocodrie, Louisiana";
    else if (discord && lv == "badlands") lv = "Bryce Canyon, Utah";
    else if (discord && (lv == "scotia" || lv == "scotia ship")) lv = "Orick, California";
    else {
        for (auto& c : lv) if (c == '_') c = ' ';
        bool up = true;
        for (auto& c : lv) { if (up && c >= 'a' && c <= 'z') c -= 32; up = c == ' '; }
    }
    uint32_t raw; const char* d = (discord && campaign) ? r2_difficulty_name(&raw) : nullptr;
    if (d) { lv += " - "; lv += d; }
    return lv;
}

/* ======================================================================
 * Discord Rich Presence over the local IPC pipe */
static volatile int s_discord_quit = 0;
static bool pipe_send(HANDLE h, uint32_t op, const std::string& json)
{
    std::string buf(8 + json.size(), 0);
    const uint32_t len = (uint32_t)json.size();
    memcpy(&buf[0], &op, 4); memcpy(&buf[4], &len, 4); memcpy(&buf[8], json.data(), json.size());
    DWORD w = 0;
    return WriteFile(h, buf.data(), (DWORD)buf.size(), &w, NULL) && w == buf.size();
}
static void pipe_drain(HANDLE h)
{
    DWORD avail = 0; char tmp[4096];
    while (PeekNamedPipe(h, NULL, 0, NULL, &avail, NULL) && avail) { DWORD r = 0; if (!ReadFile(h, tmp, std::min<DWORD>(avail, sizeof tmp), &r, NULL) || !r) break; }
}
static std::string json_esc(const std::string& s)
{
    std::string o; for (char c : s) { if (c == '"' || c == '\\') o += '\\'; if ((unsigned char)c >= 0x20) o += c; } return o;
}
static DWORD WINAPI discord_thread(LPVOID)
{
    std::string appid = envs("DISCORD_APPID", "");
    if (appid.empty()) {                         /* discord_appid.txt in the game folder (the launcher can't hold text) */
        std::vector<std::string> l;
        if (read_lines("discord_appid.txt", l))
            for (auto& s : l) { std::string t = ltrim(s); while (!t.empty() && (unsigned char)t.back() <= ' ') t.pop_back();
                                if (!t.empty() && isdigit((unsigned char)t[0])) { appid = t; break; } }
    }
    if (appid.empty()) { LOG("Discord: no application id (set " PCX_PREFIX "_DISCORD_APPID or discord_appid.txt); Rich Presence off"); return 0; }
    const long long start = (long long)time(NULL);
    HANDLE h = INVALID_HANDLE_VALUE; int sent_gen = -1; ULONGLONG retry = 0, next_send = 0; int nonce = 0;
    int logged_gen = -1; uint32_t logged_raw = 0xFFFFFFFEu; std::string sent_text;
    while (!s_discord_quit) {
        const ULONGLONG now = GetTickCount64();
        {   /* once per level (or difficulty) change, connected or not */
            uint32_t raw; const char* d = r2_difficulty_name(&raw);
            const int gen = s_level_gen;
            if (gen != logged_gen || raw != logged_raw) {
                logged_gen = gen; logged_raw = raw;
                fprintf(stderr, "[discord] difficulty %d (%s) -> \"%s\"\n", (int)raw, d ? d : "not shown",
                        level_pretty(true).c_str());
                fflush(stderr);
            }
        }
        if (h == INVALID_HANDLE_VALUE) {
            if (now < retry) { Sleep(500); continue; }
            retry = now + 60000;
            for (int i = 0; i < 10 && h == INVALID_HANDLE_VALUE; i++) {
                char name[64]; snprintf(name, sizeof name, "\\\\.\\pipe\\discord-ipc-%d", i);
                h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
            }
            if (h == INVALID_HANDLE_VALUE) continue;   /* Discord not running: try again in a minute */
            if (!pipe_send(h, 0, "{\"v\":1,\"client_id\":\"" + json_esc(appid) + "\"}")) { CloseHandle(h); h = INVALID_HANDLE_VALUE; continue; }
            LOG("Discord: connected");
            sent_gen = -1;
        }
        pipe_drain(h);
        const std::string text = level_pretty(true);
        if (sent_gen != s_level_gen || text != sent_text || now >= next_send) {
            sent_gen = s_level_gen; sent_text = text; next_send = now + 15000 * 4;
            char js[1024];
            snprintf(js, sizeof js,
                "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":%lu,\"activity\":{\"details\":\"%s\",\"state\":\"%s\","
                "\"timestamps\":{\"start\":%lld},\"assets\":{\"large_image\":\"logo\",\"large_text\":\"%s\"}}},\"nonce\":\"%d\"}",
                GetCurrentProcessId(), PCX_GAME_NAME, json_esc(text).c_str(), start, PCX_GAME_NAME, ++nonce);
            if (!pipe_send(h, 1, js)) { CloseHandle(h); h = INVALID_HANDLE_VALUE; retry = now + 60000; continue; }
        }
        Sleep(1000);
    }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return 0;
}

/* ======================================================================
 * Benchmark: inputs on a timeline, then frame times for N seconds */
struct BenchStep { double at; uint32_t btn; };
static std::vector<BenchStep> s_bench_steps;
static int s_bench = 0, s_bench_step = 0, s_bench_state = 0;   /* 0 script, 1 measuring, 2 done, 3 screenshots after the measurement, 4 waiting for the last PNG */
static double s_bench_t0 = 0, s_bench_m0 = 0, s_bench_secs = 60, s_bench_settle = 10;
static int s_fb = 0;                     /* see init_once: developer fast boot */
static volatile double s_fb_play = 0;    /* when "[fastboot] gameplay" was printed (now_s) */
static double s_last_frame = 0;
static uint32_t btn_named(const std::string& n)
{
    static const struct { const char* n; uint32_t b; } t[] = { {"SELECT",1},{"L3",2},{"R3",4},{"START",8},{"UP",0x10},{"RIGHT",0x20},
        {"DOWN",0x40},{"LEFT",0x80},{"L2",0x100},{"R2",0x200},{"L1",0x400},{"R1",0x800},{"TRIANGLE",0x1000},{"CIRCLE",0x2000},
        {"CROSS",0x4000},{"SQUARE",0x8000} };
    for (auto& e : t) if (!_stricmp(n.c_str(), e.n)) return e.b;
    return 0;
}
/* "wait:BUTTON,wait:BUTTON,...,wait" -- seconds after the previous step; the
 * last plain number is the settle time before measuring. Default: the
 * scratch\heliboot.ps1 route (notice, title, main menu, Campaign, Load Level,
 * first level, Normal), timed from process start. */
static void bench_parse(void)
{
    std::string sc = envs("BENCH_SCRIPT", "95:CROSS,6:START,10:START,20:START,6:CROSS,4:DOWN,2:DOWN,2:CROSS,4:CROSS,4:CROSS,60");
    double t = 0; size_t i = 0;
    while (i < sc.size()) {
        size_t e = sc.find(',', i); if (e == std::string::npos) e = sc.size();
        std::string tok = sc.substr(i, e - i); i = e + 1;
        const size_t c = tok.find(':');
        t += atof(tok.c_str());
        s_bench_steps.push_back({ t, c == std::string::npos ? 0u : btn_named(tok.substr(c + 1)) });
    }
}
/* Frame-time capture, shared by the scripted benchmark (R2_BENCH=1) and the hotkey capture (F11,
 * R2_BENCH_KEY): the game thread (r2x_frame_tick) appends to a preallocated buffer, the UI thread
 * starts / stops it and writes the report. */
#define BENCH_CAP_MAX 400000u                    /* ~28 min at 240 fps */
static float* s_cap_buf = NULL;
static volatile LONG s_cap_n = 0, s_cap_on = 0;
static double s_cap_t0 = 0;
static int s_cap_kind = 0;                       /* 1 scripted benchmark, 2 hotkey capture */
static int s_cap_key = 0x7A;                     /* VK_F11; 0 = off */
static int cap_start(int kind)
{
    if (!s_cap_buf) s_cap_buf = (float*)malloc(BENCH_CAP_MAX * sizeof(float));
    if (!s_cap_buf) return 0;
    s_cap_kind = kind; s_cap_t0 = now_s();
    InterlockedExchange(&s_cap_n, 0);
    InterlockedExchange(&s_cap_on, 1);
    return 1;
}
/* logs\bench\<P>_bench_<date>.txt (summary, read by the launcher), .csv (every frame) and a row in bench_history.csv */
/* Remaster (item 19): a scripted run also writes a run folder logs\bench\<P>_bench_<date>\ with frames.csv,
 * summary.txt and, only if BENCH_SHOTS lists times (off by default), shot_<s>s.png taken that many seconds after the
 * measurement ends (outside the measured frames, so the capture never touches the lows),
 * which tools\bench_compare.ps1 compares between two builds. Only in a scripted benchmark (BENCH=1). */
static std::string s_bench_dir;
static std::vector<double> s_bench_shots;
static size_t s_bench_shot_i = 0;
static double s_bench_m1 = 0;          /* end of the measurement: the screenshots are timed from here */
extern "C" void port_bench_shot(const wchar_t* path);   /* the screenshot code: this frame to that PNG */
extern "C" int port_bench_shot_pending(void);           /* PNGs requested and not yet written */
static double s_bench_qt = 0;          /* when the benchmark started waiting for the last PNG */
static void bench_run_begin(void)
{
    SYSTEMTIME t; GetLocalTime(&t);
    char d[MAX_PATH]; snprintf(d, sizeof d, "logs\\bench\\%s_bench_%04u%02u%02u_%02u%02u%02u", PCX_PREFIX,
                               t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    CreateDirectoryA("logs", NULL); CreateDirectoryA("logs\\bench", NULL);
    s_bench_dir = CreateDirectoryA(d, NULL) || GetLastError() == ERROR_ALREADY_EXISTS ? d : "";
    s_bench_shots.clear(); s_bench_shot_i = 0;
    const std::string v = envs("BENCH_SHOTS", "");
    if (!v.empty() && _stricmp(v.c_str(), "off") != 0 && v != "0")
        for (size_t i = 0; i < v.size();) {
            size_t c = v.find(',', i); if (c == std::string::npos) c = v.size();
            const double at = atof(v.substr(i, c - i).c_str());
            if (at > 0 && at <= 120) s_bench_shots.push_back(at);
            i = c + 1;
        }
    std::sort(s_bench_shots.begin(), s_bench_shots.end());
    LOG("benchmark: run folder %s, %zu screenshots", s_bench_dir.c_str(), s_bench_shots.size());
}
static void bench_shot_tick(void)
{
    if (s_bench_dir.empty() || s_bench_shot_i >= s_bench_shots.size() || now_s() - s_bench_m1 < s_bench_shots[s_bench_shot_i]) return;
    const double at = s_bench_shots[s_bench_shot_i++];
    wchar_t cwd[MAX_PATH], p[MAX_PATH];
    GetCurrentDirectoryW(MAX_PATH, cwd);
    swprintf_s(p, L"%s\\%hs\\shot_%.0fs.png", cwd, s_bench_dir.c_str(), at);
    port_bench_shot(p);
}
static std::string bench_report(const float* ft, unsigned n, double secs, int kind)
{
    double us_draw = 0, dpf = 0, fr = 0;
    if (kind == 1) r2rsx_prof_sample(&fr, &dpf, &us_draw);
    std::vector<float> scratch(n ? n : 1);
    double warm = kind == 1 ? std::max(0.0, atof(envs("BENCH_WARMUP", "0").c_str())) : 0, warm_ms = 0;
    unsigned skip = 0;
    while (warm > 0 && skip < n && warm_ms + ft[skip] <= warm * 1000.0) warm_ms += ft[skip++];
    if (n - skip < 10) { skip = 0; warm_ms = 0; warm = 0; }   /* too short: keep every frame */
    PcxBenchStats st; pcx_bench_stats(ft + skip, n - skip, secs - warm_ms / 1000.0, scratch.data(), &st);
    CreateDirectoryA("logs", NULL); CreateDirectoryA("logs\\bench", NULL);
    SYSTEMTIME t; GetLocalTime(&t);
    char base[MAX_PATH]; snprintf(base, sizeof base, "logs\\bench\\%s_bench_%04u%02u%02u_%02u%02u%02u", PCX_PREFIX,
                                  t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    const std::string txt = std::string(base) + ".txt", csv = std::string(base) + ".csv";
    if (FILE* f = fopen(txt.c_str(), "w")) {
        fprintf(f, "%s built-in benchmark\n", PCX_GAME_NAME);
        fprintf(f, "mode             %s\n", kind == 1 ? "scripted" : "hotkey capture");
        fprintf(f, "level            %s\n", level_pretty().c_str());
        fprintf(f, "seconds          %.1f\n", st.secs);
        fprintf(f, "frames           %u\n", st.frames);
        if (kind == 1) fprintf(f, "warm-up s        %.1f (%u frames not counted; BENCH_WARMUP)\n", warm_ms / 1000.0, skip);
        fprintf(f, "avg fps          %.2f\n", st.avg_fps);
        fprintf(f, "1%% low fps       %.2f\n", st.low1_fps);
        fprintf(f, "0.1%% low fps     %.2f\n", st.low01_fps);
        fprintf(f, "stutters         %u\n", st.stutters);
        fprintf(f, "lows             average of the slowest 1%% / 0.1%% frame times (CapFrameX style)\n");
        fprintf(f, "stutter rule     frame > 2x the average of the previous 30 and >= 4 ms over it\n");
        fprintf(f, "median ms        %.3f\n", st.median_ms);
        fprintf(f, "p99 ms           %.3f\n", st.p99_ms);
        fprintf(f, "max ms           %.3f\n", st.max_ms);
        if (kind == 1) {
            fprintf(f, "draws/frame      %.1f\n", dpf);
            fprintf(f, "us/draw          %.3f\n", us_draw);
        }
        fprintf(f, "frame cap        %s\n", getenv(PCX_PREFIX "_FPS") ? getenv(PCX_PREFIX "_FPS") : "default");
        fprintf(f, "frame times      %s\n", csv.c_str());
        fclose(f);
    }
    if (FILE* f = fopen(csv.c_str(), "w")) {
        fprintf(f, "frame,t_ms,frame_ms\n");
        double at = 0;
        for (unsigned i = 0; i < n; i++) { at += ft[i]; fprintf(f, "%u,%.3f,%.3f\n", i, at, ft[i]); }
        fclose(f);
    }
    if (kind == 1 && !s_bench_dir.empty()) {
        CopyFileA(csv.c_str(), (s_bench_dir + "\\frames.csv").c_str(), FALSE);
        CopyFileA(txt.c_str(), (s_bench_dir + "\\summary.txt").c_str(), FALSE);
    }
    const bool hdr = GetFileAttributesA("logs\\bench\\bench_history.csv") == INVALID_FILE_ATTRIBUTES;
    if (FILE* h = fopen("logs\\bench\\bench_history.csv", "a")) {
        if (hdr) fprintf(h, "date,game,level,seconds,frames,avg_fps,low1_fps,low01_fps,draws_per_frame,us_per_draw\n");
        fprintf(h, "%04u-%02u-%02u %02u:%02u:%02u,%s,%s,%.1f,%u,%.2f,%.2f,%.2f,%.1f,%.3f\n", t.wYear, t.wMonth, t.wDay, t.wHour,
                t.wMinute, t.wSecond, PCX_PREFIX, level_pretty().c_str(), st.secs, st.frames, st.avg_fps, st.low1_fps, st.low01_fps, dpf, us_draw);
        fclose(h);
    }
    LOG("benchmark (%s): avg %.2f fps, 1%% low %.2f, 0.1%% low %.2f, %u stutters, %.3f us/draw -> %s",
        kind == 1 ? "scripted" : "hotkey", st.avg_fps, st.low1_fps, st.low01_fps, st.stutters, us_draw, txt.c_str());
    char s[200]; snprintf(s, sizeof s, "%.1f fps avg, %.1f 1%% low, %.1f 0.1%% low, %u stutters (%u frames, %.0f s)",
                          st.avg_fps, st.low1_fps, st.low01_fps, st.stutters, st.frames, st.secs);
    return s;
}
static std::string cap_stop_report(void)
{
    InterlockedExchange(&s_cap_on, 0);
    const unsigned n = (unsigned)InterlockedCompareExchange(&s_cap_n, 0, 0);
    return bench_report(s_cap_buf, n, now_s() - s_cap_t0, s_cap_kind);
}
static void bench_tick(HWND game)
{
    if (!s_bench || s_bench_state == 2) return;
    if (s_bench_state == 3) {                /* screenshots after the measurement, then done */
        bench_shot_tick();
        if (s_bench_shot_i >= s_bench_shots.size() || now_s() - s_bench_m1 > 125) { s_bench_state = 4; s_bench_qt = now_s(); }
        return;
    }
    if (s_bench_state == 4) {                /* the PNGs are written on another thread: close only once they are on disk (3 s at most) */
        if (port_bench_shot_pending() > 0 && now_s() - s_bench_qt < 3) return;
        s_bench_state = 2;
        if (envi("BENCH_QUIT", 1) && game) PostMessageA(game, WM_CLOSE, 0, 0);
        return;
    }
    const double t = now_s() - s_bench_t0;
    if (s_bench_state == 0 && s_fb) {        /* fast boot reaches the level itself: measure BENCH_SETTLE s after gameplay starts */
        if (s_fb_play <= 0 || now_s() - s_fb_play < s_bench_settle) return;
        s_bench_step = (int)s_bench_steps.size();
    }
    if (s_bench_state == 0) {
        while (s_bench_step < (int)s_bench_steps.size() && t >= s_bench_steps[s_bench_step].at) {
            const BenchStep& st = s_bench_steps[s_bench_step++];
            if (st.btn) { g_pad_inj_sticks = 0x80808080u; g_pad_inj_clear = 0; g_pad_inj_btn = st.btn; g_pad_inj_until = GetTickCount64() + 150; }
            LOG("benchmark: step %d at %.0f s", s_bench_step, t);
        }
        if (s_bench_step >= (int)s_bench_steps.size()) {
            if (s_cap_on) cap_stop_report();     /* a hotkey capture still running is saved first */
            s_bench_state = 1; s_bench_m0 = now_s(); cap_start(1); bench_run_begin();
            /* <prefix>_BENCH_PROF=1: also time the renderer (us/draw column). Off by default: its ~40 clock reads per draw
               cost ~19% of the RSX thread, so RSX-bound spots measured slower than they play. */
            if (envi("BENCH_PROF", 0)) r2rsx_prof_enable(1);
            r2rsx_prof_sample(NULL, NULL, NULL);
            LOG("benchmark: measuring for %.0f s", s_bench_secs);
        }
    } else if (now_s() - s_bench_m0 >= s_bench_secs) {
        s_bench_state = s_bench_dir.empty() || s_bench_shots.empty() ? 2 : 3;
        s_bench_m1 = now_s();
        cap_stop_report();
        r2rsx_prof_enable(0);
        if (s_bench_state == 2 && envi("BENCH_QUIT", 1) && game) PostMessageA(game, WM_CLOSE, 0, 0);
    }
}
/* the capture hotkey: press to start, press again to stop and save (also stops when the buffer is full) */
static void bench_key_tick(int focused, int other_prompt)
{
    static int was = 0;
    const int d = s_cap_key && focused && (GetAsyncKeyState(s_cap_key) & 0x8000) != 0;
    char key[8]; snprintf(key, sizeof key, "F%d", s_cap_key - 0x6F);
    if (d && !was && s_bench_state != 1 && !other_prompt) {
        if (!s_cap_on) {
            if (cap_start(2)) {
                char m[96]; snprintf(m, sizeof m, "Recording frame times. Press %s again to stop.", key);
                r2pf_hint("Benchmark", m, 3000); LOG("benchmark: hotkey capture started");
            }
        } else r2pf_hint("Benchmark saved (logs\\bench)", cap_stop_report().c_str(), 8000);
    } else if (s_cap_on && s_cap_kind == 2 && (unsigned)s_cap_n >= BENCH_CAP_MAX)
        r2pf_hint("Benchmark saved (buffer full)", cap_stop_report().c_str(), 8000);
    was = d;
}
/* stubs.cpp r2_frame_period: once per game frame */
extern "C" void r2x_frame_tick(void)
{
    const double t = now_s();
    if (s_cap_on && s_last_frame > 0) {
        const LONG i = s_cap_n;
        if ((unsigned)i < BENCH_CAP_MAX) { s_cap_buf[i] = (float)((t - s_last_frame) * 1000.0); InterlockedExchange(&s_cap_n, i + 1); }
    }
    s_last_frame = t;
    {   /* R2_REFLEX_SLEEP_AUTO (VKR2PcExtras.cpp): this thread's guest waits (usleep polls, lwmutex, lwcond) last frame */
        static unsigned long long s_prev_qpc;
        static int s_have_prev;
        ps3_waitstat* ws = ps3_waitstat_self();
        if (ws) {
            const unsigned long long q = ws->short_qpc + ws->long_qpc + ws->lwm_block_qpc + ws->lwc_wait_qpc;
            const long long f = ps3_qpc_freq();
            if (s_have_prev && f > 0) {
                const unsigned long long us = (q - s_prev_qpc) * 1000000ull / (unsigned long long)f;
                g_r2_frame_guest_wait_us = us > 1000000ull ? 1000000 : (int)us;
            }
            s_prev_qpc = q; s_have_prev = 1;
        }
    }
    r2pc_reflex_sleep();                         /* NVIDIA Reflex: no-op unless R2_REFLEX is on and the driver has it */
    if (rsx_d3d12_engine_latency_frame() && g_pad_input_hook != rsx_d3d12_engine_latency_input)
        g_pad_input_hook = rsx_d3d12_engine_latency_input;   /* Direct3D 12: Reflex / Anti-Lag 2 */
    if (g_r2fg_active > 0) s_fg_idle = 0; else if (s_fg_idle < (1 << 30)) s_fg_idle++;
    static int n = 0;
    if ((++n & 15) == 0) { fx_blur_update(); fx_apply(); }
}

/* ======================================================================
 * The extras menu */
struct XChoice { std::wstring label; std::string value; };
struct XOpt {
    const wchar_t* title; const wchar_t* help; const char* ini; const char* env; int restart;
    std::vector<XChoice> ch; int sel, run;
    void (*live)(const std::string& v);
};
static std::vector<XOpt> s_opts;
static int s_photo_on = 0;
static int s_crosshair = 0;             /* 0 off, 1 dot, 2 cross */
static int s_disc_pause_on = 1, s_cut_skip = 1, s_cut_skip_all = 1, s_photo_allowed = 1;
static void live_fx_blur(const std::string& v) { s_blur_mode = v.empty() ? 0 : v == "0" ? 2 : 1; fx_blur_update(); fx_apply(); }
static void live_fx_shake(const std::string& v) { fx_set("FX_CAMERA_SHAKE", v != "0"); }
static void live_fx_lbox(const std::string& v) { fx_set("FX_LETTERBOX", v != "0"); }
static void live_cvd(const std::string& v) { g_pc_cvd_mode = atoi(v.c_str()); }
static int crosshair_parse(const std::string& v) { return v == "dot" || v == "1" ? 1 : v == "cross" || v == "2" ? 2 : 0; }
static void live_xhair(const std::string& v) { s_crosshair = crosshair_parse(v); }
static unsigned s_xh_rgb = 0xF0F0F0; static int s_xh_scale = 100;
static void live_xhcolor(const std::string& v) { s_xh_rgb = pcx_xhair_rgb(v.c_str()); }
static void live_xhsize(const std::string& v) { s_xh_scale = pcx_xhair_scale(v.c_str()); }
static void live_benchkey(const std::string& v) { s_cap_key = pcx_bench_key(v.c_str()); }
static void live_dpause(const std::string& v) { s_disc_pause_on = v != "0"; }
static void live_cut(const std::string& v) { s_cut_skip = v != "0"; }
static void live_cut_all(const std::string& v) { s_cut_skip_all = v != "0"; }
static int skip_hint_auto(void) { return s_cut_skip && s_cut_skip_all; }
extern "C" void cellpad_set_pad_opt(const char* key, const char* v);   /* cellPad.c (SDL3 backend) */
static void live_gyro(const std::string& v) { cellpad_set_pad_opt("gyro", v.c_str()); }
static void live_gyrosens(const std::string& v) { cellpad_set_pad_opt("gyrosens", v.c_str()); }
static void live_gyroinvy(const std::string& v) { cellpad_set_pad_opt("gyroinvy", v.c_str()); }
static void live_gyrospace(const std::string& v) { cellpad_set_pad_opt("gyrospace", v.c_str()); }
static void live_lightbar(const std::string& v) { cellpad_set_pad_opt("lightbar", v.c_str()); }
static void live_nswap(const std::string& v) { cellpad_set_pad_opt("nswap", v.c_str()); }
/* PC extras (ps3emu/port_pc_extras.h): the cellPad.c keys are the environment variable names */
static void live_rumble(const std::string& v) { cellpad_set_pad_opt("PAD_RUMBLE", v.c_str()); }
static void live_padbg(const std::string& v) { cellpad_set_pad_opt("PAD_BACKGROUND_INPUT", v.c_str()); }
static void live_outerdz(const std::string& v) { cellpad_set_pad_opt("PAD_OUTER_DEADZONE", v.c_str()); }
static void live_antidz(const std::string& v) { cellpad_set_pad_opt("PAD_ANTI_DEADZONE", v.c_str()); }
static void live_trigdz(const std::string& v) { cellpad_set_pad_opt("PAD_TRIGGER_DEADZONE", v.c_str()); }
static void live_turnboost(const std::string& v) { cellpad_set_pad_opt("PAD_TURN_BOOST", v.c_str()); }
static void live_modernaim(const std::string& v) { cellpad_set_pad_opt("PORT_PAD_MODERN_AIM", v.c_str()); }
static void live_moderncurve(const std::string& v) { cellpad_set_pad_opt("PORT_PAD_MODERN_CURVE", v.c_str()); }
static void live_moderndz(const std::string& v) { cellpad_set_pad_opt("PORT_PAD_MODERN_DZ", v.c_str()); }
static void live_crouch(const std::string& v) { cellpad_set_pad_opt("PAD_CROUCH_MODE", v.c_str()); }
static void live_sprint(const std::string& v) { cellpad_set_pad_opt("PAD_SPRINT_MODE", v.c_str()); }
extern "C" void r2_aim_assist_set(const char* v);   /* stubs.cpp */
extern "C" void r2_aim_assist_init(void);
static void live_aimassist(const std::string& v) { r2_aim_assist_set(v.c_str()); }
extern "C" void cellaudio_set_pc_mix(int volume_pct, int mono);        /* cellAudio.c */
static void live_volume(const std::string& v) { cellaudio_set_pc_mix(v.empty() ? 100 : pcx_parse_pct(v.c_str(), 100, 0, 100), -1); }
static void live_mono(const std::string& v) { cellaudio_set_pc_mix(-1, v == "1"); }
static void live_uiscale(const std::string& v) { posd_ui_scale_set(v.c_str()); }
extern "C" void r2pf_overlay_graph_set(int on);                        /* r2_pcfeat.cpp */
static void live_ovgraph(const std::string& v) { r2pf_overlay_graph_set(v != "0"); }
/* cheats (r2_cheats.cpp): 0 God mode, 1 Infinite ammo, 2 Infinite grenades */
static int s_cheat_keys = 0;
static void cheat_row(int which, const std::string& v)
{
    const int on = r2_cheat_set(which, v == "1");
    if (on < 0 && v == "1") r2pf_hint("Cheat", on == -2 ? "Cheats are off while online (PORT_ONLINE)" : "Cheats are off in a benchmark run", 2500);
}
static void live_cheat_god(const std::string& v) { cheat_row(0, v); }
static void live_cheat_ammo(const std::string& v) { cheat_row(1, v); }
static void live_cheat_gren(const std::string& v) { cheat_row(2, v); }
static void live_cheat_keys(const std::string& v) { s_cheat_keys = v == "1"; }
extern "C" int r2_unlock_set(int on);   /* r2_cheats.cpp: PORT_CHEAT_UNLOCK; new state, -1 bench / -2 online */
static void live_cheat_unlock(const std::string& v)
{
    const int on = r2_unlock_set(v == "1");
    if (on < 0 && v == "1") r2pf_hint("Unlock all extras", on == -2 ? "Off while online (PORT_ONLINE)" : "Off in a benchmark run", 2500);
}
static void opt_add(const wchar_t* title, const wchar_t* help, const char* ini, const char* env, int restart,
                    std::vector<XChoice> ch, const char* def, void (*live)(const std::string&))
{
    XOpt o{ title, help, ini, env, restart, std::move(ch), 0, 0, live };
    const char* e = getenv(env); std::string cur = (e && *e) ? e : def;
    o.run = 0;
    for (size_t k = 0; k < o.ch.size(); k++) if (!_stricmp(o.ch[k].value.c_str(), cur.c_str())) o.run = (int)k;
    o.sel = o.run;
    s_opts.push_back(std::move(o));
}
#define ENVN(x) PCX_PREFIX "_" x
/* PC remaster rows (launcher keys / envs; '' = Off = the PS3 look). "Original PS3 look" turns all of them off,
 * also the ones on other branches that have no row here yet (motion blur, HD textures). */
extern "C" void cellaudio_set_full_range(int on);                       /* cellAudio.c */
static void live_fullrange(const std::string& v) { cellaudio_set_full_range(v == "1"); }
static void live_sixaxis(const std::string& v) { cellpad_set_pad_opt("PAD_SIXAXIS", v.c_str()); }
static void live_adtrig(const std::string& v) { cellpad_set_pad_opt("PAD_ADAPTIVE_TRIGGERS", v.c_str()); }
extern "C" void r2_weapon_keys_set(int on);   /* r2_weaponkeys.cpp */
static void live_wkeys(const std::string& v) { r2_weapon_keys_set(!v.empty() && v != "0"); }
static const struct { const char* ini; const char* env; } s_remaster_keys[] = {
    { "wkeys", "PORT_WEAPON_KEYS" },
    { "lut", ENVN("LUT") }, { "lutmix", ENVN("LUT_MIX") }, { "spatial", "PORT_SPATIAL_AUDIO" },
    { "fullrange", "PORT_AUDIO_FULL_RANGE" }, { "sixaxis", "PAD_SIXAXIS" }, { "adtrig", "PAD_ADAPTIVE_TRIGGERS" },
    { "mblur", "PORT_MBLUR" },
    { "texhd", "RSX_TEXTURES_HD" }, { "decals", "R2_DECALS" },
};
static void live_ps3look(const std::string& v)
{
    if (v != "1") return;
    int n = 0;
    for (auto& o : s_opts) {
        if (!strcmp(o.ini, "ps3look")) { o.sel = 0; ini_set(o.ini, ""); bat_set(o.env, ""); continue; }
        for (const auto& k : s_remaster_keys) {
            if (strcmp(o.ini, k.ini)) continue;
            for (size_t j = 0; j < o.ch.size(); j++)
                if (o.ch[j].value.empty() && (int)j != o.sel) { o.sel = (int)j; ini_set(o.ini, ""); bat_set(o.env, ""); if (o.live) o.live(""); n++; }
        }
    }
    for (const auto& k : s_remaster_keys) {   /* the rest (no row in this menu): settings only, next start */
        bool row = false;
        for (auto& o : s_opts) if (!strcmp(o.ini, k.ini)) row = true;
        if (!row) { ini_set(k.ini, ""); bat_set(k.env, ""); }
    }
    LOG("Original PS3 look: remaster options off (%d changed in the menu; colour grading / 3D audio / motion blur / HD textures at the next start)", n);
}
static void opts_init(void)
{
    if (!s_opts.empty()) return;
    /* values match launcher_extra.inc exactly ("" = default: no settings.bat line), or the launcher drops them */
    const std::vector<XChoice> onoff = { {L"On", ""}, {L"Off", "0"} };
    opt_add(L"Screen blur", L"The game's motion / damage blur effects (Lua screen_blur, node_blur). Auto: off while frame generation runs.",
            "fx_blur", ENVN("FX_SCREEN_BLUR"), 0, { {L"Auto", ""}, {L"On", "1"}, {L"Off", "0"} }, "", live_fx_blur);
    opt_add(L"Camera shake", L"Explosion and impact camera shake.", "fx_shake", ENVN("FX_CAMERA_SHAKE"), 0, onoff, "", live_fx_shake);
    opt_add(L"Cinematic black bars", L"Letterbox bars in in-engine cutscenes.", "fx_letterbox", ENVN("FX_LETTERBOX"), 0, onoff, "", live_fx_lbox);
    opt_add(L"Colour-blind filter", L"Daltonization filter on the final image.", "colorblind", ENVN("COLORBLIND"), 0,
            { {L"Off", ""}, {L"Protanopia (red)", "1"}, {L"Deuteranopia (green)", "2"}, {L"Tritanopia (blue)", "3"} }, "", live_cvd);
    /* PC remaster (same keys / values as the launcher rows; Off = the PS3 look) */
    opt_add(L"Original PS3 look", L"Turns every PC remaster option off at once (colour grading, 3D audio, full range, Sixaxis, "
            L"adaptive triggers, number keys for weapons, motion blur, HD textures). Choose Apply.", "ps3look", "PORT_PS3LOOK", 0,
            { {L"\u2014", ""}, {L"Apply", "1"} }, "", live_ps3look);
    opt_add(L"Colour grading (LUT)", L"Remaster: grade the picture with a .cube LUT from the luts folder. Takes effect on restart.",
            "lut", ENVN("LUT"), 1, { {L"Off (PS3 look)", ""}, {L"Original (identity)", "original"}, {L"Custom (luts\\custom.cube)", "custom"} }, "", NULL);
    opt_add(L"Colour grading strength", L"Remaster: how much of the LUT is used. Takes effect on restart.", "lutmix", ENVN("LUT_MIX"), 1,
            { {L"100%", ""}, {L"75%", "75"}, {L"50%", "50"}, {L"25%", "25"} }, "", NULL);
    opt_add(L"Headphone 3D audio", L"Remaster: the 7.1 mix through Windows Spatial Sound (Windows Sonic / Dolby Atmos / DTS). Takes effect on restart.",
            "spatial", "PORT_SPATIAL_AUDIO", 1, { {L"Off", ""}, {L"On", "1"} }, "", NULL);
    opt_add(L"Full dynamic range", L"Remaster: 6 dB of headroom before the port's limiter, so loud scenes keep their punch (quieter overall).",
            "fullrange", "PORT_AUDIO_FULL_RANGE", 0, { {L"Off", ""}, {L"On", "1"} }, "", live_fullrange);
    opt_add(L"Sixaxis motion", L"Remaster: the controller's motion sensors drive the game's tilt / shake prompts (SDL3 controller support).",
            "sixaxis", "PAD_SIXAXIS", 0, { {L"Off", ""}, {L"On", "1"} }, "", live_sixaxis);
    opt_add(L"DualSense adaptive triggers", L"Remaster: R2 resistance wall, L2 light resistance during play (DualSense, SDL3 controller support).",
            "adtrig", "PAD_ADAPTIVE_TRIGGERS", 0, { {L"Off", ""}, {L"On", "1"} }, "", live_adtrig);
    opt_add(L"Number keys pick weapons", L"Remaster: keyboard 1 picks the first weapon slot, 2 the second (what controls.txt puts on 1 / 2 is not used then).",
            "wkeys", "PORT_WEAPON_KEYS", 0, { {L"Off", ""}, {L"On", "1"} }, "", live_wkeys);
    /* same key, values and env as launcher.cpp "gamma"; title / help as R1's row (R2/R3 apply it at the next start) */
    opt_add(L"Brightness", L"Picture gamma on top of the game's own brightness option (SDR; in HDR use HDR paper white). Takes effect on restart.",
            "gamma", "PS3_DISPLAY_GAMMA", 1,
            { {L"Game default", ""}, {L"Brighter", "0.9"}, {L"Brightest", "0.8"}, {L"Darker", "1.1"}, {L"Darkest", "1.2"} }, "", NULL);
    /* same keys, values and env as the launcher's "ssao" / "aoquality" rows; the renderer reads them at start-up */
    opt_add(L"Ambient occlusion", L"Game: as the game (no AO of its own). Port SSAO: the port's extra AO. CACAO: AMD FidelityFX CACAO. Takes effect on restart.",
            "ssao", ENVN("AO_MODE"), 1,
            { {L"Game", ""}, {L"Port SSAO", "1"}, {L"CACAO", "cacao"}, {L"Off", "off"} }, "", NULL);
    opt_add(L"AO quality", L"CACAO quality: Low (3 samples), Medium (5) or High (12). Takes effect on restart.",
            "aoquality", ENVN("AO_QUALITY"), 1, { {L"Medium", ""}, {L"Low", "low"}, {L"High", "high"} }, "", NULL);
    opt_add(L"Crosshair", L"A small extra marker at the screen centre while on foot.", "crosshair", ENVN("CROSSHAIR"), 0,
            { {L"Off", ""}, {L"Dot", "dot"}, {L"Cross", "cross"} }, "", live_xhair);
    opt_add(L"Crosshair colour", L"Colour of the extra crosshair (high-contrast choices; a dark outline is always drawn).", "xhair_color", ENVN("CROSSHAIR_COLOR"), 0,
            { {L"White", ""}, {L"Green", "green"}, {L"Yellow", "yellow"}, {L"Cyan", "cyan"}, {L"Red", "red"}, {L"Pink", "pink"}, {L"Orange", "orange"} }, "", live_xhcolor);
    opt_add(L"Crosshair size", L"Size of the extra crosshair.", "xhair_size", ENVN("CROSSHAIR_SIZE"), 0,
            { {L"Small", ""}, {L"Medium", "medium"}, {L"Large", "large"}, {L"Huge", "huge"} }, "", live_xhsize);
    opt_add(L"Hold to skip movies", L"Hold Space / Enter / A / Menu for 1 s to skip a pre-rendered movie.", "cutscene_skip",
            ENVN("CUTSCENE_SKIP"), 0, onoff, "", live_cut);
    opt_add(L"Skip unwatched movies", L"The hold also skips movies you have not seen yet (the game only allows watched ones). "
            L"Needs Hold to skip movies.", "cutscene_skip_all", ENVN("CUTSCENE_SKIP_ALL"), 0, onoff, "", live_cut_all);
    opt_add(L"Skip intro logos", L"Skips the start-up logo movies.", "skipintro", ENVN("SKIP_INTRO"), 1, onoff, "", NULL);
    opt_add(L"Pause on controller loss", L"Pauses when the controller in use disconnects.", "pad_disconnect_pause",
            ENVN("PAD_DISCONNECT_PAUSE"), 0, onoff, "", live_dpause);
    opt_add(L"HDR output", L"Experimental. Needs Windows HDR on (SDR otherwise). Auto: HDR10 only when Windows HDR is on.",
            "hdr", ENVN("HDR"), 1,
            { {L"Off", ""}, {L"Auto", "auto"}, {L"On (HDR10)", "1"}, {L"On (scRGB)", "scrgb"} }, "", NULL);
    opt_add(L"HDR paper white", L"Brightness of SDR white / the HUD in nits. Only highlights go above it.", "hdr_paper",
            ENVN("HDR_PAPER"), 1,
            { {L"203 nits", ""}, {L"100 nits", "100"}, {L"160 nits", "160"}, {L"250 nits", "250"}, {L"300 nits", "300"},
              {L"400 nits", "400"} }, "", NULL);
    opt_add(L"HDR peak", L"Brightest highlights. Display: the peak Windows reports. Same as paper white = no expansion.",
            "hdr_peak", ENVN("HDR_PEAK"), 1,
            { {L"Display", ""}, {L"400 nits", "400"}, {L"600 nits", "600"}, {L"800 nits", "800"}, {L"1000 nits", "1000"},
              {L"1500 nits", "1500"}, {L"2000 nits", "2000"} }, "", NULL);
    opt_add(L"HDR saturation", L"Colour saturation in HDR (1 = as the game).", "hdr_sat", ENVN("HDR_SAT"), 1,
            { {L"1.0", ""}, {L"0.9", "0.9"}, {L"1.1", "1.1"}, {L"1.2", "1.2"} }, "", NULL);
    opt_add(L"NVIDIA Reflex", L"Low-latency mode (VK_NV_low_latency2, GeForce). Experimental.", "reflex", ENVN("REFLEX"), 1,
            { {L"Off", ""}, {L"On", "1"}, {L"On + Boost", "2"} }, "", NULL);
    opt_add(L"Latency reduction", L"NVIDIA Reflex (GeForce), AMD Anti-Lag 2 (Radeon RX 5000+) or Auto (by GPU). Default: the Reflex row "
            L"alone decides. Off while frame generation is on. Experimental.", "latency", "PORT_LATENCY", 1,
            { {L"Default", ""}, {L"Off", "off"}, {L"NVIDIA Reflex", "reflex"}, {L"AMD Anti-Lag 2", "antilag"}, {L"Auto", "auto"} }, "", NULL);
    opt_add(L"Frame Generation", L"NVIDIA DLSS Frame Generation (RTX 40: 2x, RTX 50: up to 4x). Smoother when the CPU is the limit; "
            L"a little more input lag. Needs Anti-aliasing = NVIDIA DLSS. FSR 3 2x: AMD frame interpolation for other GPUs "
            L"(Anti-aliasing = FSR, DLSS or XeSS; no Reflex).", "dlss_fg", ENVN("DLSS_FG"), 1,
            { {L"Off", ""}, {L"2x", "2"}, {L"3x", "3"}, {L"4x", "4"}, {L"FSR 3 2x", "fsr3"} }, "", NULL);
    opt_add(L"Frame generation backend", L"Auto: DLSS Frame Generation, else FSR 3 2x. DLSS only: no fallback. Takes effect on restart.",
            "fg_backend", ENVN("FG_BACKEND"), 1,
            { {L"Auto", ""}, {L"DLSS Frame Generation only", "dlss"}, {L"AMD FSR 3", "fsr3"} }, "", NULL);
    /* launcher.cpp "language" (PS3_LANG, cellSysutil sysutil_language) */
    opt_add(L"Game language", L"The language the game uses (text and speech it has). Takes effect on restart.",
            "language", "PS3_LANG", 1,
            { {L"Windows language", ""}, {L"English", "en"}, {L"English (UK)", "en-gb"}, {L"French", "fr"}, {L"Spanish", "es"},
              {L"German", "de"}, {L"Italian", "it"}, {L"Portuguese (Brazil)", "pt-br"}, {L"Portuguese", "pt"}, {L"Dutch", "nl"},
              {L"Russian", "ru"}, {L"Polish", "pl"} }, "", NULL);
    opt_add(L"Discord Rich Presence", L"Shows the game and level in Discord (needs discord_appid.txt or " ENVN("DISCORD_APPID") L").",
            "discord", ENVN("DISCORD"), 1, { {L"Off", ""}, {L"On", "1"} }, "", NULL);
    opt_add(L"Benchmark capture key", L"Press to start recording frame times, again to stop: logs\\bench gets a summary (avg, 1% / 0.1% low, stutters) and a per-frame CSV.",
            "benchkey", ENVN("BENCH_KEY"), 0, { {L"F11", ""}, {L"F6", "F6"}, {L"F5", "F5"}, {L"Off", "off"} }, "", live_benchkey);
    opt_add(L"Remember window position", L"Windowed mode: reopen where the window was last left (window_pos.txt).", "winremember",
            "RSX_WINDOW_REMEMBER", 1, { {L"On", ""}, {L"Off", "0"} }, "", NULL);
    /* controllers (SDL3 backend, cellPad.c); keys and values match the launcher's Controls page */
    opt_add(L"Controller support", L"SDL3: DualShock / DualSense / Switch / Xbox directly (prompts, rumble, light bar, gyro). "
            L"XInput: the old path.", "padbackend", "PAD_BACKEND", 1, { {L"SDL3", ""}, {L"XInput", "xinput"} }, "", NULL);
    opt_add(L"Gyro aiming", L"Turn the view by turning a DualShock 4 / DualSense / Switch controller. While aiming: only with "
            L"the Aim button held.", "gyro", "PAD_GYRO", 0, { {L"Off", ""}, {L"On", "1"}, {L"While aiming", "aim"} }, "", live_gyro);
    opt_add(L"Gyro sensitivity", L"View degrees per controller degree.", "gyrosens", "PAD_GYRO_SENS", 0,
            { {L"Default (2x)", ""}, {L"0.5x", "0.5"}, {L"1x", "1"}, {L"1.5x", "1.5"}, {L"3x", "3"}, {L"4x", "4"}, {L"6x", "6"} },
            "", live_gyrosens);
    opt_add(L"Gyro vertical", L"Invert the up / down gyro.", "gyroinvy", "PAD_GYRO_INVERT_Y", 0,
            { {L"Normal", ""}, {L"Inverted", "1"} }, "", live_gyroinvy);
    opt_add(L"Gyro turning axis", L"Controller: the controller's own yaw axis. Player: follows gravity (flat or upright).",
            "gyrospace", "PAD_GYRO_SPACE", 0, { {L"Controller", ""}, {L"Player", "player"} }, "", live_gyrospace);
    opt_add(L"Light bar", L"DualShock 4 / DualSense light bar in the player's colour.", "lightbar", "PAD_LIGHTBAR", 0,
            { {L"Player colour", ""}, {L"Off", "0"} }, "", live_lightbar);
    opt_add(L"Nintendo button layout", L"Switch Pro / Joy-Con: Nintendo style confirms with A and shows Xbox-style letters.",
            "nswap", "PAD_NINTENDO_SWAP", 0, { {L"By position", ""}, {L"Nintendo style (A confirms)", "1"} }, "", live_nswap);
    /* PC extras: keys and values match launcher.cpp register_input_options / register_pc_options */
    opt_add(L"Vibration", L"Controller rumble strength.", "rumble", "PAD_RUMBLE", 0,
            { {L"100%", ""}, {L"75%", "75"}, {L"50%", "50"}, {L"25%", "25"}, {L"Off", "0"} }, "", live_rumble);
    opt_add(L"Confirm button", L"Which button accepts in the game's menus (Circle: Japanese PS3 layout). The game reads it at start-up.",
            "enterbtn", "PS3_ENTER_BUTTON", 1, { {L"Cross", ""}, {L"Circle", "circle"} }, "", NULL);
    opt_add(L"Controller in the background", L"Controller input while another window has the focus. Auto: only when "
            L"\"When the game is in the background\" is Keep running or Mute only.", "padbg", "PAD_BACKGROUND_INPUT", 0,
            { {L"Auto", ""}, {L"On", "1"}, {L"Off", "0"} }, "", live_padbg);
    opt_add(L"Stick outer deadzone", L"How much of the stick's edge already counts as full deflection.", "outerdz",
            "PAD_OUTER_DEADZONE", 0, { {L"Off", ""}, {L"5%", "5"}, {L"10%", "10"}, {L"15%", "15"} }, "", live_outerdz);
    opt_add(L"Stick anti-deadzone", L"Skips the game's own deadzone: the smallest stick movement already moves.", "antidz",
            "PAD_ANTI_DEADZONE", 0, { {L"Off", ""}, {L"10%", "10"}, {L"20%", "20"}, {L"30%", "30"} }, "", live_antidz);
    opt_add(L"Trigger deadzone", L"How far a trigger must be pulled before it counts.", "trigdz", "PAD_TRIGGER_DEADZONE", 0,
            { {L"Off", ""}, {L"10%", "10"}, {L"20%", "20"}, {L"30%", "30"} }, "", live_trigdz);
    opt_add(L"Turn boost", L"Extra turning speed (degrees per second) while the right stick is held at the edge. Not while aiming.",
            "turnboost", "PAD_TURN_BOOST", 0, { {L"Off", ""}, {L"90", "90"}, {L"180", "180"}, {L"270", "270"} }, "", live_turnboost);
    opt_add(L"Modern aiming", L"Round (radial) right stick aiming, like Halo MCC: the view turns in the direction you push, "
            L"diagonals as fast as straight. Off: as now.", "modernaim", "PORT_PAD_MODERN_AIM", 0,
            { {L"Off", ""}, {L"On", "1"} }, "", live_modernaim);
    opt_add(L"Modern aiming curve", L"Turn speed vs stick travel with Modern aiming. Linear: as the game; higher: finer near the centre.",
            "moderncurve", "PORT_PAD_MODERN_CURVE", 0, { {L"Linear", ""}, {L"1.5", "1.5"}, {L"2", "2"}, {L"3", "3"} }, "", live_moderncurve);
    opt_add(L"Modern aiming deadzone", L"Round dead zone of the right stick with Modern aiming. Smaller responds sooner.",
            "moderndz", "PORT_PAD_MODERN_DZ", 0, { {L"24%", ""}, {L"5%", "5"}, {L"10%", "10"}, {L"15%", "15"} }, "", live_moderndz);
    opt_add(L"Crouch button (L2)", L"As the game, Toggle (press on / press off) or Hold (crouch while held). L2 also sprints "
            L"while running, so Toggle / Hold change that too. Experimental.",
            "crouchmode", "PAD_CROUCH_MODE", 0, { {L"As the game", ""}, {L"Toggle", "toggle"}, {L"Hold", "hold"} }, "", live_crouch);
    opt_add(L"Sprint button", L"As the game, or Toggle: a started sprint (L2 held while running) keeps going until you stop or press L2 again; "
            L"a tap still crouches. Not used when Crouch button is Toggle / Hold. Experimental.",
            "sprintmode", "PAD_SPRINT_MODE", 0, { {L"As the game", ""}, {L"Toggle", "toggle"} }, "", live_sprint);
    r2_aim_assist_init();   /* normalises PORT_AIM_ASSIST (1 / 0) for the row below */
    opt_add(L"Aim assist", L"The game's aim assist: your aim slows down over an enemy and is pulled toward it. Auto: off "
            L"with keyboard & mouse, on with a controller. On: always, as on PS3. Off: never.", "aimassist",
            "PORT_AIM_ASSIST", 0, { {L"Auto", ""}, {L"On", "on"}, {L"Off", "off"} }, "", live_aimassist);
    opt_add(L"Master volume", L"All game sound, on top of the game's own volume options.", "volume", "PORT_VOLUME", 0,
            { {L"100%", ""}, {L"90%", "90"}, {L"80%", "80"}, {L"70%", "70"}, {L"60%", "60"}, {L"50%", "50"}, {L"40%", "40"},
              {L"30%", "30"}, {L"20%", "20"}, {L"10%", "10"}, {L"Muted", "0"} }, "", live_volume);
    opt_add(L"Mono audio", L"Mixes all channels to both ears (hearing in one ear).", "audio_mono", "PORT_AUDIO_MONO", 0,
            { {L"Off", ""}, {L"On", "1"} }, "", live_mono);
    opt_add(L"UI scale", L"Size of the PC menus and overlays. Auto grows them on 1440p / 4K screens. The F3 overlay and "
            L"notifications change at the next start.", "uiscale", "PORT_UI_SCALE", 0,
            { {L"Auto", ""}, {L"75%", "75"}, {L"100%", "100"}, {L"125%", "125"}, {L"150%", "150"}, {L"175%", "175"},
              {L"200%", "200"} }, "", live_uiscale);
    opt_add(L"Frame-time graph", L"A graph of the last 120 frame times under the F3 performance overlay.", "ovgraph",
            "PORT_OVERLAY_GRAPH", 0, { {L"On", ""}, {L"Off", "0"} }, "", live_ovgraph);
    /* cheats: single player only, never online / in a benchmark run; trophies off once one has been on */
    r2_cheats_init_env();   /* R2_CHEAT_GOD / R2_CHEAT_AMMO -> PORT_CHEAT_* for the rows below */
    const std::vector<XChoice> offon = { {L"Off", ""}, {L"On", "1"} };
    opt_add(L"Cheat: God mode", L"Single-player cheat: your health stays full and nothing can kill you. Enemies are not affected. "
            L"Trophies are off until the game is restarted.", "cheat_god", "PORT_CHEAT_GODMODE", 0, offon, "", live_cheat_god);
    opt_add(L"Cheat: Infinite ammo", L"Single-player cheat: your weapons never run out. Trophies are off until the game is restarted.",
            "cheat_ammo", "PORT_CHEAT_AMMO", 0, offon, "", live_cheat_ammo);
    opt_add(L"Cheat: Infinite grenades", L"Single-player cheat: your grenade count never drops. Trophies are off until the game is restarted.",
            "cheat_grenades", "PORT_CHEAT_GRENADES", 0, offon, "", live_cheat_gren);
    opt_add(L"Cheat hotkeys", L"Ctrl+F1 toggles God mode, Ctrl+F2 Infinite ammo and grenades (not while F1 / F2 is bound in controls.txt).",
            "cheat_keys", "PORT_CHEAT_KEYS", 0, offon, "", live_cheat_keys);
    opt_add(L"Unlock all extras", L"The Campaign difficulty screen (Campaign > New Campaign) treats the campaign as completed: Superhuman, arcade mode and the hybrid weapons. "
            L"Shows the next time that screen opens (not on Continue). Trophies are off until the game is restarted.",
            "cheat_unlock", "PORT_CHEAT_UNLOCK", 0, offon, "", live_cheat_unlock);
}
enum { PG_MAIN, PG_KEYS, PG_PAD };
static int s_open = 0, s_page = PG_MAIN, s_sel = 0, s_top = 0, s_capture = 0, s_release = 0;
static HWND s_ov = NULL, s_game = NULL;
static int s_prev_in = 0;

/* key binding rows: controls.txt lines that bind a key */
struct KeyRow { int line; std::string key, action, label; };
static std::vector<std::string> s_ctl_lines;
static std::vector<KeyRow> s_keys;
static void keys_load(void)
{
    s_ctl_lines.clear(); s_keys.clear();
    read_lines("controls.txt", s_ctl_lines);
    for (int i = 0; i < (int)s_ctl_lines.size(); i++) {
        std::string l = s_ctl_lines[i], com;
        const size_t h = l.find('#'); if (h != std::string::npos) { com = ltrim(l.substr(h + 1)); l = l.substr(0, h); }
        const size_t eq = l.find('='); if (eq == std::string::npos) continue;
        char k[64] = {}, v[64] = {};
        if (sscanf(l.substr(0, eq).c_str(), " %63s", k) != 1 || sscanf(l.substr(eq + 1).c_str(), " %63s", v) != 1) continue;
        if (starts_ci(k, "mouse_") || starts_ci(k, "menu_") || starts_ci(k, "pad_")) continue;
        s_keys.push_back({ i, k, v, com.empty() ? v : com });
    }
}
static const struct { const char* n; int vk; } s_vkn[] = {
    {"SPACE",VK_SPACE},{"LSHIFT",VK_LSHIFT},{"RSHIFT",VK_RSHIFT},{"LCTRL",VK_LCONTROL},{"RCTRL",VK_RCONTROL},{"ALT",VK_MENU},{"TAB",VK_TAB},
    {"ENTER",VK_RETURN},{"BACKSPACE",VK_BACK},{"UP",VK_UP},{"DOWN",VK_DOWN},{"LEFT",VK_LEFT},{"RIGHT",VK_RIGHT},
    {"MOUSE1",VK_LBUTTON},{"MOUSE2",VK_RBUTTON},{"MOUSE3",VK_MBUTTON},{"MOUSE4",VK_XBUTTON1},{"MOUSE5",VK_XBUTTON2},
    {"F1",VK_F1},{"F2",VK_F2},{"F4",VK_F4},{"F5",VK_F5},{"F6",VK_F6},{"F11",VK_F11},
    {"CAPSLOCK",VK_CAPITAL},{"INSERT",VK_INSERT},{"DELETE",VK_DELETE},{"HOME",VK_HOME},{"END",VK_END},{"PGUP",VK_PRIOR},{"PGDN",VK_NEXT},
    {"NUM0",VK_NUMPAD0},{"NUM1",VK_NUMPAD1},{"NUM2",VK_NUMPAD2},{"NUM3",VK_NUMPAD3},{"NUM4",VK_NUMPAD4},{"NUM5",VK_NUMPAD5},
    {"NUM6",VK_NUMPAD6},{"NUM7",VK_NUMPAD7},{"NUM8",VK_NUMPAD8},{"NUM9",VK_NUMPAD9},
    {"GRAVE",VK_OEM_3},{"MINUS",VK_OEM_MINUS},{"EQUALS",VK_OEM_PLUS},{"LBRACKET",VK_OEM_4},{"RBRACKET",VK_OEM_6},{"BACKSLASH",VK_OEM_5},
    {"SEMICOLON",VK_OEM_1},{"APOSTROPHE",VK_OEM_7},{"COMMA",VK_OEM_COMMA},{"PERIOD",VK_OEM_PERIOD},{"SLASH",VK_OEM_2},
};
/* a newly pressed key's controls.txt name ("" = none yet). F3/F7-F10/F12 and
 * Esc are the port's own keys and are not offered. */
static std::string capture_key(void)
{
    static bool held[256];
    std::string got;
    for (int vk = 1; vk < 256; vk++) {
        const bool d = (GetAsyncKeyState(vk) & 0x8000) != 0;
        if (d && !held[vk] && got.empty()) {
            if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) got = std::string(1, (char)vk);
            else for (auto& e : s_vkn) if (e.vk == vk) { got = e.n; break; }
        }
        held[vk] = d;
    }
    return got;
}
/* One key, one action, as on the launcher's Controls page: the key leaves every other
 * binding line. Only the chosen row's line was rewritten before, so a key taken from
 * another row did both (GitHub #28: MOUSE2 on Aim and on Alternate fire). */
static void keys_set(int row, const std::string& key)
{
    const KeyRow r = s_keys[row];
    char line[256]; snprintf(line, sizeof line, "%-10s = %-10s # %s", key.c_str(), r.action.c_str(), r.label.c_str());
    s_ctl_lines[r.line] = line;
    std::vector<int> drop;   /* ascending: s_keys is in file order */
    std::string from;
    for (const KeyRow& o : s_keys)
        if (o.line != r.line && !_stricmp(o.key.c_str(), key.c_str())) {
            drop.push_back(o.line);
            if (from.empty() && _stricmp(o.label.c_str(), r.label.c_str())) from = o.label;
        }
    int at = r.line;
    for (auto it = drop.rbegin(); it != drop.rend(); ++it) { s_ctl_lines.erase(s_ctl_lines.begin() + *it); if (*it < at) at--; }
    const bool ok = write_lines("controls.txt", s_ctl_lines);
    if (ok) cellpad_reload_controls();
    keys_load();
    for (int i = 0; ok && i < (int)s_keys.size(); i++) if (s_keys[i].line == at) { s_sel = i; break; }
    if (s_sel > (int)s_keys.size() + 1) s_sel = (int)s_keys.size() + 1;
    LOG("key binding: %s -> %s (%s), %d other line(s) for %s removed", key.c_str(), r.action.c_str(), r.label.c_str(),
        (int)drop.size(), key.c_str());
    if (ok && !from.empty()) {
        const std::string t = key + " was removed from \"" + from + "\" and now does \"" + r.label + "\".";
        r2pf_toast("Key binding moved", t.c_str(), '!');
    }
}

static int rows(void)
{
    if (s_page == PG_MAIN) return (int)s_opts.size() + 3;    /* + Key bindings, Controller layout, Back */
    if (s_page == PG_KEYS) return (int)s_keys.size() + 2;    /* + Restore defaults, Back */
    return XB_COUNT + 2;                                     /* + Southpaw, Back */
}
static std::wstring wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }
static void row_text(int i, std::wstring& l, std::wstring& v)
{
    l.clear(); v.clear();
    const int n = rows();
    if (i == n - 1) { l = L"Back"; return; }
    if (s_page == PG_MAIN) {
        const int no = (int)s_opts.size();
        if (i == no) { l = L"Key bindings (keyboard & mouse)"; v = L"\u25B8"; return; }
        if (i == no + 1) { l = L"Controller layout"; v = L"\u25B8"; return; }
        const XOpt& o = s_opts[i];
        l = o.title; v = L"\u25C2  " + o.ch[o.sel].label + (o.restart && o.sel != o.run ? L" *" : L"") + L"  \u25B8";
    } else if (s_page == PG_KEYS) {
        if (i == (int)s_keys.size()) { l = L"Restore default keys"; return; }
        l = wide(s_keys[i].label);
        v = (s_capture && i == s_sel) ? L"press a key...  (Esc cancels)" : wide(s_keys[i].key);
    } else {
        if (i == XB_COUNT) { l = L"Southpaw (swap sticks)"; v = s_southpaw ? L"\u25C2  On  \u25B8" : L"\u25C2  Off  \u25B8"; return; }
        l = s_xb_name[i]; v = std::wstring(L"\u25C2  acts as ") + s_xb_name[s_xmap[i]] + L"  \u25B8";
    }
}
static std::wstring help_text(void)
{
    if (s_page == PG_MAIN && s_sel < (int)s_opts.size()) {
        const XOpt& o = s_opts[s_sel]; std::wstring s = o.help;
        if (o.restart) s += L"  (Applies the next time the game starts.)";
        return s;
    }
    if (s_page == PG_KEYS) return L"Enter / A: bind a new key or mouse button.  Saved to controls.txt.";
    if (s_page == PG_PAD) return L"\u2190\u2192 choose what each controller button does. Saved for the launcher too.";
    return L"";
}
static void paint(HDC dc, const RECT& rc)
{
    const int n = rows(), vis = std::min(n, 14);
    const int H = rc.bottom - rc.top, W = rc.right - rc.left, rh = H / (vis + 4);
    if (s_sel < s_top) s_top = s_sel;
    if (s_sel >= s_top + vis) s_top = s_sel - vis + 1;
    const int top = rc.top + rh * 3 / 2;
    auto font = [&](int px, int wt) { return CreateFontW(-px, 0, 0, 0, wt, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                                                          CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI"); };
    HFONT ft = font(rh * 62 / 100, FW_BOLD), fr = font(rh * 46 / 100, FW_SEMIBOLD), fs = font(rh * 34 / 100, FW_NORMAL);
    HGDIOBJ of = SelectObject(dc, ft);
    RECT r = { rc.left + rh / 2, rc.top + rh / 3, rc.right - rh / 2, top };
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextW(dc, s_page == PG_MAIN ? L"MORE PC OPTIONS" : s_page == PG_KEYS ? L"KEY BINDINGS" : L"CONTROLLER LAYOUT", -1, &r,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, fr);
    const int vx = rc.left + W * 50 / 100;
    for (int k = 0; k < vis && s_top + k < n; k++) {
        const int i = s_top + k;
        RECT rr = { rc.left + 6, top + k * rh, rc.right - 6, top + (k + 1) * rh };
        if (i == s_sel) { HBRUSH b = CreateSolidBrush(RGB(150, 32, 24)); FillRect(dc, &rr, b); DeleteObject(b); }
        SetTextColor(dc, i == s_sel ? RGB(255, 255, 255) : RGB(205, 205, 210));
        std::wstring l, v; row_text(i, l, v);
        RECT rl = { rr.left + rh / 2, rr.top, vx, rr.bottom };
        DrawTextW(dc, l.c_str(), -1, &rl, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        RECT rv = { vx, rr.top, rr.right - rh / 2, rr.bottom };
        DrawTextW(dc, v.c_str(), -1, &rv, DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    SelectObject(dc, fs);
    SetTextColor(dc, RGB(185, 185, 190));
    RECT rh1 = { rc.left + rh / 2, top + vis * rh + rh / 6, rc.right - rh / 2, top + vis * rh + rh * 7 / 6 };
    DrawTextW(dc, help_text().c_str(), -1, &rh1, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
    SetTextColor(dc, RGB(140, 140, 150));
    RECT rh2 = { rc.left + rh / 2, top + vis * rh + rh * 7 / 6, rc.right - rh / 2, rc.bottom - rh / 6 };
    DrawTextW(dc, L"\u2191\u2193 select    \u2190\u2192 change    Enter / A  OK    Esc / B  back", -1, &rh2,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, of); DeleteObject(ft); DeleteObject(fr); DeleteObject(fs);
}
static std::wstring s_msg1, s_msg2;     /* a dialog instead of the menu (controller lost, photo mode) */
static void ov_draw(HDC mdc, const RECT& rc)
{
    HBRUSH bg = CreateSolidBrush(RGB(16, 16, 20)); FillRect(mdc, &rc, bg); DeleteObject(bg);
    HBRUSH fr = CreateSolidBrush(RGB(190, 40, 30));
    for (int i = 0; i < 2; i++) { RECT r = { rc.left + i, rc.top + i, rc.right - i, rc.bottom - i }; FrameRect(mdc, &r, fr); }
    DeleteObject(fr);
    SetBkMode(mdc, TRANSPARENT);
    if (s_open) paint(mdc, rc);
    else {
        const int H = rc.bottom - rc.top;
        HFONT f1 = CreateFontW(-H * 26 / 100, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        HFONT f2 = CreateFontW(-H * 15 / 100, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
        HGDIOBJ of = SelectObject(mdc, f1);
        RECT r1 = { rc.left + 8, rc.top + H * 10 / 100, rc.right - 8, rc.top + H * 55 / 100 };
        SetTextColor(mdc, RGB(255, 255, 255));
        DrawTextW(mdc, s_msg1.c_str(), -1, &r1, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(mdc, f2);
        RECT r2 = { rc.left + 8, rc.top + H * 55 / 100, rc.right - 8, rc.bottom - H * 10 / 100 };
        SetTextColor(mdc, RGB(200, 200, 205));
        DrawTextW(mdc, s_msg2.c_str(), -1, &r2, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        SelectObject(mdc, of); DeleteObject(f1); DeleteObject(f2);
    }
}
static LRESULT CALLBACK ov_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps);
        RECT rc; GetClientRect(h, &rc);
        HDC mdc = CreateCompatibleDC(dc);
        HBITMAP bm = CreateCompatibleBitmap(dc, rc.right - rc.left, rc.bottom - rc.top);
        HGDIOBJ obm = SelectObject(mdc, bm);
        ov_draw(mdc, rc);
        BitBlt(dc, 0, 0, rc.right - rc.left, rc.bottom - rc.top, mdc, 0, 0, SRCCOPY);
        SelectObject(mdc, obm); DeleteObject(bm); DeleteDC(mdc);
        EndPaint(h, &ps);
        return 0; }
    }
    return DefWindowProcW(h, m, w, l);
}
/* kind 0 = menu (centre, large), 1 = dialog (centre), 2 = small note at the top.
 * Drawn into the swapchain (port_osd.h) when it is up, else a layered window. */
static int s_ov_kind = -1, s_ov_osd = 0, s_ov_cw = 0, s_ov_ch = 0;
static void ov_show(int kind)
{
    RECT rc; GetClientRect(s_game, &rc);
    const int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
    int w, h, x, y;
    if (kind == 0) {
        const int rh = std::max(30, ch * 48 / 1000);
        w = std::max(640, cw * 50 / 100); h = rh * (std::min(rows(), 14) + 4);
        w = std::min(w, cw); h = std::min(h, ch);
        x = (cw - w) / 2; y = (ch - h) / 2;
    } else {
        w = std::max(kind == 2 ? 300 : 420, cw * (kind == 2 ? 28 : 46) / 100);
        h = std::max(kind == 2 ? 56 : 130, ch * (kind == 2 ? 8 : 20) / 100);
        x = (cw - w) / 2; y = kind == 2 ? ch * 4 / 100 : (ch - h) / 2;
    }
    posd_ui_scale_rect(&x, &y, &w, &h, cw, ch, kind == 2);   /* PORT_UI_SCALE */
    s_ov_kind = kind; s_ov_cw = cw; s_ov_ch = ch;
    s_ov_osd = posd_on();
    if (s_ov_osd) {
        if (s_ov && IsWindowVisible(s_ov)) ShowWindow(s_ov, SW_HIDE);
        PosdCanvas c;
        if (!c.begin(w, h)) return;
        const RECT r = { 0, 0, w, h };
        ov_draw(c.dc, r);
        c.commit(POSD_XMENU, x, y, cw, ch, 235 / 255.f);
        return;
    }
    r2rsx_osd_hide(POSD_XMENU);
    if (!s_ov) {
        WNDCLASSEXW wc = { sizeof wc };
        wc.lpfnWndProc = ov_proc; wc.hInstance = GetModuleHandleW(NULL);
        wc.hCursor = LoadCursor(NULL, IDC_ARROW); wc.lpszClassName = L"pcx_overlay";
        RegisterClassExW(&wc);
        s_ov = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                               L"pcx_overlay", L"", WS_POPUP, 0, 0, 10, 10, s_game, NULL, wc.hInstance, NULL);
        if (s_ov) SetLayeredWindowAttributes(s_ov, 0, 235, LWA_ALPHA);
    }
    if (!s_ov) return;
    POINT tl = { 0, 0 }; ClientToScreen(s_game, &tl);
    SetWindowPos(s_ov, HWND_TOPMOST, tl.x + x, tl.y + y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(s_ov, NULL, TRUE);
    UpdateWindow(s_ov);
}
static void ov_hide(void) { s_ov_kind = -1; if (s_ov) ShowWindow(s_ov, SW_HIDE); r2rsx_osd_hide(POSD_XMENU); }
/* the content changed (menu selection, a value) */
static void ov_refresh(void)
{
    if (s_ov_kind < 0) return;
    if (s_ov_osd) ov_show(s_ov_kind);
    else if (s_ov) InvalidateRect(s_ov, NULL, FALSE);
}
/* per tick: follow a change of the client size or of the OSD becoming ready */
static void ov_follow(void)
{
    if (s_ov_kind < 0) return;
    RECT rc; GetClientRect(s_game, &rc);
    if (posd_on() != s_ov_osd || rc.right - rc.left != s_ov_cw || rc.bottom - rc.top != s_ov_ch) ov_show(s_ov_kind);
}

enum { IN_YES = 1, IN_NO = 2, IN_UP = 8, IN_DOWN = 16, IN_LEFT = 32, IN_RIGHT = 64, IN_F10 = 128 };
/* All controllers' buttons (XInput bits), the left stick as the d-pad;
 * from cellPad.c, which reads SDL3 or XInput (PAD_BACKEND). */
extern "C" unsigned cellpad_menu_buttons(int* any_connected);
static WORD xi_raw(int* any_connected) { return (WORD)cellpad_menu_buttons(any_connected); }
static int read_input(int focused)
{
    int r = 0;
    if (focused) {
        auto kd = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
        if (kd(VK_RETURN) || kd(VK_SPACE)) r |= IN_YES;
        if (kd(VK_ESCAPE) || kd(VK_BACK)) r |= IN_NO;
        if (kd(VK_F10) || kd(VK_F9)) r |= IN_F10;
        if (kd(VK_UP)) r |= IN_UP;
        if (kd(VK_DOWN)) r |= IN_DOWN;
        if (kd(VK_LEFT)) r |= IN_LEFT;
        if (kd(VK_RIGHT)) r |= IN_RIGHT;
    }
    const WORD b = xi_raw(NULL);
    if (b & XINPUT_GAMEPAD_A) r |= IN_YES;
    if (b & XINPUT_GAMEPAD_B) r |= IN_NO;
    if (b & XINPUT_GAMEPAD_DPAD_UP) r |= IN_UP;
    if (b & XINPUT_GAMEPAD_DPAD_DOWN) r |= IN_DOWN;
    if (b & XINPUT_GAMEPAD_DPAD_LEFT) r |= IN_LEFT;
    if (b & XINPUT_GAMEPAD_DPAD_RIGHT) r |= IN_RIGHT;
    return r;
}
static int edges(int in)
{
    static ULONGLONG rep_at = 0;
    const ULONGLONG now = GetTickCount64();
    int e = in & ~s_prev_in;
    const int dirs = in & (IN_UP | IN_DOWN | IN_LEFT | IN_RIGHT);
    if (e & dirs) rep_at = now + 400;
    else if (dirs && rep_at && now >= rep_at) { e |= dirs; rep_at = now + 110; }
    if (!dirs) rep_at = 0;
    s_prev_in = in;
    return e;
}
static void opt_commit(int i)
{
    XOpt& o = s_opts[i];
    const std::string& v = o.ch[o.sel].value;
    ini_set(o.ini, v);
    bat_set(o.env, v);
    if (o.live) o.live(v);
    LOG("%ls = %ls%s", o.title, o.ch[o.sel].label.c_str(), o.restart ? " (next start)" : "");
}
static void opt_change(int i, int d)
{
    XOpt& o = s_opts[i];
    const int n = (int)o.ch.size();
    o.sel = (o.sel + d + n) % n;
    opt_commit(i);
}
/* value-based access for the PC pages of the game's own options screen (r2_menurows.cpp) */
extern "C" int pcx_opt_find(const char* ini)
{
    opts_init();
    if (!ini) return -1;
    for (size_t i = 0; i < s_opts.size(); i++) if (!strcmp(s_opts[i].ini, ini)) return (int)i;
    return -1;
}
extern "C" int pcx_opt_value(int i, char* out, int n)
{
    opts_init();
    if (i < 0 || i >= (int)s_opts.size() || n <= 0) return 0;
    snprintf(out, n, "%s", s_opts[i].ch[s_opts[i].sel].value.c_str());
    return 1;
}
extern "C" void pcx_opt_set_value(int i, const char* v)
{
    opts_init();
    if (i < 0 || i >= (int)s_opts.size() || !v) return;
    XOpt& o = s_opts[i];
    for (size_t k = 0; k < o.ch.size(); k++)
        if (!_stricmp(o.ch[k].value.c_str(), v)) {
            if ((int)k != o.sel) { o.sel = (int)k; opt_commit(i); }
            return;
        }
}
static void pad_change(int i, int d)
{
    if (i == XB_COUNT) {
        s_southpaw = !s_southpaw;
        ini_set("pad_southpaw", s_southpaw ? "1" : ""); bat_set("PAD_SOUTHPAW", s_southpaw ? "1" : "");
        return;
    }
    s_xmap[i] = (s_xmap[i] + d + XB_COUNT) % XB_COUNT;
    int ident = 1; for (int k = 0; k < XB_COUNT; k++) if (s_xmap[k] != k) ident = 0;
    s_xmap_ident = ident;
    char ini[32], env[32]; snprintf(ini, sizeof ini, "padmap_%s", s_xb_key[i]); snprintf(env, sizeof env, "PAD_MAP_%s", s_xb_key[i]);
    for (char* c = ini; *c; c++) *c = (char)tolower((unsigned char)*c);
    const std::string v = s_xmap[i] == i ? "" : s_xb_key[s_xmap[i]];
    ini_set(ini, v); bat_set(env, v);
}
extern "C" int r2x_menu_open(void) { return s_open || s_release; }
extern "C" void r2x_open_menu(void)
{
    opts_init();
    s_open = 1; s_page = PG_MAIN; s_sel = 0; s_top = 0; s_capture = 0;
    s_prev_in = -1;                              /* the key that opened it is not a press */
    g_port_ui_modal = 1;
    ClipCursor(NULL);
    ov_show(0);
    LOG("extras menu");
}
static void menu_close(void) { s_open = 0; s_capture = 0; s_release = 1; ov_hide(); }
static void menu_tick(int focused)
{
    g_port_ui_modal = 1;
    if (s_capture) {
        const std::string k = capture_key();
        if (s_capture == 1) { if (k.empty() && !(GetAsyncKeyState(VK_RETURN) & 0x8000) && !(GetAsyncKeyState(VK_SPACE) & 0x8000)) s_capture = 2; return; }
        if ((GetAsyncKeyState(VK_ESCAPE) & 0x8000)) { s_capture = 0; s_prev_in = read_input(focused); ov_refresh(); return; }
        if (!k.empty() && focused) { keys_set(s_sel, k); s_capture = 0; s_prev_in = read_input(focused) | IN_YES; ov_refresh(); }
        return;
    }
    const int in = read_input(focused);
    if (s_prev_in < 0) { s_prev_in = in; return; }
    const int e = edges(in), n = rows();
    if (e & IN_F10) { menu_close(); return; }
    if (e & IN_UP) s_sel = (s_sel + n - 1) % n;
    else if (e & IN_DOWN) s_sel = (s_sel + 1) % n;
    else if (e & IN_NO) {
        if (s_page == PG_MAIN) { menu_close(); return; }
        s_sel = (int)s_opts.size() + (s_page == PG_PAD); s_page = PG_MAIN; s_top = 0; ov_show(0); return;
    } else if (e & (IN_LEFT | IN_RIGHT | IN_YES)) {
        const int d = (e & IN_LEFT) ? -1 : 1;
        const bool ok = (e & IN_YES) != 0;
        if (s_sel == n - 1) {                    /* Back */
            if (!ok) return;
            if (s_page == PG_MAIN) { menu_close(); return; }
            s_sel = (int)s_opts.size() + (s_page == PG_PAD); s_page = PG_MAIN; s_top = 0; ov_show(0); return;
        }
        if (s_page == PG_MAIN) {
            const int no = (int)s_opts.size();
            if (s_sel < no) opt_change(s_sel, d);
            else if (ok) { s_page = s_sel == no ? PG_KEYS : PG_PAD; s_sel = 0; s_top = 0; if (s_page == PG_KEYS) keys_load(); ov_show(0); return; }
        } else if (s_page == PG_KEYS) {
            if (!ok) return;
            if (s_sel == (int)s_keys.size()) {   /* defaults: cellPad writes a fresh file */
                CopyFileA("controls.txt", "controls.txt.bak", FALSE);
                DeleteFileA("controls.txt"); cellpad_reload_controls();
                LOG("key bindings reset (old file: controls.txt.bak)");
                s_page = PG_MAIN; s_sel = (int)s_opts.size(); ov_show(0); return;
            }
            s_capture = 1;
        } else pad_change(s_sel, d);
    } else return;
    ov_refresh();
}

/* ---- crosshair: a click-through colour-keyed window (or OSD layer) at the centre ---- */
static HWND s_xh = NULL; static int s_xh_kind = -1;
static unsigned s_xh_krgb = 0; static int s_xh_kscale = 0;    /* colour / size the marker was last drawn with */
static int xh_px(void) { return (24 * s_xh_scale / 100 + 1) & ~1; }   /* canvas side: 24 px at 100 % */
static void xh_draw(HDC dc, const RECT& rc)
{
    HBRUSH k = CreateSolidBrush(RGB(255, 0, 255)); FillRect(dc, &rc, k); DeleteObject(k);
    const int c = rc.right / 2;
    const double s = s_xh_scale / 100.0;
    auto px = [&](double v) { return (int)floor(v * s + 0.5); };
    const int ol = std::max(1, px(1));           /* dark outline width */
    HBRUSH o = CreateSolidBrush(RGB(0, 0, 0)),
           f = CreateSolidBrush(RGB((s_xh_rgb >> 16) & 255, (s_xh_rgb >> 8) & 255, s_xh_rgb & 255));
    if (s_xh_kind == 1) {
        const int h = std::max(2, px(3));
        RECT a = { c - h, c - h, c + h, c + h }; FillRect(dc, &a, o);
        RECT b = { c - h + ol, c - h + ol, c + h - ol, c + h - ol }; FillRect(dc, &b, f);
    } else {
        const int n = px(3), x = px(10), w = std::max(2, px(2));
        RECT a = { c - x, c - w, c - n, c + w }, b = { c + n, c - w, c + x, c + w }, d = { c - w, c - x, c + w, c - n }, e = { c - w, c + n, c + w, c + x };
        for (RECT* r : { &a, &b, &d, &e }) { FillRect(dc, r, o); RECT in = { r->left + ol, r->top + ol, r->right - ol, r->bottom - ol }; FillRect(dc, &in, f); }
    }
    DeleteObject(o); DeleteObject(f);
    s_xh_krgb = s_xh_rgb; s_xh_kscale = s_xh_scale;
}
static LRESULT CALLBACK xh_proc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    if (m == WM_PAINT) {
        PAINTSTRUCT ps; HDC dc = BeginPaint(h, &ps); RECT rc; GetClientRect(h, &rc);
        xh_draw(dc, rc);
        EndPaint(h, &ps); return 0;
    }
    if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(h, m, w, l);
}
static void crosshair_tick(int show)
{
    if (!show) { if (s_xh && IsWindowVisible(s_xh)) ShowWindow(s_xh, SW_HIDE); r2rsx_osd_hide(POSD_XHAIR); return; }
    RECT rc; GetClientRect(s_game, &rc);
    const int cw = rc.right - rc.left, ch = rc.bottom - rc.top;
    const int sz = xh_px(), changed = s_xh_kind != s_crosshair || s_xh_krgb != s_xh_rgb || s_xh_kscale != s_xh_scale;
    if (posd_on()) {
        if (s_xh && IsWindowVisible(s_xh)) ShowWindow(s_xh, SW_HIDE);
        static int kcw = 0, kch = 0;
        if (changed || cw != kcw || ch != kch || !r2rsx_osd_visible(POSD_XHAIR)) {
            s_xh_kind = s_crosshair; kcw = cw; kch = ch;
            if (s_xh) InvalidateRect(s_xh, NULL, TRUE);
            PosdCanvas c;
            if (!c.begin(sz, sz)) return;
            const RECT r = { 0, 0, sz, sz };
            xh_draw(c.dc, r);
            c.commit(POSD_XHAIR, cw / 2 - sz / 2, ch / 2 - sz / 2, cw, ch, 220 / 255.f, RGB(255, 0, 255));
        }
        return;
    }
    r2rsx_osd_hide(POSD_XHAIR);
    if (!s_xh) {
        WNDCLASSEXW wc = { sizeof wc }; wc.lpfnWndProc = xh_proc; wc.hInstance = GetModuleHandleW(NULL); wc.lpszClassName = L"pcx_crosshair";
        RegisterClassExW(&wc);
        s_xh = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                               L"pcx_crosshair", L"", WS_POPUP, 0, 0, sz, sz, s_game, NULL, wc.hInstance, NULL);
        if (!s_xh) return;
        SetLayeredWindowAttributes(s_xh, RGB(255, 0, 255), 220, LWA_COLORKEY | LWA_ALPHA);
    }
    if (changed) { s_xh_kind = s_crosshair; s_xh_krgb = s_xh_rgb; s_xh_kscale = s_xh_scale; InvalidateRect(s_xh, NULL, TRUE); }
    POINT c = { cw / 2, ch / 2 }; ClientToScreen(s_game, &c);
    SetWindowPos(s_xh, HWND_TOPMOST, c.x - sz / 2, c.y - sz / 2, sz, sz, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}
/* ======================================================================
 * The per-tick driver, called at the end of r2_pcport.cpp ui_tick */
static int s_init = 0, s_disc_paused = 0, s_photo_ov = 0, s_photo_hide = 0;
/* developer fast boot (port_fastboot.h): s_fb = PORT_FAST_BOOT or PORT_BOOT_LEVEL (prints when gameplay
 * starts), s_fb_cut = PORT_FAST_BOOT_CUTSCENES (every story movie is skipped as if Space were held) */
static int s_fb_cut = 0;
static double proc_uptime_s(void)
{
    FILETIME c, e, k, u; GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
    FILETIME nowft; GetSystemTimeAsFileTime(&nowft);
    return ((double)((((ULONGLONG)nowft.dwHighDateTime) << 32 | nowft.dwLowDateTime) -
                     (((ULONGLONG)c.dwHighDateTime) << 32 | c.dwLowDateTime))) / 1e7;
}
static volatile int s_fb_trace = 0;
/* the menu screens seen (r2_fb_fscommand), for the PORT_BOOT_LEVEL menu driver */
static volatile int s_fb_seen_notice = 0, s_fb_seen_past_notice = 0, s_fb_seen_main = 0, s_fb_seen_campaign = 0;
/* the Campaign list (mainmenu.swf: Continue Game only with a save to continue, New Game, Load Level, Cinematics)
 * is localized in its order when the main menu is built: Load Level's place in it (-1 = not seen), and the last
 * SetScreen (CampaignLoad = the Load Level screen, Cinematics, CampaignDifficulty = New Game) */
static volatile int s_fb_ll_idx = -1, s_fb_camp_n = 0, s_fb_camp_run = 0, s_fb_screen_n = 0;
static char s_fb_screen[48] = "";
/* the visible Campaign sublist: its items slide in as tweens of _level0.mainMenu.mc.subList.genericItem<N>._x
 * (N = 0..count-1; hidden options are not built) and the selector moves as a tween of subList.selector._y
 * (y = 5 + 36 * row). -1 = not seen. */
static volatile int s_fb_vis_n = -1, s_fb_sel = -1;
/* every FSCommand the menus send (r2_menu_rows_screen, func_00769378 entry): the screens the driver waits for */
extern "C" void r2_fb_fscommand(const char* cmd, const char* args)
{
    if (!s_fb_trace) return;
    if (!strcmp(cmd, "SetScreen")) {
        snprintf(s_fb_screen, sizeof s_fb_screen, "%s", args);
        s_fb_screen_n = s_fb_screen_n + 1;
        LOG("fast boot: screen '%s'", s_fb_screen);
    }
    if (!strcmp(cmd, "CreateTween")) {
        const char* t = strrchr(args, ':');
        if (t && (t = strstr(t, "subList.")) != nullptr) {
            if (!strncmp(t + 8, "genericItem", 11)) {
                const int k = atoi(t + 19);
                if (k == 0) s_fb_vis_n = 1;
                else if (s_fb_vis_n >= 0 && k + 1 > s_fb_vis_n) s_fb_vis_n = k + 1;
            } else if (!strncmp(t + 8, "selector._y", 11)) {
                double from = 0, to = 0; int a = 0, b = 0;
                if (sscanf(args, "%d:%d:%lf:%lf:", &a, &b, &from, &to) == 4) {
                    const int r = (int)((to - 5.0) / 36.0 + 0.5);
                    if (r >= 0 && r < 8) s_fb_sel = r;
                }
            }
        }
    }
    if (!strcmp(cmd, "Localize2")) {
        static const char* const camp[] = { "LOBBY_OPTION_CONTINUEGAME:", "LOBBY_OPTION_NEWGAME:", "LOBBY_OPTION_LOADLEVEL:",
                                            "LOBBY_TITLE_CINEMATICS:" };
        int k = -1;
        for (int i = 0; i < 4; i++) if (!strncmp(args, camp[i], strlen(camp[i]))) k = i;
        if (k < 0) s_fb_camp_run = 0;
        else {
            if (!s_fb_camp_run) { s_fb_camp_run = 1; s_fb_camp_n = 0; }
            if (k == 2) s_fb_ll_idx = s_fb_camp_n;
            s_fb_camp_n = s_fb_camp_n + 1;
        }
        if (!strncmp(args, "GEN_SYSTEM_HDISK_PWRWARN", 24)) {                                 /* the auto-save notice */
            if (!s_fb_seen_notice) LOG("fast boot: auto-save notice at %.1f s", proc_uptime_s());
            s_fb_seen_notice = 1;
        } else if (!strncmp(args, "LOBBY_SYSTEM_EPILEPSYWARNING", 28)) {
            if (!s_fb_seen_past_notice) LOG("fast boot: past the notice at %.1f s", proc_uptime_s());
            s_fb_seen_past_notice = 1;
        }
        else if (!strncmp(args, "LOBBY_DESC_MAINMENU", 19)) s_fb_seen_main = 1;
        else if (!strncmp(args, "LOBBY_DESC_CAMPAIGN", 19)) s_fb_seen_campaign = 1;
    }
    if (s_fb_trace < 2) return;                                                              /* PORT_FAST_BOOT_TRACE=1 */
    char n[112]; int i = 0;
    for (const char* p = cmd; *p && i < 47; p++) n[i++] = (*p >= 0x20 && *p < 0x7F) ? *p : '?';
    n[i++] = ' ';
    for (const char* p = args; *p && i < 110; p++) n[i++] = (*p >= 0x20 && *p < 0x7F) ? *p : '?';
    n[i] = 0;
    static std::mutex mu; static std::set<std::string> seen; static int lines = 0;
    std::lock_guard<std::mutex> g(mu);
    if (lines < 800 && seen.insert(n).second) { lines++; fprintf(stderr, "[fastboot] fscommand %s\n", n); }
}
/* PORT_BOOT_LEVEL: presses the pad through the front end (port_fastboot.h). Each step waits for its screen
 * (FSCommands above); inside the Load Level pages, fixed settle times. Never Continue Game or New Game. */
static int s_fb_row = 0, s_fb_step = 0;
static int s_fb_target = 0, s_fb_cur = 0, s_fb_retry = 0, s_fb_retry_dir = 0;   /* Campaign row driver (case 3-5) */
static ULONGLONG s_fb_next = 0;
static void fb_press(uint32_t b, ULONGLONG now)
{
    g_pad_inj_sticks = 0x80808080u; g_pad_inj_clear = 0; g_pad_inj_btn = b; g_pad_inj_until = now + 150;
}
/* direct start (port_fastboot.h): 1 = waiting for start-up's front-end request, 2 = level started. Until then
 * the profile step is passed as a player would: Cross on the auto-save notice, Start on the title (the profile is
 * ready only after Start; then func_00200E8C asks for the front end). Never pressed once the main menu shows. */
static volatile int s_fb_direct = 0;
static int fb_level_list(int want_id, int* has);
static int s_fb_early_tried = 0;
static void fb_direct_tick(ULONGLONG now)
{
    if (s_fb_direct == 1) {
        static int seen = 0; int has;
        if (!seen && fb_level_list(-1, &has) > 0) { seen = 1; LOG("fast boot: level list ready at %.1f s", proc_uptime_s()); }
    }
    if (s_fb_direct != 1 || now < s_fb_next) return;
    if (s_fb_seen_main) {
        LOG("fast boot: STOPPED, the main menu showed before the direct start (see the [fastboot] state lines)");
        s_fb_direct = 3; return;
    }
    if (s_fb_seen_notice && !s_fb_seen_past_notice) { fb_press(0x4000, now); s_fb_next = now + 1500; return; }   /* Cross */
    fb_press(0x8, now); s_fb_next = now + 2000;                                                                      /* Start */
}
/* the level list the game's level start (func_002C0434) looks the level id up in: [[[[0xDE5760]-0x7FC8]]+0x28],
 * 0x30-byte entries, id at +0x2C, count before the list. Filled some seconds after boot; before that an id
 * finds nothing and the game starts its default level. Returns the entry count (0 = not there yet). */
static uint32_t fb_be32(uint32_t a);
static int fb_level_list(int want_id, int* has)
{
    *has = 0;
    if (!vm_base) return 0;
    const uint32_t p = fb_be32(0x00DE5760u); if (p < 0x10000u) return 0;
    const uint32_t a = fb_be32(p - 0x7FC8u); if (a < 0x10000u || a >= 0xE0000000u) return 0;
    const uint32_t b = fb_be32(a);           if (b < 0x10000u || b >= 0xE0000000u) return 0;
    const uint32_t t = fb_be32(b + 0x28u);   if (t < 0x10004u || t >= 0xE0000000u) return 0;
    const int n = (int)fb_be32(t - 4u);
    if (n <= 0 || n > 64) return 0;
    for (int i = 0; i < n; i++) if ((int)fb_be32(t + (uint32_t)i * 0x30u + 0x2Cu) == want_id) *has = 1;
    return n;
}
/* every state-stack request (func_006BF6DC(sm, id), PORT_FAST_BOOT=1): id and caller */
extern "C" void r2x_state_req(uint32_t id, uint32_t lr)
{
    static const int on = port_fastboot_env_on("PORT_FAST_BOOT");
    if (!on) return;
    static int n = 0;
    int has; const int nl = fb_level_list(-1, &has);
    if (n++ < 64) { fprintf(stderr, "[fastboot] state stack %u requested by 0x%08X at %.1f s (level list: %d)\n", id & 0xFFFF, lr, proc_uptime_s(), nl); fflush(stderr); }
}
static void fb_drive_tick(ULONGLONG now)
{
    if (!s_fb_row || s_fb_step < 0 || now < s_fb_next) return;
    enum { CROSS = 0x4000, CIRCLE = 0x2000, START = 0x8, DOWN = 0x40, UP = 0x10 };
    static int sub = 0;
    auto go = [&](int step, ULONGLONG wait) { s_fb_step = step; sub = 0; s_fb_next = now + wait; };
    switch (s_fb_step) {
    case 0:     /* the auto-save notice: Cross */
        if (s_fb_seen_past_notice || s_fb_seen_main) { go(1, 1000); break; }
        if (s_fb_seen_notice) fb_press(CROSS, now);
        s_fb_next = now + 1500; break;
    case 1:     /* intro / Press Start until the main menu (no Start there: that is P2 login) */
        if (s_fb_seen_main) { LOG("fast boot: main menu at %.1f s", proc_uptime_s()); go(2, 1500); break; }
        fb_press(START, now); s_fb_next = now + 2500; break;
    case 2:     /* main menu: Campaign is the first row */
        if (s_fb_seen_campaign) { LOG("fast boot: campaign menu at %.1f s", proc_uptime_s()); go(3, 1200); break; }
        fb_press(CROSS, now); s_fb_next = now + 2500; break;
    case 3: {   /* [Continue Game,] New Game, Load Level, Cinematics (visible items only): Load Level is the one
                   before Cinematics, the last; the screen it opens is checked in case 5 */
        static int target = -1;
        if (sub == 0) {
            if (s_fb_retry == 0 || target < 0)
                target = s_fb_vis_n >= 2 ? s_fb_vis_n - 2 : 1;
            else target = target + s_fb_retry_dir;
            s_fb_retry_dir = 0;
            if (target < 1) {
                LOG("fast boot: STOPPED, Load Level would be Campaign row %d (Continue Game / nothing): nothing else is "
                    "pressed", target + 1);
                s_fb_step = -1; break;
            }
            s_fb_target = target;
            LOG("fast boot: Campaign list: %d visible item(s)%s, selector on row %d, going to row %d (Load Level is "
                "the one before Cinematics)", s_fb_vis_n, s_fb_vis_n < 0 ? " (not seen)" : "", (s_fb_sel < 0 ? 0 : s_fb_sel) + 1,
                target + 1);
            s_fb_cur = s_fb_sel < 0 ? 0 : s_fb_sel;
        }
        if (s_fb_cur < target) { fb_press(DOWN, now); s_fb_cur++; sub++; s_fb_next = now + 600; break; }
        if (s_fb_cur > target) { fb_press(UP, now); s_fb_cur--; sub++; s_fb_next = now + 600; break; }
        go(4, 700); break;
    }
    case 4:
        if (s_fb_sel >= 0 && s_fb_sel != s_fb_target) {
            LOG("fast boot: STOPPED, the selector is on Campaign row %d, not %d: nothing else is pressed", s_fb_sel + 1,
                s_fb_target + 1);
            s_fb_step = -1; break;
        }
        s_fb_screen[0] = 0; s_fb_screen_n = 0;
        fb_press(CROSS, now); go(5, 2500); break;
    case 5:     /* the Load Level screen: levels are Left/Right, the level's checkpoints Up/Down */
        if (sub == 0) {
            if (!s_fb_screen_n || strcmp(s_fb_screen, "CampaignLoad")) {
                const int dir = !strcmp(s_fb_screen, "Cinematics") ? -1 : !strcmp(s_fb_screen, "CampaignDifficulty") ? 1 : 0;
                if (s_fb_screen_n && dir && s_fb_retry < 2) {
                    LOG("fast boot: Campaign row %d opened '%s', not Load Level: Back, then row %d", s_fb_target + 1,
                        s_fb_screen, s_fb_target + dir + 1);
                    s_fb_retry++; s_fb_retry_dir = dir;
                    fb_press(CIRCLE, now); go(3, 2000); break;
                }
                LOG("fast boot: STOPPED, Cross on Campaign row %d opened screen '%s', not Load Level (CampaignLoad); "
                    "nothing else is pressed", s_fb_target + 1, s_fb_screen_n ? s_fb_screen : "(none)");
                s_fb_step = -1; break;
            }
            LOG("fast boot: Load Level screen (Campaign row %d) at %.1f s", s_fb_target + 1, proc_uptime_s());
        }
        if (sub < s_fb_row - 1) { fb_press(DOWN, now); sub++; s_fb_next = now + 450; break; }
        go(6, 700); break;
    case 6:
        fb_press(CROSS, now); go(7, 2000); break;
    case 7: {   /* difficulty: Normal is preselected; PORT_BOOT_DIFFICULTY=casual|hard|superhuman moves the selector */
        const char* dv = getenv("PORT_BOOT_DIFFICULTY");
        const int want = !dv || !*dv ? 1 : !_stricmp(dv, "casual") ? 0 : !_stricmp(dv, "hard") ? 2
                       : !_stricmp(dv, "superhuman") ? 3 : 1;
        if (want < 1 && sub < 1) { fb_press(UP, now); sub++; s_fb_next = now + 600; break; }
        if (want > 1 && sub < want - 1) { fb_press(DOWN, now); sub++; s_fb_next = now + 600; break; }
        fb_press(CROSS, now);
        LOG("fast boot: level picked at %.1f s (Load Level: first level, checkpoint row %d, difficulty row %d)",
            proc_uptime_s(), s_fb_row, want + 1);
        s_fb_step = -1; break;
    }
    }
}
/* R2_MALIKOV_TEX (default 1; 0 = off): Dr. Malikov's uniform. The level shaders.dat materials malikov_upper_bod
 * (tuid 0xABB1A36533CB8176) and malikov_lower_bod (0xF52A6E4733CB81AB) of bay area / badlands / iceland reference
 * 2048x2048 _c/_n/_e textures that are in no game archive (only the 1024x1024 ones with the same art names, used by
 * the hand / badge / shoe materials of the same moby, ship), so the game binds no albedo and the cloth renders
 * black. Each material block is an 884-byte IGHW; before its pointer fixup (func_00645FF4 entry, hook in
 * tools/hooks/r2.json) its texture refs (section 0x5A00 {ref, size} x3, section 0x5D00 refs) and its three GCM
 * headers (section 0x5200) are replaced by the 1024 set's, byte for byte as the hand (upper) / badge (lower)
 * materials carry them. Guest memory only; idempotent. */
static int malikov_tex_on(void)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("R2_MALIKOV_TEX"); on = (e && *e) ? atoi(e) != 0 : 1; }
    return on;
}
static inline uint32_t mk_rd32(const uint8_t* p) { return _byteswap_ulong(*(const uint32_t*)p); }
static inline void mk_wr32(uint8_t* p, uint32_t v) { *(uint32_t*)p = _byteswap_ulong(v); }
extern "C" void r2x_malikov_tex(uint32_t ighw)
{
    if (!vm_base || ighw < 0x10000u || ighw >= 0xE0000000u - 0x400u) return;
    uint8_t* b = vm_base + ighw;
    if (mk_rd32(b) != 0x49474857u || mk_rd32(b + 4) != 0x10001u || mk_rd32(b + 8) != 5u) return;
    if (!malikov_tex_on()) return;
    uint32_t s5a = 0, s5d = 0, s52 = 0;
    for (uint32_t i = 0; i < 5; i++) {
        const uint8_t* e = b + 0x20 + i * 16;
        const uint32_t id = mk_rd32(e), off = mk_rd32(e + 4);
        if (off >= 0x400u) return;
        if (id == 0x5A00) s5a = off; else if (id == 0x5D00) s5d = off; else if (id == 0x5200) s52 = off;
    }
    if (!s5a || !s5d || !s52) return;
    static const uint32_t up[3][2] = { { 0xB00E3962u, 0x155580u }, { 0x3D4033E4u, 0x155580u }, { 0x1EB0E64Du, 0xAAB00u } };
    static const uint32_t lo[3][2] = { { 0x39C265EBu, 0xAAB00u }, { 0x5A3AAF17u, 0x155580u }, { 0x3EA55B0Du, 0xAAB00u } };
    static const uint32_t up_hdr[3][8] = {
        { 0x00000000u, 0x000B8829u, 0x00030101u, 0x80050000u, 0x0000A9E4u, 0x02042000u, 0x04000400u, 0x00100000u },
        { 0x00155580u, 0x000B8829u, 0x00031121u, 0x80050010u, 0x00006AE0u, 0x02062000u, 0x04000400u, 0x00100000u },
        { 0x002AAB00u, 0x000B8629u, 0x00030101u, 0x80050000u, 0x000029E4u, 0x02042000u, 0x04000400u, 0x00100000u } };
    static const uint32_t lo_hdr[3][8] = {
        { 0x00000000u, 0x000B8629u, 0x00030101u, 0x80050000u, 0x0000A9E4u, 0x02042000u, 0x04000400u, 0x00100000u },
        { 0x000AAB00u, 0x000B8829u, 0x00031121u, 0x80050010u, 0x00006AE0u, 0x02062000u, 0x04000400u, 0x00100000u },
        { 0x00200080u, 0x000B8629u, 0x00030101u, 0x80050000u, 0x000029E4u, 0x02042000u, 0x04000400u, 0x00100000u } };
    const uint64_t tuid = ((uint64_t)mk_rd32(b + s5d) << 32) | mk_rd32(b + s5d + 4);
    const uint32_t (*ref)[2], (*hdr)[8];
    if (tuid == 0xABB1A36533CB8176ull) { ref = up; hdr = up_hdr; }
    else if (tuid == 0xF52A6E4733CB81ABull) { ref = lo; hdr = lo_hdr; }
    else return;
    for (int i = 0; i < 3; i++) {
        mk_wr32(b + s5a + i * 8, ref[i][0]);
        mk_wr32(b + s5a + i * 8 + 4, ref[i][1]);
        mk_wr32(b + s5d + 0x10 + i * 4, ref[i][0]);
        for (int k = 0; k < 8; k++) mk_wr32(b + s52 + i * 0x20 + k * 4, hdr[i][k]);
    }
}
/* PORT_BOOT_CHECKPOINT=<name|index> / PORT_BOOT_LEVEL=<name with an anchor checkpoint>: the start is redirected
 * once, at the game's "set the start checkpoint" (func_0012EC44(level, checkpoint), hook in tools/hooks/r2.json),
 * after the menu driver has picked Load Level's first entry (or on the first call without PORT_BOOT_LEVEL).
 * Load Level's "LoadCheckpoint level:cp:difficulty" (func_00272D04) calls it with the ids of the game's level /
 * checkpoint table (func_002C497C: [[TOC-0x7884]-0x8000] = { entries, count }, 0x2508-byte entries { level id,
 * checkpoint count, 0x94-byte checkpoint records, the define_checkpoint name first }): a checkpoint name
 * (e.g. cp_boss_catwalks1) is found there, which also gives its level. Without that table the loaded level's
 * own (func_0012FD60: count at [[TOC-0x7DCC]-0x8000], records at [[TOC-0x7DCC]-0x7FFC]) is searched. The
 * start-up scripts then spawn the hero there (global.lua checkpoint warps). Every call is logged while fast
 * boot is on. */
static uint32_t fb_be32(uint32_t a)
{
    if (!vm_base || a < 0x10000u || a >= 0xE0000000u) return 0;
    return _byteswap_ulong(*(const uint32_t*)(vm_base + a));
}
static void fb_rec_name(uint32_t rec, char* out, size_t n)
{
    out[0] = 0;
    if (!vm_base || rec < 0x10000u || rec >= 0xE0000000u) return;
    const char* s = (const char*)vm_base + rec;
    size_t i = 0;
    for (; i + 1 < n && i < 0x40 && s[i]; i++) out[i] = (s[i] >= 32 && s[i] < 127) ? s[i] : '?';
    out[i] = 0;
}
static int fb_cp_name(uint32_t toc, int idx, char* out, size_t n)
{
    out[0] = 0;
    const uint32_t x = fb_be32(toc - 0x7DCC);
    if (!x) return -1;
    const uint32_t cnt_at = fb_be32(x - 0x8000), recs = fb_be32(x - 0x7FFC);
    if (!cnt_at || !recs) return -1;
    const int cnt = (int)fb_be32(cnt_at);
    if (cnt <= 0 || cnt > 256) return -1;
    if (idx < 0 || idx >= cnt) return cnt;
    fb_rec_name(recs + (uint32_t)idx * 0x94u, out, n);
    return cnt;
}
/* the game's level / checkpoint table: number of levels (-1 = none), entry i's id, checkpoint count, records */
static int fb_lv_count(uint32_t toc, uint32_t* entries)
{
    const uint32_t p = fb_be32(fb_be32(toc - 0x7884) - 0x8000);
    if (!p) return -1;
    *entries = fb_be32(p);
    const int n = (int)fb_be32(p + 4);
    return (*entries && n > 0 && n <= 64) ? n : -1;
}
static int fb_lv_entry(uint32_t entries, int i, uint32_t* id, uint32_t* recs)
{
    const uint32_t e = entries + (uint32_t)i * 0x2508u;
    *id = fb_be32(e); *recs = e + 8;
    const int n = (int)fb_be32(e + 4);
    return (n >= 0 && n <= 64) ? n : 0;
}
/* level id + checkpoint index -> name from the table ("" = not there) */
static void fb_lv_cp_name(uint32_t toc, uint32_t level, int cp, char* out, size_t n)
{
    out[0] = 0;
    uint32_t ents; const int nl = fb_lv_count(toc, &ents);
    for (int i = 0; i < nl; i++) {
        uint32_t id, recs; const int nc = fb_lv_entry(ents, i, &id, &recs);
        if (id == level && cp >= 0 && cp < nc) { fb_rec_name(recs + (uint32_t)cp * 0x94u, out, n); return; }
    }
}
extern "C" uint32_t r2x_boot_checkpoint(uint32_t* level, uint32_t cp, uint32_t toc)
{
    static int done = 0, dumped = 0;
    static const int fb_on = port_fastboot_env_on("PORT_FAST_BOOT");
    if (!fb_on) return cp;   /* release default: one load and branch */
    const char* e = getenv("PORT_BOOT_CHECKPOINT");
    const int want = e && *e && *e != '0';
    const char* anchor = port_fastboot_anchor();
    if (!want && !anchor && !s_fb) return cp;
    char nm[72]; const int cnt = fb_cp_name(toc, (int)cp, nm, sizeof nm);
    char gn[72]; fb_lv_cp_name(toc, *level, (int)cp, gn, sizeof gn);
    fprintf(stderr, "[fastboot] start checkpoint: level %u, checkpoint %d (table: %s; loaded level: %s, %d checkpoints defined)\n",
            *level, (int)cp, gn[0] ? gn : "?", nm[0] ? nm : "?", cnt);
    uint32_t ents; const int nl = fb_lv_count(toc, &ents);
    if (!dumped) {
        dumped = 1;
        fprintf(stderr, "[fastboot] level/checkpoint table: %d levels\n", nl);
        for (int i = 0; i < nl; i++) {
            uint32_t id, recs; const int nc = fb_lv_entry(ents, i, &id, &recs);
            char a0[72], a1[72]; fb_rec_name(recs, a0, sizeof a0); fb_rec_name(recs + (uint32_t)(nc > 0 ? nc - 1 : 0) * 0x94u, a1, sizeof a1);
            fprintf(stderr, "[fastboot]   level %u: %d checkpoints, %s .. %s\n", id, nc, a0[0] ? a0 : "?", a1[0] ? a1 : "?");
            if (getenv("PORT_FAST_BOOT_DUMP"))
                for (int k = 0; k < nc; k++) { char a2[72]; fb_rec_name(recs + (uint32_t)k * 0x94u, a2, sizeof a2); fprintf(stderr, "[fastboot-cp] %u %d %s\n", id, k, a2); }
        }
    }
    if ((!want && !anchor) || done || (s_fb_row && s_fb_step >= 0)) { fflush(stderr); return cp; }
    if (s_fb_direct == 2) { done = 1; fflush(stderr); return cp; }   /* the direct start picked level and checkpoint */
    const int numeric = want && strspn(e, "0123456789") == strlen(e);
    const char* find = (want && !numeric) ? e : anchor;          /* the name that picks the level (and checkpoint) */
    uint32_t to_level = *level; int to = -1, found = 0;
    if (find) {
        for (int i = 0; i < nl && !found; i++) {
            uint32_t id, recs; const int nc = fb_lv_entry(ents, i, &id, &recs);
            for (int k = 0; k < nc; k++) {
                char n2[72]; fb_rec_name(recs + (uint32_t)k * 0x94u, n2, sizeof n2);
                if (!_stricmp(n2, find)) { to_level = id; to = (find == e) ? k : 0; found = 1; break; }
            }
        }
        if (!found && find == e) {                                /* not in the table: the loaded level's own */
            for (int i = 0; i < cnt && i < 256; i++) {
                char n2[72]; fb_cp_name(toc, i, n2, sizeof n2);
                if (!_stricmp(n2, e)) { to = i; found = 1; break; }
            }
        }
        if (!found) {
            fprintf(stderr, "[fastboot] %s=%s: no level has that checkpoint (%d levels in the table), start unchanged\n",
                    find == e ? "PORT_BOOT_CHECKPOINT" : "PORT_BOOT_LEVEL anchor", find, nl);
            if (s_fb_direct == 2) done = 1;                                /* only the first start is redirected */
            fflush(stderr); return cp;
        }
    }
    if (numeric) to = atoi(e);
    if (to < 0) to = (int)cp;
    done = 1;
    fb_lv_cp_name(toc, to_level, to, gn, sizeof gn);
    if (!gn[0] && to_level == *level) fb_cp_name(toc, to, gn, sizeof gn);
    fprintf(stderr, "[fastboot] start redirected: level %u checkpoint %d (%s) instead of level %u checkpoint %d\n",
            to_level, to, gn[0] ? gn : "?", *level, (int)cp);
    fflush(stderr);
    *level = to_level;
    return (uint32_t)to;
}
/* PORT_BOOT_LEVEL straight from boot (port_fastboot.h): start-up's first request for the front-end state stack
 * (func_006BF6DC(sm, 9), hook in tools/hooks/r2.json) becomes the game's own start of a level and checkpoint
 * (func_0012EC44, as Load Level calls it; that hook then applies PORT_BOOT_CHECKPOINT). The level is found in the
 * level/checkpoint table by its anchor checkpoint (a checkpoint row number = iceland). 1 = call it with *level/*cp. */
/* the title's request for the front end (after Press Start): the direct start's fallback (and PORT_FAST_BOOT_AT=9) */
extern "C" int r2x_direct_at(uint32_t id)
{
    return s_fb_direct == 1 && (id & 0xFFFF) == 9;
}
extern "C" int r2x_boot_direct(uint32_t* level, uint32_t* cp, uint32_t toc)
;
/* right after the boot state's enter (func_002C8F4C) has loaded the global data with the level list: the level starts
 * there, before the auto-save notice, the epilepsy warning and the title (PORT_FAST_BOOT_AT=9: at the title instead) */
extern "C" int r2x_direct_early(uint32_t* level, uint32_t* cp, uint32_t toc)
{
    static const int at9 = [] { const char* v = getenv("PORT_FAST_BOOT_AT"); return v && atoi(v) == 9; }();
    if (s_fb_direct != 1 || at9 || s_fb_early_tried) return 0;
    s_fb_early_tried = 1;
    const char* an = port_fastboot_anchor();
    int has; const int nl = fb_level_list(an ? port_fastboot_level_id() : 0, &has);
    if (!has) { fprintf(stderr, "[fastboot] early start not possible (level list: %d entries): starting at the title instead\n", nl); fflush(stderr); return 0; }
    return r2x_boot_direct(level, cp, toc);
}
/* PORT_BOOT_CHECKPOINT for the direct start: a name (port_fastboot_cps: also picks the level) or an index */
static void fb_direct_cp(uint32_t* level, uint32_t* cp)
{
    const char* e = getenv("PORT_BOOT_CHECKPOINT");
    if (!e || !*e || !strcmp(e, "0")) return;
    if (strspn(e, "0123456789") == strlen(e)) {
        *cp = (uint32_t)atoi(e);
        fprintf(stderr, "[fastboot] PORT_BOOT_CHECKPOINT=%s: checkpoint %u of level %u\n", e, *cp, *level);
    } else if (const port_fastboot_cp* c = port_fastboot_find_cp(e)) {
        *level = (uint32_t)c->level; *cp = (uint32_t)c->index;
        fprintf(stderr, "[fastboot] PORT_BOOT_CHECKPOINT=%s: level %d checkpoint %d\n", e, c->level, c->index);
    } else fprintf(stderr, "[fastboot] PORT_BOOT_CHECKPOINT=%s: no such checkpoint (names: docs/SETTINGS.md), level start kept\n", e);
}
extern "C" int r2x_boot_direct(uint32_t* level, uint32_t* cp, uint32_t toc)
{
    static int done = 0;
    if (done || !port_fastboot_direct()) return 0;
    done = 1;
    const char* an = port_fastboot_anchor();
    const int row = port_fastboot_row();
    const char* find = an ? an : "s00_ic_vtol_hv";            /* iceland's first checkpoint */
    uint32_t ents; const int nl = fb_lv_count(toc, &ents);
    for (int i = 0; i < nl; i++) {
        uint32_t id, recs; const int nc = fb_lv_entry(ents, i, &id, &recs);
        for (int k = 0; k < nc; k++) {
            char n2[72]; fb_rec_name(recs + (uint32_t)k * 0x94u, n2, sizeof n2);
            if (_stricmp(n2, find)) continue;
            *level = id;
            *cp = an ? 0u : (uint32_t)(row - 1 < nc ? row - 1 : 0);
            const char* dv = getenv("PORT_BOOT_DIFFICULTY");
            const int dif = !dv || !*dv ? -1 : !_stricmp(dv, "casual") ? 0 : !_stricmp(dv, "normal") ? 2
                          : !_stricmp(dv, "hard") ? 3 : !_stricmp(dv, "superhuman") ? 4 : -1;
            if (dif >= 0 && vm_base) *(volatile uint32_t*)(vm_base + 0x00DEF0F4u) = _byteswap_ulong((uint32_t)dif);
            fb_direct_cp(level, cp);
            fprintf(stderr, "[fastboot] direct start at %.1f s: no front end, level %u checkpoint %u (%s)%s%s\n",
                    proc_uptime_s(), *level, *cp, find, dif >= 0 ? ", difficulty " : "", dif >= 0 ? dv : "");
            fflush(stderr);
            s_fb_direct = 2;
            return 1;
        }
    }
    if (nl < 1) {                                             /* not loaded yet at the title: the known id */
        const int id = an ? port_fastboot_level_id() : 0;
        if (id >= 0) {
            *level = (uint32_t)id; *cp = an ? 0u : (uint32_t)(row - 1);
            const char* dv = getenv("PORT_BOOT_DIFFICULTY");
            const int dif = !dv || !*dv ? -1 : !_stricmp(dv, "casual") ? 0 : !_stricmp(dv, "normal") ? 2
                          : !_stricmp(dv, "hard") ? 3 : !_stricmp(dv, "superhuman") ? 4 : -1;
            if (dif >= 0 && vm_base) *(volatile uint32_t*)(vm_base + 0x00DEF0F4u) = _byteswap_ulong((uint32_t)dif);
            fb_direct_cp(level, cp);
            fprintf(stderr, "[fastboot] direct start at %.1f s: no front end, level %u checkpoint %u%s%s\n", proc_uptime_s(), *level, *cp, dif >= 0 ? ", difficulty " : "", dif >= 0 ? dv : "");
            fflush(stderr);
            s_fb_direct = 2;
            return 1;
        }
    }
    fprintf(stderr, "[fastboot] direct start: %s not found in the level/checkpoint table (%d levels): front end kept\n", find, nl);
    fflush(stderr);
    return 0;
}
/* R2_FREECAM=1 (opt-in): photo mode flies a free camera (r2_patches.cpp r2_freecam_hook) instead of pausing:
 * the game keeps drawing with its clock frozen (g_r2_freecam), our keys move the camera. */
static int s_freecam = 0;
extern "C" volatile int g_r2_freecam;
extern "C" void r2_freecam_input(double right, double up, double fwd, double dyaw, double dpitch);
static volatile LONG s_photo_req = 0;   /* debug console "freecam toggle": F7 without focus */
extern "C" void r2_photo_toggle_request(void) { InterlockedExchange(&s_photo_req, 1); }
static void freecam_tick(int focused)
{
    static ULONGLONG last = 0; static POINT cur0; static int drag = 0;
    const ULONGLONG t = GetTickCount64();
    double dt = last ? (double)(t - last) / 1000.0 : 0.0; last = t;
    if (dt > 0.1) dt = 0.1;
    if (!g_r2_freecam || !focused) { drag = 0; return; }
    auto k = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    double sp = 4.0 * dt, rot = 1.6 * dt;   /* m/s, rad/s */
    if (k(VK_SHIFT)) { sp *= 5.0; rot *= 2.0; }
    if (k(VK_CONTROL)) { sp *= 0.2; rot *= 0.3; }
    const double fwd = (k('W') ? 1 : 0) - (k('S') ? 1 : 0), right = (k('D') ? 1 : 0) - (k('A') ? 1 : 0),
                 up = (k('E') ? 1 : 0) - (k('Q') ? 1 : 0);
    double dyaw = ((k(VK_RIGHT) ? 1 : 0) - (k(VK_LEFT) ? 1 : 0)) * rot, dpitch = ((k(VK_DOWN) ? 1 : 0) - (k(VK_UP) ? 1 : 0)) * rot;   /* + = look down */
    if (k(VK_RBUTTON)) {
        POINT p; GetCursorPos(&p);
        if (drag) { dyaw += (p.x - cur0.x) * 0.003; dpitch += (p.y - cur0.y) * 0.003; SetCursorPos(cur0.x, cur0.y); }
        else { cur0 = p; drag = 1; }
    } else drag = 0;
    if (fwd || right || up || dyaw || dpitch) r2_freecam_input(right * sp, up * sp, fwd * sp, dyaw, dpitch);
}

/* R2_PHOTO_HIDE_HUD: 1 = enabled, 2 = enabled and photo mode on (VKR2FrameGen.cpp r2fg_photo_source) */
extern "C" { volatile int g_port_photo_hud = 0; }
static void init_once(void)
{
    if (s_init) return;
    s_init = 1;
    opts_init();
    for (auto& o : s_opts) if (o.live) o.live(o.ch[o.run].value);   /* apply the start-up values */
    s_photo_allowed = envi("PHOTO", 1) != 0;
    s_freecam = s_photo_allowed && envi("FREECAM", 0) != 0;
    if (s_freecam) LOG("photo mode: free camera on (R2_FREECAM=1): WASD / Q E move, right mouse button + mouse or arrow keys look, Shift fast, Ctrl slow");
    s_photo_hide = s_photo_allowed && envi("PHOTO_HIDE_HUD", 1) != 0;
    g_port_photo_hud = s_photo_hide ? 1 : 0;
    if (envi("DISCORD", 0)) { HANDLE t = CreateThread(NULL, 0, discord_thread, NULL, 0, NULL); if (t) CloseHandle(t); }
    s_bench = envi("BENCH", 0) != 0;
    if (s_bench) {
        bench_parse();
        s_bench_secs = std::max(5.0, atof(envs("BENCH_SECONDS", "60").c_str()));
        s_bench_settle = std::max(0.0, atof(envs("BENCH_SETTLE", "10").c_str()));
        s_bench_t0 = now_s() - proc_uptime_s();  /* the script is timed from process start */
        LOG("benchmark mode: %zu steps, then %.0f s", s_bench_steps.size(), s_bench_secs);
    }
    { const char* fb = getenv("PORT_FAST_BOOT"); const char* lv = getenv("PORT_BOOT_LEVEL");
      const char* fc = getenv("PORT_FAST_BOOT_CUTSCENES");
      s_fb = fb && *fb && *fb != '0'; (void)lv;   /* PORT_BOOT_LEVEL etc. only with PORT_FAST_BOOT=1 */
      s_fb_cut = fc && *fc && *fc != '0';
      const char* tr = getenv("PORT_FAST_BOOT_TRACE");
      if (!port_fastboot_direct() && (s_fb_row = port_fastboot_row()) != 0) s_fb_trace = 1;   /* menu driver */
      if (port_fastboot_direct()) { s_fb_direct = 1; s_fb_trace = 1; }
      if (tr && *tr && *tr != '0') s_fb_trace = 2;
      if (s_fb_cut) { s_cut_skip = 1; s_cut_skip_all = 1; LOG("fast boot: story movies are skipped (PORT_FAST_BOOT_CUTSCENES=1)"); } }
    LOG("extras: F9 / PC menu -> More PC Options; photo mode %s (F7);     cutscene skip %s (unwatched too: %s); crosshair %d; pause on pad loss %s",
            s_photo_allowed ? "on" : "off", s_cut_skip ? "on" : "off", s_cut_skip_all ? "yes" : "no", s_crosshair, s_disc_pause_on ? "on" : "off");
    if (skip_test_unseen()) LOG("PORT_SKIP_TEST_UNSEEN=1: test mode, every movie's skip check answers \"not watched\" (unless Skip unwatched movies overrides it)");
}
/* Skip unwatched movies. The game's movie update (func_002CAD1C) skips a movie when the skip
 * button is pressed and is_fmv_seen(fmv_index(name)) (func_002AB8EC; profile bitfield, set by
 * func_002AB968 when a movie ends) says it was watched. The hook in tools/hooks/r2.json passes
 * that answer through here, at that one call only (the Cinematics menu's unlock list keeps the
 * real bits). It is turned into "watched" only while the hold above is pulsing (so never in
 * gameplay: the look guard applies) and both options are on. The game then takes its own skip
 * path, the same one as for a watched movie, and marks the movie watched as it ends. */
extern "C" uint64_t r2x_movie_seen(uint64_t seen)
{
    /* PORT_SKIP_TEST_UNSEEN=1 (test only): every movie answers "not watched" here, so the override
     * below can be tested on a profile that has seen them all. Only this check's answer changes: the
     * game still marks movies watched as before (func_002AB968). */
    if (skip_test_unseen()) {
        static ULONGLONG told = (ULONGLONG)-1;
        if (told != s_movie_t0) { told = s_movie_t0; LOG("skip test: movie forced to unwatched (game said %s)", (seen & 0xFF) ? "watched" : "not watched"); }
        seen = 0;
    }
    const ULONGLONG f = s_skip_fire_ms;
    if (!s_cut_skip || s_movie_slot < 0 || !f || GetTickCount64() - f > 300) return seen;
    if (seen & 0xFF) {
        if (!s_skip_mech) { s_skip_mech = 1; LOG("movie skip: already watched, the game skips it"); }
        return seen;
    }
    if (!s_cut_skip_all) {
        if (s_skip_mech != -1) { s_skip_mech = -1; LOG("movie skip: not watched yet and Skip unwatched movies is off"); }
        return seen;
    }
    if (s_skip_mech != 2) { s_skip_mech = 2; LOG("movie skip: not watched yet, watched-check overridden (func_002CAD1C @ 0x002CAFC8)"); }
    return 1;
}
/* Level-script log. The game's scripts define prt = screen_out (a Lua native, func_000CEAA8),
 * whose print (func_0002C648) is compiled out of the retail EBOOT. Its progress messages
 * ("cp elevator 1 trig", "is_dead(S07_POD_ALLZMB)", "ELEVATOR AT SECOND NODE", ...) say which
 * step of a level script last ran, so a stuck objective can be placed. The hook in
 * tools/hooks/r2.json passes the string (lua_tolstring's result) here: one "[lua]" line each.
 * R2_LUA_LOG (default 0; 1 = on). Bounded: a repeat of the previous line is counted, not
 * printed; at most 20 lines a second; 5000 lines a run. */
extern "C" int r2x_holar_prt(const char* msg);   /* r2_holar.cpp: [holar-assist] lines */
extern "C" void r2x_lua_prt(uint64_t ea)
{
    static int on = -1;
    if (on < 0) { const char* e = getenv("R2_LUA_LOG"); on = e && *e && *e != '0' && _stricmp(e, "off"); }
    const uint32_t a = (uint32_t)ea;
    if (!vm_base || a < 0x10000u || a >= 0xE0000000u) return;
    char msg[160]; size_t n = 0;
    const char* s = (const char*)vm_base + a;
    while (n < sizeof msg - 1 && s[n]) { const char c = s[n]; msg[n++] = (c >= 32 && c < 127) ? c : '?'; }
    msg[n] = 0;
    if (r2x_holar_prt(msg)) return;
    if (!on) return;
    static std::mutex mu; std::lock_guard<std::mutex> lk(mu);
    static char last[160] = ""; static unsigned rep = 0, total = 0, in_sec = 0; static ULONGLONG sec = 0;
    if (total >= 5000) return;
    if (!strcmp(msg, last)) { rep++; return; }
    const ULONGLONG now = GetTickCount64();
    if (now - sec >= 1000) { sec = now; in_sec = 0; }
    if (in_sec >= 20) return;
    in_sec++;
    if (rep) fprintf(stderr, "[lua] (previous line %u more times)\n", rep);
    rep = 0; strcpy(last, msg);
    fprintf(stderr, "[lua] %s\n", msg);
    if (++total == 5000) fprintf(stderr, "[lua] 5000 lines: R2_LUA_LOG stops here for this run\n");
}
static int s_want_pause = 0;
extern "C" int r2x_want_pause(void) { return s_want_pause; }
/* controls.txt binds this key to something (a game action, or a port key such as mouse_release_key):
 * then Ctrl+<key> would press that too, so the cheat key is not used. */
static bool cheat_key_bound(const char* key)
{
    std::vector<std::string> lines;
    read_lines("controls.txt", lines);
    for (std::string l : lines) {
        const size_t h = l.find('#'); if (h != std::string::npos) l = l.substr(0, h);
        const size_t eq = l.find('='); if (eq == std::string::npos) continue;
        char k[64] = {}, v[64] = {};
        if (sscanf(l.substr(0, eq).c_str(), " %63s", k) != 1) continue;
        sscanf(l.substr(eq + 1).c_str(), " %63s", v);
        const size_t kl = strlen(k);
        if (!_stricmp(k, key) || (kl > 4 && !_stricmp(k + kl - 4, "_key") && !_stricmp(v, key))) return true;
    }
    return false;
}
/* the F9 row of a cheat follows a hotkey toggle (shown and saved like a menu change) */
static void cheat_row_sync(const char* ini, int on)
{
    const int i = pcx_opt_find(ini);
    if (i < 0) return;
    XOpt& o = s_opts[i];
    for (size_t k = 0; k < o.ch.size(); k++)
        if (o.ch[k].value == (on ? "1" : "")) { o.sel = o.run = (int)k; ini_set(o.ini, o.ch[k].value); bat_set(o.env, o.ch[k].value); }
}
/* Ctrl+F1 God mode, Ctrl+F2 Infinite ammo and grenades (r2_cheats.cpp); only with the Cheat hotkeys row on */
static void cheat_key(int which, const char* key)
{
    const char* name = which ? "Infinite ammo and grenades" : "God mode";
    char t[128];
    if (cheat_key_bound(key)) {
        snprintf(t, sizeof t, "Ctrl+%s does nothing: %s is bound in controls.txt", key, key);
        r2pf_hint("Cheat", t, 3500);
        LOG("cheat: Ctrl+%s ignored, %s is bound in controls.txt", key, key);
        return;
    }
    const int on = which ? r2_cheat_set(1, !g_r2_cheat_ammo) : r2_cheat_set(0, -1);
    if (on < 0) { r2pf_hint("Cheat", on == -2 ? "Cheats are off while online (PORT_ONLINE)" : "Cheats are off in a benchmark run", 2500); return; }
    if (which) r2_cheat_set(2, on);
    if (which) { cheat_row_sync("cheat_ammo", on); cheat_row_sync("cheat_grenades", on); }
    else cheat_row_sync("cheat_god", on);
    snprintf(t, sizeof t, "%s %s (trophies off until you restart the game)", name, on ? "ON" : "OFF");
    r2pf_hint("Cheat", t, 3500);
    LOG("cheat: %s %s", name, on ? "on" : "off");
}
extern "C" void r2x_ui_tick(void* hwnd_, int focused, int other_prompt)
{
    HWND hwnd = (HWND)hwnd_;
    s_game = hwnd;
    init_once();
    const ULONGLONG now = GetTickCount64();
    bench_tick(hwnd);
    if (!s_bench) fb_drive_tick(now);
    fb_direct_tick(now);
    bench_key_tick(focused, other_prompt);

    /* F9: the extras menu directly; F10 -> More PC Options opens it from the PC menu */
    { static int was = 0; const int d = focused && (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
      if (d && !was && !s_open && !other_prompt && !s_photo_on) r2x_open_menu();
      was = d; }
    /* cheat hotkeys (opt-in): plain Ctrl (no Shift / Alt), not in photo mode, the port's menus or another
       prompt (r2_cheats.cpp refuses in a benchmark run and online) */
    { const int ctrl = focused && s_cheat_keys && (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0
                       && !(GetAsyncKeyState(VK_SHIFT) & 0x8000) && !(GetAsyncKeyState(VK_MENU) & 0x8000);
      static int was1 = 0, was2 = 0;
      const int d1 = ctrl && (GetAsyncKeyState(VK_F1) & 0x8000) != 0;
      const int d2 = ctrl && (GetAsyncKeyState(VK_F2) & 0x8000) != 0;
      const int ok = !s_open && !s_release && !other_prompt && !s_photo_on;
      if (d1 && !was1 && ok) cheat_key(0, "F1");
      if (d2 && !was2 && ok) cheat_key(1, "F2");
      was1 = d1; was2 = d2; }
    /* R2_BLOOM_CAPTURE (main.cpp r2_visual_test_env): Ctrl+F8 names the next pass-dump window via its trigger file */
    { static const char* trig = getenv("R2_BLOOM_CAPTURE") ? getenv("RSX_ENGINE_PASS_DUMP_TRIGGER") : NULL;
      static int was = 0, n = 0;
      const int d = trig && focused && (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 && (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
      if (d && !was) {
          const char* fps = getenv("R2_FPS");
          char name[64], t[128];
          snprintf(name, sizeof name, "fps%s_%d", fps && *fps ? fps : "default", ++n);
          if (FILE* f = fopen(trig, "wb")) { fputs(name, f); fclose(f); }
          snprintf(t, sizeof t, "Capturing render passes into logs\\bloomcap\\%s", name);
          r2pf_hint("Bloom capture", t, 2500);
          LOG("bloom capture: %s", name);
      }
      was = d; }
    if (s_open) menu_tick(focused);
    else if (s_release) {                        /* hold the game's input until the closing key is let go */
        if (!(read_input(focused) & (IN_YES | IN_NO | IN_F10))) { s_release = 0; g_port_ui_modal = 0; }
        else g_port_ui_modal = 1;
    }

    /* photo mode */
    { static int was = 0; const int d = focused && (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
      const int req = InterlockedExchange(&s_photo_req, 0) != 0;
      if (((d && !was) || req) && s_photo_allowed && !s_open && !other_prompt) {
          s_photo_on = !s_photo_on;
          g_r2_freecam = s_photo_on && s_freecam;
          static int ov_was = 0;
          if (s_photo_on) { ov_was = r2pf_overlay_get(); r2pf_overlay_set(0); s_msg1 = L"Photo mode";
                            s_msg2 = s_freecam ? L"WASD / Q E move, right mouse look, Shift fast, F12 screenshot, F7 back" : L"F12 screenshot    F7 back to the game";
                            ov_show(2); s_photo_ov = 1; LOG("photo mode on%s", s_freecam ? " (free camera)" : ""); }
          else { r2pf_overlay_set(ov_was); ov_hide(); s_photo_ov = 0; s_release = 1; LOG("photo mode off"); }
      }
      was = d;
      if (s_photo_hide) g_port_photo_hud = s_photo_on ? 2 : 1; }
    /* the note fades after 2 s so it is not in the way (screenshots never include it) */
    { static ULONGLONG t_on = 0;
      if (s_photo_on && s_photo_ov) { if (!t_on) t_on = now; if (now - t_on > 2000) { ov_hide(); s_photo_ov = 0; } }
      if (!s_photo_on) t_on = 0; }
    freecam_tick(focused);

    /* pause when the controller in use goes away */
    { int conn = 0; xi_raw(&conn);
      static int was_conn = -1;
      if (was_conn == 1 && !conn && s_disc_pause_on && !s_open && !s_photo_on && !s_bench) {
          s_disc_paused = 1; s_msg1 = L"Controller disconnected"; s_msg2 = L"Reconnect it, or press Enter to continue";
          ov_show(1); LOG("controller lost: paused");
      }
      if (s_disc_paused && (conn || (focused && (GetAsyncKeyState(VK_RETURN) & 0x8000)))) {
          s_disc_paused = 0; s_release = 1; if (!s_open) ov_hide(); LOG("controller pause ended");
      }
      was_conn = conn; }

    /* hold to skip a pre-rendered movie (with PORT_MOVIE_TRACK on: never while the on-foot look code
     * runs, so a leaked movie handle cannot turn a held A into Start presses in play) */
    static ULONGLONG skip_held_since = 0;
    if (s_cut_skip && s_movie_slot >= 0 && !s_open &&
        !(movie_track() && g_r2_look_ms && now - g_r2_look_ms < 250)) {
        static ULONGLONG told = 0;
        ULONGLONG& held_since = skip_held_since;
        const WORD b = xi_raw(NULL);
        const int held = s_fb_cut || (focused && ((GetAsyncKeyState(VK_SPACE) & 0x8000) || (GetAsyncKeyState(VK_RETURN) & 0x8000))) ||
                         (b & (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_START));
        if (told != s_movie_t0 && now - s_movie_t0 > 500) { told = s_movie_t0; if (skip_hint_on()) r2pf_hint("Cutscene", "Hold Space / A to skip", 4000); }
        if (!held) held_since = 0;
        else if (!held_since) held_since = now;
        else if (now - held_since >= 1000) {
            s_skip_fire_ms = now;
            /* issue #6: A = Cross and Menu = Start (and Space / Enter = Cross in menus) are the held
             * button itself, so a pulse of the same button had no press edge. While skipping, Cross
             * and Start read as released between pulses. PORT_SKIP_CLEAR=0: the old OR-only pulses. */
            static int clear_on = -1;
            if (clear_on < 0) { const char* e = getenv("PORT_SKIP_CLEAR"); clear_on = (e && *e) ? atoi(e) != 0 : 1; }
            const int pulse = (now - held_since) % 400 < 120;
            if (pulse || clear_on) {
                g_pad_inj_sticks = 0x80808080u;
                g_pad_inj_clear = clear_on ? 0x4008u /* CROSS | START */ : 0;
                g_pad_inj_btn = !pulse ? 0 : ((now - held_since) / 400) & 1 ? 0x4000u /* CROSS */ : 0x0008u /* START */;
                g_pad_inj_until = now + (pulse ? 80 : 30);
            }
            static ULONGLONG logged = 0;
            if (logged != s_movie_t0) { logged = s_movie_t0; LOG("movie skip: held 1 s, pulsing Start / Cross"); }
            /* the override was used but the movie is still open well after: say so (no other way to end it) */
            static ULONGLONG warned = 0;
            if (s_skip_mech == 2 && warned != s_movie_t0 && now - held_since > 5000) {
                warned = s_movie_t0; LOG("movie skip: watched-check overridden 4 s ago, movie still open");
            }
        }
    }
    else if (movie_track()) skip_held_since = 0;   /* no movie / guard blocked: the next movie needs a fresh 1 s hold */

    const int on_foot = g_r2_look_ms && now - g_r2_look_ms < 250;
    if (s_fb && on_foot) {
        static int told_fb = 0;
        if (!told_fb) {
            told_fb = 1; s_fb_play = now_s();
            std::string lv; { std::lock_guard<std::mutex> g(s_lvl_mu); lv = s_level; }
            fprintf(stderr, "[fastboot] gameplay: level %s, %.1f s after start\n", lv.empty() ? "?" : lv.c_str(), proc_uptime_s());
            fflush(stderr);
        }
    }
    crosshair_tick(s_crosshair && focused && on_foot && !s_open && !s_photo_on && !other_prompt);

    ov_follow();
    s_want_pause = s_open || (s_photo_on && !g_r2_freecam) || s_disc_paused;
    /* the game gets no input while any of ours is up; released once, when they all end */
    { static int held = 0;
      if (s_open || s_release || s_photo_on || s_disc_paused) { g_port_ui_modal = 1; held = 1; }
      else if (held) { held = 0; if (!other_prompt) g_port_ui_modal = 0; } }
}

/* registered before main(); callbacks run once the game does */
static struct PcExtraInit {
    PcExtraInit()
    {
        xmap_load();
        g_port_xi_hook = xi_hook;
        g_port_file_open_cb = file_open_cb;
        g_port_file_close_cb = file_close_cb;
    }
} s_pcextra_init;
