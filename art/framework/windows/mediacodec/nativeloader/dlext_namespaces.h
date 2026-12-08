#pragma once
// libnativeloader's view of bionic linker namespaces. The media APEX's
// exported namespace ("com_android_media") exists here as the media module
// table of this image (media_modules.cpp).
#include <android/dlext.h>
#ifdef __cplusplus
extern "C" {
#endif
struct android_namespace_t* androdos_media_get_exported_namespace(const char* name);
#ifdef __cplusplus
}
#endif
#define android_get_exported_namespace androdos_media_get_exported_namespace
