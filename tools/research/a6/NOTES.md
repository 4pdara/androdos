# A6 research notes: compiled ART code on Windows x64

Research branch only. ART pin `ed6c006bd06ae060bd9698fd2cb25c4865512ec3`
(android-16.0.0_r1). Evidence: workflow `research-a6.yml`, run
47721783406 (Windows 2022 and 2025, normal and AppContainer; Linux x64),
copied under `results/`.

## Measured

| What | Result | Source |
| --- | --- | --- |
| Pinned ART, CPU-bound core-oj workloads, steady state | switch 3.38 s, nterp 1.59 s, JIT 0.16 s (21x vs switch); first JIT iteration 0.25 s | Linux CI, `interp-jit-ci-*.jsonl` |
| Same, local Xeon 2.1 GHz | switch 5.7 s, nterp 2.2 s, JIT 0.24-0.29 s | `interp-jit-local.jsonl` |
| GS-relative instructions in JIT x86-64 code | 8.6 % of instructions, 20.9 per KiB, 7.5 per method (227 methods); 1015 calls, 367 mov, 257 testl | `jitdump-gs-ci-*.json` |
| Code size if each GS access becomes TEB slot + base form / reserved register | +15.4 % / -3.0 % (estimate from instruction lengths) | same |
| GS instructions in Linux `libart.so` assembly | 1,368 quick/JNI entrypoints, 190 nterp, 2 C++ | objdump of art-vm artifact 47234519365 |
| TlsAlloc at main() of a static exe | 62 of 64 inline slots free; fixed slot 63 reserved | Windows CI |
| gs:[0x1678] == TlsGetValue(63), 8 threads time-sliced on one CPU | 16,000,000 reads, 0 errors (normal and AppContainer) | Windows CI |
| Cost per Thread access, throughput-bound loop (base 0.62 ns/iter) | register ~0-0.08 ns, TEB slot ~0-0.02 ns (one 0.18 outlier), PE TLS chain 0.31-0.39 ns, current port_assembly.py expansion 0.64-0.70 ns | Windows CI `dense_ns_per_check` |
| Same, latency-bound loop | all variants within noise | Windows CI `bench_ns_per_check` |
| ProcessDynamicCodePolicy in AppContainer | ProhibitDynamicCode = 0 | Windows CI |
| RW->RX, dual view of one pagefile section (RW view 0x4, RX view 0x20), exec file view, COW exec file view patched in place, file view placed in a placeholder reservation | all work in AppContainer | Windows CI |
| `testq %rax,-8192(%rsp)` frame probes, default 1 MiB stack | no fault until exhaustion, then 0xC00000FD | Windows CI |
| Same with SetThreadStackGuarantee(64 KiB) | 0xC00000FD at exhaustion | Windows CI |
| Committed stack + 16 KiB PAGE_NOACCESS region (ART layout) | 0xC0000005 inside the region, recovered by a VEH | Windows CI |

## Source counts (pinned ART)

- Compiler `gs()` sites: `code_generator_x86_64.cc` 15, `intrinsics_x86_64.cc` 4,
  `jni_macro_assembler_x86_64.cc` 17, `trampoline_compiler.cc` 1.
- Runtime assembly `%gs` source lines: `quick_entrypoints_x86_64.S` 49,
  `asm_support_x86_64.S` 6 (macros), `jni_entrypoints_x86_64.S` 4,
  `native_entrypoints_x86_64.S` 1; nterp `rSELF` (= `%gs`) 43 uses.
- x86-64 codegen requires implicit stack-overflow checks
  (`DCHECK(GetImplicitStackOverflowChecks())`, probe at RSP-8192);
  implicit null checks are optional (`ART_USE_RESTRICTED_MODE` turns them off).
- `ElfOatFile` maps OAT segments itself (reservation + `MapFileAtAddress`,
  `PROT_EXEC` for PF_X); `DlOpenOatFile` is already rejected on Windows.
  x86-64 segment alignment is 4 KiB (`kElfSegmentAlignment`), Windows views
  need 64 KiB.
- JIT code cache: dual view over a memfd, or single view if RWX is allowed.
