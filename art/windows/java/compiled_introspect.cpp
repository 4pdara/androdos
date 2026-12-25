// ART-internal checks behind the A6 compiled-code test (compiled_introspect.h).
#include "compiled_introspect.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>

#include "art_method-inl.h"
#include "class_linker.h"
#include "dex/dex_file.h"
#include "gc/heap.h"
#include "gc/space/image_space.h"
#include "jit/jit.h"
#include "jit/jit_code_cache.h"
#include "jni/jni_internal.h"
#include "oat/image-inl.h"
#include "oat/oat_file.h"
#include "oat/oat_quick_method_header.h"
#include "runtime.h"
#include "runtime_callbacks.h"
#include "scoped_thread_state_change-inl.h"
#include "thread-inl.h"
#include "thread_list.h"
#include "thread_platform.h"

namespace {
class NativeMethods : public art::MethodCallback {
 public:
    void RegisterNativeMethod(art::ArtMethod* method, const void* original, void** result) override
        REQUIRES_SHARED(art::Locks::mutator_lock_) {
        *result = const_cast<void*>(AndroDosNativeMethodEntry(original, method->GetShorty(), method->IsCriticalNative()));
    }
};
}  // namespace

void AndroDosWatchNativeMethods() {
    static NativeMethods* const watcher = new NativeMethods;  // ART keeps it
    static const bool added = [] {
        const art::ScopedSuspendAll no_method_is_linked_meanwhile("AndroDosWatchNativeMethods");
        art::Runtime::Current()->GetRuntimeCallbacks()->AddMethodCallback(watcher);
        return true;
    }();
    (void)added;
}

bool AndroDosMethodCode(JNIEnv* env, jmethodID id, AdrMethodCode* code) {
    if (env == nullptr || id == nullptr || code == nullptr) return false;
    *code = {};
    art::ScopedObjectAccess soa(env);
    art::ArtMethod* method = art::jni::DecodeArtMethod(id);
    const void* entry = method->GetEntryPointFromQuickCompiledCode();
    code->entry = reinterpret_cast<uint64_t>(entry);
    const art::ClassLinker* linker = art::Runtime::Current()->GetClassLinker();
    code->interpreter_bridge = linker->IsQuickToInterpreterBridge(entry);
    code->resolution_stub = linker->IsQuickResolutionStub(entry);
    const art::OatDexFile* oat_dex = method->GetDexFile()->GetOatDexFile();
    const art::OatFile* oat = oat_dex != nullptr ? oat_dex->GetOatFile() : nullptr;
    code->oat_executable = oat != nullptr && oat->IsExecutable();
    const auto* bytes = static_cast<const uint8_t*>(entry);
    code->entry_in_oat = oat != nullptr && bytes >= oat->Begin() && bytes < oat->End();
    if (code->entry_in_oat) {
        const art::OatQuickMethodHeader* header = art::OatQuickMethodHeader::FromEntryPoint(entry);
        code->header_matches = header->GetEntryPoint() == entry && header->GetCode() == bytes;
        code->optimized = header->IsOptimized();
        code->code_size = header->GetCodeSize();
    }
    return true;
}

bool AndroDosOpenOat(const char* odex, const char* dex_location, char* error, size_t error_size) {
    std::string message;
    std::unique_ptr<art::OatFile> file(art::OatFile::Open(/*zip_fd=*/-1, odex, odex, /*executable=*/false,
                                                          /*low_4gb=*/false, dex_location, &message));
    if (error != nullptr && error_size != 0) {
        std::strncpy(error, message.c_str(), error_size - 1);
        error[error_size - 1] = '\0';
    }
    return file != nullptr;
}

bool AndroDosStackUse(JNIEnv* env, AdrStackUse* use, bool clear) {
    if (env == nullptr || use == nullptr) return false;
    *use = {};
    art::Thread* self = art::Thread::ForEnv(env);
    const size_t reserved = art::GetStackOverflowReservedBytes(art::kRuntimeQuickCodeISA);
    const size_t protected_bytes = art::Thread::GetStackOverflowProtectedSize();
    // With the default stack end, the stack begins `reserved` bytes below it and the
    // protected region lies directly below the beginning.
    uint8_t* begin = self->GetStackEnd<art::kNativeStackType>() - reserved;
    uint8_t* protected_begin = begin - protected_bytes;
    use->protected_begin = reinterpret_cast<uint64_t>(protected_begin);
    use->protected_bytes = protected_bytes;
    use->reserved_bytes = reserved;
    const auto stats = art::windows::CurrentStackCommitStats();
    use->threads = stats.threads;
    use->committed_bytes = stats.reserved_bytes_committed;
    use->guard_bytes = stats.guard_bytes_released;
    if (art::windows::SetStackRegionAccess(use->protected_begin, protected_bytes, true) != 0) return false;
    volatile uint8_t marker = 0;
    const uint8_t* limit = const_cast<const uint8_t*>(&marker) - 4096;
    const uint8_t* lowest = nullptr;
    for (const volatile uint8_t* cursor = protected_begin; cursor < limit; ++cursor) {
        if (*cursor != 0) {
            lowest = const_cast<const uint8_t*>(cursor);
            break;
        }
    }
    if (clear) {
        // Below this frame's own reach: nothing on this thread uses it until the next call.
        for (volatile uint8_t* cursor = protected_begin; cursor < limit; ++cursor) *cursor = 0;
    }
    const bool protected_again = art::windows::SetStackRegionAccess(use->protected_begin, protected_bytes, false) == 0;
    use->lowest_touched = reinterpret_cast<uint64_t>(lowest != nullptr ? lowest : limit);
    return protected_again;
}

bool AndroDosBootImageStatus(AdrBootImageStatus* status) {
    if (status == nullptr) return false;
    *status = {};
    art::Runtime* runtime = art::Runtime::Current();
    if (runtime == nullptr) return false;
    art::ScopedObjectAccess soa(art::Thread::Current());
    const art::ClassLinker* linker = runtime->GetClassLinker();
    for (art::gc::space::ImageSpace* space : runtime->GetHeap()->GetBootImageSpaces()) {
        ++status->spaces;
        status->image_bytes += space->Size();
        const art::OatFile* oat = space->GetOatFile();
        if (oat != nullptr) status->oat_bytes += oat->Size();
        space->GetImageHeader().VisitPackedArtMethods([&](art::ArtMethod& method) REQUIRES_SHARED(art::Locks::mutator_lock_) {
            ++status->methods;
            if (oat == nullptr || method.IsRuntimeMethod() || method.IsNative() || method.IsAbstract()) return;
            const void* entry = method.GetEntryPointFromQuickCompiledCode();
            const auto* bytes = static_cast<const uint8_t*>(entry);
            // Compiled code of this oat file, not one of its trampolines.
            if (bytes >= oat->Begin() && bytes < oat->End() && !linker->IsQuickToInterpreterBridge(entry) &&
                !linker->IsQuickResolutionStub(entry) && !linker->IsQuickGenericJniStub(entry) &&
                !linker->IsNterpTrampoline(entry)) {
                ++status->compiled_methods;
            }
        }, space->Begin(), art::kRuntimePointerSize);
    }
    return true;
}

bool AndroDosJitStatus(AdrJitStatus* status, std::string* report, std::vector<std::string>* app_names, size_t max_names) {
    if (status == nullptr || report == nullptr || app_names == nullptr) return false;
    *status = {};
    report->clear();
    app_names->clear();
    art::Runtime* runtime = art::Runtime::Current();
    if (runtime == nullptr) return false;
    art::jit::Jit* jit = runtime->GetJit();
    if (jit == nullptr || !runtime->UseJitCompilation()) return true;
    status->enabled = 1;
    art::jit::JitCodeCache* cache = jit->GetCodeCache();
    {
        std::ostringstream dump;
        cache->Dump(dump);
        *report = dump.str();
    }
    art::ScopedObjectAccess soa(art::Thread::Current());
    struct Visitor : art::ClassVisitor {
        art::jit::JitCodeCache* cache;
        AdrJitStatus* status;
        std::vector<std::string>* names;
        size_t max_names;
        bool operator()(art::ObjPtr<art::mirror::Class> klass) override REQUIRES_SHARED(art::Locks::mutator_lock_) {
            const bool boot = klass->GetClassLoader() == nullptr;
            for (art::ArtMethod& method : klass->GetMethods(art::kRuntimePointerSize)) {
                if (method.IsRuntimeMethod() || method.IsAbstract()) continue;
                const bool osr = !method.IsNative() && cache->IsOsrCompiled(&method);
                if (osr) ++(boot ? status->boot_osr_methods : status->app_osr_methods);
                if (!cache->ContainsPc(method.GetEntryPointFromQuickCompiledCode())) continue;
                if (method.IsNative()) {
                    ++status->jni_stubs;
                } else if (boot) {
                    ++status->boot_methods;
                } else {
                    ++status->app_methods;
                    if (names->size() < max_names) names->push_back(method.PrettyMethod());
                }
            }
            return true;
        }
    } visitor;
    visitor.cache = cache;
    visitor.status = status;
    visitor.names = app_names;
    visitor.max_names = max_names;
    runtime->GetClassLinker()->VisitClasses(&visitor);
    return true;
}

bool AndroDosJitCodeDump(const char* path, uint64_t* bodies, uint64_t* bytes) {
    if (path == nullptr || bodies == nullptr || bytes == nullptr) return false;
    *bodies = *bytes = 0;
    art::Runtime* runtime = art::Runtime::Current();
    art::jit::Jit* jit = runtime != nullptr ? runtime->GetJit() : nullptr;
    if (jit == nullptr) return false;
    art::jit::JitCodeCache* cache = jit->GetCodeCache();
    art::Thread* self = art::Thread::Current();
    // Called in native state: compilations finish without this thread holding the
    // mutator lock, and no collection frees code from here on.
    cache->SetGarbageCollectCode(false);
    jit->WaitForCompilationToFinish(self);
    std::ostringstream listing;
    {
        art::ScopedObjectAccess soa(self);
        cache->DumpAllCompiledMethods(listing);
    }
    // "name@start-end" per method (OSR code included), then "JNIStubs:" and
    // "start-end name;name;" per JNI stub (JitCodeCache::DumpAllCompiledMethods).
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write("ADRJIT01", 8);
    auto put32 = [&](uint32_t value) { out.write(reinterpret_cast<const char*>(&value), sizeof(value)); };
    auto put64 = [&](uint64_t value) { out.write(reinterpret_cast<const char*>(&value), sizeof(value)); };
    std::istringstream lines(listing.str());
    std::string line;
    bool stubs = false;
    while (std::getline(lines, line)) {
        if (line.rfind("JNIStubs:", 0) == 0) { stubs = true; continue; }
        std::string name, range;
        if (stubs) {
            const auto space = line.find(' ');
            if (space == std::string::npos) continue;
            range = line.substr(0, space);
            name = "jni:" + line.substr(space + 1);
        } else {
            const auto at = line.rfind('@');
            if (at == std::string::npos) continue;
            name = line.substr(0, at);
            range = line.substr(at + 1);
        }
        const auto dash = range.find('-');
        if (dash == std::string::npos) return false;
        const uint64_t start = std::strtoull(range.substr(0, dash).c_str(), nullptr, 16);
        const uint64_t end = std::strtoull(range.substr(dash + 1).c_str(), nullptr, 16);
        if (start == 0 || end <= start || end - start > 16 * 1024 * 1024 ||
            !cache->ContainsPc(reinterpret_cast<const void*>(start))) {
            return false;
        }
        put32(static_cast<uint32_t>(name.size()));
        out.write(name.data(), static_cast<std::streamsize>(name.size()));
        put64(start);
        put32(static_cast<uint32_t>(end - start));
        out.write(reinterpret_cast<const char*>(start), static_cast<std::streamsize>(end - start));
        ++*bodies;
        *bytes += end - start;
    }
    out.close();
    return static_cast<bool>(out);
}
