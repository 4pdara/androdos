// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The media modules of this image (art/framework/MEDIA-HOST.md, milestones 2 and 3).
// On Android the Codec2 component libraries (libcodec2_soft_*.so of the
// swcodec APEX) and the extractors (lib*extractor.so of the media APEX) are
// separate shared libraries that C2Store.cpp and MediaExtractorFactory.cpp
// load with dlopen. Here they are linked into one image, each with its entry
// points renamed at compile time (scripts/media-codec-build.py); this table
// gives the original loaders the same view: dlopen of a linked library's name
// succeeds, dlsym of its entry point returns it, and the APEX extractor
// directory lists exactly the linked extractors.
#include <dlfcn.h>
#include "extractor-factory/dirent.h"
#include <android/dlext.h>
#include <nativeloader/dlext_namespaces.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>

#include <media/MediaExtractorPluginApi.h>

struct C2ComponentFactory;
#define ANDRODOS_COMPONENT(tag) \
    extern "C" ::C2ComponentFactory* AndroDosCreateCodec2Factory_##tag(); \
    extern "C" void AndroDosDestroyCodec2Factory_##tag(::C2ComponentFactory*);
ANDRODOS_COMPONENT(aacdec)
ANDRODOS_COMPONENT(mp3dec)
ANDRODOS_COMPONENT(opusdec)
ANDRODOS_COMPONENT(vorbisdec)
ANDRODOS_COMPONENT(flacdec)
ANDRODOS_COMPONENT(rawdec)
ANDRODOS_COMPONENT(avcdec)
ANDRODOS_COMPONENT(vp8dec)
ANDRODOS_COMPONENT(vp9dec)
ANDRODOS_COMPONENT(av1dec_gav1)
#undef ANDRODOS_COMPONENT
#define ANDRODOS_EXTRACTOR(tag) extern "C" android::ExtractorDef AndroDosGetExtractorDef_##tag();
ANDRODOS_EXTRACTOR(mp4)
ANDRODOS_EXTRACTOR(ogg)
ANDRODOS_EXTRACTOR(mp3)
ANDRODOS_EXTRACTOR(wav)
ANDRODOS_EXTRACTOR(flac)
ANDRODOS_EXTRACTOR(aac)
ANDRODOS_EXTRACTOR(mkv)
#undef ANDRODOS_EXTRACTOR

namespace {
// C2Store.cpp lists every component library of the swcodec APEX and treats a
// library that does not load as fatal (the APEX always ships them all). The
// libraries of components not built for this engine (encoders, HEVC, MPEG-2,
// MPEG-4/H.263, dav1d, AMR, G.711, GSM, APV, xHE-AAC, IAMF) therefore load, and their factory
// entry point makes no factory, which C2Store answers by leaving the
// component out of the store ("could not create factory"): the store lists
// exactly the linked components.
::C2ComponentFactory* NoFactory() { return nullptr; }
void NoDestroy(::C2ComponentFactory*) {}

struct Module {
    const char* library;
    const char* symbols[2];
    void* entries[2];
};
#define COMPONENT(tag) {"libcodec2_soft_" #tag ".so", {"CreateCodec2Factory", "DestroyCodec2Factory"}, \
    {reinterpret_cast<void*>(&AndroDosCreateCodec2Factory_##tag), reinterpret_cast<void*>(&AndroDosDestroyCodec2Factory_##tag)}}
#define ABSENT(name) {"libcodec2_soft_" #name ".so", {"CreateCodec2Factory", "DestroyCodec2Factory"}, \
    {reinterpret_cast<void*>(&NoFactory), reinterpret_cast<void*>(&NoDestroy)}}
#define EXTRACTOR(library, tag) {library, {"GETEXTRACTORDEF", nullptr}, {reinterpret_cast<void*>(&AndroDosGetExtractorDef_##tag), nullptr}}
// The library names are those of the original Android.bp modules.
Module kModules[] = {
    COMPONENT(aacdec), COMPONENT(mp3dec), COMPONENT(opusdec), COMPONENT(vorbisdec), COMPONENT(flacdec), COMPONENT(rawdec),
    COMPONENT(avcdec), COMPONENT(vp8dec), COMPONENT(vp9dec), COMPONENT(av1dec_gav1),
    EXTRACTOR("libmp4extractor.so", mp4), EXTRACTOR("liboggextractor.so", ogg), EXTRACTOR("libmp3extractor.so", mp3),
    EXTRACTOR("libwavextractor.so", wav), EXTRACTOR("libflacextractor.so", flac), EXTRACTOR("libaacextractor.so", aac),
    EXTRACTOR("libmkvextractor.so", mkv),
    ABSENT(aacenc), ABSENT(amrnbdec), ABSENT(amrnbenc), ABSENT(amrwbdec), ABSENT(amrwbenc), ABSENT(av1dec_aom),
    ABSENT(av1dec_dav1d), ABSENT(av1enc), ABSENT(avcenc), ABSENT(flacenc),
    ABSENT(g711alawdec), ABSENT(g711mlawdec), ABSENT(gsmdec), ABSENT(h263dec), ABSENT(h263enc), ABSENT(hevcdec),
    ABSENT(hevcenc), ABSENT(mpeg2dec), ABSENT(mpeg4dec), ABSENT(mpeg4enc), ABSENT(opusenc),
    ABSENT(vp8enc), ABSENT(vp9enc), ABSENT(apvenc), ABSENT(apvdec), ABSENT(xaacdec), ABSENT(iamfdec),
};
#undef COMPONENT
#undef EXTRACTOR
#undef ABSENT
Module* modules(size_t* count) {
    *count = sizeof(kModules) / sizeof(kModules[0]);
    return kModules;
}
// dlerror's message, per thread. Plain character arrays: this engine keeps
// no thread_local with a destructor (one run at thread exit was the cause of
// an intermittent heap corruption, CODEX-HANDOFF.md "Owner PC fixes").
thread_local char last_error[512];
thread_local char reported[512];
void set_error(const std::string& message) { std::snprintf(last_error, sizeof(last_error), "%s", message.c_str()); }

const char kApexExtractors64[] = "/apex/com.android.media/lib64/extractors";
const char kApexExtractors32[] = "/apex/com.android.media/lib/extractors";

const char* base_name(const char* path) {
    const char* slash = std::strrchr(path, '/');
    return slash ? slash + 1 : path;
}
bool in_apex_extractors(const char* path) {
    for (const char* directory : {kApexExtractors64, kApexExtractors32}) {
        const size_t length = std::strlen(directory);
        if (!std::strncmp(path, directory, length) && path[length] == '/' && !std::strchr(path + length + 1, '/')) return true;
    }
    return false;
}
}  // namespace

extern "C" void* androdos_media_dlopen(const char* name, int) {
    if (!name) { set_error("dlopen of the main program is not supported"); return nullptr; }
    size_t count = 0;
    Module* table = modules(&count);
    // A bare library name (C2Store.cpp) or a path in the media APEX's
    // extractor directory (MediaExtractorFactory.cpp).
    const bool bare = !std::strchr(name, '/');
    if (bare || in_apex_extractors(name)) {
        for (size_t i = 0; i < count; ++i) {
            if (!std::strcmp(base_name(name), table[i].library)) return &table[i];
        }
    }
    set_error(std::string("library \"") + name + "\" not found (not linked into this image)");
    return nullptr;
}

extern "C" void* androdos_media_android_dlopen_ext(const char* name, int flags, const android_dlextinfo*) {
    void* handle = androdos_media_dlopen(name, flags);
    if (!handle) errno = ENOENT;
    return handle;
}

extern "C" void* androdos_media_dlsym(void* handle, const char* symbol) {
    auto* module = static_cast<Module*>(handle);
    if (!module || !symbol) { set_error("invalid handle"); return nullptr; }
    for (int i = 0; i < 2; ++i) {
        if (module->symbols[i] && !std::strcmp(module->symbols[i], symbol)) return module->entries[i];
    }
    set_error(std::string("undefined symbol: ") + symbol);
    return nullptr;
}

extern "C" int androdos_media_dlclose(void*) { return 0; }

extern "C" const char* androdos_media_dlerror(void) {
    if (!last_error[0]) return nullptr;
    std::memcpy(reported, last_error, sizeof(reported));
    last_error[0] = '\0';
    return reported;
}

extern "C" android_namespace_t* androdos_media_get_exported_namespace(const char* name) {
    // The media APEX's namespace: a token; the table above is its content.
    static char media_namespace;
    if (name && !std::strcmp(name, "com_android_media")) return reinterpret_cast<android_namespace_t*>(&media_namespace);
    return nullptr;
}

struct androdos_media_DIR {
    size_t next = 0;
    androdos_media_dirent entry{};
};

extern "C" androdos_media_DIR* androdos_media_opendir(const char* path) {
    if (!path || (std::strcmp(path, kApexExtractors64) && std::strcmp(path, kApexExtractors32))) {
        errno = ENOENT;
        return nullptr;
    }
    return new (std::nothrow) androdos_media_DIR();
}

extern "C" androdos_media_dirent* androdos_media_readdir(androdos_media_DIR* directory) {
    size_t count = 0;
    Module* table = modules(&count);
    while (directory && directory->next < count) {
        const Module& module = table[directory->next++];
        if (std::strstr(module.library, "extractor.so")) {
            std::snprintf(directory->entry.d_name, sizeof(directory->entry.d_name), "%s", module.library);
            return &directory->entry;
        }
    }
    return nullptr;
}

extern "C" int androdos_media_closedir(androdos_media_DIR* directory) {
    delete directory;
    return 0;
}
