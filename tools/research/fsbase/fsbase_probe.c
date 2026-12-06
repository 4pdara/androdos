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

static LONG CALLBACK veh(PEXCEPTION_POINTERS ep) {
    guard_t *g = (guard_t *)TlsGetValue(g_slot);
    if (!g) return EXCEPTION_CONTINUE_SEARCH;
    DWORD code = ep->ExceptionRecord->ExceptionCode;
    if (code == CODE_RAISE_TEST && g->expect_raise) {
        g->expect_raise = 0;
        g->count++;
        return EXCEPTION_CONTINUE_EXECUTION;  // RaiseException returns
    }
    if (g->resume) {
        g->code = code;
        g->count++;
        ep->ContextRecord->Rip = g->resume;
        g->resume = 0;
        return EXCEPTION_CONTINUE_EXECUTION;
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

static void area_init(tls_area_t *a, uint64_t canary) {
    memset(a, 0, sizeof *a);
    a->slot[0] = (uint64_t)(uintptr_t)a;
    a->slot[5] = canary;
}

static int area_ok(tls_area_t *a, uint64_t canary) {
    uint64_t b = 0;
    if (!g_rdfsbase(&b, NULL) || b != (uint64_t)(uintptr_t)a) return 0;
    return fs0() == (uint64_t)(uintptr_t)a && fs28() == canary;
}

// --------------------------------------------------------- worker test ----
typedef struct {
    int id;
    LONG64 iterations;
    LONG64 mismatches;
    LONG64 yields;
    int wr_ok;
    uint64_t initial_fsbase;  // FS base the new thread started with
    int initial_ok;
    DWORD run_ms;
} worker_t;

static volatile LONG g_go;

static DWORD WINAPI worker(LPVOID p) {
    worker_t *w = (worker_t *)p;
    tls_area_t *a = (tls_area_t *)VirtualAlloc(NULL, sizeof *a, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    uint64_t canary = 0x5A5A000000000000ull ^ ((uint64_t)w->id * 0x9E3779B97F4A7C15ull);
    area_init(a, canary);
    w->initial_ok = g_rdfsbase(&w->initial_fsbase, NULL);
    w->wr_ok = g_wrfsbase((uint64_t)(uintptr_t)a, NULL);
    if (!w->wr_ok) return 0;
    while (!g_go) SwitchToThread();
    DWORD start = GetTickCount();
    LONG64 it = 0, bad = 0, y = 0;
    while (GetTickCount() - start < w->run_ms) {
        for (int i = 0; i < 1000; i++) {
            if (fs0() != (uint64_t)(uintptr_t)a || fs28() != canary) bad++;
        }
        it += 1000;
        // Mix voluntary switches with preemption.
        if ((it / 1000) % 64 == 0) { SwitchToThread(); y++; }
        if ((it / 1000) % 1024 == 0) { Sleep(1); y++; }
    }
    if (!area_ok(a, canary)) bad++;
    w->iterations = it;
    w->mismatches = bad;
    w->yields = y;
    return 0;
}

// Thread created while the creator has a custom FS base: what does it start with?
static uint64_t g_child_base;
static int g_child_ok;
static DWORD WINAPI child_report(LPVOID p) {
    (void)p;
    g_child_ok = g_rdfsbase(&g_child_base, NULL);
    return 0;
}

// APC executed on the thread that owns the custom base.
static volatile LONG g_apc_ok = -1;
static tls_area_t *g_main_area;
static uint64_t g_main_canary;
static void CALLBACK apc_proc(ULONG_PTR p) {
    (void)p;
    g_apc_ok = area_ok(g_main_area, g_main_canary);
}

// Suspend / Get+SetThreadContext / Resume against a spinning thread.
typedef struct { tls_area_t *a; uint64_t canary; volatile LONG stop; volatile LONG ready; LONG64 bad; int wr_ok; } spin_t;
static DWORD WINAPI spinner(LPVOID p) {
    spin_t *s = (spin_t *)p;
    s->wr_ok = g_wrfsbase((uint64_t)(uintptr_t)s->a, NULL);
    s->ready = 1;
    if (!s->wr_ok) return 0;
    while (!s->stop) {
        if (fs0() != (uint64_t)(uintptr_t)s->a || fs28() != s->canary) s->bad++;
    }
    if (!area_ok(s->a, s->canary)) s->bad++;
    return 0;
}

static volatile const char *g_phase = "start";
#define PHASE(x) do { g_phase = (x); fprintf(stderr, "phase %s\n", (x)); fflush(stderr); } while (0)

static LONG WINAPI crash_filter(PEXCEPTION_POINTERS ep) {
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
    tls_area_t *area = (tls_area_t *)VirtualAlloc(NULL, sizeof *area, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    uint64_t canary = 0xC0FFEE00DEADBEEFull;
    area_init(area, canary);
    g_main_area = area;
    g_main_canary = canary;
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
    jbool("fs28_reads_canary", ok && v == canary);
    jhex("fs28_code", code);

    // Windows API calls while FS points at our area (Windows x64 user code uses GS only).
    PHASE("Windows API calls while FS points at our area (Windows x64 user code uses GS only).");
    {
        char tmp[64];
        snprintf(tmp, sizeof tmp, "%d", 42);
        HANDLE h = CreateEventA(NULL, FALSE, FALSE, NULL);
        CloseHandle(h);
        jbool("after_win32_calls", area_ok(area, canary));
    }

    // Voluntary context switches
    PHASE("Voluntary context switches");
    int ok_sleep0 = 1, ok_switch = 1, ok_sleep1 = 1;
    for (int i = 0; i < 5000; i++) { Sleep(0); if (!area_ok(area, canary)) ok_sleep0 = 0; }
    for (int i = 0; i < 5000; i++) { SwitchToThread(); if (!area_ok(area, canary)) ok_switch = 0; }
    for (int i = 0; i < 50; i++) { Sleep(1); if (!area_ok(area, canary)) ok_sleep1 = 0; }
    jbool("survives_sleep0_x5000", ok_sleep0);
    jbool("survives_switchtothread_x5000", ok_switch);
    jbool("survives_sleep1_x50", ok_sleep1);

    // Exception round trips
    PHASE("Exception round trips");
    {
        guard_t *g = guard();
        g->expect_raise = 1;
        RaiseException(CODE_RAISE_TEST, 0, 0, NULL);
        jbool("survives_raiseexception_veh_continue", area_ok(area, canary));
        uint32_t c1 = g_null_deref();
        jhex("null_deref_code", c1);
        jbool("survives_access_violation", c1 == EXCEPTION_ACCESS_VIOLATION && area_ok(area, canary));
        uint32_t c2 = g_ud2();
        jhex("ud2_code", c2);
        jbool("survives_illegal_instruction", c2 == EXCEPTION_ILLEGAL_INSTRUCTION && area_ok(area, canary));
        int seen = 1;
        for (int i = 0; i < 1000; i++) { if (g_null_deref() != EXCEPTION_ACCESS_VIOLATION || !area_ok(area, canary)) seen = 0; }
        jbool("survives_access_violation_x1000", seen);
    }

    // APC
    PHASE("APC");
    QueueUserAPC(apc_proc, GetCurrentThread(), 0);
    SleepEx(10, TRUE);
    jint("apc_sees_area", g_apc_ok);
    jbool("survives_apc", area_ok(area, canary));

    // Child thread created while a custom base is set
    PHASE("Child thread created while a custom base is set");
    {
        HANDLE h = CreateThread(NULL, 0, child_report, NULL, 0, NULL);
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
        jbool("child_rdfsbase_ok", g_child_ok);
        jhex("child_initial_fsbase", g_child_base);
        jbool("child_inherits_creator_base", g_child_base == (uint64_t)(uintptr_t)area);
    }

    // Per-thread + preemption: 4x oversubscribed workers, each with its own base
    PHASE("Per-thread + preemption: 4x oversubscribed workers, each with its own base");
    {
        int n = (int)si.dwNumberOfProcessors * 4;
        if (n > 64) n = 64;
        worker_t ws[64];
        HANDLE hs[64];
        g_go = 0;
        for (int i = 0; i < n; i++) {
            memset(&ws[i], 0, sizeof ws[i]);
            ws[i].id = i + 1;
            ws[i].run_ms = 1500;
            hs[i] = CreateThread(NULL, 0, worker, &ws[i], 0, NULL);
        }
        Sleep(50);
        g_go = 1;
        int main_ok = 1;
        for (int i = 0; i < 200; i++) { Sleep(5); if (!area_ok(area, canary)) main_ok = 0; }
        WaitForMultipleObjects((DWORD)n, hs, TRUE, INFINITE);
        LONG64 it = 0, bad = 0, y = 0;
        int all_wr = 1, distinct_init = 1;
        for (int i = 0; i < n; i++) {
            it += ws[i].iterations; bad += ws[i].mismatches; y += ws[i].yields;
            if (!ws[i].wr_ok) all_wr = 0;
            CloseHandle(hs[i]);
        }
        (void)distinct_init;
        jint("threads", n);
        jbool("threads_all_wrfsbase_ok", all_wr);
        jint("threads_total_checks", it);
        jint("threads_total_yields", y);
        jint("threads_mismatches", bad);
        jhex("thread1_initial_fsbase", ws[0].initial_fsbase);
        jbool("main_survives_while_threads_run", main_ok && area_ok(area, canary));
    }

    // Suspend + GetThreadContext + SetThreadContext + Resume of a spinning thread
    PHASE("Suspend + GetThreadContext + SetThreadContext + Resume of a spinning thread");
    {
        spin_t s;
        memset(&s, 0, sizeof s);
        s.a = (tls_area_t *)VirtualAlloc(NULL, sizeof(tls_area_t), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        s.canary = 0x1122334455667788ull;
        area_init(s.a, s.canary);
        HANDLE h = CreateThread(NULL, 0, spinner, &s, 0, NULL);
        while (!s.ready) Sleep(1);
        int ctx_rounds = 0, set_ok = 1;
        for (int i = 0; i < 200; i++) {
            SuspendThread(h);
            CONTEXT ctx;
            memset(&ctx, 0, sizeof ctx);
            ctx.ContextFlags = CONTEXT_FULL | CONTEXT_SEGMENTS;
            if (GetThreadContext(h, &ctx)) {
                if (!SetThreadContext(h, &ctx)) set_ok = 0;
                ctx_rounds++;
            }
            ResumeThread(h);
            Sleep(1);
        }
        s.stop = 1;
        WaitForSingleObject(h, INFINITE);
        CloseHandle(h);
        jint("suspend_setcontext_rounds", ctx_rounds);
        jbool("suspend_setcontext_all_ok", set_ok);
        jint("suspend_setcontext_mismatches", s.bad);
    }

    // Selector reload: does `mov %ax,%fs` reset the base (to the GDT value)?
    PHASE("Selector reload: does `mov %ax,%fs` reset the base (to the GDT value)?");
    {
        uint16_t sel = 0;
        ok = g_reload_fs_selector(&sel, &code);
        uint64_t base_after = 0;
        g_rdfsbase(&base_after, NULL);
        jbool("selector_reload_ok", ok);
        jhex("selector_reload_code", code);
        jhex("fsbase_after_selector_reload", base_after);
        jbool("selector_reload_clobbers_base", base_after != (uint64_t)(uintptr_t)area);
        g_wrfsbase((uint64_t)(uintptr_t)area, NULL);
        jbool("rewrite_after_reload_ok", area_ok(area, canary));
    }

    int final_ok = area_ok(area, canary);
    jbool("final_ok", final_ok);
    g_wrfsbase(orig_fs, NULL);
    jraw("verdict", final_ok ? "\"wrfsbase_usable\"" : "\"wrfsbase_unreliable\"");
    printf("{%s}\n", g_json);
    fflush(stdout);
    return 0;
}
