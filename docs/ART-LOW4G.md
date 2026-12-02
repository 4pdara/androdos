# Bounded low-address Windows memory for ART bring-up

ART's pinned `libartbase/base/mem_map.cc` at commit
`ed6c006bd06ae060bd9698fd2cb25c4865512ec3` has an explicit `low_4gb` mapping
contract, including an exclusive end fitting in 32 bits. AndroDos now adds
one prerequisite to its existing experimental resource ABI:
`androdos_memory_map_low4g(size, protection)`.

The Windows provider queries free candidates with VirtualQuery and reserves an
exact allocation-granularity-aligned base with VirtualAlloc. A reservation
never replaces existing mappings. Concurrent reservations can invalidate a
candidate; retries advance monotonically and are bounded to 65,536 queries.
The accepted interval starts at the system allocation granularity (64 KiB on
supported hosts) and excludes the final 64 KiB below 4 GiB, keeping the exclusive
end below 4 GiB. No caller-selected address or unrestricted fallback is allowed.
Failure to find low address space returns ENOMEM. The provider checks the full
resulting range before registering it. This does not require VirtualAlloc2.

The existing 4 MiB per-map, 16 MiB live-byte and 16-live-map limits apply jointly
to normal and low-address allocations. W+X is rejected. Page protection,
executable leases, wait/wake storage validation, explicit release and automatic
cleanup use the existing arena ownership. This is anonymous committed memory,
not a full mmap implementation or a production-size ART heap.

The new ELF import has a typed System V-to-Windows x64 assembly adapter; the
existing integer-only ARM64 adapter registry can also resolve it. Neither an
Android syscall number nor a JNI interface is introduced. Probe ABI stays 7;
the internal resource statistics gain two 64-bit fields, and the jointly-built
child report grows from 736 to 752 bytes.

## Acceptance and limits

The Windows unit test verifies low pointer round-trips, zero initialization,
OS-reported page protection, executable pinning, four concurrent workers doing
1,000 allocation/free cycles, shared limits and automatic cleanup. It reserves
all currently free low-address holes with independent VirtualQuery/VirtualAlloc
calls and requires low-address allocation to fail without falling back above
4 GiB, while unrestricted allocation still works. Reservations are released.

The Android-target ELF fixture runs three guest workers inside the actual
AppContainer. It exercises 192 allocations with 32-bit pointer round-trips,
zero initialization and read-only protection. Sixteen mixed maps are left for
automatic cleanup, and both allocation paths must observe the same limit.
Host-side statistics require exactly 200 low maps, 208 total maps, 192 explicit
unmaps, 16 automatic unmaps, an exclusive end below 4 GiB and no live resources.
Existing SID, host/peer-file denial, environment and inherited-handle checks
remain mandatory. Separate children must fault with STATUS_ACCESS_VIOLATION
on writes to read-only and freed low allocations.

Test source is not evidence of a completed run. Consult the PR's exact-commit
Windows test results and retained engine JSON artifacts. ARM64 regressions may
exercise this same bounded API but do not qualify an ARM64 product release.

This does not compile or initialize Windows libart, execute Java/DEX, implement
JNI, full bionic TLS, signals or an Android Activity. Engine `doctor` continues
to report `art:false`, `jni:false` and `android_apk:false`.

Sources:
[pinned original MemMap](https://github.com/GrapheneOS/platform_art/blob/ed6c006bd06ae060bd9698fd2cb25c4865512ec3/libartbase/base/mem_map.cc),
[VirtualAlloc](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualalloc),
[VirtualQuery](https://learn.microsoft.com/en-us/windows/win32/api/memoryapi/nf-memoryapi-virtualquery).
