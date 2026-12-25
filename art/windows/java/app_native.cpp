// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A4 (art/windows/NDK-HOST.md): an app's own native libraries (Android ELF64
// shared objects built by the NDK) loaded into the app's process by
// System.loadLibrary, with their bionic imports bound to a subset implemented
// here on Windows in the libraries' System V calling convention.
//
// Loader: ELF64 x86-64 ET_DYN; PT_LOAD segments in one reservation, RELA,
// Android packed (APS2) and RELR relocations, GNU/SysV hash for exports,
// DT_NEEDED app libraries from the same directory, DT_INIT/DT_INIT_ARRAY.
// The stack protector reads its canary at %fs:0x28 (bionic's TLS slot);
// Windows x64 has no settable FS base, so each such instruction is rewritten
// to the same instruction on a RIP-relative canary beside the image.
// JNI: ART's JNIEnv/JavaVM functions use the System V convention on Windows
// (JNICALL), so the library calls them directly.
// Imports with no implementation fail the load with their names.
//
// Original bionic (art/windows/NDK-HOST.md, "Original libc.so"): by default
// (ANDRODOS_BIONIC_LIBC unset or original; "subset" is the fallback) the app's libraries run over the original
// libc.so, libdl.so (built from AOSP source) and the AndroDos ld-android.so
// glue from /system/lib64 instead of the subset; every %fs access and every
// syscall instruction of every ELF library is rewritten at load time
// (elf_rewrite.hpp, bionic_runtime.cpp). The selection is logged once per
// process: ANDRODOS_BIONIC_LIBC=original|subset reason=...
#define _CRT_RAND_S
#include <windows.h>
#include <jni.h>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <vector>
#include "app_native.h"
#include "compiled_introspect.h"
#include "guest_proc.h"
#include "guest_environment.hpp"
#include "linux_sysconf.h"
#include "guest_system_mount.hpp"
#include "guest_arm64.hpp"
#include "guest_arm32.hpp"
#include "bionic_runtime.hpp"
#include "ndk_symbols.h"
#include "elf_rewrite.hpp"
namespace art::windows {void SetThreadEndHook(void (*hook)()) noexcept;}  // vm/thread_platform.h

// ELF64 definitions (the System V gABI; MinGW has no <elf.h>).
struct Elf64_Ehdr {unsigned char e_ident[16];uint16_t e_type,e_machine;uint32_t e_version;uint64_t e_entry,e_phoff,e_shoff;
    uint32_t e_flags;uint16_t e_ehsize,e_phentsize,e_phnum,e_shentsize,e_shnum,e_shstrndx;};
struct Elf64_Phdr {uint32_t p_type,p_flags;uint64_t p_offset,p_vaddr,p_paddr,p_filesz,p_memsz,p_align;};
struct Elf64_Dyn {int64_t d_tag;union {uint64_t d_val;uint64_t d_ptr;} d_un;};
struct Elf64_Sym {uint32_t st_name;unsigned char st_info,st_other;uint16_t st_shndx;uint64_t st_value,st_size;};
struct Elf64_Shdr {uint32_t sh_name,sh_type;uint64_t sh_flags,sh_addr,sh_offset,sh_size;uint32_t sh_link,sh_info;uint64_t sh_addralign,sh_entsize;};
// The same of 32-bit ARM files.
struct Elf32_Ehdr {unsigned char e_ident[16];uint16_t e_type,e_machine;uint32_t e_version,e_entry,e_phoff,e_shoff,e_flags;uint16_t e_ehsize,e_phentsize,e_phnum,e_shentsize,e_shnum,e_shstrndx;};
struct Elf32_Phdr {uint32_t p_type,p_offset,p_vaddr,p_paddr,p_filesz,p_memsz,p_flags,p_align;};
struct Elf32_Dyn {uint32_t d_tag;union {uint32_t d_val,d_ptr;} d_un;};
struct Elf32_Sym {uint32_t st_name,st_value,st_size;unsigned char st_info,st_other;uint16_t st_shndx;};
struct Elf32_Shdr {uint32_t sh_name,sh_type,sh_flags,sh_addr,sh_offset,sh_size,sh_link,sh_info,sh_addralign,sh_entsize;};
struct Elf32_Rel {uint32_t r_offset,r_info;};
struct Elf64_Rela {uint64_t r_offset,r_info;int64_t r_addend;};
#define ELFMAG "\177ELF"
#define SELFMAG 4
constexpr int EI_CLASS=4,EI_DATA=5,ELFCLASS32=1,ELFCLASS64=2,ELFDATA2LSB=1,ET_DYN=3,EM_ARM=40,EM_X86_64=62,EM_AARCH64=183;
constexpr uint32_t PT_LOAD=1,PT_DYNAMIC=2,PT_TLS=7,PT_GNU_EH_FRAME=0x6474e550,PF_X=1,PF_W=2,PF_R=4;
constexpr int64_t DT_NULL=0,DT_NEEDED=1,DT_PLTRELSZ=2,DT_HASH=4,DT_STRTAB=5,DT_SYMTAB=6,DT_RELA=7,DT_RELASZ=8,DT_INIT=12,DT_REL=17,DT_RELSZ=18,
    DT_JMPREL=23,DT_INIT_ARRAY=25,DT_INIT_ARRAYSZ=27,DT_GNU_HASH=0x6ffffef5;
constexpr uint16_t SHN_UNDEF=0;constexpr int STB_GLOBAL=1,STB_WEAK=2;
#define ELF64_ST_BIND(i) ((i)>>4)
#define ELF64_R_SYM(i) static_cast<uint32_t>((i)>>32)
#define ELF64_R_TYPE(i) static_cast<uint32_t>((i)&0xffffffff)
#define ELF32_R_SYM(i) ((i)>>8)
#define ELF32_R_TYPE(i) ((i)&0xff)

#define SYSV __attribute__((sysv_abi))

namespace {
// ---------------------------------------------------------------- errno ----
// Linux errno values (bionic).
enum : int {kEPERM=1,kENOENT=2,kEINTR=4,kEIO=5,kEBADF=9,kEAGAIN=11,kENOMEM=12,kEACCES=13,kEFAULT=14,kEBUSY=16,
    kEEXIST=17,kENOTDIR=20,kEISDIR=21,kEINVAL=22,kEMFILE=24,kENOSPC=28,kESPIPE=29,kERANGE=34,kENOSYS=38,kETIMEDOUT=110};
thread_local int app_errno=0;
int linux_error(DWORD error) {
    switch(error) {
    case ERROR_FILE_NOT_FOUND:case ERROR_PATH_NOT_FOUND:case ERROR_INVALID_DRIVE:return kENOENT;
    case ERROR_ACCESS_DENIED:case ERROR_SHARING_VIOLATION:case ERROR_LOCK_VIOLATION:return kEACCES;
    case ERROR_FILE_EXISTS:case ERROR_ALREADY_EXISTS:return kEEXIST;
    case ERROR_INVALID_HANDLE:return kEBADF;
    case ERROR_NOT_ENOUGH_MEMORY:case ERROR_OUTOFMEMORY:case ERROR_COMMITMENT_LIMIT:return kENOMEM;
    case ERROR_DISK_FULL:case ERROR_HANDLE_DISK_FULL:return kENOSPC;
    case ERROR_DIRECTORY:return kENOTDIR;
    case ERROR_INVALID_NAME:case ERROR_INVALID_PARAMETER:return kEINVAL;
    default:return kEIO;
    }
}
template<class T> T fail_errno(int code,T value){app_errno=code;return value;}

// ---------------------------------------------------------------- files ----
// Descriptors of the app's native code: their own numbers (from 0x30000000),
// apart from libcore's. 0-2 are the process's standard streams.
struct NativeFile {HANDLE handle=INVALID_HANDLE_VALUE;bool append=false;~NativeFile(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}};
std::mutex files_lock;std::unordered_map<int,std::shared_ptr<NativeFile>> files;int next_fd=0x30000000;
std::shared_ptr<NativeFile> file_of(int fd) {
    std::lock_guard<std::mutex> guard(files_lock);auto it=files.find(fd);return it==files.end()?nullptr:it->second;
}
bool guest_path(const char* path,std::wstring& out) {
    if(!path || !*path)return false;
    const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,nullptr,0);
    if(n<=0 || n>32768)return false;
    out.assign(static_cast<size_t>(n),L'\0');
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,path,-1,out.data(),n))return false;
    out.resize(static_cast<size_t>(n)-1);
    // Guest names resolve in the same guest file system as libcore's files
    // (relative ones from the working directory "/").
    return adr_system_mount::guest(out)==ERROR_SUCCESS;
}
constexpr int kO_WRONLY=1,kO_RDWR=2,kO_CREAT=0x40,kO_EXCL=0x80,kO_TRUNC=0x200,kO_APPEND=0x400;
SYSV int app_open(const char* path,int flags,int mode) {
    (void)mode;std::wstring wide;if(!guest_path(path,wide))return fail_errno(kENOENT,-1);
    const int access=flags&3;
    DWORD desired=access==kO_WRONLY?GENERIC_WRITE:access==kO_RDWR?GENERIC_READ|GENERIC_WRITE:GENERIC_READ;
    DWORD disposition=OPEN_EXISTING;
    if(flags&kO_CREAT)disposition=(flags&kO_EXCL)?CREATE_NEW:(flags&kO_TRUNC)?CREATE_ALWAYS:OPEN_ALWAYS;
    else if(flags&kO_TRUNC)disposition=TRUNCATE_EXISTING;
    HANDLE handle=CreateFileW(wide.c_str(),desired,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,disposition,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(handle==INVALID_HANDLE_VALUE)return fail_errno(linux_error(GetLastError()),-1);
    auto file=std::make_shared<NativeFile>();file->handle=handle;file->append=(flags&kO_APPEND)!=0;
    std::lock_guard<std::mutex> guard(files_lock);
    if(files.size()>=4096)return fail_errno(kEMFILE,-1);
    const int fd=next_fd++;files.emplace(fd,std::move(file));return fd;
}
SYSV int app_openat(int dirfd,const char* path,int flags,int mode) {
    // Absolute paths and the current directory (AT_FDCWD = -100) only.
    if(dirfd!=-100 && !(path && path[0]=='/'))return fail_errno(kENOSYS,-1);
    return app_open(path,flags,mode);
}
SYSV int app_close(int fd) {
    std::shared_ptr<NativeFile> held;
    {std::lock_guard<std::mutex> guard(files_lock);auto it=files.find(fd);if(it==files.end())return fail_errno(kEBADF,-1);held=it->second;files.erase(it);}
    return 0;
}
SYSV long app_read(int fd,void* buffer,size_t count) {
    auto file=file_of(fd);if(!file)return fail_errno(kEBADF,-1L);
    DWORD done=0;const DWORD want=static_cast<DWORD>(std::min<size_t>(count,0x7ffff000));
    if(!ReadFile(file->handle,buffer,want,&done,nullptr))return fail_errno(linux_error(GetLastError()),-1L);
    return static_cast<long>(done);
}
SYSV long app_write(int fd,const void* buffer,size_t count) {
    if(fd==1 || fd==2){std::fwrite(buffer,1,count,stderr);std::fflush(stderr);return static_cast<long>(count);}
    auto file=file_of(fd);if(!file)return fail_errno(kEBADF,-1L);
    if(file->append){LARGE_INTEGER zero{};SetFilePointerEx(file->handle,zero,nullptr,FILE_END);}
    DWORD done=0;const DWORD want=static_cast<DWORD>(std::min<size_t>(count,0x7ffff000));
    if(!WriteFile(file->handle,buffer,want,&done,nullptr))return fail_errno(linux_error(GetLastError()),-1L);
    return static_cast<long>(done);
}
SYSV long app_lseek(int fd,long offset,int whence) {
    auto file=file_of(fd);if(!file)return fail_errno(kEBADF,-1L);
    LARGE_INTEGER move{};move.QuadPart=offset;LARGE_INTEGER at{};
    const DWORD method=whence==0?FILE_BEGIN:whence==1?FILE_CURRENT:whence==2?FILE_END:0xffffffff;
    if(method==0xffffffff)return fail_errno(kEINVAL,-1L);
    if(!SetFilePointerEx(file->handle,move,&at,method))return fail_errno(linux_error(GetLastError()),-1L);
    return static_cast<long>(at.QuadPart);
}
SYSV int app_unlink(const char* path) {
    std::wstring wide;if(!guest_path(path,wide))return fail_errno(kENOENT,-1);
    return DeleteFileW(wide.c_str())?0:fail_errno(linux_error(GetLastError()),-1);
}
SYSV int app_mkdir(const char* path,int) {
    std::wstring wide;if(!guest_path(path,wide))return fail_errno(kENOENT,-1);
    return CreateDirectoryW(wide.c_str(),nullptr)?0:fail_errno(linux_error(GetLastError()),-1);
}
SYSV int app_access(const char* path,int) {
    std::wstring wide;if(!guest_path(path,wide))return fail_errno(kENOENT,-1);
    return GetFileAttributesW(wide.c_str())!=INVALID_FILE_ATTRIBUTES?0:fail_errno(linux_error(GetLastError()),-1);
}
SYSV int app_fsync(int fd){auto file=file_of(fd);if(!file)return fail_errno(kEBADF,-1);return FlushFileBuffers(file->handle)?0:fail_errno(kEIO,-1);}

// --------------------------------------------------------------- memory ----
constexpr int kPROT_READ=1,kPROT_WRITE=2,kPROT_EXEC=4,kMAP_SHARED=1,kMAP_PRIVATE=2,kMAP_FIXED=0x10,kMAP_ANONYMOUS=0x20;
DWORD page_protection(int prot) {
    const bool r=prot&kPROT_READ,w=prot&kPROT_WRITE,x=prot&kPROT_EXEC;
    if(x)return w?PAGE_EXECUTE_READWRITE:(r?PAGE_EXECUTE_READ:PAGE_EXECUTE);
    if(w)return PAGE_READWRITE;
    return r?PAGE_READONLY:PAGE_NOACCESS;
}
// Each mapping is released whole (a partial munmap of a region is refused).
struct Mapped {size_t length;bool view;HANDLE section;};
std::mutex maps_lock;std::map<uintptr_t,Mapped> maps;
void* const kMapFailed=reinterpret_cast<void*>(-1);
SYSV void* app_mmap(void* address,size_t length,int prot,int flags,int fd,long offset) {
    if(!length || (flags&kMAP_FIXED))return fail_errno(kEINVAL,kMapFailed);
    (void)address;
    if(flags&kMAP_ANONYMOUS) {
        void* p=VirtualAlloc(nullptr,length,MEM_RESERVE|MEM_COMMIT,page_protection(prot));
        if(!p)return fail_errno(kENOMEM,kMapFailed);
        std::lock_guard<std::mutex> guard(maps_lock);maps[reinterpret_cast<uintptr_t>(p)]={length,false,nullptr};return p;
    }
    auto file=file_of(fd);if(!file)return fail_errno(kEBADF,kMapFailed);
    const bool write=(prot&kPROT_WRITE)!=0,shared=(flags&kMAP_SHARED)!=0;
    HANDLE section=CreateFileMappingW(file->handle,nullptr,write&&shared?PAGE_READWRITE:PAGE_READONLY,0,0,nullptr);
    if(!section)return fail_errno(linux_error(GetLastError()),kMapFailed);
    const DWORD access=write?(shared?FILE_MAP_WRITE:FILE_MAP_COPY):FILE_MAP_READ;
    void* p=MapViewOfFile(section,access,static_cast<DWORD>(static_cast<uint64_t>(offset)>>32),static_cast<DWORD>(offset),length);
    if(!p){const DWORD e=GetLastError();CloseHandle(section);return fail_errno(linux_error(e),kMapFailed);}
    std::lock_guard<std::mutex> guard(maps_lock);maps[reinterpret_cast<uintptr_t>(p)]={length,true,section};return p;
}
SYSV int app_munmap(void* address,size_t) {
    Mapped m{};
    {std::lock_guard<std::mutex> guard(maps_lock);auto it=maps.find(reinterpret_cast<uintptr_t>(address));
     if(it==maps.end())return fail_errno(kEINVAL,-1);m=it->second;maps.erase(it);}
    if(m.view){UnmapViewOfFile(address);CloseHandle(m.section);}else VirtualFree(address,0,MEM_RELEASE);
    return 0;
}
SYSV int app_mprotect(void* address,size_t length,int prot) {
    DWORD old=0;return VirtualProtect(address,length,page_protection(prot),&old)?0:fail_errno(kEINVAL,-1);
}
// One allocator for all of the app's native memory: the C runtime's
// aligned heap, so free() takes any block malloc, calloc, realloc,
// posix_memalign, memalign, strdup or vasprintf returned (bionic's malloc
// aligns to 16).
constexpr size_t kMallocAlign=16;
SYSV void* app_malloc(size_t n){void* p=_aligned_malloc(n?n:1,kMallocAlign);if(!p)app_errno=kENOMEM;return p;}
SYSV void app_free(void* p){if(p)_aligned_free(p);}
SYSV void* app_calloc(size_t a,size_t b) {
    if(b && a>SIZE_MAX/b){app_errno=kENOMEM;return nullptr;}
    const size_t n=a*b;void* p=app_malloc(n);if(p)std::memset(p,0,n?n:1);return p;
}
SYSV void* app_realloc(void* p,size_t n) {
    if(!p)return app_malloc(n);
    if(!n){app_free(p);return nullptr;}
    void* q=_aligned_realloc(p,n,kMallocAlign);if(!q)app_errno=kENOMEM;return q;
}
SYSV int app_posix_memalign(void** out,size_t alignment,size_t size) {
    if(!out || alignment<sizeof(void*) || (alignment&(alignment-1)))return kEINVAL;
    // Blocks keep the heap's alignment at least, so free() handles them all.
    void* p=_aligned_malloc(size?size:1,std::max(alignment,kMallocAlign));if(!p)return kENOMEM;
    *out=p;return 0;
}
SYSV void* app_memalign(size_t alignment,size_t size){void* p=nullptr;return app_posix_memalign(&p,alignment<sizeof(void*)?sizeof(void*):alignment,size)?nullptr:p;}

// -------------------------------------------------------------- strings ----
SYSV void* app_memcpy(void* d,const void* s,size_t n){return std::memcpy(d,s,n);}
SYSV void* app_memmove(void* d,const void* s,size_t n){return std::memmove(d,s,n);}
SYSV void* app_memset(void* d,int c,size_t n){return std::memset(d,c,n);}
SYSV int app_memcmp(const void* a,const void* b,size_t n){return std::memcmp(a,b,n);}
SYSV const void* app_memchr(const void* s,int c,size_t n){return std::memchr(s,c,n);}
SYSV size_t app_strlen(const char* s){return std::strlen(s);}
SYSV size_t app_strnlen(const char* s,size_t n){return strnlen(s,n);}
SYSV int app_strcmp(const char* a,const char* b){return std::strcmp(a,b);}
SYSV int app_strncmp(const char* a,const char* b,size_t n){return std::strncmp(a,b,n);}
SYSV char* app_strcpy(char* d,const char* s){return std::strcpy(d,s);}
SYSV char* app_strncpy(char* d,const char* s,size_t n){return std::strncpy(d,s,n);}
SYSV char* app_strcat(char* d,const char* s){return std::strcat(d,s);}
SYSV const char* app_strchr(const char* s,int c){return std::strchr(s,c);}
SYSV const char* app_strrchr(const char* s,int c){return std::strrchr(s,c);}
SYSV const char* app_strstr(const char* a,const char* b){return std::strstr(a,b);}
SYSV char* app_strdup(const char* s){size_t n=std::strlen(s)+1;char* p=static_cast<char*>(app_malloc(n));if(p)std::memcpy(p,s,n);return p;}
SYSV long app_strtol(const char* s,char** e,int b){return std::strtol(s,e,b);}
SYSV unsigned long app_strtoul(const char* s,char** e,int b){return std::strtoul(s,e,b);}
SYSV int app_atoi(const char* s){return std::atoi(s);}
// What the original libm.so imports from libc beyond the above.
SYSV double app_ldexp(double x,int e){return std::ldexp(x,e);}
SYSV int app_isnanf(float x){return x!=x;}

// ---------------------------------------------------- formatted output ----
// The System V va_list (one element: gp/fp offsets, overflow and register
// save areas). Variadic entry points are assembly stubs (below) that save
// the argument registers and pass a pointer to this structure.
struct SysVaList {uint32_t gp_offset;uint32_t fp_offset;unsigned char* overflow;unsigned char* save;};
uint64_t va_gp(SysVaList* ap) {
    uint64_t v;
    if(ap->gp_offset<48){std::memcpy(&v,ap->save+ap->gp_offset,8);ap->gp_offset+=8;}
    else{std::memcpy(&v,ap->overflow,8);ap->overflow+=8;}
    return v;
}
double va_fp(SysVaList* ap) {
    double v;
    if(ap->fp_offset<176){std::memcpy(&v,ap->save+ap->fp_offset,8);ap->fp_offset+=16;}
    else{std::memcpy(&v,ap->overflow,8);ap->overflow+=8;}
    return v;
}
// printf formatting with arguments from a System V va_list: each conversion
// is formatted by the C runtime from a single-conversion format string.
std::string format(const char* fmt,SysVaList* ap) {
    std::string out;char piece[64];char buffer[512];
    for(const char* p=fmt;p && *p;) {
        if(*p!='%'){out.push_back(*p++);continue;}
        const char* start=p++;
        if(*p=='%'){out.push_back('%');++p;continue;}
        std::string spec="%";
        while(*p && std::strchr("-+ #0",*p))spec.push_back(*p++);
        if(*p=='*'){spec+=std::to_string(static_cast<int>(va_gp(ap)));++p;}else while(*p>='0' && *p<='9')spec.push_back(*p++);
        if(*p=='.'){spec.push_back(*p++);if(*p=='*'){spec+=std::to_string(static_cast<int>(va_gp(ap)));++p;}else while(*p>='0' && *p<='9')spec.push_back(*p++);}
        int length=0;  // 0 int, 1 long/size/ptrdiff/intmax, 2 long long
        bool long_double=false;
        while(*p && std::strchr("hlzjtLq",*p)) {
            if(*p=='l' || *p=='z' || *p=='j' || *p=='t' || *p=='q')length++;
            if(*p=='L')long_double=true;
            ++p;
        }
        const char conversion=*p?*p++:'\0';
        if(spec.size()+4>sizeof(piece)){out.append(start,p);continue;}
        int n=0;
        switch(conversion) {
        case 'd':case 'i':{
            const int64_t v=length?static_cast<int64_t>(va_gp(ap)):static_cast<int64_t>(static_cast<int32_t>(va_gp(ap)));
            std::snprintf(piece,sizeof(piece),"%sll%c",spec.c_str(),conversion);n=std::snprintf(buffer,sizeof(buffer),piece,static_cast<long long>(v));break;}
        case 'u':case 'x':case 'X':case 'o':{
            const uint64_t v=length?va_gp(ap):static_cast<uint64_t>(static_cast<uint32_t>(va_gp(ap)));
            std::snprintf(piece,sizeof(piece),"%sll%c",spec.c_str(),conversion);n=std::snprintf(buffer,sizeof(buffer),piece,static_cast<unsigned long long>(v));break;}
        case 'c':{std::snprintf(piece,sizeof(piece),"%sc",spec.c_str());n=std::snprintf(buffer,sizeof(buffer),piece,static_cast<int>(va_gp(ap)));break;}
        case 'p':{std::snprintf(buffer,sizeof(buffer),"0x%llx",static_cast<unsigned long long>(va_gp(ap)));n=static_cast<int>(std::strlen(buffer));break;}
        case 's':{
            const char* s=reinterpret_cast<const char*>(va_gp(ap));
            std::snprintf(piece,sizeof(piece),"%ss",spec.c_str());
            const int need=std::snprintf(nullptr,0,piece,s?s:"(null)");
            if(need>0){std::string text(static_cast<size_t>(need)+1,'\0');std::snprintf(text.data(),text.size(),piece,s?s:"(null)");text.resize(static_cast<size_t>(need));out+=text;}
            continue;}
        case 'f':case 'F':case 'e':case 'E':case 'g':case 'G':case 'a':case 'A':{
            if(long_double){app_errno=kEINVAL;out.append(start,p);continue;}
            std::snprintf(piece,sizeof(piece),"%s%c",spec.c_str(),conversion);n=std::snprintf(buffer,sizeof(buffer),piece,va_fp(ap));break;}
        case 'n':{va_gp(ap);continue;}  // not written
        default:out.append(start,p);continue;
        }
        if(n>0)out.append(buffer,static_cast<size_t>(std::min<int>(n,sizeof(buffer)-1)));
    }
    return out;
}
SYSV int app_vsnprintf(char* buffer,size_t size,const char* fmt,SysVaList* ap) {
    const std::string text=format(fmt,ap);
    if(buffer && size){const size_t n=std::min(text.size(),size-1);std::memcpy(buffer,text.data(),n);buffer[n]='\0';}
    return static_cast<int>(text.size());
}
SYSV int app_vsprintf(char* buffer,const char* fmt,SysVaList* ap){return app_vsnprintf(buffer,static_cast<size_t>(-1)>>1,fmt,ap);}
SYSV int app_vprintf(const char* fmt,SysVaList* ap){const std::string t=format(fmt,ap);std::fwrite(t.data(),1,t.size(),stderr);return static_cast<int>(t.size());}
SYSV int app_vfprintf(void*,const char* fmt,SysVaList* ap){return app_vprintf(fmt,ap);}
SYSV int app_android_log_vprint(int priority,const char* tag,const char* fmt,SysVaList* ap) {
    return AndroDosNdkLog(0,priority,tag,format(fmt,ap).c_str());
}
SYSV int app_android_log_write(int priority,const char* tag,const char* text){return AndroDosNdkLog(0,priority,tag,text);}
SYSV int app_puts(const char* s){std::fprintf(stderr,"%s\n",s);return 1;}
// liblog's __android_log_assert: the message (or the failed condition) at the fatal priority,
// then the process ends as abort() ends it (SIGABRT's default action, 128+6).
[[noreturn]] SYSV void app_android_log_assert_v(const char* condition,const char* tag,const char* fmt,SysVaList* ap) {
    std::string text=fmt?format(fmt,ap):(condition?std::string("Assertion failed: ")+condition:std::string("Unspecified assertion failed"));
    AndroDosNdkLogAbort(tag,text.c_str());for(;;)Sleep(INFINITE);
}
}

// Variadic entry points in the System V convention: save the six argument
// registers and xmm0-7 (the register save area), build a va_list after the
// named arguments, and call the va_list form with it as the next argument.
#define ADR_SYSV_VARIADIC(name,target,named,next_register) \
    __asm__(".text\n.globl " #name "\n.p2align 4\n" #name ":\n" \
        "  subq $216, %rsp\n" \
        "  movq %rdi, 0(%rsp)\n  movq %rsi, 8(%rsp)\n  movq %rdx, 16(%rsp)\n" \
        "  movq %rcx, 24(%rsp)\n  movq %r8, 32(%rsp)\n  movq %r9, 40(%rsp)\n" \
        "  movaps %xmm0, 48(%rsp)\n  movaps %xmm1, 64(%rsp)\n  movaps %xmm2, 80(%rsp)\n  movaps %xmm3, 96(%rsp)\n" \
        "  movaps %xmm4, 112(%rsp)\n  movaps %xmm5, 128(%rsp)\n  movaps %xmm6, 144(%rsp)\n  movaps %xmm7, 160(%rsp)\n" \
        "  movl $" #named "*8, 176(%rsp)\n  movl $48, 180(%rsp)\n" \
        "  leaq 224(%rsp), %rax\n  movq %rax, 184(%rsp)\n  movq %rsp, 192(%rsp)\n" \
        "  leaq 176(%rsp), %" #next_register "\n" \
        "  call " #target "\n" \
        "  addq $216, %rsp\n  ret\n");
extern "C" {
SYSV int adr_snprintf_v(char* b,size_t n,const char* f,SysVaList* ap){return app_vsnprintf(b,n,f,ap);}
SYSV int adr_sprintf_v(char* b,const char* f,SysVaList* ap){return app_vsprintf(b,f,ap);}
SYSV int adr_printf_v(const char* f,SysVaList* ap){return app_vprintf(f,ap);}
SYSV int adr_fprintf_v(void* s,const char* f,SysVaList* ap){return app_vfprintf(s,f,ap);}
SYSV int adr_log_print_v(int p,const char* t,const char* f,SysVaList* ap){return app_android_log_vprint(p,t,f,ap);}
SYSV int adr_log_buf_print_v(int b,int p,const char* t,const char* f,SysVaList* ap){return AndroDosNdkLog(b,p,t,format(f,ap).c_str());}
SYSV void adr_log_assert_v(const char* c,const char* t,const char* f,SysVaList* ap){app_android_log_assert_v(c,t,f,ap);}
SYSV int adr_snprintf(char*,size_t,const char*,...);
SYSV int adr_sprintf(char*,const char*,...);
SYSV int adr_printf(const char*,...);
SYSV int adr_fprintf(void*,const char*,...);
SYSV int adr_log_print(int,const char*,const char*,...);
SYSV void adr_log_assert(const char*,const char*,const char*,...);
SYSV int adr_log_buf_print(int,int,const char*,const char*,...);
}
ADR_SYSV_VARIADIC(adr_snprintf,adr_snprintf_v,3,rcx)
ADR_SYSV_VARIADIC(adr_sprintf,adr_sprintf_v,2,rdx)
ADR_SYSV_VARIADIC(adr_printf,adr_printf_v,1,rsi)
ADR_SYSV_VARIADIC(adr_fprintf,adr_fprintf_v,2,rdx)
ADR_SYSV_VARIADIC(adr_log_print,adr_log_print_v,3,rcx)
ADR_SYSV_VARIADIC(adr_log_assert,adr_log_assert_v,3,rcx)
ADR_SYSV_VARIADIC(adr_log_buf_print,adr_log_buf_print_v,4,r8)

namespace {
// -------------------------------------------------------------- threads ----
using SysVStart=void* (SYSV*)(void*);
struct NativeThread {HANDLE handle=nullptr;SysVStart start=nullptr;void* argument=nullptr;void* result=nullptr;bool detached=false;};
thread_local NativeThread* current_thread=nullptr;
// Thread exit, as bionic does it: thread_local destructors
// (__cxa_thread_atexit_impl, last registered first), then pthread key
// destructors (up to PTHREAD_DESTRUCTOR_ITERATIONS rounds). A fiber-local
// slot's callback runs them when any thread that registered one ends,
// including Java threads that called into the library.
using SysVDestructor=void (SYSV*)(void*);
struct ThreadExit {std::vector<std::pair<SysVDestructor,void*>> thread_locals;};
std::mutex key_lock;std::vector<std::pair<DWORD,SysVDestructor>> key_destructors;
void WINAPI run_thread_exit(void* data) {
    auto* state=static_cast<ThreadExit*>(data);if(!state)return;
    while(!state->thread_locals.empty()){auto [d,object]=state->thread_locals.back();state->thread_locals.pop_back();d(object);}
    for(int round=0;round<4;++round) {
        std::vector<std::pair<DWORD,SysVDestructor>> keys;{std::lock_guard<std::mutex> guard(key_lock);keys=key_destructors;}
        bool called=false;
        for(const auto& [key,d]:keys) {
            void* value=TlsGetValue(key);
            if(value && d){TlsSetValue(key,nullptr);d(value);called=true;}
        }
        if(!called)break;
    }
    delete state;
}
DWORD exit_slot() {
    static const DWORD slot=FlsAlloc(run_thread_exit);
    return slot;
}
ThreadExit* thread_exit_state() {
    const DWORD slot=exit_slot();if(slot==FLS_OUT_OF_INDEXES)return nullptr;
    auto* state=static_cast<ThreadExit*>(FlsGetValue(slot));
    if(!state){state=new ThreadExit;if(!FlsSetValue(slot,state)){delete state;return nullptr;}}
    return state;
}
DWORD WINAPI thread_main(void* raw) {
    auto* thread=static_cast<NativeThread*>(raw);current_thread=thread;
    thread->result=thread->start(thread->argument);
    return 0;
}
// pthread_t of a thread the library did not create (a Java thread): a
// record of its own, so pthread_self and pthread_equal agree.
NativeThread* self_record() {
    if(!current_thread)current_thread=new NativeThread;
    return current_thread;
}
SYSV int app_pthread_create(uintptr_t* out,const void*,SysVStart start,void* argument) {
    if(!out || !start)return kEINVAL;
    auto* thread=new NativeThread;thread->start=start;thread->argument=argument;
    thread->handle=CreateThread(nullptr,1<<20,thread_main,thread,STACK_SIZE_PARAM_IS_A_RESERVATION,nullptr);
    if(!thread->handle){delete thread;return kEAGAIN;}
    *out=reinterpret_cast<uintptr_t>(thread);return 0;
}
SYSV int app_pthread_join(uintptr_t id,void** result) {
    auto* thread=reinterpret_cast<NativeThread*>(id);if(!thread || !thread->handle)return kEINVAL;
    WaitForSingleObject(thread->handle,INFINITE);CloseHandle(thread->handle);
    if(result)*result=thread->result;
    delete thread;return 0;
}
SYSV int app_pthread_detach(uintptr_t id) {
    auto* thread=reinterpret_cast<NativeThread*>(id);if(!thread || !thread->handle)return kEINVAL;
    CloseHandle(thread->handle);thread->handle=nullptr;thread->detached=true;return 0;  // the record stays (bounded)
}
SYSV uintptr_t app_pthread_self(){return reinterpret_cast<uintptr_t>(self_record());}
// pthread_exit: only for threads the library created (bionic requires a
// pthread); the exit runs the destructors above through the slot callback.
SYSV void app_pthread_exit(void* result) {
    NativeThread* thread=current_thread;
    if(!thread || !thread->start) {
        std::fputs("ANDRODOS_APP_NATIVE pthread_exit called on a thread the library did not create\n",stderr);std::fflush(stderr);
        TerminateProcess(GetCurrentProcess(),134);
    }
    thread->result=result;
    ExitThread(0);
}
SYSV int app_pthread_equal(uintptr_t a,uintptr_t b){return a==b;}
SYSV int app_pthread_attr_init(void* attr){if(attr)std::memset(attr,0,56);return 0;}
SYSV int app_pthread_attr_ok(void*,...){return 0;}
// Mutexes and condition variables: the object's first word holds a pointer
// to the Windows primitive, created on first use (zero = static initializer).
struct Mutex {CRITICAL_SECTION section;Mutex(){InitializeCriticalSection(&section);}};
template<class T> T* lazy(void* object) {
    auto* slot=static_cast<std::atomic<T*>*>(object);T* value=slot->load(std::memory_order_acquire);
    if(value)return value;
    T* created=new T;T* expected=nullptr;
    if(slot->compare_exchange_strong(expected,created,std::memory_order_acq_rel))return created;
    delete created;return expected;
}
SYSV int app_mutex_init(void* m,const void*){std::memset(m,0,40);return 0;}
SYSV int app_mutex_lock(void* m){EnterCriticalSection(&lazy<Mutex>(m)->section);return 0;}
SYSV int app_mutex_trylock(void* m){return TryEnterCriticalSection(&lazy<Mutex>(m)->section)?0:kEBUSY;}
SYSV int app_mutex_unlock(void* m){LeaveCriticalSection(&lazy<Mutex>(m)->section);return 0;}
SYSV int app_mutex_destroy(void*){return 0;}
struct Condition {CONDITION_VARIABLE variable;Condition(){InitializeConditionVariable(&variable);}};
SYSV int app_cond_init(void* c,const void*){std::memset(c,0,48);return 0;}
SYSV int app_cond_wait(void* c,void* m){SleepConditionVariableCS(&lazy<Condition>(c)->variable,&lazy<Mutex>(m)->section,INFINITE);return 0;}
SYSV int app_cond_signal(void* c){WakeConditionVariable(&lazy<Condition>(c)->variable);return 0;}
SYSV int app_cond_broadcast(void* c){WakeAllConditionVariable(&lazy<Condition>(c)->variable);return 0;}
SYSV int app_cond_destroy(void*){return 0;}
// pthread_once: the control word goes 0 -> 1 (running) -> 2 (done).
SYSV int app_pthread_once(int* control,void (SYSV* routine)()) {
    auto* word=reinterpret_cast<std::atomic<int>*>(control);int expected=0;
    if(word->compare_exchange_strong(expected,1)){routine();word->store(2);return 0;}
    while(word->load()!=2)SwitchToThread();
    return 0;
}
SYSV int app_key_create(unsigned* key,SysVDestructor destructor) {
    const DWORD index=TlsAlloc();if(index==TLS_OUT_OF_INDEXES)return kEAGAIN;
    if(destructor){std::lock_guard<std::mutex> guard(key_lock);key_destructors.emplace_back(index,destructor);}
    *key=index;return 0;
}
SYSV int app_key_delete(unsigned key) {
    {std::lock_guard<std::mutex> guard(key_lock);
     key_destructors.erase(std::remove_if(key_destructors.begin(),key_destructors.end(),[key](const auto& e){return e.first==key;}),key_destructors.end());}
    TlsFree(key);return 0;
}
SYSV void* app_getspecific(unsigned key){return TlsGetValue(key);}
SYSV int app_setspecific(unsigned key,const void* value) {
    // A value with a destructor needs this thread's exit callback.
    if(value){bool has=false;{std::lock_guard<std::mutex> guard(key_lock);for(const auto& e:key_destructors)if(e.first==key)has=true;}
        if(has && !thread_exit_state())return kENOMEM;}
    return TlsSetValue(key,const_cast<void*>(value))?0:kEINVAL;
}

// ---------------------------------------------------------- process/time ----
SYSV int* app_errno_location(){return &app_errno;}
// A thread of the app's own that ends without DetachCurrentThread. On a device ART keeps itself in
// a slot of bionic's TLS there, so its check at a thread's end (Thread::ThreadExitCallback) never
// runs: the thread goes, its ART record stays. Here ART uses a thread key and would end the
// process (Waze, report #40). Such a thread is detached; an exception nobody saw goes with it.
void leave_java() {
    JavaVM* vm=nullptr;jsize count=0;void* env=nullptr;
    if(JNI_GetCreatedJavaVMs(&vm,1,&count)!=JNI_OK || !count || vm->GetEnv(&env,JNI_VERSION_1_6)!=JNI_OK)return;
    static std::atomic<int> times{0};
    if(times.fetch_add(1)<4)adr_bionic::log_line("ANDRODOS_APP_NATIVE a thread ended without DetachCurrentThread: detached");
    static_cast<JNIEnv*>(env)->ExceptionClear();
    vm->DetachCurrentThread();
}
SYSV void app_abort(){std::fputs("ANDRODOS_APP_NATIVE abort\n",stderr);std::fflush(stderr);TerminateProcess(GetCurrentProcess(),134);}
SYSV void app_stack_chk_fail(){std::fputs("ANDRODOS_APP_NATIVE stack corruption detected\n",stderr);std::fflush(stderr);TerminateProcess(GetCurrentProcess(),134);}
// _FORTIFY_SOURCE entry points (bionic's __*_chk): the compiler passes the
// destination's known size; an overflow stops the process as on Android.
[[noreturn]] void fortify_fail(const char* what) {
    std::fprintf(stderr,"ANDRODOS_APP_NATIVE FORTIFY: %s\n",what);std::fflush(stderr);TerminateProcess(GetCurrentProcess(),134);for(;;){}
}
SYSV void* app_memcpy_chk(void* d,const void* s,size_t n,size_t room){if(n>room)fortify_fail("memcpy: prevented write past the end of the buffer");return std::memcpy(d,s,n);}
SYSV void* app_memmove_chk(void* d,const void* s,size_t n,size_t room){if(n>room)fortify_fail("memmove: prevented write past the end of the buffer");return std::memmove(d,s,n);}
SYSV void* app_memset_chk(void* d,int c,size_t n,size_t room){if(n>room)fortify_fail("memset: prevented write past the end of the buffer");return std::memset(d,c,n);}
SYSV size_t app_strlen_chk(const char* s,size_t room){const size_t n=strnlen(s,room);if(n>=room)fortify_fail("strlen: prevented read past the end of the buffer");return n;}
SYSV char* app_strcpy_chk(char* d,const char* s,size_t room){const size_t n=std::strlen(s);if(n>=room)fortify_fail("strcpy: prevented write past the end of the buffer");return static_cast<char*>(std::memcpy(d,s,n+1));}
SYSV const char* app_strchr_chk(const char* s,int c,size_t room){
    for(size_t i=0;;++i){if(i>=room)fortify_fail("strchr: prevented read past the end of the buffer");if(s[i]==static_cast<char>(c))return s+i;if(!s[i])return nullptr;}
}
SYSV long app_read_chk(int fd,void* buffer,size_t count,size_t room){if(count>room)fortify_fail("read: prevented write past the end of the buffer");return app_read(fd,buffer,count);}
SYSV long app_write_chk(int fd,const void* buffer,size_t count,size_t room){if(count>room)fortify_fail("write: prevented read past the end of the buffer");return app_write(fd,buffer,count);}
SYSV int app_vsnprintf_chk(char* buffer,size_t size,int,size_t room,const char* fmt,SysVaList* ap){
    if(size>room)fortify_fail("vsnprintf: prevented write past the end of the buffer");return app_vsnprintf(buffer,size,fmt,ap);
}
SYSV int app_vsprintf_chk(char* buffer,int,size_t room,const char* fmt,SysVaList* ap){
    const int n=app_vsnprintf(buffer,room,fmt,ap);if(n<0 || static_cast<size_t>(n)>=room)fortify_fail("vsprintf: prevented write past the end of the buffer");return n;
}
SYSV int app_cxa_atexit(void*,void*,void*){return 0;}  // libraries stay loaded for the process
// fork handlers: the app process never forks (no zygote), so none ever run.
SYSV int app_register_atfork(void*,void*,void*,void*){return 0;}
SYSV void app_cxa_finalize(void*){}
SYSV int app_getpid(){return static_cast<int>(GetCurrentProcessId());}
SYSV int app_gettid(){return static_cast<int>(GetCurrentThreadId());}
SYSV long app_sysconf(int name) {
    long long value=-1;return adr_sysconf::query(name,&value)?static_cast<long>(value):fail_errno(kEINVAL,-1L);
}
struct LinuxTimespec {long tv_sec;long tv_nsec;};
SYSV int app_clock_gettime(int clock,LinuxTimespec* ts) {
    if(!ts)return fail_errno(kEFAULT,-1);
    if(clock==0) {  // CLOCK_REALTIME
        FILETIME ft;GetSystemTimePreciseAsFileTime(&ft);
        const uint64_t t=((static_cast<uint64_t>(ft.dwHighDateTime)<<32)|ft.dwLowDateTime)-116444736000000000ULL;
        ts->tv_sec=static_cast<long>(t/10000000);ts->tv_nsec=static_cast<long>((t%10000000)*100);return 0;
    }
    LARGE_INTEGER f,c;QueryPerformanceFrequency(&f);QueryPerformanceCounter(&c);
    ts->tv_sec=static_cast<long>(c.QuadPart/f.QuadPart);ts->tv_nsec=static_cast<long>((c.QuadPart%f.QuadPart)*1000000000LL/f.QuadPart);return 0;
}
SYSV int app_nanosleep(const LinuxTimespec* ts,LinuxTimespec*){if(ts)Sleep(static_cast<DWORD>(ts->tv_sec*1000+ts->tv_nsec/1000000));return 0;}
SYSV int app_usleep(unsigned us){Sleep(us/1000);return 0;}
SYSV unsigned app_sleep(unsigned s){Sleep(s*1000);return 0;}
SYSV long app_time(long* out){LinuxTimespec ts{};app_clock_gettime(0,&ts);if(out)*out=ts.tv_sec;return ts.tv_sec;}
// The app's environment (guest_environment.hpp), never the Windows process's.
SYSV char* app_getenv(const char* name){return const_cast<char*>(adr_guest_environment::find(AndroDosArtVmGuestEnviron(),name));}
char** app_environ=AndroDosArtVmGuestEnviron();
SYSV int app_sched_yield(){SwitchToThread();return 0;}

// ---------------------------------------------------------------- stdio ----
// bionic's FILE is opaque (152 bytes on LP64); __sF holds stdin/stdout/stderr.
// Other streams are this module's objects.
struct alignas(16) BionicFile {unsigned char bytes[152];};
struct Stream {int fd=-1;bool std=false;int ungot=-1;bool error=false,eof=false;};
}
extern "C" BionicFile adr_sF[3]={};
namespace {
Stream std_streams[3]={{0,true},{1,true},{2,true}};
Stream* stream_of(void* file) {
    auto* p=static_cast<unsigned char*>(file);auto* base=reinterpret_cast<unsigned char*>(adr_sF);
    if(p>=base && p<base+sizeof(adr_sF))return &std_streams[(p-base)/sizeof(BionicFile)];
    return static_cast<Stream*>(file);
}
SYSV size_t app_fwrite(const void* data,size_t size,size_t count,void* file) {
    Stream* s=stream_of(file);if(!s || !size || !count)return 0;
    const long n=app_write(s->std?(s->fd==1?1:2):s->fd,data,size*count);
    if(n<0){s->error=true;return 0;}
    return static_cast<size_t>(n)/size;
}
SYSV int app_fputc(int c,void* file){unsigned char b=static_cast<unsigned char>(c);return app_fwrite(&b,1,1,file)==1?c:-1;}
SYSV int app_fputs(const char* text,void* file){return app_fwrite(text,1,std::strlen(text),file)?1:-1;}
SYSV int app_fflush(void*){std::fflush(stderr);return 0;}
SYSV size_t app_fread(void* data,size_t size,size_t count,void* file) {
    Stream* s=stream_of(file);if(!s || !size || !count || s->std)return 0;
    unsigned char* out=static_cast<unsigned char*>(data);size_t want=size*count,done=0;
    if(s->ungot>=0){out[0]=static_cast<unsigned char>(s->ungot);s->ungot=-1;done=1;}
    while(done<want){const long n=app_read(s->fd,out+done,want-done);if(n<=0){if(n==0)s->eof=true;else s->error=true;break;}done+=static_cast<size_t>(n);}
    return done/size;
}
SYSV int app_getc(void* file){unsigned char b;return app_fread(&b,1,1,file)==1?b:-1;}
SYSV int app_ungetc(int c,void* file){Stream* s=stream_of(file);if(!s || c<0)return -1;s->ungot=c&0xff;s->eof=false;return c;}
SYSV void* app_fopen(const char* path,const char* mode) {
    int flags=0;
    if(mode && mode[0]=='r')flags=(std::strchr(mode,'+')?kO_RDWR:0);
    else if(mode && mode[0]=='w')flags=(std::strchr(mode,'+')?kO_RDWR:kO_WRONLY)|kO_CREAT|kO_TRUNC;
    else if(mode && mode[0]=='a')flags=(std::strchr(mode,'+')?kO_RDWR:kO_WRONLY)|kO_CREAT|kO_APPEND;
    else return fail_errno(kEINVAL,static_cast<void*>(nullptr));
    const int fd=app_open(path,flags,0666);if(fd<0)return nullptr;
    auto* s=new Stream;s->fd=fd;return s;
}
SYSV void* app_fdopen(int fd,const char*){if(!file_of(fd))return fail_errno(kEBADF,static_cast<void*>(nullptr));auto* s=new Stream;s->fd=fd;return s;}
SYSV int app_fclose(void* file){Stream* s=stream_of(file);if(!s)return -1;if(s->std)return 0;const int r=app_close(s->fd);delete s;return r;}
SYSV int app_fileno(void* file){Stream* s=stream_of(file);return s?s->fd:-1;}
SYSV int app_fseeko(void* file,long offset,int whence){Stream* s=stream_of(file);if(!s || s->std)return fail_errno(kESPIPE,-1);s->ungot=-1;s->eof=false;return app_lseek(s->fd,offset,whence)<0?-1:0;}
SYSV long app_ftello(void* file){Stream* s=stream_of(file);if(!s || s->std)return fail_errno(kESPIPE,-1L);return app_lseek(s->fd,0,1)-(s->ungot>=0?1:0);}
SYSV void app_setbuf(void*,char*){}
SYSV int app_isatty(int fd){return fd>=0 && fd<=2?1:0;}

// --------------------------------------------------- locale and wide text ----
// Android's wchar_t is 32 bits (Windows' is 16): wide text here is char32_t.
// The C locale is UTF-8, as on Android; locale handles are one C locale.
using wchar32=uint32_t;
struct Lconv {const char* decimal_point;const char* thousands_sep;const char* grouping;const char* int_curr_symbol;const char* currency_symbol;
    const char* mon_decimal_point;const char* mon_thousands_sep;const char* mon_grouping;const char* positive_sign;const char* negative_sign;
    char int_frac_digits,frac_digits,p_cs_precedes,p_sep_by_space,n_cs_precedes,n_sep_by_space,p_sign_posn,n_sign_posn,
    int_p_cs_precedes,int_p_sep_by_space,int_n_cs_precedes,int_n_sep_by_space,int_p_sign_posn,int_n_sign_posn;};
Lconv c_lconv={".","","","","","","","","","",127,127,127,127,127,127,127,127,127,127,127,127,127,127};
int c_locale_object=1;
SYSV void* app_newlocale(int,const char*,void*){return &c_locale_object;}
SYSV void app_freelocale(void*){}
SYSV void* app_uselocale(void*){return &c_locale_object;}
SYSV const char* app_setlocale(int,const char*){return "C.UTF-8";}
SYSV Lconv* app_localeconv(){return &c_lconv;}
SYSV size_t app_mb_cur_max(){return 4;}
SYSV size_t app_wcslen(const wchar32* s){size_t n=0;while(s[n])++n;return n;}
SYSV const wchar32* app_wmemchr(const wchar32* s,wchar32 c,size_t n){for(size_t i=0;i<n;++i)if(s[i]==c)return s+i;return nullptr;}
SYSV int app_wmemcmp(const wchar32* a,const wchar32* b,size_t n){for(size_t i=0;i<n;++i)if(a[i]!=b[i])return a[i]<b[i]?-1:1;return 0;}
// UTF-8 <-> UTF-32 (mbstate unused: whole sequences only).
size_t utf8_encode(wchar32 c,char* out) {
    if(c<0x80){out[0]=static_cast<char>(c);return 1;}
    if(c<0x800){out[0]=static_cast<char>(0xc0|(c>>6));out[1]=static_cast<char>(0x80|(c&0x3f));return 2;}
    if(c<0x10000){out[0]=static_cast<char>(0xe0|(c>>12));out[1]=static_cast<char>(0x80|((c>>6)&0x3f));out[2]=static_cast<char>(0x80|(c&0x3f));return 3;}
    if(c<0x110000){out[0]=static_cast<char>(0xf0|(c>>18));out[1]=static_cast<char>(0x80|((c>>12)&0x3f));out[2]=static_cast<char>(0x80|((c>>6)&0x3f));out[3]=static_cast<char>(0x80|(c&0x3f));return 4;}
    return static_cast<size_t>(-1);
}
size_t utf8_decode(const char* s,size_t n,wchar32* out) {
    if(!n)return static_cast<size_t>(-2);
    const auto* u=reinterpret_cast<const unsigned char*>(s);
    size_t len=u[0]<0x80?1:(u[0]>>5)==6?2:(u[0]>>4)==14?3:(u[0]>>3)==30?4:0;
    if(!len)return static_cast<size_t>(-1);
    if(n<len)return static_cast<size_t>(-2);
    wchar32 c=len==1?u[0]:len==2?(u[0]&0x1f):len==3?(u[0]&0x0f):(u[0]&0x07);
    for(size_t i=1;i<len;++i){if((u[i]&0xc0)!=0x80)return static_cast<size_t>(-1);c=(c<<6)|(u[i]&0x3f);}
    if(out)*out=c;
    return c?len:0;
}
SYSV size_t app_wcrtomb(char* out,wchar32 c,void*){char tmp[4];if(!out)return 1;const size_t n=utf8_encode(c,tmp);if(n==static_cast<size_t>(-1)){app_errno=84;return n;}std::memcpy(out,tmp,n);return n;}
SYSV size_t app_mbrtowc(wchar32* out,const char* s,size_t n,void*){if(!s)return 0;const size_t r=utf8_decode(s,n,out);if(r==static_cast<size_t>(-1))app_errno=84;return r;}
SYSV size_t app_mbrlen(const char* s,size_t n,void*){return app_mbrtowc(nullptr,s,n,nullptr);}
SYSV int app_mbtowc(wchar32* out,const char* s,size_t n){if(!s)return 0;const size_t r=utf8_decode(s,n,out);return r>4?-1:static_cast<int>(r);}
SYSV wchar32 app_btowc(int c){return c>=0 && c<0x80?static_cast<wchar32>(c):0xffffffffu;}
SYSV int app_wctob(wchar32 c){return c<0x80?static_cast<int>(c):-1;}
SYSV size_t app_mbsnrtowcs(wchar32* out,const char** src,size_t nms,size_t len,void*) {
    const char* s=*src;size_t written=0,used=0;
    while(used<nms && (!out || written<len)) {
        wchar32 c;const size_t r=utf8_decode(s+used,nms-used,&c);
        if(r==static_cast<size_t>(-1)){app_errno=84;*src=s+used;return r;}
        if(r==static_cast<size_t>(-2))break;
        if(out)out[written]=c;
        if(r==0){if(out)*src=nullptr;return written;}
        used+=r;++written;
    }
    if(out)*src=s+used;return written;
}
SYSV size_t app_mbsrtowcs(wchar32* out,const char** src,size_t len,void* st){return app_mbsnrtowcs(out,src,static_cast<size_t>(-1)>>1,len,st);}
SYSV size_t app_wcsnrtombs(char* out,const wchar32** src,size_t nwc,size_t len,void*) {
    const wchar32* s=*src;size_t written=0;
    for(size_t i=0;i<nwc;++i) {
        char tmp[4];const size_t n=utf8_encode(s[i],tmp);
        if(n==static_cast<size_t>(-1)){app_errno=84;*src=s+i;return n;}
        if(out && written+n>len){*src=s+i;return written;}
        if(out)std::memcpy(out+written,tmp,n);
        if(!s[i]){if(out)*src=nullptr;return written;}
        written+=n;
    }
    if(out)*src=s+nwc;return written;
}
// Beyond ASCII: the C runtime's classification of the BMP (UTF-16 units).
bool w_alpha(wchar32 c){return c<0x80?((c|32)-'a'<26):(c<=0xffff && std::iswalpha(static_cast<wint_t>(c)));}
SYSV int app_iswalpha_l(wchar32 c,void*){return w_alpha(c);}
SYSV int app_iswdigit_l(wchar32 c,void*){return c-'0'<10;}
SYSV int app_iswxdigit_l(wchar32 c,void*){return c-'0'<10 || (c|32)-'a'<6;}
SYSV int app_iswspace_l(wchar32 c,void*){return c==' ' || (c>=9 && c<=13) || c==0x85 || c==0xa0 || c==0x2028 || c==0x2029;}
SYSV int app_iswblank_l(wchar32 c,void*){return c==' ' || c=='\t';}
SYSV int app_iswcntrl_l(wchar32 c,void*){return c<0x20 || (c>=0x7f && c<0xa0);}
SYSV int app_iswupper_l(wchar32 c,void*){return c<0x80?c-'A'<26:(c<=0xffff && std::iswupper(static_cast<wint_t>(c)));}
SYSV int app_iswlower_l(wchar32 c,void*){return c<0x80?c-'a'<26:(c<=0xffff && std::iswlower(static_cast<wint_t>(c)));}
SYSV int app_iswprint_l(wchar32 c,void*){return c>=0x20 && !(c>=0x7f && c<0xa0);}
SYSV int app_iswpunct_l(wchar32 c,void*){return app_iswprint_l(c,nullptr) && c!=' ' && !w_alpha(c) && c-'0'>=10;}
SYSV wchar32 app_towlower_l(wchar32 c,void*){if(c<0x80)return c-'A'<26?c+32:c;return c<=0xffff?static_cast<wchar32>(std::towlower(static_cast<wint_t>(c))):c;}
SYSV wchar32 app_towupper_l(wchar32 c,void*){if(c<0x80)return c-'a'<26?c-32:c;return c<=0xffff?static_cast<wchar32>(std::towupper(static_cast<wint_t>(c))):c;}
SYSV int app_strcoll_l(const char* a,const char* b,void*){return std::strcmp(a,b);}
SYSV size_t app_strxfrm_l(char* d,const char* s,size_t n,void*){const size_t len=std::strlen(s);if(n){std::strncpy(d,s,n);if(len>=n)d[n-1]='\0';}return len;}
SYSV int app_wcscoll_l(const wchar32* a,const wchar32* b,void*){while(*a && *a==*b){++a;++b;}return *a<*b?-1:*a>*b?1:0;}
SYSV size_t app_wcsxfrm_l(wchar32* d,const wchar32* s,size_t n,void*){const size_t len=app_wcslen(s);for(size_t i=0;i<n;++i){d[i]=i<len?s[i]:0;}if(n && len>=n)d[n-1]=0;return len;}
SYSV double app_strtod(const char* s,char** e){return std::strtod(s,e);}
SYSV float app_strtof(const char* s,char** e){return std::strtof(s,e);}
SYSV long long app_strtoll(const char* s,char** e,int b){return std::strtoll(s,e,b);}
SYSV unsigned long long app_strtoull(const char* s,char** e,int b){return std::strtoull(s,e,b);}
SYSV long long app_strtoll_l(const char* s,char** e,int b,void*){return std::strtoll(s,e,b);}
SYSV unsigned long long app_strtoull_l(const char* s,char** e,int b,void*){return std::strtoull(s,e,b);}
// bionic's error messages (libc/private/bionic_errdefs.h, by Linux errno);
// numbers without one read "Unknown error N", as in bionic.
const char* const kErrorMessages[]={
    "Success","Operation not permitted","No such file or directory","No such process","Interrupted system call","I/O error",
    "No such device or address","Argument list too long","Exec format error","Bad file descriptor","No child processes","Try again",
    "Out of memory","Permission denied","Bad address","Block device required","Device or resource busy","File exists","Cross-device link",
    "No such device","Not a directory","Is a directory","Invalid argument","File table overflow","Too many open files",
    "Inappropriate ioctl for device","Text file busy","File too large","No space left on device","Illegal seek","Read-only file system",
    "Too many links","Broken pipe","Math argument out of domain of func","Math result not representable","Resource deadlock would occur",
    "File name too long","No record locks available","Function not implemented","Directory not empty","Too many symbolic links encountered","",
    "No message of desired type","Identifier removed","Channel number out of range","Level 2 not synchronized","Level 3 halted","Level 3 reset",
    "Link number out of range","Protocol driver not attached","No CSI structure available","Level 2 halted","Invalid exchange",
    "Invalid request descriptor","Exchange full","No anode","Invalid request code","Invalid slot","","Bad font file format",
    "Device not a stream","No data available","Timer expired","Out of streams resources","Machine is not on the network",
    "Package not installed","Object is remote","Link has been severed","Advertise error","Srmount error","Communication error on send",
    "Protocol error","Multihop attempted","RFS specific error","Not a data message","Value too large for defined data type",
    "Name not unique on network","File descriptor in bad state","Remote address changed","Can not access a needed shared library",
    "Accessing a corrupted shared library",".lib section in a.out corrupted","Attempting to link in too many shared libraries",
    "Cannot exec a shared library directly","Illegal byte sequence","Interrupted system call should be restarted","Streams pipe error",
    "Too many users","Socket operation on non-socket","Destination address required","Message too long","Protocol wrong type for socket",
    "Protocol not available","Protocol not supported","Socket type not supported","Operation not supported on transport endpoint",
    "Protocol family not supported","Address family not supported by protocol","Address already in use","Cannot assign requested address",
    "Network is down","Network is unreachable","Network dropped connection because of reset","Software caused connection abort",
    "Connection reset by peer","No buffer space available","Transport endpoint is already connected","Transport endpoint is not connected",
    "Cannot send after transport endpoint shutdown","Too many references: cannot splice","Connection timed out","Connection refused",
    "Host is down","No route to host","Operation already in progress","Operation now in progress","Stale NFS file handle",
    "Structure needs cleaning","Not a XENIX named type file","No XENIX semaphores available","Is a named type file","Remote I/O error",
    "Quota exceeded","No medium found","Wrong medium type","Operation Canceled","Required key not available","Key has expired",
    "Key has been revoked","Key was rejected by service","Owner died","State not recoverable","Operation not possible due to RF-kill",
    "Memory page has hardware error"};
const char* error_message(int code){return code>=0 && code<static_cast<int>(sizeof(kErrorMessages)/sizeof(kErrorMessages[0])) && *kErrorMessages[code]?kErrorMessages[code]:nullptr;}
SYSV int app_strerror_r(int code,char* buffer,size_t size) {
    if(!buffer || !size)return kERANGE;
    const char* message=error_message(code);
    const int n=message?std::snprintf(buffer,size,"%s",message):std::snprintf(buffer,size,"Unknown error %d",code);
    return n>=0 && static_cast<size_t>(n)<size?0:kERANGE;
}
SYSV char* app_strerror(int code) {
    if(const char* message=error_message(code))return const_cast<char*>(message);
    thread_local char unknown[32];std::snprintf(unknown,sizeof unknown,"Unknown error %d",code);return unknown;
}
SYSV void app_android_set_abort_message(const char* m){if(m){std::fprintf(stderr,"ANDRODOS_APP_NATIVE abort message: %s\n",m);std::fflush(stderr);}}
SYSV int app_cxa_thread_atexit_impl(SysVDestructor destructor,void* object,void*) {
    ThreadExit* state=thread_exit_state();if(!state)return -1;
    state->thread_locals.emplace_back(destructor,object);return 0;
}
SYSV void* app_getcwd(char* buffer,size_t size){if(!buffer || size<2)return fail_errno(kERANGE,static_cast<void*>(nullptr));std::strcpy(buffer,"/");return buffer;}
// struct stat of bionic x86-64 (the kernel's): 144 bytes.
struct LinuxStat {uint64_t dev,ino,nlink;uint32_t mode,uid,gid,pad0;uint64_t rdev;int64_t size,blksize,blocks;LinuxTimespec atime,mtime,ctime;int64_t unused[3];};
void fill_stat(const BY_HANDLE_FILE_INFORMATION& info,LinuxStat* out) {
    std::memset(out,0,sizeof(*out));
    out->mode=(info.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)?0040700:0100600;out->nlink=info.nNumberOfLinks;
    out->size=static_cast<int64_t>((static_cast<uint64_t>(info.nFileSizeHigh)<<32)|info.nFileSizeLow);
    out->blksize=4096;out->blocks=(out->size+511)/512;
    out->ino=(static_cast<uint64_t>(info.nFileIndexHigh)<<32)|info.nFileIndexLow;out->dev=info.dwVolumeSerialNumber;
    auto conv=[](FILETIME f){const uint64_t t=((static_cast<uint64_t>(f.dwHighDateTime)<<32)|f.dwLowDateTime)-116444736000000000ULL;
        return LinuxTimespec{static_cast<long>(t/10000000),static_cast<long>((t%10000000)*100)};};
    out->atime=conv(info.ftLastAccessTime);out->mtime=conv(info.ftLastWriteTime);out->ctime=conv(info.ftLastWriteTime);
}
SYSV int app_fstat(int fd,LinuxStat* out) {
    auto file=file_of(fd);if(!file)return fail_errno(kEBADF,-1);
    BY_HANDLE_FILE_INFORMATION info{};if(!GetFileInformationByHandle(file->handle,&info))return fail_errno(kEIO,-1);
    fill_stat(info,out);return 0;
}
SYSV int app_stat(const char* path,LinuxStat* out) {
    std::wstring wide;if(!guest_path(path,wide))return fail_errno(kENOENT,-1);
    HANDLE h=CreateFileW(wide.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(h==INVALID_HANDLE_VALUE)return fail_errno(linux_error(GetLastError()),-1);
    BY_HANDLE_FILE_INFORMATION info{};const bool ok=GetFileInformationByHandle(h,&info);CloseHandle(h);
    if(!ok)return fail_errno(kEIO,-1);
    fill_stat(info,out);return 0;
}
// syscall(): futex (wait/wake on WaitOnAddress), gettid, getrandom.
SYSV long app_syscall(long number,long a1,long a2,long a3,long a4,long,long) {
    switch(number) {
    case 186:return static_cast<long>(GetCurrentThreadId());  // gettid
    case 202:{  // futex
        auto* word=reinterpret_cast<volatile int32_t*>(a1);const int op=static_cast<int>(a2)&0x7f;
        if(op==0 || op==9) {  // FUTEX_WAIT(_BITSET)
            int32_t expected=static_cast<int32_t>(a3);DWORD ms=INFINITE;
            if(a4){const auto* ts=reinterpret_cast<const LinuxTimespec*>(a4);ms=static_cast<DWORD>(ts->tv_sec*1000+ts->tv_nsec/1000000);}
            if(*word!=expected)return fail_errno(kEAGAIN,-1L);
            if(!WaitOnAddress(const_cast<int32_t*>(word),&expected,sizeof(expected),ms))return fail_errno(kETIMEDOUT,-1L);
            return 0;
        }
        if(op==1 || op==10){if(a3==1)WakeByAddressSingle(const_cast<int32_t*>(word));else WakeByAddressAll(const_cast<int32_t*>(word));return static_cast<long>(a3);}
        return fail_errno(kENOSYS,-1L);}
    case 318:{  // getrandom
        auto* out=reinterpret_cast<unsigned char*>(a1);for(long i=0;i<a2;++i){unsigned v;rand_s(&v);out[i]=static_cast<unsigned char>(v);}return a2;}
    default:return fail_errno(kENOSYS,-1L);
    }
}
// More of pthreads: rwlocks over SRW locks, mutex attributes (recursive
// mutexes are what CRITICAL_SECTION is), timed condition waits.
struct RwLock {SRWLOCK lock=SRWLOCK_INIT;std::atomic<bool> exclusive{false};};
SYSV int app_rwlock_rdlock(void* l){AcquireSRWLockShared(&lazy<RwLock>(l)->lock);return 0;}
SYSV int app_rwlock_wrlock(void* l){auto* r=lazy<RwLock>(l);AcquireSRWLockExclusive(&r->lock);r->exclusive=true;return 0;}
SYSV int app_rwlock_unlock(void* l){auto* r=lazy<RwLock>(l);if(r->exclusive.exchange(false))ReleaseSRWLockExclusive(&r->lock);else ReleaseSRWLockShared(&r->lock);return 0;}
SYSV int app_rwlock_init(void* l,const void*){std::memset(l,0,56);return 0;}
SYSV int app_mutexattr_ok(void*,...){return 0;}
SYSV int app_cond_timedwait(void* c,void* m,const LinuxTimespec* abstime) {
    DWORD ms=INFINITE;
    if(abstime){LinuxTimespec now{};app_clock_gettime(0,&now);const long long d=(abstime->tv_sec-now.tv_sec)*1000LL+(abstime->tv_nsec-now.tv_nsec)/1000000;ms=d<=0?0:static_cast<DWORD>(d);}
    return SleepConditionVariableCS(&lazy<Condition>(c)->variable,&lazy<Mutex>(m)->section,ms)?0:kETIMEDOUT;
}
SYSV int app_vasprintf(char** out,const char* fmt,SysVaList* ap){const std::string t=format(fmt,ap);*out=static_cast<char*>(app_malloc(t.size()+1));if(!*out)return -1;std::memcpy(*out,t.c_str(),t.size()+1);return static_cast<int>(t.size());}


// --------------------------------------------------------------- loader ----
constexpr uint64_t kPage=4096;
struct Library;
std::recursive_mutex loader_lock;std::vector<std::unique_ptr<Library>> libraries;
// Libraries are read by dl_iterate_phdr from any thread; loads hold both.
std::mutex phdr_lock;
// Trivially destructible on purpose: with emulated TLS (winpthreads keys)
// a thread_local's storage can be freed before its destructor runs at
// thread exit (found with page heap: a std::string here was destroyed from
// freed memory, corrupting the heap).
thread_local char loader_error[1024];
void set_loader_error(const std::string& message){std::snprintf(loader_error,sizeof loader_error,"%s",message.c_str());}
struct Library {
    std::string name;std::wstring directory;
    unsigned char* base=nullptr;size_t span=0;uint64_t min_vaddr=0;
    const Elf64_Sym* symtab=nullptr;const char* strtab=nullptr;size_t symbols=0;
    std::vector<std::string> needed;std::vector<Library*> dependencies;
    uint64_t* canary=nullptr;
    const Elf64_Phdr* phdr=nullptr;uint16_t phnum=0;  // the program headers in the image (dl_iterate_phdr)
    std::vector<std::string> stubbed;                  // imports bound to the loud stub
    bool absent=false;                                 // it links a device library that is not here
    bool system=false;                                 // from /system/lib64
    bool tls_in_teb=false;                             // libc.so: its TLS block is a TEB slot (arm64: a static TLS block)
    uint64_t tls_offset=0;                             // arm64 libc.so: the block's offset from the thread pointer
    bool arm64=false;                                  // translated code (guest_arm64.hpp)
    bool arm32=false;                                  // 32-bit ARM code (guest_arm32.hpp): symtab and phdr are copies with 64-bit fields
    const Elf32_Phdr* phdr32=nullptr;uint32_t exidx=0,exidx_count=0;  // its own program headers and unwind table, in the image
    bool android=false;                                // DT_NEEDED libandroid.so (this module's subset)
    bool jnigraphics=false;                            // DT_NEEDED libjnigraphics.so (this module's subset)
    bool gl=false;                                     // DT_NEEDED libEGL.so or libGLESv*.so (the resource module's app GL layer)
    bool sles=false;                                   // DT_NEEDED libOpenSLES.so (the resource module's subset)
    bool vulkan=false;                                 // DT_NEEDED libvulkan.so (the loader without a driver, below)
    std::vector<const void*> ndk;                      // DT_NEEDED libraries of ndk_symbols.h (AndroDosNdkLibrary)
    size_t tls_module=0;                               // an app library's ELF TLS: its dynamic TLS module ID (original mode)
    struct Ifunc {uint64_t* where;uint64_t resolver;int64_t addend;};
    std::vector<Ifunc> ifuncs;                         // resolved after the other relocations
    struct CodePatch {unsigned char* at;unsigned char length;unsigned char original[16],patched[16];};
    std::vector<CodePatch> patches;                    // what rewrite_code changed, ascending (original mode)
    size_t stubs_used=0;                               // of the stub area, whole pages
    uint64_t eh=0,eh_size=0;                           // PT_GNU_EH_FRAME
};
}
extern "C" {
// Each import name of the NDK system libraries to its implementation.
struct ImportEntry {const char* name;void* address;};
}
namespace {
// dl_iterate_phdr over the app's loaded libraries (bionic's dl_phdr_info);
// the C++ unwinder finds each library's PT_GNU_EH_FRAME through it.
struct DlPhdrInfo {uint64_t addr;const char* name;const Elf64_Phdr* phdr;uint16_t phnum;unsigned long long adds,subs;size_t tls_modid;void* tls_data;};
using PhdrCallback=int (SYSV*)(DlPhdrInfo*,size_t,void*);
SYSV int app_dl_iterate_phdr(PhdrCallback callback,void* data) {
    std::vector<DlPhdrInfo> infos;
    {std::lock_guard<std::mutex> guard(phdr_lock);
     for(const auto& library:libraries)if(library->phdr)
        infos.push_back({reinterpret_cast<uint64_t>(library->base)-library->min_vaddr,library->name.c_str(),library->arm32?reinterpret_cast<const Elf64_Phdr*>(library->phdr32):library->phdr,library->phnum,1,0,library->tls_module,nullptr});}
    for(auto& info:infos)if(const int r=callback(&info,sizeof(info),data))return r;
    return 0;
}
#define ENTRY(name,function) {name,reinterpret_cast<void*>(&function)}
const ImportEntry kImports[]={
    ENTRY("open",app_open),ENTRY("open64",app_open),ENTRY("__open_2",app_open),ENTRY("openat",app_openat),ENTRY("close",app_close),
    ENTRY("read",app_read),ENTRY("__read_chk",app_read_chk),ENTRY("write",app_write),ENTRY("__write_chk",app_write_chk),
    ENTRY("lseek",app_lseek),ENTRY("lseek64",app_lseek),ENTRY("unlink",app_unlink),ENTRY("mkdir",app_mkdir),ENTRY("access",app_access),
    ENTRY("fsync",app_fsync),ENTRY("fdatasync",app_fsync),
    ENTRY("mmap",app_mmap),ENTRY("mmap64",app_mmap),ENTRY("munmap",app_munmap),ENTRY("mprotect",app_mprotect),
    ENTRY("malloc",app_malloc),ENTRY("free",app_free),ENTRY("calloc",app_calloc),ENTRY("realloc",app_realloc),
    ENTRY("posix_memalign",app_posix_memalign),ENTRY("memalign",app_memalign),
    ENTRY("memcpy",app_memcpy),ENTRY("__memcpy_chk",app_memcpy_chk),ENTRY("memmove",app_memmove),ENTRY("__memmove_chk",app_memmove_chk),
    ENTRY("memset",app_memset),ENTRY("__memset_chk",app_memset_chk),ENTRY("memcmp",app_memcmp),ENTRY("memchr",app_memchr),
    ENTRY("strlen",app_strlen),ENTRY("__strlen_chk",app_strlen_chk),ENTRY("strnlen",app_strnlen),ENTRY("strcmp",app_strcmp),
    ENTRY("strncmp",app_strncmp),ENTRY("strcpy",app_strcpy),ENTRY("__strcpy_chk",app_strcpy_chk),ENTRY("strncpy",app_strncpy),
    ENTRY("strcat",app_strcat),ENTRY("strchr",app_strchr),ENTRY("__strchr_chk",app_strchr_chk),ENTRY("strrchr",app_strrchr),
    ENTRY("strstr",app_strstr),ENTRY("strdup",app_strdup),ENTRY("strtol",app_strtol),ENTRY("strtoul",app_strtoul),ENTRY("atoi",app_atoi),
    ENTRY("ldexp",app_ldexp),ENTRY("isnanf",app_isnanf),
    ENTRY("vsnprintf",app_vsnprintf),ENTRY("__vsnprintf_chk",app_vsnprintf_chk),ENTRY("vsprintf",app_vsprintf),ENTRY("__vsprintf_chk",app_vsprintf_chk),
    ENTRY("vprintf",app_vprintf),ENTRY("vfprintf",app_vfprintf),ENTRY("puts",app_puts),
    ENTRY("snprintf",adr_snprintf),ENTRY("sprintf",adr_sprintf),ENTRY("printf",adr_printf),ENTRY("fprintf",adr_fprintf),
    ENTRY("__android_log_print",adr_log_print),ENTRY("__android_log_vprint",app_android_log_vprint),
    ENTRY("__android_log_write",app_android_log_write),ENTRY("__android_log_assert",adr_log_assert),ENTRY("__android_log_buf_print",adr_log_buf_print),
    ENTRY("pthread_create",app_pthread_create),ENTRY("pthread_join",app_pthread_join),ENTRY("pthread_detach",app_pthread_detach),
    ENTRY("pthread_self",app_pthread_self),ENTRY("pthread_exit",app_pthread_exit),ENTRY("pthread_equal",app_pthread_equal),
    ENTRY("pthread_attr_init",app_pthread_attr_init),ENTRY("pthread_attr_destroy",app_pthread_attr_ok),
    ENTRY("pthread_attr_setdetachstate",app_pthread_attr_ok),ENTRY("pthread_attr_setstacksize",app_pthread_attr_ok),
    ENTRY("pthread_mutex_init",app_mutex_init),ENTRY("pthread_mutex_lock",app_mutex_lock),ENTRY("pthread_mutex_trylock",app_mutex_trylock),
    ENTRY("pthread_mutex_unlock",app_mutex_unlock),ENTRY("pthread_mutex_destroy",app_mutex_destroy),
    ENTRY("pthread_cond_init",app_cond_init),ENTRY("pthread_cond_wait",app_cond_wait),ENTRY("pthread_cond_signal",app_cond_signal),
    ENTRY("pthread_cond_broadcast",app_cond_broadcast),ENTRY("pthread_cond_destroy",app_cond_destroy),
    ENTRY("pthread_once",app_pthread_once),ENTRY("pthread_key_create",app_key_create),ENTRY("pthread_key_delete",app_key_delete),
    ENTRY("pthread_getspecific",app_getspecific),ENTRY("pthread_setspecific",app_setspecific),
    ENTRY("__errno",app_errno_location),ENTRY("abort",app_abort),ENTRY("__stack_chk_fail",app_stack_chk_fail),
    ENTRY("__cxa_atexit",app_cxa_atexit),ENTRY("__register_atfork",app_register_atfork),ENTRY("pthread_atfork",app_register_atfork),ENTRY("__cxa_finalize",app_cxa_finalize),
    ENTRY("getpid",app_getpid),ENTRY("gettid",app_gettid),ENTRY("sysconf",app_sysconf),ENTRY("clock_gettime",app_clock_gettime),
    ENTRY("nanosleep",app_nanosleep),ENTRY("usleep",app_usleep),ENTRY("sleep",app_sleep),ENTRY("time",app_time),
    ENTRY("getenv",app_getenv),ENTRY("environ",app_environ),ENTRY("sched_yield",app_sched_yield),
    ENTRY("__sF",adr_sF),ENTRY("fwrite",app_fwrite),ENTRY("fputc",app_fputc),ENTRY("fputs",app_fputs),ENTRY("fflush",app_fflush),
    ENTRY("fread",app_fread),ENTRY("getc",app_getc),ENTRY("ungetc",app_ungetc),ENTRY("fopen",app_fopen),ENTRY("fdopen",app_fdopen),
    ENTRY("fclose",app_fclose),ENTRY("fileno",app_fileno),ENTRY("fseek",app_fseeko),ENTRY("fseeko",app_fseeko),ENTRY("ftello",app_ftello),
    ENTRY("setbuf",app_setbuf),ENTRY("isatty",app_isatty),ENTRY("vasprintf",app_vasprintf),
    ENTRY("newlocale",app_newlocale),ENTRY("freelocale",app_freelocale),ENTRY("uselocale",app_uselocale),ENTRY("setlocale",app_setlocale),
    ENTRY("localeconv",app_localeconv),ENTRY("__ctype_get_mb_cur_max",app_mb_cur_max),
    ENTRY("wcslen",app_wcslen),ENTRY("wmemchr",app_wmemchr),ENTRY("wmemcmp",app_wmemcmp),ENTRY("wcrtomb",app_wcrtomb),
    ENTRY("mbrtowc",app_mbrtowc),ENTRY("mbrlen",app_mbrlen),ENTRY("mbtowc",app_mbtowc),ENTRY("btowc",app_btowc),ENTRY("wctob",app_wctob),
    ENTRY("mbsnrtowcs",app_mbsnrtowcs),ENTRY("mbsrtowcs",app_mbsrtowcs),ENTRY("wcsnrtombs",app_wcsnrtombs),
    ENTRY("iswalpha_l",app_iswalpha_l),ENTRY("iswdigit_l",app_iswdigit_l),ENTRY("iswxdigit_l",app_iswxdigit_l),ENTRY("iswspace_l",app_iswspace_l),
    ENTRY("iswblank_l",app_iswblank_l),ENTRY("iswcntrl_l",app_iswcntrl_l),ENTRY("iswupper_l",app_iswupper_l),ENTRY("iswlower_l",app_iswlower_l),
    ENTRY("iswprint_l",app_iswprint_l),ENTRY("iswpunct_l",app_iswpunct_l),ENTRY("towlower_l",app_towlower_l),ENTRY("towupper_l",app_towupper_l),
    ENTRY("strcoll_l",app_strcoll_l),ENTRY("strxfrm_l",app_strxfrm_l),ENTRY("wcscoll_l",app_wcscoll_l),ENTRY("wcsxfrm_l",app_wcsxfrm_l),
    ENTRY("strtod",app_strtod),ENTRY("strtof",app_strtof),ENTRY("strtoll",app_strtoll),ENTRY("strtoull",app_strtoull),
    ENTRY("strtoll_l",app_strtoll_l),ENTRY("strtoull_l",app_strtoull_l),ENTRY("strerror_r",app_strerror_r),ENTRY("strerror",app_strerror),
    ENTRY("android_set_abort_message",app_android_set_abort_message),ENTRY("__cxa_thread_atexit_impl",app_cxa_thread_atexit_impl),
    ENTRY("getcwd",app_getcwd),ENTRY("fstat",app_fstat),ENTRY("stat",app_stat),ENTRY("lstat",app_stat),ENTRY("syscall",app_syscall),
    ENTRY("pthread_rwlock_rdlock",app_rwlock_rdlock),ENTRY("pthread_rwlock_wrlock",app_rwlock_wrlock),ENTRY("pthread_rwlock_unlock",app_rwlock_unlock),
    ENTRY("pthread_rwlock_init",app_rwlock_init),ENTRY("pthread_rwlock_destroy",app_mutex_destroy),
    ENTRY("pthread_mutexattr_init",app_mutexattr_ok),ENTRY("pthread_mutexattr_destroy",app_mutexattr_ok),ENTRY("pthread_mutexattr_settype",app_mutexattr_ok),
    ENTRY("pthread_cond_timedwait",app_cond_timedwait),ENTRY("dl_iterate_phdr",app_dl_iterate_phdr),
};
#undef ENTRY
void* system_import(const char* name) {
    for(const auto& entry:kImports)if(std::strcmp(entry.name,name)==0)return entry.address;
    return AndroDosNdkLogSymbol(name);
}
// The NDK system libraries this module implements (the bionic subset).
// libm.so is the original from /system/lib64 when staged, else this subset;
// libz.so is only the original (load() resolves both first).
bool system_library(const std::string& name) {
    for(const char* known:{"libc.so","libm.so","libdl.so","liblog.so","libstdc++.so"})if(name==known)return true;
    return false;
}
// Android system libraries apps link (the NDK's stable ones) that AndroDos
// does not implement yet: a library that needs one fails to load, naming it,
// rather than binding its imports to stubs. libandroid.so is this module's
// subset (android_import, "libandroid.so" below); libEGL.so and the
// libGLESv*.so are the resource module's app GL layer (gl_import), when it
// is built in.
bool gl_system_library(const std::string& name) {
    for(const char* known:{"libEGL.so","libGLESv1_CM.so","libGLESv2.so","libGLESv3.so"})if(name==known)return true;
    return false;
}
bool app_gl_available();
bool opensles_available();
// libandroid.so and libnativewindow.so: this module's subset (kAndroidImports).
bool android_library(const std::string& name){return name=="libandroid.so" || name=="libnativewindow.so";}
// System libraries whose devices or services this runtime does not have. An
// app that opens one with dlopen is told that it is missing, and does without
// it. A library linked against one (DT_NEEDED: YouTube's libgoogle3.so) loads
// all the same, with the loud stub for the functions it imports from it: most
// are for a feature the app may never use.
bool absent_device_library(const std::string& name) {
    for(const char* known:{"libOpenMAXAL.so","libaaudio.so","libamidi.so","libcamera2ndk.so","libbinder_ndk.so",
            "libneuralnetworks.so","libicu.so"})if(name==known)return true;
    return false;
}
bool unavailable_system_library(const std::string& name) {
    if(gl_system_library(name))return !app_gl_available();
    if(name=="libOpenSLES.so")return !opensles_available();
    return absent_device_library(name);
}

constexpr uint32_t kTypeNone=0,kType64=1,kTypeGlobDat=6,kTypeJumpSlot=7,kTypeRelative=8,kTypeDtpmod64=16,kTypeDtpoff64=17,kTypeTpoff64=18,
    kTypeTlsdesc=36,kTypeIrelative=37;
constexpr unsigned kSttObject=1,kSttTls=6;
// The library is copied into memory, so it is opened sharing read, write and
// delete like the guest's own opens (app_open): a file the app still holds
// open for writing (SoLoader's unpacked libraries) loads as it does on Linux.
bool read_file(const std::wstring& path,std::vector<unsigned char>& data) {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    LARGE_INTEGER size{};bool okay=GetFileSizeEx(file,&size) && size.QuadPart>0 && size.QuadPart<(512LL<<20);
    if(okay) {
        data.resize(static_cast<size_t>(size.QuadPart));size_t done=0;
        while(okay && done<data.size()){DWORD n=0;okay=ReadFile(file,data.data()+done,static_cast<DWORD>(std::min<size_t>(data.size()-done,1<<24)),&n,nullptr) && n>0;done+=n;}
    }
    CloseHandle(file);return okay;
}
const Elf64_Sym* find_symbol(const Library& library,const char* name) {
    for(size_t i=1;i<library.symbols;++i) {
        const auto& s=library.symtab[i];
        if(s.st_shndx!=SHN_UNDEF && s.st_name && std::strcmp(library.strtab+s.st_name,name)==0 &&
           (ELF64_ST_BIND(s.st_info)==STB_GLOBAL || ELF64_ST_BIND(s.st_info)==STB_WEAK))return &s;
    }
    return nullptr;
}
// Symbol count from DT_HASH or DT_GNU_HASH (the dynamic symbol table's size).
size_t symbol_count(const uint32_t* hash,const uint32_t* gnu) {
    if(hash)return hash[1];
    if(!gnu)return 0;
    const uint32_t buckets=gnu[0],offset=gnu[1],bloom=gnu[2];
    const uint32_t* bucket=gnu+4+bloom*2;const uint32_t* chain=bucket+buckets;
    uint32_t last=0;for(uint32_t i=0;i<buckets;++i)last=std::max(last,bucket[i]);
    if(last<offset)return offset;
    while(!(chain[last-offset]&1))++last;
    return last+1;
}
int64_t sleb(const unsigned char*& p,const unsigned char* end,bool& okay) {
    int64_t value=0;int shift=0;unsigned char byte=0;
    do{if(p>=end || shift>=64){okay=false;return 0;}byte=*p++;value|=static_cast<int64_t>(byte&0x7f)<<shift;shift+=7;}while(byte&0x80);
    if(shift<64 && (byte&0x40))value|=-(static_cast<int64_t>(1)<<shift);
    return value;
}
// Rewrites "op reg, %fs:0x28" (REX.W prefixed, absolute disp32 through SIB)
// to the same operation on [rip+canary], NOP-padded to the same length.
// Other %fs-relative absolute accesses (bionic's thread pointer at %fs:0
// and TLS slots): counted and reported, not rewritten (NDK-HOST.md).
size_t count_fs_other(const unsigned char* code,size_t size) {
    size_t count=0;
    for(size_t i=0;i+9<=size;++i) {
        const unsigned char* p=code+i;
        if(p[0]!=0x64 || (p[1]&0xf0)!=0x40 || (p[3]&0xc7)!=0x04 || p[4]!=0x25)continue;
        uint32_t disp;std::memcpy(&disp,p+5,4);
        if(disp!=0x28)++count;
    }
    return count;
}
size_t rewrite_canary(unsigned char* code,size_t size,uint64_t* canary) {
    size_t count=0;
    for(size_t i=0;i+9<=size;++i) {
        unsigned char* p=code+i;
        if(p[0]!=0x64 || (p[1]&0xf8)!=0x48)continue;
        const unsigned char op=p[2],modrm=p[3];
        const bool known=op==0x8b || op==0x2b || op==0x33 || op==0x3b || op==0x03 || op==0x23 || op==0x0b || op==0x89;
        if(!known || (modrm&0xc7)!=0x04 || p[4]!=0x25 || p[5]!=0x28 || p[6] || p[7] || p[8])continue;
        if(op==0x89)continue;  // a store to the canary slot is not rewritten
        const int64_t rel=reinterpret_cast<int64_t>(canary)-reinterpret_cast<int64_t>(p+9);
        if(rel<INT32_MIN || rel>INT32_MAX)continue;
        const unsigned char rex=p[1];const int32_t r=static_cast<int32_t>(rel);
        p[0]=0x90;p[1]=0x90;p[2]=rex;p[3]=op;p[4]=static_cast<unsigned char>((modrm&0x38)|0x05);std::memcpy(p+5,&r,4);
        ++count;i+=8;
    }
    return count;
}
Library* load(const std::wstring& path,const std::wstring& directory,const std::string& name,int depth,const struct Place* place=nullptr);
bool fail_load(const std::string& message){set_loader_error(message);return false;}
thread_local bool missing_imports=false;
void* emit_thunk(const unsigned char* code,size_t size);
// An import with no implementation: the loud stub. Calling it stops the
// process with the function's name (never a silent result).
SYSV void adr_missing_called(const char* name) {
    std::fprintf(stderr,"ANDRODOS_APP_NATIVE unimplemented function called: %s\n",name);std::fflush(stderr);
    TerminateProcess(GetCurrentProcess(),134);
}
bool arm_mode();
bool arm32_mode();
void* arm32_import(const char* name);  // app_native_arm32.inc: a host function for 32-bit code
namespace ndk32 {void* for_library(const char* name,void* host);}  // ndk_arm32.inc
// The address of a function of the host as the app's code can call it.
void* for_app(const char* name,void* host){return host && arm32_mode()?ndk32::for_library(name,host):host;}
bool arm_tls_placed=false;  // arm64 libc.so's TLS block has its place: threads may attach
void* missing_stub(const char* name) {
    const char* kept=_strdup(name);
    if(arm_mode())return reinterpret_cast<void*>(adr_arm64::guest_function([](adr_arm64::State&,uint64_t data){adr_missing_called(reinterpret_cast<const char*>(data));},reinterpret_cast<uint64_t>(kept)));
    if(arm32_mode())return reinterpret_cast<void*>(static_cast<uintptr_t>(adr_arm32::guest_function([](adr_arm32::State&,uint64_t data){adr_missing_called(reinterpret_cast<const char*>(data));},reinterpret_cast<uint64_t>(kept))));
    unsigned char code[23]={0x48,0xbf,0,0,0,0,0,0,0,0, 0x48,0xb8,0,0,0,0,0,0,0,0, 0xff,0xe0,0x90};
    const uint64_t n=reinterpret_cast<uint64_t>(kept),h=reinterpret_cast<uint64_t>(&adr_missing_called);
    std::memcpy(code+2,&n,8);std::memcpy(code+12,&h,8);return emit_thunk(code,sizeof(code));
}
// ------------------------------------------------------- original bionic ----
// Which C library the process's ELF code runs over: decided on the first ELF
// load from ANDRODOS_BIONIC_LIBC (exact values) and logged once.
enum class LibcMode {undecided,subset,original};
LibcMode libc_mode=LibcMode::undecided;
// Java's Math loads libm.so on its own, bound to the subset, whatever the app's mode
// ("Java's Math over libm" below): original_mode() is false for that load's thread.
thread_local bool math_subset_load=false;
bool original_mode(){return !math_subset_load && libc_mode==LibcMode::original;}
// The app's native code is arm64-v8a (guest_arm64.hpp): its libraries, and bionic's with them, are
// mapped here as on x86-64 but never executable: AndroDosArm.dll translates them. Java's Math stays x86-64.
bool arm_mode(){return !math_subset_load && adr_arm64::active();}
// The same for 32-bit ARM code (guest_arm32.hpp), below 4 GB; its loader is app_native_arm32.inc.
bool arm32_mode(){return !math_subset_load && adr_arm32::active();}
uint32_t address32(const void* p){return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));}
constexpr uint64_t kArm64Hwcap=0xfb;  // art/windows/bionic/androdos_ld.cpp: FP ASIMD AES PMULL SHA1 SHA2 CRC32
// A guest function as this module calls app code (System V).
void* callable(void* code){return arm_mode()?adr_arm64::host_pointer(reinterpret_cast<uint64_t>(code)):code;}
// The libraries the original mode loads from /system/lib64 (built from AOSP source and pinned
// by the engine; ld-android.so is the AndroDos glue). liblog.so stays the subset's. libstdc++.so
// is bionic's own small C++ runtime (operator new/delete, the static-local guards), which
// libraries built for the NDK's "system" STL link (libGDX's libgdx.so).
bool original_system_library(const std::string& name) {
    for(const char* known:{"libc.so","libdl.so","ld-android.so","libm.so","libz.so","libstdc++.so"})if(name==known)return true;
    return (arm_mode() || arm32_mode()) && name=="liblog.so";  // its formatting functions are variadic: guest code
}
enum class Libraries {x86_64,arm64,arm32};  // which bionic of the engine
Libraries libraries_now(){return arm32_mode()?Libraries::arm32:arm_mode()?Libraries::arm64:Libraries::x86_64;}
bool system_path(const std::string& name,std::wstring& path,Libraries which=libraries_now()) {
    path=(which==Libraries::arm64?L"/system/lib64/arm64/":which==Libraries::arm32?L"/system/lib64/arm/":L"/system/lib64/")+std::wstring(name.begin(),name.end());
    return adr_system_mount::translate(path)==ERROR_SUCCESS && GetFileAttributesW(path.c_str())!=INVALID_FILE_ATTRIBUTES;
}
void release_code(void* library,uintptr_t from,uintptr_t to);
bool claim_code(void* library,uintptr_t from,uintptr_t to);
bool decide_libc_mode() {
    if(libc_mode!=LibcMode::undecided)return true;
    wchar_t value[16]{};const DWORD n=GetEnvironmentVariableW(L"ANDRODOS_BIONIC_LIBC",value,16);
    const std::wstring requested=n>0 && n<16?std::wstring(value,n):std::wstring();
    // The original libc is the default for apps with native code (native gaps, 9 December
    // 2026: every check green on both hosts over it); ANDRODOS_BIONIC_LIBC=subset keeps the
    // hand-written subset as the fallback. A runtime that does not stage the original libraries
    // runs the subset, logged; an explicit request for the original fails the load instead.
    const bool explicit_original=requested==L"original";
    if(requested==L"subset") {
        libc_mode=LibcMode::subset;
        adr_bionic::log_line("ANDRODOS_BIONIC_LIBC=subset reason=requested");
    } else {
        const char* reason=explicit_original?"requested":requested.empty()?"default":"default-for-unrecognized-value";
        std::wstring path;
        for(const char* name:{"libc.so","libdl.so","ld-android.so"})
            if(!system_path(name,path)) {
                if(!explicit_original) {
                    libc_mode=LibcMode::subset;
                    adr_bionic::log_line("ANDRODOS_BIONIC_LIBC=subset reason=original-not-staged missing=/system/lib64/%s",name);
                    std::fflush(stderr);return true;
                }
                adr_bionic::log_line("ANDRODOS_BIONIC_LIBC=original reason=requested-but-not-staged missing=/system/lib64/%s",name);
                return fail_load(std::string("the original libc was requested (ANDRODOS_BIONIC_LIBC=original) but /system/lib64/")+name+" is not staged");
            }
        std::string error;
        if(!adr_bionic::initialize(error)){adr_bionic::log_line("ANDRODOS_BIONIC_LIBC=original reason=runtime-failed %s",error.c_str());return fail_load(error);}
        adr_bionic::set_code_hooks({&release_code,&claim_code});
        adr_bionic::set_thread_end(&leave_java);
        art::windows::SetThreadEndHook(&adr_bionic::java_thread_ends);
        libc_mode=LibcMode::original;
        adr_bionic::log_line("ANDRODOS_BIONIC_LIBC=original reason=%s",reason);
    }
    std::fflush(stderr);return true;
}
constexpr unsigned char kSttGnuIfunc=10;
constexpr uint32_t kArm32Hwcap=0x1fb0d6;  // the same file
void* ifunc_value(void* resolver) {
    if(arm32_mode())return reinterpret_cast<void*>(static_cast<uintptr_t>(adr_arm32::call(address32(resolver),kArm32Hwcap)));
    if(!arm_mode())return reinterpret_cast<void* (SYSV*)()>(resolver)();
    // bionic's __bionic_call_ifunc_resolver on arm64: AT_HWCAP with _IFUNC_ARG_HWCAP, and __ifunc_arg_t.
    const struct {uint64_t size,hwcap,hwcap2;} argument={sizeof argument,kArm64Hwcap,0};
    return reinterpret_cast<void*>(adr_arm64::call(reinterpret_cast<uint64_t>(resolver),kArm64Hwcap|(1ull<<62),&argument));
}
// The value of a symbol defined in `owner`: its address, or for an IFUNC what its resolver
// returns (the owner is fully relocated when it is another library).
void* defined_value(Library& owner,const Elf64_Sym& s) {
    void* address=owner.base+s.st_value-owner.min_vaddr;
    if((s.st_info&0xf)==kSttGnuIfunc)address=ifunc_value(address);
    return address;
}
// Breadth-first over the library's dependencies (bionic's local group), then the library.
std::vector<Library*> lookup_order(Library& library) {
    std::vector<Library*> order(library.dependencies.begin(),library.dependencies.end());
    for(size_t i=0;i<order.size();++i)
        for(Library* d:order[i]->dependencies)
            if(d!=&library && std::find(order.begin(),order.end(),d)==order.end())order.push_back(d);
    return order;
}
bool liblog_symbol(const char* name){return std::strncmp(name,"__android_log_",14)==0;}
// libandroid.so: a library whose local group (itself and its dependencies, as
// bionic's linker searches) links it gets the subset this module implements.
void* android_import(const char* name);
bool links_android(Library& library) {
    if(library.android || library.jnigraphics)return true;
    for(Library* d:lookup_order(library))if(d->android || d->jnigraphics)return true;
    return false;
}
// libEGL.so, libGLESv1_CM/v2/v3.so: the app GL layer's System V entry points.
void* gl_import(const char* name);
bool links_gl(Library& library) {
    if(library.gl)return true;
    for(Library* d:lookup_order(library))if(d->gl)return true;
    return false;
}
// libOpenSLES.so: the resource module's subset (art/framework/windows/opensles.cpp).
void* opensles_import(const char* name);
// libvulkan.so: the Vulkan loader of a device with no Vulkan driver (vulkan_import below).
void* vulkan_import(const char* name);
bool links_vulkan(Library& library) {
    if(library.vulkan)return true;
    for(Library* d:lookup_order(library))if(d->vulkan)return true;
    return false;
}
bool links_opensles(Library& library) {
    if(library.sles)return true;
    for(Library* d:lookup_order(library))if(d->sles)return true;
    return false;
}
// libmediandk.so, libsync.so, libnativehelper.so (ndk_symbols.h).
void* ndk_import(Library& library,const char* name) {
    for(const void* ndk:library.ndk)if(void* address=AndroDosNdkLibrarySymbol(ndk,name))return address;
    for(Library* d:lookup_order(library))for(const void* ndk:d->ndk)if(void* address=AndroDosNdkLibrarySymbol(ndk,name))return address;
    return nullptr;
}
// An imported variable that no library here has. A device without it refuses the library; here the
// library runs without the feature (as with the loud stub), and code that reads the variable finds
// zeros, never the bytes of a function. The pages cannot be written.
void* missing_data() {
    static void* const zeros=adr_arm32::active()?adr_arm32::low_reserve(65536,MEM_COMMIT,PAGE_READONLY):VirtualAlloc(nullptr,65536,MEM_RESERVE|MEM_COMMIT,PAGE_READONLY);return zeros;
}
// The libraries of the dlopen in progress that were loaded or found so far: bionic's local group is
// the tree under the library asked for, so a library may take a symbol of one it does not name
// itself (SimpleX's libsupport.so takes libsimplex.so's).
std::vector<Library*> loading_group;
size_t loading_pending=0;                // needed libraries of that dlopen not reached yet
std::vector<Library*> loading_unlocated; // those of it with C++ names that nothing had when they were relocated
// A device refuses a library with a symbol that nothing defines, and apps count on it: React Native loads Hermes's
// debug executor, which a release's libhermes.so refuses, and then the other one. A C function can be one of the
// NDK's that is not here (the loud stub says so if it is ever called), a C++ name never is: no NDK library has
// any. It may still come with a library that this dlopen loads later (bionic relocates when all of them are
// there), so it is decided when no other is left. False: refused, before the library's code runs.
bool located(Library& library) {
    if(!original_mode())return true;
    bool absent=library.absent;for(Library* d:lookup_order(library))absent=absent || d->absent;
    if(!absent && std::any_of(library.stubbed.begin(),library.stubbed.end(),[](const std::string& n){return n.compare(0,2,"_Z")==0;}))loading_unlocated.push_back(&library);
    if(loading_pending)return true;
    for(Library* from:loading_unlocated)for(const auto& n:from->stubbed) {
        if(n.compare(0,2,"_Z")!=0)continue;
        // Any library here, so also the ones that wait for this one to be loaded.
        if(std::any_of(libraries.begin(),libraries.end(),[&](const auto& other){return find_symbol(*other,n.c_str())!=nullptr;}))continue;
        return fail_load("cannot locate symbol \""+n+"\" referenced by \""+from->name+"\"...");
    }
    loading_unlocated.clear();return true;
}
void* resolve(Library& library,const char* name,bool weak,bool data,bool& okay) {
    if(original_mode()) {
        for(Library* dependency:lookup_order(library))
            if(const auto* s=find_symbol(*dependency,name))return defined_value(*dependency,*s);
        if(const auto* s=find_symbol(library,name))return library.base+s->st_value-library.min_vaddr;
        if(arm32_mode())if(void* address=arm32_import(name))return address;
        // arm64's liblog.so is guest code over this module's functions, by a name of their own.
        if(arm_mode() && std::strncmp(name,"androdos_host_",14)==0)if(void* address=system_import(name+14))return address;
        if(liblog_symbol(name))if(void* address=system_import(name))return for_app(name,address);
        if(links_android(library))if(void* address=android_import(name))return for_app(name,address);
        if(links_gl(library))if(void* address=gl_import(name))return for_app(name,address);
        if(links_opensles(library))if(void* address=opensles_import(name))return for_app(name,address);
        if(links_vulkan(library))if(void* address=vulkan_import(name))return for_app(name,address);
        if(void* address=ndk_import(library,name))return for_app(name,address);
        for(Library* other:loading_group)if(other!=&library)if(const auto* s=find_symbol(*other,name))return defined_value(*other,*s);
    } else {
    for(Library* dependency:library.dependencies)
        if(const auto* s=find_symbol(*dependency,name))return dependency->base+s->st_value-dependency->min_vaddr;
    if(const auto* s=find_symbol(library,name))return library.base+s->st_value-library.min_vaddr;
    if(void* address=system_import(name))return address;
    if(links_android(library))if(void* address=android_import(name))return address;
    if(links_gl(library))if(void* address=gl_import(name))return address;
    if(links_opensles(library))if(void* address=opensles_import(name))return address;
    if(links_vulkan(library))if(void* address=vulkan_import(name))return address;
    if(void* address=ndk_import(library,name))return address;
    }
    if(!weak) {
        void* stub=data?missing_data():missing_stub(name);
        if(!stub){okay=false;set_loader_error("cannot create a stub for "+std::string(name));return nullptr;}
        library.stubbed.push_back(name);return stub;
    }
    return nullptr;
}
Library* loaded_system(const char* name) {
    std::lock_guard<std::mutex> g(phdr_lock);
    for(const auto& l:libraries)if(l->system && l->name==name)return l.get();
    return nullptr;
}
// libc.so's own functions for its threads: local symbols, which only the file's symbol table names
// (scripts/bionic-libc-build.py keeps it, as Android's libc.so does). The glue calls them for the
// threads that Java made (androdos_ld.cpp, ThreadFunctions: this order).
constexpr const char* kThreadFunctions[]={"_Z22__pthread_internal_addP18pthread_internal_t","_Z25__pthread_internal_removeP18pthread_internal_t",
    "__cxa_thread_finalize","_Z21pthread_key_clean_allv","_Z18__free_dynamic_tlsP10bionic_tcb","_Z30__notify_thread_exit_callbacksv"};
struct Elf64 {using Ehdr=Elf64_Ehdr;using Shdr=Elf64_Shdr;using Sym=Elf64_Sym;};
struct Elf32 {using Ehdr=Elf32_Ehdr;using Shdr=Elf32_Shdr;using Sym=Elf32_Sym;};
template <class Elf,size_t kCount> void find_functions(const Library& libc,const std::vector<unsigned char>& file,uint64_t (&found)[kCount]) {
    typename Elf::Ehdr header;std::memcpy(&header,file.data(),sizeof header);
    const auto inside=[&file](uint64_t at,uint64_t size){return at<=file.size() && size<=file.size()-at;};
    std::vector<typename Elf::Shdr> sections;
    if(header.e_shentsize==sizeof(typename Elf::Shdr) && inside(header.e_shoff,uint64_t{header.e_shnum}*sizeof(typename Elf::Shdr))) {
        sections.resize(header.e_shnum);std::memcpy(sections.data(),file.data()+header.e_shoff,sections.size()*sizeof(typename Elf::Shdr));
    }
    for(const auto& s:sections) {  // SHT_SYMTAB, and its STT_FUNC entries
        if(s.sh_type!=2 || s.sh_entsize!=sizeof(typename Elf::Sym) || s.sh_link>=sections.size() || !inside(s.sh_offset,s.sh_size))continue;
        const auto& names=sections[s.sh_link];if(!names.sh_size || !inside(names.sh_offset,names.sh_size) || file[names.sh_offset+names.sh_size-1])continue;
        for(uint64_t i=0;i<s.sh_size/sizeof(typename Elf::Sym);++i) {
            typename Elf::Sym symbol;std::memcpy(&symbol,file.data()+s.sh_offset+i*sizeof symbol,sizeof symbol);
            if((symbol.st_info&0xf)!=2 || symbol.st_name>=names.sh_size)continue;
            const char* name=reinterpret_cast<const char*>(file.data()+names.sh_offset+symbol.st_name);
            for(size_t k=0;k<kCount;++k)if(!std::strcmp(name,kThreadFunctions[k]))found[k]=reinterpret_cast<uint64_t>(libc.base+symbol.st_value-libc.min_vaddr);
        }
    }
}
bool give_thread_functions(const Library& libc,const std::vector<unsigned char>& file) {
    constexpr size_t kCount=std::size(kThreadFunctions);uint64_t found[kCount]{};
    if(libc.arm32)find_functions<Elf32>(libc,file,found);else find_functions<Elf64>(libc,file,found);
    for(size_t k=0;k<kCount;++k)if(!found[k]){fail_load(std::string("libc.so does not name its function ")+kThreadFunctions[k]);return false;}
    Library* glue=loaded_system("ld-android.so");
    const auto* set=glue?find_symbol(*glue,"androdos_bionic_set_threads"):nullptr;const auto* end=glue?find_symbol(*glue,"androdos_bionic_end_thread"):nullptr;
    if(!set || !end){fail_load("ld-android.so is not the AndroDos loader glue");return false;}
    void* const function=defined_value(*glue,*set);
    if(libc.arm32) {
        auto* words=static_cast<uint32_t*>(adr_arm32::low_reserve(kPage,MEM_COMMIT,PAGE_READWRITE));if(!words){fail_load("no memory below 4 GB");return false;}
        for(size_t k=0;k<kCount;++k)words[k]=static_cast<uint32_t>(found[k]);
        adr_arm32::call(address32(function),words);VirtualFree(words,0,MEM_RELEASE);
    } else if(arm_mode())adr_arm64::call(reinterpret_cast<uint64_t>(function),&found[0]);
    else reinterpret_cast<void (SYSV*)(const uint64_t*)>(function)(found);
    adr_bionic::set_thread_end_glue(reinterpret_cast<uint64_t>(defined_value(*glue,*end)));
    return true;
}
// The loader glue's TLS descriptor resolver, once it knows libc.so's __tls_get_addr.
uint64_t arm_tls_resolver() {
    static uint64_t resolver=0;if(resolver)return resolver;
    Library* glue=loaded_system("ld-android.so");Library* libc=loaded_system("libc.so");
    const auto* set=glue?find_symbol(*glue,"androdos_bionic_set_tls_get_addr"):nullptr;const auto* code=glue?find_symbol(*glue,"androdos_bionic_tlsdesc"):nullptr;
    const auto* get=libc?find_symbol(*libc,"__tls_get_addr"):nullptr;
    if(!set || !code || !get)return 0;
    adr_arm64::call(reinterpret_cast<uint64_t>(defined_value(*glue,*set)),defined_value(*libc,*get));
    return resolver=reinterpret_cast<uint64_t>(defined_value(*glue,*code));
}
bool relocate(Library& library,uint64_t offset,uint32_t type,uint32_t symbol,int64_t addend) {
    if(offset<library.min_vaddr || offset-library.min_vaddr+8>library.span)return fail_load("relocation outside the image");
    unsigned char* where=library.base+offset-library.min_vaddr;
    uint64_t value=0;
    if(library.arm64)switch(type) {  // the arm64 types that mean the same; TLS below
    case 0:case 256:type=kTypeNone;break;      // R_AARCH64_NONE
    case 257:type=kType64;break;               // ABS64
    case 1025:type=kTypeGlobDat;break;
    case 1026:type=kTypeJumpSlot;addend=0;break;
    case 1027:type=kTypeRelative;break;
    case 1028:type=kTypeDtpmod64;break;        // TLS_DTPMOD
    case 1029:type=kTypeDtpoff64;break;        // TLS_DTPREL
    case 1030:type=kTypeTpoff64;break;         // TLS_TPREL
    case 1031:type=kTypeTlsdesc;break;
    case 1032:type=kTypeIrelative;break;
    default:return fail_load("unsupported arm64 relocation type "+std::to_string(type));
    }
    if(library.arm64 && type==kTypeGlobDat && addend)type=kType64;  // GLOB_DAT adds its addend on arm64
    switch(type) {
    case kTypeNone:return true;
    case kTypeRelative:value=reinterpret_cast<uint64_t>(library.base)-library.min_vaddr+addend;break;
    case kType64:case kTypeGlobDat:case kTypeJumpSlot:{
        if(symbol>=library.symbols)return fail_load("relocation symbol out of range");
        const auto& s=library.symtab[symbol];bool okay=true;
        void* address=s.st_shndx!=SHN_UNDEF?library.base+s.st_value-library.min_vaddr:
            resolve(library,library.strtab+s.st_name,ELF64_ST_BIND(s.st_info)==STB_WEAK,(s.st_info&0xf)==kSttObject,okay);
        // A missing import is collected; the load fails after all relocations.
        if(!okay){missing_imports=true;return true;}
        // An IFUNC of this library (libc.so's memset): its resolver runs once every other
        // relocation of the library is done.
        if(s.st_shndx!=SHN_UNDEF && (s.st_info&0xf)==kSttGnuIfunc && original_mode()) {
            library.ifuncs.push_back({reinterpret_cast<uint64_t*>(where),reinterpret_cast<uint64_t>(address),type==kType64?addend:0});return true;
        }
        value=reinterpret_cast<uint64_t>(address)+(type==kType64?addend:0);break;}
    case kTypeTlsdesc:if(!library.arm64)
        // as bionic's linker on x86_64: TLSDESC is implemented on arm64 and riscv64 only
        return fail_load(library.name+": unsupported relocation type 36 (R_X86_64_TLSDESC; bionic implements TLSDESC on arm64 and riscv64 only)");
        [[fallthrough]];
    case kTypeDtpmod64:case kTypeDtpoff64: {
        // General- and local-dynamic ELF TLS (__tls_get_addr), as bionic's linker resolves them
        // for a dlopened library: the module ID of the library that defines the variable, and the
        // variable's offset in that module's TLS block.
        if(!original_mode())return fail_load(library.name+": ELF TLS needs the original libc (ANDRODOS_BIONIC_LIBC=original)");
        if(symbol>=library.symbols)return fail_load("relocation symbol out of range");
        Library* owner=&library;uint64_t offset=0;
        if(symbol) {
            const auto& s=library.symtab[symbol];const char* name=library.strtab+s.st_name;
            if(s.st_shndx!=SHN_UNDEF)offset=s.st_value;
            else {
                owner=nullptr;
                for(Library* d:lookup_order(library))if(const auto* found=find_symbol(*d,name)){owner=d;offset=found->st_value;break;}
                if(!owner)return fail_load(library.name+": cannot locate the TLS symbol \""+name+"\"");
            }
            if(owner->symtab && (s.st_shndx!=SHN_UNDEF?s.st_info:find_symbol(*owner,name)->st_info)%16!=kSttTls)
                return fail_load(library.name+": a TLS relocation names \""+name+"\", which is not a TLS symbol");
        }
        if(!owner->tls_module)return fail_load(library.name+": a TLS relocation against "+owner->name+", which has no TLS segment");
        if(type==kTypeTlsdesc) {  // two words: the resolver (the glue's) and its argument, a TlsIndex kept for ever
            if(offset>UINT64_MAX-16 || where+16>library.base+library.span)return fail_load("relocation outside the image");
            const uint64_t resolver=arm_tls_resolver();if(!resolver)return fail_load(library.name+": TLS descriptors need libc.so and the loader glue");
            auto* index=new uint64_t[2]{owner->tls_module,offset+addend};
            std::memcpy(where,&resolver,8);std::memcpy(where+8,&index,8);return true;
        }
        value=type==kTypeDtpmod64?owner->tls_module:offset+addend;break;
    }
    case kTypeTpoff64:  // initial-exec TLS of libc.so: its block is a TEB slot, addressed through %gs
        if(!library.tls_in_teb) {
            const char* name=symbol && symbol<library.symbols?library.strtab+library.symtab[symbol].st_name:"";
            // bionic's linker: a dlopened library's TLS is dynamic, so the IE model cannot reach it.
            return fail_load(std::string("TLS symbol \"")+name+"\" in dlopened \""+library.name+"\" referenced from \""+library.name+"\" using IE access model");
        }
        if(symbol>=library.symbols)return fail_load("relocation symbol out of range");
        value=(library.arm64?library.tls_offset:adr_bionic::libc_tls_teb_offset())+(symbol?library.symtab[symbol].st_value:0)+addend;break;
    case kTypeIrelative:
        if(!original_mode())return fail_load("unsupported relocation type "+std::to_string(type));
        library.ifuncs.push_back({reinterpret_cast<uint64_t*>(where),reinterpret_cast<uint64_t>(library.base)-library.min_vaddr+addend,0});return true;
    default:return fail_load("unsupported relocation type "+std::to_string(type));
    }
    std::memcpy(where,&value,8);return true;
}
// The directory the original-mode system libraries load from (/system/lib64 through the mounts).
const std::wstring& system_directory() {
    static constexpr auto find=[](Libraries which){std::wstring p;system_path("libc.so",p,which);const auto slash=p.find_last_of(L'\\');
        return slash==std::wstring::npos?std::wstring():p.substr(0,slash);};
    if(arm32_mode()){static const std::wstring arm=find(Libraries::arm32);return arm;}
    if(arm_mode()){static const std::wstring arm=find(Libraries::arm64);return arm;}
    static const std::wstring directory=find(Libraries::x86_64);
    return directory;
}
constexpr size_t kStubArea=256*1024;  // reserved after the canary page for syscall stubs
// Original mode: every %fs access and syscall instruction the plan finds (elf_rewrite.hpp) is
// rewritten before the code becomes executable. %fs:0 (bionic's thread pointer) becomes the same
// instruction on %gs:[TEB slot]; %fs:0x28 (the canary) a RIP-relative read of the library's
// canary (as in the subset); %fs:(reg) (libc.so's initial-exec TLS) the same on %gs, its GOT
// offset being a TEB slot (kTypeTpoff64). A syscall jumps to a stub that runs the instructions
// it displaced and calls the system call layer (bionic_runtime.cpp); one the plan cannot patch
// becomes ud2, so it can never reach the NT kernel.
struct RewriteCounts {size_t tp=0,canary=0,tls=0,unrewritten=0,stubs=0,traps=0,instructions=0,data=0;bool eh_frame=false;};
// Applies the rewrites to one range list; the pages are writable. Every change is recorded, so that
// a library that writes its own code can have the original bytes back (release_code below).
bool rewrite_code(Library& lib,const std::vector<adr_rewrite::Range>& exec,uint64_t eh,uint64_t eh_size,RewriteCounts& c) {
    const uint64_t low=lib.min_vaddr;
    const auto plan=adr_rewrite::plan(lib.base,low,lib.span,exec,eh,eh_size);
    c.instructions+=plan.instructions;c.eh_frame=plan.eh_frame;c.data+=plan.data_sites;
    auto at=[&](uint64_t v){return lib.base+(v-low);};
    std::vector<Library::CodePatch> made;
    auto change=[&](unsigned char* where,const unsigned char* bytes,size_t n) {
        Library::CodePatch patch{};patch.at=where;patch.length=static_cast<unsigned char>(n);
        std::memcpy(patch.original,where,n);std::memcpy(where,bytes,n);std::memcpy(patch.patched,where,n);made.push_back(patch);
    };
    const uint32_t tp=adr_bionic::thread_pointer_teb_offset();
    for(const auto& site:plan.fs) {
        unsigned char* p=at(site.vaddr);const auto& in=site.insn;unsigned char out[16];
        switch(site.form) {
        case adr_x86::FsForm::abs_tp:std::memcpy(out,p,in.length);out[site.prefix_index]=0x65;std::memcpy(out+in.disp_offset,&tp,4);change(p,out,in.length);++c.tp;break;
        case adr_x86::FsForm::abs_canary: {
            if(in.map==adr_x86::Map::vex || in.map==adr_x86::Map::evex){++c.unrewritten;break;}
            unsigned n=0;out[n++]=0x90;out[n++]=0x90;
            for(unsigned i=0;i<in.prefix_bytes;++i)if(i!=site.prefix_index)out[n++]=p[i];
            for(unsigned i=in.prefix_bytes;i<in.modrm_offset;++i)out[n++]=p[i];
            out[n++]=static_cast<unsigned char>((in.modrm&0x38)|0x05);
            const unsigned disp_at=n;n+=4;
            for(unsigned i=0;i<in.imm_size;++i)out[n++]=p[in.imm_offset+i];
            if(n!=in.length){++c.unrewritten;break;}
            const int64_t rel=reinterpret_cast<int64_t>(lib.canary)-reinterpret_cast<int64_t>(p+in.length);
            if(rel<INT32_MIN || rel>INT32_MAX){++c.unrewritten;break;}
            const int32_t r=static_cast<int32_t>(rel);std::memcpy(out+disp_at,&r,4);change(p,out,n);++c.canary;break;
        }
        case adr_x86::FsForm::reg_relative:
            if(lib.tls_in_teb){std::memcpy(out,p,in.length);out[site.prefix_index]=0x65;change(p,out,in.length);++c.tls;}else ++c.unrewritten;
            break;
        default:++c.unrewritten;break;
        }
    }
    // Each call takes whole pages of the stub area: other threads may run the earlier stubs.
    unsigned char* stubs=lib.base+lib.span+kPage+lib.stubs_used;size_t used=8;
    if(!plan.syscalls.empty()) {
        size_t need=8;for(const auto& sc:plan.syscalls)need+=sc.displaced+48;
        if(lib.stubs_used+need>kStubArea)return fail_load(lib.name+": too many system call sites for the stub area");
        if(!VirtualAlloc(stubs,need,MEM_COMMIT,PAGE_READWRITE))return fail_load(lib.name+": cannot commit the system call stubs");
        const uint64_t entry=reinterpret_cast<uint64_t>(adr_bionic::syscall_entry());std::memcpy(stubs,&entry,8);
        lib.stubs_used+=(need+kPage-1)&~static_cast<size_t>(kPage-1);
    }
    auto rel32=[](const unsigned char* from_end,const void* to){return static_cast<int32_t>(reinterpret_cast<const unsigned char*>(to)-from_end);};
    for(const auto& sc:plan.syscalls) {
        unsigned char* site=at(sc.vaddr);
        if(!sc.patchable){const unsigned char ud2[]={0x0f,0x0b};change(site,ud2,2);++c.traps;continue;}
        unsigned char* window=at(sc.window);unsigned char* resume=site+2;
        unsigned char* stub=stubs+used;unsigned char* q=stub;
        std::memcpy(q,window,sc.displaced);q+=sc.displaced;
        const unsigned char lea_down[]={0x48,0x8d,0x64,0x24,0x80};std::memcpy(q,lea_down,5);q+=5;
        q[0]=0x4c;q[1]=0x8d;q[2]=0x1d;{const int32_t r=rel32(q+7,resume);std::memcpy(q+3,&r,4);}q+=7;
        q[0]=0xff;q[1]=0x15;{const int32_t r=rel32(q+6,stubs);std::memcpy(q+2,&r,4);}q+=6;
        const unsigned char lea_up[]={0x48,0x8d,0xa4,0x24,0x80,0x00,0x00,0x00};std::memcpy(q,lea_up,8);q+=8;
        q[0]=0xe9;{const int32_t r=rel32(q+5,resume);std::memcpy(q+1,&r,4);}q+=5;
        used=(static_cast<size_t>(q-stubs)+15)&~size_t(15);
        unsigned char jump[32];const size_t length=static_cast<size_t>(resume-window);std::memset(jump,0x90,sizeof jump);
        jump[0]=0xe9;{const int32_t r=rel32(window+5,stub);std::memcpy(jump+1,&r,4);}
        // At most 3 bytes short of the jump, so at most one long instruction is displaced (15+2 bytes);
        // more than a patch record holds is trapped instead.
        if(length>sizeof(Library::CodePatch::original)){const unsigned char ud2[]={0x0f,0x0b};change(site,ud2,2);++c.traps;continue;}
        change(window,jump,length);++c.stubs;
    }
    if(!plan.syscalls.empty()){DWORD old=0;VirtualProtect(stubs,used,PAGE_EXECUTE_READ,&old);FlushInstructionCache(GetCurrentProcess(),stubs,used);}
    lib.patches.insert(lib.patches.end(),made.begin(),made.end());
    std::sort(lib.patches.begin(),lib.patches.end(),[](const auto& a,const auto& b){return a.at<b.at;});
    return true;
}
bool rewrite_original(Library& lib,const std::vector<unsigned char>& file,const std::vector<Elf64_Phdr>& phdrs,uint64_t low,RewriteCounts& c) {
    std::vector<adr_rewrite::Range> exec;uint64_t eh=0,eh_size=0;
    for(const auto& ph:phdrs) {
        if(ph.p_type==PT_LOAD && (ph.p_flags&PF_X))exec.push_back({ph.p_vaddr,ph.p_vaddr+ph.p_filesz});
        if(ph.p_type==PT_GNU_EH_FRAME){eh=ph.p_vaddr;eh_size=ph.p_memsz;}
    }
    lib.eh=eh;lib.eh_size=eh_size;
    exec=adr_rewrite::code_ranges(file.data(),file.size(),exec);
    if(!rewrite_code(lib,exec,eh,eh_size,c))return false;
    for(const auto& r:exec)adr_bionic::register_code(reinterpret_cast<uintptr_t>(lib.base+(r.start-low)),reinterpret_cast<uintptr_t>(lib.base+(r.end-low)));
    // The executable segments whole, with what the file leaves zero: a packed library unpacks there.
    for(const auto& ph:phdrs)if(ph.p_type==PT_LOAD && (ph.p_flags&PF_X)) {
        const uint64_t start=ph.p_vaddr&~(kPage-1),end=(ph.p_vaddr+ph.p_memsz+kPage-1)&~(kPage-1);
        adr_bionic::register_code_image(reinterpret_cast<uintptr_t>(lib.base+(start-low)),reinterpret_cast<uintptr_t>(lib.base+(end-low)),&lib);
    }
    return true;
}
// A library that changes its own code (bionic_runtime.cpp, "Code that a library writes itself"),
// for pages that are writable now. release_code gives back the bytes the loader changed in
// [from,to), so that the library reads and decrypts what its file holds; claim_code rewrites the
// code that is there before it runs. Both are called with the runtime's code lock held.
void release_code(void* library,uintptr_t from,uintptr_t to) {
    auto& patches=static_cast<Library*>(library)->patches;size_t kept=0;
    for(size_t i=0;i<patches.size();++i) {
        const auto& p=patches[i];const uintptr_t at=reinterpret_cast<uintptr_t>(p.at);
        if(at+p.length<=from || at>=to){patches[kept++]=p;continue;}
        // One that reaches a page outside stays: that page may be running now.
        if(at<from || at+p.length>to){patches[kept++]=p;continue;}
        if(!std::memcmp(p.at,p.patched,p.length))std::memcpy(p.at,p.original,p.length);
    }
    patches.resize(kept);
}
bool claim_code(void* library,uintptr_t from,uintptr_t to) {
    Library& lib=*static_cast<Library*>(library);RewriteCounts c;
    const uint64_t start=from-reinterpret_cast<uintptr_t>(lib.base)+lib.min_vaddr;
    const bool okay=rewrite_code(lib,{{start,start+(to-from)}},lib.eh,lib.eh_size,c);
    adr_bionic::log_line("ANDRODOS_APP_NATIVE_CODE %s wrote its own code at +0x%llx bytes=%llu fs_tp=%zu fs_canary=%zu syscall_stubs=%zu syscall_traps=%zu data_sites=%zu%s",lib.name.c_str(),
        static_cast<unsigned long long>(start),static_cast<unsigned long long>(to-from),c.tp,c.canary,c.stubs,c.traps,c.data,okay?"":" FAILED");
    return okay;
}
const adr_bionic::LoaderHooks& loader_hooks();
// The glue's androdos_bionic_register_tls, with libc.so's rwlock functions for the table's lock.
bool register_tls(Library& library,const void* image,size_t filesz,size_t memsz,size_t align) {
    Library* glue=nullptr;Library* libc=nullptr;
    {std::lock_guard<std::mutex> g(phdr_lock);
     for(const auto& l:libraries)if(l->system){if(l->name=="ld-android.so")glue=l.get();if(l->name=="libc.so")libc=l.get();}}
    const auto* reg=glue?find_symbol(*glue,"androdos_bionic_register_tls"):nullptr;
    const auto* wr=libc?find_symbol(*libc,"pthread_rwlock_wrlock"):nullptr;const auto* un=libc?find_symbol(*libc,"pthread_rwlock_unlock"):nullptr;
    if(!reg || !wr || !un)return fail_load(library.name+": ELF TLS needs libc.so and the loader glue loaded first (as its dependencies)");
    if(align & (align-1))return fail_load(library.name+": TLS alignment is not a power of two");
    if(arm32_mode()) {
        library.tls_module=adr_arm32::call(address32(defined_value(*glue,*reg)),image,filesz,memsz,align,defined_value(*libc,*wr),defined_value(*libc,*un));
        return library.tls_module!=0 || fail_load(library.name+": the TLS module was not registered");
    }
    using Register=size_t (SYSV*)(const void*,size_t,size_t,size_t,void*,void*);
    library.tls_module=reinterpret_cast<Register>(callable(defined_value(*glue,*reg)))(image,filesz,memsz,align,defined_value(*libc,*wr),defined_value(*libc,*un));
    return library.tls_module!=0 || fail_load(library.name+": the TLS module was not registered");
}
// android_dlopen_ext's address space, which the app reserved itself (with mmap, PROT_NONE): the
// library named goes to its start. `required`: nowhere else, as ANDROID_DLEXT_RESERVED_ADDRESS
// says; else (…_HINT) where any library goes when it does not fit. Only for that library, not for
// those it needs, as bionic's linker does without ANDROID_DLEXT_RESERVED_ADDRESS_RECURSIVE.
struct Place {unsigned char* address=nullptr;size_t size=0;bool required=false;};
// The pages of the image in the app's own reservation: fresh, writable. nullptr when Windows
// refuses (the range is not one reservation of this process).
unsigned char* take_place(const Place& place,size_t size) {
    MEMORY_BASIC_INFORMATION from{},to{};
    if(!VirtualQuery(place.address,&from,sizeof from) || !VirtualQuery(place.address+size-1,&to,sizeof to) ||
       from.State==MEM_FREE || from.Type!=MEM_PRIVATE || from.AllocationBase!=to.AllocationBase)return nullptr;
    if(!VirtualFree(place.address,size,MEM_DECOMMIT))return nullptr;
    return static_cast<unsigned char*>(VirtualAlloc(place.address,size,MEM_COMMIT,PAGE_READWRITE));
}
// One DT_NEEDED entry of a library that is being loaded.
bool load_dependency(Library& raw,const std::string& dependency,const std::wstring& directory,int depth) {
    const std::string& name=raw.name;raw.needed.push_back(dependency);
    if(original_mode()) {
        // The original system libraries; the subset only for liblog.so.
        if(original_system_library(dependency)) {
            std::wstring file;
            if(!system_path(dependency,file)){fail_load(name+" needs "+dependency+", which is not staged in /system/lib64");return false;}
            Library* loaded=load(file,system_directory(),dependency,depth+1);
            if(!loaded)return false;
            raw.dependencies.push_back(loaded);loading_group.push_back(loaded);
            if(dependency=="ld-android.so" && !adr_bionic::glue_started()) {
                const auto* init=find_symbol(*loaded,"androdos_bionic_init");const auto* attach=find_symbol(*loaded,"androdos_bionic_attach_thread");
                std::string error;
                if(!init || !attach){fail_load("ld-android.so is not the AndroDos loader glue");return false;}
                if(!adr_bionic::start_glue(loaded->base+init->st_value-loaded->min_vaddr,loaded->base+attach->st_value-loaded->min_vaddr,loader_hooks(),error)){fail_load(error);return false;}
                if(!arm_mode() && !arm32_mode())adr_bionic::ensure_thread();  // arm64: after libc.so's TLS block is placed
            }
            return true;
        }
        if(dependency=="liblog.so")return true;
        if(android_library(dependency)){raw.android=true;return true;}
        if(dependency=="libjnigraphics.so"){raw.jnigraphics=true;return true;}
        if(gl_system_library(dependency) && app_gl_available()){raw.gl=true;return true;}
        if(dependency=="libOpenSLES.so" && opensles_available()){raw.sles=true;return true;}
        if(dependency=="libvulkan.so"){raw.vulkan=true;return true;}
        if(const void* ndk=AndroDosNdkLibrary(dependency.c_str())){raw.ndk.push_back(ndk);return true;}
        if(absent_device_library(dependency)){raw.absent=true;adr_bionic::log_line("ANDRODOS_APP_NATIVE %s links %s, which this runtime does not have",name.c_str(),dependency.c_str());return true;}
        if(system_library(dependency) || unavailable_system_library(dependency)){fail_load(name+" needs the Android system library "+dependency+", which the original-libc mode does not provide");return false;}
    }
    // The original bionic libm.so and Android's libz.so, built from AOSP
    // source, when the runtime ships them under /system/lib64; else libm
    // is this module's subset, and libz is missing (no subset).
    if(dependency=="libm.so" || dependency=="libz.so") {
        std::wstring original=dependency=="libm.so"?L"/system/lib64/libm.so":L"/system/lib64/libz.so";
        if(adr_system_mount::translate(original)==ERROR_SUCCESS && GetFileAttributesW(original.c_str())!=INVALID_FILE_ATTRIBUTES) {
            const auto slash=original.find_last_of(L'\\');
            Library* loaded=load(original,original.substr(0,slash),dependency,depth+1);
            if(!loaded)return false;
            raw.dependencies.push_back(loaded);loading_group.push_back(loaded);return true;
        }
        if(dependency=="libz.so"){fail_load(name+" needs the system library libz.so, which this runtime does not provide (/system/lib64/libz.so is not staged)");return false;}
    }
    if(system_library(dependency))return true;
    if(android_library(dependency)){raw.android=true;return true;}
    if(dependency=="libjnigraphics.so"){raw.jnigraphics=true;return true;}
    if(gl_system_library(dependency) && app_gl_available()){raw.gl=true;return true;}
    if(dependency=="libOpenSLES.so" && opensles_available()){raw.sles=true;return true;}
    if(dependency=="libvulkan.so"){raw.vulkan=true;return true;}
    if(const void* ndk=AndroDosNdkLibrary(dependency.c_str())){raw.ndk.push_back(ndk);return true;}
    if(unavailable_system_library(dependency)){fail_load(name+" needs the Android system library "+dependency+", which AndroDos does not provide yet");return false;}
    if(dependency.find_first_of("/\\:")!=std::string::npos){fail_load("bad dependency name "+dependency);return false;}
    // One of the app's own: loaded already, whatever its folder (bionic goes by the name), or beside the library, or
    // where the app's others came from (Qt keeps its plugins in folders of their own; they need libc++_shared.so).
    const std::wstring wide(dependency.begin(),dependency.end());std::wstring from=directory;Library* loaded=nullptr;
    if(original_mode()) {
        const auto there=[&](const std::wstring& folder){return GetFileAttributesW((folder+L"\\"+wide).c_str())!=INVALID_FILE_ATTRIBUTES;};
        const bool beside=there(directory);
        for(const auto& l:libraries)if(!l->system && l->name==dependency && (l->directory==directory || !loaded))loaded=l.get();
        if(!loaded && !beside)for(const auto& l:libraries)if(!l->system && there(l->directory)){from=l->directory;break;}
    }
    if(!loaded)loaded=load(from+L"\\"+wide,from,dependency,depth+1);
    if(!loaded)return false;
    raw.dependencies.push_back(loaded);loading_group.push_back(loaded);
    return true;
}
#include "app_native_arm32.inc"
Library* load(const std::wstring& path,const std::wstring& directory,const std::string& name,int depth,const Place* place) {
    for(auto& existing:libraries)if(existing->name==name && existing->directory==directory)return existing.get();
    if(depth>16){fail_load("dependency depth");return nullptr;}
    // Each dlopen has its own group (one made by an initializer does not see the outer one's).
    struct Group {std::vector<Library*> outer,unlocated;size_t pending;bool own;
        ~Group(){if(own){loading_group=std::move(outer);loading_unlocated=std::move(unlocated);loading_pending=pending;}}} group{{},{},0,depth==0};
    if(group.own){std::swap(group.outer,loading_group);std::swap(group.unlocated,loading_unlocated);std::swap(group.pending,loading_pending);}
    std::vector<unsigned char> file;
    if(!read_file(path,file)){fail_load("cannot read "+name);return nullptr;}
    if(arm32_mode())return load32(file,directory,name,depth,place);
    if(file.size()<sizeof(Elf64_Ehdr)){fail_load("not an ELF file");return nullptr;}
    Elf64_Ehdr header;std::memcpy(&header,file.data(),sizeof(header));
    if(std::memcmp(header.e_ident,ELFMAG,SELFMAG) || header.e_ident[EI_CLASS]!=ELFCLASS64 || header.e_ident[EI_DATA]!=ELFDATA2LSB ||
       header.e_type!=ET_DYN || header.e_machine!=(arm_mode()?EM_AARCH64:EM_X86_64)) {
        fail_load(name+(arm_mode()?": not an arm64 shared object (the app's other native code is arm64)":": not an x86-64 shared object"));return nullptr;
    }
    if(header.e_phoff>file.size() || header.e_phnum>64 || header.e_phoff+header.e_phnum*sizeof(Elf64_Phdr)>file.size()){fail_load("bad program headers");return nullptr;}
    std::vector<Elf64_Phdr> phdrs(header.e_phnum);std::memcpy(phdrs.data(),file.data()+header.e_phoff,phdrs.size()*sizeof(Elf64_Phdr));
    uint64_t low=UINT64_MAX,high=0;const Elf64_Phdr* dynamic=nullptr;
    for(const auto& ph:phdrs) {
        if(ph.p_type==PT_LOAD){low=std::min(low,ph.p_vaddr&~(kPage-1));high=std::max(high,(ph.p_vaddr+ph.p_memsz+kPage-1)&~(kPage-1));
            if(ph.p_offset+ph.p_filesz>file.size() || ph.p_filesz>ph.p_memsz){fail_load("segment outside the file");return nullptr;}}
        if(ph.p_type==PT_DYNAMIC)dynamic=&ph;
        // ELF TLS: libc.so's own 8-byte block lives in a TEB slot; an app library's segment is a
        // dynamic TLS module of libc's (original mode only; the subset has no ELF TLS).
        if(ph.p_type==PT_TLS && !original_mode()){fail_load(name+": ELF TLS needs the original libc (ANDRODOS_BIONIC_LIBC=original)");return nullptr;}
    }
    if(low>=high || high-low>(1ULL<<31) || !dynamic){fail_load("no loadable image");return nullptr;}
    auto library=std::make_unique<Library>();library->name=name;library->directory=directory;library->min_vaddr=low;library->span=high-low;library->arm64=arm_mode();
    // One reservation: the image, then one page for the stack canary (original mode: then the
    // system call stubs, within reach of 32-bit displacements).
    library->system=directory==system_directory();
    if(place) {
        // The canary page and the stubs come after the image, inside the reservation as well: the
        // app may use what follows its library's end, but reserves more than the library needs.
        const size_t extra=kPage+(library->arm64?0:kStubArea);
        const bool fits=original_mode() && !(reinterpret_cast<uintptr_t>(place->address)&(kPage-1)) && place->size>=library->span+extra;
        if(fits)library->base=take_place(*place,library->span+kPage);
        if(!library->base && place->required) {
            if(place->size<library->span+extra)fail_load("reserved address space "+std::to_string(place->size)+" smaller than "+std::to_string(library->span+extra)+" bytes needed for \""+name+"\"");
            else fail_load("the address space for \""+name+"\" is not a reservation of the app");
            return nullptr;
        }
        if(library->base)adr_bionic::log_line("ANDRODOS_APP_NATIVE_PLACE %s bytes=%zu reserved=%zu",name.c_str(),library->span,place->size);
    }
    if(library->base) {
    } else if(original_mode()) {
        library->base=static_cast<unsigned char*>(VirtualAlloc(nullptr,library->span+kPage+kStubArea,MEM_RESERVE,PAGE_NOACCESS));
        if(library->base && !VirtualAlloc(library->base,library->span+kPage,MEM_COMMIT,PAGE_READWRITE)){VirtualFree(library->base,0,MEM_RELEASE);library->base=nullptr;}
    } else library->base=static_cast<unsigned char*>(VirtualAlloc(nullptr,library->span+kPage,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    if(!library->base){fail_load("cannot reserve the image");return nullptr;}
    library->canary=reinterpret_cast<uint64_t*>(library->base+library->span);
    {LARGE_INTEGER c;QueryPerformanceCounter(&c);*library->canary=(static_cast<uint64_t>(c.QuadPart)*0x9e3779b97f4a7c15ULL)&~0xffULL;}
    for(const auto& ph:phdrs)if(ph.p_type==PT_LOAD)std::memcpy(library->base+ph.p_vaddr-low,file.data()+ph.p_offset,ph.p_filesz);
    const Elf64_Phdr* tls_segment=nullptr;
    for(const auto& ph:phdrs)if(ph.p_type==PT_TLS) {
        if(ph.p_vaddr<low || ph.p_vaddr-low+ph.p_filesz>library->span || ph.p_filesz>ph.p_memsz){fail_load(name+": bad TLS segment");return nullptr;}
        if(name=="libc.so" && library->system) {
            std::string error;
            if(arm_mode()){tls_segment=&ph;library->tls_in_teb=true;continue;}  // a static TLS block, placed once the glue is loaded
            if(!adr_bionic::set_libc_tls(library->base+ph.p_vaddr-low,ph.p_filesz,ph.p_memsz,error)){fail_load(name+": "+error);return nullptr;}
            library->tls_in_teb=true;
        } else tls_segment=&ph;
    }
    // Dynamic section.
    const auto* dyn=reinterpret_cast<const Elf64_Dyn*>(library->base+dynamic->p_vaddr-low);
    const size_t dyn_count=dynamic->p_memsz/sizeof(Elf64_Dyn);
    // (The image pointer, not the owner: the owner moves to the library list.)
    Library* image=library.get();
    auto at=[image,low](uint64_t vaddr)->unsigned char*{return vaddr>=low && vaddr-low<image->span?image->base+vaddr-low:nullptr;};
    uint64_t rela=0,relasz=0,jmprel=0,pltrelsz=0,relr=0,relrsz=0,android_rela=0,android_relasz=0,init=0,init_array=0,init_arraysz=0;
    const uint32_t* hash=nullptr;const uint32_t* gnu=nullptr;std::vector<uint64_t> needed;
    for(size_t i=0;i<dyn_count && dyn[i].d_tag!=DT_NULL;++i) {
        const uint64_t v=dyn[i].d_un.d_val;
        switch(dyn[i].d_tag) {
        case DT_NEEDED:needed.push_back(v);break;
        case DT_STRTAB:library->strtab=reinterpret_cast<const char*>(at(v));break;
        case DT_SYMTAB:library->symtab=reinterpret_cast<const Elf64_Sym*>(at(v));break;
        case DT_HASH:hash=reinterpret_cast<const uint32_t*>(at(v));break;
        case DT_GNU_HASH:gnu=reinterpret_cast<const uint32_t*>(at(v));break;
        case DT_RELA:rela=v;break;case DT_RELASZ:relasz=v;break;
        case DT_JMPREL:jmprel=v;break;case DT_PLTRELSZ:pltrelsz=v;break;
        case 36:relr=v;break;case 35:relrsz=v;break;                       // DT_RELR, DT_RELRSZ
        case 0x6fffe000:relr=v;break;case 0x6fffe001:relrsz=v;break;       // DT_ANDROID_RELR(SZ)
        case 0x60000011:android_rela=v;break;case 0x60000012:android_relasz=v;break;  // DT_ANDROID_RELA(SZ)
        case DT_INIT:init=v;break;case DT_INIT_ARRAY:init_array=v;break;case DT_INIT_ARRAYSZ:init_arraysz=v;break;
        default:break;
        }
    }
    if(!library->strtab || !library->symtab){fail_load("no dynamic symbols");return nullptr;}
    library->symbols=symbol_count(hash,gnu);
    // DT_NEEDED: the NDK system libraries are this module; others come from
    // the same directory, loaded first.
    Library* raw=library.get();{std::lock_guard<std::mutex> guard(phdr_lock);libraries.push_back(std::move(library));}
    loading_pending+=needed.size();
    for(uint64_t offset:needed){--loading_pending;if(!load_dependency(*raw,raw->strtab+offset,directory,depth))return nullptr;}
    // An app library's TLS segment becomes a dynamic TLS module (libc.so and the glue are loaded:
    // they are its dependencies). The initialization image is the segment inside the image.
    if(tls_segment && raw->tls_in_teb) {
        Library* glue=loaded_system("ld-android.so");const auto* place=glue?find_symbol(*glue,"androdos_bionic_static_tls"):nullptr;
        if(!place){fail_load("ld-android.so is not the arm64 loader glue");return nullptr;}
        raw->tls_offset=adr_arm64::call(reinterpret_cast<uint64_t>(defined_value(*glue,*place)),raw->base+tls_segment->p_vaddr-low,tls_segment->p_filesz,tls_segment->p_memsz,tls_segment->p_align);
        arm_tls_placed=true;
    } else if(tls_segment && !register_tls(*raw,raw->base+tls_segment->p_vaddr-low,tls_segment->p_filesz,tls_segment->p_memsz,tls_segment->p_align))return nullptr;
    // Relocations: RELR, then RELA (or Android packed RELA), then PLT.
    if(relr && relrsz) {
        const auto* entries=reinterpret_cast<const uint64_t*>(at(relr));if(!entries){fail_load("bad RELR");return nullptr;}
        uint64_t where=0;const uint64_t delta=reinterpret_cast<uint64_t>(raw->base)-low;
        for(size_t i=0;i<relrsz/8;++i) {
            const uint64_t e=entries[i];
            if(!(e&1)){where=e;if(where<low || where-low+8>raw->span){fail_load("RELR outside");return nullptr;}
                *reinterpret_cast<uint64_t*>(raw->base+where-low)+=delta;where+=8;}
            else{for(uint64_t bits=e>>1,w=where;bits;bits>>=1,w+=8)if(bits&1){if(w<low || w-low+8>raw->span){fail_load("RELR outside");return nullptr;}
                *reinterpret_cast<uint64_t*>(raw->base+w-low)+=delta;}where+=63*8;}
        }
    }
    for(const auto& [start,size]:{std::make_pair(rela,relasz),std::make_pair(jmprel,pltrelsz)}) {
        if(!start || !size)continue;
        const auto* r=reinterpret_cast<const Elf64_Rela*>(at(start));if(!r){fail_load("bad RELA");return nullptr;}
        for(size_t i=0;i<size/sizeof(Elf64_Rela);++i)
            if(!relocate(*raw,r[i].r_offset,ELF64_R_TYPE(r[i].r_info),ELF64_R_SYM(r[i].r_info),r[i].r_addend))return nullptr;
    }
    if(android_rela && android_relasz) {
        const unsigned char* p=at(android_rela);const unsigned char* end=p?p+android_relasz:nullptr;
        if(!p || android_relasz<4 || std::memcmp(p,"APS2",4)){fail_load("bad packed relocations");return nullptr;}
        p+=4;bool okay=true;
        int64_t count=sleb(p,end,okay);uint64_t offset=static_cast<uint64_t>(sleb(p,end,okay));int64_t addend=0;
        while(okay && count>0) {
            const int64_t group=sleb(p,end,okay);const int64_t flags=sleb(p,end,okay);
            const bool by_info=flags&1,by_delta=flags&2,by_addend=flags&4,has_addend=flags&8;
            const int64_t group_delta=by_delta?sleb(p,end,okay):0;
            const uint64_t group_info=by_info?static_cast<uint64_t>(sleb(p,end,okay)):0;
            if(has_addend && by_addend)addend+=sleb(p,end,okay);
            if(!has_addend)addend=0;
            if(group<=0 || group>count){okay=false;break;}
            for(int64_t i=0;okay && i<group;++i) {
                offset+=by_delta?group_delta:sleb(p,end,okay);
                const uint64_t info=by_info?group_info:static_cast<uint64_t>(sleb(p,end,okay));
                if(has_addend && !by_addend)addend+=sleb(p,end,okay);
                if(okay && !relocate(*raw,offset,ELF64_R_TYPE(info),ELF64_R_SYM(info),addend))return nullptr;
            }
            count-=group;
        }
        if(!okay){if(!loader_error[0])fail_load("bad packed relocations");return nullptr;}
    }
    if(missing_imports || !located(*raw))return nullptr;
    // The %fs and system call rewrite (original mode) or the canary rewrite (subset), then
    // segment protections.
    size_t rewritten=0,fs_other=0;RewriteCounts counts;
    if(arm_mode()) {
        for(const auto& ph:phdrs)if(ph.p_type==PT_LOAD && (ph.p_flags&PF_X))
            adr_arm64::add_code(reinterpret_cast<uint64_t>(raw->base+ph.p_vaddr-low),reinterpret_cast<uint64_t>(raw->base+ph.p_vaddr-low+ph.p_filesz));
    } else if(original_mode()) {
        if(!rewrite_original(*raw,file,phdrs,low,counts))return nullptr;
    } else for(const auto& ph:phdrs)if(ph.p_type==PT_LOAD && (ph.p_flags&PF_X)) {
        rewritten+=rewrite_canary(raw->base+ph.p_vaddr-low,ph.p_filesz,raw->canary);
        fs_other+=count_fs_other(raw->base+ph.p_vaddr-low,ph.p_filesz);
    }
    for(const auto& ph:phdrs) {
        if(ph.p_type!=PT_LOAD)continue;
        const uint64_t start=ph.p_vaddr&~(kPage-1),end=(ph.p_vaddr+ph.p_memsz+kPage-1)&~(kPage-1);
        int prot=0;if(ph.p_flags&PF_R)prot|=kPROT_READ;if(ph.p_flags&PF_W)prot|=kPROT_WRITE;if((ph.p_flags&PF_X) && !raw->arm64)prot|=kPROT_EXEC;
        DWORD old=0;VirtualProtect(raw->base+start-low,end-start,page_protection(prot),&old);
    }
    for(const auto& ph:phdrs) {
        if(ph.p_type==6){raw->phdr=reinterpret_cast<const Elf64_Phdr*>(at(ph.p_vaddr));break;}  // PT_PHDR
        if(ph.p_type==PT_LOAD && header.e_phoff>=ph.p_offset && header.e_phoff<ph.p_offset+ph.p_filesz)
            raw->phdr=reinterpret_cast<const Elf64_Phdr*>(at(ph.p_vaddr+header.e_phoff-ph.p_offset));
    }
    raw->phnum=header.e_phnum;
    if(original_mode())adr_bionic::register_library(reinterpret_cast<uintptr_t>(raw->base),reinterpret_cast<uintptr_t>(raw->base)+raw->span);
    // IFUNC resolvers (libc.so's memset) run once the code is rewritten and executable.
    if(arm_mode() && !raw->ifuncs.empty())adr_bionic::ensure_thread();
    for(const auto& f:raw->ifuncs)*f.where=reinterpret_cast<uint64_t>(ifunc_value(reinterpret_cast<void*>(f.resolver)))+f.addend;
    std::string stubs;for(const auto& n:raw->stubbed)if(stubs.size()<1500)stubs+=" "+n;
    if(counts.data)adr_bionic::log_line("ANDRODOS_APP_NATIVE_DATA %s holds data between its code: %zu places that look like system calls or thread accesses left alone",name.c_str(),counts.data);
    if(raw->arm64)
        adr_bionic::log_line("ANDRODOS_APP_NATIVE loaded %s symbols=%zu needed=%zu libc=original abi=arm64-v8a ifuncs=%zu tls_module=%zu stubbed=%zu%s",
            name.c_str(),raw->symbols,raw->needed.size(),raw->ifuncs.size(),raw->tls_module,raw->stubbed.size(),stubs.c_str());
    else if(original_mode())
        adr_bionic::log_line("ANDRODOS_APP_NATIVE loaded %s symbols=%zu needed=%zu libc=original fs_tp=%zu fs_canary=%zu fs_tls=%zu fs_unrewritten=%zu syscall_stubs=%zu syscall_traps=%zu ifuncs=%zu decoded=%zu eh_frame=%d tls_module=%zu stubbed=%zu%s",
            name.c_str(),raw->symbols,raw->needed.size(),counts.tp,counts.canary,counts.tls,counts.unrewritten,counts.stubs,counts.traps,raw->ifuncs.size(),
            counts.instructions,counts.eh_frame?1:0,raw->tls_module,raw->stubbed.size(),stubs.c_str());
    // Java's Math copy of libm.so is the runtime's, not the app's: its own line, so the app's
    // native list (and the tests over it) holds only what the app itself loaded.
    else if(math_subset_load)adr_bionic::log_line("ANDRODOS_APP_MATH_LIBM loaded libm.so libc=subset symbols=%zu needed=%zu canary_rewrites=%zu fs_other=%zu stubbed=%zu%s",
        raw->symbols,raw->needed.size(),rewritten,fs_other,raw->stubbed.size(),stubs.c_str());
    else adr_bionic::log_line("ANDRODOS_APP_NATIVE loaded %s symbols=%zu needed=%zu canary_rewrites=%zu fs_other=%zu stubbed=%zu%s",name.c_str(),raw->symbols,
        raw->needed.size(),rewritten,fs_other,raw->stubbed.size(),stubs.c_str());
    std::fflush(stderr);
    if(original_mode() && (!arm_mode() || arm_tls_placed))adr_bionic::ensure_thread();
    if(original_mode() && raw->system && name=="libc.so" && !give_thread_functions(*raw,file))return nullptr;
    // Initializers: DT_INIT, then DT_INIT_ARRAY (bionic passes argc, argv, envp).
    using Init=void (SYSV*)(int,char**,char**);
    if(init)if(auto* f=at(init))reinterpret_cast<Init>(callable(f))(0,nullptr,nullptr);
    if(init_array && init_arraysz)if(const auto* list=reinterpret_cast<const uint64_t*>(at(init_array)))
        for(size_t i=0;i<init_arraysz/8;++i)if(list[i] && list[i]!=UINT64_MAX) {
            if(raw->arm64)adr_arm64::call(list[i],0,0,0);else reinterpret_cast<Init>(list[i])(0,nullptr,nullptr);
        }
    return raw;
}
}

// ------------------------------------------------- libdl (original mode) ----
// What the original libdl.so asks of the linker (through the glue's __loader_* functions):
// dlopen of the app's own libraries (by name, from the caller's directory, or by guest path)
// and of the original system libraries, dlsym over a handle's library and its dependencies
// (RTLD_DEFAULT: every library in load order; RTLD_NEXT: those after the caller's),
// dladdr, dlerror. Libraries stay loaded: dlclose succeeds and keeps them.
namespace {
thread_local char dl_error[640];thread_local bool dl_error_pending=false;
void set_dl_error(const std::string& message){std::snprintf(dl_error,sizeof dl_error,"%s",message.c_str());dl_error_pending=true;}
char global_handle;  // dlopen(nullptr): the whole process
// libnetd_client.so: on Android, libc dlopens it at start-up and takes the netd client's
// functions from it; here the host gives only its DNS proxy (dnsOpenProxy, connected to the
// in-process netd DNS proxy of bionic_runtime.cpp), so getaddrinfo, gethostbyname and
// gethostbyaddr resolve as netd resolves for an app (NDK-HOST.md, "Name resolution"). Its
// socket, connect, accept4, send* and netIdForResolv stay libc's own.
char netd_client_handle;
// libEGL.so and libGLESv*.so (the app GL layer), libandroid.so and
// libjnigraphics.so (this module's subset) and liblog.so by name: dlsym gives
// what an import of them would bind to, or fails. So do AndroDosNdkLibrary's.
char gl_handle,android_handle,log_handle,sles_handle,vulkan_handle;
SYSV int netd_dns_open_proxy(){return adr_bionic::dns_open_proxy();}
SYSV void netd_init_dns_open_proxy(void* slot){if(slot)*static_cast<void**>(slot)=reinterpret_cast<void*>(&netd_dns_open_proxy);}
Library* library_containing(const void* address) {
    const auto* a=static_cast<const unsigned char*>(address);
    std::lock_guard<std::mutex> guard(phdr_lock);
    for(const auto& l:libraries)if(a>=l->base && a<l->base+l->span)return l.get();
    return nullptr;
}
void* open_library(const char* name,const void* caller,const Place* place) {
    std::lock_guard<std::recursive_mutex> guard(loader_lock);
    if(!name)return &global_handle;
    const std::string request(name);const auto slash=request.find_last_of('/');
    const std::string base=slash==std::string::npos?request:request.substr(slash+1);
    if(base.empty() || base.find_first_of("\\:")!=std::string::npos){set_dl_error("dlopen failed: bad library name \""+request+"\"");return nullptr;}
    {std::lock_guard<std::mutex> g(phdr_lock);for(const auto& l:libraries)if(l->name==base)return l.get();}
    if(request=="libnetd_client.so" && original_mode())return &netd_client_handle;
    if(gl_system_library(base) && app_gl_available())return &gl_handle;
    if(base=="libOpenSLES.so" && opensles_available())return &sles_handle;
    if(base=="libvulkan.so")return &vulkan_handle;
    if(android_library(base) || base=="libjnigraphics.so")return &android_handle;
    if(base=="liblog.so")return &log_handle;
    if(const void* ndk=AndroDosNdkLibrary(base.c_str()))return const_cast<void*>(ndk);
    std::wstring path,directory;
    if(slash!=std::string::npos) {
        const int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,request.c_str(),-1,nullptr,0);
        if(n<=1 || n>32768){set_dl_error("dlopen failed: bad path \""+request+"\"");return nullptr;}
        path.assign(static_cast<size_t>(n),L'\0');MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,request.c_str(),-1,path.data(),n);path.resize(static_cast<size_t>(n)-1);
        if(adr_system_mount::guest(path)!=ERROR_SUCCESS){set_dl_error("dlopen failed: \""+request+"\" is outside the guest file system");return nullptr;}
        directory=path.substr(0,path.find_last_of(L'\\'));
    } else if(original_system_library(base)) {
        if(!system_path(base,path)){set_dl_error("dlopen failed: library \""+base+"\" not found");return nullptr;}
        directory=system_directory();
    } else {
        Library* from=library_containing(caller);
        if(!from || from->system){std::lock_guard<std::mutex> g(phdr_lock);from=nullptr;for(const auto& l:libraries)if(!l->system){from=l.get();break;}}
        if(!from){set_dl_error("dlopen failed: library \""+base+"\" not found");return nullptr;}
        directory=from->directory;path=directory+L"\\"+std::wstring(base.begin(),base.end());
    }
    if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES){set_dl_error("dlopen failed: library \""+request+"\" not found");return nullptr;}
    loader_error[0]=0;const bool outer_missing=missing_imports;missing_imports=false;
    size_t before;{std::lock_guard<std::mutex> g(phdr_lock);before=libraries.size();}
    Library* loaded=load(path,directory,base,0,place);
    if(!loaded){std::lock_guard<std::mutex> g(phdr_lock);libraries.resize(before);set_dl_error(std::string("dlopen failed: ")+loader_error);}
    missing_imports=outer_missing;
    return loaded;
}
SYSV void* hook_dlopen(const char* name,int,const void* caller){return open_library(name,caller,nullptr);}
// Of ANDROID_DLEXT_*: the reserved address and its hint. RELRO sharing (0x4 writes the pages to
// a file, 0x8 maps them from it) saves memory between processes; every process here relocates its
// own, which gives the same library. A namespace (0x200) has the same view as every other here.
SYSV void* hook_dlopen_ext(const char* name,int,const adr_bionic::DlextInfo* info,const void* caller) {
    const Place place{static_cast<unsigned char*>(info->reserved_addr),info->reserved_size,(info->flags&1)!=0};
    if(const uint64_t other=info->flags&~uint64_t{0x3|0x4|0x8|0x200|0x400})
        adr_bionic::log_line("ANDRODOS_BIONIC android_dlopen_ext of %s: flags 0x%llx have no effect",name?name:"(null)",static_cast<unsigned long long>(other));
    return open_library(name,caller,(info->flags&3) && place.address?&place:nullptr);
}
SYSV void* hook_dlsym(void* handle,const char* symbol,const char*,const void* caller) {
    std::lock_guard<std::recursive_mutex> guard(loader_lock);
    if(!symbol){set_dl_error("dlsym failed: no symbol name");return nullptr;}
    if(handle==&netd_client_handle) {
        if(arm32_mode() && !std::strcmp(symbol,"netdClientInitDnsOpenProxy"))return arm32_import(symbol);
        if(!std::strcmp(symbol,"netdClientInitDnsOpenProxy"))return reinterpret_cast<void*>(&netd_init_dns_open_proxy);
        set_dl_error(std::string("dlsym failed: undefined symbol: ")+symbol);return nullptr;
    }
    if(handle==&gl_handle || handle==&android_handle || handle==&log_handle || handle==&sles_handle || handle==&vulkan_handle || AndroDosNdkIsLibrary(handle)) {
        void* address=handle==&gl_handle?gl_import(symbol):handle==&android_handle?(AndroDosNdkImportOnly(symbol)?nullptr:android_import(symbol)):handle==&sles_handle?opensles_import(symbol):
            handle==&vulkan_handle?vulkan_import(symbol):handle==&log_handle?(liblog_symbol(symbol)?system_import(symbol):nullptr):AndroDosNdkLibrarySymbol(handle,symbol);
        address=for_app(symbol,address);
        if(!address)set_dl_error(std::string("dlsym failed: undefined symbol: ")+symbol);
        return address;
    }
    std::vector<Library*> scope;
    {
        std::lock_guard<std::mutex> g(phdr_lock);
        if(!handle || handle==&global_handle){for(const auto& l:libraries)scope.push_back(l.get());}
        else if(handle==reinterpret_cast<void*>(-1L)) {
            const auto* a=static_cast<const unsigned char*>(caller);bool after=false;
            for(const auto& l:libraries){if(after)scope.push_back(l.get());if(a>=l->base && a<l->base+l->span)after=true;}
        } else {
            for(const auto& l:libraries)if(l.get()==handle)scope.push_back(l.get());
            if(scope.empty()){set_dl_error("dlsym failed: invalid handle");return nullptr;}
        }
    }
    if(handle && handle!=&global_handle && handle!=reinterpret_cast<void*>(-1L))for(Library* d:lookup_order(*scope[0]))scope.push_back(d);
    for(Library* l:scope)if(const auto* s=find_symbol(*l,symbol))return defined_value(*l,*s);
    set_dl_error(std::string("dlsym failed: undefined symbol: ")+symbol);return nullptr;
}
SYSV int hook_dlclose(void*){return 0;}
SYSV char* hook_dlerror(){if(!dl_error_pending)return nullptr;dl_error_pending=false;return dl_error;}
struct DlInfo {const char* fname;void* fbase;const char* sname;void* saddr;};
SYSV int hook_dladdr(const void* address,void* raw) {
    Library* l=library_containing(address);if(!l || !raw)return 0;
    auto* info=static_cast<DlInfo*>(raw);
    info->fname=l->name.c_str();info->fbase=l->base-l->min_vaddr;info->sname=nullptr;info->saddr=nullptr;
    const auto* a=static_cast<const unsigned char*>(address);const unsigned char* best=nullptr;
    for(size_t i=1;i<l->symbols;++i) {
        const auto& s=l->symtab[i];const unsigned type=s.st_info&0xf;
        if(s.st_shndx==SHN_UNDEF || !s.st_name || (type!=1 && type!=2 && type!=kSttGnuIfunc))continue;
        const unsigned char* start=l->base+s.st_value-l->min_vaddr;
        if(start<=a && (s.st_size==0 || a<start+s.st_size) && start>best){best=start;info->sname=l->strtab+s.st_name;info->saddr=const_cast<unsigned char*>(start);}
    }
    return 1;
}
uint32_t find_exidx32(uint32_t pc,int32_t* count) {
    const Library* l=library_containing(reinterpret_cast<const void*>(static_cast<uintptr_t>(pc)));
    if(count)*count=l?static_cast<int32_t>(l->exidx_count):0;
    return l?l->exidx:0;
}
const adr_bionic::LoaderHooks& loader_hooks() {
    static const adr_bionic::LoaderHooks hooks{&hook_dlopen,&hook_dlsym,&hook_dlclose,&hook_dlerror,&hook_dladdr,
        reinterpret_cast<int (SYSV*)(void*,void*)>(&app_dl_iterate_phdr),&hook_dlopen_ext,&find_exidx32};
    return hooks;
}
}

// Where an address lies in the loaded ELF libraries ("libc.so+0x1234 (memset+0x10)",
// "libc.so syscall stubs+0x40"), for fault reports. Returns 0 if no library holds it.
extern "C" int AndroDosAppElfAddressInfo(const void* address,char* out,size_t size) noexcept {
    if(!out || !size)return 0;
    out[0]=0;const auto* a=static_cast<const unsigned char*>(address);
    std::lock_guard<std::mutex> guard(phdr_lock);
    for(const auto& l:libraries) {
        if(a>=l->base && a<l->base+l->span) {
            const uint64_t vaddr=static_cast<uint64_t>(a-l->base)+l->min_vaddr;const char* best_name=nullptr;uint64_t best=0;
            for(size_t i=1;i<l->symbols;++i){const auto& s=l->symtab[i];
                if(s.st_shndx==SHN_UNDEF || !s.st_name || s.st_value>vaddr || s.st_value<best)continue;
                if(s.st_size && vaddr>=s.st_value+s.st_size)continue;best=s.st_value;best_name=l->strtab+s.st_name;}
            if(best_name)std::snprintf(out,size,"%s+0x%llx (%s+0x%llx)",l->name.c_str(),static_cast<unsigned long long>(vaddr),best_name,static_cast<unsigned long long>(vaddr-best));
            else std::snprintf(out,size,"%s+0x%llx",l->name.c_str(),static_cast<unsigned long long>(vaddr));
            return 1;
        }
        if(a>=l->base+l->span && a<l->base+l->span+kPage+kStubArea){std::snprintf(out,size,"%s canary/syscall stubs+0x%llx",l->name.c_str(),static_cast<unsigned long long>(a-l->base-l->span));return 1;}
    }
    return 0;
}
// android.os.Debug's native heap (framework_services.cpp): the original libc.so's mallinfo
// (usmblks, uordblks, fordblks), when the app's ELF code has loaded it.
bool AndroDosAppNativeHeap(uint64_t out[3]) {
    struct Mallinfo {size_t arena,ordblks,smblks,hblks,hblkhd,usmblks,fsmblks,uordblks,fordblks,keepcost;};
    void* address=nullptr;
    {
        std::lock_guard<std::recursive_mutex> guard(loader_lock);
        if(!original_mode() || !adr_bionic::glue_started())return false;
        Library* libc=nullptr;
        {std::lock_guard<std::mutex> g(phdr_lock);for(const auto& l:libraries)if(l->system && l->name=="libc.so")libc=l.get();}
        const auto* symbol=libc?find_symbol(*libc,"mallinfo"):nullptr;
        if(!symbol)return false;
        address=defined_value(*libc,*symbol);
    }
    adr_bionic::ensure_thread();
    Mallinfo info{};
    if(arm32_mode()) {  // returned through its first argument, ten words
        static auto* words=static_cast<uint32_t*>(adr_arm32::low_reserve(kPage,MEM_COMMIT,PAGE_READWRITE));static std::mutex lock;
        if(!words)return false;
        std::lock_guard<std::mutex> guard(lock);adr_arm32::call(address32(address),words);info.usmblks=words[5];info.uordblks=words[7];info.fordblks=words[8];
    } else if(arm_mode())adr_arm64::call_guest(reinterpret_cast<uint64_t>(address),nullptr,0,reinterpret_cast<uint64_t>(&info));  // returned through x8
    else info=reinterpret_cast<Mallinfo (SYSV*)()>(address)();
    out[0]=info.usmblks;out[1]=info.uordblks;out[2]=info.fordblks;
    return true;
}
// For a thread that enters ELF code other than through JNI (tests): its bionic thread pointer.
extern "C" void AndroDosAppElfEnterThread() noexcept {if(original_mode())adr_bionic::ensure_thread();}
// The same, exported for the resource module's threads that call apps' ELF
// callbacks (OpenSL ES buffer queues, art/framework/windows/opensles.cpp).
extern "C" __attribute__((visibility("default"))) void AndroDosArtVmEnterElfThread() noexcept {if(original_mode())adr_bionic::ensure_thread();}
// 32-bit ARM code: the same, with its own bionic.
namespace {namespace jni32 {void start();}}  // jni_arm32.inc
bool start_arm32() {
    if(libc_mode!=LibcMode::undecided)return fail_load("a 32-bit ARM library after x86-64 ones: one app runs one architecture");
    std::string error;std::wstring libc;
    if(!system_path("libc.so",libc,Libraries::arm32))return fail_load("this engine has no 32-bit ARM system libraries (/system/lib64/arm)");
    if(!adr_arm32::start(error))return fail_load("32-bit ARM app code cannot run: "+error);
    if(!decide_libc_mode())return false;
    if(libc_mode!=LibcMode::original)return fail_load("32-bit ARM app code needs the original libc");
    jni32::start();AndroDosWatchNativeMethods();
    return load(libc,system_directory(),"libc.so",0)!=nullptr;
}
// The first app library decides the process's architecture. For an arm64 one the translator starts,
// and arm64 libc.so is loaded before anything else (its TLS block has its place before any thread).
bool start_arm64_for(const std::wstring& path) {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
    if(file==INVALID_HANDLE_VALUE)return true;  // load() reports it
    Elf64_Ehdr header{};DWORD got=0;const BOOL read=ReadFile(file,&header,sizeof header,&got,nullptr);CloseHandle(file);
    if(!read || got!=sizeof header || std::memcmp(header.e_ident,ELFMAG,SELFMAG))return true;
    if(header.e_ident[EI_CLASS]==ELFCLASS32 && header.e_machine==EM_ARM)return start_arm32();
    if(header.e_machine!=EM_AARCH64)return true;
    if(libc_mode!=LibcMode::undecided)return fail_load("an arm64 library after x86-64 ones: one app runs one architecture");
    std::string error;std::wstring libc;
    if(!system_path("libc.so",libc,Libraries::arm64))return fail_load("this engine has no arm64 system libraries (/system/lib64/arm64)");
    if(!adr_arm64::start(error))return fail_load("arm64 app code cannot run: "+error);
    if(!decide_libc_mode())return false;
    if(libc_mode!=LibcMode::original)return fail_load("arm64 app code needs the original libc");
    return load(libc,system_directory(),"libc.so",0)!=nullptr;
}
// Called by the VM's dlopen for a file that starts with the ELF magic.
extern "C" void* AndroDosAppElfOpen(const wchar_t* path,char* error,size_t error_size) noexcept {
    // ELF code calls into this module (the subset, the system call layer) from any thread and at
    // any time, also from daemon threads still blocked in a call while the VM shuts down: the
    // module stays loaded for the life of the process, as the ELF libraries do (an unload under
    // such a thread ended an app with an access violation at exit).
    static const bool pinned=[]{HMODULE self=nullptr;
        return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
            reinterpret_cast<LPCWSTR>(reinterpret_cast<void*>(&AndroDosAppElfOpen)),&self)!=0;}();
    (void)pinned;
    try {
        std::wstring full(path);const auto slash=full.find_last_of(L"\\/");
        const std::wstring directory=slash==std::wstring::npos?L".":full.substr(0,slash);
        const std::wstring file=slash==std::wstring::npos?full:full.substr(slash+1);
        std::string name;for(wchar_t c:file)name.push_back(c<0x80?static_cast<char>(c):'?');
        std::lock_guard<std::recursive_mutex> guard(loader_lock);loader_error[0]=0;missing_imports=false;
        if((!adr_arm64::active() && !adr_arm32::active() && !start_arm64_for(full)) || !decide_libc_mode()){if(error && error_size)std::snprintf(error,error_size,"%s",loader_error);
            std::fprintf(stderr,"ANDRODOS_APP_NATIVE failed %s: %s\n",name.c_str(),loader_error);std::fflush(stderr);return nullptr;}
        const size_t before=libraries.size();
        Library* library=load(full,directory,name,0);
        // A failed load leaves no half-loaded library behind for a later call.
        if(!library){std::lock_guard<std::mutex> guard(phdr_lock);libraries.resize(before);}
        if(!library && error && error_size)std::snprintf(error,error_size,"%s",loader_error);
        if(!library){std::fprintf(stderr,"ANDRODOS_APP_NATIVE failed %s: %s\n",name.c_str(),loader_error);std::fflush(stderr);}
        return library;
    } catch(...) {if(error && error_size)std::snprintf(error,error_size,"allocation failed");return nullptr;}
}
// ------------------------------------------------- Java's Math over libm ----
// On Android, java.lang.Math (libcore's Math.c) and ART's math entry points
// (the slow calls of the Math intrinsics) are bionic's libm. The host's maths
// differ in the last place: pow(3424/4096, 1.7*2523/32) is one ulp low with
// the Windows runtime, which gave Read You's ZCAM palette a negative Iz and a
// NaN lightness ("Must provide Qz or Jz"). AndroDosArtVm.dll and
// libopenjdk.so link these functions with --wrap (art-vm-windows-java-build.py):
// each call goes to the original libm.so (/system/lib64, built from AOSP
// source) once it is staged. That copy is loaded on its own (the name
// "libm.so (java.lang.Math)", never an app's dependency) with its few libc
// imports bound to this module's subset, in either libc mode: the maths never
// start the original libc, whose environ and threads stay the app's (an app
// without native code has none). A runtime that does not stage libm.so, and
// calls made while it is being loaded, use the host's.
#define ANDRODOS_BIONIC_MATH(X) \
    X(sin,1) X(cos,1) X(tan,1) X(asin,1) X(acos,1) X(atan,1) X(atan2,2) X(exp,1) X(expm1,1) \
    X(log,1) X(log10,1) X(log1p,1) X(pow,2) X(cbrt,1) X(hypot,2) X(sinh,1) X(cosh,1) X(tanh,1) X(nextafter,2)
namespace {
#define ANDRODOS_MATH_INDEX(name,arity) kMath_##name,
enum BionicMathIndex {ANDRODOS_BIONIC_MATH(ANDRODOS_MATH_INDEX) kBionicMathCount};
#undef ANDRODOS_MATH_INDEX
#define ANDRODOS_MATH_NAME(name,arity) #name,
constexpr const char* kBionicMathNames[kBionicMathCount]={ANDRODOS_BIONIC_MATH(ANDRODOS_MATH_NAME)};
#undef ANDRODOS_MATH_NAME
void* bionic_math[kBionicMathCount]{};
// 0 not tried, 1 loading, 2 the original libm, 3 the host's maths.
std::atomic<int> bionic_math_state{0};
bool bionic_math_ready() {
    int state=bionic_math_state.load(std::memory_order_acquire);
    if(state==0 && bionic_math_state.compare_exchange_strong(state,1,std::memory_order_acq_rel)) {
        bool loaded=false;
        try {
            std::wstring path;
            if(system_path("libm.so",path,Libraries::x86_64)) {
                std::lock_guard<std::recursive_mutex> guard(loader_lock);loader_error[0]=0;missing_imports=false;
                {
                    const size_t before=libraries.size();
                    math_subset_load=true;
                    Library* library=load(path,path.substr(0,path.find_last_of(L"\\/")),"libm.so (java.lang.Math)",0);
                    math_subset_load=false;
                    if(!library){std::lock_guard<std::mutex> g(phdr_lock);libraries.resize(before);}
                    else {
                        loaded=true;
                        for(int i=0;i<kBionicMathCount;++i) {
                            const auto* s=find_symbol(*library,kBionicMathNames[i]);
                            bionic_math[i]=s?library->base+s->st_value-library->min_vaddr:nullptr;
                            loaded=loaded && bionic_math[i];
                        }
                    }
                }
                adr_bionic::log_line("ANDRODOS_MATH libm=%s%s%s",loaded?"original":"host",loaded?"":" reason=",loaded?"":loader_error);
                std::fflush(stderr);
            }
        } catch(...) {math_subset_load=false;loaded=false;}
        bionic_math_state.store(loaded?2:3,std::memory_order_release);
        state=loaded?2:3;
    }
    return state==2;
}
}
#define ANDRODOS_MATH_PARAMS_1 double a
#define ANDRODOS_MATH_PARAMS_2 double a,double b
#define ANDRODOS_MATH_ARGS_1 a
#define ANDRODOS_MATH_ARGS_2 a,b
#define ANDRODOS_MATH_WRAP(name,arity) \
extern "C" double __real_##name(ANDRODOS_MATH_PARAMS_##arity); \
extern "C" double __wrap_##name(ANDRODOS_MATH_PARAMS_##arity) { \
    if(bionic_math_ready()) \
        return reinterpret_cast<double (SYSV*)(ANDRODOS_MATH_PARAMS_##arity)>(bionic_math[kMath_##name])(ANDRODOS_MATH_ARGS_##arity); \
    return __real_##name(ANDRODOS_MATH_ARGS_##arity); \
}
ANDRODOS_BIONIC_MATH(ANDRODOS_MATH_WRAP)
#undef ANDRODOS_MATH_WRAP
// ------------------------------------------------------------ JNI bridge ----
// ART calls native methods and JNI_OnLoad in the System V convention, but
// the JNIEnv and JavaVM function tables hold its Windows-convention C++
// functions (AOSP's jni.h declares the table members without JNICALL). An
// ELF library calls the tables in the System V convention, so it gets a
// shadow JNIEnv/JavaVM: { System V table, the real pointer }. Every entry
// point ART calls (Java_* found by dlsym, JNI_OnLoad, RegisterNatives
// methods) is reached through a thunk that swaps the real JNIEnv/JavaVM for
// its shadow before jumping to the library's function (@CriticalNative methods
// get no JNIEnv, and nothing is swapped).
namespace {
// own: its own address, which tells it from a real JNIEnv. The table does not: an app may put a copy of it, with
// functions of its own, in its JNIEnv, and calls through that go on working (Chromium's lockPixels ended here).
struct ShadowEnv {const void* table;JNIEnv* real;const ShadowEnv* own;};
struct ShadowVm {const void* table;JavaVM* real;};
std::mutex shadow_lock;std::unordered_map<JNIEnv*,ShadowEnv*> shadow_envs;std::unordered_map<JavaVM*,ShadowVm*> shadow_vms;
void** sysv_env_table=nullptr;void** sysv_vm_table=nullptr;
void build_tables();
JNIEnv* real_env(JNIEnv* shadow){return reinterpret_cast<ShadowEnv*>(shadow)->real;}
}
extern "C" SYSV JNIEnv* adr_shadow_env(JNIEnv* real) {
    // Original mode: a thread entering ELF code needs its bionic thread pointer.
    if(original_mode())adr_bionic::ensure_thread();
    if(!real)return nullptr;
    thread_local JNIEnv* last_real=nullptr;thread_local JNIEnv* last_shadow=nullptr;
    if(real==last_real)return last_shadow;
    std::lock_guard<std::mutex> guard(shadow_lock);build_tables();
    auto& slot=shadow_envs[real];
    if(!slot){slot=new ShadowEnv{sysv_env_table,real,nullptr};slot->own=slot;}
    last_real=real;last_shadow=reinterpret_cast<JNIEnv*>(slot);return last_shadow;
}
extern "C" SYSV JavaVM* adr_shadow_vm(JavaVM* real) {
    if(original_mode())adr_bionic::ensure_thread();
    if(!real)return nullptr;
    std::lock_guard<std::mutex> guard(shadow_lock);build_tables();
    auto& slot=shadow_vms[real];
    if(!slot)slot=new ShadowVm{sysv_vm_table,real};
    return reinterpret_cast<JavaVM*>(slot);
}
// A native method's first argument is the thread's JNIEnv, except for a @CriticalNative one: ART
// passes it the method's own arguments alone (YouTube's UpbArena.jniFuse(long, long)), and
// whatever is in rdi then belongs to the app and stays as it is. The method may be called by
// address from compiled code, so the thunk decides by what it gets, not by how it was made.
extern "C" SYSV void* adr_entry_env(void* first) {
    thread_local void* known=nullptr;  // this thread's JNIEnv
    if(first && first!=known) {
        JavaVM* vm=nullptr;jsize count=0;void* env=nullptr;
        if(JNI_GetCreatedJavaVMs(&vm,1,&count)==JNI_OK && count && vm->GetEnv(&env,JNI_VERSION_1_6)==JNI_OK)known=env;
    }
    if(first && first==known)return adr_shadow_env(static_cast<JNIEnv*>(first));
    if(original_mode())adr_bionic::ensure_thread();
    return first;
}
// Entry swaps (System V): rdi holds the real JNIEnv/JavaVM, r11 the target.
// All argument registers and the stack arguments stay as ART passed them.
#define ADR_SWAP_ENTRY(name,lookup) \
    __asm__(".text\n.globl " #name "\n.p2align 4\n" #name ":\n" \
        "  subq $184, %rsp\n" \
        "  movq %rsi, 0(%rsp)\n  movq %rdx, 8(%rsp)\n  movq %rcx, 16(%rsp)\n  movq %r8, 24(%rsp)\n  movq %r9, 32(%rsp)\n  movq %r11, 40(%rsp)\n" \
        "  movdqu %xmm0, 48(%rsp)\n  movdqu %xmm1, 64(%rsp)\n  movdqu %xmm2, 80(%rsp)\n  movdqu %xmm3, 96(%rsp)\n" \
        "  movdqu %xmm4, 112(%rsp)\n  movdqu %xmm5, 128(%rsp)\n  movdqu %xmm6, 144(%rsp)\n  movdqu %xmm7, 160(%rsp)\n" \
        "  call " #lookup "\n" \
        "  movq 0(%rsp), %rsi\n  movq 8(%rsp), %rdx\n  movq 16(%rsp), %rcx\n  movq 24(%rsp), %r8\n  movq 32(%rsp), %r9\n  movq 40(%rsp), %r11\n" \
        "  movdqu 48(%rsp), %xmm0\n  movdqu 64(%rsp), %xmm1\n  movdqu 80(%rsp), %xmm2\n  movdqu 96(%rsp), %xmm3\n" \
        "  movdqu 112(%rsp), %xmm4\n  movdqu 128(%rsp), %xmm5\n  movdqu 144(%rsp), %xmm6\n  movdqu 160(%rsp), %xmm7\n" \
        "  addq $184, %rsp\n  movq %rax, %rdi\n  jmp *%r11\n");
extern "C" void adr_env_entry();
extern "C" void adr_vm_entry();
ADR_SWAP_ENTRY(adr_env_entry,adr_entry_env)
ADR_SWAP_ENTRY(adr_vm_entry,adr_shadow_vm)
// Generic table adapter (System V in, Windows out) for functions with up to
// six integer/pointer arguments and no floating-point ones: eax holds the
// table slot; the real JNIEnv/JavaVM is the shadow's second word.
__asm__(".text\n.globl adr_jni_generic\n.p2align 4\nadr_jni_generic:\n"
    "  pushq %rbp\n  movq %rsp, %rbp\n  subq $48, %rsp\n"
    "  movq 8(%rdi), %r10\n  movq (%r10), %r11\n  movq (%r11,%rax,8), %r11\n"
    "  movq %r8, 32(%rsp)\n  movq %r9, 40(%rsp)\n"
    "  movq %rcx, %r9\n  movq %rdx, %r8\n  movq %rsi, %rdx\n  movq %r10, %rcx\n"
    "  call *%r11\n  leave\n  ret\n");
extern "C" void adr_jni_generic();
namespace {
// Executable thunks: per table slot (mov eax, slot; jmp generic) and per
// native entry point (r11 = target; jmp swap entry).
// Thunks live in 64 KiB sections mapped twice: written through a read-write view, executed
// through a read-execute view whose protection never changes, so a thread running a thunk
// (a JNI entry, a stub) never meets a page another thread made writable to add one.
std::mutex thunk_lock;unsigned char* thunk_write=nullptr;unsigned char* thunk_exec=nullptr;size_t thunk_used=0;constexpr size_t kThunkPage=65536;
void* emit_thunk(const unsigned char* code,size_t size) {
    std::lock_guard<std::mutex> guard(thunk_lock);
    if(!thunk_exec || thunk_used+size>kThunkPage) {
        HANDLE section=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_EXECUTE_READWRITE|SEC_COMMIT,0,kThunkPage,nullptr);
        if(!section)return nullptr;
        void* w=MapViewOfFile(section,FILE_MAP_WRITE,0,0,kThunkPage);
        void* x=MapViewOfFile(section,FILE_MAP_READ|FILE_MAP_EXECUTE,0,0,kThunkPage);
        CloseHandle(section);
        if(!w || !x){if(w)UnmapViewOfFile(w);if(x)UnmapViewOfFile(x);return nullptr;}
        thunk_write=static_cast<unsigned char*>(w);thunk_exec=static_cast<unsigned char*>(x);thunk_used=0;
    }
    std::memcpy(thunk_write+thunk_used,code,size);
    unsigned char* at=thunk_exec+thunk_used;thunk_used+=(size+15)&~size_t(15);
    FlushInstructionCache(GetCurrentProcess(),at,size);
    return at;
}
void* slot_thunk(uint32_t slot) {
    unsigned char code[18]={0xb8,0,0,0,0, 0x49,0xbb,0,0,0,0,0,0,0,0, 0x41,0xff,0xe3};
    std::memcpy(code+1,&slot,4);const uint64_t target=reinterpret_cast<uint64_t>(&adr_jni_generic);std::memcpy(code+7,&target,8);
    return emit_thunk(code,sizeof(code));
}
void* entry_thunk(void* target,void (*swap)()) {
    unsigned char code[23]={0x49,0xbb,0,0,0,0,0,0,0,0, 0x48,0xb8,0,0,0,0,0,0,0,0, 0xff,0xe0,0x90};
    const uint64_t t=reinterpret_cast<uint64_t>(target),w=reinterpret_cast<uint64_t>(swap);
    std::memcpy(code+2,&t,8);std::memcpy(code+12,&w,8);return emit_thunk(code,sizeof(code));
}
std::mutex entries_lock;std::unordered_map<void*,void*> env_entries;
void* env_entry(void* target) {
    std::lock_guard<std::mutex> guard(entries_lock);auto& slot=env_entries[target];
    if(!slot)slot=entry_thunk(callable(target),&adr_env_entry);
    return slot;
}

// Method parameter kinds (the shorty after the return type), from
// reflection, cached per method.
std::mutex shorty_lock;std::unordered_map<jmethodID,std::string> shorties;
std::string parameter_kinds(JNIEnv* env,jclass clazz,jmethodID method,bool is_static) {
    {std::lock_guard<std::mutex> guard(shorty_lock);auto it=shorties.find(method);if(it!=shorties.end())return it->second;}
    std::string kinds;
    jobject reflected=env->ToReflectedMethod(clazz,method,is_static?JNI_TRUE:JNI_FALSE);
    jclass executable=env->FindClass("java/lang/reflect/Executable");
    jclass type=env->FindClass("java/lang/Class");
    if(reflected && executable && type) {
        jmethodID get=env->GetMethodID(executable,"getParameterTypes","()[Ljava/lang/Class;");
        jmethodID name=env->GetMethodID(type,"getName","()Ljava/lang/String;");
        auto parameters=static_cast<jobjectArray>(get?env->CallObjectMethodA(reflected,get,nullptr):nullptr);
        const jsize count=parameters?env->GetArrayLength(parameters):0;
        for(jsize i=0;i<count;++i) {
            jobject c=env->GetObjectArrayElement(parameters,i);
            auto n=static_cast<jstring>(name?env->CallObjectMethodA(c,name,nullptr):nullptr);
            const char* text=n?env->GetStringUTFChars(n,nullptr):nullptr;
            char k='L';
            if(text) {
                const std::string t(text);
                if(t=="int")k='I';else if(t=="long")k='J';else if(t=="float")k='F';else if(t=="double")k='D';
                else if(t=="boolean")k='Z';else if(t=="byte")k='B';else if(t=="char")k='C';else if(t=="short")k='S';
                env->ReleaseStringUTFChars(n,text);
            }
            kinds.push_back(k);
            if(n)env->DeleteLocalRef(n);if(c)env->DeleteLocalRef(c);
        }
        if(parameters)env->DeleteLocalRef(parameters);
    }
    if(reflected)env->DeleteLocalRef(reflected);if(executable)env->DeleteLocalRef(executable);if(type)env->DeleteLocalRef(type);
    std::lock_guard<std::mutex> guard(shorty_lock);shorties[method]=kinds;return kinds;
}
// Arguments of a System V va_list as a jvalue array, by parameter kind
// (variadic promotion: small integers as int, float as double).
std::vector<jvalue> arguments(const std::string& kinds,SysVaList* ap) {
    std::vector<jvalue> values(kinds.size());
    for(size_t i=0;i<kinds.size();++i) {
        switch(kinds[i]) {
        case 'Z':values[i].z=static_cast<jboolean>(va_gp(ap));break;
        case 'B':values[i].b=static_cast<jbyte>(va_gp(ap));break;
        case 'C':values[i].c=static_cast<jchar>(va_gp(ap));break;
        case 'S':values[i].s=static_cast<jshort>(va_gp(ap));break;
        case 'I':values[i].i=static_cast<jint>(va_gp(ap));break;
        case 'J':values[i].j=static_cast<jlong>(va_gp(ap));break;
        case 'F':values[i].f=static_cast<jfloat>(va_fp(ap));break;
        case 'D':values[i].d=va_fp(ap);break;
        default:values[i].l=reinterpret_cast<jobject>(va_gp(ap));break;
        }
    }
    return values;
}
}
// The va_list forms (System V va_list) and the variadic forms (assembly
// stubs that build one) of Call*Method, CallNonvirtual*Method,
// CallStatic*Method and NewObject, through the jvalue (A) forms.
#define ADR_CALL_FORMS(Type,jtype) \
extern "C" SYSV jtype adr_Call##Type##MethodV(JNIEnv* s,jobject o,jmethodID m,SysVaList* ap) { \
    JNIEnv* e=real_env(s);jclass c=e->GetObjectClass(o);auto v=arguments(parameter_kinds(e,c,m,false),ap);e->DeleteLocalRef(c); \
    return e->Call##Type##MethodA(o,m,v.data());} \
extern "C" SYSV jtype adr_CallNonvirtual##Type##MethodV(JNIEnv* s,jobject o,jclass c,jmethodID m,SysVaList* ap) { \
    JNIEnv* e=real_env(s);auto v=arguments(parameter_kinds(e,c,m,false),ap);return e->CallNonvirtual##Type##MethodA(o,c,m,v.data());} \
extern "C" SYSV jtype adr_CallStatic##Type##MethodV(JNIEnv* s,jclass c,jmethodID m,SysVaList* ap) { \
    JNIEnv* e=real_env(s);auto v=arguments(parameter_kinds(e,c,m,true),ap);return e->CallStatic##Type##MethodA(c,m,v.data());} \
extern "C" SYSV jtype adr_Call##Type##Method(JNIEnv*,jobject,jmethodID,...); \
extern "C" SYSV jtype adr_CallNonvirtual##Type##Method(JNIEnv*,jobject,jclass,jmethodID,...); \
extern "C" SYSV jtype adr_CallStatic##Type##Method(JNIEnv*,jclass,jmethodID,...);
#define ADR_CALL_STUBS(Type) \
ADR_SYSV_VARIADIC(adr_Call##Type##Method,adr_Call##Type##MethodV,3,rcx) \
ADR_SYSV_VARIADIC(adr_CallNonvirtual##Type##Method,adr_CallNonvirtual##Type##MethodV,4,r8) \
ADR_SYSV_VARIADIC(adr_CallStatic##Type##Method,adr_CallStatic##Type##MethodV,3,rcx)
#define ADR_JNI_TYPES(X) X(Object,jobject) X(Boolean,jboolean) X(Byte,jbyte) X(Char,jchar) X(Short,jshort) \
    X(Int,jint) X(Long,jlong) X(Float,jfloat) X(Double,jdouble)
ADR_JNI_TYPES(ADR_CALL_FORMS)
#define ADR_STUBS_OF(Type,jtype) ADR_CALL_STUBS(Type)
ADR_JNI_TYPES(ADR_STUBS_OF)
extern "C" SYSV void adr_CallVoidMethodV(JNIEnv* s,jobject o,jmethodID m,SysVaList* ap) {
    JNIEnv* e=real_env(s);jclass c=e->GetObjectClass(o);auto v=arguments(parameter_kinds(e,c,m,false),ap);e->DeleteLocalRef(c);e->CallVoidMethodA(o,m,v.data());}
extern "C" SYSV void adr_CallNonvirtualVoidMethodV(JNIEnv* s,jobject o,jclass c,jmethodID m,SysVaList* ap) {
    JNIEnv* e=real_env(s);auto v=arguments(parameter_kinds(e,c,m,false),ap);e->CallNonvirtualVoidMethodA(o,c,m,v.data());}
extern "C" SYSV void adr_CallStaticVoidMethodV(JNIEnv* s,jclass c,jmethodID m,SysVaList* ap) {
    JNIEnv* e=real_env(s);auto v=arguments(parameter_kinds(e,c,m,true),ap);e->CallStaticVoidMethodA(c,m,v.data());}
extern "C" SYSV jobject adr_NewObjectV(JNIEnv* s,jclass c,jmethodID m,SysVaList* ap) {
    JNIEnv* e=real_env(s);auto v=arguments(parameter_kinds(e,c,m,false),ap);return e->NewObjectA(c,m,v.data());}
extern "C" SYSV void adr_CallVoidMethod(JNIEnv*,jobject,jmethodID,...);
extern "C" SYSV void adr_CallNonvirtualVoidMethod(JNIEnv*,jobject,jclass,jmethodID,...);
extern "C" SYSV void adr_CallStaticVoidMethod(JNIEnv*,jclass,jmethodID,...);
extern "C" SYSV jobject adr_NewObject(JNIEnv*,jclass,jmethodID,...);
ADR_CALL_STUBS(Void)
ADR_SYSV_VARIADIC(adr_NewObject,adr_NewObjectV,3,rcx)
namespace {
// Functions with floating-point arguments, and those that hand out or take
// entry points or the JavaVM.
SYSV void adr_SetFloatField(JNIEnv* s,jobject o,jfieldID f,jfloat v){real_env(s)->SetFloatField(o,f,v);}
SYSV void adr_SetDoubleField(JNIEnv* s,jobject o,jfieldID f,jdouble v){real_env(s)->SetDoubleField(o,f,v);}
SYSV void adr_SetStaticFloatField(JNIEnv* s,jclass c,jfieldID f,jfloat v){real_env(s)->SetStaticFloatField(c,f,v);}
SYSV void adr_SetStaticDoubleField(JNIEnv* s,jclass c,jfieldID f,jdouble v){real_env(s)->SetStaticDoubleField(c,f,v);}
SYSV jint adr_RegisterNatives(JNIEnv* s,jclass c,const JNINativeMethod* methods,jint count) {
    if(count<0 || (count && !methods))return JNI_ERR;
    std::vector<JNINativeMethod> wrapped(methods,methods+count);
    for(auto& m:wrapped)if(m.fnPtr)m.fnPtr=env_entry(m.fnPtr);
    return real_env(s)->RegisterNatives(c,wrapped.data(),count);
}
SYSV jint adr_GetJavaVM(JNIEnv* s,JavaVM** out) {
    JavaVM* vm=nullptr;const jint r=real_env(s)->GetJavaVM(&vm);
    if(out)*out=r==JNI_OK?adr_shadow_vm(vm):nullptr;return r;
}
JavaVM* real_vm(JavaVM* shadow){return reinterpret_cast<ShadowVm*>(shadow)->real;}
SYSV jint adr_DestroyJavaVM(JavaVM* v){return real_vm(v)->DestroyJavaVM();}
SYSV jint adr_AttachCurrentThread(JavaVM* v,JNIEnv** out,void* args) {
    JNIEnv* env=nullptr;const jint r=real_vm(v)->AttachCurrentThread(&env,args);
    if(out)*out=r==JNI_OK?adr_shadow_env(env):nullptr;return r;
}
SYSV jint adr_AttachCurrentThreadAsDaemon(JavaVM* v,JNIEnv** out,void* args) {
    JNIEnv* env=nullptr;const jint r=real_vm(v)->AttachCurrentThreadAsDaemon(&env,args);
    if(out)*out=r==JNI_OK?adr_shadow_env(env):nullptr;return r;
}
SYSV jint adr_DetachCurrentThread(JavaVM* v){return real_vm(v)->DetachCurrentThread();}
SYSV jint adr_GetEnv(JavaVM* v,void** out,jint version) {
    void* env=nullptr;const jint r=real_vm(v)->GetEnv(&env,version);
    if(out)*out=r==JNI_OK?static_cast<void*>(adr_shadow_env(static_cast<JNIEnv*>(env))):nullptr;return r;
}
// ---- the variadic JNI functions called by arm64 code
// AAPCS64's va_list: named and unnamed arguments share x0..x7 and v0..v7, then the stack.
struct Arm64VaList {const uint64_t* stack;const uint8_t* gr_top;const uint8_t* vr_top;int32_t gr_offset,vr_offset;};
uint64_t arm64_gp(Arm64VaList& a){if(a.gr_offset<0){const uint64_t v=*reinterpret_cast<const uint64_t*>(a.gr_top+a.gr_offset);a.gr_offset+=8;return v;}return *a.stack++;}
double arm64_fp(Arm64VaList& a) {
    double v;if(a.vr_offset<0){std::memcpy(&v,a.vr_top+a.vr_offset,8);a.vr_offset+=16;}else std::memcpy(&v,a.stack++,8);
    return v;
}
std::vector<jvalue> arguments(const std::string& kinds,Arm64VaList& a) {
    std::vector<jvalue> values(kinds.size());
    for(size_t i=0;i<kinds.size();++i) {
        jvalue& v=values[i];v.j=0;
        switch(kinds[i]) {
        case 'Z':v.z=static_cast<jboolean>(arm64_gp(a));break;case 'B':v.b=static_cast<jbyte>(arm64_gp(a));break;
        case 'C':v.c=static_cast<jchar>(arm64_gp(a));break;case 'S':v.s=static_cast<jshort>(arm64_gp(a));break;
        case 'I':v.i=static_cast<jint>(arm64_gp(a));break;case 'J':v.j=static_cast<jlong>(arm64_gp(a));break;
        case 'F':v.f=static_cast<jfloat>(arm64_fp(a));break;case 'D':v.d=arm64_fp(a);break;
        default:v.l=reinterpret_cast<jobject>(arm64_gp(a));break;
        }
    }
    return values;
}
constexpr size_t env_slot(size_t offset){return offset/sizeof(void*);}
// Call<Type>Method, CallNonvirtual<Type>Method, CallStatic<Type>Method and NewObject and their V
// forms, by table slot: jni.h orders each family by type, and each type as "...", V, A.
void arm64_jni_call(adr_arm64::State& s,uint64_t slot) {
    JNIEnv* e=real_env(reinterpret_cast<JNIEnv*>(s.x[0]));
    constexpr size_t instance=env_slot(offsetof(JNINativeInterface,CallObjectMethod)),nonvirtual=env_slot(offsetof(JNINativeInterface,CallNonvirtualObjectMethod)),
        statics=env_slot(offsetof(JNINativeInterface,CallStaticObjectMethod)),construct=env_slot(offsetof(JNINativeInterface,NewObject));
    const bool is_new=slot==construct || slot==construct+1,is_static=slot>=statics && slot<statics+30,is_nonvirtual=slot>=nonvirtual && slot<nonvirtual+30;
    const size_t base=is_new?construct:is_static?statics:is_nonvirtual?nonvirtual:instance,type=(slot-base)/3;const bool list=(slot-base)%3==1;
    const int named=is_nonvirtual?4:3;
    auto* object=reinterpret_cast<jobject>(s.x[1]);auto clazz=reinterpret_cast<jclass>(is_nonvirtual?s.x[2]:s.x[1]);
    auto* method=reinterpret_cast<jmethodID>(s.x[named-1]);
    uint64_t saved_x[8];alignas(16) uint64_t saved_v[16];
    Arm64VaList a;
    if(list)a=*reinterpret_cast<const Arm64VaList*>(s.x[named]);
    else {
        std::memcpy(saved_x,s.x,sizeof saved_x);std::memcpy(saved_v,s.v,sizeof saved_v);
        a={reinterpret_cast<const uint64_t*>(s.sp),reinterpret_cast<const uint8_t*>(saved_x+8),reinterpret_cast<const uint8_t*>(saved_v+16),-8*(8-named),-128};
    }
    std::string kinds;
    if(is_new || is_static || is_nonvirtual)kinds=parameter_kinds(e,clazz,method,is_static);
    else {jclass c=e->GetObjectClass(object);kinds=parameter_kinds(e,c,method,false);e->DeleteLocalRef(c);}
    const auto v=arguments(kinds,a);const jvalue* p=v.data();
    auto integer=[&](auto value){s.x[0]=static_cast<uint64_t>(static_cast<int64_t>(value));};
    auto floating=[&](auto value){s.v[0]=0;s.v[1]=0;std::memcpy(s.v,&value,sizeof value);};
    if(is_new){s.x[0]=reinterpret_cast<uint64_t>(e->NewObjectA(clazz,method,p));return;}
#define ADR_ARM64_CALL(Type) (is_static?e->CallStatic##Type##MethodA(clazz,method,p):is_nonvirtual?e->CallNonvirtual##Type##MethodA(object,clazz,method,p):e->Call##Type##MethodA(object,method,p))
    switch(type) {
    case 0:s.x[0]=reinterpret_cast<uint64_t>(ADR_ARM64_CALL(Object));break;
    case 1:integer(ADR_ARM64_CALL(Boolean));break;case 2:integer(ADR_ARM64_CALL(Byte));break;case 3:integer(ADR_ARM64_CALL(Char));break;
    case 4:integer(ADR_ARM64_CALL(Short));break;case 5:integer(ADR_ARM64_CALL(Int));break;case 6:integer(ADR_ARM64_CALL(Long));break;
    case 7:floating(ADR_ARM64_CALL(Float));break;case 8:floating(ADR_ARM64_CALL(Double));break;
    default:ADR_ARM64_CALL(Void);break;
    }
#undef ADR_ARM64_CALL
}
#include "jni_arm32.inc"
#include "ndk_arm32.inc"
void build_tables() {
    if(sysv_env_table)return;
    constexpr size_t env_slots=sizeof(JNINativeInterface)/sizeof(void*);
    auto** env=new void*[env_slots]();
    for(size_t i=4;i<env_slots;++i)env[i]=slot_thunk(static_cast<uint32_t>(i));
#define ADR_SET(member,function) env[offsetof(JNINativeInterface,member)/sizeof(void*)]=reinterpret_cast<void*>(&function);
#define ADR_SET_CALLS(Type,jtype) ADR_SET(Call##Type##Method,adr_Call##Type##Method) ADR_SET(Call##Type##MethodV,adr_Call##Type##MethodV) \
    ADR_SET(CallNonvirtual##Type##Method,adr_CallNonvirtual##Type##Method) ADR_SET(CallNonvirtual##Type##MethodV,adr_CallNonvirtual##Type##MethodV) \
    ADR_SET(CallStatic##Type##Method,adr_CallStatic##Type##Method) ADR_SET(CallStatic##Type##MethodV,adr_CallStatic##Type##MethodV)
    ADR_JNI_TYPES(ADR_SET_CALLS)
    ADR_SET_CALLS(Void,void)
    ADR_SET(NewObject,adr_NewObject) ADR_SET(NewObjectV,adr_NewObjectV)
    ADR_SET(SetFloatField,adr_SetFloatField) ADR_SET(SetDoubleField,adr_SetDoubleField)
    ADR_SET(SetStaticFloatField,adr_SetStaticFloatField) ADR_SET(SetStaticDoubleField,adr_SetStaticDoubleField)
    ADR_SET(RegisterNatives,adr_RegisterNatives) ADR_SET(GetJavaVM,adr_GetJavaVM)
#undef ADR_SET
    if(adr_arm64::active())for(size_t family:{offsetof(JNINativeInterface,CallObjectMethod),offsetof(JNINativeInterface,CallNonvirtualObjectMethod),
                                            offsetof(JNINativeInterface,CallStaticObjectMethod),offsetof(JNINativeInterface,NewObject)})
        for(size_t i=0;i<(family==offsetof(JNINativeInterface,NewObject)?3u:30u);++i)
            if(i%3!=2)env[env_slot(family)+i]=reinterpret_cast<void*>(adr_arm64::guest_function(&arm64_jni_call,env_slot(family)+i));
    sysv_env_table=env;
    constexpr size_t vm_slots=sizeof(JNIInvokeInterface)/sizeof(void*);
    auto** vm=new void*[vm_slots]();
#define ADR_SET(member,function) vm[offsetof(JNIInvokeInterface,member)/sizeof(void*)]=reinterpret_cast<void*>(&function);
    ADR_SET(DestroyJavaVM,adr_DestroyJavaVM) ADR_SET(AttachCurrentThread,adr_AttachCurrentThread)
    ADR_SET(DetachCurrentThread,adr_DetachCurrentThread) ADR_SET(GetEnv,adr_GetEnv)
    ADR_SET(AttachCurrentThreadAsDaemon,adr_AttachCurrentThreadAsDaemon)
#undef ADR_SET
    sysv_vm_table=vm;
}
}

// --------------------------------------------------------- libandroid.so ----
// The subset of the NDK's libandroid.so this module gives apps' ELF libraries
// (art/windows/NDK-HOST.md, "libandroid.so"). A library that links it loads;
// its imports from it bind to these System V forwarders, and every other
// libandroid function is the loud stub (the process stops naming it), as for
// any import with no implementation.
// - The asset API (AAssetManager_fromJava, _open, _openDir, AAssetDir_*,
//   AAsset_read, _seek, _seek64, _close, _getBuffer, _getLength(64),
//   _getRemainingLength(64), _isAllocated, _openFileDescriptor(64)): the original
//   frameworks/base native/android/asset_manager.cpp, compiled into the resource
//   module beside the AssetManager JNI (art/framework/windows/ndk_assets.cpp).
//   AAsset_openFileDescriptor's range is the original's; its descriptor is
//   the app's APK opened by its guest name (/data/app/<id>/base.apk, as
//   framework_activity.cpp names it) through the system call layer, so the
//   app's C library knows it (the resource module's own is a Windows one).
// - libjnigraphics.so: AndroidBitmap_getInfo, _lockPixels, _unlockPixels
//   (the resource module's ndk_assets.cpp over the original Bitmap JNI).
// - ALooper (forThread, prepare, acquire, release, pollOnce, pollAll, wake,
//   addFd, removeFd): system/core Looper.cpp's logic over the system call
//   layer's epoll and eventfd, so the app's descriptors (pipes, eventfds,
//   timerfds, sockets) are polled as on Android. A thread with a Java
//   MessageQueue has a native Looper bound to it: ALooper_forThread gives it,
//   and the queue's pollOnce (framework_queue.cpp, a Windows event the system
//   call layer sets on readiness changes) runs its descriptors' callbacks on
//   that thread, as Android's MessageQueue polls the thread's Looper.
//   Flutter's message loops (Aves) and Realm's scheduler use them.
#include "../../framework/windows/ndk_assets.h"
#include "../../framework/windows/ndk_windows.h"
namespace {
const AndroDosNdkAssets* ndk_assets() {
    static const AndroDosNdkAssets* table=[]()->const AndroDosNdkAssets* {
        HMODULE resources=GetModuleHandleW(L"AndroDosFrameworkResources.dll");
        using Get=const AndroDosNdkAssets* (*)();
        auto get=resources?reinterpret_cast<Get>(GetProcAddress(resources,"AndroDosNdkAssetFunctions")):nullptr;
        const AndroDosNdkAssets* found=get?get():nullptr;
        if(!found || found->size!=sizeof(AndroDosNdkAssets)) {
            std::fputs("ANDRODOS_APP_NATIVE libandroid assets unavailable (no resource module)\n",stderr);std::fflush(stderr);return nullptr;
        }
        return found;
    }();
    return table;
}
// The library passes its System V JNIEnv (the shadow); the resource module calls the real one.
JNIEnv* unshadowed(JNIEnv* env) {
    const auto* shadow=reinterpret_cast<const ShadowEnv*>(env);
    return shadow && shadow->own==shadow?shadow->real:env;  // a real one has its JavaVM in that place (JNIEnvExt)
}
SYSV void* a_manager_from_java(JNIEnv* env,jobject manager){auto* t=ndk_assets();return t && manager?t->manager_from_java(unshadowed(env),manager):nullptr;}
SYSV void* a_manager_open(void* m,const char* name,int mode){auto* t=ndk_assets();return t && m && name?t->manager_open(m,name,mode):nullptr;}
SYSV void* a_manager_open_dir(void* m,const char* name){auto* t=ndk_assets();return t && m && name?t->manager_open_dir(m,name):nullptr;}
SYSV const char* a_dir_next(void* d){return ndk_assets()->dir_next_file_name(d);}
SYSV void a_dir_rewind(void* d){ndk_assets()->dir_rewind(d);}
SYSV void a_dir_close(void* d){ndk_assets()->dir_close(d);}
SYSV int a_read(void* a,void* buffer,size_t count){return ndk_assets()->read(a,buffer,count);}
SYSV int64_t a_seek(void* a,int64_t offset,int whence){return ndk_assets()->seek64(a,offset,whence);}
SYSV void a_close(void* a){ndk_assets()->close(a);}
SYSV const void* a_buffer(void* a){return ndk_assets()->buffer(a);}
SYSV int64_t a_length(void* a){return ndk_assets()->length64(a);}
SYSV int64_t a_remaining(void* a){return ndk_assets()->remaining64(a);}
SYSV int a_allocated(void* a){return ndk_assets()->is_allocated(a);}
SYSV int a_open_fd(void* a,int64_t* start,int64_t* length) {
    int64_t s=0,l=0;
    if(!a || !start || !length || ndk_assets()->file_range64(a,&s,&l)!=0)return -1;  // compressed: as on Android
    char id[64]{};const DWORD n=GetEnvironmentVariableA("ANDRODOS_APP_ID",id,sizeof(id));
    bool valid=n>0 && n<=50 && id[0]!='.' && id[n-1]!='.' && !std::strstr(id,"..");
    for(DWORD i=0;valid && i<n;++i){const char c=id[i];valid=(c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c=='.' || c=='_';}
    if(!valid)return -1;
    const std::string apk=std::string("/data/app/")+id+"/base.apk";
    const int64_t fd=adr_bionic::host_syscall(257,-100,reinterpret_cast<int64_t>(apk.c_str()),0x80000);  // openat(AT_FDCWD, O_RDONLY|O_CLOEXEC)
    if(fd<0)return -1;
    *start=s;*length=l;return static_cast<int>(fd);
}
// libjnigraphics.so: AndroidBitmap_getInfo, _lockPixels, _unlockPixels, over the
// original Bitmap JNI of the resource module (art/framework/windows/ndk_assets.cpp).
const AndroDosNdkBitmaps* ndk_bitmaps() {
    static const AndroDosNdkBitmaps* table=[]()->const AndroDosNdkBitmaps* {
        HMODULE resources=GetModuleHandleW(L"AndroDosFrameworkResources.dll");
        using Get=const AndroDosNdkBitmaps* (*)();
        auto get=resources?reinterpret_cast<Get>(GetProcAddress(resources,"AndroDosNdkBitmapFunctions")):nullptr;
        const AndroDosNdkBitmaps* found=get?get():nullptr;
        if(!found || found->size!=sizeof(AndroDosNdkBitmaps)) {
            std::fputs("ANDRODOS_APP_NATIVE libjnigraphics unavailable (no Canvas profile in the resource module)\n",stderr);std::fflush(stderr);return nullptr;
        }
        return found;
    }();
    return table;
}
constexpr int kBitmapJniException=-2;  // ANDROID_BITMAP_RESULT_JNI_EXCEPTION
SYSV int bitmap_get_info(JNIEnv* env,jobject bitmap,AndroDosBitmapInfo* info){auto* t=ndk_bitmaps();return t?t->get_info(unshadowed(env),bitmap,info):kBitmapJniException;}
SYSV int bitmap_lock(JNIEnv* env,jobject bitmap,void** address){auto* t=ndk_bitmaps();return t?t->lock_pixels(unshadowed(env),bitmap,address):kBitmapJniException;}
SYSV int bitmap_unlock(JNIEnv* env,jobject bitmap){auto* t=ndk_bitmaps();return t?t->unlock_pixels(unshadowed(env),bitmap):kBitmapJniException;}
// ANativeWindow (libandroid.so): the resource module's windows over the
// compositor's buffer queues (art/framework/windows/app_gl.cpp, with EGL).
const AndroDosNdkWindows* ndk_windows() {
    static const AndroDosNdkWindows* table=[]()->const AndroDosNdkWindows* {
        HMODULE resources=GetModuleHandleW(L"AndroDosFrameworkResources.dll");
        using Get=const AndroDosNdkWindows* (*)();
        auto get=resources?reinterpret_cast<Get>(GetProcAddress(resources,"AndroDosNdkWindowFunctions")):nullptr;
        const AndroDosNdkWindows* found=get?get():nullptr;
        if(!found || found->size!=sizeof(AndroDosNdkWindows)) {
            std::fputs("ANDRODOS_APP_NATIVE libandroid windows unavailable (no app GL layer in the resource module)\n",stderr);std::fflush(stderr);return nullptr;
        }
        return found;
    }();
    return table;
}
SYSV ANativeWindow* window_from_surface(JNIEnv* env,jobject surface){auto* t=ndk_windows();return t && surface?t->from_surface(unshadowed(env),surface):nullptr;}
SYSV void window_acquire(ANativeWindow* w){if(auto* t=ndk_windows())t->acquire(w);}
SYSV void window_release(ANativeWindow* w){if(auto* t=ndk_windows())t->release(w);}
SYSV int32_t window_width(ANativeWindow* w){auto* t=ndk_windows();return t?t->width(w):-EINVAL;}
SYSV int32_t window_height(ANativeWindow* w){auto* t=ndk_windows();return t?t->height(w):-EINVAL;}
SYSV int32_t window_format(ANativeWindow* w){auto* t=ndk_windows();return t?t->format(w):-EINVAL;}
SYSV int32_t window_geometry(ANativeWindow* w,int32_t width,int32_t height,int32_t format){auto* t=ndk_windows();return t?t->set_buffers_geometry(w,width,height,format):-EINVAL;}
SYSV int32_t window_lock(ANativeWindow* w,ANativeWindow_Buffer* out,ARect* dirty){auto* t=ndk_windows();return t?t->lock(w,out,dirty):-EINVAL;}
SYSV int32_t window_unlock_post(ANativeWindow* w){auto* t=ndk_windows();return t?t->unlock_and_post(w):-EINVAL;}
// libnativewindow.so (also in libandroid.so): the compositor shows every
// buffer as sRGB, unrotated, at its own pace. Another data space or a
// transform is refused, as for a window that does not support it; a frame rate
// is a hint. AHardwareBuffer_* is ndk_buffer.cpp's.
SYSV int32_t window_set_data_space(ANativeWindow* w,int32_t space) {
    constexpr int32_t kSrgb=142671872,kSrgbLegacy=513;
    return window_format(w)<0 || (space && space!=kSrgb && space!=kSrgbLegacy)?-EINVAL:0;
}
SYSV int32_t window_data_space(ANativeWindow* w){return window_format(w)<0?-EINVAL:0;}  // ADATASPACE_UNKNOWN
SYSV int32_t window_set_transform(ANativeWindow* w,int32_t transform){return window_format(w)<0 || transform?-EINVAL:0;}
SYSV int32_t window_set_frame_rate(ANativeWindow* w,float rate,int8_t){return window_format(w)<0 || !(rate>=0)?-EINVAL:0;}
SYSV int32_t window_set_frame_rate_strategy(ANativeWindow* w,float rate,int8_t,int8_t){return window_set_frame_rate(w,rate,0);}
SYSV void window_allocate_buffers(ANativeWindow*){}
// ---- ALooper
constexpr int kLooperPollWake=-1,kLooperPollCallback=-2,kLooperPollTimeout=-3,kLooperPollError=-4;
constexpr int kLooperEventInput=1,kLooperEventOutput=2,kLooperEventError=4,kLooperEventHangup=8;
constexpr uint32_t kEpollIn=0x1,kEpollOut=0x4,kEpollErr=0x8,kEpollHup=0x10;
struct __attribute__((packed)) LooperEpollEvent {uint32_t events;uint64_t data;};
using LooperCallback=int (SYSV*)(int fd,int events,void* data);
struct LooperRequest {int fd=-1;int ident=0;int events=0;LooperCallback callback=nullptr;void* data=nullptr;uint64_t seq=0;};
struct LooperResponse {int events;LooperRequest request;};
struct NativeLooper {
    int epoll=-1,wake=-1;std::atomic<int> refs{1};bool allow_non_callbacks=false;
    jlong queue=0;HANDLE ready=nullptr;uint64_t source=0;
    std::mutex lock;std::map<int,LooperRequest> requests;uint64_t next_seq=1;
    std::vector<LooperResponse> responses;size_t response_index=0;  // the polling thread's
    ~NativeLooper() {
        if(ready){adr_bionic::watch_readiness(ready,false);CloseHandle(ready);}
        for(int fd:{epoll,wake})if(fd>=0)adr_bionic::host_syscall(3,fd);
    }
};
thread_local NativeLooper* t_looper=nullptr;
NativeLooper* make_looper(jlong queue) {
    auto* l=new NativeLooper;l->queue=queue;
    l->epoll=static_cast<int>(adr_bionic::host_syscall(291,0x80000));        // epoll_create1(EPOLL_CLOEXEC)
    l->wake=static_cast<int>(adr_bionic::host_syscall(290,0,0x800|0x80000));  // eventfd2(0, EFD_NONBLOCK|EFD_CLOEXEC)
    LooperEpollEvent wake{kEpollIn,static_cast<uint64_t>(l->wake)};
    if(l->epoll<0 || l->wake<0 || adr_bionic::host_syscall(233,l->epoll,1,l->wake,reinterpret_cast<int64_t>(&wake))<0) {
        adr_bionic::log_line("ANDRODOS_APP_NATIVE ALooper cannot make its epoll and wake descriptors (%d, %d)",l->epoll,l->wake);
        delete l;return nullptr;
    }
    return l;
}
void looper_release_ref(NativeLooper* l){if(l && l->refs.fetch_sub(1)==1)delete l;}
int looper_remove(NativeLooper& l,int fd,uint64_t seq) {
    std::lock_guard<std::mutex> guard(l.lock);
    auto it=l.requests.find(fd);if(it==l.requests.end() || (seq && it->second.seq!=seq))return 0;
    l.requests.erase(it);
    adr_bionic::host_syscall(233,l.epoll,2,fd,0);  // EPOLL_CTL_DEL (a closed descriptor already left)
    return 1;
}
// Looper::pollInner: waits, gathers the responses, runs the callbacks.
int looper_poll_inner(NativeLooper& l,int timeout) {
    l.responses.clear();l.response_index=0;
    adr_bionic::ensure_thread();
    LooperEpollEvent events[16];
    const int64_t n=adr_bionic::host_syscall(281,l.epoll,reinterpret_cast<int64_t>(events),16,timeout,0,8);
    if(n<0)return n==-EINTR?kLooperPollWake:kLooperPollError;
    if(n==0)return kLooperPollTimeout;
    int result=kLooperPollWake;
    for(int64_t i=0;i<n;++i) {
        const int fd=static_cast<int>(events[i].data);const uint32_t e=events[i].events;
        if(fd==l.wake){if(e&kEpollIn){uint64_t v;adr_bionic::host_syscall(0,l.wake,reinterpret_cast<int64_t>(&v),8);}continue;}
        int events_out=0;
        if(e&kEpollIn)events_out|=kLooperEventInput;if(e&kEpollOut)events_out|=kLooperEventOutput;
        if(e&kEpollErr)events_out|=kLooperEventError;if(e&kEpollHup)events_out|=kLooperEventHangup;
        std::lock_guard<std::mutex> guard(l.lock);
        auto it=l.requests.find(fd);
        if(it!=l.requests.end())l.responses.push_back({events_out,it->second});
    }
    for(auto& r:l.responses) {
        if(r.request.ident!=kLooperPollCallback)continue;
        const int keep=r.request.callback(r.request.fd,r.events,r.request.data);
        if(!keep)looper_remove(l,r.request.fd,r.request.seq);
        r.request.callback=nullptr;result=kLooperPollCallback;
    }
    return result;
}
int looper_poll_once(NativeLooper& l,int timeout,int* out_fd,int* out_events,void** out_data) {
    int result=0;
    for(;;) {
        while(l.response_index<l.responses.size()) {
            const auto& r=l.responses[l.response_index++];
            if(r.request.ident>=0) {
                if(out_fd)*out_fd=r.request.fd;if(out_events)*out_events=r.events;if(out_data)*out_data=r.request.data;
                return r.request.ident;
            }
        }
        if(result!=0){if(out_fd)*out_fd=0;if(out_events)*out_events=0;if(out_data)*out_data=nullptr;return result;}
        result=looper_poll_inner(l,timeout);
    }
}
// The Java MessageQueue of the calling thread (framework_queue.cpp), or 0.
}  // namespace
jlong AndroDosQueueForCurrentThread();
uint64_t AndroDosQueueAddSource(jlong id,HANDLE event,void (*callback)(JNIEnv*,void*),void* context);
namespace {
// A queue's source: the Looper's descriptors became ready (or another one did); its callbacks run
// on the queue's thread inside MessageQueue.nativePollOnce.
void looper_queue_source(JNIEnv*,void* context){looper_poll_inner(*static_cast<NativeLooper*>(context),0);}
NativeLooper* current_looper(bool create) {
    if(t_looper)return t_looper;
    if(const jlong queue=AndroDosQueueForCurrentThread())t_looper=make_looper(queue);
    else if(create)t_looper=make_looper(0);
    static std::atomic<bool> logged{false};
    if(t_looper && !logged.exchange(true))adr_bionic::log_line("ANDRODOS_APP_NATIVE libandroid ALooper first=%s",t_looper->queue?"java-queue":"native");
    return t_looper;
}
SYSV void* looper_for_thread(){return current_looper(false);}
SYSV void* looper_prepare(int opts) {
    NativeLooper* l=current_looper(true);
    if(l && (opts&1))l->allow_non_callbacks=true;  // ALOOPER_PREPARE_ALLOW_NON_CALLBACKS
    return l;
}
SYSV void looper_acquire(void* looper){if(looper)static_cast<NativeLooper*>(looper)->refs.fetch_add(1);}
SYSV void looper_release(void* looper){looper_release_ref(static_cast<NativeLooper*>(looper));}
SYSV int looper_poll_once_entry(int timeout,int* fd,int* events,void** data) {
    NativeLooper* l=t_looper;if(!l)return kLooperPollError;
    return looper_poll_once(*l,timeout,fd,events,data);
}
SYSV int looper_poll_all(int timeout,int* fd,int* events,void** data) {
    NativeLooper* l=t_looper;if(!l)return kLooperPollError;
    // Looper::pollAll: until a result other than a callback (with no timeout left to wait, a timeout).
    if(timeout<=0){for(;;){const int r=looper_poll_once(*l,timeout,fd,events,data);if(r!=kLooperPollCallback)return r;}}
    const ULONGLONG end=GetTickCount64()+static_cast<ULONGLONG>(timeout);
    for(;;) {
        const ULONGLONG now=GetTickCount64();const int left=now>=end?0:static_cast<int>(end-now);
        const int r=looper_poll_once(*l,left,fd,events,data);
        if(r!=kLooperPollCallback)return r;
        if(left==0)return kLooperPollTimeout;
    }
}
SYSV void looper_wake(void* looper) {
    if(!looper)return;
    const uint64_t one=1;adr_bionic::host_syscall(1,static_cast<NativeLooper*>(looper)->wake,reinterpret_cast<int64_t>(&one),8);
}
SYSV int looper_add_fd(void* looper,int fd,int ident,int events,LooperCallback callback,void* data) {
    if(!looper || fd<0)return -1;
    auto& l=*static_cast<NativeLooper*>(looper);
    if(!callback){if(!l.allow_non_callbacks || ident<0)return -1;}
    else ident=kLooperPollCallback;
    LooperEpollEvent e{(events&kLooperEventInput?kEpollIn:0u)|(events&kLooperEventOutput?kEpollOut:0u),static_cast<uint64_t>(fd)};
    {
        std::lock_guard<std::mutex> guard(l.lock);
        LooperRequest r;r.fd=fd;r.ident=ident;r.events=events;r.callback=callback;r.data=data;r.seq=l.next_seq++;
        const bool known=l.requests.count(fd)!=0;
        if(adr_bionic::host_syscall(233,l.epoll,known?3:1,fd,reinterpret_cast<int64_t>(&e))<0)return -1;  // EPOLL_CTL_MOD or ADD
        l.requests[fd]=r;
        if(l.queue && !l.ready) {
            // The thread's Java MessageQueue polls this Looper from now on.
            l.ready=CreateEventW(nullptr,FALSE,TRUE,nullptr);
            if(l.ready){adr_bionic::watch_readiness(l.ready,true);l.source=AndroDosQueueAddSource(l.queue,l.ready,looper_queue_source,&l);}
            if(!l.source)adr_bionic::log_line("ANDRODOS_APP_NATIVE ALooper cannot join the thread's MessageQueue");
        }
    }
    looper_wake(&l);
    return 1;
}
SYSV int looper_remove_fd(void* looper,int fd){return looper?looper_remove(*static_cast<NativeLooper*>(looper),fd,0):-1;}
#define ENTRY(name,function) {name,reinterpret_cast<void*>(&function)}
const ImportEntry kAndroidImports[]={
    ENTRY("AAssetManager_fromJava",a_manager_from_java),ENTRY("AAssetManager_open",a_manager_open),ENTRY("AAssetManager_openDir",a_manager_open_dir),
    ENTRY("AAssetDir_getNextFileName",a_dir_next),ENTRY("AAssetDir_rewind",a_dir_rewind),ENTRY("AAssetDir_close",a_dir_close),
    ENTRY("AAsset_read",a_read),ENTRY("AAsset_seek",a_seek),ENTRY("AAsset_seek64",a_seek),ENTRY("AAsset_close",a_close),
    ENTRY("AAsset_getBuffer",a_buffer),ENTRY("AAsset_getLength",a_length),ENTRY("AAsset_getLength64",a_length),
    ENTRY("AAsset_openFileDescriptor",a_open_fd),ENTRY("AAsset_openFileDescriptor64",a_open_fd),
    ENTRY("AAsset_getRemainingLength",a_remaining),ENTRY("AAsset_getRemainingLength64",a_remaining),ENTRY("AAsset_isAllocated",a_allocated),
    ENTRY("ALooper_forThread",looper_for_thread),ENTRY("ALooper_prepare",looper_prepare),ENTRY("ALooper_acquire",looper_acquire),
    ENTRY("ALooper_release",looper_release),ENTRY("ALooper_pollOnce",looper_poll_once_entry),ENTRY("ALooper_pollAll",looper_poll_all),
    ENTRY("ALooper_wake",looper_wake),ENTRY("ALooper_addFd",looper_add_fd),ENTRY("ALooper_removeFd",looper_remove_fd),
    ENTRY("ANativeWindow_fromSurface",window_from_surface),ENTRY("ANativeWindow_acquire",window_acquire),ENTRY("ANativeWindow_release",window_release),
    ENTRY("ANativeWindow_getWidth",window_width),ENTRY("ANativeWindow_getHeight",window_height),ENTRY("ANativeWindow_getFormat",window_format),
    ENTRY("ANativeWindow_setBuffersGeometry",window_geometry),ENTRY("ANativeWindow_lock",window_lock),ENTRY("ANativeWindow_unlockAndPost",window_unlock_post),
    ENTRY("ANativeWindow_setBuffersDataSpace",window_set_data_space),ENTRY("ANativeWindow_getBuffersDataSpace",window_data_space),
    ENTRY("ANativeWindow_getBuffersDefaultDataSpace",window_data_space),ENTRY("ANativeWindow_setBuffersTransform",window_set_transform),
    ENTRY("ANativeWindow_setFrameRate",window_set_frame_rate),ENTRY("ANativeWindow_setFrameRateWithChangeStrategy",window_set_frame_rate_strategy),
    ENTRY("ANativeWindow_tryAllocateBuffers",window_allocate_buffers),
    ENTRY("AndroidBitmap_getInfo",bitmap_get_info),ENTRY("AndroidBitmap_lockPixels",bitmap_lock),ENTRY("AndroidBitmap_unlockPixels",bitmap_unlock),
};
#undef ENTRY
// libvulkan.so: Android's Vulkan loader on a device without a Vulkan driver
// (AndroDos has no Vulkan: art/windows/NDK-HOST.md). The global commands
// answer as that loader does: instance version 1.3, no instance layers or
// extensions (a named layer is not present), and vkCreateInstance fails with
// VK_ERROR_INCOMPATIBLE_DRIVER; vkGetInstanceProcAddr gives the global
// commands and nothing else. Commands that need an instance are never
// reached; an import of one is the loud stub. Aves' libmpv.so links the
// library (matrix run 49393741511); Flutter falls back to OpenGL ES.
constexpr int32_t kVkSuccess=0,kVkErrorLayerNotPresent=-6,kVkErrorIncompatibleDriver=-9;
SYSV int32_t vk_enumerate_instance_version(uint32_t* version){if(version)*version=(1u<<22)|(3u<<12);return kVkSuccess;}
SYSV int32_t vk_enumerate_instance_extensions(const char* layer,uint32_t* count,void*) {
    if(layer){if(count)*count=0;return kVkErrorLayerNotPresent;}
    if(count)*count=0;return kVkSuccess;
}
SYSV int32_t vk_enumerate_instance_layers(uint32_t* count,void*){if(count)*count=0;return kVkSuccess;}
SYSV int32_t vk_create_instance(const void*,const void*,void** instance) {
    if(instance)*instance=nullptr;
    static std::atomic<bool> logged{false};
    if(!logged.exchange(true)){std::fputs("ANDRODOS_APP_NATIVE libvulkan vkCreateInstance=VK_ERROR_INCOMPATIBLE_DRIVER (no Vulkan driver)\n",stderr);std::fflush(stderr);}
    return kVkErrorIncompatibleDriver;
}
SYSV void vk_destroy_instance(void*,const void*){}  // only VK_NULL_HANDLE can reach it
SYSV void* vk_get_instance_proc_addr(void* instance,const char* name);
const ImportEntry kVulkanImports[]={
    {"vkEnumerateInstanceVersion",reinterpret_cast<void*>(&vk_enumerate_instance_version)},
    {"vkEnumerateInstanceExtensionProperties",reinterpret_cast<void*>(&vk_enumerate_instance_extensions)},
    {"vkEnumerateInstanceLayerProperties",reinterpret_cast<void*>(&vk_enumerate_instance_layers)},
    {"vkCreateInstance",reinterpret_cast<void*>(&vk_create_instance)},
    {"vkDestroyInstance",reinterpret_cast<void*>(&vk_destroy_instance)},
    {"vkGetInstanceProcAddr",reinterpret_cast<void*>(&vk_get_instance_proc_addr)},
};
SYSV void* vk_get_instance_proc_addr(void* instance,const char* name) {
    if(!name || instance)return nullptr;  // no instance can exist
    for(const auto& entry:kVulkanImports)if(std::strcmp(entry.name,name)==0 && std::strcmp(name,"vkDestroyInstance")!=0)return entry.address;
    return nullptr;
}
void* vulkan_import(const char* name) {
    if(!name)return nullptr;
    for(const auto& entry:kVulkanImports)if(std::strcmp(entry.name,name)==0)return entry.address;
    return nullptr;
}
// AConfiguration_* of the resource module (art/framework/windows/ndk_configuration.cpp).
using ConfigurationSymbol=void* (*)(const char*);
ConfigurationSymbol configuration_symbol() {
    static const ConfigurationSymbol symbol=[]()->ConfigurationSymbol {
        HMODULE resources=GetModuleHandleW(L"AndroDosFrameworkResources.dll");
        return resources?reinterpret_cast<ConfigurationSymbol>(GetProcAddress(resources,"AndroDosNdkConfigurationSymbol")):nullptr;
    }();
    return symbol;
}
void* android_import(const char* name) {
    if(!name)return nullptr;
    for(const auto& entry:kAndroidImports)if(std::strcmp(entry.name,name)==0) {
        // The window functions exist only with the app GL layer (else the loud stub).
        if(std::strncmp(name,"ANativeWindow_",14)==0 && !app_gl_available())return nullptr;
        return entry.address;
    }
    if(void* address=AndroDosNativeActivitySymbol(name))return address;  // NativeActivity, input, sensors
    if(std::strncmp(name,"AConfiguration_",15)==0)if(auto symbol=configuration_symbol())return symbol(name);
    return AndroDosNdkSymbol(name);
}
// The app GL layer of the resource module (art/framework/windows/app_gl.cpp):
// the System V entry point of each EGL and GLES function ANGLE has.
using AppGlSymbol=void* (*)(const char*);
AppGlSymbol app_gl_symbol() {
    static const AppGlSymbol symbol=[]()->AppGlSymbol {
        HMODULE resources=GetModuleHandleW(L"AndroDosFrameworkResources.dll");
        using Available=int (*)();
        auto available=resources?reinterpret_cast<Available>(GetProcAddress(resources,"AndroDosAppGlAvailable")):nullptr;
        return available && available()==1?reinterpret_cast<AppGlSymbol>(GetProcAddress(resources,"AndroDosAppGlSysvSymbol")):nullptr;
    }();
    return symbol;
}
bool app_gl_available(){return app_gl_symbol()!=nullptr;}
AppGlSymbol opensles_symbol() {
    static const AppGlSymbol symbol=[]()->AppGlSymbol {
        HMODULE resources=GetModuleHandleW(L"AndroDosFrameworkResources.dll");
        return resources?reinterpret_cast<AppGlSymbol>(GetProcAddress(resources,"AndroDosOpenSlesSymbol")):nullptr;
    }();
    return symbol;
}
bool opensles_available(){return opensles_symbol()!=nullptr;}
void* opensles_import(const char* name){auto symbol=opensles_symbol();return symbol && name?symbol(name):nullptr;}
void* gl_import(const char* name){auto symbol=app_gl_symbol();return symbol && name?symbol(name):nullptr;}
}

// For NativeActivity's natives (framework_native_activity.cpp; app_native.h).
AndroDosGuestJni AndroDosGuestJniOf(JavaVM* vm,JNIEnv* env,jobject global){return {jni32::guest_vm(vm),jni32::guest_env(env),jni32::global_token(global,jni32::kGlobal)};}
void AndroDosGuestJniForget(JNIEnv* env,uint32_t object){if(jobject ref=jni32::reference(object,true))env->DeleteGlobalRef(ref);}
int AndroDosAppLooperAddFd(void* looper,int fd,int ident,int events,void* callback,void* data) {
    return looper_add_fd(looper,fd,ident,events,reinterpret_cast<LooperCallback>(callback),data);
}
int AndroDosAppLooperRemoveFd(void* looper,int fd){return looper_remove_fd(looper,fd);}
void* AndroDosAppLooper(){return current_looper(false);}
JNIEnv* AndroDosAppRealEnv(JNIEnv* env){return unshadowed(env);}
void* AndroDosAppAssetManager(JNIEnv* env,jobject manager){return a_manager_from_java(env,manager);}
ANativeWindow* AndroDosAppWindowFromSurface(JNIEnv* env,jobject surface){return app_gl_available()?window_from_surface(env,surface):nullptr;}
void AndroDosAppWindowRelease(ANativeWindow* window){if(window)window_release(window);}
void AndroDosAppWindowSize(ANativeWindow* window,int32_t* width,int32_t* height){*width=window_width(window);*height=window_height(window);}
bool AndroDosAppWindowIsSurface(JNIEnv* env,ANativeWindow* window,jobject surface) {
    auto* t=ndk_windows();return t && window && surface && t->is_surface(env,window,surface);
}
void* AndroDosAppLibcSymbol(const char* name,const char* signature) {
    std::lock_guard<std::recursive_mutex> guard(loader_lock);
    if(!original_mode())return system_import(name);
    std::lock_guard<std::mutex> g(phdr_lock);
    for(const auto& l:libraries)if(l->system && l->name=="libc.so")if(const auto* s=find_symbol(*l,name)) {
        void* at=defined_value(*l,*s);
        return l->arm32 && signature?adr_arm32::host_pointer(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(at)),signature):callable(at);
    }
    return nullptr;
}
void AndroDosAppSetErrno(int error) {
    static int* (SYSV* const location)()=reinterpret_cast<int* (SYSV*)()>(AndroDosAppLibcSymbol("__errno","p"));
    adr_bionic::ensure_thread();if(location)*location()=error;
}
// Os.setenv, Os.unsetenv and Os.getenv in the app's own C library, once it runs (guest_environment.hpp).
namespace {
bool environment_functions(void*& set,void*& unset,void*& get) {
    {
        std::lock_guard<std::recursive_mutex> guard(loader_lock);
        if(!original_mode() || !adr_bionic::glue_started())return false;
        set=AndroDosAppLibcSymbol("setenv","ippi");unset=AndroDosAppLibcSymbol("unsetenv","ip");get=AndroDosAppLibcSymbol("getenv","pp");
    }
    if(!set || !unset || !get)return false;
    adr_bionic::ensure_thread();return true;
}
const char* guest_text(const char* text) {
    return arm32_mode()?reinterpret_cast<const char*>(static_cast<uintptr_t>(adr_arm32::guest_string(text))):text;
}
const adr_guest_environment::Library environment_library={
    [](const char* name,const char* value,int overwrite) {
        void *set=nullptr,*unset=nullptr,*get=nullptr;if(!environment_functions(set,unset,get))return;
        if(value)reinterpret_cast<int (SYSV*)(const char*,const char*,int)>(set)(guest_text(name),guest_text(value),overwrite);
        else reinterpret_cast<int (SYSV*)(const char*)>(unset)(guest_text(name));
    },
    [](const char* name,const char** value) {
        void *set=nullptr,*unset=nullptr,*get=nullptr;if(!environment_functions(set,unset,get))return false;
        *value=reinterpret_cast<const char* (SYSV*)(const char*)>(get)(guest_text(name));return true;
    }};
[[maybe_unused]] const bool environment_library_known=(adr_guest_environment::use_library(&environment_library),true);
}
void AndroDosAppFree(void* memory) {
    // Without the app's C library, its memory is kept.
    if(memory)if(void* address=AndroDosAppLibcSymbol("free","vp"))reinterpret_cast<void (SYSV*)(void*)>(address)(memory);
}

// Exports ART looks up: JNI_OnLoad gets the shadow JavaVM and Java_* methods
// the shadow JNIEnv, through entry thunks; other symbols are the library's.
extern "C" void* AndroDosAppElfSymbol(void* handle,const char* name) noexcept {
    auto* library=static_cast<Library*>(handle);if(!library || !name)return nullptr;
    const auto* s=find_symbol(*library,name);
    // As dlsym on a device: the library, then those it depends on. An app may load a
    // small library whose code is in another one it needs (YouTube: libelements.so
    // needs libgoogle3.so, which has the Java_* functions).
    if(!s)for(Library* d:lookup_order(*library))if(!d->system && (s=find_symbol(*d,name))){library=d;break;}
    void* address=s?library->base+s->st_value-library->min_vaddr:nullptr;
    if(!address)return nullptr;
    if(library->arm32) {
        // A native method keeps the guest's address until ART says whose it is (AndroDosNativeMethodEntry).
        const char* signature=std::strcmp(name,"JNI_OnLoad")==0?"iVp":std::strcmp(name,"JNI_OnUnload")==0?"vVp":nullptr;
        return signature?adr_arm32::host_pointer(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(address)),signature):address;
    }
    try {
        if(std::strcmp(name,"JNI_OnLoad")==0 || std::strcmp(name,"JNI_OnUnload")==0) {
            std::lock_guard<std::mutex> guard(entries_lock);auto& slot=env_entries[address];
            if(!slot)slot=entry_thunk(callable(address),&adr_vm_entry);
            return slot;
        }
        if(std::strncmp(name,"Java_",5)==0)return env_entry(address);
    } catch(...) {return nullptr;}
    // Functions the engine calls (ANativeActivity_onCreate); data stays where it is.
    return (s->st_info&0xf)==2?callable(address):address;
}

// ART links a native method to its code (compiled_introspect.cpp): a 32-bit library's function gets the
// signature that the method's shorty says. Host code, and what is already linked, stays as it is.
const void* AndroDosNativeMethodEntry(const void* code,const char* shorty,bool critical) noexcept {
    if(!adr_arm32::active() || reinterpret_cast<uintptr_t>(code)>=adr_arm32::kTop || !shorty || !*shorty)return code;
    const auto letter=[](char c){switch(c){case 'V':return 'v';case 'Z':return 'z';case 'B':return 'a';case 'C':return 'h';case 'S':return 's';
        case 'I':return 'i';case 'J':return 'l';case 'F':return 'f';case 'D':return 'd';default:return 'L';}};
    try {
        std::string signature(1,letter(*shorty));if(!critical)signature+="EL";
        for(const char* c=shorty+1;*c;++c)signature.push_back(letter(*c));
        return adr_arm32::host_pointer(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(code)),signature.c_str());
    } catch(...) {return code;}
}

bool adr_proc::code_name(uint64_t address,char* out,size_t size) noexcept {
    std::unique_lock<std::mutex> guard(phdr_lock,std::try_to_lock);if(!guard)return false;
    for(const auto& library : ::libraries) {
        const uint64_t base=reinterpret_cast<uint64_t>(library->base);
        if(address<base || address-base>=library->span)continue;
        std::snprintf(out,size,"%s+0x%llx",library->name.c_str(),static_cast<unsigned long long>(address-base+library->min_vaddr));return true;
    }
    return false;
}
// For the engine's own crash record (sandbox.cpp).
extern "C" __declspec(dllexport) int AndroDosArtVmCodeName(uint64_t address,char* out,size_t size) noexcept {
    return adr_proc::code_name(address,out,size)?1:0;
}

// The libraries loaded now, for /proc/self/maps (guest_proc.cpp).
std::vector<adr_proc::Library> adr_proc::libraries() {
    std::vector<Library> result;
    std::lock_guard<std::mutex> guard(phdr_lock);
    for(const auto& library : ::libraries) {
        Library entry{reinterpret_cast<uint64_t>(library->base),reinterpret_cast<uint64_t>(library->base)+library->span,{},{}};
        // By its file's name: the Math library's own name says what loaded it, too.
        const std::string file=library->name.substr(0,library->name.find(" ("));
        std::wstring path=library->directory+L"\\"+std::wstring(file.begin(),file.end());
        entry.path=file;
        if(adr_system_mount::restore(path)) {
            const int n=WideCharToMultiByte(CP_UTF8,0,path.data(),static_cast<int>(path.size()),nullptr,0,nullptr,nullptr);
            if(n>0){entry.path.assign(static_cast<size_t>(n),'\0');WideCharToMultiByte(CP_UTF8,0,path.data(),static_cast<int>(path.size()),entry.path.data(),n,nullptr,nullptr);}
        }
        for(uint16_t i=0;library->phdr && i<library->phnum;++i) {
            const auto& ph=library->phdr[i];
            if(ph.p_type==PT_LOAD)entry.segments.push_back({entry.start+((ph.p_vaddr-library->min_vaddr)&~(::kPage-1)),
                ph.p_filesz+(ph.p_vaddr&(::kPage-1)),ph.p_offset&~(::kPage-1)});
        }
        result.push_back(std::move(entry));
    }
    return result;
}
