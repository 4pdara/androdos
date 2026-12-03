// Read-only metadata/path services for the hosted bootstrap. Mutation and
// arbitrary stream operations are not registered by this profile.
#include "windows_path.hpp"
#include <nativehelper/jni_macros.h>
#include <cstdio>
namespace {
void nio_error(JNIEnv* env,DWORD error) {
    const char* type=error==ERROR_FILE_NOT_FOUND || error==ERROR_PATH_NOT_FOUND ? "java/nio/file/NoSuchFileException" :
        error==ERROR_ACCESS_DENIED || error==ERROR_SHARING_VIOLATION ? "java/nio/file/AccessDeniedException" : "java/io/IOException";
    char message[100]{};std::snprintf(message,sizeof(message),"Windows file metadata error %lu",error);
    jniThrowException(env,type,message);
}
jlong file_ticks(FILETIME time) {ULARGE_INTEGER value{};value.LowPart=time.dwLowDateTime;value.HighPart=time.dwHighDateTime;return static_cast<jlong>(value.QuadPart);}
jlongArray AndroDosFileSystemProvider_readAttributes0(JNIEnv* env,jclass,jstring name,jboolean follow) {
    std::wstring path;if(!adr_java::path(env,name,path))return nullptr;
    adr_java::File file;file.handle=CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|(follow?0:FILE_FLAG_OPEN_REPARSE_POINT),nullptr);
    if(file.handle==INVALID_HANDLE_VALUE){nio_error(env,GetLastError());return nullptr;}
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(file.handle,&info)){nio_error(env,GetLastError());return nullptr;}
    FILE_ATTRIBUTE_TAG_INFO tag{};
    if((info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT) && !GetFileInformationByHandleEx(file.handle,FileAttributeTagInfo,&tag,sizeof(tag))) {
        nio_error(env,GetLastError());return nullptr;
    }
    ULARGE_INTEGER size{},identity{};size.LowPart=info.nFileSizeLow;size.HighPart=info.nFileSizeHigh;
    identity.LowPart=info.nFileIndexLow;identity.HighPart=info.nFileIndexHigh;
    const jlong values[]={static_cast<jlong>(size.QuadPart),file_ticks(info.ftCreationTime),file_ticks(info.ftLastAccessTime),file_ticks(info.ftLastWriteTime),
        static_cast<jlong>(info.dwVolumeSerialNumber),static_cast<jlong>(identity.QuadPart),static_cast<jlong>(info.dwFileAttributes),static_cast<jlong>(tag.ReparseTag)};
    auto result=env->NewLongArray(8);if(result)env->SetLongArrayRegion(result,0,8,values);return result;
}
void UnixFileSystem_initIDs(JNIEnv* env,jclass) {
    auto type=env->FindClass("java/io/File");
    if(type){env->GetFieldID(type,"path","Ljava/lang/String;");env->DeleteLocalRef(type);}
}
jint UnixFileSystem_getBooleanAttributes0(JNIEnv* env,jobject,jstring name) {
    std::wstring path;if(!adr_java::path(env,name,path))return 0;
    auto attributes=GetFileAttributesW(path.c_str());if(attributes==INVALID_FILE_ATTRIBUTES)return 0;
    return 1|((attributes&FILE_ATTRIBUTE_DIRECTORY)?4:2);
}
DWORD final_name(HANDLE file,DWORD volume,std::wstring& result) {
    const auto count=GetFinalPathNameByHandleW(file,nullptr,0,FILE_NAME_NORMALIZED|volume);
    if(!count)return GetLastError();
    std::vector<wchar_t> buffer(count+1);
    const auto written=GetFinalPathNameByHandleW(file,buffer.data(),static_cast<DWORD>(buffer.size()),FILE_NAME_NORMALIZED|volume);
    if(!written || written>=buffer.size())return written?ERROR_FILENAME_EXCED_RANGE:GetLastError();
    result.assign(buffer.data(),written);return ERROR_SUCCESS;
}
void path_error(JNIEnv* env,const char* operation,DWORD error) {
    char message[160]{};
    std::snprintf(message,sizeof(message),"%s: Windows error %lu",operation,error);
    jniThrowException(env,"java/io/IOException",message);
}
jstring UnixFileSystem_canonicalize0(JNIEnv* env,jobject,jstring name,jboolean) {
    std::wstring full;if(!adr_java::path(env,name,full))return nullptr;
    auto error=adr_java::absolute_path(full);
    if(error){path_error(env,"canonical absolute path",error);return nullptr;}
    wchar_t current[MAX_PATH]{};
    const auto current_length=GetCurrentDirectoryW(MAX_PATH,current);
    if(!current_length || current_length>=MAX_PATH || full.size()<3 || full[1]!=L':' || towupper(full[0])!=towupper(current[0])) {
        path_error(env,"canonical current-volume path",ERROR_NOT_SUPPORTED);return nullptr;
    }
    adr_java::File file;file.handle=CreateFileW(full.c_str(),FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(file.handle!=INVALID_HANDLE_VALUE) {
        // DOS-volume conversion consults restricted mount-manager services.
        // Resolve through admitted handles in NT and volume-relative namespaces,
        // and require the file to remain on the worker directory's real volume.
        adr_java::File directory;directory.handle=CreateFileW(L".",FILE_READ_ATTRIBUTES,
            FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        if(directory.handle==INVALID_HANDLE_VALUE){path_error(env,"canonical worker directory",GetLastError());return nullptr;}
        std::wstring directory_nt,directory_relative,file_nt,file_relative;
        for(auto query:{std::make_pair(directory.handle,std::make_pair(VOLUME_NAME_NT,&directory_nt)),
                        std::make_pair(directory.handle,std::make_pair(VOLUME_NAME_NONE,&directory_relative)),
                        std::make_pair(file.handle,std::make_pair(VOLUME_NAME_NT,&file_nt)),
                        std::make_pair(file.handle,std::make_pair(VOLUME_NAME_NONE,&file_relative))}) {
            error=final_name(query.first,query.second.first,*query.second.second);
            if(error){path_error(env,"canonical handle path",error);return nullptr;}
        }
        if(directory_relative.empty() || directory_relative.front()!=L'\\' || !directory_nt.ends_with(directory_relative)) {
            path_error(env,"canonical volume identity",ERROR_NOT_SUPPORTED);return nullptr;
        }
        const auto volume=directory_nt.substr(0,directory_nt.size()-directory_relative.size());
        if(volume.empty() || file_relative.empty() || file_relative.front()!=L'\\' || file_nt!=volume+file_relative) {
            path_error(env,"canonical cross-volume path",ERROR_NOT_SUPPORTED);return nullptr;
        }
        full=std::move(file_relative);
    } else {
        error=GetLastError();
        if(error!=ERROR_FILE_NOT_FOUND && error!=ERROR_PATH_NOT_FOUND){path_error(env,"canonical file open",error);return nullptr;}
        full.erase(0,2);
    }
    for(auto& c:full)if(c==L'\\')c=L'/';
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
    JNINativeMethod nio[]={NATIVE_METHOD(AndroDosFileSystemProvider,readAttributes0,"(Ljava/lang/String;Z)[J")};
    jniRegisterNativeMethods(env,"sun/nio/fs/AndroDosFileSystemProvider",nio,NELEM(nio));
}
