// A6 M2 gate input: x86-64 trampolines and JNI stubs from the patched ART compiler.
//
// dex2oat writes trampolines only into boot images and JNI stubs only for native
// methods, so this probe asks the same compiler entry points (CreateTrampoline64,
// ArtQuickJniCompileMethod) for every trampoline and for normal, @FastNative and
// @CriticalNative stubs, static and instance, synchronized or not, with and
// without read barriers. Each code blob is written to <output>/<name>.bin and
// listed in <output>/manifest.json; scripts/art-compiler-code-gate.py
// disassembles them and admits only the TEB-slot Thread access. No generated
// code is executed.
#include <cstdio>
#include <fstream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "arch/instruction_set_features.h"
#include "base/arena_allocator.h"
#include "base/malloc_arena_pool.h"
#include "dex/modifiers.h"
#include "driver/compiler_options.h"
#include "entrypoints/jni/jni_entrypoints.h"
#include "entrypoints/quick/quick_entrypoints.h"
#include "entrypoints/quick/quick_entrypoints_enum.h"
#include "entrypoints/quick/quick_entrypoints_list.h"
#include "jni/quick/jni_compiler.h"
#include "thread.h"
#include "trampolines/trampoline_compiler.h"

namespace art {
// CompilerOptions names this class a friend for compiler tests; the probe sets the
// target the same way the tests do.
class CommonCompilerTestImpl {
 public:
  static std::unique_ptr<CompilerOptions> Create(bool read_barrier) {
    auto options = std::make_unique<CompilerOptions>();
    options->instruction_set_ = InstructionSet::kX86_64;
    options->instruction_set_features_ = InstructionSetFeatures::FromCppDefines();
    options->emit_read_barrier_ = read_barrier;
    options->implicit_null_checks_ = true;
    options->implicit_so_checks_ = true;
    return options;
  }
};
}  // namespace art

namespace {
struct Blob {
  std::string name;
  std::string kind;
  std::vector<uint8_t> code;
};

std::string Hex(const std::vector<uint8_t>& bytes) {
  static const char digits[] = "0123456789abcdef";
  std::string text;
  for (uint8_t byte : bytes) {
    text += digits[byte >> 4];
    text += digits[byte & 15];
  }
  return text;
}
}  // namespace

int main(int argc, char** argv) {
  using namespace art;  // NOLINT
  if (argc != 2) {
    std::fprintf(stderr, "usage: codegen-probe <output directory>\n");
    return 2;
  }
  const std::string output = argv[1];
  std::vector<Blob> blobs;

  struct Trampoline {
    const char* name;
    EntryPointCallingConvention abi;
    ThreadOffset64 offset;
  };
  const Trampoline trampolines[] = {
      {"trampoline-jni-dlsym-lookup", kJniAbi, JNI_ENTRYPOINT_OFFSET(PointerSize::k64, pDlsymLookup)},
      {"trampoline-jni-dlsym-lookup-critical", kQuickAbi,
       JNI_ENTRYPOINT_OFFSET(PointerSize::k64, pDlsymLookupCritical)},
      {"trampoline-quick-generic-jni", kQuickAbi,
       QUICK_ENTRYPOINT_OFFSET(PointerSize::k64, pQuickGenericJniTrampoline)},
      {"trampoline-quick-imt-conflict", kQuickAbi,
       QUICK_ENTRYPOINT_OFFSET(PointerSize::k64, pQuickImtConflictTrampoline)},
      {"trampoline-quick-resolution", kQuickAbi,
       QUICK_ENTRYPOINT_OFFSET(PointerSize::k64, pQuickResolutionTrampoline)},
      {"trampoline-quick-to-interpreter-bridge", kQuickAbi,
       QUICK_ENTRYPOINT_OFFSET(PointerSize::k64, pQuickToInterpreterBridge)},
  };
  for (const Trampoline& trampoline : trampolines) {
    std::unique_ptr<const std::vector<uint8_t>> code =
        CreateTrampoline64(InstructionSet::kX86_64, trampoline.abi, trampoline.offset);
    blobs.push_back({trampoline.name, "trampoline", *code});
  }

  struct Variant {
    const char* name;
    uint32_t flags;
    bool references_allowed;
  };
  const Variant variants[] = {
      {"normal-static", kAccNative | kAccStatic, true},
      {"normal-instance", kAccNative, true},
      {"normal-static-synchronized", kAccNative | kAccStatic | kAccSynchronized, true},
      {"normal-instance-synchronized", kAccNative | kAccSynchronized, true},
      {"fast-static", kAccNative | kAccStatic | kAccFastNative, true},
      {"fast-instance", kAccNative | kAccFastNative, true},
      {"critical-static", kAccNative | kAccStatic | kAccCriticalNative, false},
  };
  const char* const shorties[] = {"V", "I", "J", "F", "D", "Z", "L", "VL", "LL", "IIJFDL", "ZBCSIJFD",
                                  "LLLLLLLLLLLL", "DDDDDDDDDDDD", "JIJIJIJIJIJI", "VIIIIIIIIIII"};
  for (bool read_barrier : {false, true}) {
    std::unique_ptr<CompilerOptions> options = CommonCompilerTestImpl::Create(read_barrier);
    for (const Variant& variant : variants) {
      for (const char* shorty : shorties) {
        if (!variant.references_allowed && std::string(shorty).find('L') != std::string::npos) {
          continue;
        }
        MallocArenaPool pool;
        ArenaAllocator allocator(&pool);
        JniCompiledMethod method =
            ArtQuickJniCompileMethod(*options, shorty, variant.flags, &allocator);
        ArrayRef<const uint8_t> code = method.GetCode();
        blobs.push_back({std::string("jni-") + variant.name + (read_barrier ? "-rb-" : "-") + shorty,
                         "jni", std::vector<uint8_t>(code.begin(), code.end())});
      }
    }
  }

  std::string manifest = "{\n  \"instruction_set\": \"x86_64\",\n  \"blobs\": [\n";
  for (size_t i = 0; i < blobs.size(); ++i) {
    const Blob& blob = blobs[i];
    std::ofstream file(output + "/" + blob.name + ".bin", std::ios::binary);
    file.write(reinterpret_cast<const char*>(blob.code.data()),
               static_cast<std::streamsize>(blob.code.size()));
    if (!file) {
      std::fprintf(stderr, "cannot write %s\n", blob.name.c_str());
      return 1;
    }
    manifest += "    {\"name\": \"" + blob.name + "\", \"kind\": \"" + blob.kind +
                "\", \"bytes\": " + std::to_string(blob.code.size()) + ", \"hex\": \"" +
                Hex(blob.code) + "\"}" + (i + 1 == blobs.size() ? "\n" : ",\n");
  }
  manifest += "  ]\n}\n";
  std::ofstream(output + "/manifest.json", std::ios::binary) << manifest;

  // Thread offsets of the quick entrypoints, so the code gate can name every entrypoint
  // that compiled code calls through Thread (call *offset(thread)).
  std::string entrypoints = "{\n  \"quick\": [\n";
#define ADR_QUICK_ENTRYPOINT(name, ...)                                                       \
  entrypoints += "    {\"name\": \"p" #name "\", \"offset\": " +                             \
                 std::to_string(QUICK_ENTRYPOINT_OFFSET(PointerSize::k64, p##name).Int32Value()) + \
                 "},\n";
  QUICK_ENTRYPOINT_LIST(ADR_QUICK_ENTRYPOINT)
#undef ADR_QUICK_ENTRYPOINT
  for (const auto& [name, offset] : {std::pair{"jni:pDlsymLookup", JNI_ENTRYPOINT_OFFSET(PointerSize::k64, pDlsymLookup)},
                                     std::pair{"jni:pDlsymLookupCritical",
                                               JNI_ENTRYPOINT_OFFSET(PointerSize::k64, pDlsymLookupCritical)}}) {
    entrypoints += std::string("    {\"name\": \"") + name + "\", \"offset\": " +
                   std::to_string(offset.Int32Value()) + "},\n";
  }
  entrypoints.resize(entrypoints.size() - 2);
  entrypoints += "\n  ]\n}\n";
  std::ofstream(output + "/entrypoints.json", std::ios::binary) << entrypoints;
  std::printf("{\"blobs\": %zu}\n", blobs.size());
  return 0;
}
