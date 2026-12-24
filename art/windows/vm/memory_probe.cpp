#include "base/mem_map.h"
#include "base/mman.h"
#include "port.h"
#include "memmap_abi.h"
#include <windows.h>
#include <io.h>
#include <fcntl.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

extern "C" void AndroDosMemMapReadStats(AdrMemMapStats*);
namespace {
unsigned checks=0;
void check(bool value,const char* what) {
    ++checks;if(!value){std::fprintf(stderr,"FAIL %s errno=%d Win32=%lu\n",what,errno,GetLastError());std::exit(1);}
}
bool zero(const unsigned char* memory,size_t count){for(size_t i=0;i<count;++i)if(memory[i]!=0)return false;return true;}
}
int main() {
    auto* data=static_cast<unsigned char*>(androdos_art_runtime_mmap(nullptr,8193,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
    check(data!=MAP_FAILED,"page-rounded anonymous mapping");
    std::memset(data,0x51,12288);
    check(androdos_art_runtime_mprotect(data+4096,1,PROT_READ)==0,"round protection to page");
    check(androdos_art_runtime_madvise(data,8193,ANDRODOS_MADV_DONTNEED)==0 && zero(data,12288),"discard actually produces zero pages");
    MEMORY_BASIC_INFORMATION info{};
    check(VirtualQuery(data+4096,&info,sizeof(info))==sizeof(info) && info.Protect==PAGE_READONLY,"restore mixed read-only protection");
    check(androdos_art_runtime_mprotect(data,12288,PROT_READ|PROT_WRITE)==0,"restore writable range");
    std::memset(data,0x62,12288);
    check(androdos_art_runtime_madvise(data+4096,1,ANDRODOS_MADV_FREE)==0 && zero(data+4096,4096) && data[0]==0x62 && data[8192]==0x62,"free releases only requested page");
    check(androdos_art_runtime_madvise(data,12288,ANDRODOS_MADV_WILLNEED)==0,"real prefetch");
    check(androdos_art_runtime_madvise(data+1,4096,ANDRODOS_MADV_DONTNEED)==-1 && errno==EINVAL,"reject unaligned advice");
    check(androdos_art_runtime_madvise(data,4096,999)==-1 && errno==ENOTSUP,"reject unknown advice");
    check(androdos_art_runtime_madvise(data,std::numeric_limits<size_t>::max(),ANDRODOS_MADV_DONTNEED)==-1 && errno==EINVAL,"reject size overflow");
    check(androdos_art_runtime_munmap(data+4096,1)==0,"partial decommit");
    check(androdos_art_runtime_madvise(data,12288,ANDRODOS_MADV_DONTNEED)==-1 && errno==EINVAL && data[0]==0x62,"reject holes before discarding live pages");
    check(androdos_art_runtime_mprotect(data+4096,4096,PROT_READ)==-1 && errno==EINVAL,"cannot reprotect unmapped hole");
    check(androdos_art_runtime_munmap(data,1)==0 && androdos_art_runtime_munmap(data+8192,1)==0,"release remaining pages");
    auto* foreign=VirtualAlloc(nullptr,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    check(foreign && androdos_art_runtime_madvise(foreign,4096,ANDRODOS_MADV_DONTNEED)==-1 && errno==EINVAL,"reject foreign allocation");
    check(VirtualFree(foreign,0,MEM_RELEASE)!=0,"release foreign fixture");
    auto* executable=androdos_art_runtime_mmap(nullptr,4096,PROT_READ|PROT_EXEC,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    check(executable!=MAP_FAILED && androdos_art_runtime_madvise(executable,4096,ANDRODOS_MADV_DONTNEED)==-1 && errno==EACCES,"reject executable discard");
    check(androdos_art_runtime_munmap(executable,4096)==0,"release executable fixture");
    // A mapping on demand: only addresses at first; memory, zeroed, where it is asked for; given back by DONTNEED.
    constexpr size_t kLarge=64*1024*1024;
    auto state=[](void* at){MEMORY_BASIC_INFORMATION info{};check(VirtualQuery(at,&info,sizeof(info))!=0,"query");return info;};
    auto* large=static_cast<unsigned char*>(androdos_art_runtime_mmap(nullptr,kLarge,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0));
    check(large!=MAP_FAILED && androdos_art_on_demand(large+4096,4096)==-1 && errno==EINVAL,"on demand only as a whole");
    check(androdos_art_on_demand(large,kLarge)==0 && state(large).State==MEM_RESERVE && state(large).RegionSize==kLarge,"reserved only");
    check(androdos_art_on_demand(large,kLarge)==-1,"on demand once");
    check(androdos_art_backed(large+1,4096)==-1 && androdos_art_backed(large,kLarge+4096)==-1,"reject other ranges");
    check(androdos_art_backed(large,1<<20)==0 && state(large).State==MEM_COMMIT && state(large).RegionSize==1<<20 && zero(large,1<<20),"backed where asked");
    std::memset(large,0x33,1<<20);
    check(androdos_art_backed(large+(1<<20)-4096,8192)==0 && large[(1<<20)-1]==0x33 && large[(1<<20)+4095]==0 && state(large+(1<<20)+4096).State==MEM_RESERVE,"backed twice changes nothing");
    check(androdos_art_runtime_mprotect(large,kLarge,PROT_NONE)==0 && state(large).Protect==PAGE_NOACCESS && state(large+(2<<20)).State==MEM_RESERVE,"protected without memory");
    check(androdos_art_backed(large+(2<<20),4096)==0 && state(large+(2<<20)).Protect==PAGE_NOACCESS,"later pages have the protection");
    check(androdos_art_runtime_mprotect(large,kLarge,PROT_READ|PROT_WRITE)==0 && large[0]==0x33 && large[2<<20]==0,"readable again");
    check(androdos_art_runtime_madvise(large,kLarge,ANDRODOS_MADV_DONTNEED)==0 && state(large).State==MEM_RESERVE && state(large).RegionSize==kLarge,"given back");
    check(androdos_art_backed(large,4096)==0 && zero(large,4096) && androdos_art_runtime_munmap(large,kLarge)==0,"zeroed again, released");
    wchar_t temp[MAX_PATH]{},path[MAX_PATH]{};
    check(GetTempPathW(MAX_PATH,temp) && GetTempFileNameW(temp,L"adm",0,path),"create mapped-file fixture");
    int fd=_wopen(path,_O_BINARY|_O_RDWR);
    unsigned char contents[4096];std::memset(contents,0x73,sizeof(contents));
    check(fd>=0 && _write(fd,contents,sizeof(contents))==sizeof(contents),"write mapped-file fixture");
    auto* file=static_cast<unsigned char*>(androdos_art_runtime_mmap(nullptr,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,0));
    check(file!=MAP_FAILED && file[0]==0x73,"private file map");
    file[0]=0x42;
    check(androdos_art_runtime_madvise(file,4096,ANDRODOS_MADV_DONTNEED)==-1 && errno==ENOTSUP && file[0]==0x42,"reject unsupported file discard without data loss");
    check(androdos_art_runtime_munmap(file,4096)==0 && _close(fd)==0 && DeleteFileW(path),"release file fixture");
    AdrMemMapStats stats{};AndroDosMemMapReadStats(&stats);
    check(stats.live_regions==0 && stats.live_pages==0,"no owned storage leaked");
    std::printf("{\"passed\":true,\"checks\":%u,\"discard_zero_verified\":true,\"ownership_checked\":true,"
                "\"art_vm_created\":false,\"java_executed\":false}\n",checks);
}
