// Calls the pinned production libdexfile and libprofile. Never creates an ART VM.
#include "base/mem_map.h"
#include "dex/dex_file_loader.h"
#include "dex/dex_file-inl.h"
#include "dex/class_accessor-inl.h"
#include "dex/code_item_accessors-inl.h"
#include "dex/method_reference.h"
#include "profile/profile_compilation_info.h"
#include <fcntl.h>
#include <dlfcn.h>
#include <array>
#include <unistd.h>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

static void require(bool ok, const std::string& why) {
  if (!ok) throw std::runtime_error(why);
}
static std::string quote(const std::string& value) {
  static const char hex[] = "0123456789abcdef";
  std::string result = "\"";
  for (unsigned char c : value) {
    if (c == '"' || c == '\\') { result += '\\'; result += static_cast<char>(c); }
    else if (c < 32) { result += "\\u00"; result += hex[c >> 4]; result += hex[c & 15]; }
    else result += static_cast<char>(c);
  }
  return result + '"';
}
int main(int argc, char** argv) {
  try {
    require(argc == 2 || argc == 3, "DEX/APK/JAR and optional fresh profile filename required");
    art::MemMap::Init();
    std::string error;
    std::vector<std::unique_ptr<const art::DexFile>> files;
    art::DexFileLoader loader{std::string(argv[1])};
    if (!loader.Open(/*verify=*/true, /*verify_checksum=*/true, &error, &files)) {
      std::cout << "{\"accepted\":false,\"java_executed\":false,\"error\":" << quote(error) << "}\n";
      return 1;
    }
    require(!files.empty(), "Loader reported success without a DEX file");
    size_t classes = 0, methods = 0;
    const art::DexFile* selected = nullptr;
    uint32_t method_index = 0;
    for (const auto& file : files) {
      for (uint32_t index = 0; index < file->NumClassDefs(); ++index) {
        const auto& def = file->GetClassDef(index);
        ++classes;
        art::ClassAccessor accessor(*file, index);
        for (const auto& method : accessor.GetMethods()) {
          ++methods;
          if (std::string(file->GetClassDescriptor(def)) == "Lcom/androdos/artfixture/Bootstrap;" &&
              std::string(file->GetMethodName(method.GetIndex())) == "answer") {
            require(selected == nullptr, "Duplicate target method");
            const auto code = method.GetInstructions();
            // Inspect D8's constant-return method; this is not bytecode execution.
            require(code.HasCodeItem() && code.InsnsSizeInCodeUnits() == 3 &&
                    code.Insns()[0] == 0x0013 && code.Insns()[1] == 42 && code.Insns()[2] == 0x000f,
                    "Official D8 answer bytecode differs from const/16 v0,42; return v0");
            selected = file.get(); method_index = method.GetIndex();
          }
        }
      }
    }
    require(selected != nullptr, "Target Bootstrap.answer method missing");
    bool profile_checked = false;
    if (argc == 3) {
      art::MethodReference reference(selected, method_index);
      art::ProfileCompilationInfo profile;
      require(profile.AddMethod(art::ProfileMethodInfo(reference),
                  art::ProfileCompilationInfo::MethodHotness::kFlagHot), "Profile AddMethod failed");
      require(profile.GetNumberOfDexFiles() == 1 && profile.GetNumberOfMethods() == 1,
              "Profile counters differ");
      const int fd = open(argv[2], O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
      require(fd >= 0, "Cannot create fresh profile");
      require(profile.Save(fd), "Original profile serialization failed");
      require(lseek(fd, 0, SEEK_SET) == 0, "Profile seek failed");
      art::ProfileCompilationInfo loaded;
      require(loaded.Load(fd) && loaded.GetNumberOfDexFiles() == 1 &&
              loaded.GetNumberOfMethods() == 1 && loaded.GetMethodHotness(reference).IsHot(),
              "Original profile round trip lost method identity or hot flag");
      char magic[4]{};
      require(pread(fd, magic, sizeof(magic), 0) == sizeof(magic), "Profile header read failed");
      close(fd);
      const auto broken_name = std::string(argv[2]) + ".truncated";
      const int bad = open(broken_name.c_str(), O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC, 0600);
      require(bad >= 0 && write(bad, magic, sizeof(magic)) == sizeof(magic) &&
              lseek(bad, 0, SEEK_SET) == 0, "Cannot prepare truncated-profile control");
      art::ProfileCompilationInfo invalid;
      require(!invalid.Load(bad), "Truncated profile was accepted");
      close(bad);
      profile_checked = true;
    }
    void* palette = dlopen("libartpalette-system.so", RTLD_NOW | RTLD_NOLOAD);
    require(palette != nullptr, "Original palette client did not load the host backend");
    auto snapshot = reinterpret_cast<void (*)(uint64_t*)>(dlsym(palette, "AndroDosPaletteSnapshot"));
    require(snapshot != nullptr, "Host palette introspection missing");
    std::array<uint64_t, 6> stats{};
    snapshot(stats.data()); dlclose(palette);
    require(stats[0] > 0 && stats[0] == stats[1] && stats[2] == 0 && stats[3] == 0 &&
            stats[4] > 0 && stats[5] > 0, "Real ART tracing did not produce balanced timed spans");
    std::cout << "{\"accepted\":true,\"dex_files\":" << files.size()
              << ",\"classes\":" << classes << ",\"methods\":" << methods
              << ",\"answer_bytecode_verified\":true,\"profile_round_trip\":"
              << (profile_checked ? "true" : "false")
              << ",\"palette_tracing_verified\":true,\"palette_trace_spans\":" << stats[0]
              << ",\"palette_trace_nanoseconds\":" << stats[4]
              << ",\"verify\":true,\"verify_checksum\":true,\"java_executed\":false,\"art_vm_created\":false}\n";
    return 0;
  } catch (const std::exception& error) {
    std::cout << "{\"accepted\":false,\"java_executed\":false,\"error\":" << quote(error.what()) << "}\n";
    return 1;
  }
}
