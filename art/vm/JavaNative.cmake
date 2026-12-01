# Original JNI support modules; no desktop JVM substitution.
set(NH "${AOSP_SOURCE}/libnativehelper")
set(LC "${EXTRA_SOURCE}/libcore")
set(ICU "${EXTRA_SOURCE}/external/icu")
add_library(nativehelper_original SHARED
 "${NH}/DlHelp.c"
 "${NH}/ExpandableString.c"
 "${NH}/JNIHelp.c"
 "${NH}/JniInvocation.c"
 "${NH}/JNIPlatformHelp.c"
 "${NH}/JniConstants.c"
 "${NH}/file_descriptor_jni.c"
)
set_target_properties(nativehelper_original PROPERTIES OUTPUT_NAME nativehelper)
strict(nativehelper_original)
target_compile_options(nativehelper_original PRIVATE -fvisibility=protected)
target_link_libraries(nativehelper_original PUBLIC foundation_log ${CMAKE_DL_LIBS})
add_library(nativehelper_compat_libc++_original STATIC
 "${NH}/ExpandableString.c"
 "${NH}/JNIHelp.c"
)
set_target_properties(nativehelper_compat_libc++_original PROPERTIES OUTPUT_NAME nativehelper_compat_libc++)
target_compile_options(nativehelper_compat_libc++_original PRIVATE -fvisibility=protected)
target_link_libraries(nativehelper_compat_libc++_original PUBLIC foundation_log ${CMAKE_DL_LIBS})
add_library(androidio_original SHARED
 "${LC}/luni/src/main/native/AsynchronousCloseMonitor.cpp"
)
set_target_properties(androidio_original PROPERTIES OUTPUT_NAME androidio)
strict(androidio_original)
add_library(javacore_original SHARED
 "${LC}/luni/src/main/native/ExecStrings.cpp"
 "${LC}/luni/src/main/native/IcuUtilities.cpp"
 "${LC}/luni/src/main/native/JniConstants.cpp"
 "${LC}/luni/src/main/native/JniException.cpp"
 "${LC}/luni/src/main/native/NetworkUtilities.cpp"
 "${LC}/luni/src/main/native/Register.cpp"
 "${LC}/luni/src/main/native/ZipUtilities.cpp"
 "${LC}/luni/src/main/native/android_system_OsConstants.cpp"
 "${LC}/luni/src/main/native/cbigint.cpp"
 "${LC}/luni/src/main/native/java_lang_StringToReal.cpp"
 "${LC}/luni/src/main/native/java_lang_invoke_MethodHandle.cpp"
 "${LC}/luni/src/main/native/java_lang_invoke_VarHandle.cpp"
 "${LC}/luni/src/main/native/libcore_math_NativeBN.cpp"
 "${LC}/luni/src/main/native/libcore_icu_ICU.cpp"
 "${LC}/luni/src/main/native/libcore_io_AsynchronousCloseMonitor.cpp"
 "${LC}/luni/src/main/native/libcore_io_Linux.cpp"
 "${LC}/luni/src/main/native/libcore_io_Memory.cpp"
 "${LC}/luni/src/main/native/libcore_util_NativeAllocationRegistry.cpp"
 "${LC}/luni/src/main/native/org_apache_harmony_xml_ExpatParser.cpp"
 "${LC}/luni/src/main/native/sun_misc_Unsafe.cpp"
 "${LC}/luni/src/main/native/valueOf.cpp"
)
set_target_properties(javacore_original PROPERTIES OUTPUT_NAME javacore)
strict(javacore_original)
add_library(openjdk_original SHARED
 "${LC}/ojluni/src/main/native/Inflater.c"
 "${LC}/ojluni/src/main/native/Deflater.c"
 "${LC}/ojluni/src/main/native/CRC32.c"
 "${LC}/ojluni/src/main/native/Adler32.c"
 "${LC}/ojluni/src/main/native/jni_util.c"
 "${LC}/ojluni/src/main/native/jni_util_md.c"
 "${LC}/ojluni/src/main/native/io_util.c"
 "${LC}/ojluni/src/main/native/canonicalize_md.c"
 "${LC}/ojluni/src/main/native/FileDescriptor_md.c"
 "${LC}/ojluni/src/main/native/DatagramChannelImpl.c"
 "${LC}/ojluni/src/main/native/DatagramDispatcher.c"
 "${LC}/ojluni/src/main/native/Console_md.c"
 "${LC}/ojluni/src/main/native/IOUtil.c"
 "${LC}/ojluni/src/main/native/PollArrayWrapper.c"
 "${LC}/ojluni/src/main/native/SocketChannelImpl.c"
 "${LC}/ojluni/src/main/native/FileChannelImpl.c"
 "${LC}/ojluni/src/main/native/FileDispatcherImpl.c"
 "${LC}/ojluni/src/main/native/FileInputStream.c"
 "${LC}/ojluni/src/main/native/FileSystemPreferences.c"
 "${LC}/ojluni/src/main/native/EPoll.c"
 "${LC}/ojluni/src/main/native/EPollPort.c"
 "${LC}/ojluni/src/main/native/UnixAsynchronousServerSocketChannelImpl.c"
 "${LC}/ojluni/src/main/native/UnixAsynchronousSocketChannelImpl.c"
 "${LC}/ojluni/src/main/native/io_util_md.c"
 "${LC}/ojluni/src/main/native/NativeThread.c"
 "${LC}/ojluni/src/main/native/FileKey.c"
 "${LC}/ojluni/src/main/native/UnixFileSystem_md.c"
 "${LC}/ojluni/src/main/native/ObjectStreamClass.c"
 "${LC}/ojluni/src/main/native/ObjectOutputStream.c"
 "${LC}/ojluni/src/main/native/ObjectInputStream.c"
 "${LC}/ojluni/src/main/native/LinuxNativeDispatcher.c"
 "${LC}/ojluni/src/main/native/LinuxWatchService.c"
 "${LC}/ojluni/src/main/native/UnixCopyFile.c"
 "${LC}/ojluni/src/main/native/UnixNativeDispatcher.c"
 "${LC}/ojluni/src/main/native/InetAddress.c"
 "${LC}/ojluni/src/main/native/net_util.c"
 "${LC}/ojluni/src/main/native/net_util_md.c"
 "${LC}/ojluni/src/main/native/Net.c"
 "${LC}/ojluni/src/main/native/MappedByteBuffer.c"
 "${LC}/ojluni/src/main/native/Inet6Address.c"
 "${LC}/ojluni/src/main/native/Inet4Address.c"
 "${LC}/ojluni/src/main/native/linux_close.cpp"
 "${LC}/ojluni/src/main/native/ServerSocketChannelImpl.c"
 "${LC}/ojluni/src/main/native/SocketInputStream.c"
 "${LC}/ojluni/src/main/native/SocketOutputStream.c"
 "${LC}/ojluni/src/main/native/Float.c"
 "${LC}/ojluni/src/main/native/Double.c"
 "${LC}/ojluni/src/main/native/StrictMath.c"
 "${LC}/ojluni/src/main/native/Math.c"
 "${LC}/ojluni/src/main/native/ProcessEnvironment_md.c"
 "${LC}/ojluni/src/main/native/System.c"
 "${LC}/ojluni/src/main/native/Runtime.c"
 "${LC}/ojluni/src/main/native/UNIXProcess_md.c"
 "${LC}/ojluni/src/main/native/Character.cpp"
 "${LC}/ojluni/src/main/native/socket_tagger_util.cpp"
 "${LC}/ojluni/src/main/native/OnLoad.cpp"
 "${LC}/ojluni/src/main/native/JniConstants.cpp"
 "${LC}/ojluni/src/main/native/UnixDomainSockets.c"
 "${LC}/ojluni/src/main/native/jdk_internal_misc_VM.cpp"
)
set_target_properties(openjdk_original PROPERTIES OUTPUT_NAME openjdk)
strict(openjdk_original)
target_link_libraries(androidio_original PRIVATE foundation_log)
add_library(openjdkjvm_original SHARED "${AOSP_SOURCE}/art/openjdkjvm/OpenjdkJvm.cc")
set_target_properties(openjdkjvm_original PROPERTIES OUTPUT_NAME openjdkjvm)
target_link_libraries(openjdkjvm_original PRIVATE art_vm foundation_artbase foundation_base)
strict(openjdkjvm_original)
set(OPENSSL_NO_ASM ON CACHE BOOL "Use original portable BoringSSL C implementations" FORCE)
add_subdirectory("${EXTRA_SOURCE}/external/boringssl" "${CMAKE_CURRENT_BINARY_DIR}/boringssl" EXCLUDE_FROM_ALL)
set_target_properties(crypto PROPERTIES CXX_STANDARD 17)
set(EXPAT_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(EXPAT_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(EXPAT_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(EXPAT_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(EXPAT_SHARED_LIBS OFF CACHE BOOL "" FORCE)
add_subdirectory("${EXTRA_SOURCE}/external/expat/expat" "${CMAKE_CURRENT_BINARY_DIR}/expat" EXCLUDE_FROM_ALL)
add_library(fdlibm_original STATIC
 "${EXTRA_SOURCE}/external/fdlibm/k_standard.c"
 "${EXTRA_SOURCE}/external/fdlibm/k_rem_pio2.c"
 "${EXTRA_SOURCE}/external/fdlibm/k_cos.c"
 "${EXTRA_SOURCE}/external/fdlibm/k_sin.c"
 "${EXTRA_SOURCE}/external/fdlibm/k_tan.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_acos.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_acosh.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_asin.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_atan2.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_atanh.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_cosh.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_exp.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_fmod.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_gamma.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_gamma_r.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_hypot.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_j0.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_j1.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_jn.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_lgamma.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_lgamma_r.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_log.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_log10.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_pow.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_rem_pio2.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_remainder.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_scalb.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_sinh.c"
 "${EXTRA_SOURCE}/external/fdlibm/e_sqrt.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_acos.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_acosh.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_asin.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_atan2.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_atanh.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_cosh.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_exp.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_fmod.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_gamma.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_gamma_r.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_hypot.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_j0.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_j1.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_jn.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_lgamma.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_lgamma_r.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_log.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_log10.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_pow.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_remainder.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_scalb.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_sinh.c"
 "${EXTRA_SOURCE}/external/fdlibm/w_sqrt.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_asinh.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_atan.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_cbrt.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_ceil.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_copysign.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_cos.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_erf.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_expm1.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_fabs.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_finite.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_floor.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_frexp.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_ilogb.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_isnan.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_ldexp.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_lib_version.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_log1p.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_logb.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_matherr.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_modf.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_nextafter.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_rint.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_scalbn.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_signgam.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_significand.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_sin.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_tan.c"
 "${EXTRA_SOURCE}/external/fdlibm/s_tanh.c"
)
target_compile_definitions(fdlibm_original PRIVATE _IEEE_LIBM __LITTLE_ENDIAN)
target_compile_options(fdlibm_original PRIVATE -fno-strict-aliasing)
target_include_directories(openjdk_original PRIVATE "${LC}/luni/src/main/native" "${LC}/ojluni/src/main/native"
 "${EXTRA_SOURCE}/external/fdlibm")
target_compile_definitions(openjdk_original PRIVATE _GNU_SOURCE _LARGEFILE64_SOURCE LINUX ANDROID)
target_compile_definitions(javacore_original PRIVATE U_USING_ICU_NAMESPACE=0 ANDROID)
target_include_directories(javacore_original PRIVATE "${LC}/luni/src/main/native")
target_link_libraries(javacore_original PRIVATE foundation_base foundation_log nativehelper_original
 androidio_original nativehelper_compat_libc++_original crypto expat ZLIB::ZLIB foundation_ziparchive icu_original)
target_link_libraries(openjdk_original PRIVATE foundation_base foundation_log nativehelper_original
 androidio_original nativehelper_compat_libc++_original crypto fdlibm_original ZLIB::ZLIB openjdkjvm_original icu_original)
include("${CMAKE_CURRENT_LIST_DIR}/Icu.cmake")
add_custom_target(java_native_closure DEPENDS javacore_original openjdk_original icu_jni_original)

target_include_directories(openjdkjvm_original PRIVATE "${LC}/ojluni/src/main/native")
# This DSO imports ART globals; LIBART_PROTECTED must expand to an import declaration.
target_compile_options(openjdkjvm_original PRIVATE -UBUILDING_LIBART)
