# WebView milestone 0 spike (art/framework/WEBVIEW-HOST.md). Built only by
# scripts/webview2-windows-spike.py; not part of the engine or its runtime.
cmake_minimum_required(VERSION 3.20)
project(androdos_webview2_spike CXX)

if(NOT WEBVIEW2_SDK)
  message(FATAL_ERROR "WEBVIEW2_SDK (the extracted, hash-checked Microsoft.Web.WebView2 package) is required")
endif()

add_executable(webview2_spike webview2_spike.cpp)
target_compile_features(webview2_spike PRIVATE cxx_std_20)
target_compile_definitions(webview2_spike PRIVATE UNICODE _UNICODE)
target_compile_options(webview2_spike PRIVATE /W4 /EHsc /utf-8)
target_include_directories(webview2_spike PRIVATE "${WEBVIEW2_SDK}/build/native/include")
# The SDK's static loader: no WebView2Loader.dll to stage or ACL.
target_link_libraries(webview2_spike PRIVATE
  "${WEBVIEW2_SDK}/build/native/x64/WebView2LoaderStatic.lib"
  user32 ole32 oleaut32 shlwapi windowscodecs advapi32 userenv dcomp version shell32)
set_property(TARGET webview2_spike PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
