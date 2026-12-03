#include "gc/allocator/art-dlmalloc.h"
#include "port.h"
#include "base/mman.h"
#include <windows.h>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {
constexpr size_t capacity=2*1024*1024;
struct Arena {uint8_t* base=nullptr;size_t committed=4096;void* mspace=nullptr;unsigned grows=0,shrinks=0;} arena;
void check(bool value,const char* label) {
    if(!value){std::fprintf(stderr,"FAIL allocator ownership: %s errno=%d grows=%u\n",label,errno,arena.grows);std::exit(1);}
}
bool owns(void* pointer,size_t length) {
    const auto value=reinterpret_cast<uintptr_t>(pointer),begin=reinterpret_cast<uintptr_t>(arena.base);
    return value>=begin && length<=capacity && value-begin<=capacity-length && value+length<UINT64_C(0x100000000);
}
}
namespace art::gc::allocator {
void* ArtDlMallocMoreCore(void* mspace,intptr_t increment) {
    check(mspace==arena.mspace,"MoreCore mspace identity");
    auto* old=arena.base+arena.committed;
    if(increment>0) {
        const auto bytes=static_cast<size_t>(increment);
        if((bytes&4095)!=0 || bytes>capacity-arena.committed){errno=ENOMEM;return reinterpret_cast<void*>(-1);}
        if(androdos_art_mprotect(old,bytes,PROT_READ|PROT_WRITE)!=0)return reinterpret_cast<void*>(-1);
        arena.committed+=bytes;++arena.grows;
    } else if(increment<0) {
        const auto bytes=static_cast<size_t>(-increment);
        if((bytes&4095)!=0 || bytes>arena.committed-4096){errno=EINVAL;return reinterpret_cast<void*>(-1);}
        if(androdos_art_mprotect(old-bytes,bytes,PROT_NONE)!=0)return reinterpret_cast<void*>(-1);
        arena.committed-=bytes;++arena.shrinks;
    }
    return old;
}
}
int main() {
    arena.base=static_cast<uint8_t*>(androdos_art_runtime_mmap(nullptr,capacity,PROT_NONE,
        MAP_PRIVATE|MAP_ANONYMOUS|ANDRODOS_MAP_LOW4G,-1,0));
    check(arena.base!=MAP_FAILED && owns(arena.base,capacity),"low-4GB arena");
    check(androdos_art_mprotect(arena.base,4096,PROT_READ|PROT_WRITE)==0,"initial page");
    arena.mspace=create_mspace_with_base(arena.base,4096,0);check(arena.mspace!=nullptr,"original mspace");
    mspace_set_footprint_limit(arena.mspace,capacity);
    std::vector<void*> allocations;
    for(unsigned i=0;i<64;++i) {
        auto* pointer=mspace_malloc(arena.mspace,8192);check(pointer && owns(pointer,8192),"growth allocation remains in ART arena");
        std::memset(pointer,static_cast<int>(i),8192);allocations.push_back(pointer);
    }
    check(arena.grows>0,"original allocator used ART MoreCore");
    auto* large=mspace_malloc(arena.mspace,1024*1024);check(large && owns(large,1024*1024),"large allocation remains in ART arena");
    check(mspace_malloc(arena.mspace,3*1024*1024)==nullptr,"oversize cannot escape through native VirtualAlloc");
    for(unsigned i=0;i<allocations.size();++i) {
        auto* bytes=static_cast<unsigned char*>(allocations[i]);
        for(unsigned j=0;j<8192;++j)check(bytes[j]==static_cast<unsigned char>(i),"live allocation content");
        mspace_free(arena.mspace,allocations[i]);
    }
    mspace_free(arena.mspace,large);mspace_trim(arena.mspace,0);
    check(mspace_footprint(arena.mspace)<=capacity,"footprint bounded");destroy_mspace(arena.mspace);
    check(androdos_art_runtime_munmap(arena.base,capacity)==0,"release owned arena");
    std::printf("{\"passed\":true,\"allocations\":65,\"morecore_grows\":%u,\"morecore_shrinks\":%u,"
                "\"low4g_owned\":true,\"oversize_rejected\":true,\"art_vm_created\":false,\"java_executed\":false}\n",arena.grows,arena.shrinks);
}
