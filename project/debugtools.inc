/* Resistance port (v132): F9 audio recording (cellAudio.c). */
extern "C" volatile long g_audio_rec_blocks, g_audio_rec_seq;
extern "C" unsigned cellGcm_flip_request_count(void);
extern "C" unsigned long ppu_host_tid_by_name(const char* name);
extern "C" unsigned long spurs_lane_host_tid(unsigned lane);
extern "C" unsigned long rsx_render_host_tid(void);
extern "C" unsigned long rsx_fifo_host_tid(void);
extern "C" int rsx_perf_render_load(void);   /* v126: last PERF window's render_frame %, -1 none */
extern "C" uint32_t cellGcm_get_flip_mode(void);
extern "C" unsigned long spu_raw_host_tid(unsigned n);   /* v127: spu_raw.c */
extern "C" unsigned long long port_cpu_pmask(void);      /* cpu_profile.inc: P-core CPUs on hybrid, else 0 */
extern "C" int port_cpu_core_first(int core);             /* cpu_profile.inc: first CPU of core #, P-cores first; -1 none */
static inline int port_popcount_dt(unsigned long long m) { int n = 0; for (; m; m &= m - 1) n++; return n; }
extern "C" uint32_t    g_last_hle_nid;
extern "C" const char* g_last_hle_name;
extern "C" void r2_freecam_input(double right, double up, double fwd, double dyaw, double dpitch);   /* r2_patches.cpp */
extern "C" void r2_photo_toggle_request(void);   /* r2_pcextra.cpp: F7 */

/* Windows-only from here to the end of hang_watchdog. Snapshotting every
 * OTHER thread and reading its instruction pointer needs tlhelp32 plus
 * SuspendThread/GetThreadContext; POSIX has no equivalent that does not
 * amount to writing a debugger. The vblank ticker above, which is what the
 * frame loop actually depends on, is deliberately outside this. */
#ifdef _WIN32
#include <tlhelp32.h>
/* When the boot wedges, snapshot every other thread's instruction pointer as a
 * module RVA (symbolize with llvm-symbolizer) so a guest spin/wait is pinned to
 * an exact lifted function -- the HLE breadcrumb only covers HLE calls. */
/* Snapshot every other thread's RIP. For threads in the boot module (lifted
 * guest code) print the RVA (symbolizable) + a couple of stack-return RVAs;
 * for threads parked in a DLL (OS waits / FMOD) print the module name so they
 * are not mistaken for guest spins. Called twice so the caller can diff which
 * guest thread is genuinely parked (same RIP) vs. still progressing. */
/* Defined with the debug console below; writes to stderr and, when the
 * console is servicing a command, also to its response file. */
static void dbg_printf(const char* fmt, ...);
extern "C" void spu_dbg_dump_all(void (*out)(const char*));
extern "C" void spu_dbg_dump_ls(unsigned which, unsigned lsa, unsigned len, void (*out)(const char*));
static void dbg_out_str(const char* s) { dbg_printf("%s", s); }
extern "C" volatile int g_port_trace_left;
extern "C" volatile unsigned long long g_pad_inj_until;
extern "C" volatile unsigned int g_pad_inj_btn, g_pad_inj_sticks, g_pad_inj_clear;
extern "C" unsigned long long ps3_ms_now(void);
/* While dump_threads holds a thread suspended, dbg_printf formats into this
 * buffer instead of a stream: the suspended thread may own stderr's CRT lock,
 * and writing then deadlocks the watchdog -- and with it every thread that
 * logs. GH3 froze solid (0% CPU, log silent mid-boot) exactly that way. */
static __declspec(thread) char   s_dbg_capbuf[16384];
static __declspec(thread) char*  s_dbg_cap = NULL;
static __declspec(thread) size_t s_dbg_capn = 0;

extern "C" const char* g_hle_inflight[];   /* ppu_hle.cpp; 64 entries */
extern "C" void ppu_report_guest_lrs(void); /* ppu_loader.cpp */

/* One report at a time. The diagnostic threads (debug console, freeze relauncher, hang / movie /
 * no-flip watchdogs) share s_dbg_out and s_dbg_file_only, and each suspends every other thread in
 * dump_threads: two reports at once lost output, closed one FILE* twice, or left two dumpers
 * suspending each other for good (no freeze relaunch then). Every report section -- the s_dbg_out
 * setup, dump_threads, spu_dbg_dump_all and the fclose -- holds s_diag_lock, and dump_threads
 * never suspends a registered diagnostic thread. */
static SRWLOCK s_diag_lock = SRWLOCK_INIT;
static volatile LONG s_diag_tids[8];
static void diag_thread_register(void)
{
    const LONG me = (LONG)GetCurrentThreadId();
    for (int i = 0; i < 8; i++)
        if (s_diag_tids[i] == me || InterlockedCompareExchange(&s_diag_tids[i], me, 0) == 0) return;
}
static int diag_thread_is(DWORD tid)
{
    for (int i = 0; i < 8; i++) if ((DWORD)s_diag_tids[i] == tid) return 1;
    return 0;
}
/* Take the report lock, waiting at most wait_ms (0 = only if free). 1 = got it. */
static int diag_lock(DWORD wait_ms)
{
    for (DWORD waited = 0;; waited += 50) {
        if (TryAcquireSRWLockExclusive(&s_diag_lock)) return 1;
        if (wait_ms != INFINITE && waited >= wait_ms) return 0;
        Sleep(50);
    }
}
static void diag_unlock(void) { ReleaseSRWLockExclusive(&s_diag_lock); }

static void dump_threads(const char* label, HMODULE self)
{
    dbg_printf( "[WATCHDOG] %s; last HLE call = 0x%08X (%s)\n",
            label, g_last_hle_nid, g_last_hle_name ? g_last_hle_name : "");

    /* Which HLE each guest thread is INSIDE right now.
     *
     * ppu_hle.cpp has maintained this array for a while and nothing ever read
     * it. It is the only way to see a thread parked in an HLE wait:
     * sys_lwmutex_lock and sys_lwcond_wait are sysPrxForUser handlers, not lv2
     * syscalls, so PS3_SCBLOCK_PROF cannot see them block, the usleep
     * histogram cannot see them (they do not usleep), and the sampler just
     * reports ntdll. A thread stuck and invisible to all three is exactly the
     * case this answers. */
    { int any = 0;
      for (unsigned t = 0; t < 64u; t++) {
          const char* n = g_hle_inflight[t];
          if (!n) continue;
          if (!any) { dbg_printf("[WATCHDOG] guest threads inside an HLE:\n"); any = 1; }
          dbg_printf("[WATCHDOG]   guest-tid %-3u in %s\n", t, n);
      }
      if (!any) dbg_printf("[WATCHDOG] no guest thread is inside an HLE\n"); }
    dbg_printf("[WATCHDOG] guest threads, by guest lr:\n");
    ppu_report_guest_lrs();
    /* While a thread is suspended, NOTHING here may take a lock that thread could
     * hold: no loader calls (GetModuleHandleEx / GetModuleFileName take the
     * loader / module-table lock, held by any thread inside LoadLibrary or a
     * DLL thread attach/detach -- e.g. threads made and ended by a level
     * reload), no heap, no CRT stream. Only GetThreadContext, VirtualQuery and
     * plain reads of its stack, against the boot module's address range taken
     * from its own PE header up front. The return addresses go to a local array;
     * they are resolved and printed after ResumeThread. Otherwise a watchdog
     * meant to report a stall could turn it into a permanent hang. */
    uint64_t self_lo = (uint64_t)self, self_hi = self_lo;
    if (self) {
        const IMAGE_DOS_HEADER* dh = (const IMAGE_DOS_HEADER*)self;
        const IMAGE_NT_HEADERS* nh = (const IMAGE_NT_HEADERS*)((const char*)self + dh->e_lfanew);
        self_hi = self_lo + nh->OptionalHeader.SizeOfImage;
    }
    DWORD me = GetCurrentThreadId(), pid = GetCurrentProcessId();
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    THREADENTRY32 te; te.dwSize = sizeof te;
    if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) {
        do {
            if (te.th32OwnerProcessID != pid || te.th32ThreadID == me || diag_thread_is(te.th32ThreadID)) continue;
            HANDLE th = OpenThread(THREAD_GET_CONTEXT | THREAD_SUSPEND_RESUME,
                                   FALSE, te.th32ThreadID);
            if (!th) continue;
            uint64_t rets[40]; int nret = 0;
            CONTEXT ctx; ctx.ContextFlags = CONTEXT_CONTROL;
            SuspendThread(th);
            const BOOL got_ctx = GetThreadContext(th, &ctx);
            if (got_ctx) {
                /* Scan the suspended thread's stack for boot-module return
                 * addresses to reconstruct the lifted call chain — done for ALL
                 * threads (even when RIP is parked in ntdll inside a CriticalSection
                 * call), since that's exactly where the busy-spin's lwmutex churn
                 * lands the main thread.
                 * (some false positives expected — these are stack-scan hits.) */
                {
                    uint64_t* sp = (uint64_t*)ctx.Rsp;
                    /* Bound the scan to the committed stack region so we never read
                     * past the guard page. If the query fails or the region is not
                     * committed+readable (thread mid-create, guard page, garbage
                     * Rsp), skip the scan entirely -- a diagnostic AV here gets
                     * caught by the crash filter and kills the whole run. */
                    MEMORY_BASIC_INFORMATION mbi;
                    uint64_t region_end = (uint64_t)sp;
                    if (VirtualQuery((LPCVOID)sp, &mbi, sizeof mbi) &&
                        mbi.State == MEM_COMMIT &&
                        !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
                        (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE |
                                        PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE)))
                        region_end = (uint64_t)mbi.BaseAddress + mbi.RegionSize;
                    int maxk = (int)((region_end - (uint64_t)sp) / 8);
                    if (maxk > 0x200000 / 8) maxk = 0x200000 / 8;   /* lifted SPU frames are big */
                    for (int k = 0; k < maxk && nret < 40; k++) {
                        const uint64_t v = sp[k];
                        if (v >= self_lo && v < self_hi) rets[nret++] = v;
                    }
                }
            }
            ResumeThread(th);
            CloseHandle(th);
            if (!got_ctx) continue;
            if ((uint64_t)ctx.Rip >= self_lo && (uint64_t)ctx.Rip < self_hi) {
                dbg_printf( "[WATCHDOG]   tid %5lu BOOT rip rva=0x%llX\n",
                        (unsigned long)te.th32ThreadID,
                        (unsigned long long)(ctx.Rip - self_lo));
            } else {
                HMODULE m = NULL;
                GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCSTR)ctx.Rip, &m);
                char path[MAX_PATH] = "?";
                if (m) GetModuleFileNameA(m, path, sizeof path);
                const char* base = strrchr(path, '\\');
                dbg_printf( "[WATCHDOG]   tid %5lu in %s\n",
                        (unsigned long)te.th32ThreadID, base ? base + 1 : path);
            }
            for (int r = 0; r < nret; r++) {
                const uint64_t v = rets[r];
                            /* Resolve to the guest function containing this return
                             * address: the function_table entry with the largest host
                             * pointer <= it. A raw RVA needs symbols a release build
                             * does not have, and "ret rva=0x519F66" says nothing about
                             * where a hung title actually is. Same mapping the
                             * unresolved-call dump uses. */
                            uint32_t bestGuest = 0;
                            uintptr_t bestHost = 0, nextHost = 0, maxHost = 0;
                            for (uint64_t q = 0; q < function_table_count; q++) {
                                uintptr_t h = (uintptr_t)function_table[q].func;
                                if (h > maxHost) maxHost = h;
                                if (h <= (uintptr_t)v && h > bestHost) {
                                    bestHost = h; bestGuest = function_table[q].addr;
                                }
                            }
                            for (uint64_t q = 0; q < function_table_count; q++) {
                                uintptr_t h = (uintptr_t)function_table[q].func;
                                if (h > bestHost && (nextHost == 0 || h < nextHost)) nextHost = h;
                            }
                            /* The highest-addressed lifted function has no next, so its
                             * extent is unknown -- and EVERY runtime/CRT address above it
                             * was attributed to it. Refuse to guess there. A confident
                             * wrong frame is worse than no frame. */
                            if (bestHost == maxHost ||
                                (uintptr_t)v - bestHost > 0x4000u) bestGuest = 0;
                            dbg_printf( bestGuest
                                    ? "[WATCHDOG]       tid %5lu ret rva=0x%llX  func_%08X+0x%llX\n"
                                    : "[WATCHDOG]       tid %5lu ret rva=0x%llX\n",
                                    (unsigned long)te.th32ThreadID,
                                    (unsigned long long)(v - self_lo),
                                    bestGuest, (unsigned long long)((uintptr_t)v - bestHost));
            }
        } while (Thread32Next(snap, &te));
    }
    if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
    fflush(stderr);
}

/* ── Debug console ───────────────────────────────────────────────────────────
 * PS3_DEBUG=<path> opens a file-based command channel, so a title that is
 * already running can be asked what it is doing without a rebuild.
 *
 * Write one command into <path>; the console executes it, appends the answer
 * to <path>.out, and truncates <path> ready for the next one.
 *
 *     echo threads    > dbg.txt     # symbolised stack of every guest thread
 *     echo "mem 10200 64" > dbg.txt # hexdump of guest memory
 *     echo stat       > dbg.txt     # flips, HLE breadcrumb, uptime
 *
 * A file and not a socket on purpose: no listening port inside a game
 * process, nothing for a firewall to prompt about, and it drives from a shell
 * script exactly the way PAD_FILE already does.
 *
 * Read-only by design apart from poke32. Changing a diagnostic knob while the
 * title runs is NOT possible here: the large majority are read once at first
 * use and cached in a function-local static (see docs/DIAGNOSTICS.md), so they
 * are launch-time settings. `knobs` reports which ones this run was started
 * with, which is the useful half of that.
 */
static FILE* s_dbg_out = NULL;
static volatile int s_dbg_file_only = 0;   /* no-flip watchdog: the full dump goes to its file only */

static void dbg_printf(const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    if (s_dbg_cap) {             /* a thread is suspended: format only, no stream lock */
        int n = vsnprintf(s_dbg_cap + s_dbg_capn, sizeof s_dbg_capbuf - s_dbg_capn, fmt, ap);
        if (n > 0) s_dbg_capn += (size_t)n;
        if (s_dbg_capn >= sizeof s_dbg_capbuf) s_dbg_capn = sizeof s_dbg_capbuf - 1;
        va_end(ap);
        return;
    }
    if (s_dbg_out) { va_list c; va_copy(c, ap); vfprintf(s_dbg_out, fmt, c); va_end(c); }
    if (!s_dbg_file_only) vfprintf(stderr, fmt, ap);
    va_end(ap);
}

static void dbg_mem(uint32_t ea, uint32_t len)
{
    if (!vm_base) { dbg_printf("  vm_base not live yet%c", 10); return; }
    if (len == 0 || len > 4096) len = 64;
    for (uint32_t off = 0; off < len; off += 16) {
        char asc[17];
        dbg_printf("  0x%08X ", ea + off);
        for (uint32_t i = 0; i < 16; i++) {
            if (off + i < len) {
                uint8_t b = vm_base[(size_t)(ea + off + i)];
                dbg_printf("%02X ", b);
                asc[i] = (b >= 32 && b < 127) ? (char)b : '.';
            } else { dbg_printf("   "); asc[i] = ' '; }
        }
        asc[16] = 0;
        dbg_printf(" |%s|%c", asc, 10);
    }
}

/* Resistance port (v134): memory scanners for finding game variables.
 *   fsnap <lo> <hi>    remember every big-endian float in [lo,hi] in guest RAM
 *   fkeep lt|gt|eq|ne  keep the remembered floats that are now < > == != their
 *                      remembered value (then remember the current values)
 *   flist [n]          print up to n (default 40) survivors
 *   projscan           find 4x4 perspective projection matrices (m00, m11,
 *                      zeros, -1 in the w column) and, near each, floats whose
 *                      value is the field of view that produced m11 */
#include <vector>
#include <cmath>
static std::vector<std::pair<uint32_t, float>> s_fscan;
static float be_f32_at(uint32_t ea)
{
    uint32_t v; memcpy(&v, vm_base + ea, 4);
    v = (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
    float f; memcpy(&f, &v, 4); return f;
}
template <class F> static void guest_ram_walk(F fn)   /* fn(ea_begin, ea_end) per committed region */
{
    for (uintptr_t p = 0x10000; p < 0x40000000u && vm_base; ) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(vm_base + p, &mi, sizeof mi)) break;
        uintptr_t end = (uintptr_t)((uint8_t*)mi.BaseAddress + mi.RegionSize) - (uintptr_t)vm_base;
        if (end > 0x40000000u) end = 0x40000000u;
        if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
            fn((uint32_t)(p & ~3u), (uint32_t)end);
        p = end;
    }
}
static void dbg_fsnap(float lo, float hi)
{
    s_fscan.clear();
    guest_ram_walk([&](uint32_t b, uint32_t e) {
        for (uint32_t q = b; q + 4 <= e; q += 4) {
            const float f = be_f32_at(q);
            if (f >= lo && f <= hi) s_fscan.push_back({q, f});
        } });
    dbg_printf("  %zu floats in [%g, %g]%c", s_fscan.size(), lo, hi, 10);
}
static void dbg_fkeep(const char* op)
{
    size_t k = 0;
    for (auto& c : s_fscan) {
        const float f = be_f32_at(c.first);
        bool keep = false;
        if (!strcmp(op, "lt")) keep = f < c.second - 1e-6f * fabsf(c.second);
        else if (!strcmp(op, "gt")) keep = f > c.second + 1e-6f * fabsf(c.second);
        else if (!strcmp(op, "eq")) keep = f == c.second;
        else if (!strcmp(op, "ne")) keep = f != c.second;
        if (keep) s_fscan[k++] = {c.first, f};
    }
    s_fscan.resize(k);
    dbg_printf("  fkeep %s: %zu left%c", op, k, 10);
}
static void dbg_flist(unsigned n)
{
    if (!n) n = 40;
    for (size_t i = 0; i < s_fscan.size() && i < n; i++)
        dbg_printf("  0x%08X  %.6g (was %.6g)%c", s_fscan[i].first, be_f32_at(s_fscan[i].first), s_fscan[i].second, 10);
}
static void dbg_projscan(void)
{
    int found = 0;
    guest_ram_walk([&](uint32_t b, uint32_t e) {
        for (uint32_t q = b; q + 64 <= e && found < 24; q += 4) {
            const float m00 = be_f32_at(q);
            if (!(m00 > 0.2f && m00 < 6.0f)) continue;
            const float m11 = be_f32_at(q + 20);
            if (!(m11 > 0.2f && m11 < 6.0f)) continue;
            const float r = m11 / m00;
            if (!(r > 1.2f && r < 2.5f)) continue;           /* 4:3 .. 21:9 */
            if (be_f32_at(q + 4) != 0.0f || be_f32_at(q + 8) != 0.0f || be_f32_at(q + 12) != 0.0f ||
                be_f32_at(q + 16) != 0.0f || be_f32_at(q + 24) != 0.0f || be_f32_at(q + 28) != 0.0f ||
                be_f32_at(q + 32) != 0.0f || be_f32_at(q + 36) != 0.0f) continue;
            const float w1 = be_f32_at(q + 44), w2 = be_f32_at(q + 56);   /* -1 in row-major or column-major */
            if (!(fabsf(fabsf(w1) - 1.0f) < 1e-4f || fabsf(fabsf(w2) - 1.0f) < 1e-4f)) continue;
            found++;
            const double fovy = 2.0 * atan(1.0 / m11), fovx = 2.0 * atan(1.0 / m00);
            dbg_printf("  proj @0x%08X m00=%.5f m11=%.5f aspect=%.4f -> vertical FOV %.2f deg, horizontal %.2f deg%c",
                       q, m00, m11, r, fovy * 57.29578, fovx * 57.29578, 10);
            /* nearby floats equal to that FOV in radians / degrees / half-angles */
            const uint32_t lo = q > 0x800 ? q - 0x800 : 0, hi = q + 0x800;
            for (uint32_t s = lo; s + 4 <= hi && s + 4 <= e; s += 4) {
                if (s < b) continue;
                const float f = be_f32_at(s);
                const double cand[6] = { fovy, fovx, fovy * 57.29578, fovx * 57.29578, fovy * 0.5, fovx * 0.5 };
                static const char* nm[6] = { "vFOV rad", "hFOV rad", "vFOV deg", "hFOV deg", "half vFOV rad", "half hFOV rad" };
                for (int c = 0; c < 6; c++)
                    if (f != 0.0f && fabs(f - cand[c]) < fabs(cand[c]) * 2e-3)
                        dbg_printf("      0x%08X (%+d) = %.5f  <- %s%c", s, (int)(s - q), f, nm[c], 10);
            }
        } });
    dbg_printf("  %d projection matrices%c", found, 10);
}

static void dbg_knobs(const char* prefix)
{
    /* Which diagnostics this run was actually started with. */
    LPCH env = GetEnvironmentStringsA();
    if (!env) return;
    int n = 0;
    for (LPCH p = env; *p; p += strlen(p) + 1) {
        const char* eq = strchr(p, '=');
        if (!eq || eq == p) continue;
        /* Only the runtime's own namespaces, not the whole shell environment. */
        static const char* known[] = {
            "PS3_", "SPU_", "SPURS_", "GCM_", "RSX_", "LD_", "YZ_", "YDKJ_",
            "LBP_", "FLOW_", "RD_", "TEX_", "FP_", "VP_", "PPU_", "PS1_",
            "CELLMARK_", "RTT_", "PAD_", "FS_", "WATCHDOG_", "SYNC_", NULL };
        int match = 0;
        for (int k = 0; known[k]; k++)
            if (strncmp(p, known[k], strlen(known[k])) == 0) { match = 1; break; }
        if (!match) continue;
        if (prefix && *prefix && strncmp(p, prefix, strlen(prefix)) != 0) continue;
        dbg_printf("  %s%c", p, 10);
        n++;
    }
    FreeEnvironmentStringsA(env);
    dbg_printf("  (%d set; docs/DIAGNOSTICS.md lists all of them)%c", n, 10);
}

/* "prof <host-tid> [sec]": sample ONE thread at ~1 kHz and unwind it through
 * .pdata (exact, unlike dump_threads' stack scan), then print the hottest
 * functions exclusive (leaf) and inclusive (anywhere on the stack), keyed by
 * function start. exe entries print as rva=; resolve against the link map.
 * Only lock-free work happens while the thread is suspended.
 * ponytail: fixed 4096-slot tables; a thread touching more functions drops the rest. */
#define PROF_SLOTS 4096
#define PROF_MAXT  8
/* v126: up to PROF_MAXT threads sampled together (one table set each), so a
 * frame-rate dip shows the main thread, the RSX render thread and the FIFO
 * thread over the SAME seconds -- sampled one after another they each saw a
 * different moment. */
static uint64_t s_prof_key[PROF_MAXT][6][PROF_SLOTS];   /* v140: [5] = exact leaf address */
static uint32_t s_prof_ct[PROF_MAXT][6][PROF_SLOTS];
static void prof_hit(int t, int tab, uint64_t key)
{
    for (uint32_t i = (uint32_t)((key >> 4) * 2654435761u) % PROF_SLOTS, n = 0; n < PROF_SLOTS;
         n++, i = (i + 1) % PROF_SLOTS) {
        if (s_prof_key[t][tab][i] == key) { s_prof_ct[t][tab][i]++; return; }
        if (!s_prof_key[t][tab][i]) { s_prof_key[t][tab][i] = key; s_prof_ct[t][tab][i] = 1; return; }
    }
}
/* v130: one sample of a suspended thread. Under SEH: unwinding a thread
 * stopped at an arbitrary instruction can read a garbage frame (lifted SPU
 * code longjmps and tail-calls), and an access violation here used to kill
 * the run with the target still suspended -- the game froze for ~7 s and
 * exited during an F11 profile. A faulting sample is dropped; the caller
 * always resumes the thread. */
static volatile LONG s_prof_faults;
static int prof_sample_body(int t, HANDLE th, uintptr_t exe)
{
            CONTEXT c; c.ContextFlags = CONTEXT_FULL;
            if (!GetThreadContext(th, &c)) return 0;
            {
                uint64_t seen[24]; int ns = 0, got = 0;
                uint64_t fr[3] = {0, 0, 0};   /* leaf, caller, caller's caller (function starts) */
                for (int d = 0; d < 24 && c.Rip; d++) {
                    DWORD64 base = 0;
                    PRUNTIME_FUNCTION rf = RtlLookupFunctionEntry(c.Rip, &base, NULL);
                    uint64_t key = rf ? base + rf->BeginAddress : c.Rip;
                    if (d < 3) fr[d] = key;
                    if (d == 2) {
                        /* call pairs, exe-relative (rva < 2^28): leaf<-caller and
                         * caller<-grandcaller -- who is spinning, and on behalf of whom */
                        const uint64_t r0 = fr[0] - exe, r1 = fr[1] - exe, r2 = fr[2] - exe;
                        if (r0 < (1ull << 28) && r1 < (1ull << 28)) prof_hit(t, 3, (r0 << 28) | r1 | (1ull << 60));
                        if (r1 < (1ull << 28) && r2 < (1ull << 28)) prof_hit(t, 4, (r1 << 28) | r2 | (1ull << 60));
                    }
                    if (d == 0) { prof_hit(t, 0, key); if (t <= 2) prof_hit(t, 5, c.Rip); }
                    /* first exe frame of a sample whose leaf is in a DLL: who called out */
                    if (!got && (uintptr_t)(key - exe) < 0x40000000u) { got = 1; if (d > 0) prof_hit(t, 2, key); }
                    int dup = 0; for (int k = 0; k < ns; k++) dup |= seen[k] == key;
                    if (!dup) { seen[ns++] = key; prof_hit(t, 1, key); }
                    if (!rf) break;                       /* leaf without unwind data: stop */
                    void* hd; DWORD64 ef;
                    RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, rf, &c, &hd, &ef, NULL);
                }
            }
            return 1;
}
static int prof_sample(int t, HANDLE th, uintptr_t exe)
{
    __try { return prof_sample_body(t, th, exe); }
    __except (EXCEPTION_EXECUTE_HANDLER) {
        s_prof_faults++;      /* reported after the run: no printing while a thread is suspended */
        return 0;
    }
}
static void dbg_prof_multi(const DWORD* tids, const char* const* names, int nt, unsigned sec)
{
    if (nt > PROF_MAXT) nt = PROF_MAXT;
    HANDLE h[PROF_MAXT] = {0};
    unsigned samples[PROF_MAXT] = {0};
    for (int t = 0; t < nt; t++) {
        /* Suspending ourselves never resumes: the console would hang for good. */
        if (!tids[t] || tids[t] == GetCurrentThreadId()) continue;
        h[t] = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tids[t]);
        if (!h[t]) dbg_printf("  cannot open tid %lu%c", (unsigned long)tids[t], 10);
    }
    memset(s_prof_key, 0, sizeof s_prof_key); memset(s_prof_ct, 0, sizeof s_prof_ct);
    const uintptr_t exe = (uintptr_t)GetModuleHandleA(NULL);
    const ULONGLONG end = GetTickCount64() + sec * 1000ull;
    while (GetTickCount64() < end) {
        for (int t = 0; t < nt; t++) {
            if (!h[t]) continue;
            if (SuspendThread(h[t]) == (DWORD)-1) { CloseHandle(h[t]); h[t] = NULL; continue; }
            if (prof_sample(t, h[t], exe)) samples[t]++;
            ResumeThread(h[t]);
        }
        Sleep(1);
    }
    if (s_prof_faults) { dbg_printf("  (%ld samples faulted while unwinding and were dropped)%c", (long)s_prof_faults, 10); s_prof_faults = 0; }
    for (int t = 0; t < nt; t++) {
        if (h[t]) CloseHandle(h[t]);
        if (!tids[t]) continue;
        if (names && names[t]) dbg_printf("  (%s)%c", names[t], 10);
        dbg_printf("  prof tid %lu: %u samples over %us%c", (unsigned long)tids[t], samples[t], sec, 10);
        for (int tab = 0; tab < 6; tab++) {
            static const char* tn[6] = { "exclusive", "inclusive", "exe caller of DLL leaf",
                                         "leaf <- caller", "caller <- its caller", "exact leaf address" };
            if (tab == 5) {
                /* v140: which instructions inside the hot functions (main,
                 * render, FIFO threads): resolve with the pdb to source lines */
                if (t > 2) continue;
                dbg_printf("  --- %s ---%c", tn[tab], 10);
                for (int rank = 0; rank < 80; rank++) {
                    uint32_t best = 0; int bi = -1;
                    for (int k = 0; k < PROF_SLOTS; k++) if (s_prof_ct[t][tab][k] > best) { best = s_prof_ct[t][tab][k]; bi = k; }
                    if (bi < 0) break;
                    const uint64_t key = s_prof_key[t][tab][bi];
                    if (key - exe < 0x40000000ull)
                        dbg_printf("  %5.1f%%  at=0x%llX%c", 100.0 * best / (samples[t] ? samples[t] : 1),
                                   (unsigned long long)(key - exe), 10);
                    s_prof_ct[t][tab][bi] = 0;
                }
                continue;
            }
            if (tab >= 3) {
                dbg_printf("  --- %s ---%c", tn[tab], 10);
                for (int rank = 0; rank < 40; rank++) {
                    uint32_t best = 0; int bi = -1;
                    for (int k = 0; k < PROF_SLOTS; k++) if (s_prof_ct[t][tab][k] > best) { best = s_prof_ct[t][tab][k]; bi = k; }
                    if (bi < 0) break;
                    const uint64_t key = s_prof_key[t][tab][bi] & ((1ull << 56) - 1);
                    dbg_printf("  %5.1f%%  rva=0x%llX <- rva=0x%llX%c", 100.0 * best / (samples[t] ? samples[t] : 1),
                               (unsigned long long)(key >> 28), (unsigned long long)(key & ((1ull << 28) - 1)), 10);
                    s_prof_ct[t][tab][bi] = 0;
                }
                continue;
            }
            dbg_printf("  --- %s ---%c", tn[tab], 10);
            for (int rank = 0; rank < 60; rank++) {
                uint32_t best = 0; int bi = -1;
                for (int k = 0; k < PROF_SLOTS; k++) if (s_prof_ct[t][tab][k] > best) { best = s_prof_ct[t][tab][k]; bi = k; }
                if (bi < 0) break;
                uint64_t key = s_prof_key[t][tab][bi];
                HMODULE m = NULL; char path[MAX_PATH] = "?";
                GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCSTR)key, &m);
                if (m) GetModuleFileNameA(m, path, sizeof path);
                const char* b = strrchr(path, 92); b = b ? b + 1 : path;
                if ((uintptr_t)m == exe) dbg_printf("  %5.1f%%  rva=0x%llX%c", 100.0 * best / (samples[t] ? samples[t] : 1),
                                                    (unsigned long long)(key - exe), 10);
                else dbg_printf("  %5.1f%%  %s+0x%llX%c", 100.0 * best / (samples[t] ? samples[t] : 1), b,
                                (unsigned long long)(key - (uintptr_t)m), 10);
                s_prof_ct[t][tab][bi] = 0;
            }
        }
    }
}
static void dbg_prof(DWORD tid, unsigned sec) { dbg_prof_multi(&tid, NULL, 1, sec); }

static DWORD s_dbg_main_tid = 0;   /* set by ps3_load_prx_modules (main guest thread) */
/* v126: main, RSX render, RSX FIFO and SPU 0's lane, sampled together.
 * v127: + both raw SPUs (the main thread feeds them through 8-deep command
 * rings and spins in func_00051184 when one is full -- 40% of its time in a
 * 17 fps York dip) and SPURS lanes 1-2. */
extern "C" volatile long g_fifo_mhist_on;
extern "C" void fifo_mhist_reset(void);
extern "C" int fifo_mhist_report(char* buf, int cap, int n, double secs);
/* v140: after an F11 profile, 3 s of FIFO method counts (cellGcmSys.c). */
static void dbg_fifo_mhist(unsigned sec)
{
    fifo_mhist_reset();
    InterlockedExchange(&g_fifo_mhist_on, 1);
    Sleep(sec * 1000);
    InterlockedExchange(&g_fifo_mhist_on, 0);
    Sleep(100);
    static char buf[12288];
    fifo_mhist_report(buf, (int)sizeof buf, 48, (double)sec);
    dbg_printf("%s", buf);
}
static void dbg_prof_frame_threads(unsigned sec)
{
    const DWORD t[8] = { s_dbg_main_tid, (DWORD)rsx_render_host_tid(), (DWORD)rsx_fifo_host_tid(),
                         (DWORD)spu_raw_host_tid(0), (DWORD)spu_raw_host_tid(1),
                         (DWORD)spurs_lane_host_tid(0), (DWORD)spurs_lane_host_tid(1),
                         (DWORD)spurs_lane_host_tid(2) };
    static const char* const nm[8] = { "main thread", "RSX render thread", "RSX FIFO thread (vblank clock)",
                                       "raw SPU 0", "raw SPU 1",
                                       "SPURS lane 0", "SPURS lane 1", "SPURS lane 2" };
    dbg_prof_multi(t, nm, 8, sec);
}

/* ===========================================================================
 * [thrcpu] per-host-thread CPU accounting.
 *
 * The sampling profiler above says WHERE eight chosen threads spend their
 * time; it cannot say which of the process's ~60 host threads are saturated,
 * or whether a "busy" thread is computing or spin-waiting. This does: every
 * PS3_THREAD_CPU seconds (default 0 = off; 5 = every 5 s) one [thrcpu] line on stderr
 * with the busiest threads, and the full table in every F11 profile.
 *
 *   busy  = QueryThreadCycleTime delta / rdtsc delta (precise, includes
 *           spinning); usr/krn from the kernel's per-thread times;
 *   cs/s  = context switches per second (a SwitchToThread spin shows here);
 *   spin  = share of wall time in sys_timer_usleep < 1 ms (QPC busy-wait),
 *   slp   = in usleep >= 1 ms, yld/s = sys_ppu_thread_yield calls,
 *   lwm   = blocked in a contended sys_lwmutex_lock, lwc = in sys_lwcond_wait,
 *   early = short usleeps ended by ps3_guest_mem_notify.
 * One NtQuerySystemInformation call per sample plus a cached handle per
 * thread: no cost to the game threads. */
#include "ps3_waitstat.h"
#include "port_perfverdict.h"
#include <intrin.h>   /* __rdtsc */
extern "C" const char* ppu_name_by_host_tid(unsigned long tid);
struct thr_spi_thread {             /* SYSTEM_THREAD_INFORMATION, x64 */
    LARGE_INTEGER kt, ut, ct; ULONG wait_time; PVOID start;
    HANDLE pid, tid; LONG prio, base_prio; ULONG cs, state, wait_reason;
};
static_assert(sizeof(thr_spi_thread) == 0x50, "SYSTEM_THREAD_INFORMATION layout");
struct thr_row { DWORD tid; unsigned long long cyc, kt, ut; ULONG cs; };
struct thr_snap {
    unsigned long long tsc, qpc; int n;
    unsigned flips, flip_mode;      /* guest flips so far, flip mode (2 = VSYNC: movies) */
    thr_row r[512];
    ps3_waitstat ws[PS3_WAITSTAT_MAX];
};
static SRWLOCK s_thr_lock = SRWLOCK_INIT;
static struct { DWORD tid; HANDLE h; unsigned gen; } s_thr_h[1024];
static int s_thr_hn = 0;
static unsigned s_thr_gen = 0;
static unsigned char* s_thr_buf = NULL;
static ULONG s_thr_bufsz = 0;
static DWORD s_thrcpu_tid = 0;

static HANDLE thr_handle(DWORD tid)
{
    for (int i = 0; i < s_thr_hn; i++)
        if (s_thr_h[i].tid == tid) { s_thr_h[i].gen = s_thr_gen; return s_thr_h[i].h; }
    if (s_thr_hn >= 1024) return NULL;
    HANDLE h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
    if (!h) return NULL;
    s_thr_h[s_thr_hn].tid = tid; s_thr_h[s_thr_hn].h = h; s_thr_h[s_thr_hn].gen = s_thr_gen;
    s_thr_hn++;
    return h;
}

static int thr_take(thr_snap* s)
{
    typedef LONG (WINAPI* nqsi_t)(ULONG, PVOID, ULONG, PULONG);
    static nqsi_t nqsi = (nqsi_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQuerySystemInformation");
    s->n = 0;
    if (!nqsi) return 0;
    AcquireSRWLockExclusive(&s_thr_lock);
    for (int tries = 0; tries < 4; tries++) {
        ULONG need = 0;
        LONG st = s_thr_buf ? nqsi(5 /* SystemProcessInformation */, s_thr_buf, s_thr_bufsz, &need) : (LONG)0xC0000004;
        if (st == 0) break;
        if (st != (LONG)0xC0000004) { ReleaseSRWLockExclusive(&s_thr_lock); return 0; }
        if (s_thr_buf) VirtualFree(s_thr_buf, 0, MEM_RELEASE);
        s_thr_bufsz = (need > s_thr_bufsz ? need : s_thr_bufsz) + (1u << 20);
        s_thr_buf = (unsigned char*)VirtualAlloc(NULL, s_thr_bufsz, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        if (!s_thr_buf) { s_thr_bufsz = 0; ReleaseSRWLockExclusive(&s_thr_lock); return 0; }
        if (tries == 3) { ReleaseSRWLockExclusive(&s_thr_lock); return 0; }
    }
    s_thr_gen++;
    const DWORD pid = GetCurrentProcessId();
    for (unsigned char* p = s_thr_buf;;) {
        const ULONG next = *(const ULONG*)p, nthr = *(const ULONG*)(p + 4);
        const DWORD ppid = (DWORD)(uintptr_t)*(HANDLE const*)(p + 0x50);
        if (ppid == pid) {
            const thr_spi_thread* t = (const thr_spi_thread*)(p + 0x100);
            for (ULONG i = 0; i < nthr && s->n < 512; i++) {
                thr_row& r = s->r[s->n++];
                r.tid = (DWORD)(uintptr_t)t[i].tid;
                r.kt = (unsigned long long)t[i].kt.QuadPart; r.ut = (unsigned long long)t[i].ut.QuadPart;
                r.cs = t[i].cs; r.cyc = 0;
                HANDLE h = thr_handle(r.tid);
                ULONG64 c = 0;
                if (h && QueryThreadCycleTime(h, &c)) r.cyc = c;
            }
            break;
        }
        if (!next) break;
        p += next;
    }
    /* close the handles of threads that have exited */
    for (int i = 0; i < s_thr_hn;) {
        if (s_thr_h[i].gen != s_thr_gen) { CloseHandle(s_thr_h[i].h); s_thr_h[i] = s_thr_h[--s_thr_hn]; }
        else i++;
    }
    LARGE_INTEGER q; QueryPerformanceCounter(&q);
    s->qpc = (unsigned long long)q.QuadPart; s->tsc = __rdtsc();
    s->flips = cellGcm_flip_request_count();
    s->flip_mode = (unsigned)cellGcm_get_flip_mode();
    memcpy(s->ws, (const void*)g_ps3_waitstat, sizeof s->ws);
    ReleaseSRWLockExclusive(&s_thr_lock);
    return s->n;
}

static void thr_name(DWORD tid, char* out, size_t cap)
{
    out[0] = 0;
    if (!tid) return;
    if (tid == s_dbg_main_tid) { snprintf(out, cap, "main"); return; }
    if (tid == (DWORD)rsx_fifo_host_tid()) { snprintf(out, cap, "RSX-FIFO"); return; }
    if (tid == (DWORD)rsx_render_host_tid()) { snprintf(out, cap, "RSX-render"); return; }
    if (tid == s_thrcpu_tid) { snprintf(out, cap, "thrcpu"); return; }
    for (unsigned i = 0; i < 2; i++)
        if (tid == (DWORD)spu_raw_host_tid(i)) { snprintf(out, cap, "rawSPU%u", i); return; }
    for (unsigned i = 0; i < 8; i++)
        if (tid == (DWORD)spurs_lane_host_tid(i)) { snprintf(out, cap, "SPURS%u", i); return; }
    if (const char* g = ppu_name_by_host_tid(tid)) { snprintf(out, cap, "ppu:%s", g); return; }
    HANDLE h = OpenThread(THREAD_QUERY_INFORMATION | THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
    if (!h) h = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, tid);
    if (!h) { snprintf(out, cap, "tid%lu", (unsigned long)tid); return; }
    typedef HRESULT (WINAPI* gtd_t)(HANDLE, PWSTR*);
    static gtd_t gtd = (gtd_t)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetThreadDescription");
    PWSTR d = NULL;
    if (gtd && SUCCEEDED(gtd(h, &d)) && d && d[0]) {
        snprintf(out, cap, "%ls", d);
        LocalFree(d); CloseHandle(h); return;
    }
    if (d) LocalFree(d);
    /* else where it started: module + RVA (symbolize exe RVAs with the pdb) */
    typedef LONG (WINAPI* nqit_t)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static nqit_t nqit = (nqit_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "NtQueryInformationThread");
    PVOID sa = NULL;
    if (nqit && nqit(h, 9 /* ThreadQuerySetWin32StartAddress */, &sa, sizeof sa, NULL) == 0 && sa) {
        HMODULE m = NULL;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)sa, &m) && m) {
            char mp[MAX_PATH]; GetModuleFileNameA(m, mp, sizeof mp);
            const char* b = strrchr(mp, 92); b = b ? b + 1 : mp;
            snprintf(out, cap, "%s+0x%llX", m == GetModuleHandleA(NULL) ? "exe" : b,
                     (unsigned long long)((uintptr_t)sa - (uintptr_t)m));
        } else snprintf(out, cap, "start@%p", sa);
    } else snprintf(out, cap, "tid%lu", (unsigned long)tid);
    CloseHandle(h);
}

/* table = 0: one [thrcpu] line with the top `maxn`; 1: a full table. */
static void thr_report(const thr_snap& a, const thr_snap& b, int maxn, int table, void (*out)(const char*))
{
    static const double qf = (double)ps3_qpc_freq();
    const double secs = (double)(b.qpc - a.qpc) / qf;
    const double dtsc = (double)(b.tsc - a.tsc);
    if (secs <= 0.05 || dtsc <= 0) return;
    struct R { DWORD tid; double busy, usr, krn, csps; int ws; };
    static R rows[512];
    int n = 0; double total = 0;
    for (int i = 0; i < b.n; i++) {
        const thr_row& y = b.r[i];
        const thr_row* x = NULL;
        for (int j = 0; j < a.n; j++) if (a.r[j].tid == y.tid) { x = &a.r[j]; break; }
        R& r = rows[n];
        r.tid = y.tid;
        r.busy = x && y.cyc >= x->cyc ? 100.0 * (double)(y.cyc - x->cyc) / dtsc : 0;
        r.usr  = x ? 100.0 * (double)(y.ut - x->ut) / (secs * 1e7) : 0;
        r.krn  = x ? 100.0 * (double)(y.kt - x->kt) / (secs * 1e7) : 0;
        r.csps = x ? (double)(y.cs - x->cs) / secs : 0;
        if (!y.cyc && r.usr + r.krn > 0) r.busy = r.usr + r.krn;   /* no handle: kernel times */
        r.ws = -1;
        for (int k = 0; k < PS3_WAITSTAT_MAX; k++) if (b.ws[k].tid == y.tid) { r.ws = k; break; }
        total += r.busy;
        n++;
    }
    std::sort(rows, rows + n, [](const R& p, const R& q) { return p.busy > q.busy; });
    char ln[8192]; int p = 0;
    SYSTEM_INFO si; GetSystemInfo(&si);
    /* R2 #15: guest fps of the window, and a [perf] verdict when it is slow (port_perfverdict.h) */
    static const bool pv_on = [] { const char* e = getenv("PORT_PERF_VERDICT"); return !(e && *e == '0'); }();
    double pv_fps = -1.0;
    if (!table && pv_on) {
        static port_pv::State pv_st = {};
        port_pv::Window w = {};
        w.secs = secs;
        w.flips = b.flips - a.flips;
        w.movie = b.flip_mode == 2;
        w.ncpu = (int)si.dwNumberOfProcessors;
        w.total_busy = total;
        const DWORD rsx_tid = (DWORD)rsx_render_host_tid();
        DWORD lanes[8];
        for (unsigned k = 0; k < 8; k++) lanes[k] = (DWORD)spurs_lane_host_tid(k);
        for (int i = 0; i < n; i++) {
            const R& r = rows[i];
            if (!r.tid) continue;
            double busy = r.busy;   /* minus QPC busy-waits (sys_timer_usleep < 1 ms): a spinning frame limiter is not load */
            if (r.ws >= 0 && a.ws[r.ws].tid == b.ws[r.ws].tid)
                busy -= (double)(b.ws[r.ws].short_qpc - a.ws[r.ws].short_qpc) * 100.0 / (secs * qf);
            if (busy < 0) busy = 0;
            if (r.tid == s_dbg_main_tid) w.main_busy = busy;
            else if (r.tid == rsx_tid) w.rsx_busy = busy;
            else for (unsigned k = 0; k < 8; k++) if (r.tid == lanes[k] && busy > w.spurs_max) w.spurs_max = busy;
        }
        char vl[512];
        port_pv::classify(&pv_st, w, &pv_fps, vl, sizeof vl);
        if (vl[0]) out(vl);
    }
    if (table)
        p = snprintf(ln, sizeof ln, "[thrcpu] %.1f s, %d threads, %.2f of %lu logical CPUs busy\n"
                     "  %-26s %6s %5s %5s %8s | %5s %5s %7s %5s %5s %6s\n", secs, n, total / 100.0,
                     (unsigned long)si.dwNumberOfProcessors, "thread", "busy%", "usr%", "krn%", "cs/s",
                     "spin%", "slp%", "yld/s", "lwm%", "lwc%", "early");
    else if (pv_fps >= 0.0)
        p = snprintf(ln, sizeof ln, "[thrcpu] %.1fs %.0f fps %.2f cpus:", secs, pv_fps, total / 100.0);
    else
        p = snprintf(ln, sizeof ln, "[thrcpu] %.1fs %.2f cpus:", secs, total / 100.0);
    for (int i = 0; i < n && i < maxn; i++) {
        const R& r = rows[i];
        if (r.busy < (table ? 0.5 : 2.0)) break;
        char nm[96]; thr_name(r.tid, nm, sizeof nm);
        double spin = 0, slp = 0, yld = 0, lwm = 0, lwc = 0; unsigned long long early = 0;
        if (r.ws >= 0) {
            const ps3_waitstat& y = b.ws[r.ws]; const ps3_waitstat& x = a.ws[r.ws];
            const double w = secs * qf / 100.0;
            if (x.tid == y.tid) {
                spin = (double)(y.short_qpc - x.short_qpc) / w; slp = (double)(y.long_qpc - x.long_qpc) / w;
                yld = (double)(y.yield_n - x.yield_n) / secs;
                lwm = (double)(y.lwm_block_qpc - x.lwm_block_qpc) / w; lwc = (double)(y.lwc_wait_qpc - x.lwc_wait_qpc) / w;
                early = y.early_n - x.early_n;
            }
        }
        if (p >= (int)sizeof ln - 200) break;
        if (table)
            p += snprintf(ln + p, sizeof ln - p, "  %-26.26s %6.1f %5.1f %5.1f %8.0f | %5.1f %5.1f %7.0f %5.1f %5.1f %6llu\n",
                          nm, r.busy, r.usr, r.krn, r.csps, spin, slp, yld, lwm, lwc, early);
        else {
            p += snprintf(ln + p, sizeof ln - p, "%s %s %.0f%%", i ? " |" : "", nm, r.busy);
            if (spin >= 1 || slp >= 1 || lwm >= 1 || lwc >= 1)
                p += snprintf(ln + p, sizeof ln - p, "(spin %.0f slp %.0f lwm %.0f lwc %.0f)", spin, slp, lwm, lwc);
            if (r.csps >= 20000) p += snprintf(ln + p, sizeof ln - p, "[%.0fk cs/s]", r.csps / 1000);
        }
    }
    if (!table) p += snprintf(ln + p, sizeof ln - p, "\n");
    out(ln);
}

static void thr_out_stderr(const char* s) { fputs(s, stderr); }
static DWORD WINAPI thrcpu_monitor(LPVOID param)
{
    const unsigned sec = (unsigned)(uintptr_t)param;
    s_thrcpu_tid = GetCurrentThreadId();
    SetThreadDescription(GetCurrentThread(), L"thrcpu");
    static thr_snap s[2];
    int cur = 0;
    thr_take(&s[cur]);
    for (;;) {
        Sleep(sec * 1000);
        thr_take(&s[cur ^ 1]);
        thr_report(s[cur], s[cur ^ 1], 14, 0, thr_out_stderr);
        cur ^= 1;
    }
}
/* PS3_THREAD_CPU=<seconds> (default 0 = off: a diagnostic; also gives the [perf] verdict lines) */
static void thrcpu_start(void)
{
    const char* e = getenv("PS3_THREAD_CPU");
    const int sec = e && *e ? atoi(e) : 0;
    if (sec > 0) { HANDLE h = CreateThread(NULL, 0, thrcpu_monitor, (LPVOID)(uintptr_t)sec, 0, NULL); if (h) CloseHandle(h); }
}
/* The F11 / auto profile, plus the per-thread CPU table over the same window. */
static void dbg_prof_frame_threads_cpu(unsigned sec)
{
    static thr_snap a, b;
    thr_take(&a);
    dbg_prof_frame_threads(sec);
    thr_take(&b);
    thr_report(a, b, 64, 1, dbg_out_str);
}

/* Resistance port: give the main guest thread a physical core to itself.
 * The main thread is the frame-rate limiter (lifted game code), and this
 * process runs far more busy threads than the CPU has: SPURS lanes and raw
 * SPUs poll, the FIFO thread spin-waits. Any of them landing on the main
 * thread's SMT sibling takes a large share of that core's throughput. Every
 * second: main -> logical CPU PORT_MAIN_CPU (default 2), every other thread
 * of the process -> all CPUs except that one and its sibling (CPU ^ 1).
 * PORT_MAIN_CORE=0 disables. */
extern "C" unsigned long spurs_synth_host_tid(void);   /* cellSpurs.c */
/* What main_core_keeper decided, for the P-core placement (cpu_profile.inc, port_cpu_sets.h): state 0 = not yet,
 * 1 = it hard-pins (rest = the mask every other thread gets), 2 = it does not pin. tid: the threads it pinned --
 * main, RSX FIFO thread / rsx::thread, rawSPU0, audio synth lane. */
extern "C" { volatile long port_keeper_state = 0; volatile unsigned long long port_keeper_rest = 0;
             volatile unsigned long port_keeper_tid[4] = { 0, 0, 0, 0 }; }
static DWORD main_core_keeper_pin(void);
static DWORD WINAPI main_core_keeper(LPVOID)
{
    const DWORD r = main_core_keeper_pin();   /* returns only when it does not pin */
    InterlockedExchange(&port_keeper_state, 2);
    return r;
}
static DWORD main_core_keeper_pin(void)
{
    SetThreadDescription(GetCurrentThread(), L"affinity keeper");
    const char* e = getenv("PORT_MAIN_CPU");
    /* Default CPUs come from the real topology (cpu_profile.inc, P-cores
     * first): main -> first CPU of core 1 (not core 0: Windows routes most
     * interrupts there), FIFO -> core 2, rawSPU0 -> core 3. On a 6C/12T part
     * that is CPUs 2, 4, 6 as before; without SMT it is 1, 2, 3 instead of
     * landing two hot threads on one core. PORT_PIN_TOPO=0 = the old fixed
     * 2 / 4 / 6. */
    const char* pt = getenv("PORT_PIN_TOPO");
    const int topo = !(pt && atoi(pt) == 0);
    auto topo_cpu = [&](int core, int fixed) -> int { const int c = topo ? port_cpu_core_first(core) : -1; return c >= 0 ? c : fixed; };
    const int cpu = e ? atoi(e) : topo_cpu(1, 2);
    DWORD_PTR proc = 0, sys = 0;
    if (!GetProcessAffinityMask(GetCurrentProcess(), &proc, &sys)) return 0;
    /* Low-spec: with < 12 logical CPUs, reserving two whole cores leaves every
     * other thread (SPU lanes, RSX render, driver, audio) on what is left --
     * on a 4-core CPU that is two CPUs, and the main thread then sits waiting
     * for SPU jobs (R3: 39 vs 50 fps on 4 cores). Let the scheduler place them. */
    { int n = 0; for (DWORD_PTR m = proc; m; m &= m - 1) n++;
      if (n < 12 && !e) { fprintf(stderr, "[affinity] %d logical CPUs: no core pinning%c", n, 10); return 0; } }
    /* the core's sibling(s) from the real topology (cpu ^ 1 is wrong without SMT) */
    auto core_of = [](int c) -> DWORD_PTR {
        DWORD len = 0; GetLogicalProcessorInformation(NULL, &len);
        SYSTEM_LOGICAL_PROCESSOR_INFORMATION buf[256];
        if (len > sizeof buf || !GetLogicalProcessorInformation(buf, &len)) return ((DWORD_PTR)1 << c) | ((DWORD_PTR)1 << (c ^ 1));
        for (DWORD i = 0; i < len / sizeof buf[0]; i++)
            if (buf[i].Relationship == RelationProcessorCore && (buf[i].ProcessorMask >> c & 1)) return buf[i].ProcessorMask;
        return (DWORD_PTR)1 << c;
    };
    const DWORD_PTR mine = (DWORD_PTR)1 << cpu;
    const DWORD_PTR pair = mine | core_of(cpu);
    /* v181: the RSX FIFO thread is the next limiter (F11: ~98% busy in York's
     * slow stretch) -- it gets the next core to itself. PORT_FIFO_CPU=-1 off. */
    const char* fe = getenv("PORT_FIFO_CPU");
    const int fcpu = fe ? atoi(fe) : topo_cpu(2, 4);
    DWORD_PTR fmine = 0, fpair = 0;
    if (fcpu >= 0 && fcpu < 64 && !(core_of(fcpu) & pair)) {
        fmine = (DWORD_PTR)1 << fcpu; fpair = fmine | core_of(fcpu);
        if (!(proc & fmine)) fmine = fpair = 0;
    }
    /* CPU pass: rawSPU0 (the SPU job kernel the main thread waits on, ~98%
     * busy) gets the next core to itself as well -- it used to share the rest
     * mask, and an SMT sibling, with the SPURS lanes and rsx::thread.
     * PORT_SPU0_CPU=<cpu> (default 6 with >= 12 logical CPUs), -1 off. */
    int nlog = 0; for (DWORD_PTR m = proc; m; m &= m - 1) nlog++;
    const char* se = getenv("PORT_SPU0_CPU");
    const int scpu = se ? atoi(se) : (nlog >= 12 ? topo_cpu(3, 6) : -1);
    DWORD_PTR smine = 0, spair = 0;
    if (scpu >= 0 && scpu < 64) {
        smine = (DWORD_PTR)1 << scpu; spair = smine | core_of(scpu);
        if (!(proc & smine) || (spair & (pair | fpair))) smine = spair = 0;
    }
    /* Intel hybrid: hard pins only onto P-cores (cpu_profile.inc). */
    const DWORD_PTR pm = port_cpu_pmask();
    if (pm) {
        if (!(pm & mine)) { fprintf(stderr, "[affinity] CPU %d is not a P-core: no core pinning%c", cpu, 10); return 0; }
        if (fmine && !(pm & fmine)) fmine = fpair = 0;
        if (smine && !(pm & smine)) smine = spair = 0;
    }
    DWORD_PTR rest = proc & ~pair & ~fpair & ~spair;
    if (smine && (pm ? port_popcount_dt(rest & pm) : port_popcount_dt(rest)) < 4) {
        rest |= spair; smine = spair = 0;   /* keep >= 4 CPUs for everything else */
    }
    /* PORT_REST_SMT: what the "other threads" (SPURS lanes, rawSPU1, RSX
     * workers, driver, audio) may run on. 0 = only whole cores no
     * hot thread owns -- every pinned hot thread keeps its SMT sibling idle.
     * 1 = also the siblings of the rawSPU0 and FIFO cores (2 more logical
     * CPUs on 6C/12T); 2 = also the main thread's sibling. More room for the
     * SPURS lanes, at the cost of SMT contention on those hot threads.
     * spu0 (R2 default when unset) = only the rawSPU0 core's sibling: rawSPU0
     * is ~90% of a core of GETLLAR polling (native_hot_r2.md; with
     * SPU_FAST_LLPOLL it pauses between polls), so a lane there runs ~1.18x
     * slower (replay, 5600X: job 203 2013 -> 2369 us) instead of ~1.7x when
     * two lanes share a rest core (-> 3448 us). The FIFO core's sibling stays
     * idle: rsx::thread does real work. */
    const char* rs = getenv("PORT_REST_SMT");
    const int rest_smt = (!rs || !*rs || !_stricmp(rs, "spu0")) ? -1 : atoi(rs);
    if (rest_smt == -1) rest |= spair & ~smine;
    if (rest_smt >= 1) rest |= (fpair & ~fmine) | (spair & ~smine);
    if (rest_smt >= 2) rest |= pair & ~mine;
    /* The SPURS audio synth lane (one lane, ~98% of realtime even on a 5600X:
     * scratch\r2_audio_lowcore.md, scratch\cpu_nospin.md).
     *   PORT_SYNTH_CPU=<cpu>: hard-pin it there; that whole core leaves the
     *     rest mask (its SMT sibling stays idle), kept only while >= 4 CPUs
     *     remain for everything else.
     *   unset, exactly 12 logical CPUs (the 6C/12T profile): a soft ideal-
     *     processor hint on the last whole core of the rest mask, away from
     *     core 0's interrupts; it still runs anywhere in the rest mask.
     *   unset, > 12 logical CPUs: nothing (as before).
     * PORT_PLACE_AUDIO=0 = neither. */
    const char* yae = getenv("PORT_PLACE_AUDIO");
    const char* ye = getenv("PORT_SYNTH_CPU");
    int ycpu = -1, yideal = -1;
    DWORD_PTR ymine = 0;
    if (!(yae && *yae && atoi(yae) == 0)) {
        if (ye && *ye && atoi(ye) >= 0 && atoi(ye) < 64) {
            ycpu = atoi(ye);
            const DWORD_PTR ym = (DWORD_PTR)1 << ycpu, yp = ym | core_of(ycpu);
            const DWORD_PTR left = rest & ~yp;
            if ((proc & ym) && !(yp & (pair | fpair | spair)) && (!pm || (pm & ym)) &&
                (pm ? port_popcount_dt(left & pm) : port_popcount_dt(left)) >= 4) { ymine = ym; rest = left; }
            else fprintf(stderr, "[affinity] PORT_SYNTH_CPU=%d unusable (hot core, outside the mask or < 4 CPUs left): not pinned%c", ycpu, 10);
        } else if (!(ye && *ye) && nlog == 12) {
            for (int c = 63; c >= 0 && yideal < 0; c--) {
                const int f = topo_cpu(c, -1);
                if (f < 0 || f >= 64) continue;
                const DWORD_PTR cm = core_of(f);
                if ((cm & rest) == cm && (!pm || (pm >> f & 1))) yideal = f;
            }
        }
    }
    if (!(proc & mine) || !rest) return 0;
    /* Thread snapshot every 1 s while threads keep appearing, then every
     * PORT_KEEPER_MS (default 5000) -- each snapshot walks every thread of the
     * system, and at 1 Hz the two keepers were 4-7% CPU each. */
    const char* ke = getenv("PORT_KEEPER_MS");
    const DWORD idle_ms = ke && atoi(ke) >= 250 ? (DWORD)atoi(ke) : 5000;
    fprintf(stderr, "[affinity] main thread %lu -> CPU %d, RSX FIFO/rsx::thread -> CPU %d, rawSPU0 -> CPU %d, other threads -> mask 0x%llX     (rescan %lu ms, PORT_PIN_TOPO=%d PORT_REST_SMT=%s)%c",
            (unsigned long)s_dbg_main_tid, cpu, fmine ? fcpu : -1, smine ? scpu : -1, (unsigned long long)rest,
                (unsigned long)idle_ms, topo, rest_smt == -1 ? "spu0" : rest_smt >= 2 ? "2" : rest_smt == 1 ? "1" : "0", 10);
    if (ymine || yideal >= 0)
        fprintf(stderr, "[affinity] audio synth lane -> %s CPU %d (PORT_SYNTH_CPU=<cpu> pins, PORT_PLACE_AUDIO=0 off)%c",
                ymine ? "pinned to" : "ideal", ymine ? ycpu : yideal, 10);
    port_keeper_rest = (unsigned long long)rest;
    port_keeper_tid[0] = s_dbg_main_tid;
    InterlockedExchange(&port_keeper_state, 1);
    DWORD syn_done = 0;
    typedef HRESULT (WINAPI* gtd_t)(HANDLE, PWSTR*);
    static gtd_t gtd = (gtd_t)GetProcAddress(GetModuleHandleA("kernel32.dll"), "GetThreadDescription");
    DWORD fifo_done = 0, spu0_done = 0;
    static DWORD done[512]; static BYTE tries[512]; int nd = 0;
    const DWORD pid = GetCurrentProcessId();
    int quiet = 0;
    for (;;) {
        int fresh = 0;
        /* the d3d12 backend reports its FIFO thread; in RPCS3 mode the
         * equivalent is the thread named "rsx::thread" (below) */
        DWORD ftid = fmine ? (DWORD)rsx_fifo_host_tid() : 0;
        const DWORD stid = smine ? (DWORD)spu_raw_host_tid(0) : 0;
        if (stid && stid != spu0_done) {
            HANDLE sh = OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, stid);
            if (sh) { SetThreadAffinityMask(sh, smine); CloseHandle(sh); spu0_done = stid; fresh = 1; port_keeper_tid[2] = stid;
                      fprintf(stderr, "[affinity] rawSPU0 thread %lu pinned to CPU %d%c", (unsigned long)stid, scpu, 10); }
        }
        const DWORD ytid = (ymine || yideal >= 0) ? (DWORD)spurs_synth_host_tid() : 0;
        if (ytid && ytid != syn_done && ytid != stid && ytid != s_dbg_main_tid) {
            HANDLE yh = OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, ytid);
            if (yh) {
                if (ymine) SetThreadAffinityMask(yh, ymine);
                else SetThreadIdealProcessor(yh, (DWORD)yideal);
                CloseHandle(yh);
                /* the list moved to another lane: the old one rejoins the rest */
                if (ymine && syn_done) {
                    HANDLE oh = OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, syn_done);
                    if (oh) { SetThreadAffinityMask(oh, rest); CloseHandle(oh); }
                }
                syn_done = ytid; fresh = 1;
                if (ymine) port_keeper_tid[3] = ytid;
                fprintf(stderr, "[affinity] audio synth lane thread %lu %s CPU %d%c", (unsigned long)ytid,
                        ymine ? "pinned to" : "ideal", ymine ? ycpu : yideal, 10);
            }
        }
        HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 te; te.dwSize = sizeof te;
        if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) {
            do {
                if (te.th32OwnerProcessID != pid) continue;
                const DWORD tid = te.th32ThreadID;
                if (tid == stid) continue;
                if (ymine && tid == syn_done) continue;
                if (ftid && tid == ftid) {
                    if (fifo_done != ftid) {
                        HANDLE fh = OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, ftid);
                        if (fh) { SetThreadAffinityMask(fh, fmine); CloseHandle(fh); fifo_done = ftid; fresh = 1; port_keeper_tid[1] = ftid;
                                  fprintf(stderr, "[affinity] RSX FIFO thread %lu pinned to CPU %d%c", (unsigned long)ftid, fcpu, 10); }
                    }
                    continue;
                }
                int k = 0;
                while (k < nd && done[k] != tid) k++;
                if (k < nd && tries[k] == 0) continue;            /* placed for good */
                HANDLE th = OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, tid);
                if (!th) continue;
                /* threads name themselves just after they start: an unnamed
                 * one is looked at again for a few rounds */
                int named = 0, is_rsx = 0;
                PWSTR d = NULL;
                if (gtd && SUCCEEDED(gtd(th, &d)) && d && d[0]) { named = 1; is_rsx = !wcscmp(d, L"rsx::thread"); }
                if (d) LocalFree(d);
                if (is_rsx && fmine && !fifo_done) {
                    SetThreadAffinityMask(th, fmine); fifo_done = tid; port_keeper_tid[1] = tid;
                    fprintf(stderr, "[affinity] rsx::thread %lu pinned to CPU %d%c", (unsigned long)tid, fcpu, 10);
                } else if (k == nd) {
                    SetThreadAffinityMask(th, tid == s_dbg_main_tid ? mine : rest);
                }
                CloseHandle(th);
                if (k == nd && nd < 512) { done[nd] = tid; tries[nd] = (BYTE)(named || tid == s_dbg_main_tid ? 0 : 5); nd++; fresh = 1; }
                else if (k < nd) tries[k] = named ? 0 : (BYTE)(tries[k] - 1);
            } while (Thread32Next(snap, &te));
        }
        if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap);
        quiet = fresh ? 0 : quiet + 1;
        Sleep(quiet >= 5 ? idle_ms : 1000);
    }
}
/* v147: F6 = 10 s "pad watch". Hardware data breakpoints (debug registers)
 * on the main thread over the right-stick bytes of the guest's pad buffer
 * (port 0 GetData buffer +12, and the game's previous-frame copy +128 past
 * it); every instruction that touches them is counted by host address and
 * written to logs\padwatch.txt as module RVAs -- which lifted functions read
 * the look stick, i.e. where the camera turns it into yaw/pitch. */
extern "C" volatile u32 g_pad_data_ea0;
extern "C" volatile uint32_t port_pad_out_ea = 0;   /* set by func_000D4BC4 (game) */
extern "C" volatile uint32_t port_pad_slot_ea = 0, port_pad_obj_ea = 0;
/* v147g: func_002B12A0 runs for more than one controller object; remember the
 * latest slot of each (up to 4) and watch one of each. */
static volatile uint32_t s_pw_obj[4], s_pw_slot[4]; static volatile LONG s_pw_nobj;
extern "C" void port_pad_slot_note(uint32_t obj, uint32_t slot)
{
    port_pad_slot_ea = slot; port_pad_obj_ea = obj;
    LONG n = s_pw_nobj;
    for (LONG i = 0; i < n; i++) if (s_pw_obj[i] == obj) { s_pw_slot[i] = slot; return; }
    if (n < 4) { s_pw_obj[n] = obj; s_pw_slot[n] = slot; s_pw_nobj = n + 1; }
}
static volatile LONG s_pw_on = 0;
static struct { DWORD64 rip; LONG n; DWORD dr; DWORD tid; } s_pw_hits[128];
static volatile LONG s_pw_n = 0;
static LONG WINAPI pw_veh(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !s_pw_on) return EXCEPTION_CONTINUE_SEARCH;
    CONTEXT* c = ep->ContextRecord;
    const DWORD64 st = c->Dr6 & 0xF;
    if (!st) return EXCEPTION_CONTINUE_SEARCH;
    const DWORD64 rip = (DWORD64)ep->ExceptionRecord->ExceptionAddress;
    LONG n = s_pw_n; int found = 0;
    for (LONG i = 0; i < n && i < 128; i++)
        if (s_pw_hits[i].rip == rip) { s_pw_hits[i].n++; s_pw_hits[i].dr |= (DWORD)st; found = 1; break; }
    if (!found && n < 128) { s_pw_hits[n].rip = rip; s_pw_hits[n].n = 1; s_pw_hits[n].dr = (DWORD)st; s_pw_hits[n].tid = GetCurrentThreadId(); s_pw_n = n + 1; }
    c->Dr6 = 0;
    return EXCEPTION_CONTINUE_EXECUTION;
}
static int pw_set(DWORD tid, const DWORD64* a, int on)
{
    HANDLE th = OpenThread(THREAD_GET_CONTEXT | THREAD_SET_CONTEXT | THREAD_SUSPEND_RESUME, FALSE, tid);
    if (!th) return 0;
    SuspendThread(th);
    CONTEXT c; memset(&c, 0, sizeof c); c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    int ok = 0;
    if (GetThreadContext(th, &c)) {
        c.Dr0 = c.Dr1 = c.Dr2 = c.Dr3 = 0; c.Dr7 = 0;
        if (on) {
            DWORD64* dr[4] = { &c.Dr0, &c.Dr1, &c.Dr2, &c.Dr3 };
            for (int k = 0; k < 4; k++) {
                if (!a[k]) continue;
                /* 4 bytes when 4-aligned, else the 8 around it */
                const DWORD64 len = (a[k] & 3) ? 2 : 3;
                *dr[k] = (a[k] & 3) ? (a[k] & ~7ull) : a[k];
                c.Dr7 |= (1ull << (2 * k)) | (3ull << (16 + 4 * k)) | (len << (18 + 4 * k));
            }
        }
        c.Dr6 = 0;
        ok = SetThreadContext(th, &c) ? 1 : 0;
    }
    ResumeThread(th);
    CloseHandle(th);
    return ok;
}
extern "C" volatile uint32_t g_port_opts_ea;   /* cellPad.c */
static void pad_watch_run(void)
{
    const u32 ea = g_pad_data_ea0;
    if (!ea || !vm_base || !s_dbg_main_tid) { fprintf(stderr, "[padwatch] no pad buffer yet%c", 10); return; }
    static PVOID h = NULL;
    if (!h) h = AddVectoredExceptionHandler(1, pw_veh);
    s_pw_n = 0;
    /* v147b: watch the game's converted stick floats (right X/Y) once known */
    /* v147c: one slot of the input history ring (64 slots, one per frame):
     * every time the ring comes round to it (~1 s) its readers hit. */
    /* v147d: the slot's remapped axes +0x10..+0x1C (func_002B12A0 writes
     * them from the control-scheme table at obj+0x1AC0) -- the values the
     * camera actually consumes. */
    const u32 po = port_pad_slot_ea;
    DWORD64 a[4] = { 0, 0, 0, 0 };
    /* v158: the player's own controller object (its layout table is the
     * options block the mouse look found), LEFT stick: remapped +0x10/+0x14
     * and raw +0x40/+0x44 -- to find what reads it during a Menial grab. */
    u32 pslot = 0;
    for (LONG i = 0; i < s_pw_nobj; i++)
        if (g_port_opts_ea && vm_read32(s_pw_obj[i] + 0x1AC0) == g_port_opts_ea) pslot = s_pw_slot[i];
    if (!pslot && s_pw_nobj) pslot = s_pw_slot[0];
    if (pslot) { a[0] = (DWORD64)(vm_base + pslot + 0x10); a[1] = (DWORD64)(vm_base + pslot + 0x14);
                 a[2] = (DWORD64)(vm_base + pslot + 0x40); a[3] = (DWORD64)(vm_base + pslot + 0x44); }
    else { a[0] = (DWORD64)(vm_base + ea + 12); a[1] = (DWORD64)(vm_base + ea + 12 + 128); }
    s_pw_on = 1;
    /* v147f: every thread of the process -- debug registers are per thread,
     * and the code that reads the look axes is not on the main thread. */
    static DWORD tids[512]; int nt = 0;
    { HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
      THREADENTRY32 te; te.dwSize = sizeof te;
      if (snap != INVALID_HANDLE_VALUE && Thread32First(snap, &te)) {
          do { if (te.th32OwnerProcessID == GetCurrentProcessId() && te.th32ThreadID != GetCurrentThreadId() && nt < 512)
                   tids[nt++] = te.th32ThreadID; } while (Thread32Next(snap, &te));
      }
      if (snap != INVALID_HANDLE_VALUE) CloseHandle(snap); }
    int ok = 0;
    for (int i = 0; i < nt; i++) ok += pw_set(tids[i], a, 1);
    fprintf(stderr, "[padwatch] F6: watching %s 0x%08X for 10 s (%d of %d threads armed)%c", po ? "input history slot" : "pad buffer", po ? po : ea, ok, nt, 10);
    Sleep(10000);
    { const DWORD64 z[4] = { 0, 0, 0, 0 }; for (int i = 0; i < nt; i++) pw_set(tids[i], z, 0); }
    Sleep(50);
    s_pw_on = 0;
    const DWORD64 mb = (DWORD64)GetModuleHandleA(NULL);
    static int s_pw_run = 0; char pwn[64]; snprintf(pwn, sizeof pwn, "logs\\padwatch_%d.txt", ++s_pw_run);
    FILE* f = fopen(pwn, "w");
    if (f) {
        fprintf(f, "# pad buffer 0x%08X, history slot 0x%08X (object 0x%08X), module base 0x%llX, %ld objects:", ea, po, port_pad_obj_ea, (unsigned long long)mb, (long)s_pw_nobj);
        for (LONG i = 0; i < s_pw_nobj; i++) fprintf(f, " obj 0x%08X slot 0x%08X (dr%ld);", s_pw_obj[i], s_pw_slot[i], (long)i);
        fputc(10, f);
        for (LONG i = 0; i < s_pw_n && i < 128; i++)
            fprintf(f, "rva=0x%llX hits=%ld dr=%lu tid=%lu\n", (unsigned long long)(s_pw_hits[i].rip - mb), s_pw_hits[i].n, s_pw_hits[i].dr, s_pw_hits[i].tid);
        fclose(f);
    }
    fprintf(stderr, "[padwatch] done: %ld instruction sites -> %s%c", (long)s_pw_n, pwn, 10);
}
static DWORD WINAPI pad_watch_thread(LPVOID) { pad_watch_run(); return 0; }
static DWORD WINAPI debug_console(LPVOID param)
{
    const char* path = (const char*)param;
    diag_thread_register();
    char outpath[1024];
    snprintf(outpath, sizeof outpath, "%s.out", path);

    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&debug_console, &self);
    const DWORD t0 = GetTickCount();
    fprintf(stderr, "[dbg] console on '%s' -- write a command, read '%s'%c",
            path, outpath, 10);

    int f11_was = 0, f9_was = 0, f8_was = 0, f6_was = 0;
    for (int it = 0;; it++) {
        Sleep(20);
        /* Resistance port (v132): F9 = record the next 20 s of the game's
         * 8-channel sound mix to logs\audiorec_N.wav (cellAudio.c). */
        { const int down = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
          if (down && !f9_was && g_audio_rec_blocks <= 0) {
              InterlockedIncrement(&g_audio_rec_seq);
              InterlockedExchange(&g_audio_rec_blocks, 20 * 48000 / 256);
              fprintf(stderr, "[dbg] F9: recording 20 s of game audio%c", 10);
          }
          f9_was = down; }
        /* v142: F8 = a 20 s frame trace on its own (logs\ftrace_reqN.txt), no
         * sampling profiler: the profiler suspends threads ~1000 times a second
         * and its own start-up made 100 ms frames, which is exactly what a
         * stutter hunt must not contain. */
        /* v163i: F5 = dump the game's data/bss (guest 0x10000000..0x10500000) to
         * logs\memdump_N.bin -- diff two dumps taken on different settings. */
        { static int f5_was = 0; static int f5_n = 0;
          const int down = (GetAsyncKeyState(VK_F5) & 0x8000) != 0;
          if (down && !f5_was) {
              extern uint8_t* vm_base;
              char fp[1024]; snprintf(fp, sizeof fp, "%s", path);
              char* sl = strrchr(fp, 92);
              if (sl && vm_base) { snprintf(sl + 1, 64, "memdump_%llu.bin", (unsigned long long)GetTickCount64() / 1000ull); (void)f5_n;
                  FILE* ff = fopen(fp, "wb");
                  /* page by page: uncommitted pages (demand-committed VM) read as zeros --
                   * a single fwrite of the range failed on the first hole */
                  if (ff) { static uint8_t pg[4096];
                      for (uint32_t o = 0; o < 0x500000u; o += 4096u) {
                          MEMORY_BASIC_INFORMATION mi; const uint8_t* src = vm_base + 0x10000000u + o;
                          if (VirtualQuery(src, &mi, sizeof mi) && mi.State == MEM_COMMIT &&
                              !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) memcpy(pg, src, 4096);
                          else memset(pg, 0, 4096);
                          fwrite(pg, 1, 4096, ff); }
                      fclose(ff); }
                  fprintf(stderr, "[dbg] F5: %s%c", fp, 10); }
          }
          f5_was = down; }
        /* v147: F6 = pad watch (see pad_watch_run) */
        { const int down = (GetAsyncKeyState(VK_F6) & 0x8000) != 0;
          if (down && !f6_was) { HANDLE t = CreateThread(NULL, 0, pad_watch_thread, NULL, 0, NULL); if (t) CloseHandle(t); }
          f6_was = down; }
        /* v147: the trace moved F8 -> F7 -- F8 is the mouse release key
         * (controls.txt mouse_release_key), so pressing it let go of the mouse. */
        { const int down = (GetAsyncKeyState(VK_F7) & 0x8000) != 0;
          if (down && !f8_was) {
              char fp[1024]; snprintf(fp, sizeof fp, "%s", path);
              char* sl = strrchr(fp, 92);
              if (sl) { strcpy(sl + 1, "ftrace.now");
                        FILE* ff = fopen(fp, "wb"); if (ff) { fputs("20", ff); fclose(ff); } }
              fprintf(stderr, "[dbg] F7: 20 s frame trace%c", 10);
          }
          f8_was = down; }
        /* F11 edge: the "pressed since last call" bit (& 1) is shared with
         * every other caller in the session (the launcher process polls it
         * too), so it can be eaten; the key-down bit at 20 ms is not. */
        { const SHORT ks = GetAsyncKeyState(VK_F11);
          const int down = (ks & 0x8000) != 0;
          const int edge = down && !f11_was;
          f11_was = down;
          if (edge && s_dbg_main_tid) {
              diag_lock(INFINITE);
              s_dbg_out = fopen(outpath, "ab");
              dbg_printf("%c[dbg] > F11: prof main %lu 6 + render, FIFO, raw SPUs, SPURS lanes together%c", 10, (unsigned long)s_dbg_main_tid, 10);
              fprintf(stderr, "[dbg] F11: profiling main/render/FIFO/raw SPUs/SPURS lanes for 6 s%c", 10);
              /* ...and a 10 s frame trace alongside (logs\ftrace.now). */
              { char fp[1024]; snprintf(fp, sizeof fp, "%s", path);
                char* sl = strrchr(fp, 92);
                if (sl) { strcpy(sl + 1, "ftrace.now");
                          FILE* ff = fopen(fp, "wb"); if (ff) { fputs("10", ff); fclose(ff); } } }
              dbg_prof_frame_threads_cpu(6);
              dbg_fifo_mhist(3);
              if (s_dbg_out) { fclose(s_dbg_out); s_dbg_out = NULL; }
              diag_unlock();
              fprintf(stderr, "[dbg] F11 profile written%c", 10);
              f11_was = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
              continue;
          } }
        /* Resistance port: automatic F11. Once a second, the guest flip
         * rate; two seconds in a row under PORT_AUTOPROF_FPS (default 26) but
         * above 8 (not a load screen or pause) -> profile the main thread and
         * take a 10 s frame trace, at most twice per run. PORT_AUTOPROF=0 off. */
        if (it % 50 == 0 && s_dbg_main_tid) {
            static int ap_on = -1, ap_fps = 26, ap_done = 0, ap_low = 0, ap_hot = 0, ap_hot_done = 0;
            static unsigned ap_last = 0;
            if (ap_on < 0) { const char* e = getenv("PORT_AUTOPROF"); ap_on = e ? atoi(e) : 0;   /* v142: off by default -- the profile itself stalls the game */
                             /* v126: game.self only -- the front end's menus run below
                              * the gameplay target and would use up both profiles */
                             { const char* bp = getenv("PS3_BOOT_PATH");
                               if (!bp || !strstr(bp, "game.self")) ap_on = 0; }
                             /* v126: 3/4 of the frame-rate target (PORT_FPS, default 60) */
                             const char* r = getenv("PORT_FPS");
                             int tgt = (r && *r) ? atoi(r) : 60;
                             if (r && (*r == 'o' || *r == 'O')) tgt = 30;
                             if (tgt <= 0) tgt = 60; if (tgt > 120) tgt = 120; if (tgt < 30) tgt = 30;
                             ap_fps = tgt * 3 / 4;
                             const char* f = getenv("PORT_AUTOPROF_FPS"); if (f) ap_fps = atoi(f); }
            const unsigned fc = cellGcm_flip_request_count();
            const unsigned d = fc - ap_last; ap_last = fc;
            /* movies set VSYNC flips (SetFlipMode 2; gameplay uses HSYNC, 1)
             * and play at their own 30 fps: not a dip */
            if (ap_on && ap_done < 2 && d > 8 && d < (unsigned)ap_fps && cellGcm_get_flip_mode() != 2)
                ap_low++; else ap_low = 0;
            /* v126: or the RSX render thread pinned (render_frame >= 85% of
             * the PERF window three seconds running), once per run */
            { const int ld = rsx_perf_render_load();
              if (ap_on && !ap_hot_done && d > 8 && ld >= 85) ap_hot++; else ap_hot = 0; }
            if (ap_low >= 2 || ap_hot >= 3) {
                if (ap_hot >= 3) ap_hot_done = 1; else ap_done++;
                ap_low = 0; ap_hot = 0;
                diag_lock(INFINITE);
                s_dbg_out = fopen(outpath, "ab");
                dbg_printf("%c[dbg] > F11: prof main %lu 6 (auto, %u fps, render load %d%%) + render, FIFO, raw SPUs, SPURS lanes together%c",
                           10, (unsigned long)s_dbg_main_tid, d, rsx_perf_render_load(), 10);
                fprintf(stderr, "[dbg] auto-profile: %u fps -- profiling main/render/FIFO/raw SPUs/SPURS lanes for 6 s%c", d, 10);
                { char fp[1024]; snprintf(fp, sizeof fp, "%s", path);
                  char* sl = strrchr(fp, 92);
                  if (sl) { strcpy(sl + 1, "ftrace.now");
                            FILE* ff = fopen(fp, "wb"); if (ff) { fputs("10", ff); fclose(ff); } } }
                /* v124: the dips are on the RSX side now -- the render thread
                 * (D3D12 recording) and the FIFO thread (decode + prepass) first,
                 * then the main thread */
                dbg_prof_frame_threads_cpu(6);
                if (s_dbg_out) { fclose(s_dbg_out); s_dbg_out = NULL; }
                diag_unlock();
                fprintf(stderr, "[dbg] auto-profile written%c", 10);
                ap_last = cellGcm_flip_request_count();
                continue;
            }
        }
        if (it % 5) continue;   /* the command file every 100 ms */
        FILE* f = fopen(path, "rb");
        if (!f) continue;
        char cmd[512] = {0};
        if (!fgets(cmd, sizeof cmd, f)) { fclose(f); continue; }
        fclose(f);
        char* nl = strpbrk(cmd, "\r\n"); if (nl) *nl = 0;
        if (!cmd[0]) continue;
        FILE* t = fopen(path, "wb"); if (t) fclose(t);   /* consume it */

        diag_lock(INFINITE);
        s_dbg_out = fopen(outpath, "ab");
        dbg_printf("%c[dbg] > %s%c", 10, cmd, 10);

        char verb[64] = {0};
        unsigned a = 0, b = 0, c = 0;
        sscanf(cmd, "%63s", verb);

        if (!strcmp(verb, "help")) {
            dbg_printf("  threads          stacks of every guest thread, symbolised%c", 10);
            dbg_printf("  prof <tid> [s]   sample one host thread ~1kHz, hottest functions%c", 10);
            dbg_printf("  hle              last HLE call the runtime dispatched%c", 10);
            dbg_printf("  stat             flips, HLE breadcrumb, uptime%c", 10);
            dbg_printf("  mem <hex> [len]  hexdump guest memory%c", 10);
            dbg_printf("  poke32 <hex> <v> write a guest u32%c", 10);
            dbg_printf("  knobs [prefix]   diagnostics this run was started with%c", 10);
        } else if (!strcmp(verb, "threads")) {
            dump_threads("console", self);
        } else if (!strcmp(verb, "find32") && sscanf(cmd, "%*s %x", &a) == 1) {
            /* find32 <hex>: every aligned big-endian u32 equal to <hex> in committed
             * guest memory below 0xC0000000 (first 4096 hits). */
            const uint32_t be = ((a & 0xFF) << 24) | ((a & 0xFF00) << 8) | ((a >> 8) & 0xFF00) | (a >> 24);
            int hits = 0;
            for (uintptr_t p = 0; p < 0xC0000000u && hits < 4096 && vm_base; ) {
                MEMORY_BASIC_INFORMATION mi;
                if (!VirtualQuery(vm_base + p, &mi, sizeof mi)) break;
                const uintptr_t end = (uintptr_t)((uint8_t*)mi.BaseAddress + mi.RegionSize) - (uintptr_t)vm_base;
                if (mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
                    for (uintptr_t q = p & ~3u; q + 4 <= end && q < 0xC0000000u && hits < 4096; q += 4)
                        if (*(const uint32_t*)(vm_base + q) == be) { dbg_printf("  0x%08X%c", (unsigned)q, 10); hits++; }
                p = end;
            }
            dbg_printf("  %d hit(s)%c", hits, 10);
        } else if (!strcmp(verb, "qbset") && sscanf(cmd, "%*s %x %x", &a, &b) == 2) {
            /* qbset <name-crc> <value>: set every integer QB struct member with
             * that name. A member is 16 bytes: xx 01|81 00 00 | name | value | next,
             * big-endian (GH3: bot_play, unlocked). Prints how many it set. */
            const uint32_t be_name = ((a & 0xFF) << 24) | ((a & 0xFF00) << 8) | ((a >> 8) & 0xFF00) | (a >> 24);
            const uint32_t be_val  = ((b & 0xFF) << 24) | ((b & 0xFF00) << 8) | ((b >> 8) & 0xFF00) | (b >> 24);
            unsigned n = 0;
            for (uintptr_t p = 0; p < 0xC0000000u && vm_base; ) {
                MEMORY_BASIC_INFORMATION mi;
                if (!VirtualQuery(vm_base + p, &mi, sizeof mi)) break;
                const uintptr_t end = (uintptr_t)((uint8_t*)mi.BaseAddress + mi.RegionSize) - (uintptr_t)vm_base;
                if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)))
                    for (uintptr_t q = (p + 4) & ~3u; q + 8 <= end; q += 4)
                        if (*(const uint32_t*)(vm_base + q) == be_name) {
                            /* type word: any flags byte, then 0x01 or 0x81 (integer), 00 00;
                             * only 0/1 values change -- an unlocked tag is a flag. */
                            const uint8_t* t = vm_base + q - 4;
                            const uint32_t v = *(const uint32_t*)(vm_base + q + 4);
                            if ((t[1] == 0x01 || t[1] == 0x81) && !t[2] && !t[3] &&
                                (v == 0 || v == 0x01000000u)) {
                                *(uint32_t*)(vm_base + q + 4) = be_val; n++;
                            }
                        }
                p = end;
            }
            dbg_printf("  qbset 0x%08X = %u: %u member(s)%c", a, b, n, 10);
        } else if (!strcmp(verb, "profname")) {
            /* profname <guest-thread-name-prefix> [s] */
            char nm[64] = {0}; unsigned sec = 5;
            sscanf(cmd, "%*s %63s %u", nm, &sec);
            const unsigned long ht = ppu_host_tid_by_name(nm);
            dbg_printf("  '%s' -> host tid %lu%c", nm, ht, 10);
            if (ht) dbg_prof((DWORD)ht, sec ? sec : 5);
        } else if (!strcmp(verb, "profrsx")) {
            /* profrsx [s]: the RSX render thread, then the FIFO thread */
            sscanf(cmd, "%*s %u", &a); if (!a) a = 4;
            const unsigned long rt = rsx_render_host_tid(), ft = rsx_fifo_host_tid();
            dbg_printf("  render tid %lu, FIFO tid %lu%c", rt, ft, 10);
            if (rt) dbg_prof((DWORD)rt, a);
            if (ft) dbg_prof((DWORD)ft, a);
        } else if (!strcmp(verb, "profthr")) {
            /* profthr <host thread name, e.g. rsx::thread> [s]: by thread description */
            char nm[64] = {0}; unsigned sec = 5;
            sscanf(cmd, "%*s %63s %u", nm, &sec);
            DWORD ht = 0;
            HANDLE sn = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
            THREADENTRY32 te; te.dwSize = sizeof te;
            if (sn != INVALID_HANDLE_VALUE) {
                for (BOOL ok = Thread32First(sn, &te); ok && !ht; ok = Thread32Next(sn, &te)) {
                    if (te.th32OwnerProcessID != GetCurrentProcessId()) continue;
                    char tn[128]; thr_name(te.th32ThreadID, tn, sizeof tn);
                    if (!strcmp(tn, nm)) ht = te.th32ThreadID;
                }
                CloseHandle(sn);
            }
            dbg_printf("  '%s' -> host tid %lu%c", nm, (unsigned long)ht, 10);
            if (ht) dbg_prof(ht, sec ? sec : 5);
        } else if (!strcmp(verb, "proflane") && sscanf(cmd, "%*s %u %u", &a, &b) >= 1) {
            /* proflane <SPURS lane> [s]: 0-2 = SPU 0-2, 3+ = extra lanes */
            const unsigned long ht = spurs_lane_host_tid(a);
            dbg_printf("  lane %u -> host tid %lu%c", a, ht, 10);
            if (ht) dbg_prof((DWORD)ht, b ? b : 5);
        } else if (!strcmp(verb, "prof") && sscanf(cmd, "%*s %u %u", &a, &b) >= 1) {
            dbg_prof((DWORD)a, b ? b : 5);
        } else if (!strcmp(verb, "mtrace") && sscanf(cmd, "%*s %u", &a) == 1) {
            g_port_trace_left = (int)a;
            dbg_printf("  tracing the next %u FIFO methods into the run log%c", a, 10);
        } else if (!strcmp(verb, "pad")) {
            /* pad <hexbuttons> <lx> <ly> <rx> <ry> <ms>: hold on port 0 (sticks 0..255, 128 = centre) */
            unsigned bt = 0, lx = 128, ly = 128, rx = 128, ry = 128, ms = 500;
            sscanf(cmd, "%*s %x %u %u %u %u %u", &bt, &lx, &ly, &rx, &ry, &ms);
            g_pad_inj_clear = 0; g_pad_inj_btn = bt; g_pad_inj_sticks = ((lx & 255) << 24) | ((ly & 255) << 16) | ((rx & 255) << 8) | (ry & 255);
            g_pad_inj_until = ps3_ms_now() + ms;
            dbg_printf("  pad btn=0x%04X l=(%u,%u) r=(%u,%u) for %u ms%c", bt, lx, ly, rx, ry, ms, 10);
        } else if (!strcmp(verb, "spu")) {
            spu_dbg_dump_all(dbg_out_str);
        } else if (!strcmp(verb, "spuls") && sscanf(cmd, "%*s %u %x %u", &a, &b, &c) >= 2) {
            spu_dbg_dump_ls(a, b, c, dbg_out_str);
        } else if (!strcmp(verb, "hle")) {
            dbg_printf("  last HLE = 0x%08X (%s)%c", g_last_hle_nid,
                       g_last_hle_name ? g_last_hle_name : "", 10);
        } else if (!strcmp(verb, "stat")) {
            dbg_printf("  uptime   %.1f s%c", (GetTickCount() - t0) / 1000.0, 10);
            dbg_printf("  flips    %u%c", cellGcm_flip_request_count(), 10);
            dbg_printf("  last HLE 0x%08X (%s)%c", g_last_hle_nid,
                       g_last_hle_name ? g_last_hle_name : "", 10);
            dbg_printf("  vm_base  %s%c", vm_base ? "live" : "not mapped", 10);
        } else if (!strcmp(verb, "mem") && sscanf(cmd, "%*s %x %u", &a, &b) >= 1) {
            dbg_mem(a, b);
        } else if (!strcmp(verb, "freecam")) {
            /* freecam toggle: photo mode on/off (F7); freecam fly <right> <up> <fwd> <yaw deg> <pitch deg>: move it once */
            char sub[16] = {0}; double r = 0, u = 0, fw = 0, yw = 0, pt = 0;
            sscanf(cmd, "%*s %15s %lf %lf %lf %lf %lf", sub, &r, &u, &fw, &yw, &pt);
            if (!strcmp(sub, "fly")) r2_freecam_input(r, u, fw, yw * 0.017453292519943295, pt * 0.017453292519943295);
            else r2_photo_toggle_request();
            dbg_printf("  freecam %s%c", sub, 10);
        } else if (!strcmp(verb, "poke32") && sscanf(cmd, "%*s %x %x", &a, &b) == 2) {
            if (vm_base) {
                uint32_t be = ((b & 0xFF) << 24) | ((b & 0xFF00) << 8) |
                              ((b >> 8) & 0xFF00) | ((b >> 24) & 0xFF);
                memcpy(vm_base + a, &be, 4);
                dbg_printf("  [0x%08X] = 0x%08X%c", a, b, 10);
            } else dbg_printf("  vm_base not live yet%c", 10);
        } else if (!strcmp(verb, "fsnap")) {
            float lo = 0, hi = 0;
            if (sscanf(cmd, "%*s %f %f", &lo, &hi) == 2) dbg_fsnap(lo, hi);
            else dbg_printf("  fsnap <lo> <hi>%c", 10);
        } else if (!strcmp(verb, "fkeep")) {
            char op[16] = {0}; sscanf(cmd, "%*s %15s", op); dbg_fkeep(op);
        } else if (!strcmp(verb, "flist")) {
            sscanf(cmd, "%*s %u", &a); dbg_flist(a);
        } else if (!strcmp(verb, "projscan")) {
            dbg_projscan();
        } else if (!strcmp(verb, "pokef") && sscanf(cmd, "%*s %x", &a) == 1) {
            float f = 0; sscanf(cmd, "%*s %*x %f", &f);
            uint32_t v; memcpy(&v, &f, 4);
            v = (v >> 24) | ((v >> 8) & 0xFF00u) | ((v << 8) & 0xFF0000u) | (v << 24);
            if (vm_base) { memcpy(vm_base + a, &v, 4); dbg_printf("  [0x%08X] = %g%c", a, f, 10); }
        } else if (!strcmp(verb, "knobs")) {
            char pfx[64] = {0};
            sscanf(cmd, "%*s %63s", pfx);
            dbg_knobs(pfx);
        } else {
            dbg_printf("  ? '%s' -- try 'help'%c", verb, 10);
        }

        if (s_dbg_out) { fclose(s_dbg_out); s_dbg_out = NULL; }
        diag_unlock();
    }
    return 0;
}

/* Resistance port: FREEZE_RELAUNCH=<secs>. If the frame counter stops for
 * <secs> after the game has been running, write every thread's stack and the
 * SPU register files to logs\freeze_<n>.txt, start a fresh copy of this
 * program with the same command line, environment and console, and end this
 * one -- so a freeze costs a restart, not a person at the keyboard. */
extern "C" volatile int g_r2pc_paused;   /* r2_pcport.cpp: paused on purpose (not a freeze) */
static DWORD WINAPI freeze_relauncher(LPVOID)
{
    const char* e = getenv("FREEZE_RELAUNCH");
    const unsigned secs = e ? (unsigned)atoi(e) : 0;
    if (!secs) return 0;
    diag_thread_register();
    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&freeze_relauncher, &self);
    unsigned last = 0, still = 0;
    for (;;) {
        Sleep(1000);
        const unsigned f = cellGcm_flip_request_count();
        if (f != last || f < 200 || g_r2pc_paused) { last = f; still = 0; continue; }
        if (++still < secs) continue;
        static int n = 0;
        { char fn[64]; snprintf(fn, sizeof fn, "logs\\freeze_%lu_%d.txt", (unsigned long)GetTickCount(), n++);
          /* another report may be running; wait for it, but never let it stop the relaunch */
          if (diag_lock(15000)) {
              s_dbg_out = fopen(fn, "wb");
              dbg_printf("[freeze] frame counter stuck at %u for %u s%c", f, secs, 10);
              dump_threads("freeze", self);
              spu_dbg_dump_all(dbg_out_str);
              if (s_dbg_out) { fclose(s_dbg_out); s_dbg_out = NULL; }
              diag_unlock();
          } else fn[0] = 0;
          fprintf(stderr, "[freeze] stuck at flip %u -- state in %s, relaunching%c", f,
                  fn[0] ? fn : "(none: another report held the lock)", 10); fflush(stderr); }
        STARTUPINFOA si; PROCESS_INFORMATION pi;
        ZeroMemory(&si, sizeof si); si.cb = sizeof si;
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdInput  = GetStdHandle(STD_INPUT_HANDLE);
        si.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
        si.hStdError  = GetStdHandle(STD_ERROR_HANDLE);
        ZeroMemory(&pi, sizeof pi);
        char exe[MAX_PATH]; GetModuleFileNameA(NULL, exe, MAX_PATH);
        char* cl = _strdup(GetCommandLineA());
        if (CreateProcessA(exe, cl, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        }
        TerminateProcess(GetCurrentProcess(), 3);
    }
}

/* v126: movie-end watchdog. York's black screen after a cutscene looked like
 * a movie that reached its end without the title moving on (the screen still
 * flips, so FREEZE_RELAUNCH never fires). If 20 s pass after the decoder's
 * EndSeq with no StartSeq/Close/Open and the display still in movie mode
 * (the title sets VSYNC flips for movies, HSYNC for gameplay), write every
 * thread's stack and the SPU
 * state to logs\moviehang_<tick>.txt once, so the next report says where it
 * waits. PORT_MOVIE_WATCHDOG=0 turns it off; =<secs> changes the delay. */
extern "C" unsigned long long cellVdec_endseq_pending_ms(void);
static DWORD WINAPI movie_watchdog(LPVOID)
{
    const char* e = getenv("PORT_MOVIE_WATCHDOG");
    const unsigned secs = e ? (unsigned)atoi(e) : 20u;
    if (!secs) return 0;
    diag_thread_register();
    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&movie_watchdog, &self);
    unsigned long long done_for = 0;
    for (;;) {
        Sleep(1000);
        const unsigned long long t = cellVdec_endseq_pending_ms();
        if (!t || t == done_for) continue;
        const unsigned long long now = ps3_ms_now();
        if (now < t || now - t < (unsigned long long)secs * 1000ull) continue;
        /* a movie that ended properly hands the screen back to gameplay
         * (SetFlipMode 1); York's hang stayed in movie mode (2) */
        if (cellGcm_get_flip_mode() != 2) { done_for = t; continue; }
        if (!diag_lock(0)) continue;   /* another report is running: try again next second */
        done_for = t;
        char fn[64]; snprintf(fn, sizeof fn, "logs\\moviehang_%lu.txt", (unsigned long)GetTickCount());
        s_dbg_out = fopen(fn, "wb");
        dbg_printf("[moviehang] decoder EndSeq %llu ms ago and nothing since; flips %u, flip mode %u%c",
                   now - t, cellGcm_flip_request_count(), (unsigned)cellGcm_get_flip_mode(), 10);
        dump_threads("moviehang", self);
        spu_dbg_dump_all(dbg_out_str);
        if (s_dbg_out) { fclose(s_dbg_out); s_dbg_out = NULL; }
        diag_unlock();
        fprintf(stderr, "[moviehang] movie ended %u s ago and the game has not moved on -- state in %s%c",
                secs, fn, 10); fflush(stderr);
    }
}

/* R2 respawn stall (Bryce Canyon, RTX 4070 laptop): after a death the screen stayed black ~20 s with
 * no flip, the main thread idle (not in [thrcpu]), no file reads, the RSX FIFO empty -- and the game
 * went on the moment the window lost focus, before its frame loop reached the focus pause.
 * PORT_NOFLIP_WATCHDOG=<secs> (default 5; 0 = off): when the game has not flipped for that long
 * while it is not paused on purpose, say once per stall what the main thread waits on -- the HLE
 * each guest thread is inside and every guest thread's lr (both in the log), the main thread's
 * guest waits over the next second (usleep spin / sleep, lwmutex, lwcond, yields), whether the game
 * still polls the pad and the port 0 pad state it last read -- and write the thread stacks (twice,
 * 1 s apart) and the SPU state to logs\noflip_<tick>.txt (the first 3 stalls of a run).
 * PORT_NOFLIP_NUDGE=<ms> (default 500; 0 = off): then release all input for that long, the only
 * game-visible part of an alt-tab before the focus pause parks the frame loop, and report whether
 * the flips came back -- so the next log tells whether the input was what the game waited on. */
extern "C" volatile unsigned long long g_pad_release_until;   /* cellPad.c */
extern "C" volatile long g_pad_getdata_n;                      /* cellPad.c */
extern "C" volatile long g_fs_guest_reads;                     /* ppu_fs.cpp */
static void noflip_file_only(const char* s) { if (s_dbg_out) fputs(s, s_dbg_out); }
/* RSX_STALL_DIAG_MS=<ms> (default 5000; 0 = off): polled from the noflip watchdog thread. On by default again (issue #32: the
 * same freeze in a release build, with nothing in the log to say why). Read-only, a few loads every 250 ms. When the RSX's
 * GET has not moved for that long while PUT is elsewhere (report #153831: the game's "GPU sit and spin
 * timeout" after ~20 min), say once per stall in run.log what the puller sits on -- decoded command at
 * GET, a jump-to-self park or a semaphore acquire with the label's value -- and the raw SPUs' state. */
extern "C" int r2rsx_stall_poll(unsigned stall_ms, int may_report, char* out, unsigned cap);   /* rpcs3_bridge */
extern "C" int spu_raw_dbg_line(unsigned n, char* out, unsigned cap);          /* spu_raw.c */
static char s_rsx_stall_last[2048];
static void rsx_stall_raw_spus(void (*out)(const char*))
{
    char l[256];
    for (unsigned n = 0; n < 2; n++) {
        char s[200];
        spu_raw_dbg_line(n, s, sizeof s);
        snprintf(l, sizeof l, "[rsx-stall] %s%c", s, 10);
        out(l);
    }
}
static void rsx_stall_err(const char* s) { fputs(s, stderr); }
static void rsx_stall_poll_once(unsigned stall_ms)
{
    static unsigned reports = 0;
    char buf[2048];
    /* only a logged stall is used up and gets a "GET moves again" line, so both stay within the cap */
    if (!stall_ms || !r2rsx_stall_poll(stall_ms, !g_r2pc_paused && reports < 8, buf, sizeof buf)) return;
    reports++;
    snprintf(s_rsx_stall_last, sizeof s_rsx_stall_last, "%s", buf);
    fprintf(stderr, "%s (RSX_STALL_DIAG_MS=0 off)%c", buf, 10);
    rsx_stall_raw_spus(rsx_stall_err);
    fflush(stderr);
}
static DWORD WINAPI noflip_watchdog(LPVOID)
{
    static const unsigned secs = [] { const char* e = getenv("PORT_NOFLIP_WATCHDOG"); return (e && *e) ? (unsigned)atoi(e) : 5u; }();
    static const unsigned nudge_ms = [] { const char* e = getenv("PORT_NOFLIP_NUDGE"); const int v = (e && *e) ? atoi(e) : 500;
                                          return v <= 0 ? 0u : (unsigned)(v > 5000 ? 5000 : v); }();
    static const unsigned stall_ms = [] { const char* e = getenv("RSX_STALL_DIAG_MS"); const int v = (e && *e) ? atoi(e) : 5000;
                                          return v <= 0 ? 0u : (unsigned)(v < 500 ? 500 : v); }();
    if (!secs && !stall_ms) return 0;
    diag_thread_register();
    SetThreadDescription(GetCurrentThread(), L"noflip watchdog");
    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&noflip_watchdog, &self);
    unsigned last = 0, dumps = 0;
    ULONGLONG since = GetTickCount64(), nudged = 0, told_nudge = 0;
    long fs_since = g_fs_guest_reads;
    int reported = 0;
    for (;;) {
        Sleep(250);
        rsx_stall_poll_once(stall_ms);
        if (!secs) continue;
        const unsigned f = cellGcm_flip_request_count();
        const ULONGLONG now = GetTickCount64();
        if (f != last || f < 200 || g_r2pc_paused) {
            if (reported && f != last)
                fprintf(stderr, "[noflip] flips resumed after %.1f s without one%s%c", (double)(now - since) / 1000.0,
                        nudged ? (now - nudged <= 1500 ? " -- right after the input release (the game waited on its input)"
                                                       : " -- not right after the input release")
                               : (g_r2pc_paused ? " (paused meanwhile)" : ""), 10);
            last = f; since = now; reported = 0; nudged = told_nudge = 0;
            fs_since = g_fs_guest_reads;
            continue;
        }
        if (nudged && !told_nudge && now - nudged > 3000) {
            told_nudge = 1;
            fprintf(stderr, "[noflip] still no flip 3 s after the input release: input is not what the game waits on%c", 10);
        }
        if (reported || now - since < (ULONGLONG)secs * 1000ull) continue;
        if (!diag_lock(0)) continue;   /* another report is running: try again next tick */
        reported = 1;
        /* main thread's guest waits over one second */
        ps3_waitstat a = {}, b = {};
        int slot = -1;
        for (int k = 0; k < PS3_WAITSTAT_MAX; k++) if (g_ps3_waitstat[k].tid == s_dbg_main_tid && s_dbg_main_tid) { slot = k; break; }
        if (slot >= 0) memcpy(&a, (const void*)&g_ps3_waitstat[slot], sizeof a);
        const long pad0 = g_pad_getdata_n;
        char file[64] = "";
        if (dumps < 3) {
            snprintf(file, sizeof file, "logs\\noflip_%lu.txt", (unsigned long)GetTickCount());
            s_dbg_out = fopen(file, "wb");
            if (!s_dbg_out) file[0] = 0;
        }
        if (s_dbg_out) {
            s_dbg_file_only = 1;
            dbg_printf("[noflip] no flip for %u s (flip %u), not paused%c", secs, f, 10);
            dump_threads("noflip #1", self);
            s_dbg_file_only = 0;
        } else {
            fprintf(stderr, "[noflip] guest threads, by guest lr:%c", 10);
            ppu_report_guest_lrs();
        }
        Sleep(1000);
        if (slot >= 0 && g_ps3_waitstat[slot].tid == s_dbg_main_tid) memcpy(&b, (const void*)&g_ps3_waitstat[slot], sizeof b);
        else memcpy(&b, &a, sizeof b);
        const long pad1 = g_pad_getdata_n;
        char hle[512]; int hp = 0; hle[0] = 0;
        for (unsigned t = 0; t < 64u && hp < (int)sizeof hle - 64; t++)
            if (const char* n = g_hle_inflight[t]) hp += snprintf(hle + hp, sizeof hle - hp, "%s%u:%s", hp ? " " : "", t, n);
        char pad[128] = "no pad read yet";
        if (const uint32_t ea = g_pad_data_ea0) {
            uint16_t w[8];
            for (int i = 0; i < 8; i++) w[i] = (uint16_t)((vm_base[(size_t)ea + 4 + 2 * i] << 8) | vm_base[(size_t)ea + 5 + 2 * i]);
            snprintf(pad, sizeof pad, "port 0 last read: buttons %04X %04X, sticks R %u,%u L %u,%u",
                     w[2], w[3], w[4] & 0xFF, w[5] & 0xFF, w[6] & 0xFF, w[7] & 0xFF);
        }
        const double qms = (double)ps3_qpc_freq() / 1000.0;
        fprintf(stderr, "[noflip] no flip for %u s (flip %u), not paused | guest threads in an HLE: %s | main over 1 s: usleep spin %llu (%.0f ms) "
                        "sleep %llu (%.0f ms), lwmutex %llu (%.0f ms), lwcond %llu (%.0f ms), yields %llu%s | pad GetData calls %ld/s, %s%s%s%c",
                secs, f, hp ? hle : "none",
                b.short_n - a.short_n, (double)(b.short_qpc - a.short_qpc) / qms, b.long_n - a.long_n, (double)(b.long_qpc - a.long_qpc) / qms,
                b.lwm_block_n - a.lwm_block_n, (double)(b.lwm_block_qpc - a.lwm_block_qpc) / qms,
                b.lwc_wait_n - a.lwc_wait_n, (double)(b.lwc_wait_qpc - a.lwc_wait_qpc) / qms, b.yield_n - a.yield_n,
                slot < 0 ? " (no wait slot)" : "", pad1 - pad0, pad, file[0] ? " | stacks in " : "", file, 10);
        if (s_dbg_out) {
            s_dbg_file_only = 1;
            dump_threads("noflip #2 (1 s later)", self);
            spu_dbg_dump_all(noflip_file_only);
            rsx_stall_raw_spus(noflip_file_only);
            if (s_rsx_stall_last[0]) { noflip_file_only("last RSX stall report:\n"); noflip_file_only(s_rsx_stall_last); noflip_file_only("\n"); }
            s_dbg_file_only = 0;
            fclose(s_dbg_out); s_dbg_out = NULL;
            dumps++;
        }
        diag_unlock();
        fflush(stderr);
        /* Release input only where it can matter and cannot hurt: the game must have read the pad in
         * the last second (if it does not read input, releasing it cannot be what it waits on), and
         * must not have read a file since the last flip (a load that shows no frame for a while is
         * legitimate; leave it alone). */
        const long fs_now = g_fs_guest_reads;
        if (nudge_ms && cellGcm_flip_request_count() == f && !g_r2pc_paused) {
            if (pad1 == pad0)
                fprintf(stderr, "[noflip] no input release: the game did not read the pad in that second%c", 10);
            else if (fs_now != fs_since)
                fprintf(stderr, "[noflip] no input release: the game read %ld file chunks since its last frame (loading)%c",
                        fs_now - fs_since, 10);
            else {
                nudged = GetTickCount64();
                g_pad_release_until = nudged + nudge_ms;
                fprintf(stderr, "[noflip] releasing all input for %u ms, as an alt-tab does (PORT_NOFLIP_NUDGE=0 off)%c", nudge_ms, 10);
            }
        }
    }
}

static DWORD WINAPI hang_watchdog(LPVOID)
{
    diag_thread_register();
    HMODULE self = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)&hang_watchdog, &self);
    /* ponytail: two fixed samples cover a boot wedge, but a hang that happens
     * minutes in (e.g. after a level load) needs them moved. WATCHDOG_AT="a,b"
     * gives the two sample times in seconds. */
    int t1 = 8, t2 = 15;
    { const char* e = getenv("WATCHDOG_AT"); int a = 0, b = 0;
      if (e && sscanf(e, "%d,%d", &a, &b) == 2 && a > 0 && b > a) { t1 = a; t2 = b; } }
    char lbl[64];
    Sleep((DWORD)t1 * 1000);
    snprintf(lbl, sizeof lbl, "%ds sample", t1);
    if (diag_lock(15000)) { dump_threads(lbl, self); diag_unlock(); }
    Sleep((DWORD)(t2 - t1) * 1000);
    snprintf(lbl, sizeof lbl, "%ds sample", t2);
    if (diag_lock(15000)) { dump_threads(lbl, self); diag_unlock(); }
    return 0;
}
#endif
