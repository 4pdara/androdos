# Windows ART runtime compilation audit

2 December 2026. This diagnostic audit attempted all 237 original files in the
Linux reference runtime profile with the Windows x64 compiler. It compiled
175 files and failed on 62. It did not link or create a VM or execute Java.
The seven Windows/foundation support units are outside those counts.

The audit used the private source tree from the selected build at
`88d4ec43c910be5c6a8a5ac0bf9495920c39e7e4`, plus an isolated copy of its Windows
platform headers. Later exception-stack reserve and ART stack-view changes
are qualified separately by the selected Windows workflow. Source snapshots,
platform patches, the ELF metadata header and assembly layouts are verified or
hashed by the normal builder. This audit retained per-file hashes and compiler
logs locally in `artifacts/windows-vm-thread-audit`; those logs are not a release.

The reference profile includes Linux-only platform files such as
`runtime_linux.cc` and `thread_linux.cc`. These need Windows replacements in a
proper Windows link manifest. The failure count is not a count of required
features, and successful compilation does not prove a file is link-ready.

Use `scripts/art-vm-windows-build.py` without `--sources` and with a fresh output
directory to reproduce a full diagnostic pass against the current port. It
returns failure when any file fails, retains the individual logs and counts
its native support objects separately in the source records. See
[the Windows build instructions](../art/windows/vm/README.md).

Important remaining closure includes native memory operations and allocators,
Windows library loading/JNI resolution, class-linker portability, runtime and
crash diagnostics, original compression/CPU-feature dependencies, and ART
assembly directives, TLS access and calling conventions. Full Java/VM, native
registration, managed exceptions, thread attach/detach and GC execution still
need acceptance inside the engine AppContainer.

| Original source | First compiler error |
| --- | --- |
| `base/gc_visited_arena_pool.cc` | 'sys/mman.h' file not found |
| `base/mem_map_arena_pool.cc` | 'sys/mman.h' file not found |
| `class_linker.cc` | unknown type name 'nullptr_t' |
| `class_loader_context.cc` | no member named 'Realpath' in namespace 'android::base' |
| `compat_framework.cc` | use of undeclared identifier 'getuid'; did you mean 'getpid'? |
| `debugger.cc` | 'sys/uio.h' file not found |
| `exec_utils.cc` | 'poll.h' file not found |
| `gc/accounting/bitmap.cc` | 'sys/mman.h' file not found |
| `gc/accounting/card_table.cc` | 'sys/mman.h' file not found |
| `gc/allocator/rosalloc.cc` | use of undeclared identifier 'MADV_DONTNEED' |
| `gc/collector/garbage_collector.cc` | 'sys/mman.h' file not found |
| `gc/collector/mark_compact.cc` | 'linux/falloc.h' file not found |
| `gc/space/bump_pointer_space.cc` | use of undeclared identifier 'MADV_DONTNEED' |
| `gc/space/dlmalloc_space.cc` | 'sys/mman.h' file not found |
| `gc/space/image_space.cc` | 'sys/statvfs.h' file not found |
| `gc/space/large_object_space.cc` | 'sys/mman.h' file not found |
| `gc/space/malloc_space.cc` | use of undeclared identifier 'mprotect' |
| `gc/space/region_space.cc` | unknown type name 'uint' |
| `gc/space/rosalloc_space.cc` | use of undeclared identifier 'mprotect' |
| `gc/verification.cc` | no member named 'Pipe' in namespace 'android::base' |
| `hidden_api.cc` | static assertion failed due to requirement '32767 >= 65535': RAND_MAX too small |
| `hprof/hprof.cc` | 'sys/uio.h' file not found |
| `indirect_reference_table.cc` | use of undeclared identifier 'MADV_DONTNEED' |
| `jit/jit.cc` | 'dlfcn.h' file not found |
| `jit/jit_memory_region.cc` | use of undeclared identifier 'MAP_ANON' |
| `jit/profile_saver.cc` | 'sys/resource.h' file not found |
| `jni/check_jni.cc` | 'sys/mman.h' file not found |
| `jni/java_vm_ext.cc` | 'dlfcn.h' file not found |
| `jni/local_reference_table.cc` | use of undeclared identifier 'MADV_DONTNEED' |
| `native/dalvik_system_DexFile.cc` | use of undeclared identifier 'getuid'; did you mean 'getpid'? |
| `native/dalvik_system_ZygoteHooks.cc` | 'sys/resource.h' file not found |
| `native/jdk_internal_misc_Unsafe.cc` | use of undeclared identifier '_SC_PAGESIZE' |
| `native/org_apache_harmony_dalvik_ddmc_DdmVmInternal.cc` | 'endian.h' file not found |
| `native/sun_misc_Unsafe.cc` | use of undeclared identifier '_SC_PAGESIZE' |
| `native_bridge_art_interface.cc` | unknown type name 'siginfo_t' |
| `native_stack_dump.cc` | "Unsupported architecture for native stack dumps." |
| `oat/elf_file.cc` | 'sys/mman.h' file not found |
| `oat/image.cc` | 'lz4.h' file not found |
| `oat/oat.cc` | no matching function for call to 'operator delete' |
| `oat/oat_file.cc` | 'dlfcn.h' file not found |
| `oat/oat_file_assistant.cc` | no member named 'streamed' in namespace 'fmt' |
| `oat/oat_file_manager.cc` | no member named 'd_type' in 'dirent' |
| `oat/oat_quick_method_header.cc` | 'link.h' file not found |
| `parsed_options.cc` | use of undeclared identifier '_SC_NPROCESSORS_CONF' |
| `plugin.cc` | 'dlfcn.h' file not found |
| `runtime.cc` | 'sys/utsname.h' file not found |
| `runtime_common.cc` | 'sys/utsname.h' file not found |
| `runtime_image.cc` | 'lz4.h' file not found |
| `signal_catcher.cc` | unknown type name 'sigset64_t'; did you mean '_sigset_t'? |
| `thread_pool.cc` | 'sys/mman.h' file not found |
| `ti/agent.cc` | use of undeclared identifier 'dlsym' |
| `trace.cc` | 'sys/uio.h' file not found |
| `vdex_file.cc` | 'sys/mman.h' file not found |
| `arch/arm/instruction_set_features_arm.cc` | 'cpu_features_macros.h' file not found |
| `arch/arm64/instruction_set_features_arm64.cc` | 'cpu_features_macros.h' file not found |
| `arch/x86/instruction_set_features_x86.cc` | 'cpu_features_macros.h' file not found |
| `arch/x86_64/memcmp16_x86_64.S` | expected absolute expression |
| `arch/x86_64/native_entrypoints_x86_64.S` | expected absolute expression |
| `arch/x86_64/jni_entrypoints_x86_64.S` | expected absolute expression |
| `arch/x86_64/quick_entrypoints_x86_64.S` | expected absolute expression |
| `runtime_linux.cc` | 'sys/utsname.h' file not found |
| `thread_linux.cc` | unknown type name 'stack_t' |
