# Production dependency modules for the interpreter-only Linux reference runtime.
set(A "${AOSP_SOURCE}/art")
set(U "${EXTRA_SOURCE}/system/unwinding/libunwindstack")
set(CPU "${EXTRA_SOURCE}/external/cpu_features")
include_directories("${EXTRA_SOURCE}/system/libprocinfo/include"
  "${EXTRA_SOURCE}/external/rustc-demangle-capi/include" "${U}/include" "${CPU}/include")
find_package(Threads REQUIRED)
find_package(ZLIB REQUIRED)

find_library(ZSTD_LIBRARY zstd REQUIRED)
find_library(LZ4_LIBRARY lz4 REQUIRED)
foreach(name artbase base log ziparchive artpalette dexfile profile)
  add_library(foundation_${name} SHARED IMPORTED)
  set_target_properties(foundation_${name} PROPERTIES IMPORTED_LOCATION "${FOUNDATION_BUILD}/lib${name}.so")
endforeach()
function(strict target)
  target_link_options(${target} PRIVATE -Wl,--no-undefined -Wl,-z,relro -Wl,-z,now -Wl,-z,noexecstack)
endfunction()
add_library(nativebridge_original SHARED "${A}/libnativebridge/native_bridge.cc")
set_target_properties(nativebridge_original PROPERTIES OUTPUT_NAME nativebridge)
target_link_libraries(nativebridge_original PRIVATE foundation_base foundation_log ${CMAKE_DL_LIBS})
strict(nativebridge_original)
add_library(nativeloader_original SHARED "${A}/libnativeloader/native_loader.cpp")
set_target_properties(nativeloader_original PROPERTIES OUTPUT_NAME nativeloader)
target_link_libraries(nativeloader_original PRIVATE nativebridge_original foundation_base foundation_log ${CMAKE_DL_LIBS})
strict(nativeloader_original)
add_library(sigchain_original SHARED "${A}/sigchainlib/sigchain.cc")
set_target_properties(sigchain_original PROPERTIES OUTPUT_NAME sigchain)
target_link_libraries(sigchain_original PRIVATE foundation_log ${CMAKE_DL_LIBS})
strict(sigchain_original)
add_library(cpu_features_original STATIC "${CPU}/src/filesystem.c" "${CPU}/src/stack_line_reader.c"
  "${CPU}/src/string_view.c" "${CPU}/src/impl_x86_linux_or_android.c")
target_compile_definitions(cpu_features_original PRIVATE STACK_LINE_READER_BUFFER_SIZE=1024)
add_library(procinfo_original STATIC "${EXTRA_SOURCE}/system/libprocinfo/process.cpp")
target_link_libraries(procinfo_original PUBLIC foundation_base)
add_library(dexfile_support_original STATIC "${A}/libdexfile/external/dex_file_supp.cc")
target_link_libraries(dexfile_support_original PUBLIC foundation_log ${CMAKE_DL_LIBS})
set(UNWIND_NAMES AndroidUnwinder.cpp ArmExidx.cpp Demangle.cpp DexFiles.cpp DwarfCfa.cpp
  DwarfEhFrameWithHdr.cpp DwarfMemory.cpp DwarfOp.cpp DwarfSection.cpp Elf.cpp ElfInterface.cpp
  ElfInterfaceArm.cpp Global.cpp JitDebug.cpp MapInfo.cpp Maps.cpp Memory.cpp MemoryMte.cpp MemoryXz.cpp
  Regs.cpp RegsArm.cpp RegsArm64.cpp RegsX86.cpp RegsX86_64.cpp RegsRiscv64.cpp Symbols.cpp ThreadEntry.cpp
  ThreadUnwinder.cpp Unwinder.cpp DexFile.cpp LogAndroid.cpp AsmGetRegsX86_64.S)
list(TRANSFORM UNWIND_NAMES PREPEND "${U}/")
add_library(lzma_original STATIC
  "${EXTRA_SOURCE}/external/lzma/C/7zAlloc.c"
  "${EXTRA_SOURCE}/external/lzma/C/7zArcIn.c"
  "${EXTRA_SOURCE}/external/lzma/C/7zBuf2.c"
  "${EXTRA_SOURCE}/external/lzma/C/7zBuf.c"
  "${EXTRA_SOURCE}/external/lzma/C/7zCrc.c"
  "${EXTRA_SOURCE}/external/lzma/C/7zCrcOpt.c"
  "${EXTRA_SOURCE}/external/lzma/C/7zDec.c"
  "${EXTRA_SOURCE}/external/lzma/C/7zFile.c"
  "${EXTRA_SOURCE}/external/lzma/C/7zStream.c"
  "${EXTRA_SOURCE}/external/lzma/C/Aes.c"
  "${EXTRA_SOURCE}/external/lzma/C/AesOpt.c"
  "${EXTRA_SOURCE}/external/lzma/C/Alloc.c"
  "${EXTRA_SOURCE}/external/lzma/C/Bcj2.c"
  "${EXTRA_SOURCE}/external/lzma/C/Bra86.c"
  "${EXTRA_SOURCE}/external/lzma/C/Bra.c"
  "${EXTRA_SOURCE}/external/lzma/C/BraIA64.c"
  "${EXTRA_SOURCE}/external/lzma/C/CpuArch.c"
  "${EXTRA_SOURCE}/external/lzma/C/Delta.c"
  "${EXTRA_SOURCE}/external/lzma/C/LzFind.c"
  "${EXTRA_SOURCE}/external/lzma/C/Lzma2Dec.c"
  "${EXTRA_SOURCE}/external/lzma/C/Lzma2Enc.c"
  "${EXTRA_SOURCE}/external/lzma/C/Lzma86Dec.c"
  "${EXTRA_SOURCE}/external/lzma/C/Lzma86Enc.c"
  "${EXTRA_SOURCE}/external/lzma/C/LzmaDec.c"
  "${EXTRA_SOURCE}/external/lzma/C/LzmaEnc.c"
  "${EXTRA_SOURCE}/external/lzma/C/LzmaLib.c"
  "${EXTRA_SOURCE}/external/lzma/C/Ppmd7.c"
  "${EXTRA_SOURCE}/external/lzma/C/Ppmd7Dec.c"
  "${EXTRA_SOURCE}/external/lzma/C/Ppmd7Enc.c"
  "${EXTRA_SOURCE}/external/lzma/C/Sha256.c"
  "${EXTRA_SOURCE}/external/lzma/C/Sha256Opt.c"
  "${EXTRA_SOURCE}/external/lzma/C/Sort.c"
  "${EXTRA_SOURCE}/external/lzma/C/Xz.c"
  "${EXTRA_SOURCE}/external/lzma/C/XzCrc64.c"
  "${EXTRA_SOURCE}/external/lzma/C/XzCrc64Opt.c"
  "${EXTRA_SOURCE}/external/lzma/C/XzDec.c"
  "${EXTRA_SOURCE}/external/lzma/C/XzEnc.c"
  "${EXTRA_SOURCE}/external/lzma/C/XzIn.c"
)
target_compile_definitions(lzma_original PRIVATE Z7_ST)
target_include_directories(lzma_original PUBLIC "${EXTRA_SOURCE}/external/lzma/C")
set(LZMA_LIBRARY lzma_original)
add_library(unwindstack_original SHARED ${UNWIND_NAMES})
set_target_properties(unwindstack_original PROPERTIES OUTPUT_NAME unwindstack)
target_compile_definitions(unwindstack_original PRIVATE DEXFILE_SUPPORT)
target_compile_options(unwindstack_original PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-c++-static-destructors>)
target_include_directories(unwindstack_original PRIVATE "${EXTRA_SOURCE}/external/lzma/C")
target_link_libraries(unwindstack_original PRIVATE procinfo_original dexfile_support_original
  "${RUST_DEMANGLE_LIBRARY}" foundation_base foundation_log ${LZMA_LIBRARY} ${ZSTD_LIBRARY}
  ZLIB::ZLIB Threads::Threads ${CMAKE_DL_LIBS})
strict(unwindstack_original)
add_library(elffile_original STATIC "${A}/libelffile/elf/xz_utils.cc"
  "${A}/libelffile/stream/buffered_output_stream.cc" "${A}/libelffile/stream/file_output_stream.cc"
  "${A}/libelffile/stream/output_stream.cc" "${A}/libelffile/stream/vector_output_stream.cc")
target_include_directories(elffile_original PRIVATE "${EXTRA_SOURCE}/external/lzma/C")
target_link_libraries(elffile_original PUBLIC foundation_base foundation_artbase ${LZMA_LIBRARY})
add_library(odrstatslog_original STATIC "${A}/odrefresh/odr_statslog_host.cc")
target_link_libraries(odrstatslog_original PUBLIC foundation_artbase)
add_custom_target(runtime_dependencies DEPENDS nativebridge_original nativeloader_original
  sigchain_original cpu_features_original unwindstack_original elffile_original odrstatslog_original)

# Runtime-specific host backend; real scheduling syscalls, no fake success map.
add_library(palette_vm_host_backend SHARED "${CMAKE_CURRENT_LIST_DIR}/palette-host-vm.cc")
set_target_properties(palette_vm_host_backend PROPERTIES OUTPUT_NAME artpalette-system)
strict(palette_vm_host_backend)
add_executable(palette_vm_smoke "${CMAKE_CURRENT_LIST_DIR}/palette-vm-smoke.cc")
target_link_libraries(palette_vm_smoke PRIVATE foundation_artpalette)
add_dependencies(palette_vm_smoke palette_vm_host_backend)
strict(palette_vm_smoke)
