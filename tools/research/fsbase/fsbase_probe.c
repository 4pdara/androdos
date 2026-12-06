// Research probe: can a user-mode Windows x64 process set and use its own FS
// segment base (the thread pointer original bionic uses on x86-64)?
//
// Every potentially-faulting instruction runs inside a "guarded" inline-asm
// block: the vectored exception handler below redirects RIP to the block's
// resume label and records the exception code, so #UD / #GP / access
// violations are reported instead of crashing.  Prints one JSON line.
//
// Build: x86_64-w64-mingw32-gcc -O1 -static -o fsbase_probe.exe fsbase_probe.c -lntdll
#define __USE_MINGW_ANSI_STDIO 1
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <intrin.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef PF_RDWRFSGSBASE_AVAILABLE
#define PF_RDWRFSGSBASE_AVAILABLE 22
#endif

typedef LONG NTSTATUS;
typedef NTSTATUS(NTAPI *NtSetLdtEntries_t)(ULONG, ULONG, ULONG, ULONG, ULONG, ULONG);
typedef NTSTATUS(NTAPI *NtSetInformationProcess_t)(HANDLE, ULONG, PVOID, ULONG);
typedef NTSTATUS(NTAPI *NtQueryInformationProcess_t)(HANDLE, ULONG, PVOID, ULONG, PULONG);
typedef NTSTATUS(NTAPI *RtlGetVersion_t)(PRTL_OSVERSIONINFOW);

// ---------------------------------------------------------------- guard ----
// Per-thread guard state.  Accessed through a TLS slot (not __thread) so the
// handler never depends on compiler TLS emulation.
typedef struct {
    volatile uint64_t resume;  // non-zero: a guarded instruction is active
    volatile uint32_t code;    // exception code seen, 0 = none
    volatile uint32_t count;   // exceptions handled on this thread
    volatile uint64_t expect_raise;  // RaiseException round-trip marker
    volatile uint64_t addr;    // ExceptionInformation[1] of the last guarded fault
} guard_t;

static DWORD g_slot;
static guard_t *guard(void) {
    guard_t *g = (guard_t *)TlsGetValue(g_slot);
    if (!g) {
        g = (guard_t *)VirtualAlloc(NULL, sizeof(guard_t), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        TlsSetValue(g_slot, g);
    }
    return g;
}

#define CODE_RAISE_TEST 0xE0F5BA5Eu

// Lazy restore: per-thread {area, resume} block reachable from the TEB TLS
// slot array (gs:[0x1480 + 8*index]) so the trampoline needs no FS and no
// compiler TLS.  When the kernel has reset the FS base (it resets it to 0),
// an %fs-relative access faults at a tiny address; the VEH sends the thread
// to the trampoline, which re-writes the base and retries the instruction.
typedef struct { volatile uint64_t area; volatile uint64_t resume; } lazy_t;
static DWORD g_lazy_slot = TLS_OUT_OF_INDEXES;
uint64_t g_lazy_teb_off;  // referenced from asm
static volatile LONG64 g_lazy_restores;
static volatile LONG64 g_lazy_declined;
void lazy_trampoline(void);
__asm__(
    ".text\n"
    ".globl lazy_trampoline\n"
    "lazy_trampoline:\n\t"
    "leaq -8(%rsp), %rsp\n\t"          // return slot (lea: flags untouched)
    "pushq %rax\n\t"
    "pushq %rcx\n\t"
    "movq g_lazy_teb_off(%rip), %rax\n\t"
    "movq %gs:(%rax), %rax\n\t"        // lazy_t*
    "movq 8(%rax), %rcx\n\t"           // resume rip
    "movq %rcx, 16(%rsp)\n\t"
    "movq (%rax), %rcx\n\t"            // area
    "wrfsbase %rcx\n\t"
    "popq %rcx\n\t"
    "popq %rax\n\t"
    "ret\n");

static int has_fs_prefix(const uint8_t *ip) {
    for (int i = 0; i < 6; i++) {
        uint8_t c = ip[i];
        if (c == 0x64) return 1;
        if (c == 0x66 || c == 0x67 || c == 0xF2 || c == 0xF3 || c == 0x2E || c == 0x3E || c == 0x26 || c == 0x36 || c == 0x65 || (c >= 0x40 && c <= 0x4F)) continue;
        return 0;
    }
    return 0;
}

static LONG CALLBACK veh(PEXCEPTION_POINTERS ep) {
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    guard_t *g = (guard_t *)TlsGetValue(g_slot);
    if (g && code == CODE_RAISE_TEST && g->expect_raise) {
        g->expect_raise = 0;
        g->count++;
        return EXCEPTION_CONTINUE_EXECUTION;  // RaiseException returns
    }
    if (g && g->resume) {
        g->code = code;
        g->addr = ep->ExceptionRecord->NumberParameters >= 2 ? ep->ExceptionRecord->ExceptionInformation[1] : 0;
        g->count++;
        ep->ContextRecord->Rip = g->resume;
        g->resume = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == EXCEPTION_ACCESS_VIOLATION && g_lazy_slot != TLS_OUT_OF_INDEXES) {
        lazy_t *l = (lazy_t *)TlsGetValue(g_lazy_slot);
        if (l && l->area && ep->ExceptionRecord->NumberParameters >= 2 &&
            // Base reset to 0: positive offsets hit the null region, negative
            // offsets (ELF TLS variant II) hit kernel space (#GP, reported as -1).
            (ep->ExceptionRecord->ExceptionInformation[1] < 0x10000 ||
             ep->ExceptionRecord->ExceptionInformation[1] >= 0xFFFF800000000000ull) &&
            has_fs_prefix((const uint8_t *)ep->ContextRecord->Rip)) {
            l->resume = ep->ContextRecord->Rip;
            ep->ContextRecord->Rip = (uint64_t)(uintptr_t)lazy_trampoline;
            InterlockedIncrement64(&g_lazy_restores);
            return EXCEPTION_CONTINUE_EXECUTION;
        }
        if (l && l->area) InterlockedIncrement64(&g_lazy_declined);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

// Guarded primitives.  ok=1 only if the instruction retired.
static int g_rdfsbase(uint64_t *out, uint32_t *code) {
    guard_t *g = guard();
    volatile uint64_t *res = &g->resume;
    uint64_t v = 0, ok = 0;
    g->code = 0;
    __asm__ volatile(
        "leaq 1f(%%rip), %%rax\n\t"
        "movq %%rax, (%[res])\n\t"
        "xorl %%eax, %%eax\n\t"
        "rdfsbase %%rax\n\t"
        "movq $1, %[ok]\n\t"
        "1:\n\t"
        "movq %%rax, %[v]\n\t"
        : [v] "=m"(v), [ok] "+m"(ok)
        : [res] "r"(res)
        : "rax", "memory");
    g->resume = 0;
    *out = v;
    if (code) *code = g->code;
    return (int)ok;
}

static int g_rdgsbase(uint64_t *out, uint32_t *code) {
    guard_t *g = guard();
    volatile uint64_t *res = &g->resume;
    uint64_t v = 0, ok = 0;
    g->code = 0;
    __asm__ volatile(
        "leaq 1f(%%rip), %%rax\n\t"
        "movq %%rax, (%[res])\n\t"
        "xorl %%eax, %%eax\n\t"
        "rdgsbase %%rax\n\t"
        "movq $1, %[ok]\n\t"
        "1:\n\t"
        "movq %%rax, %[v]\n\t"
        : [v] "=m"(v), [ok] "+m"(ok)
        : [res] "r"(res)
        : "rax", "memory");
    g->resume = 0;
    *out = v;
    if (code) *code = g->code;
    return (int)ok;
}

static int g_wrfsbase(uint64_t val, uint32_t *code) {
    guard_t *g = guard();
    volatile uint64_t *res = &g->resume;
    uint64_t ok = 0;
    g->code = 0;
    __asm__ volatile(
        "leaq 1f(%%rip), %%rax\n\t"
        "movq %%rax, (%[res])\n\t"
        "wrfsbase %[val]\n\t"
        "movq $1, %[ok]\n\t"
        "1:\n\t"
        : [ok] "+m"(ok)
        : [res] "r"(res), [val] "r"(val)
        : "rax", "memory");
    g->resume = 0;
    if (code) *code = g->code;
    return (int)ok;
}

// mov %fs:(off), %rax
static int g_read_fs(uint64_t off, uint64_t *out, uint32_t *code) {
    guard_t *g = guard();
    volatile uint64_t *res = &g->resume;
    uint64_t v = 0, ok = 0;
    g->code = 0;
    __asm__ volatile(
        "leaq 1f(%%rip), %%rax\n\t"
        "movq %%rax, (%[res])\n\t"
        "xorl %%eax, %%eax\n\t"
        "movq %%fs:(%[off]), %%rax\n\t"
        "movq $1, %[ok]\n\t"
        "1:\n\t"
        "movq %%rax, %[v]\n\t"
        : [v] "=m"(v), [ok] "+m"(ok)
        : [res] "r"(res), [off] "r"(off)
        : "rax", "memory");
    g->resume = 0;
    *out = v;
    if (code) *code = g->code;
    return (int)ok;
}

// mov (%rax) with a NULL pointer: real hardware access violation round trip.
static uint32_t g_null_deref(void) {
    guard_t *g = guard();
    volatile uint64_t *res = &g->resume;
    g->code = 0;
    __asm__ volatile(
        "leaq 1f(%%rip), %%rax\n\t"
        "movq %%rax, (%[res])\n\t"
        "xorl %%eax, %%eax\n\t"
        "movq (%%rax), %%rax\n\t"
        "1:\n\t"
        :
        : [res] "r"(res)
        : "rax", "memory");
    g->resume = 0;
    return g->code;
}

// ud2: illegal-instruction round trip.
static uint32_t g_ud2(void) {
    guard_t *g = guard();
    volatile uint64_t *res = &g->resume;
    g->code = 0;
    __asm__ volatile(
        "leaq 1f(%%rip), %%rax\n\t"
        "movq %%rax, (%[res])\n\t"
        "ud2\n\t"
        "1:\n\t"
        :
        : [res] "r"(res)
        : "rax", "memory");
    g->resume = 0;
    return g->code;
}

// mov %fs, %ax ; mov %ax, %fs  (reload selector; reloads base from GDT)
static int g_reload_fs_selector(uint16_t *sel, uint32_t *code) {
    guard_t *g = guard();
    volatile uint64_t *res = &g->resume;
    uint64_t ok = 0;
    uint16_t s = 0;
    g->code = 0;
    __asm__ volatile(
        "leaq 1f(%%rip), %%rax\n\t"
        "movq %%rax, (%[res])\n\t"
        "xorl %%eax, %%eax\n\t"
        "movw %%fs, %%ax\n\t"
        "movw %%ax, %[s]\n\t"
        "movw %%ax, %%fs\n\t"
        "movq $1, %[ok]\n\t"
        "1:\n\t"
        : [ok] "+m"(ok), [s] "=m"(s)
        : [res] "r"(res)
        : "rax", "memory");
    g->resume = 0;
    *sel = s;
    if (code) *code = g->code;
    return (int)ok;
}

static uint16_t read_sel_fs(void) { uint16_t s; __asm__ volatile("movw %%fs, %0" : "=r"(s)); return s; }
static uint16_t read_sel_gs(void) { uint16_t s; __asm__ volatile("movw %%gs, %0" : "=r"(s)); return s; }
static uint16_t read_sel_cs(void) { uint16_t s; __asm__ volatile("movw %%cs, %0" : "=r"(s)); return s; }
static uint16_t read_sel_ss(void) { uint16_t s; __asm__ volatile("movw %%ss, %0" : "=r"(s)); return s; }

// Unguarded fast path: used only once wrfsbase is known to work.
static inline uint64_t fs0(void) { uint64_t v; __asm__ volatile("movq %%fs:0, %0" : "=r"(v)); return v; }
static inline uint64_t fs28(void) { uint64_t v; __asm__ volatile("movq %%fs:0x28, %0" : "=r"(v)); return v; }

// ----------------------------------------------------------- JSON out ----
static char g_json[65536];
static size_t g_len;
static int g_first = 1;
static void jraw(const char *k, const char *raw) {
    fprintf(stderr, "step %s=%s\n", k, raw);
    fflush(stderr);
    g_len += (size_t)snprintf(g_json + g_len, sizeof g_json - g_len, "%s\"%s\":%s", g_first ? "" : ",", k, raw);
    g_first = 0;
}
static void jstr(const char *k, const char *v) {
    char buf[512];
    snprintf(buf, sizeof buf, "\"%s\"", v);
    jraw(k, buf);
}
static void jbool(const char *k, int v) { jraw(k, v ? "true" : "false"); }
static void jint(const char *k, long long v) { char b[64]; snprintf(b, sizeof b, "%lld", v); jraw(k, b); }
static void jhex(const char *k, uint64_t v) { char b[64]; snprintf(b, sizeof b, "\"0x%llx\"", (unsigned long long)v); jraw(k, b); }

// --------------------------------------------------------- thread area ----
// Bionic-like thread area: slot 0 = self pointer, slot 5 (0x28) = canary.
typedef struct { uint64_t slot[64]; } tls_area_t;

static tls_area_t *area_new(uint64_t canary) {
    tls_area_t *a = (tls_area_t *)VirtualAlloc(NULL, sizeof *a, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    a->slot[0] = (uint64_t)(uintptr_t)a;
    a->slot[5] = canary;
    return a;
}

static inline uint64_t rdfs(void) { uint64_t v; __asm__ volatile("rdfsbase %0" : "=r"(v)); return v; }
static inline void wrfs(uint64_t v) { __asm__ volatile("wrfsbase %0" : : "r"(v) : "memory"); }

// Fully guarded check: base, %fs:0 and %fs:0x28 all as expected.
static int area_ok(tls_area_t *a) {
    uint64_t b = 0, v0 = 0, v28 = 0;
    if (!g_rdfsbase(&b, NULL) || b != (uint64_t)(uintptr_t)a) return 0;
    if (!g_read_fs(0, &v0, NULL) || v0 != (uint64_t)(uintptr_t)a) return 0;
    if (!g_read_fs(0x28, &v28, NULL) || v28 != a->slot[5]) return 0;
    return 1;
}

// ------------------------------------------------------ persistence tests ----
typedef int (*action_fn)(void *);  // returns 1 if an "event" (e.g. a real switch) was reported

typedef struct {
    long trials, lost, lost_to_zero, lost_to_other, events, lost_with_event, reads_ok_after_rewrite;
    uint64_t other_sample;
} persist_t;

static void persist_run(const char *name, long trials, action_fn fn, void *ctx, tls_area_t *a) {
    persist_t r;
    memset(&r, 0, sizeof r);
    r.trials = trials;
    for (long i = 0; i < trials; i++) {
        wrfs((uint64_t)(uintptr_t)a);
        int ev = fn(ctx);
        uint64_t v = rdfs();
        if (ev) r.events++;
        if (v != (uint64_t)(uintptr_t)a) {
            r.lost++;
            if (ev) r.lost_with_event++;
            if (v == 0) r.lost_to_zero++;
            else { r.lost_to_other++; r.other_sample = v; }
        }
    }
    wrfs((uint64_t)(uintptr_t)a);
    r.reads_ok_after_rewrite = area_ok(a);
    char b[512];
    snprintf(b, sizeof b,
             "{\"trials\":%ld,\"lost\":%ld,\"lost_to_zero\":%ld,\"lost_to_other\":%ld,\"other_sample\":\"0x%llx\","
             "\"events\":%ld,\"lost_with_event\":%ld,\"reads_ok_after_rewrite\":%s}",
             r.trials, r.lost, r.lost_to_zero, r.lost_to_other, (unsigned long long)r.other_sample, r.events,
             r.lost_with_event, r.reads_ok_after_rewrite ? "true" : "false");
    jraw(name, b);
}

static int act_none(void *c) { (void)c; return 0; }
static int act_sleep0(void *c) { (void)c; Sleep(0); return 0; }
static int act_switch(void *c) { (void)c; return SwitchToThread() ? 1 : 0; }
static int act_sleep1(void *c) { (void)c; Sleep(1); return 0; }
static int act_win32(void *c) { (void)c; HANDLE h = CreateEventA(NULL, FALSE, FALSE, NULL); CloseHandle(h); return 0; }
static int act_getctx(void *c) {
    (void)c;
    CONTEXT ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.ContextFlags = CONTEXT_FULL | CONTEXT_SEGMENTS;
    return GetThreadContext(GetCurrentThread(), &ctx) ? 1 : 0;
}
static int act_raise(void *c) {
    (void)c;
    guard()->expect_raise = 1;
    RaiseException(CODE_RAISE_TEST, 0, 0, NULL);
    return 1;
}
static int act_av(void *c) { (void)c; return g_null_deref() == EXCEPTION_ACCESS_VIOLATION; }
static int act_ud2(void *c) { (void)c; return g_ud2() == EXCEPTION_ILLEGAL_INSTRUCTION; }
static volatile LONG g_apc_ran;
static void CALLBACK apc_proc(ULONG_PTR p) { (void)p; g_apc_ran++; }
static int act_apc(void *c) {
    (void)c;
    LONG before = g_apc_ran;
    QueueUserAPC(apc_proc, GetCurrentThread(), 0);
    SleepEx(0, TRUE);
    return g_apc_ran != before;
}
// A brief real-time wait on an event another thread signals.
static int act_event_wait(void *c) {
    HANDLE *ev = (HANDLE *)c;
    SetEvent(ev[0]);                       // wake the partner
    WaitForSingleObject(ev[1], INFINITE);  // partner signals back
    return 1;
}
static volatile LONG g_partner_stop;
static DWORD WINAPI partner(LPVOID p) {
    HANDLE *ev = (HANDLE *)p;
    while (!g_partner_stop) {
        if (WaitForSingleObject(ev[0], 50) == WAIT_OBJECT_0) SetEvent(ev[1]);
    }
    return 0;
}

// Background CPU load (does not touch FS) so voluntary yields really switch.
static volatile LONG g_load_stop;
static DWORD WINAPI load_thread(LPVOID p) { (void)p; volatile uint64_t x = 0; while (!g_load_stop) x++; return 0; }

// ---------------------------------------------------- preemption workers ----
#define MAXW 64
static tls_area_t *g_areas[MAXW];
static int g_nareas;
static volatile LONG g_go;

typedef struct {
    int id, lazy;
    DWORD run_ms;
    int yield_every;  // 0 = never yield voluntarily
    long long checks, lost, lost_zero, lost_cross_thread, lost_other, wrong_reads;
    uint64_t initial_base, other_sample;
} worker_t;

static DWORD WINAPI worker(LPVOID p) {
    worker_t *w = (worker_t *)p;
    tls_area_t *a = g_areas[w->id];
    w->initial_base = rdfs();
    lazy_t *l = NULL;
    if (w->lazy) {
        l = (lazy_t *)VirtualAlloc(NULL, sizeof *l, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        l->area = (uint64_t)(uintptr_t)a;
        TlsSetValue(g_lazy_slot, l);
    }
    wrfs((uint64_t)(uintptr_t)a);
    while (!g_go) Sleep(0);
    DWORD start = GetTickCount();
    long long n = 0;
    while (GetTickCount() - start < w->run_ms) {
        for (int i = 0; i < 1000; i++) {
            if (w->lazy) {
                // Plain, unguarded %fs reads as bionic code would do them.
                if (fs0() != (uint64_t)(uintptr_t)a || fs28() != a->slot[5]) w->wrong_reads++;
            } else {
                uint64_t v = rdfs();
                if (v != (uint64_t)(uintptr_t)a) {
                    w->lost++;
                    if (v == 0) w->lost_zero++;
                    else {
                        int cross = 0;
                        for (int k = 0; k < g_nareas; k++) if (v == (uint64_t)(uintptr_t)g_areas[k]) cross = 1;
                        if (cross) w->lost_cross_thread++; else { w->lost_other++; w->other_sample = v; }
                    }
                    wrfs((uint64_t)(uintptr_t)a);
                }
            }
        }
        n += 1000;
        if (w->yield_every && (n / 1000) % w->yield_every == 0) SwitchToThread();
    }
    w->checks = n;
    if (l) { l->area = 0; TlsSetValue(g_lazy_slot, NULL); }
    return 0;
}

static void run_workers(const char *name, int n, int lazy, int yield_every, DWORD ms) {
    worker_t ws[MAXW];
    HANDLE hs[MAXW];
    if (n > MAXW) n = MAXW;
    g_go = 0;
    g_nareas = n;
    for (int i = 0; i < n; i++) g_areas[i] = area_new(0x5A5A000000000000ull ^ ((uint64_t)(i + 1) * 0x9E3779B97F4A7C15ull));
    LONG64 restores0 = g_lazy_restores;
    for (int i = 0; i < n; i++) {
        memset(&ws[i], 0, sizeof ws[i]);
        ws[i].id = i;
        ws[i].lazy = lazy;
        ws[i].run_ms = ms;
        ws[i].yield_every = yield_every;
        hs[i] = CreateThread(NULL, 0, worker, &ws[i], 0, NULL);
    }
    Sleep(30);
    g_go = 1;
    WaitForMultipleObjects((DWORD)n, hs, TRUE, INFINITE);
    long long checks = 0, lost = 0, lz = 0, lc = 0, lo = 0, wrong = 0;
    uint64_t other = 0, init0 = ws[0].initial_base;
    int init_all_zero = 1;
    for (int i = 0; i < n; i++) {
        checks += ws[i].checks; lost += ws[i].lost; lz += ws[i].lost_zero; lc += ws[i].lost_cross_thread;
        lo += ws[i].lost_other; wrong += ws[i].wrong_reads;
        if (ws[i].other_sample) other = ws[i].other_sample;
        if (ws[i].initial_base) init_all_zero = 0;
        CloseHandle(hs[i]);
    }
    char b[640];
    snprintf(b, sizeof b,
             "{\"threads\":%d,\"lazy_restore\":%s,\"yield_every_k\":%d,\"ms\":%lu,\"checks\":%lld,\"lost\":%lld,\"lost_to_zero\":%lld,"
             "\"lost_to_other_threads_area\":%lld,\"lost_to_other\":%lld,\"other_sample\":\"0x%llx\",\"wrong_value_reads\":%lld,"
             "\"lazy_restores\":%lld,\"initial_base_thread0\":\"0x%llx\",\"initial_base_all_zero\":%s}",
             n, lazy ? "true" : "false", yield_every, (unsigned long)ms, checks, lost, lz, lc, lo,
             (unsigned long long)other, wrong, (long long)(g_lazy_restores - restores0),
             (unsigned long long)init0, init_all_zero ? "true" : "false");
    jraw(name, b);
}

// Suspend + Get/SetThreadContext + Resume on a spinning thread.
typedef struct { tls_area_t *a; volatile LONG stop; volatile LONG ready; long long checks, lost; } spin_t;
static DWORD WINAPI spinner(LPVOID p) {
    spin_t *s = (spin_t *)p;
    wrfs((uint64_t)(uintptr_t)s->a);
    s->ready = 1;
    while (!s->stop) {
        s->checks++;
        if (rdfs() != (uint64_t)(uintptr_t)s->a) { s->lost++; wrfs((uint64_t)(uintptr_t)s->a); }
    }
    return 0;
}

static uint64_t g_child_base;
static DWORD WINAPI child_report(LPVOID p) { (void)p; g_child_base = rdfs(); return 0; }

static volatile const char *g_phase = "start";
#define PHASE(x) do { g_phase = (x); fprintf(stderr, "phase %s\n", (x)); fflush(stderr); } while (0)

static volatile LONG g_crashed;
static LONG WINAPI crash_filter(PEXCEPTION_POINTERS ep) {
    if (InterlockedExchange(&g_crashed, 1)) { Sleep(INFINITE); }
    char b[256];
    snprintf(b, sizeof b, "{\"phase\":\"%s\",\"code\":\"0x%lx\",\"rip\":\"0x%llx\",\"addr\":\"0x%llx\"}",
             (const char *)g_phase, (unsigned long)ep->ExceptionRecord->ExceptionCode,
             (unsigned long long)ep->ContextRecord->Rip,
             (unsigned long long)(ep->ExceptionRecord->NumberParameters > 1 ? ep->ExceptionRecord->ExceptionInformation[1] : 0));
    jraw("crash", b);
    printf("{%s}\n", g_json);
    fflush(stdout);
    TerminateProcess(GetCurrentProcess(), 0xC0DE);
    return EXCEPTION_EXECUTE_HANDLER;
}

int main(void) {
    SetUnhandledExceptionFilter(crash_filter);
    g_slot = TlsAlloc();
    AddVectoredExceptionHandler(1, veh);
    jraw("probe", "\"fsbase\"");

    // ----- environment
    PHASE("environment");
    RTL_OSVERSIONINFOW vi = {sizeof vi};
    RtlGetVersion_t rgv = (RtlGetVersion_t)GetProcAddress(GetModuleHandleA("ntdll.dll"), "RtlGetVersion");
    if (rgv) rgv(&vi);
    char ver[64];
    snprintf(ver, sizeof ver, "%lu.%lu.%lu", vi.dwMajorVersion, vi.dwMinorVersion, vi.dwBuildNumber);
    jstr("os_version", ver);
    {
        DWORD ubr = 0, sz = sizeof ubr;
        RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "UBR", RRF_RT_REG_DWORD, NULL, &ubr, &sz);
        jint("os_ubr", ubr);
        char pn[128] = {0};
        sz = sizeof pn;
        RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "ProductName", RRF_RT_REG_SZ, NULL, pn, &sz);
        jstr("os_product", pn);
    }
    {
        HANDLE tok;
        DWORD isac = 0, len = 0;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) {
            GetTokenInformation(tok, TokenIsAppContainer, &isac, sizeof isac, &len);
            CloseHandle(tok);
        }
        jbool("appcontainer", isac != 0);
    }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    jint("ncpu", si.dwNumberOfProcessors);

    // ----- (a) CPU support
    PHASE("(a) CPU support");
    int r[4];
    char vendor[13] = {0};
    __cpuid(r, 0);
    memcpy(vendor, &r[1], 4); memcpy(vendor + 4, &r[3], 4); memcpy(vendor + 8, &r[2], 4);
    jstr("cpu_vendor", vendor);
    char brand[49] = {0};
    __cpuid(r, 0x80000000);
    if ((unsigned)r[0] >= 0x80000004u) {
        for (int i = 0; i < 3; i++) { __cpuid(r, 0x80000002 + i); memcpy(brand + 16 * i, r, 16); }
    }
    char *b = brand; while (*b == ' ') b++;
    jstr("cpu_brand", b);
    __cpuidex(r, 7, 0);
    jbool("cpuid7_ebx_fsgsbase", r[1] & 1);
    __cpuid(r, 1);
    jbool("cpuid1_ecx_hypervisor", (r[2] >> 31) & 1);
    jbool("pf_rdwrfsgsbase_available", IsProcessorFeaturePresent(PF_RDWRFSGSBASE_AVAILABLE));

    // ----- (c) baseline segment state
    PHASE("(c) baseline segment state");
    jhex("sel_cs", read_sel_cs());
    jhex("sel_ss", read_sel_ss());
    jhex("sel_fs", read_sel_fs());
    jhex("sel_gs", read_sel_gs());
    jhex("teb", (uint64_t)(uintptr_t)NtCurrentTeb());
    uint64_t v;
    uint32_t code;
    int ok = g_rdgsbase(&v, &code);
    jbool("rdgsbase_ok", ok);
    jhex("rdgsbase_code", code);
    if (ok) jbool("rdgsbase_equals_teb", v == (uint64_t)(uintptr_t)NtCurrentTeb());

    uint64_t orig_fs = 0;
    int rd_ok = g_rdfsbase(&orig_fs, &code);
    jbool("rdfsbase_ok", rd_ok);
    jhex("rdfsbase_code", code);
    if (rd_ok) jhex("fsbase_initial", orig_fs);

    ok = g_read_fs(0, &v, &code);
    jbool("baseline_fs0_read_ok", ok);
    jhex("baseline_fs0_code", code);
    if (ok) jhex("baseline_fs0_value", v);
    ok = g_read_fs(0x28, &v, &code);
    jbool("baseline_fs28_read_ok", ok);
    jhex("baseline_fs28_code", code);
    if (ok) jhex("baseline_fs28_value", v);

    // ----- (d) other documented / semi-documented routes
    PHASE("(d) other documented / semi-documented routes");
    {
        HMODULE nt = GetModuleHandleA("ntdll.dll");
        NtSetLdtEntries_t setldt = (NtSetLdtEntries_t)GetProcAddress(nt, "NtSetLdtEntries");
        NtSetInformationProcess_t sip = (NtSetInformationProcess_t)GetProcAddress(nt, "NtSetInformationProcess");
        NtQueryInformationProcess_t qip = (NtQueryInformationProcess_t)GetProcAddress(nt, "NtQueryInformationProcess");
        // Null descriptors only: harmless probe of whether the LDT API exists for x64.
        if (setldt) jhex("NtSetLdtEntries_null_status", (uint32_t)setldt(0, 0, 0, 0, 0, 0));
        struct { ULONG Start, Length; uint64_t Entry; } ldt = {0, 8, 0};
        if (qip) { ULONG rl = 0; jhex("NtQueryInformationProcess_ProcessLdtInformation_status", (uint32_t)qip(GetCurrentProcess(), 10, &ldt, sizeof ldt, &rl)); }
        if (sip) jhex("NtSetInformationProcess_ProcessLdtInformation_status", (uint32_t)sip(GetCurrentProcess(), 10, &ldt, sizeof ldt));
        CONTEXT ctx;
        memset(&ctx, 0, sizeof ctx);
        ctx.ContextFlags = CONTEXT_SEGMENTS | CONTEXT_CONTROL;
        GetThreadContext(GetCurrentThread(), &ctx);
        jhex("context_SegFs", ctx.SegFs);
        jhex("context_SegGs", ctx.SegGs);
    }

    // ----- (b) wrfsbase
    PHASE("(b) wrfsbase");
    tls_area_t *area = area_new(0xC0FFEE00DEADBEEFull);
    int wr_ok = g_wrfsbase((uint64_t)(uintptr_t)area, &code);
    jbool("wrfsbase_ok", wr_ok);
    jhex("wrfsbase_code", code);
    if (!wr_ok) {
        jraw("verdict", "\"wrfsbase_unavailable\"");
        printf("{%s}\n", g_json);
        return 0;
    }
    uint64_t after = 0;
    ok = g_rdfsbase(&after, NULL);
    jbool("rdfsbase_after_write_matches", ok && after == (uint64_t)(uintptr_t)area);
    ok = g_read_fs(0, &v, &code);
    jbool("fs0_reads_self_pointer", ok && v == (uint64_t)(uintptr_t)area);
    jhex("fs0_code", code);
    ok = g_read_fs(0x28, &v, &code);
    jbool("fs28_reads_canary", ok && v == area->slot[5]);
    jhex("fs28_code", code);

    // Each test below re-writes the base before every trial and checks it right after.
    PHASE("persistence: idle machine");
    persist_run("p_nothing_x100000", 100000, act_none, NULL, area);
    persist_run("p_win32_calls_x2000", 2000, act_win32, NULL, area);
    persist_run("p_getthreadcontext_self_x2000", 2000, act_getctx, NULL, area);
    persist_run("p_sleep0_idle_x5000", 5000, act_sleep0, NULL, area);
    persist_run("p_switchtothread_idle_x5000", 5000, act_switch, NULL, area);
    persist_run("p_sleep1_x100", 100, act_sleep1, NULL, area);
    {
        HANDLE ev[2] = {CreateEventA(NULL, FALSE, FALSE, NULL), CreateEventA(NULL, FALSE, FALSE, NULL)};
        g_partner_stop = 0;
        HANDLE h = CreateThread(NULL, 0, partner, ev, 0, NULL);
        persist_run("p_event_pingpong_x2000", 2000, act_event_wait, ev, area);
        g_partner_stop = 1;
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
    }
    PHASE("persistence: exceptions and APC");
    persist_run("p_raiseexception_veh_x1000", 1000, act_raise, NULL, area);
    persist_run("p_access_violation_veh_x1000", 1000, act_av, NULL, area);
    persist_run("p_illegal_instruction_veh_x1000", 1000, act_ud2, NULL, area);
    persist_run("p_user_apc_x1000", 1000, act_apc, NULL, area);

    PHASE("persistence: under CPU load");
    {
        int nl = (int)si.dwNumberOfProcessors;
        HANDLE lh[64];
        if (nl > 64) nl = 64;
        g_load_stop = 0;
        for (int i = 0; i < nl; i++) lh[i] = CreateThread(NULL, 0, load_thread, NULL, 0, NULL);
        Sleep(20);
        // Small counts: under load every yield can give up a whole quantum.
        persist_run("p_sleep0_loaded_x200", 200, act_sleep0, NULL, area);
        persist_run("p_switchtothread_loaded_x200", 200, act_switch, NULL, area);
        g_load_stop = 1;
        WaitForMultipleObjects((DWORD)nl, lh, TRUE, INFINITE);
        for (int i = 0; i < nl; i++) CloseHandle(lh[i]);
    }

    PHASE("child thread initial base");
    {
        wrfs((uint64_t)(uintptr_t)area);
        HANDLE h = CreateThread(NULL, 0, child_report, NULL, 0, NULL);
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
        jhex("child_initial_fsbase_while_creator_has_custom_base", g_child_base);
    }

    PHASE("preemption workers");
    // 1 spinning thread on an otherwise idle multi-core machine: few/no preemptions.
    run_workers("w_single_thread_spin_1500ms", 1, 0, 0, 1500);
    // Oversubscribed 4x: forced preemption, per-thread distinct bases.
    run_workers("w_oversubscribed_spin_1500ms", (int)si.dwNumberOfProcessors * 4, 0, 0, 1500);
    run_workers("w_oversubscribed_yield_1500ms", (int)si.dwNumberOfProcessors * 4, 0, 16, 1500);

    PHASE("suspend/get/set context/resume");
    {
        spin_t s;
        memset(&s, 0, sizeof s);
        s.a = area_new(0x1122334455667788ull);
        HANDLE h = CreateThread(NULL, 0, spinner, &s, 0, NULL);
        while (!s.ready) Sleep(1);
        Sleep(100);
        long long lost_before = s.lost;
        int rounds = 0, set_ok = 1;
        for (int i = 0; i < 200; i++) {
            SuspendThread(h);
            CONTEXT ctx;
            memset(&ctx, 0, sizeof ctx);
            ctx.ContextFlags = CONTEXT_FULL | CONTEXT_SEGMENTS;
            if (GetThreadContext(h, &ctx)) {
                if (!SetThreadContext(h, &ctx)) set_ok = 0;
                rounds++;
            }
            ResumeThread(h);
            Sleep(1);
        }
        s.stop = 1;
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
        char bb[256];
        snprintf(bb, sizeof bb, "{\"rounds\":%d,\"set_ok\":%s,\"spinner_checks\":%lld,\"lost_before_rounds\":%lld,\"lost_total\":%lld}",
                 rounds, set_ok ? "true" : "false", s.checks, lost_before, s.lost);
        jraw("suspend_setcontext_resume", bb);
    }

    PHASE("selector reload");
    {
        wrfs((uint64_t)(uintptr_t)area);
        uint16_t sel = 0;
        ok = g_reload_fs_selector(&sel, &code);
        uint64_t base_after = rdfs();
        jbool("selector_reload_ok", ok);
        jhex("selector_reload_code", code);
        jhex("fsbase_after_selector_reload", base_after);
    }

    PHASE("lazy restore");
    g_lazy_slot = TlsAlloc();
    jint("lazy_tls_index", g_lazy_slot);
    if (g_lazy_slot < 64) {
        g_lazy_teb_off = 0x1480 + 8ull * g_lazy_slot;
        lazy_t *l = (lazy_t *)VirtualAlloc(NULL, sizeof *l, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        l->area = (uint64_t)(uintptr_t)area;
        TlsSetValue(g_lazy_slot, l);
        uint64_t via_gs;
        __asm__ volatile("movq g_lazy_teb_off(%%rip), %%rax\n\tmovq %%gs:(%%rax), %0" : "=r"(via_gs) : : "rax");
        jbool("lazy_teb_slot_matches", via_gs == (uint64_t)(uintptr_t)l);
        // Forced faults: zero the base, then a plain %fs:0x28 read must fault, restore and retry.
        LARGE_INTEGER f, t0, t1;
        QueryPerformanceFrequency(&f);
        LONG64 r0 = g_lazy_restores;
        long wrong = 0;
        const long N = 20000;
        QueryPerformanceCounter(&t0);
        for (long i = 0; i < N; i++) {
            wrfs(0);
            if (fs28() != area->slot[5]) wrong++;
        }
        QueryPerformanceCounter(&t1);
        jint("lazy_forced_faults", N);
        jint("lazy_forced_restores", (long long)(g_lazy_restores - r0));
        jint("lazy_forced_wrong", wrong);
        jint("lazy_forced_ns_per_fault", (long long)((t1.QuadPart - t0.QuadPart) * 1000000000.0 / f.QuadPart / N));
        // Baseline: same loop without the fault.
        QueryPerformanceCounter(&t0);
        for (long i = 0; i < N; i++) {
            wrfs((uint64_t)(uintptr_t)area);
            if (fs28() != area->slot[5]) wrong++;
        }
        QueryPerformanceCounter(&t1);
        jint("nofault_ns_per_iter", (long long)((t1.QuadPart - t0.QuadPart) * 1000000000.0 / f.QuadPart / N));
        // Negative offsets (ELF TLS variant II, local-exec `mov %fs:-0x40, ...`) with base 0:
        // what fault does Windows report?
        {
            wrfs(0);
            uint64_t nv = 0;
            int nok = g_read_fs((uint64_t)-0x40, &nv, &code);
            jbool("neg_offset_base0_read_ok", nok);
            jhex("neg_offset_base0_code", code);
            jhex("neg_offset_base0_fault_addr", guard()->addr);
            // Lazy restore with a negative offset.
            uint64_t tp = (uint64_t)(uintptr_t)&area->slot[32];
            area->slot[24] = 0xABCDEF0123456789ull;  // tp - 0x40
            l->area = tp;
            LONG64 rn = g_lazy_restores;
            long nwrong = 0;
            for (long i = 0; i < 2000; i++) {
                uint64_t x;
                wrfs(0);
                __asm__ volatile("movq %%fs:-0x40, %0" : "=r"(x));
                if (x != area->slot[24]) nwrong++;
            }
            jint("lazy_neg_offset_restores", (long long)(g_lazy_restores - rn));
            jint("lazy_neg_offset_wrong", nwrong);
            wrfs((uint64_t)(uintptr_t)area);
        }
        l->area = 0;
        TlsSetValue(g_lazy_slot, NULL);
        // Oversubscribed threads using plain %fs reads, kept alive only by lazy restore.
        run_workers("w_lazy_oversubscribed_spin_1500ms", (int)si.dwNumberOfProcessors * 4, 1, 0, 1500);
        run_workers("w_lazy_oversubscribed_yield_1500ms", (int)si.dwNumberOfProcessors * 4, 1, 16, 1500);
        jint("lazy_declined_total", g_lazy_declined);
    }

    wrfs(orig_fs);
    jraw("completed", "true");
    printf("{%s}\n", g_json);
    fflush(stdout);
    return 0;
}
