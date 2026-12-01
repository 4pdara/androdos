cmake_minimum_required(VERSION 3.24)
project(AndroDosArtFoundation LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT IS_DIRECTORY "${AOSP_SOURCE}")
  message(FATAL_ERROR "Verified AOSP_SOURCE is required")
endif()
set(A "${AOSP_SOURCE}/art")
set(B "${AOSP_SOURCE}/system/libbase")
set(L "${AOSP_SOURCE}/system/logging/liblog")
set(Z "${AOSP_SOURCE}/system/libziparchive")
set(F "${AOSP_SOURCE}/external/fmtlib")
include_directories(
  "${A}" "${A}/libartbase" "${A}/runtime" "${A}/libdexfile"
  "${A}/libartpalette/include" "${AOSP_SOURCE}/libnativehelper/include_jni"
  "${B}/include" "${L}/include" "${F}/include"
  "${AOSP_SOURCE}/system/core/libcutils/include"
  "${AOSP_SOURCE}/system/core/libutils/include"
  "${AOSP_SOURCE}/system/core/libsystem/include"
  "${Z}/include" "${Z}/incfs_support/include"
  "${AOSP_SOURCE}/external/tinyxml2"
  "${GENERATED_FLAGS}/include"
)
add_compile_definitions(NDEBUG ART_BASE_ADDRESS=0x70000000 ART_DEFAULT_GC_TYPE_IS_CMC
  ART_USE_TLAB=1 ART_USE_GENERATIONAL_GC=1 ART_PAGE_SIZE_AGNOSTIC=1 ART_FRAME_SIZE_LIMIT=1744)
foreach(isa arm arm64 riscv64 x86 x86_64)
  add_compile_definitions(ART_STACK_OVERFLOW_GAP_${isa}=8192)
endforeach()
function(strict_library target)
  target_link_options(${target} PRIVATE "-Wl,--no-undefined" "-Wl,-z,relro" "-Wl,-z,now")
endfunction()
if(ANDROID)
  add_compile_definitions(ART_TARGET ART_TARGET_ANDROID)
  find_library(ANDROID_LOG log REQUIRED)
  find_library(ANDROID_DL dl REQUIRED)
  add_library(artpalette_original SHARED "${A}/libartpalette/apex/palette.cc")
  target_link_libraries(artpalette_original PRIVATE ${ANDROID_LOG} ${ANDROID_DL})
else()
  include("${CMAKE_CURRENT_BINARY_DIR}/source-lists.cmake")
  find_package(Threads REQUIRED)
  find_package(ZLIB REQUIRED)
  find_library(CAP_LIBRARY cap REQUIRED)
  find_path(CAP_INCLUDE sys/capability.h REQUIRED)
  find_path(GTEST_PROD_INCLUDE gtest/gtest_prod.h REQUIRED)
  include_directories("${CAP_INCLUDE}" "${GTEST_PROD_INCLUDE}")
  add_library(fmt_original STATIC "${F}/src/format.cc")
  target_compile_options(fmt_original PRIVATE -fno-exceptions -UNDEBUG)
  add_library(log_original SHARED ${LOG_SOURCES})
  set_target_properties(log_original PROPERTIES OUTPUT_NAME log)
  target_compile_definitions(log_original PRIVATE LIBLOG_LOG_TAG=1006 SNET_EVENT_LOG_TAG=1397638484 ANDROID_DEBUGGABLE=0)
  target_link_libraries(log_original PRIVATE Threads::Threads)
  strict_library(log_original)
  add_library(base_original SHARED ${BASE_SOURCES})
  set_target_properties(base_original PROPERTIES OUTPUT_NAME base)
  # posix_strerror_r.cpp undefines _GNU_SOURCE; keep the POSIX declaration visible.
  target_compile_definitions(base_original PRIVATE _POSIX_C_SOURCE=200809L)
  target_link_libraries(base_original PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,fmt_original>" log_original Threads::Threads)
  strict_library(base_original)
  add_library(ziparchive_original SHARED ${ZIP_SOURCES})
  set_target_properties(ziparchive_original PROPERTIES OUTPUT_NAME ziparchive)
  target_compile_definitions(ziparchive_original PRIVATE ZLIB_CONST _FILE_OFFSET_BITS=64 INCFS_SUPPORT_DISABLED=1)
  target_link_libraries(ziparchive_original PRIVATE base_original log_original ZLIB::ZLIB)
  strict_library(ziparchive_original)
  # Genuine APEX client: no palette_fake source. No smoke test calls its absent backend.
  add_library(artpalette_original SHARED "${A}/libartpalette/apex/palette.cc")
  target_link_libraries(artpalette_original PRIVATE log_original ${CMAKE_DL_LIBS})
  add_library(tinyxml2_original STATIC "${AOSP_SOURCE}/external/tinyxml2/tinyxml2.cpp")
  add_library(artbase_original SHARED ${ARTBASE_SOURCES}
    "${CMAKE_CURRENT_BINARY_DIR}/operator_out.cc" "${GENERATED_FLAGS}/com_android_art_flags.cc")
  set_target_properties(artbase_original PROPERTIES OUTPUT_NAME artbase)
  target_link_libraries(artbase_original PRIVATE base_original log_original ziparchive_original
    artpalette_original ZLIB::ZLIB ${CAP_LIBRARY} ${CMAKE_DL_LIBS} Threads::Threads
    "$<LINK_LIBRARY:WHOLE_ARCHIVE,tinyxml2_original>")
  strict_library(artbase_original)
  add_executable(art_foundation_smoke "${CMAKE_CURRENT_LIST_DIR}/foundation-smoke.cc")
  target_link_libraries(art_foundation_smoke PRIVATE artbase_original base_original ziparchive_original)
  strict_library(art_foundation_smoke)
endif()
set_target_properties(artpalette_original PROPERTIES OUTPUT_NAME artpalette)
target_link_options(artpalette_original PRIVATE "-Wl,--version-script=${A}/libartpalette/libartpalette.map")
strict_library(artpalette_original)
