// Real original JNI and signed Java image decoders; CPU/software allocation.
#include <jni.h>
#include <windows.h>
#include <algorithm>
#include <climits>
#include <cstdint>
#include <cstdio>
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
