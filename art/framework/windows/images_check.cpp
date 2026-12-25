// Real original JNI and signed Java image decoders; CPU/software allocation.
#include <jni.h>
#include <windows.h>
#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <vector>
#include <SkData.h>
int register_android_graphics_BitmapFactory(JNIEnv*);
int register_android_graphics_ImageDecoder(JNIEnv*);
int register_android_graphics_NinePatch(JNIEnv*);
int register_android_graphics_ByteBufferStreamAdaptor(JNIEnv*);
// The original natives read a descriptor by the C runtime, or, compiled for Windows, not at all ("Not supported on Windows"):
// ImageDecoder of a file or a content address, BitmapFactory.decodeFileDescriptor and BitmapRegionDecoder of a descriptor
// (windows-image-jni.patch, windows-more-graphics-jni.patch). A FileDescriptor here holds libcore's number
// (art/windows/java/owned_files.cpp).
namespace {
struct GuestFile {
    HANDLE handle=nullptr;LARGE_INTEGER position{};
    explicit GuestFile(int descriptor) {
        using Open=HANDLE (*)(jint);
        static const Open open=[] {
            HMODULE javacore=GetModuleHandleW(L"libjavacore.so");
            return javacore?reinterpret_cast<Open>(reinterpret_cast<void*>(GetProcAddress(javacore,"AndroDosGuestFileHandle"))):nullptr;
        }();
        handle=open?open(descriptor):nullptr;
        if(handle && (GetFileType(handle)!=FILE_TYPE_DISK || !SetFilePointerEx(handle,LARGE_INTEGER{},&position,FILE_CURRENT))){CloseHandle(handle);handle=nullptr;}
    }
    ~GuestFile(){if(handle)CloseHandle(handle);}
    GuestFile(const GuestFile&)=delete;GuestFile& operator=(const GuestFile&)=delete;
};
}
bool AndroDosGuestFileSeekable(int descriptor){return GuestFile(descriptor).handle!=nullptr;}
// The file's bytes, from its position or its start; at most `length` of them when it is not negative. Read, not mapped: a file
// with a view can be neither shortened nor deleted on Windows, and picture caches do both. The position, which the
// descriptor shares with this handle, is put back. Null: not such a file, or it cannot be read.
sk_sp<SkData> AndroDosGuestFileData(int descriptor,int64_t length,bool from_position) {
    const GuestFile file(descriptor);LARGE_INTEGER size{};
    if(!file.handle || !GetFileSizeEx(file.handle,&size))return nullptr;
    const int64_t start=from_position?file.position.QuadPart:0;
    int64_t count=std::max<int64_t>(size.QuadPart-start,0);
    if(length>=0)count=std::min(count,length);
    if(count>INT_MAX)return nullptr;
    sk_sp<SkData> data=SkData::MakeUninitialized(static_cast<size_t>(count));
    int64_t done=0;bool good=true;
    while(good && done<count) {
        OVERLAPPED at{};const uint64_t offset=static_cast<uint64_t>(start+done);
        at.Offset=static_cast<DWORD>(offset);at.OffsetHigh=static_cast<DWORD>(offset>>32);
        DWORD received=0;
        good=ReadFile(file.handle,static_cast<uint8_t*>(data->writable_data())+done,static_cast<DWORD>(count-done),&received,&at)!=FALSE && received!=0;
        done+=received;
    }
    SetFilePointerEx(file.handle,file.position,nullptr,FILE_BEGIN);
    return good?data:nullptr;  // not good: it became shorter meanwhile, or the disk failed
}
// Memory below 4 GB for what an app reads by its address (NinePatch.cpp in windows-image-jni.patch): a few hundred
// bytes a patch. Blocks of one size, 256 bytes to 32 KB, are cut from 64 KB pieces and used again; a larger one is
// memory of its own. With none left below 4 GB (or on a Windows without VirtualAlloc2) it is ordinary memory.
namespace {
struct LowMemory {
    static constexpr size_t kPiece=65536,kHeader=16,kSizes=8,kOwn=kSizes,kOrdinary=kSizes+1;  // the header holds which
    std::mutex lock;std::vector<uint8_t*> free_blocks[kSizes];uint8_t* piece=nullptr;size_t used=kPiece;
    static uint8_t* reserve(size_t size) {
        using Alloc2=PVOID (WINAPI*)(HANDLE,PVOID,SIZE_T,ULONG,ULONG,void*,ULONG);  // Windows 10 1803 and later
        static const auto alloc2=reinterpret_cast<Alloc2>(reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"),"VirtualAlloc2")));
        if(!alloc2)return nullptr;
        struct Requirements {PVOID lowest,highest;SIZE_T alignment;} limits{nullptr,reinterpret_cast<PVOID>(0xfffeffffull),0};
        struct Parameter {uint64_t type;void* pointer;} parameter{1 /*MemExtendedParameterAddressRequirements*/,&limits};
        return static_cast<uint8_t*>(alloc2(GetCurrentProcess(),nullptr,size,MEM_RESERVE|MEM_COMMIT|MEM_TOP_DOWN,PAGE_READWRITE,&parameter,1));
    }
};
LowMemory& low_memory(){static auto& memory=*new LowMemory;return memory;}
}
void* AndroDosLowMemory(size_t size) {
    if(size>static_cast<size_t>(INT_MAX))return nullptr;
    auto& m=low_memory();const size_t whole=size+LowMemory::kHeader;size_t kind=0;uint8_t* block=nullptr;
    while(kind<LowMemory::kSizes && (size_t{256}<<kind)<whole)++kind;
    if(kind==LowMemory::kOwn)block=LowMemory::reserve(whole);
    else {
        const size_t rounded=size_t{256}<<kind;std::lock_guard<std::mutex> hold(m.lock);auto& list=m.free_blocks[kind];
        if(!list.empty()){block=list.back();list.pop_back();}
        else {
            if(LowMemory::kPiece-m.used<rounded)if(uint8_t* next=LowMemory::reserve(LowMemory::kPiece)){m.piece=next;m.used=0;}
            if(LowMemory::kPiece-m.used>=rounded){block=m.piece+m.used;m.used+=rounded;}
        }
    }
    if(!block){kind=LowMemory::kOrdinary;block=static_cast<uint8_t*>(std::malloc(whole));if(!block)return nullptr;}
    *reinterpret_cast<uint64_t*>(block)=kind;return block+LowMemory::kHeader;
}
void AndroDosFreeLowMemory(void* memory) {
    if(!memory)return;
    auto* block=static_cast<uint8_t*>(memory)-LowMemory::kHeader;const uint64_t kind=*reinterpret_cast<uint64_t*>(block);
    if(kind==LowMemory::kOwn)VirtualFree(block,0,MEM_RELEASE);
    else if(kind==LowMemory::kOrdinary)std::free(block);
    else {auto& m=low_memory();std::lock_guard<std::mutex> hold(m.lock);m.free_blocks[kind].push_back(block);}
}
bool AndroDosRegisterImages(JNIEnv* env) {
    return register_android_graphics_ImageDecoder(env)==JNI_OK && !env->ExceptionCheck()
        && register_android_graphics_NinePatch(env)==JNI_OK && !env->ExceptionCheck()
        && register_android_graphics_ByteBufferStreamAdaptor(env)>=0 && !env->ExceptionCheck()  // returns true; ImageDecoder of a read-only heap ByteBuffer
        && register_android_graphics_BitmapFactory(env)==JNI_OK && !env->ExceptionCheck();
}
bool AndroDosCheckImages(JNIEnv* env,jbyteArray encoded,jint red,jint blue) {
    auto type=env->FindClass("com/androdos/resourcefixture/ImageProbe");if(!type)return false;
    auto method=env->GetStaticMethodID(type,"run","([BII)V");if(!method)return false;
    jvalue args[3]{};args[0].l=encoded;args[1].i=red;args[2].i=blue;
    env->CallStaticVoidMethodA(type,method,args);env->DeleteLocalRef(type);
    if(env->ExceptionCheck())return false;
    std::fputs("ANDRODOS_FRAMEWORK_GRAPHICS=signed-Java-BitmapFactory-ImageDecoder-all-pixels-bounds-sampling-and-rejections\n",stderr);std::fflush(stderr);
    return true;
}
