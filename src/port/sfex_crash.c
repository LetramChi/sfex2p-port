/* sfex2p-port: failure reports. See sfex_crash.h.
 *
 * What is here runs with the program already broken: fixed memory, without asking for more, and what
 * could fail again (walking the stack) goes at the end, with the rest already written. */
#if !defined(_WIN32) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include "sfex_clock.h"
#include "sfex_crash.h"

#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <dlfcn.h>
#include <execinfo.h>
#include <pthread.h>
#include <unistd.h>
#endif

#include "sfex_cpu.h"
#include "sfex_sdl.h"
#include "sfex_log.h"

#ifndef SFEX_BUILD
#define SFEX_BUILD "unknown"
#endif
#ifndef O_BINARY
#define O_BINARY 0
#endif

#define FREEZE_SECONDS 6
#define TICK_MS        250
#define MAX_CALLS      64

extern CPUState* debug_cpu_ptr;
extern uint64_t  s_frame_count;
extern volatile uint32_t g_psx_last_fn_entry;

static char s_crash_file[1024], s_freeze_file[1024];
static const char* _Atomic s_why_closing;
static atomic_int  s_paused, s_reported;

/* --- writing ------------------------------------------------------------------------------- */
static void line(int f, const char* fmt, ...)
{
    char text[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof text) n = (int)sizeof text - 1;
    for (int at = 0; at < n; ) {
        const int w = (int)write(f, text + at, (unsigned)(n - at));
        if (w <= 0) return;
        at += w;
    }
}

/* An address of the program as file+position: it works even if Windows loads it
 * in a different place each time, and it is looked up in the build's .map. */
static const char* place(void* at, uintptr_t* offset)
{
    const char* name = "?";
    uintptr_t base = 0;
#ifdef _WIN32
    static char path[MAX_PATH];
    MEMORY_BASIC_INFORMATION m;
    if (VirtualQuery(at, &m, sizeof m) && m.Type == MEM_IMAGE) {
        base = (uintptr_t)m.AllocationBase;
        if (GetModuleFileNameA((HMODULE)m.AllocationBase, path, sizeof path)) name = path;
    }
#else
    Dl_info d;
    if (dladdr(at, &d) && d.dli_fname) { base = (uintptr_t)d.dli_fbase; name = d.dli_fname; }
#endif
    /* Only the name: the report is shared, and the folder says who the player is. */
    for (const char* p = name; *p; p++) if (*p == '/' || *p == '\\') name = p + 1;
    *offset = (uintptr_t)at - base;
    return name;
}
static void call_line(int f, int i, void* at)
{
    uintptr_t offset;
    const char* const name = place(at, &offset);
    line(f, "  %2d  %s+0x%llX\n", i, name, (unsigned long long)offset);
}

static const char* place(void* at, uintptr_t* offset);

static int begin(const char* path, const char* what)
{
    const int f = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_BINARY, 0644);
    if (f < 0) return -1;
    char when[32] = "?";
    const time_t now = time(NULL);
    const struct tm* t = localtime(&now);
    if (t) strftime(when, sizeof when, "%Y-%m-%d %H:%M:%S", t);
    line(f, "Street Fighter EX2 Plus - error report\n\n");
    line(f, "What:   %s\nWhen:   %s\nBuild:  %s\nFrame:  %llu\n", what, when, SFEX_BUILD,
         (unsigned long long)s_frame_count);
    const char* const closing = atomic_load(&s_why_closing);
    if (closing) line(f, "While closing: %s\n", closing);
    return f;
}

static void game_state(int f)
{
    static const char* const names[32] = {
        "zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra" };
    const CPUState* const cpu = debug_cpu_ptr;
    if (cpu) {
        line(f, "\nGame code (last function %08X, pc %08X):\n", (unsigned)g_psx_last_fn_entry, (unsigned)cpu->pc);
        for (int i = 0; i < 32; i += 4)
            line(f, "  %-4s %08X   %-4s %08X   %-4s %08X   %-4s %08X\n",
                 names[i], (unsigned)cpu->gpr[i], names[i + 1], (unsigned)cpu->gpr[i + 1],
                 names[i + 2], (unsigned)cpu->gpr[i + 2], names[i + 3], (unsigned)cpu->gpr[i + 3]);
    }
    line(f, "\nLast messages:\n");
    for (int i = SFEX_LOG_KEPT - 1; i >= 0; i--) {
        const char* const text = sfex_log_last(i);
        if (*text) line(f, "  %s\n", text);
    }
}

/* --- the stack ------------------------------------------------------------------------------ */
#ifdef _WIN32
static HANDLE s_main;
static DWORD  s_main_id;

static int readable(uintptr_t at)
{
    MEMORY_BASIC_INFORMATION m;
    return VirtualQuery((void*)at, &m, sizeof m) && m.State == MEM_COMMIT &&
           !(m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
           at + sizeof(uint64_t) <= (uintptr_t)m.BaseAddress + m.RegionSize;
}
static int walk(CONTEXT* c, void** calls)
{
    int n = 0;
    while (n < MAX_CALLS && c->Rip && readable((uintptr_t)c->Rsp)) {
        const DWORD64 before = c->Rsp;
        DWORD64 base = 0, frame = 0;
        void* extra = NULL;
        calls[n++] = (void*)(uintptr_t)c->Rip;
        PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(c->Rip, &base, NULL);
        if (fn) RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c->Rip, fn, c, &extra, &frame, NULL);
        else { c->Rip = *(const DWORD64*)(uintptr_t)c->Rsp; c->Rsp += 8; }
        if (c->Rsp <= before) break;
    }
    return n;
}
static int stack_here(void** calls)
{
    static CONTEXT c;
    RtlCaptureContext(&c);
    return walk(&c, calls);
}
/* That of the game's thread, from the one watching: it is stopped for an instant. While it is
 * stopped no memory is requested and nothing is written: it could be holding that lock. */
static int stack_of_main(void** calls)
{
    static CONTEXT c;
    int n = 0;
    if (!s_main || GetCurrentThreadId() == s_main_id || SuspendThread(s_main) == (DWORD)-1) return 0;
    memset(&c, 0, sizeof c);
    c.ContextFlags = CONTEXT_FULL;
    if (GetThreadContext(s_main, &c)) n = walk(&c, calls);
    ResumeThread(s_main);
    return n;
}
#else
static pthread_t  s_main;
static void*      s_asked[MAX_CALLS];
static atomic_int s_asked_count;

static int stack_here(void** calls) { return backtrace(calls, MAX_CALLS); }
static void on_ask(int sig) { (void)sig; atomic_store(&s_asked_count, backtrace(s_asked, MAX_CALLS)); }
static int stack_of_main(void** calls)
{
    atomic_store(&s_asked_count, 0);
    if (pthread_equal(pthread_self(), s_main) || pthread_kill(s_main, SIGUSR2)) return 0;
    for (int i = 0; i < 100 && !atomic_load(&s_asked_count); i++) usleep(1000);
    const int n = atomic_load(&s_asked_count);
    memcpy(calls, s_asked, (size_t)n * sizeof *calls);
    return n;
}
#endif
static void stack_lines(int f, void* const* calls, int n)
{
    line(f, "\nProgram calls:\n");
    for (int i = 0; i < n; i++) call_line(f, i, calls[i]);
}

/* --- crash ------------------------------------------------------------------------------------ */
static void* s_calls[MAX_CALLS];

/* The first one counts: whatever fails later is a consequence. */
static int first_time(void) { return !atomic_exchange(&s_reported, 1); }

static void crash_report(const char* what, void* context)
{
    if (!first_time()) return;
    const int f = begin(s_crash_file, what);
    if (f < 0) return;
    game_state(f);
#ifdef _WIN32
    if (context) {
        static CONTEXT c;
        c = *(const CONTEXT*)context;
        line(f, "\nProgram at:\n");
        call_line(f, 0, (void*)(uintptr_t)c.Rip);
        stack_lines(f, s_calls, walk(&c, s_calls));
        close(f);
        return;
    }
#else
    (void)context;
#endif
    stack_lines(f, s_calls, stack_here(s_calls));
    close(f);
    sfex_log_flush();
}

void psx_fatal_halt(const char* reason)
{
    const char* const what = reason ? reason : "internal error";
    sfex_logf("sfex: fatal: %s\n", what);
    crash_report(what, NULL);
    exit(1);
}

static void on_signal(int sig)
{
    static char what[48];
    snprintf(what, sizeof what, "crash (signal %d)", sig);
    crash_report(what, NULL);
    signal(sig, SIG_DFL);
    raise(sig);
}
/* Ctrl+C or the system: leave through exit() so that the game is saved. */
static void on_stop(int sig)
{
    sfex_closing(sig == SIGINT ? "interrupted" : "stopped by the system");
    exit(0);
}

#ifdef _WIN32
static LONG WINAPI on_exception(EXCEPTION_POINTERS* e)
{
    static char what[128];
    const EXCEPTION_RECORD* const r = e->ExceptionRecord;
    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
        snprintf(what, sizeof what, "crash (%s of address %016llX)",
                 r->ExceptionInformation[0] == 0 ? "read" : r->ExceptionInformation[0] == 1 ? "write" : "execution",
                 (unsigned long long)r->ExceptionInformation[1]);
    else if (r->ExceptionCode == EXCEPTION_STACK_OVERFLOW)
        snprintf(what, sizeof what, "crash (stack overflow)");
    else
        snprintf(what, sizeof what, "crash (exception %08lX)", (unsigned long)r->ExceptionCode);
    crash_report(what, e->ContextRecord);
    return EXCEPTION_EXECUTE_HANDLER;
}
static BOOL WINAPI on_console(DWORD type)
{
    if (type != CTRL_C_EVENT && type != CTRL_BREAK_EVENT && type != CTRL_CLOSE_EVENT) return FALSE;
    sfex_closing(type == CTRL_CLOSE_EVENT ? "console closed" : "interrupted");
    exit(0);
    return TRUE;
}
#endif

void sfex_crash_install(void)
{
    const char* const base = SDL_GetBasePath();
    snprintf(s_crash_file, sizeof s_crash_file, "%ssfex_crash.txt", base ? base : "");
    snprintf(s_freeze_file, sizeof s_freeze_file, "%ssfex_freeze.txt", base ? base : "");
    signal(SIGINT, on_stop);
    signal(SIGTERM, on_stop);
    signal(SIGABRT, on_signal);
#ifdef _WIN32
    s_main_id = GetCurrentThreadId();
    if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &s_main,
                         THREAD_ALL_ACCESS, FALSE, 0)) s_main = NULL;
    ULONG spare = 64 * 1024;                 /* to be able to report a stack overflow */
    SetThreadStackGuarantee(&spare);
    SetUnhandledExceptionFilter(on_exception);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetConsoleCtrlHandler(on_console, TRUE);
#else
    static char spare[64 * 1024];
    const stack_t other = { .ss_sp = spare, .ss_size = sizeof spare };
    struct sigaction a;
    s_main = pthread_self();
    (void)backtrace(s_calls, 2);             /* the first time it loads a library */
    sigaltstack(&other, NULL);
    memset(&a, 0, sizeof a);
    a.sa_handler = on_signal;
    a.sa_flags = SA_ONSTACK;
    sigaction(SIGSEGV, &a, NULL);
    sigaction(SIGBUS, &a, NULL);
    sigaction(SIGILL, &a, NULL);
    sigaction(SIGFPE, &a, NULL);
    a.sa_handler = on_ask;
    a.sa_flags = SA_RESTART;
    sigaction(SIGUSR2, &a, NULL);
#endif
}

/* --- freeze ------------------------------------------------------------------------------------- */
static void freeze_report(void)
{
    static void* calls[3][MAX_CALLS];
    int n[3];
    /* Three times: if it is a wait it repeats, if it is a loop it shows where it goes. */
    for (int i = 0; i < 3; i++) { n[i] = stack_of_main(calls[i]); SDL_Delay(20); }
    const int f = begin(s_freeze_file, "the game stopped responding");
    if (f < 0) return;
    game_state(f);
    for (int i = 0; i < 3; i++) stack_lines(f, calls[i], n[i]);
    close(f);
}

static int SDLCALL watch(void* unused)
{
    uint64_t seen = 0, since = SDL_GetTicks();
    int told = 0;
    (void)unused;
    for (;;) {
        SDL_Delay(TICK_MS);
        if (atomic_load(&s_reported)) return 0;
        const uint64_t frame = s_frame_count, now = SDL_GetTicks();
        if (frame != seen || !frame || atomic_load(&s_paused)) {
            if (told) {
                remove(s_freeze_file);
                sfex_logf("sfex: the game did not advance for %d s, then went on\n", (int)((now - since) / 1000u));
            }
            seen = frame;
            since = now;
            told = 0;
        } else if (!told && now - since >= FREEZE_SECONDS * 1000u) {
            told = 1;
            sfex_logf("sfex: the game is not advancing (frame %llu); see sfex_freeze.txt\n", (unsigned long long)frame);
            freeze_report();
        }
    }
}

/* --- short pauses, only with --rollback-test / --rollback-stress -------------------------------- */
enum { PAUSES = 6, SHOWN = 12 };
static void*      s_stall[PAUSES][MAX_CALLS];
static int        s_stall_n[PAUSES];
static uint64_t   s_stall_frame[PAUSES];
static atomic_int s_stalls;

static int SDLCALL stall_watch(void* unused)
{
    uint64_t seen = 0, since = SDL_GetTicks();
    int told = 1;
    (void)unused;
    while (atomic_load(&s_stalls) < PAUSES) {
        SDL_Delay(10);
        const uint64_t frame = s_frame_count, now = SDL_GetTicks();
        if (frame != seen) { seen = frame; since = now; told = 0; continue; }
        if (told || now - since < 100u || now - since > 2000u) continue;
        const int i = atomic_load(&s_stalls);
        told = 1;
        s_stall_frame[i] = frame;
        s_stall_n[i] = stack_of_main(s_stall[i]);
        atomic_store(&s_stalls, i + 1);
    }
    return 0;
}
void sfex_stall_watch(void)
{
    SDL_Thread* const t = SDL_CreateThread(stall_watch, "sfex_stall", NULL);
    if (t) SDL_DetachThread(t);
}
void sfex_stall_write(FILE* f)
{
    for (int i = 0, n = atomic_load(&s_stalls); i < n; i++) {
        fprintf(f, "  where it was in a pause (frame %llu):", (unsigned long long)s_stall_frame[i]);
        for (int c = 0; c < s_stall_n[i] && c < SHOWN; c++) {
            uintptr_t offset;
            const char* const name = place(s_stall[i][c], &offset);
            fprintf(f, " %s+%llX", strcmp(name, "Street_Fighter_EX2_Plus.exe") ? name : "exe", (unsigned long long)offset);
        }
        fputc('\n', f);
    }
}
/* Pages that had to be brought in or put back since the game opened. */
uint32_t sfex_page_faults(void)
{
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS m = { .cb = sizeof m };
    return K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m) ? m.PageFaultCount : 0;
#else
    return 0;
#endif
}

void sfex_crash_watch(void)
{
    static int started;
    if (started) return;
    started = 1;
    SDL_Thread* const t = SDL_CreateThread(watch, "sfex_watch", NULL);
    if (t) SDL_DetachThread(t);
}
void sfex_crash_pause(int paused) { atomic_store(&s_paused, paused != 0); }

void sfex_closing(const char* why)
{
    if (atomic_exchange(&s_why_closing, why)) return;
    double lag, most;
    if (sfex_lag_take(&lag, &most)) sfex_logf("sfex: from the controller to the picture %.1f ms (max %.0f)\n", lag, most);
    sfex_logf("sfex: closing: %s\n", why);
    sfex_log_flush();
}
