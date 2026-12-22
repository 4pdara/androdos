# AndroDosWebView2.dll, the native library of the AndroDos WebView provider
# (art/framework/WEBVIEW-HOST.md). Built with MSVC on Windows by
# scripts/webview-bridge-windows-build.py against the hash-checked
# Microsoft.Web.WebView2 SDK (art/framework/webview2-sdk.lock.json); its
# static loader is linked in (BSD-style licence, notice shipped beside the
# library), so no WebView2Loader.dll is staged. The WebView2 runtime itself is
# Microsoft's, already on Windows, never shipped.
cmake_minimum_required(VERSION 3.20)
project(androdos_webview2_bridge CXX)

if(NOT WEBVIEW2_SDK)
  message(FATAL_ERROR "WEBVIEW2_SDK (the extracted, hash-checked Microsoft.Web.WebView2 package) is required")
endif()

add_library(AndroDosWebView2 SHARED androdos_webview2.cpp)
target_compile_features(AndroDosWebView2 PRIVATE cxx_std_20)
target_compile_definitions(AndroDosWebView2 PRIVATE UNICODE _UNICODE NOMINMAX)
target_compile_options(AndroDosWebView2 PRIVATE /W4 /EHsc /utf-8 /guard:cf)
target_link_options(AndroDosWebView2 PRIVATE /guard:cf /DYNAMICBASE /NXCOMPAT /HIGHENTROPYVA)
target_include_directories(AndroDosWebView2 PRIVATE "${WEBVIEW2_SDK}/build/native/include" "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(AndroDosWebView2 PRIVATE
  "${WEBVIEW2_SDK}/build/native/x64/WebView2LoaderStatic.lib"
  user32 gdi32 ole32 oleaut32 shlwapi advapi32 version shell32)
set_property(TARGET AndroDosWebView2 PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
