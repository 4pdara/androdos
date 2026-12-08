#pragma once
// <dlfcn.h> for the media units. On Android the Codec2 platform component
// store (C2Store.cpp) and the extractor factory (MediaExtractorFactory.cpp)
// load one shared library per codec or extractor from the media APEXes and
// look up its entry point (CreateCodec2Factory, GETEXTRACTORDEF). Here those
// libraries are linked into one image: this dlopen resolves the library
// names of the linked components and extractors to a table of their entry
// points (media_modules.cpp), and fails as for a missing file for any other
// name, so a store lists exactly what is linked.
#define RTLD_LAZY 1
#define RTLD_NOW 2
#define RTLD_LOCAL 0
#define RTLD_GLOBAL 0x100
#define RTLD_NODELETE 0x1000
#ifdef __cplusplus
extern "C" {
#endif
void* androdos_media_dlopen(const char* name, int flags);
void* androdos_media_dlsym(void* handle, const char* symbol);
int androdos_media_dlclose(void* handle);
const char* androdos_media_dlerror(void);
#ifdef __cplusplus
}
#endif
#define dlopen androdos_media_dlopen
#define dlsym androdos_media_dlsym
#define dlclose androdos_media_dlclose
#define dlerror androdos_media_dlerror
