// Read-only metadata/path services for the hosted bootstrap. Mutation and
// arbitrary stream operations are not registered by this profile.
#include "windows_path.hpp"
#include <nativehelper/jni_macros.h>
namespace {
void UnixFileSystem_initIDs(JNIEnv* env,jclass) {
    auto type=env->FindClass("java/io/File");
    if(type){env->GetFieldID(type,"path","Ljava/lang/String;");env->DeleteLocalRef(type);}
}
jint UnixFileSystem_getBooleanAttributes0(JNIEnv* env,jobject,jstring name) {
    std::wstring path;if(!adr_java::path(env,name,path))return 0;
    auto attributes=GetFileAttributesW(path.c_str());if(attributes==INVALID_FILE_ATTRIBUTES)return 0;
    return 1|((attributes&FILE_ATTRIBUTE_DIRECTORY)?4:2);
}
jstring UnixFileSystem_canonicalize0(JNIEnv* env,jobject,jstring name,jboolean) {
    std::wstring path;if(!adr_java::path(env,name,path))return nullptr;
    DWORD count=GetFullPathNameW(path.c_str(),0,nullptr,nullptr);
    if(!count){jniThrowIOException(env,EIO);return nullptr;}
    std::vector<wchar_t> buffer(count);
    if(GetFullPathNameW(path.c_str(),count,buffer.data(),nullptr)>=count){jniThrowIOException(env,EIO);return nullptr;}
    std::wstring full(buffer.data());
    adr_java::File file;file.handle=CreateFileW(full.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(file.handle!=INVALID_HANDLE_VALUE) {
        count=GetFinalPathNameByHandleW(file.handle,nullptr,0,FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
        if(!count){jniThrowIOException(env,EIO);return nullptr;}
        buffer.resize(count+1);
        auto written=GetFinalPathNameByHandleW(file.handle,buffer.data(),static_cast<DWORD>(buffer.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_DOS);
        if(!written || written>=buffer.size()){jniThrowIOException(env,EIO);return nullptr;}
        full.assign(buffer.data(),written);
        if(full.rfind(L"\\\\?\\",0)==0)full.erase(0,4);
    } else if(GetLastError()!=ERROR_FILE_NOT_FOUND && GetLastError()!=ERROR_PATH_NOT_FOUND) {
        jniThrowIOException(env,EACCES);return nullptr;
    }
    wchar_t current[MAX_PATH]{};GetCurrentDirectoryW(MAX_PATH,current);
    if(full.size()<3 || full[1]!=L':' || towupper(full[0])!=towupper(current[0])) {
        jniThrowIOException(env,ENOTSUP);return nullptr;
    }
    full.erase(0,2);for(auto& c:full)if(c==L'\\')c=L'/';
    return env->NewString(reinterpret_cast<const jchar*>(full.data()),static_cast<jsize>(full.size()));
}
JNINativeMethod methods[]={
    NATIVE_METHOD(UnixFileSystem,initIDs,"()V"),
    NATIVE_METHOD(UnixFileSystem,getBooleanAttributes0,"(Ljava/lang/String;)I"),
    NATIVE_METHOD(UnixFileSystem,canonicalize0,"(Ljava/lang/String;Z)Ljava/lang/String;")
};
}
extern "C" void register_java_io_UnixFileSystem(JNIEnv* env) {
    jniRegisterNativeMethods(env,"java/io/UnixFileSystem",methods,NELEM(methods));
}
