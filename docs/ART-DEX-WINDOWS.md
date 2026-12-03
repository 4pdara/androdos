# Original ART DEX libraries on Windows x64

**Current result (3 December 2026):** the complete signed-APK Java/AppContainer
gate passed on Windows 2022 and 2025 in
[47115983654](https://github.com/4pdara/androdos/actions/runs/47115983654).
See [actual Java qualification](ART-JAVA-WINDOWS-VALIDATION.md). The startup and
shutdown failures below are archived checkpoints; DEX-only reports still do not
prove Java execution.

This stage cross-builds the pinned AOSP `libdexfile`, `libziparchive`, `libartbase`,
`libbase` and `liblog` production sources as native Windows x64 code. It loads
and verifies DEX, reads real APK/JAR archives, enumerates classes/methods, and
inspects the official D8 fixture's constant-return instructions. It does not
create an ART VM or execute Java bytecode. Returning the diagnostic value 42
from the guest fixture reports successful checks; it is not a Java result.

Qualification status on 2 December 2026: Windows standalone DEX and actual
AppContainer acceptance passed on Windows Server 2022 and 2025 x64 after fixing
the embedded test's case-sensitive header-size diagnostic expectation. Each
host passed 17 standalone cases and 59 engine cases. PR #6 was merged in
`94b11c88c93353f05909c5683b99a11583e75cb6`. The later ART core compilation and
native thread-service checks from PR #8 also passed alongside these suites.
PR #9 added native fault delivery, TLS and memory barriers. PR #10 compiled
the original thread implementation and added native parking, priority and
exception-stack services. Its Windows 2022/2025 qualification passed those
native probes and the same DEX/AppContainer suites. Full Windows ART VM and
Java execution remain open. [Current qualification evidence](https://github.com/4pdara/androdos/actions/runs/46983004161).

The original source revision is ART
`ed6c006bd06ae060bd9698fd2cb25c4865512ec3`. `art/source-inputs.lock.json`
pins every source archive. The builder verifies every source-manifest member
before copying the snapshot into a private build directory. Its report records
original/compiled hashes and exact edits for every adaptation:

- The same three original MemMap adaptations as the existing Windows provider:
  native `Protect`, the platform declaration, and preserving low addresses on
  Windows LLP64. The existing native backend owns real anonymous/file mappings.
- Explicit `PointerSize` conversion in `MemoryRegion` (also used by the Linux port).
- Include `<limits>` explicitly in `time_utils.cc`.
- Make the three libbase property comparison overloads `const` for libstdc++.
- Route Windows `FdFile::Open` through original libbase UTF-8 file opening and
  add `O_BINARY`; Windows text translation must not change binary DEX/ZIP bytes.

All seventeen common original DEX translation units and five ZIP units are
compiled. Windows-excluded sources remain excluded per their Android.bp files.
The original enum generator and pinned aconfig generator produce generated code.
Flags use read-only defaults in production generator mode; no Android release
flag values are supplied, so this is not an Android production configuration.
`STATIC_LIB` is the original Windows static DEX build option: DEX scoped tracing
is disabled. There is no fake Palette backend. Original libbase/liblog logging
uses its public logger hook to send diagnostics to `OutputDebugStringA`, keeping
the engine's binary child report intact.

The native provider keeps C++/MinGW runtime objects inside its DLL. Three fixed C
diagnostic functions are exported; `AdrDexStats` is 112 bytes. There are no guest
pointer, pathname, handle or arbitrary method execution parameters. Its only
accepted operation is a one-shot test of build-time, hash-verified official-tool
fixtures. The diagnostic interface is not a general APK launch interface.

The engine snapshots only its trusted adjacent `AndroDos.ArtDex.dll`, stages it
read-only for the selected AppContainer SID and loads it only in the isolated
child. There is no CWD/PATH DLL fallback. The Android ELF test reaches this DLL
through the existing finite SysV-to-Windows bridge. Parent token inspection,
host/peer denial, environment/handle isolation and cleanup remain mandatory.

The Windows workflow runs on Windows Server 2022 and 2025 x64. Acceptance covers:

- Genuine D8 DEX, official-tool signed APK, compressed/stored multidex JAR.
- Raw DEX using real native file-backed original MemMap storage.
- Raw DEX and APK file paths containing Hebrew and spaces (wide CLI → original
  libbase UTF-8 conversion → original Windows file APIs).
- Truncation, magic, checksum, endian, header/file size, map offset and corrupt
  ZIP-contained DEX controls. Repaired hashes ensure structural controls reach
  the intended verifier layer.
- A different structurally valid method is distinguished from the expected
  fixture program. Inspecting its instructions is never reported as execution.
- Embedded tests in AppContainer: three positive cases, nine negative cases,
  64 repeated APK loads and zero live native mappings after each repeat.
- The official APK signature is verified by `apksigner` when creating fixtures.
  `libdexfile` does not authenticate APK signatures; no runtime signature
  authentication claim is made.

Build on Linux with Clang and a Windows x64 MinGW sysroot:

```sh
python3 scripts/art-memmap-fetch.py --output artifacts/windows-art-snapshot
python3 scripts/art-generate-flags.py --snapshot artifacts/windows-art-snapshot --mode production
python3 scripts/art-dex-fixtures.py --output artifacts/windows-dex-fixtures
python3 scripts/art-dex-windows-build.py --snapshot artifacts/windows-art-snapshot --fixtures artifacts/windows-dex-fixtures --output artifacts/windows-dex
```

The builder accepts `--cxx`, `--sysroot` and `--gtest-header` for an isolated
toolchain. Run `scripts/art-dex-windows-tests.py` on actual Windows; a successful
cross-build alone is not Windows runtime proof. Full Windows ART VM, Java/JNI,
thread/stack/GC support, Android framework services, generic application launch,
Google services and distribution qualification remain separate release gates.

Manual CI entry point: run the existing **Independent native engine** workflow
with **Run workflow → codex/art-dex-windows**. Its `workflow_dispatch` path also
calls this stage's reusable original-DEX workflow, so the new workflow need not
be merged into main just to obtain its first Windows qualification.

## Next Windows VM boundary

A local Clang 19 Windows syntax preflight of the pinned original `thread.cc`,
`base/mutex.cc`, `runtime.cc`, `jni/jni_internal.cc`, `gc/heap.cc`,
`interpreter/interpreter.cc` and `fault_handler.cc` still fails. Initial
diagnostics include the missing `uint` alias, `posix_memalign`, and POSIX
`siginfo_t`. A concrete ABI problem is `mirror::Class::clinit_thread_id_`:
MinGW x64 defines `pid_t` as 64 bits, while the original managed Class layout
requires exactly 32 bits and its static assertion correctly rejects the build.
Do not bypass that assertion or redefine Windows as LP64. The Windows thread-ID
representation must preserve the managed layout, and the allocation/fault
contracts need real native implementations. This is an initial diagnostic,
not a complete VM port/dependency audit or a successful Windows runtime build.


### Complete Windows interpreter link work (in progress)

The Windows profile in `art/windows/vm/source-profile.json` selects 230 original
ART runtime units plus native Windows services. It excludes Linux userfaultfd GC,
zygote, POSIX signal control, subprocess execution and nterp. The profile uses the
original non-generational semispace collector, explicit managed checks and the
original switch interpreter. Compilation and DLL loading do not establish VM
startup or Java execution.

`scripts/art-vm-windows-link.py` links the verified runtime objects with original
native loader, profile, CPU features, LZMA and LZ4 dependencies. It retains the
three original JNI invocation exports. The GNU CRT Palette provider is isolated
beside this VM; it must not overwrite the existing MSVC engine provider.

Manual `art-dex-windows.yml` runs build this complete profile and execute
`art-vm-load-probe.exe` on Windows 2022 and 2025. The load probe checks the real
ART DLL, no-VM state, and native PE TLS isolation on eight threads created before
DLL loading. Its results deliberately retain `art_vm_created=false` and
`java_executed=false`. These are prerequisites for the pending signed APK / Java
AppContainer acceptance test, not substitutes for it.

### Windows Java bootstrap acceptance work (not yet qualified)

PR #12's full ART DLL load passed on Windows 2022 and 2025 in run
[47084499906](https://github.com/4pdara/androdos/actions/runs/47084499906).
It was merged as `9c2e8f244a688550a32080fc316f52cedc5500f4`. The
load test still correctly reports no created VM and no Java execution.

The next manual workflow additionally builds the seven original boot jars and
593 original/native Java support units, then runs `art-java-test` in the
engine's own AppContainer worker. It checks the exact SHA256 of the APK already
signed and verified by official Android tools. This is a trusted test fixture
path, not a general APK signature verifier or an application launcher.

The first hosted libcore profile retains genuine ICU, native memory, reflection,
method handles, math and runtime implementation sources. Unavailable JNI
registrations stay absent so calls fail explicitly. It does not implement a
POSIX/Android UID model, arbitrary file descriptors, networking, Bignum/Expat
bindings or general application compatibility. UID queries return an unsupported
sentinel and passwd lookup raises ENOTSUP; System retains its original `unknown`
user fallback. Standard descriptor bindings admit only the inherited NUL/pipes.
Paths use the current Windows volume and forward slashes; Windows version and
environment values come from actual Windows APIs. Boot jars contain implementation
DEX, not runtime API stubs. Google services and Android framework UI remain absent.

Only a successful `scripts/art-vm-windows-tests.py` result on actual Windows can
qualify VM creation and Java execution. Cross-compilation, linking, DLL loading,
and Linux execution remain separate evidence.

### Latest Windows startup evidence (3 December 2026)

The allocator regression was reproduced and corrected with original dlmalloc
inside its owned low-4-GiB arena. Windows 2022/2025 accepted 65 allocations,
10 arena growths and one trim; the unmodified allocator control escaped the
arena and was rejected. The D8 boot jars also require ART's existing
`USE_D8_DESUGAR` layout selection: the original String class-layout checks now
pass. Neither change removes a layout or containment check.

[Run 47103495731](https://github.com/4pdara/androdos/actions/runs/47103495731)
subsequently initialized real ICU data inside AppContainer and reached original
Java boot-class initialization, then failed on the missing
`android.system.OsConstants.initConstants` registration. It did **not** execute
the APK's test methods or complete VM creation. The next implementation provides
Windows processor/page-size and read-only filesystem services, with all 568
original hosted-profile OS constants. Its runtime qualification remains pending.
See `art/windows/java/README.md` for the compatibility scope.

### Actual APK Java execution reached; shutdown qualification pending

[47114218611](https://github.com/4pdara/androdos/actions/runs/47114218611),
source `34efaaa5257c0523e84465c9be5eb31712dfa88a`, created the original ART VM
inside the independent engine's AppContainer on **both Windows 2022 and 2025**.
The APK's `Bootstrap.answer()` and four dynamic `add()` cases passed, followed
by the Java array hash, NumberFormatException and frozen JNI abstract-allocation
regressions. It allocated 32 MiB of Java arrays and completed real semispace
collections. Java's own PrintStream reached the inherited stderr diagnostic pipe.

The complete acceptance test still **failed**: `DestroyJavaVM` reached a
winpthreads key destructor with a null argument and original ART dereferenced it
at DLL RVA `0x502643` in `Thread::ThreadExitCallback`. Both hosts reproduced the
same fault. Commit `5bab1d0cd6948b02674540521cb9d34cf54beaf0` handles that Windows
null-callback case only after checking that the native PE TLS attachment is
already cleared. Nonnull missing-detach checks remain in place. It also adds
real cleared/retained pthread-key exit cases to the Windows thread probe.
Full qualification is running in
[47115983654](https://github.com/4pdara/androdos/actions/runs/47115983654).
Do not declare the complete gate passed or merge until its actual result is known.

Windows metadata queries now use an admitted file handle instead of the
volume-wide API denied by AppContainer. Canonical paths use NT and volume-relative
handle queries with a volume identity check; DOS mount-manager queries are also
denied in this container. The Windows run checked all 568 original hosted OS
constants, actual processor count, exact file size against Win32, read/write
access, empty/missing paths, canonicalization and inherited Java stderr.
