cmake_minimum_required(VERSION 3.26)
project(AndroDosArtRuntime LANGUAGES C CXX ASM)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
include("${CMAKE_CURRENT_BINARY_DIR}/source-lists.cmake")
include_directories(${RUNTIME_INCLUDES} "${CMAKE_CURRENT_BINARY_DIR}/generated")
include_directories("${AOSP_SOURCE}/art/compiler/export")
add_compile_definitions(NDEBUG BUILDING_LIBART ART_BASE_ADDRESS=0x70000000
  ART_BASE_ADDRESS_MIN_DELTA=-0x1000000 ART_BASE_ADDRESS_MAX_DELTA=0x1000000
  ART_DEFAULT_GC_TYPE_IS_CMC ART_USE_TLAB=1 ART_USE_GENERATIONAL_GC=1
  USE_D8_DESUGAR=1 ART_CLANG_PATH="tools/sysroot/usr/lib/llvm-19"
  ART_PAGE_SIZE_AGNOSTIC=1 ART_FRAME_SIZE_LIMIT=1744)
foreach(isa arm arm64 riscv64 x86 x86_64)
  add_compile_definitions(ART_STACK_OVERFLOW_GAP_${isa}=8192)
endforeach()
add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fvisibility=protected> $<$<COMPILE_LANGUAGE:CXX>:-fno-omit-frame-pointer> $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions> $<$<COMPILE_LANGUAGE:CXX>:-fno-rtti>)
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(GEN "${CMAKE_CURRENT_BINARY_DIR}/generated")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
add_custom_command(OUTPUT "${GEN}/asm_defines.h"
  COMMAND ${CMAKE_CXX_COMPILER} -std=c++20 -stdlib=libc++ -S -DNDEBUG -DBUILDING_LIBART
    -DUSE_D8_DESUGAR=1 -DART_BASE_ADDRESS=0x70000000 -DART_DEFAULT_GC_TYPE_IS_CMC -DART_USE_TLAB=1
    -DART_USE_GENERATIONAL_GC=1 -DART_PAGE_SIZE_AGNOSTIC=1 -DART_FRAME_SIZE_LIMIT=1744
    -DART_STACK_OVERFLOW_GAP_arm=8192 -DART_STACK_OVERFLOW_GAP_arm64=8192
    -DART_STACK_OVERFLOW_GAP_riscv64=8192 -DART_STACK_OVERFLOW_GAP_x86=8192
    -DART_STACK_OVERFLOW_GAP_x86_64=8192
    "$<$<BOOL:${RUNTIME_INCLUDES}>:-I$<JOIN:${RUNTIME_INCLUDES},;-I>>"
    "${AOSP_SOURCE}/art/tools/cpp-define-generator/asm_defines.cc" -o "${GEN}/asm_defines.s"
  COMMAND ${Python3_EXECUTABLE} "${CMAKE_CURRENT_LIST_DIR}/generate-output.py"
    "${GEN}/asm_defines.h" "${AOSP_SOURCE}/art/tools/cpp-define-generator/make_header.py" "${GEN}/asm_defines.s"
  COMMAND_EXPAND_LISTS VERBATIM)
file(GLOB MTERP_TEMPLATES CONFIGURE_DEPENDS "${AOSP_SOURCE}/art/runtime/interpreter/mterp/x86_64ng/*.S")
add_custom_command(OUTPUT "${GEN}/mterp_x86_64ng.S"
  COMMAND ${Python3_EXECUTABLE} "${AOSP_SOURCE}/art/runtime/interpreter/mterp/gen_mterp.py"
    "${GEN}/mterp_x86_64ng.S" ${MTERP_TEMPLATES}
  VERBATIM)
add_custom_target(runtime_generators DEPENDS "${GEN}/asm_defines.h" "${GEN}/mterp_x86_64ng.S")
add_library(art_runtime_objects OBJECT ${RUNTIME_SOURCES} "${GEN}/mterp_x86_64ng.S")
add_dependencies(art_runtime_objects runtime_generators)
include("${CMAKE_CURRENT_LIST_DIR}/Dependencies.cmake")
