// A6 research probe: what compiled ART code needs from Windows x64.
// Not part of any product build. Prints one JSON object on stdout.
//
//  1. tls_slot   - TlsAlloc slot occupancy at main(); whether a fixed slot
//                  (index 63) can be reserved; gs:[0x1480+8*k] == TlsGetValue
//                  for 8 threads time-sliced on one CPU.
//  2. bench      - cost of one "suspend check" (testl $imm, flags(Thread*))
//                  per loop iteration for each way of reaching Thread*:
//                    reg      Thread* in a reserved register   (option b)
//                    teb_slot movq %gs:0x1678 + field          (option a)
//                    pe_tls   _tls_index/gs:0x58/SECREL chain  (4 loads)
//                    pe_tls_spill  the same with push/pop r10/r11, i.e. the
//                             expansion port_assembly.py emits today
//                  once in a latency-bound loop (bench_*) and once in a
//                  throughput-bound loop (dense_*).
//  3. code       - dynamic code in this process: ProcessDynamicCodePolicy,
//                  RW->RX publication, a JIT-style dual view of one pagefile
//                  section (RW view + RX view), executable and copy-on-write
//                  executable views of a real file (OAT-style), and a file view
//                  placed into a reserved placeholder (VirtualAlloc2 +
//                  MapViewOfFile3), as ElfFileImpl::Load needs.
//  4. stack      - what an ART x86-64 frame-entry probe (testq %rax,-8192(%rsp))
//                  does on Windows thread stacks: default stack, stack with
//                  SetThreadStackGuarantee, and a fully committed stack with an
//                  ART-style PAGE_NOACCESS region recovered by a vectored
//                  exception handler.
//
// Build: clang --target=x86_64-w64-windows-gnu -fno-emulated-tls -fuse-ld=lld -O2
//        a6_probe.c -o a6_probe.exe
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define FIXED_SLOT 63
#define SLOT_OFFSET (0x1480 + 8 * FIXED_SLOT)  // 0x1678, TEB.TlsSlots[63]
#define STR2(x) #x
#define STR(x) STR2(x)

typedef struct FakeThread {
  uint8_t pad[0x30];
  volatile uint32_t flags;  // stands in for Thread::tls32_.state_and_flags
  uint32_t pad2;
  void* self;
} FakeThread;

_Thread_local FakeThread* tls_thread;  // native PE TLS, like androdos_art_current_thread
extern unsigned int _tls_index;

static double now_ms(void) {
  static LARGE_INTEGER f;
  LARGE_INTEGER c;
  if (!f.QuadPart) QueryPerformanceFrequency(&f);
  QueryPerformanceCounter(&c);
  return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}

/* ---------------- 1. TLS slot ---------------- */
static int slot_reserved = 0;
static int slots_free_at_main = 0, first_free_at_main = -1;
static volatile LONG slot_errors = 0, slot_reads_total = 0;

static void reserve_fixed_slot(void) {
  DWORD taken[64];
  int n = 0;
  for (;;) {
    DWORD i = TlsAlloc();
    if (i == TLS_OUT_OF_INDEXES) break;
    if (i >= 64) { TlsFree(i); break; }
    if (first_free_at_main < 0) first_free_at_main = (int)i;
    slots_free_at_main++;
    if (i == FIXED_SLOT) { slot_reserved = 1; break; }
    taken[n++] = i;
  }
  for (int j = 0; j < n; ++j) TlsFree(taken[j]);
}

static DWORD WINAPI slot_worker(void* arg) {
  FakeThread* mine = (FakeThread*)arg;
  TlsSetValue(FIXED_SLOT, mine);
  LONG errors = 0;
  for (int i = 0; i < 2000000; ++i) {
    FakeThread* seen;
    __asm__ volatile("movq %%gs:" STR(SLOT_OFFSET) ", %0" : "=r"(seen));
    if (seen != mine || seen != TlsGetValue(FIXED_SLOT)) errors++;
    if ((i & 1023) == 0) SwitchToThread();
  }
  InterlockedAdd(&slot_errors, errors);
  InterlockedAdd(&slot_reads_total, 2000000);
  return 0;
}

static void test_tls_slot(void) {
  if (!slot_reserved) return;
  DWORD_PTR process_mask, system_mask;
  GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask);
  DWORD_PTR one = process_mask & (~process_mask + 1);
  static FakeThread objects[8];
  HANDLE threads[8];
  for (int i = 0; i < 8; ++i) {
    threads[i] = CreateThread(NULL, 0, slot_worker, &objects[i], CREATE_SUSPENDED, NULL);
    SetThreadAffinityMask(threads[i], one);
    ResumeThread(threads[i]);
  }
  WaitForMultipleObjects(8, threads, TRUE, INFINITE);
  for (int i = 0; i < 8; ++i) CloseHandle(threads[i]);
}

/* ---------------- 2. micro-benchmark ---------------- */
#define ITER 200000000LL

static double bench_none(void) {
  uint64_t acc = 1;
  double t = now_ms();
  for (long long i = 0; i < ITER; ++i) {
    __asm__ volatile("imulq $3, %0, %0\n\taddq %1, %0" : "+r"(acc) : "r"(i));
  }
  t = now_ms() - t;
  __asm__ volatile("" ::"r"(acc));
  return t;
}

static double bench_reg(FakeThread* self) {
  uint64_t acc = 1;
  double t = now_ms();
  for (long long i = 0; i < ITER; ++i) {
    __asm__ volatile(
        "imulq $3, %0, %0\n\taddq %1, %0\n\t"
        "testl $3, 0x30(%2)\n\tjnz 1f\n1:"
        : "+r"(acc) : "r"(i), "r"(self) : "cc");
  }
  t = now_ms() - t;
  __asm__ volatile("" ::"r"(acc));
  return t;
}

static double bench_teb_slot(void) {
  uint64_t acc = 1;
  double t = now_ms();
  for (long long i = 0; i < ITER; ++i) {
    __asm__ volatile(
        "imulq $3, %0, %0\n\taddq %1, %0\n\t"
        "movq %%gs:" STR(SLOT_OFFSET) ", %%r11\n\t"
        "testl $3, 0x30(%%r11)\n\tjnz 1f\n1:"
        : "+r"(acc) : "r"(i) : "r11", "cc");
  }
  t = now_ms() - t;
  __asm__ volatile("" ::"r"(acc));
  return t;
}

static double bench_pe_tls(void) {
  uint64_t acc = 1;
  double t = now_ms();
  for (long long i = 0; i < ITER; ++i) {
    __asm__ volatile(
        "imulq $3, %0, %0\n\taddq %1, %0\n\t"
        "movl _tls_index(%%rip), %%r10d\n\t"
        "movq %%gs:0x58, %%r11\n\t"
        "movq (%%r11,%%r10,8), %%r11\n\t"
        "movq tls_thread@SECREL32(%%r11), %%r11\n\t"
        "testl $3, 0x30(%%r11)\n\tjnz 1f\n1:"
        : "+r"(acc) : "r"(i) : "r10", "r11", "cc");
  }
  t = now_ms() - t;
  __asm__ volatile("" ::"r"(acc));
  return t;
}

static double bench_pe_tls_spill(void) {
  uint64_t acc = 1;
  double t = now_ms();
  for (long long i = 0; i < ITER; ++i) {
    __asm__ volatile(
        "imulq $3, %0, %0\n\taddq %1, %0\n\t"
        "pushq %%r10\n\tpushq %%r11\n\t"
        "movl _tls_index(%%rip), %%r10d\n\t"
        "movq %%gs:0x58, %%r11\n\t"
        "movq (%%r11,%%r10,8), %%r11\n\t"
        "movq tls_thread@SECREL32(%%r11), %%r11\n\t"
        "testl $3, 0x30(%%r11)\n\t"
        "popq %%r11\n\tpopq %%r10\n\tjnz 1f\n1:"
        : "+r"(acc) : "r"(i) : "cc", "memory");
  }
  t = now_ms() - t;
  __asm__ volatile("" ::"r"(acc));
  return t;
}

/* Throughput-bound loop: independent single-cycle work, so the check's
   loads and uops are not hidden behind a dependency chain. */
#define DENSE_BODY "addq $1, %0\n\taddq $2, %1\n\taddq $3, %2\n\txorq %3, %0\n\taddq %3, %1\n\t"
#define DENSE_LOOP(asm_block)          \
  uint64_t a = 1, b = 2, c = 3;        \
  double t = now_ms();                 \
  for (long long i = 0; i < ITER; ++i) { asm_block; } \
  t = now_ms() - t;                    \
  __asm__ volatile("" ::"r"(a), "r"(b), "r"(c)); \
  return t;

static double dense_none(void) {
  DENSE_LOOP(__asm__ volatile(DENSE_BODY : "+r"(a), "+r"(b), "+r"(c) : "r"(i) : "cc"))
}
static double dense_reg(FakeThread* self) {
  DENSE_LOOP(__asm__ volatile(DENSE_BODY "testl $3, 0x30(%4)\n\tjnz 1f\n1:"
                              : "+r"(a), "+r"(b), "+r"(c) : "r"(i), "r"(self) : "cc"))
}
static double dense_teb_slot(void) {
  DENSE_LOOP(__asm__ volatile(DENSE_BODY "movq %%gs:" STR(SLOT_OFFSET) ", %%r11\n\ttestl $3, 0x30(%%r11)\n\tjnz 1f\n1:"
                              : "+r"(a), "+r"(b), "+r"(c) : "r"(i) : "r11", "cc"))
}
static double dense_pe_tls(void) {
  DENSE_LOOP(__asm__ volatile(DENSE_BODY
                              "movl _tls_index(%%rip), %%r10d\n\tmovq %%gs:0x58, %%r11\n\tmovq (%%r11,%%r10,8), %%r11\n\t"
                              "movq tls_thread@SECREL32(%%r11), %%r11\n\ttestl $3, 0x30(%%r11)\n\tjnz 1f\n1:"
                              : "+r"(a), "+r"(b), "+r"(c) : "r"(i) : "r10", "r11", "cc"))
}
static double dense_pe_tls_spill(void) {
  DENSE_LOOP(__asm__ volatile(DENSE_BODY
                              "pushq %%r10\n\tpushq %%r11\n\tmovl _tls_index(%%rip), %%r10d\n\tmovq %%gs:0x58, %%r11\n\t"
                              "movq (%%r11,%%r10,8), %%r11\n\tmovq tls_thread@SECREL32(%%r11), %%r11\n\t"
                              "testl $3, 0x30(%%r11)\n\tpopq %%r11\n\tpopq %%r10\n\tjnz 1f\n1:"
                              : "+r"(a), "+r"(b), "+r"(c) : "r"(i) : "cc", "memory"))
}

/* ---------------- 3. dynamic code ---------------- */
typedef int (*int_fn)(void);
static const uint8_t code42[] = {0xB8, 42, 0, 0, 0, 0xC3};  // mov eax,42; ret
static const uint8_t code43[] = {0xB8, 43, 0, 0, 0, 0xC3};

typedef PVOID(WINAPI* VirtualAlloc2Fn)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, void*, ULONG);
typedef PVOID(WINAPI* MapViewOfFile3Fn)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, void*, ULONG);
#ifndef MEM_RESERVE_PLACEHOLDER
#define MEM_RESERVE_PLACEHOLDER 0x00040000
#define MEM_REPLACE_PLACEHOLDER 0x00004000
#define MEM_PRESERVE_PLACEHOLDER 0x00000002
#endif

static DWORD protect_of(void* p) {
  MEMORY_BASIC_INFORMATION m;
  return VirtualQuery(p, &m, sizeof m) ? m.Protect : 0;
}

static void test_code(FILE* out, int contained) {
  PROCESS_MITIGATION_DYNAMIC_CODE_POLICY dyn;
  memset(&dyn, 0, sizeof dyn);
  BOOL got = GetProcessMitigationPolicy(GetCurrentProcess(), ProcessDynamicCodePolicy, &dyn, sizeof dyn);
  fprintf(out, ",\"dynamic_code_policy_query\":%d,\"prohibit_dynamic_code\":%u", got ? 1 : 0,
          (unsigned)dyn.ProhibitDynamicCode);

  // RW -> RX publication.
  int rwrx = -1;
  uint8_t* p = (uint8_t*)VirtualAlloc(NULL, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
  DWORD old;
  if (p) {
    memcpy(p, code42, sizeof code42);
    if (VirtualProtect(p, 4096, PAGE_EXECUTE_READ, &old) && FlushInstructionCache(GetCurrentProcess(), p, 4096))
      rwrx = ((int_fn)p)();
    VirtualFree(p, 0, MEM_RELEASE);
  }
  fprintf(out, ",\"rw_to_rx_result\":%d", rwrx);

  // JIT-style dual view of one pagefile-backed section.
  int dual1 = -1, dual2 = -1;
  DWORD wprot = 0, xprot = 0;
  HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_EXECUTE_READWRITE | SEC_COMMIT, 0, 1 << 20, NULL);
  DWORD section_error = section ? 0 : GetLastError();
  if (section) {
    uint8_t* w = (uint8_t*)MapViewOfFile(section, FILE_MAP_WRITE, 0, 0, 0);
    uint8_t* x = (uint8_t*)MapViewOfFile(section, FILE_MAP_READ | FILE_MAP_EXECUTE, 0, 0, 0);
    if (w && x) {
      memcpy(w, code42, sizeof code42);
      FlushInstructionCache(GetCurrentProcess(), x, 4096);
      dual1 = ((int_fn)x)();
      memcpy(w, code43, sizeof code43);
      FlushInstructionCache(GetCurrentProcess(), x, 4096);
      dual2 = ((int_fn)x)();
      wprot = protect_of(w);
      xprot = protect_of(x);
    } else {
      section_error = GetLastError();
    }
    if (w) UnmapViewOfFile(w);
    if (x) UnmapViewOfFile(x);
    CloseHandle(section);
  }
  fprintf(out, ",\"dual_view_results\":[%d,%d],\"dual_view_w_protect\":\"0x%lx\",\"dual_view_x_protect\":\"0x%lx\",\"dual_view_error\":%lu",
          dual1, dual2, (unsigned long)wprot, (unsigned long)xprot, (unsigned long)section_error);

  // OAT-style executable views of a real file. The file is written by the
  // unconstrained run next to the executable and only read when contained.
  wchar_t path[MAX_PATH];
  GetModuleFileNameW(NULL, path, MAX_PATH);
  wchar_t* slash = wcsrchr(path, L'\\');
  wcscpy(slash ? slash + 1 : path, L"a6-oat-like.bin");
  if (!contained) {
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
      static uint8_t image[3 * 65536];
      memset(image, 0xCC, sizeof image);
      memcpy(image + 65536, code42, sizeof code42);
      memcpy(image + 65536 + 4096, code43, sizeof code43);
      DWORD written;
      WriteFile(f, image, sizeof image, &written, NULL);
      CloseHandle(f);
    }
  }
  int file_rx = -1, file_cow_before = -1, file_cow_after = -1, placeholder_rx = -1;
  DWORD file_error = 0, placeholder_error = 0;
  HANDLE file = CreateFileW(path, GENERIC_READ | GENERIC_EXECUTE, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
  if (file == INVALID_HANDLE_VALUE) {
    file_error = GetLastError();
  } else {
    HANDLE m = CreateFileMappingW(file, NULL, PAGE_EXECUTE_READ, 0, 0, NULL);
    if (m) {
      uint8_t* v = (uint8_t*)MapViewOfFile(m, FILE_MAP_READ | FILE_MAP_EXECUTE, 0, 65536, 65536);
      if (v) { file_rx = ((int_fn)v)(); UnmapViewOfFile(v); } else file_error = GetLastError();
      CloseHandle(m);
    } else file_error = GetLastError();
    // Copy-on-write executable view, patched in place as a relocation would be.
    m = CreateFileMappingW(file, NULL, PAGE_EXECUTE_WRITECOPY, 0, 0, NULL);
    if (m) {
      uint8_t* v = (uint8_t*)MapViewOfFile(m, FILE_MAP_COPY | FILE_MAP_EXECUTE, 0, 65536, 65536);
      if (v) {
        file_cow_before = ((int_fn)v)();
        if (VirtualProtect(v, 4096, PAGE_WRITECOPY, &old)) {  // FILE_MAP_COPY views take WRITECOPY
          v[1] = 44;
          VirtualProtect(v, 4096, PAGE_EXECUTE_READ, &old);
          FlushInstructionCache(GetCurrentProcess(), v, 4096);
          file_cow_after = ((int_fn)v)();
        }
        UnmapViewOfFile(v);
      } else if (!file_error) file_error = GetLastError();
      CloseHandle(m);
    } else if (!file_error) file_error = GetLastError();
    // File view at a chosen address inside a reservation (placeholder API).
    HMODULE kb = GetModuleHandleW(L"kernelbase.dll");
    VirtualAlloc2Fn va2 = kb ? (VirtualAlloc2Fn)(void*)GetProcAddress(kb, "VirtualAlloc2") : NULL;
    MapViewOfFile3Fn mv3 = kb ? (MapViewOfFile3Fn)(void*)GetProcAddress(kb, "MapViewOfFile3") : NULL;
    if (va2 && mv3) {
      uint8_t* r = (uint8_t*)va2(NULL, NULL, 3 * 65536, MEM_RESERVE | MEM_RESERVE_PLACEHOLDER, PAGE_NOACCESS, NULL, 0);
      if (r && VirtualFree(r + 65536, 65536, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER)) {
        HANDLE pm = CreateFileMappingW(file, NULL, PAGE_EXECUTE_READ, 0, 0, NULL);
        uint8_t* v = pm ? (uint8_t*)mv3(pm, GetCurrentProcess(), r + 65536, 65536, 65536, MEM_REPLACE_PLACEHOLDER,
                                        PAGE_EXECUTE_READ, NULL, 0)
                        : NULL;
        if (v == r + 65536) placeholder_rx = ((int_fn)v)();
        else placeholder_error = GetLastError();
        if (v) UnmapViewOfFile(v);
        if (pm) CloseHandle(pm);
      } else placeholder_error = GetLastError();
    } else placeholder_error = 127;
    CloseHandle(file);
  }
  fprintf(out, ",\"file_rx_view_result\":%d,\"file_cow_exec_results\":[%d,%d],\"file_error\":%lu"
               ",\"placeholder_file_view_result\":%d,\"placeholder_error\":%lu",
          file_rx, file_cow_before, file_cow_after, (unsigned long)file_error, placeholder_rx,
          (unsigned long)placeholder_error);
}

/* ---------------- 4. stack probes ---------------- */
static volatile DWORD seen_code = 0;
static volatile uintptr_t seen_addr = 0, seen_rsp = 0;
static volatile LONG probing_thread = 0;
static uintptr_t protect_lo = 0, protect_hi = 0;

static __attribute__((noinline)) void recover(void) { ExitThread(77); }

static LONG CALLBACK veh(EXCEPTION_POINTERS* e) {
  if ((LONG)GetCurrentThreadId() != probing_thread) return EXCEPTION_CONTINUE_SEARCH;
  DWORD code = e->ExceptionRecord->ExceptionCode;
  if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_STACK_OVERFLOW && code != STATUS_GUARD_PAGE_VIOLATION)
    return EXCEPTION_CONTINUE_SEARCH;
  seen_code = code;
  seen_addr = e->ExceptionRecord->NumberParameters >= 2 ? (uintptr_t)e->ExceptionRecord->ExceptionInformation[1] : 0;
  seen_rsp = (uintptr_t)e->ContextRecord->Rsp;
  // Continue on a known-good part of the stack (ART would instead redirect
  // to art_quick_throw_stack_overflow after its handler checks the PC).
  ULONG_PTR lo, hi;
  GetCurrentThreadStackLimits(&lo, &hi);
  e->ContextRecord->Rsp = (hi - 4096) & ~(uintptr_t)15;
  e->ContextRecord->Rsp -= 8;
  e->ContextRecord->Rip = (uintptr_t)recover;
  return EXCEPTION_CONTINUE_EXECUTION;
}

static volatile long depth_reached = 0;
static __attribute__((noinline)) long probe_recurse(long depth) {
  volatile char frame[256];
  frame[0] = (char)depth;
  __asm__ volatile("testq %%rax, -8192(%%rsp)" ::: "memory");  // ART x86-64 frame entry probe
  depth_reached = depth;
  if (depth > 100000) return depth;
  return probe_recurse(depth + 1) + frame[0];
}

typedef struct { int mode; } StackCase;  // 0 default, 1 guarantee, 2 committed + ART region

static DWORD WINAPI stack_worker(void* arg) {
  int mode = ((StackCase*)arg)->mode;
  probing_thread = (LONG)GetCurrentThreadId();
  ULONG_PTR lo, hi;
  GetCurrentThreadStackLimits(&lo, &hi);
  if (mode == 1) {
    ULONG g = 64 * 1024;
    SetThreadStackGuarantee(&g);
  } else if (mode == 2) {
    // ART-style protected region: 16 KiB above the lowest 64 KiB of the
    // reservation (left to the OS), on a stack committed at creation.
    protect_lo = lo + 65536;
    protect_hi = protect_lo + 16384;
    DWORD old;
    if (!VirtualProtect((void*)protect_lo, 16384, PAGE_NOACCESS, &old)) return 90;
  }
  probe_recurse(0);
  return 0;
}

static void run_stack_case(FILE* out, const char* name, int mode) {
  StackCase c = {mode};
  seen_code = 0; seen_addr = 0; depth_reached = 0;
  SIZE_T size = 1 << 20;
  DWORD flags = mode == 2 ? 0 : STACK_SIZE_PARAM_IS_A_RESERVATION;  // mode 2 commits the whole stack
  HANDLE t = CreateThread(NULL, size, stack_worker, &c, flags, NULL);
  DWORD code = 0;
  if (t) {
    WaitForSingleObject(t, 30000);
    GetExitCodeThread(t, &code);
    CloseHandle(t);
  }
  fprintf(out, ",\"stack_%s\":{\"thread_exit\":%lu,\"exception\":\"0x%lx\",\"depth\":%ld,\"fault_in_art_region\":%d}",
          name, (unsigned long)code, (unsigned long)seen_code, depth_reached,
          (mode == 2 && seen_addr >= protect_lo && seen_addr < protect_hi) ? 1 : 0);
}

int main(int argc, char** argv) {
  reserve_fixed_slot();  // first, like an engine pre-main reservation would
  int contained = 0;
  HANDLE token;
  if (OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
    DWORD is_ac = 0, len = 0;
    if (GetTokenInformation(token, TokenIsAppContainer, &is_ac, sizeof is_ac, &len)) contained = is_ac != 0;
    CloseHandle(token);
  }
  FILE* out = stdout;
  fprintf(out, "{\"appcontainer\":%d,\"tls_index\":%u,\"tls_slots_free_below_64_at_main\":%d,\"first_free_slot\":%d,"
               "\"fixed_slot\":%d,\"fixed_slot_reserved\":%d",
          contained, _tls_index, slots_free_at_main, first_free_at_main, FIXED_SLOT, slot_reserved);
  test_tls_slot();
  fprintf(out, ",\"slot_reads\":%ld,\"slot_errors\":%ld", (long)slot_reads_total, (long)slot_errors);
  fflush(out);

  static FakeThread self_object;
  self_object.self = &self_object;
  tls_thread = &self_object;
  if (slot_reserved) TlsSetValue(FIXED_SLOT, &self_object);
  SetThreadAffinityMask(GetCurrentThread(), 1);
  double b0 = bench_none(), b1 = bench_reg(&self_object);
  double b2 = slot_reserved ? bench_teb_slot() : -1, b3 = bench_pe_tls(), b4 = bench_pe_tls_spill();
  double b0b = bench_none();
  double base = b0 < b0b ? b0 : b0b;
  fprintf(out, ",\"bench_iterations\":%lld,\"bench_ms\":{\"none\":%.1f,\"reg\":%.1f,\"teb_slot\":%.1f,\"pe_tls\":%.1f,\"pe_tls_spill\":%.1f}",
          ITER, base, b1, b2, b3, b4);
  fprintf(out, ",\"bench_ns_per_check\":{\"reg\":%.3f,\"teb_slot\":%.3f,\"pe_tls\":%.3f,\"pe_tls_spill\":%.3f}",
          (b1 - base) * 1e6 / ITER, (b2 - base) * 1e6 / ITER, (b3 - base) * 1e6 / ITER, (b4 - base) * 1e6 / ITER);
  fflush(out);

  double d0 = dense_none(), d1 = dense_reg(&self_object);
  double d2 = slot_reserved ? dense_teb_slot() : -1, d3 = dense_pe_tls(), d4 = dense_pe_tls_spill();
  double d0b = dense_none();
  double dbase = d0 < d0b ? d0 : d0b;
  fprintf(out, ",\"dense_bench_ms\":{\"none\":%.1f,\"reg\":%.1f,\"teb_slot\":%.1f,\"pe_tls\":%.1f,\"pe_tls_spill\":%.1f}",
          dbase, d1, d2, d3, d4);
  fprintf(out, ",\"dense_ns_per_check\":{\"reg\":%.3f,\"teb_slot\":%.3f,\"pe_tls\":%.3f,\"pe_tls_spill\":%.3f}",
          (d1 - dbase) * 1e6 / ITER, (d2 - dbase) * 1e6 / ITER, (d3 - dbase) * 1e6 / ITER, (d4 - dbase) * 1e6 / ITER);
  fflush(out);

  test_code(out, contained);
  fflush(out);

  PVOID h = AddVectoredExceptionHandler(1, veh);
  run_stack_case(out, "default_reserve", 0);
  run_stack_case(out, "guarantee_64k", 1);
  run_stack_case(out, "committed_art_region", 2);
  RemoveVectoredExceptionHandler(h);
  fprintf(out, "}\n");
  return 0;
}
