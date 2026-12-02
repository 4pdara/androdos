# RELR support for the Windows loader

2 December 2026. The independent ELF loader now decodes standard ELF64 RELR
relative relocations for x86-64 and AArch64. This removes one format blocker
for modern Android libraries. It does not connect ART, JNI, bionic or Activity
lifecycle to Windows, and does not change APK compatibility claims.

The implementation follows [ELF gABI 6.2](https://gabi.xinuos.com/elf/06-reloc.html#relative-relocation-table)
and the [dynamic-tag contract](https://gabi.xinuos.com/elf/08-dynamic.html).
Address entries, sparse/dense bitmaps, consecutive bitmap windows and empty
tables are supported. Implicit addends are read from the original PT_LOAD
bytes with zero fill for BSS, then expanded into the existing validated
RELATIVE representation. RELR is applied before RELA and before initializers.

All three tags are required, with 8-byte entries and a file-backed table.
Expanded relocations share the existing 65,536-entry limit with main RELA and
PLT. Writes must be in writable segments; duplicate and partially overlapping
targets are rejected across all formats. Addends retain the existing probe
policy requiring an address in a readable mapped segment. GNU_RELRO and W^X
protections remain in the existing image loader. DT_RELACOUNT now validates
only the main RELA table and requires actual RELATIVE entries.

Android's older DT_ANDROID_RELR aliases and APS2 remain unsupported. Static
TLS, broader symbol versions, dependency cycles, Linux syscall translation
and the ART platform port remain separate Windows blockers.

## Validation

Local Windows x64: MSVC 19.44, C++20, /W4 /WX /O2; the standalone RELR suite
passed 24,023 checks. Hand-encoded cases cover both guest architectures,
the high bitmap bit, repeated windows, even unaligned addresses, BSS and
partially file-backed addends, mixed RELA ordering, invalid/missing tags,
oversized expansion, overlaps and a deterministic damaged-input sweep.

CI additionally builds real Android-target ELF files with Clang/LLD
`--pack-dyn-relocs=relr`. Each guest dereferences all 130 pointer slots and
performs the existing private/host/peer file checks through the real engine.
The Windows matrix checks the AppContainer SID, denied host/peer reads,
handle/environment isolation, and cleanup. The Linux parser suite is built
with address and undefined-behavior sanitizers. NativeActivity APK regression
coverage is also enabled for pull requests that touch the engine.

These CI gates are defined in code; results should be read from the PR checks.
They are not represented here as completed executions.
