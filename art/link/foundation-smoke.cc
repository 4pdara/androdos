// Real libartbase checks on the Linux build host; does not start ART.
#include "base/compiler_filter.h"
#include "base/mem_map.h"
#include "base/memory_region.h"
#include <android-base/file.h>
#include <android-base/test_utils.h>
#include <ziparchive/zip_archive.h>
#include <array>
#include <iostream>
#include <stdexcept>
#include <string>
#include <sys/mman.h>
#include <unistd.h>

static void require(bool value, const std::string& error) {
  if (!value) throw std::runtime_error(error);
}

int main(int argc, char** argv) {
  try {
    require(argc == 3, "zip fixtures required");
    art::CompilerFilter::Filter filter;
    require(art::CompilerFilter::ParseCompilerFilter("speed", &filter), "valid compiler filter rejected");
    require(filter == art::CompilerFilter::kSpeed && art::CompilerFilter::NameOfFilter(filter) == "speed",
            "compiler filter round-trip changed");
    require(!art::CompilerFilter::ParseCompilerFilter("androdos-invalid", &filter), "invalid filter accepted");
    alignas(uintptr_t) std::array<uint8_t, 64> storage{};
    art::MemoryRegion region(storage.data(), storage.size());
    region.Store<uint32_t>(8, 0x12345678);
    require(region.Load<uint32_t>(8) == 0x12345678, "memory region load/store failed");
    art::MemMap::Init();
    {
      std::string error;
      const size_t bytes = static_cast<size_t>(sysconf(_SC_PAGESIZE));
      auto map = art::MemMap::MapAnonymous("androdos-foundation", bytes,
                                         PROT_READ | PROT_WRITE, false, &error);
      require(map.IsValid() && map.Size() == bytes, "ART mapping failed: " + error);
      map.Begin()[0] = 42;
      map.Begin()[bytes - 1] = 99;
      require(map.Protect(PROT_READ), "ART read-only protection failed");
      require(map.Begin()[0] == 42 && map.Begin()[bytes - 1] == 99, "ART mapping content changed");
      map.Reset();
      require(!map.IsValid(), "ART mapping reset failed");
    }
    TemporaryFile file;
    require(file.fd >= 0 && android::base::WriteStringToFd("androdos file io", file.fd), "file write failed");
    require(lseek(file.fd, 0, SEEK_SET) == 0, "file seek failed");
    std::string data;
    require(android::base::ReadFdToString(file.fd, &data) && data == "androdos file io", "file read changed data");
    {
      std::string error;
      auto mapped_file = art::MemMap::MapFile(data.size(), PROT_READ, MAP_PRIVATE, file.fd,
                                              0, false, "androdos-file", &error);
      require(mapped_file.IsValid() && mapped_file.Size() == data.size(), "ART file mapping failed: " + error);
      require(std::string(reinterpret_cast<char*>(mapped_file.Begin()), data.size()) == data,
              "ART mapped file content changed");
    }
    art::MemMap::Shutdown();
    ZipArchiveHandle zip = nullptr;
    require(OpenArchive(argv[1], &zip) == 0, "valid ZIP rejected");
    ZipEntry64 entry;
    require(FindEntry(zip, "metadata.txt", &entry) == 0, "ZIP entry missing");
    std::string extracted(entry.uncompressed_length, '\0');
    require(ExtractToMemory(zip, &entry, reinterpret_cast<uint8_t*>(extracted.data()), extracted.size()) == 0,
            "ZIP extraction failed");
    CloseArchive(zip);
    require(extracted == "androdos foundation archive", "ZIP decompression changed bytes");
    ZipArchiveHandle invalid = nullptr;
    const auto invalid_result = OpenArchive(argv[2], &invalid);
    if (invalid_result == 0) CloseArchive(invalid);
    require(invalid_result != 0, "malformed ZIP accepted");
    std::cout << "ART foundation: compiler filter, memory region, mapping, protection, reset, file I/O, ZIP decompression and malformed ZIP checks passed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
