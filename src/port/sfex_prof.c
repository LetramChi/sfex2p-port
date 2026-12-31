/* sfex_prof.c - sampling profile of the game's thread (SFEX_PROFILE=1).
 *
 * For netplay: re-simulating a frame of a fight costs ~8 ms and it is necessary to
 * know where. A separate thread stops the game's thread ~1000 times per
 * second, writes down where it was (RIP) and lets it go on. It only counts during
 * fights, live and re-simulated apart. Every 30 s and on exit it writes
 * sfex_profile.txt: ms per frame by
 * module (exe, video driver, Windows...) and the exe's functions most
 * seen, with name and object file if there is a .map next to the exe
 * (Street_Fighter_EX2_Plus.map, made by the linker).
 *
 * While the game's thread is stopped the sampler calls nothing that
 * takes locks (heap, loader): it reads the context, resumes it and classifies afterwards. */
#include "sfex_prof.h"
#include "sfex_log.h"

#ifdef _WIN32
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define HIST_BITS 16
#define HIST_SIZE (1u << HIST_BITS)
#define MAX_MODS  64
#define TOP_FUNCS 60
#define REPORT_MS 30000

typedef struct { uint32_t rva; uint32_t n; } Slot;
typedef struct { HMODULE h; uint32_t n; } ModCount;

/* Two profiles: live fight and re-simulated frames (selfcheck or rollback),
 * to separate what simulating costs from what showing costs. */
enum { MODE_OFF = 0, MODE_LIVE = 1, MODE_RESIM = 2 };
typedef struct {
    Slot     hist[HIST_SIZE];
    Slot     callers[HIST_SIZE];       /* samples outside the exe: who called */
    ModCount mods[MAX_MODS];
    uint64_t samples, lost;
    double   wall_ms;                  /* sampled time */
    volatile LONG frames;              /* frames seen */
} Prof;
static Prof     s_p[3];
static volatile LONG s_mode;           /* MODE_*: which profile the sample goes to */
static volatile LONG s_quit;
static HANDLE   s_thread, s_target;
static HMODULE  s_exe;
static uintptr_t s_exe_lo, s_exe_hi;
static uintptr_t s_stack_base;         /* base of the game thread's stack */
#define STACK_COPY 4096
static CRITICAL_SECTION s_lock;        /* history vs report */
static int      s_started;

static void tab_add(Prof* p, Slot* tab, uint32_t rva)
{
    uint32_t h = (rva * 2654435761u) >> (32 - HIST_BITS);
    for (uint32_t i = 0; i < HIST_SIZE; i++) {
        Slot* sl = &tab[(h + i) & (HIST_SIZE - 1)];
        if (sl->n == 0) { sl->rva = rva; sl->n = 1; return; }
        if (sl->rva == rva) { sl->n++; return; }
    }
    p->lost++;
}

static void hist_add(Prof* p, uint32_t rva) { tab_add(p, p->hist, rva); }

/* Is there a call right before this return address? (E8 rel32, or FF /2
 * with modrm 1 to 6 bytes before). It filters values on the stack that only
 * look like addresses of the exe. */
static int looks_like_return(uintptr_t r)
{
    const uint8_t* b = (const uint8_t*)r;
    if (r < s_exe_lo + 0x1000 + 8 || r >= s_exe_hi) return 0;
    if (b[-5] == 0xE8) return 1;
    for (int k = 2; k <= 7; k++)
        if (b[-k] == 0xFF && ((b[-k + 1] >> 3) & 7) == 2) return 1;
    return 0;
}

static void mod_add(Prof* p, HMODULE m)
{
    for (int i = 0; i < MAX_MODS; i++) {
        if (p->mods[i].h == m) { p->mods[i].n++; return; }
        if (!p->mods[i].h) { p->mods[i].h = m; p->mods[i].n = 1; return; }
    }
    p->lost++;
}

/* --- the linker's .map (GNU ld): symbols and object file per section --- */
typedef struct { uint32_t rva; char* name; char* obj; } MapSym;
static MapSym* s_syms;
static size_t  s_nsyms;
static int     s_map_tried;

static int sym_cmp(const void* a, const void* b)
{
    const MapSym *p = (const MapSym*)a, *q = (const MapSym*)b;
    if (p->rva != q->rva) return p->rva < q->rva ? -1 : 1;
    return (p->name != NULL) - (q->name != NULL);   /* the object before its symbols */
}

static void load_map(void)
{
    char path[MAX_PATH + 8];
    s_map_tried = 1;
    DWORD n = GetModuleFileNameA(NULL, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return;
    char* dot = strrchr(path, '.');
    if (!dot) return;
    strcpy(dot, ".map");
    FILE* f = fopen(path, "rb");
    if (!f) return;
    uint64_t base = 0x140000000ull;
    size_t cap = 0;
    char line[1024], cur_obj[512] = "";
    int in_text = 0;
    while (fgets(line, sizeof line, f)) {
        char* p = line;
        unsigned long long a, sz;
        char tok[512];
        if (strncmp(p, "                0x", 18) != 0 && p[0] == ' ' && p[1] == '.') {
            /* " .text  0xADDR  0xSIZE obj" or " .text" alone (goes on in the next line) */
            char sec[64];
            int k = sscanf(p, " %63s 0x%llx 0x%llx %511[^\r\n]", sec, &a, &sz, tok);
            in_text = strncmp(sec, ".text", 5) == 0;
            if (in_text && k == 4 && a >= base) {
                snprintf(cur_obj, sizeof cur_obj, "%s", tok);
                goto add_obj;
            }
            continue;
        }
        if (!in_text) continue;
        if (sscanf(p, " 0x%llx 0x%llx %511[^\r\n]", &a, &sz, tok) == 3 && a >= base) {
            snprintf(cur_obj, sizeof cur_obj, "%s", tok);   /* section split in two lines */
add_obj:
            if (s_nsyms == cap) {
                cap = cap ? cap * 2 : 65536;
                MapSym* ns = (MapSym*)realloc(s_syms, cap * sizeof *ns);
                if (!ns) break;
                s_syms = ns;
            }
            s_syms[s_nsyms].rva = (uint32_t)(a - base);
            s_syms[s_nsyms].name = NULL;
            s_syms[s_nsyms].obj = _strdup(cur_obj);
            s_nsyms++;
            continue;
        }
        if (sscanf(p, " 0x%llx %511s", &a, tok) == 2 && a >= base && tok[0] != '0') {
            if (s_nsyms == cap) {
                cap = cap ? cap * 2 : 65536;
                MapSym* ns = (MapSym*)realloc(s_syms, cap * sizeof *ns);
                if (!ns) break;
                s_syms = ns;
            }
            s_syms[s_nsyms].rva = (uint32_t)(a - base);
            s_syms[s_nsyms].name = _strdup(tok);
            s_syms[s_nsyms].obj = _strdup(cur_obj);
            s_nsyms++;
        }
    }
    fclose(f);
    if (s_nsyms) qsort(s_syms, s_nsyms, sizeof *s_syms, sym_cmp);
}

/* Named symbol closest below, and the object that contains the rva. */
static void resolve(uint32_t rva, const char** name, uint32_t* off, const char** obj)
{
    *name = NULL; *obj = NULL; *off = 0;
    if (!s_nsyms) return;
    size_t lo = 0, hi = s_nsyms;
    while (hi - lo > 1) {
        size_t mid = (lo + hi) / 2;
        if (s_syms[mid].rva <= rva) lo = mid; else hi = mid;
    }
    if (s_syms[lo].rva > rva) return;
    *obj = s_syms[lo].obj;
    /* Only inside the same object: if there is no global symbol before the rva
     * (static function), it stays without a name and the object counts. */
    for (size_t i = lo + 1; i-- > 0;) {
        if (!s_syms[i].name) break;
        *name = s_syms[i].name; *off = rva - s_syms[i].rva; break;
    }
}

static int slot_cmp(const void* a, const void* b)
{
    uint32_t x = ((const Slot*)a)->n, y = ((const Slot*)b)->n;
    return x < y ? 1 : x > y ? -1 : 0;
}

static void write_section(FILE* f, int mode, const char* title)
{
    static Slot top[HIST_SIZE];
    ModCount mods[MAX_MODS];
    uint64_t samples, lost;
    double wall;
    long frames;
    size_t nt = 0;
    Prof* p = &s_p[mode];

    EnterCriticalSection(&s_lock);
    for (uint32_t i = 0; i < HIST_SIZE; i++) if (p->hist[i].n) top[nt++] = p->hist[i];
    memcpy(mods, p->mods, sizeof mods);
    samples = p->samples; lost = p->lost; wall = p->wall_ms; frames = p->frames;
    LeaveCriticalSection(&s_lock);
    fprintf(f, "=== %s ===\n", title);
    if (!samples || frames <= 0) { fprintf(f, "(no samples)\n\n"); return; }

    qsort(top, nt, sizeof *top, slot_cmp);
    const double ms_per_sample = wall / (double)samples;
    const double per_frame = ms_per_sample / (double)frames;

    fprintf(f, "%ld frames, %.1f s, %llu samples (%.2f ms each), lost %llu\n",
            frames, wall / 1000.0, (unsigned long long)samples, ms_per_sample,
            (unsigned long long)lost);
    fprintf(f, "whole frame: %.2f ms\n\n", wall / (double)frames);
    fprintf(f, "By module (ms per frame):\n");
    for (int i = 0; i < MAX_MODS && mods[i].h; i++) {
        char nm[MAX_PATH] = "?";
        if (mods[i].h == (HMODULE)1) strcpy(nm, "(no module)");
        else {
            GetModuleFileNameA(mods[i].h, nm, sizeof nm);
            char* b = strrchr(nm, '\\');
            if (b) memmove(nm, b + 1, strlen(b));
        }
        fprintf(f, "  %7.2f  %5.1f%%  %s\n", mods[i].n * per_frame,
                100.0 * mods[i].n / (double)samples, nm);
    }
    fprintf(f, "\nFunctions of the exe (%s):\n", s_nsyms ? "with .map" : "without .map: rva only");
    fprintf(f, "  ms/frame       %%     rva      function+off  [object]\n");
    for (size_t i = 0; i < nt && i < TOP_FUNCS; i++) {
        const char *name, *obj;
        uint32_t off;
        resolve(top[i].rva, &name, &off, &obj);
        fprintf(f, "  %7.3f  %5.1f%%  %08x  %s+0x%x  [%s]\n", top[i].n * per_frame,
                100.0 * top[i].n / (double)samples, top[i].rva,
                name ? name : "?", off, obj ? obj : "?");
    }
    /* Samples in Windows/driver (waits, swap...): first address of the exe
     * on the stack = the function of the game/runtime that is waiting. */
    {
        size_t nc = 0;
        EnterCriticalSection(&s_lock);
        for (uint32_t i = 0; i < HIST_SIZE; i++) if (p->callers[i].n) top[nc++] = p->callers[i];
        LeaveCriticalSection(&s_lock);
        qsort(top, nc, sizeof *top, slot_cmp);
        fprintf(f, "\nOutside the exe, called from (first call of the exe on the stack):\n");
        for (size_t i = 0; i < nc && i < 30; i++) {
            const char *name = NULL, *obj = NULL;
            uint32_t off = 0;
            if (top[i].rva) resolve(top[i].rva, &name, &off, &obj);
            fprintf(f, "  %7.3f  %5.1f%%  %08x  %s+0x%x  [%s]\n", top[i].n * per_frame,
                    100.0 * top[i].n / (double)samples, top[i].rva,
                    top[i].rva ? (name ? name : "?") : "(no call from the exe)", off,
                    obj ? obj : "?");
        }
        /* top is reused: build the exe's list again for the next block */
        nt = 0;
        EnterCriticalSection(&s_lock);
        for (uint32_t i = 0; i < HIST_SIZE; i++) if (p->hist[i].n) top[nt++] = p->hist[i];
        LeaveCriticalSection(&s_lock);
        qsort(top, nt, sizeof *top, slot_cmp);
    }
    /* Grouped by object file: it tells which subsystem (recompiled CPU, GPU,
     * SPU, renderer) takes the time even if the functions are static. */
    if (s_nsyms) {
        typedef struct { const char* obj; uint32_t n; } ObjCount;
        static ObjCount objs[4096];
        size_t no = 0;
        for (size_t i = 0; i < nt; i++) {
            const char *name, *obj;
            uint32_t off;
            resolve(top[i].rva, &name, &off, &obj);
            if (!obj) obj = "?";
            size_t j = 0;
            while (j < no && strcmp(objs[j].obj, obj)) j++;
            if (j == no) { if (no == 4096) continue; objs[no].obj = obj; objs[no].n = 0; no++; }
            objs[j].n += top[i].n;
        }
        for (size_t a = 0; a < no; a++)
            for (size_t b = a + 1; b < no; b++)
                if (objs[b].n > objs[a].n) { ObjCount t = objs[a]; objs[a] = objs[b]; objs[b] = t; }
        fprintf(f, "\nBy object file of the exe (ms per frame):\n");
        for (size_t a = 0; a < no && a < 40; a++)
            fprintf(f, "  %7.2f  %5.1f%%  %s\n", objs[a].n * per_frame,
                    100.0 * objs[a].n / (double)samples, objs[a].obj);
    }
    fprintf(f, "\n");
}

static void write_report(void)
{
    static volatile LONG busy;
    if (InterlockedExchange(&busy, 1)) return;      /* sampler and exit at the same time */
    if (!s_map_tried) load_map();
    FILE* f = fopen("sfex_profile.txt", "w");
    if (f) {
        write_section(f, MODE_LIVE, "Live fight");
        write_section(f, MODE_RESIM, "Re-simulated frames (selfcheck / rollback)");
        fclose(f);
    }
    InterlockedExchange(&busy, 0);
}

static DWORD WINAPI sampler(LPVOID arg)
{
    (void)arg;
    LARGE_INTEGER fq, t0, t1, last_rep;
    QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&last_rep);
    /* 1 ms resolution for Sleep (winmm without linking it: loaded here). */
    typedef UINT (WINAPI *PeriodFn)(UINT);
    HMODULE wm = LoadLibraryA("winmm.dll");
    PeriodFn begin = wm ? (PeriodFn)(void*)GetProcAddress(wm, "timeBeginPeriod") : NULL;
    PeriodFn end = wm ? (PeriodFn)(void*)GetProcAddress(wm, "timeEndPeriod") : NULL;
    if (begin) begin(1);
    QueryPerformanceCounter(&t0);
    while (!s_quit) {
        Sleep(1);
        QueryPerformanceCounter(&t1);
        double dt = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)fq.QuadPart;
        t0 = t1;
        LONG mode = s_mode;
        if (mode == MODE_OFF) continue;
        Prof* p = &s_p[mode];
        CONTEXT ctx;
        memset(&ctx, 0, sizeof ctx);
        ctx.ContextFlags = CONTEXT_CONTROL;
        static uint64_t stk[STACK_COPY / 8];
        size_t nstk = 0;
        if (SuspendThread(s_target) == (DWORD)-1) continue;
        BOOL ok = GetThreadContext(s_target, &ctx);
        if (ok && ctx.Rsp && ctx.Rsp < s_stack_base) {
            /* Copy of the top of the stack while it is stopped (memcpy does not
             * take locks); it is walked after resuming. */
            size_t n = (size_t)(s_stack_base - ctx.Rsp);
            if (n > STACK_COPY) n = STACK_COPY;
            n &= ~(size_t)7;
            memcpy(stk, (const void*)(uintptr_t)ctx.Rsp, n);
            nstk = n / 8;
        }
        ResumeThread(s_target);
        if (!ok) continue;
        uintptr_t ip = (uintptr_t)ctx.Rip;
        HMODULE m = NULL;
        if (ip >= s_exe_lo && ip < s_exe_hi) m = s_exe;
        else if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                     GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                     (LPCSTR)ip, &m))
            m = (HMODULE)1;
        EnterCriticalSection(&s_lock);
        p->samples++;
        p->wall_ms += dt;
        mod_add(p, m);
        if (m == s_exe) hist_add(p, (uint32_t)(ip - s_exe_lo));
        else {
            uint32_t caller = 0;
            for (size_t i = 0; i < nstk; i++)
                if (looks_like_return((uintptr_t)stk[i])) {
                    caller = (uint32_t)((uintptr_t)stk[i] - s_exe_lo);
                    break;
                }
            tab_add(p, p->callers, caller);
        }
        LeaveCriticalSection(&s_lock);
        if ((double)(t1.QuadPart - last_rep.QuadPart) * 1000.0 / (double)fq.QuadPart > REPORT_MS) {
            last_rep = t1;
            write_report();
        }
    }
    if (end) end(1);
    return 0;
}

static void prof_exit(void)
{
    if (s_started != 1) return;
    s_quit = 1;
    WaitForSingleObject(s_thread, 200);
    write_report();
}

static void prof_start(void)
{
    s_started = -1;
    const char* e = getenv("SFEX_PROFILE");
    if (!e || !e[0] || e[0] == '0') return;
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_target,
                         THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION,
                         FALSE, 0))
        return;
    {
        /* GetCurrentThreadStackLimits (Windows 8+) is looked up at run
           time: depending on the _WIN32_WINNT the build sets, the header does not
           declare it. */
        typedef VOID (WINAPI *StackLimitsFn)(PULONG_PTR, PULONG_PTR);
        ULONG_PTR lo = 0, hi = 0;
        StackLimitsFn fn = (StackLimitsFn)(void (*)(void))GetProcAddress(
            GetModuleHandleA("kernel32.dll"), "GetCurrentThreadStackLimits");
        if (!fn) return;
        fn(&lo, &hi);
        s_stack_base = (uintptr_t)hi;
    }
    s_exe = GetModuleHandleA(NULL);
    {
        const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)s_exe;
        const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*)((const char*)s_exe + dos->e_lfanew);
        s_exe_lo = (uintptr_t)s_exe;
        s_exe_hi = s_exe_lo + nt->OptionalHeader.SizeOfImage;
    }
    InitializeCriticalSection(&s_lock);
    s_thread = CreateThread(NULL, 0, sampler, NULL, 0, NULL);
    if (!s_thread) return;
    s_started = 1;
    atexit(prof_exit);
    sfex_logf("sfex: sampling profile active (sfex_profile.txt, only in fights)\n");
}

void sfex_prof_frame(int in_fight, int resim)
{
    if (!s_started) prof_start();
    if (s_started != 1) return;
    LONG mode = !in_fight ? MODE_OFF : resim ? MODE_RESIM : MODE_LIVE;
    s_mode = mode;
    if (mode != MODE_OFF) InterlockedIncrement(&s_p[mode].frames);
}

#else
void sfex_prof_frame(int in_fight, int resim) { (void)in_fight; (void)resim; }
#endif
