/* Resistance 2 PC port: "Number keys pick weapons" (PORT_WEAPON_KEYS=1, off by
 * default; launcher Controls > PC REMASTER and the F9 menu). Key 1 picks the
 * first weapon slot, key 2 the second. While it is on, controls.txt bindings on
 * the keys 1 and 2 are dropped (cellPad.c kbm_load, logged). Grenade selection
 * by number is not done (the grenade type stays on its own key / d-pad up).
 *
 * The game's own switch path (BCES00226 1.00), single-player "two weapon scheme"
 * (byte player+0x3CBD != 0, string "TwoWeaponScheme"):
 *   player+0xAB0  handle of the weapon held, +0xAB4 the other slot's handle
 *   player+0xABC / +0xAC0  temporary override weapon (handle / word flag)
 *   player+0x9A0  equipped handle, written by the equip routine func_0010EB8C
 *                 (player, moby, -1, 0); with the new weapon == [AB4] it swaps
 *                 AB0 / AB4 (what Triangle does via func_00114254)
 *   player+0x3E2C pending weapon handle: func_000E832C(player, moby) stores
 *                 [moby+0x44] there; func_00114574 (per-frame hero update, OPD
 *                 0x00D77738) consumes it with the game's own checks: waits while
 *                 the held weapon's state (+0x240) is 0x12 / 0x14, then calls
 *                 func_0010EB8C(player, moby, -1, 0) and clears it
 *   func_001001BC(player) = weapon moby held now (vehicle / override aware),
 *   func_000641F4(&handle) = moby of a handle, func_00A7E2B0(moby) = the weapon
 *   can be selected (the same test func_00114254 makes before a swap).
 * A key press only sets the pending weapon through func_000E832C; the game does
 * the swap. The slot order (which weapon is "1") is kept here: the two weapons
 * as first seen, a picked-up weapon taking the place of the one it replaced.
 * Off in wheel mode (3CBD == 0), in a vehicle / turret, and outside play.
 *
 * PORT_WEAPON_KEYS_TEST=1 (diagnostic; also works in an R2_BENCH run): asks for
 * slot 1 / slot 2 in turn every 4 s and logs every change of the held weapon.
 * Runs from r2_cheats_frame (main thread, top of the frame limiter func_00635D28). */
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ppu_recomp.h"
#ifdef _WIN32
#include <windows.h>
#endif

extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" volatile unsigned long long g_r2_hero_ms;     /* stubs.cpp: a hero update ran (in play, not paused) */
extern "C" volatile int g_port_ui_modal;                 /* cellPad.c */
extern "C" void cellpad_reload_controls(void);           /* cellPad.c */
extern "C" int r2x_menu_open(void);                      /* r2_pcextra.cpp: F9 menu */

static int env_on(const char* n) { const char* e = getenv(n); return e && *e && strcmp(e, "0") != 0; }
extern "C" volatile int g_r2_weapon_keys = -1;           /* -1 = read PORT_WEAPON_KEYS */

static const uint64_t R2_TOC = 0x00DED008ULL;
static uint64_t gcall(ppu_context* c, void (*f)(ppu_context*), uint64_t a, uint64_t b = 0)
{
    c->gpr[2] = R2_TOC;
    c->gpr[3] = a; c->gpr[4] = b;
    c->lr = 0x00635D28ULL;
    f(c);
    while (g_trampoline_fn) { void (*tf)(void*) = g_trampoline_fn; g_trampoline_fn = 0; tf((void*)c); }
    return c->gpr[3] & 0xFFFFFFFFull;
}

/* F9 row / launcher: on 1 / 0; keys 1 and 2 go back to controls.txt when off */
extern "C" void r2_weapon_keys_set(int on)
{
    on = on ? 1 : 0;
    if (g_r2_weapon_keys == on) return;
    _putenv_s("PORT_WEAPON_KEYS", on ? "1" : "");
    g_r2_weapon_keys = on;
    cellpad_reload_controls();
    fprintf(stderr, "[wkeys] number keys pick weapons: %s\n", on ? "on (keys 1 / 2 = weapon slots)" : "off (keys 1 / 2 as in controls.txt)");
}

static uint32_t s_player = 0, s_slot[2] = { 0, 0 };
static int wtype(ppu_context* c, uint32_t moby)
{
    const uint32_t w = moby ? (uint32_t)gcall(c, func_0018C464, moby) : 0;
    return w ? (int)vm_read16(w + 0x31C) : -1;
}
/* the slot order: a weapon that is new takes the place of the one that has gone */
static void track_slots(uint32_t a, uint32_t b)
{
    const uint32_t cur[2] = { a, b };
    if (!s_slot[0] && !s_slot[1]) { s_slot[0] = a; s_slot[1] = b; return; }
    for (int i = 0; i < 2; i++) {
        const uint32_t h = cur[i];
        if (!h || h == s_slot[0] || h == s_slot[1]) continue;
        int k = -1;
        for (int j = 0; j < 2 && k < 0; j++) if (!s_slot[j] || (s_slot[j] != a && s_slot[j] != b)) k = j;
        if (k < 0) { s_slot[0] = a; s_slot[1] = b; return; }
        s_slot[k] = h;
    }
}
/* slot n (0 / 1): set the game's pending weapon. 1 = asked, 0 = nothing to do. */
static int request(ppu_context* c, uint32_t player, int n, const char** why)
{
    const uint32_t h = s_slot[n], held = vm_read32(player + 0xAB0), other = vm_read32(player + 0xAB4);
    if (!h) { *why = "slot empty"; return 0; }
    if (h == held) { *why = "already held"; return 0; }
    if (h != other) { *why = "not in the inventory"; return 0; }
    if (vm_read32(player + 0x3E2C)) { *why = "a switch is already pending"; return 0; }
    const uint32_t moby = (uint32_t)gcall(c, func_000641F4, player + 0xAB4);
    if (!moby) { *why = "stale handle"; return 0; }
    if (!(gcall(c, func_00A7E2B0, moby) & 0xFF)) { *why = "the game says it can't be selected"; return 0; }
    gcall(c, func_000E832C, player, moby);
    *why = "";
    return 1;
}

static int key_down(int vk)
{
#ifdef _WIN32
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
#else
    (void)vk; return 0;
#endif
}
static int focused(void)
{
#ifdef _WIN32
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    return fg && pid == GetCurrentProcessId();
#else
    return 0;
#endif
}
static unsigned long long now_ms(void)
{
#ifdef _WIN32
    return GetTickCount64();
#else
    return 0;
#endif
}

extern "C" void r2_weapon_keys_frame(ppu_context* ctx)
{
    static int test = -1, nokb = -1;
    if (g_r2_weapon_keys < 0) {
        g_r2_weapon_keys = env_on("PORT_WEAPON_KEYS");
        if (g_r2_weapon_keys) fprintf(stderr, "[wkeys] number keys pick weapons: on (keys 1 / 2 = weapon slots)\n");
    }
    if (test < 0) { test = env_on("PORT_WEAPON_KEYS_TEST"); nokb = env_on("PAD_NO_KEYBOARD");
                    if (test) fprintf(stderr, "[wkeys] self-test: slot 1 / slot 2 in turn every 4 s\n"); }
    if (!g_r2_weapon_keys && !test) return;
    if (g_trampoline_fn) return;

    static int was[2] = { 0, 0 };
    int edge[2] = { 0, 0 };
    const unsigned long long t = now_ms();
    const int in_play = g_r2_hero_ms && t - g_r2_hero_ms < 300;
    if (g_r2_weapon_keys && !nokb) {
        const int ok = in_play && !g_port_ui_modal && !r2x_menu_open() && focused();
        for (int i = 0; i < 2; i++) {
            const int d = ok && key_down('1' + i);
            edge[i] = d && !was[i];
            was[i] = d;
        }
    }
    static unsigned long long t_test = 0;
    static int test_next = 1;
    if (test) {   /* diagnostic: not tied to the hero update (a scripted start has none) */
        static int ip_was = -1;
        if (in_play != ip_was) { ip_was = in_play; fprintf(stderr, "[wkeys] in play: %d\n", in_play); }
        if (!t_test) t_test = t + 4000;
        else if (t >= t_test) { t_test = t + 4000; edge[test_next] = 1; test_next ^= 1; }
    }
    if (!edge[0] && !edge[1] && !test && !in_play) return;

    static ppu_context save;             /* main thread only */
    save = *ctx;
    ppu_context* c = ctx;
    c->gpr[1] = ((save.gpr[1] & 0xFFFFFFFFull) - 0x400) & ~0xFull;
    const uint32_t iter = (uint32_t)c->gpr[1] + 0x100;

    uint32_t player = 0;
    gcall(c, func_0071DE90, iter);                        /* local player iterator: the first (keyboard) player */
    if (gcall(c, func_0071DCD0, iter) & 0xFF) player = (uint32_t)gcall(c, func_0011C93C, iter);
    if (player != s_player) { s_player = player; s_slot[0] = s_slot[1] = 0; }
    if (player) {
        const uint32_t a = vm_read32(player + 0xAB0), b = vm_read32(player + 0xAB4);
        const int two = vm_read8(player + 0x3CBD) != 0;
        if (two) track_slots(a, b);
        const uint32_t held = (uint32_t)gcall(c, func_001001BC, player);
        const uint32_t heldslot = a ? (uint32_t)gcall(c, func_000641F4, player + 0xAB0) : 0;
        static uint32_t last_player = 0, last_held = 0, last_a = 0, last_b = 0;
        if (test && (player != last_player || a != last_a || b != last_b)) {
            last_player = player; last_a = a; last_b = b;
            fprintf(stderr, "[wkeys] player 0x%08X two-weapon %d AB0 0x%08X AB4 0x%08X ABC 0x%08X AC0 %u 9A0 0x%08X 3E2C 0x%08X held moby 0x%08X type %d\n",
                    player, two, a, b, vm_read32(player + 0xABC), vm_read32(player + 0xAC0), vm_read32(player + 0x9A0),
                    vm_read32(player + 0x3E2C), held, wtype(c, held));
        }
        if (test && held != last_held) {
            if (last_held) fprintf(stderr, "[wkeys] held weapon changed: moby 0x%08X type %d -> moby 0x%08X type %d (9A0 0x%08X, slot 1 0x%08X slot 2 0x%08X)\n",
                                   last_held, wtype(c, last_held), held, wtype(c, held), vm_read32(player + 0x9A0), s_slot[0], s_slot[1]);
            last_held = held;
        }
        for (int i = 0; i < 2; i++) {
            if (!edge[i]) continue;
            const char* why = "";
            int ok = 0;
            if (!two) why = "weapon wheel mode (no two-weapon scheme)";
            else if (vm_read32(player + 0xAC0)) why = "temporary weapon in hand";
            else if (!held || held != heldslot) why = "not holding a slot weapon (vehicle / turret)";
            else ok = request(c, player, i, &why);
            static int nlog = 0;
            if (test || nlog++ < 20)
                fprintf(stderr, "[wkeys] %s slot %d (0x%08X): %s%s\n", test ? "test asks" : "key", i + 1, s_slot[i],
                        ok ? "switch asked" : "no switch: ", why);
        }
    }
    else if (test && (edge[0] || edge[1])) { static int n = 0; if (n++ < 10) fprintf(stderr, "[wkeys] test: no local player yet\n"); }
    *ctx = save;
}
