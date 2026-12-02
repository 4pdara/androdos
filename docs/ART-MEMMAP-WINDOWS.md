# Original ART MemMap in the Windows x64 engine

This component builds and executes the original AOSP MemMap class. It is a
Windows memory prerequisite; it does not initialize an ART VM, JNI, DEX/Java
execution or an Android Activity. The x64-first release gates remain in
[RELEASE-X64.md](RELEASE-X64.md).

## Source and platform contract

The builder verifies the existing source snapshot and the original MemMap
Git blob bdc3c3dc272484e18a4c5b54f9088770e599643a at ART commit
ed6c006bd06ae060bd9698fd2cb25c4865512ec3. Headers and the real StringPrintf
implementation come from the same locked AOSP inputs. The report preserves
original and compiled SHA-256 identities.

Three explicit adaptations are applied to a private compile copy: include the
provider declaration, route the original Protect operation to a Windows
implementation, and preserve the low_4gb request under Windows LLP64. The
original files are retained. The old AOSP Windows backend is retained as
comparison evidence but is not linked: it cannot map anonymous memory and its
TargetMUnmap returns success without releasing the view.

The MemMap algorithms, size rounding, alignment trimming, move ownership,
reservation transfer, registry and destruction are original ART code. Native
storage uses VirtualAlloc/VirtualProtect/VirtualFree and
CreateFileMapping/MapViewOfFileEx/UnmapViewOfFile. Low-address candidate queries
and exact reservations are bounded; there is no high-address fallback or
replacement of another allocation.

Clang compiles the original annotations and C++20 sources for native x64
Windows LLP64. The MinGW-w64 linker statically includes its C++/thread support;
no C++ object or CRT ownership crosses the MSVC engine boundary. Diagnostics
use the original Android logging declarations with an explicit Windows
provider: stderr for the standalone probe, OutputDebugString for the DLL, and
real process abort for FATAL. Linux /proc/self/maps diagnostics are translated
to actual VirtualQuery output, not fabricated Linux data.

## Implemented subset

- Anonymous memory, low-address allocations, zero initialization, real page
  permissions and instruction-cache synchronization; W+X is rejected.
- Partial anonymous release decommits pages; the native reservation is released
  when its last owned page is gone. A partially live reservation cannot be
  allocated by another caller.
- Untouched PROT_NONE reservations can transfer pages through the original
  MapAnonymous reservation API. Replacing live mappings is rejected, preserving
  their data and ownership rather than claiming Linux MAP_FIXED atomicity.
- Read-only and copy-on-write private file views, offsets aligned to Android's
  4 KiB pages despite Windows' 64 KiB granularity, partial-page file ends and
  64-bit file offsets. Mapping handles are closed after view creation.
- Partial file release revokes access until the final view release. Shared
  mappings, executable file views and general atomic replacement are rejected.
  Original Windows Sync and ReplaceWith limitations remain explicit.
- A maximum of 128 native regions and 256 MiB of logical mapped storage. This
  is a bounded bring-up configuration, not a production ART heap profile.

## Actual engine boundary

A real Android x64 ELF imports the finite experimental
androdos_art_memmap_test(operation) adapter. It accepts only a fixed integer
operation, not guest pointers, file paths, handles or symbol names. The engine
stages its trusted adjacent AndroDos.ArtMemMap.dll without write sharing and
with the existing per-AppContainer SID ACL. Only the restricted child loads
that native provider, using full-path DLL loading with restricted dependencies.
A missing adjacent package cannot fall back to a provider in CWD/PATH.

The DLL runs the actual MemMap operations and returns a fixed 96-byte C
statistics record. The original class is not reconstructed in MSVC. The main
ELF probe ABI remains 7; the jointly rebuilt internal child report grows from
752 to 848 bytes including the native memory record.

## Acceptance

The standalone Windows probe exercises original mapping, Protect, SetSize,
FillWithZero, a real 64 MiB heap, RW-to-RX code publication/execution,
reservation ownership, move, alignment, quota and foreign-memory rejection, four concurrent workers with 256 allocation/protection rounds, and
complete release. File tests verify a private write leaves the original bytes
unchanged, 200 repeated file views leak no OS handles, and a sparse file's byte
above a 4 GiB offset is read correctly.

The integrated engine runs the original memory checks inside its actual
AppContainer. Native host statistics, token/SID verification, host/peer-file
denial, inherited-handle/environment filtering and final resource cleanup are
mandatory. Separate restricted children must terminate with exact
STATUS_ACCESS_VIOLATION on read-only and freed-memory writes. The standalone
original CHECK fatal path and missing-adjacent-provider rejection are also
required.

Implementation and test definitions are not completed-run evidence. See the
exact-commit checks and retained JSON for completed validation. Windows
Server 2022 and 2025 x64 are the bring-up hosts. This feature does not qualify
Windows ARM64 or an ordinary Java APK release.
