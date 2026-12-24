// Metadata/path services for the hosted bootstrap. Mutation (A3) is limited to
// what Windows lets the AppContainer do: only its own data directory is
// writable, so creating, timestamping or protecting files elsewhere fails.
#include "windows_path.hpp"
#include <nativehelper/jni_macros.h>
#include <cstdio>
#include <cstddef>
#include <new>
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
jobjectArray UnixFileSystem_list0(JNIEnv* env,jobject,jobject file) {
    if(!file){jniThrowNullPointerException(env,"directory");return nullptr;}
    auto type=env->FindClass("java/io/File");if(!type)return nullptr;
    auto field=env->GetFieldID(type,"path","Ljava/lang/String;");env->DeleteLocalRef(type);if(!field)return nullptr;
    auto name=static_cast<jstring>(env->GetObjectField(file,field));if(!name)return nullptr;
    std::wstring path;const bool valid=adr_java::path(env,name,path);env->DeleteLocalRef(name);if(!valid)return nullptr;
    if(adr_java::absolute_path(path) || path.size()<3 || path[1]!=L':' || path.find_first_of(L"*?")!=std::wstring::npos)return nullptr;
    // Open the actual disk directory before enumerating. No FindFirstFile
    // wildcard interpretation, inherited handle, DOS alias or path re-open.
    path=L"\\\\?\\"+path;
    adr_java::File directory;directory.handle=CreateFileW(path.c_str(),FILE_LIST_DIRECTORY|FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(directory.handle==INVALID_HANDLE_VALUE)return nullptr;
    FILE_STANDARD_INFO info{};
    if(GetFileType(directory.handle)!=FILE_TYPE_DISK || !GetFileInformationByHandleEx(directory.handle,FileStandardInfo,&info,sizeof(info)) || !info.Directory)return nullptr;
    try {
        std::vector<std::wstring> entries;size_t characters=0;
        alignas(FILE_FULL_DIR_INFO) unsigned char buffer[65536];bool restart=true;
        for(;;) {
            if(!GetFileInformationByHandleEx(directory.handle,restart?FileFullDirectoryRestartInfo:FileFullDirectoryInfo,buffer,sizeof(buffer))) {
                if(GetLastError()==ERROR_NO_MORE_FILES)break;
                return nullptr;
            }
            restart=false;size_t offset=0;
            for(;;) {
                constexpr size_t header=offsetof(FILE_FULL_DIR_INFO,FileName);
                if(offset>sizeof(buffer)-header)return nullptr;
                const auto* entry=reinterpret_cast<const FILE_FULL_DIR_INFO*>(buffer+offset);
                if(entry->FileNameLength%sizeof(wchar_t) || entry->FileNameLength>sizeof(buffer)-offset-header)return nullptr;
                const size_t length=entry->FileNameLength/sizeof(wchar_t);
                const bool dot=length==1 && entry->FileName[0]==L'.';
                const bool parent=length==2 && entry->FileName[0]==L'.' && entry->FileName[1]==L'.';
                if(!dot && !parent) {
                    if(entries.size()>=16384 || length>2097152-characters) {
                        jniThrowException(env,"java/lang/OutOfMemoryError","directory listing quota");return nullptr;
                    }
                    entries.emplace_back(entry->FileName,length);characters+=length;
                    adr_system_path::guest_characters(entries.back());  // stand-ins of ':', '?', '|' and others (guest_system_path.hpp)
                }
                if(!entry->NextEntryOffset)break;
                if(entry->NextEntryOffset<header+entry->FileNameLength || entry->NextEntryOffset>sizeof(buffer)-offset || entry->NextEntryOffset%alignof(FILE_FULL_DIR_INFO))return nullptr;
                offset+=entry->NextEntryOffset;
            }
        }
        auto string=env->FindClass("java/lang/String");if(!string)return nullptr;
        auto result=env->NewObjectArray(static_cast<jsize>(entries.size()),string,nullptr);env->DeleteLocalRef(string);if(!result)return nullptr;
        for(size_t i=0;i<entries.size();++i) {
            auto value=env->NewString(reinterpret_cast<const jchar*>(entries[i].data()),static_cast<jsize>(entries[i].size()));if(!value)return nullptr;
            env->SetObjectArrayElement(result,static_cast<jsize>(i),value);env->DeleteLocalRef(value);if(env->ExceptionCheck())return nullptr;
        }
        return result;
    } catch(const std::bad_alloc&) {jniThrowException(env,"java/lang/OutOfMemoryError","directory listing allocation");return nullptr;}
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
// The canonical drive path of an open handle: resolved in the NT and
// volume-relative namespaces (DOS-volume conversion consults restricted
// mount-manager services), required to stay on the worker directory's volume.
// Handle names are long names, never 8.3 aliases.
DWORD handle_path(HANDLE file,const wchar_t* drive,std::wstring& result,const char*& operation) {
    adr_java::File directory;directory.handle=CreateFileW(L".",FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(directory.handle==INVALID_HANDLE_VALUE){operation="canonical worker directory";return GetLastError();}
    std::wstring directory_nt,directory_relative,file_nt,file_relative;
    for(auto query:{std::make_pair(directory.handle,std::make_pair(VOLUME_NAME_NT,&directory_nt)),
                    std::make_pair(directory.handle,std::make_pair(VOLUME_NAME_NONE,&directory_relative)),
                    std::make_pair(file,std::make_pair(VOLUME_NAME_NT,&file_nt)),
                    std::make_pair(file,std::make_pair(VOLUME_NAME_NONE,&file_relative))}) {
        const auto error=final_name(query.first,query.second.first,*query.second.second);
        if(error){operation="canonical handle path";return error;}
    }
    if(directory_relative.empty() || directory_relative.front()!=L'\\' || !directory_nt.ends_with(directory_relative)) {
        operation="canonical volume identity";return ERROR_NOT_SUPPORTED;
    }
    const auto volume=directory_nt.substr(0,directory_nt.size()-directory_relative.size());
    if(volume.empty() || file_relative.empty() || file_relative.front()!=L'\\' || file_nt!=volume+file_relative) {
        operation="canonical cross-volume path";return ERROR_NOT_SUPPORTED;
    }
    result=std::wstring(drive,2)+file_relative;return ERROR_SUCCESS;
}
HANDLE open_metadata(const std::wstring& path) {
    return CreateFileW(path.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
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
    // A missing file is canonical through its nearest existing directory: the
    // existing part resolves by handle like an existing file, the missing
    // rest (already lexically normal) is kept. Without this, a lexical name
    // spelled through an 8.3 alias would not match the mount and leak as a
    // host path.
    std::wstring existing=full,missing;
    adr_java::File file;file.handle=open_metadata(existing);
    while(file.handle==INVALID_HANDLE_VALUE) {
        error=GetLastError();
        if(error!=ERROR_FILE_NOT_FOUND && error!=ERROR_PATH_NOT_FOUND){
            if(missing.empty()){path_error(env,"canonical file open",error);return nullptr;}
            break;
        }
        if(existing.size()<=3)break;
        const auto slash=existing.find_last_of(L'\\');
        if(slash==std::wstring::npos || slash<2)break;
        missing.insert(0,existing.substr(slash));
        existing.resize(slash==2?3:slash);
        if(slash==2)missing.erase(0,1);
        file.handle=open_metadata(existing);
    }
    if(file.handle!=INVALID_HANDLE_VALUE) {
        const char* operation="canonical handle path";std::wstring resolved;
        error=handle_path(file.handle,current,resolved,operation);
        if(error){path_error(env,operation,error);return nullptr;}
        if(!missing.empty()){if(resolved.back()!=L'\\')resolved+=L'\\';resolved+=missing.front()==L'\\'?missing.substr(1):missing;}
        full=std::move(resolved);
    }
    // The canonical name is the guest's (/system, /data, ..., "/" for the
    // runtime directory): a host path, with or without its drive, never
    // reaches the app. A name the guest file system cannot express is an
    // error, as for a file the app may not see.
    if(!adr_system_mount::restore(full)){path_error(env,"canonical guest path",ERROR_PATH_NOT_FOUND);return nullptr;}
    for(auto& c:full)if(c==L'\\')c=L'/';
    return env->NewString(reinterpret_cast<const jchar*>(full.data()),static_cast<jsize>(full.size()));
}
// The absolute disk path of a java.io.File, or false (no exception: these
// natives report failure as false, as the original does).
bool file_path(JNIEnv* env,jobject file,std::wstring& path) {
    if(!file)return false;
    auto type=env->FindClass("java/io/File");if(!type)return false;
    auto field=env->GetFieldID(type,"path","Ljava/lang/String;");env->DeleteLocalRef(type);if(!field)return false;
    auto name=static_cast<jstring>(env->GetObjectField(file,field));if(!name)return false;
    const bool valid=adr_java::path(env,name,path);env->DeleteLocalRef(name);
    if(!valid){env->ExceptionClear();return false;}
    if(adr_java::absolute_path(path) || path.size()<3 || !iswalpha(path[0]) || path[1]!=L':' || path[2]!=L'\\')return false;
    path=L"\\\\?\\"+path;return true;
}
jboolean UnixFileSystem_createDirectory0(JNIEnv* env,jobject,jobject file) {
    std::wstring path;return file_path(env,file,path) && CreateDirectoryW(path.c_str(),nullptr)?JNI_TRUE:JNI_FALSE;
}
// Creates the file only if it does not exist (false if it does); other
// failures are IOExceptions, as in the original.
jboolean UnixFileSystem_createFileExclusively0(JNIEnv* env,jobject,jstring name) {
    std::wstring path;if(!adr_java::path(env,name,path))return JNI_FALSE;
    if(adr_java::absolute_path(path) || path.size()<3 || !iswalpha(path[0]) || path[1]!=L':' || path[2]!=L'\\') {
        jniThrowException(env,"java/io/IOException","Unsupported path namespace");return JNI_FALSE;
    }
    path=L"\\\\?\\"+path;
    HANDLE handle=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(handle!=INVALID_HANDLE_VALUE){CloseHandle(handle);return JNI_TRUE;}
    const auto code=GetLastError();
    if(code==ERROR_FILE_EXISTS || code==ERROR_ALREADY_EXISTS)return JNI_FALSE;
    char message[80]{};std::snprintf(message,sizeof(message),"Windows create error %lu",code);
    jniThrowException(env,"java/io/IOException",message);return JNI_FALSE;
}
constexpr jlong kEpochTicks=116444736000000000LL;  // 1601 to 1970 in 100 ns
jlong UnixFileSystem_getLastModifiedTime0(JNIEnv* env,jobject,jobject file) {
    std::wstring path;if(!file_path(env,file,path))return 0;
    WIN32_FILE_ATTRIBUTE_DATA data{};if(!GetFileAttributesExW(path.c_str(),GetFileExInfoStandard,&data))return 0;
    return (file_ticks(data.ftLastWriteTime)-kEpochTicks)/10000;
}
jboolean UnixFileSystem_setLastModifiedTime0(JNIEnv* env,jobject,jobject file,jlong millis) {
    std::wstring path;if(!file_path(env,file,path))return JNI_FALSE;
    adr_java::File handle;handle.handle=CreateFileW(path.c_str(),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(handle.handle==INVALID_HANDLE_VALUE)return JNI_FALSE;
    ULARGE_INTEGER ticks{};ticks.QuadPart=static_cast<ULONGLONG>(millis*10000+kEpochTicks);
    FILETIME written{ticks.LowPart,ticks.HighPart};
    return SetFileTime(handle.handle,nullptr,nullptr,&written)?JNI_TRUE:JNI_FALSE;
}
// POSIX permission bits do not exist on Windows; access comes from the ACL
// the AppContainer inherits. Write permission maps to the read-only
// attribute; read and execute stay as the ACL grants them.
jboolean UnixFileSystem_setPermission0(JNIEnv* env,jobject,jobject file,jint access,jboolean enable,jboolean) {
    std::wstring path;if(!file_path(env,file,path))return JNI_FALSE;
    const auto attributes=GetFileAttributesW(path.c_str());if(attributes==INVALID_FILE_ATTRIBUTES)return JNI_FALSE;
    if(!(access&2))return JNI_TRUE;  // ACCESS_WRITE
    const DWORD updated=enable?(attributes&~FILE_ATTRIBUTE_READONLY):(attributes|FILE_ATTRIBUTE_READONLY);
    return updated==attributes || SetFileAttributesW(path.c_str(),updated&~FILE_ATTRIBUTE_DIRECTORY)?JNI_TRUE:JNI_FALSE;
}
jboolean UnixFileSystem_setReadOnly0(JNIEnv* env,jobject self,jobject file){return UnixFileSystem_setPermission0(env,self,file,2,JNI_FALSE,JNI_TRUE);}
// SPACE_TOTAL 0, SPACE_FREE 1, SPACE_USABLE 2.
jlong UnixFileSystem_getSpace0(JNIEnv* env,jobject,jobject file,jint kind) {
    std::wstring path;if(!file_path(env,file,path))return 0;
    ULARGE_INTEGER available{},total{},free{};
    if(!GetDiskFreeSpaceExW(path.c_str(),&available,&total,&free))return 0;
    return static_cast<jlong>(kind==0?total.QuadPart:kind==1?free.QuadPart:available.QuadPart);
}
jlong UnixFileSystem_getNameMax0(JNIEnv*,jobject,jstring){return 255;}
JNINativeMethod methods[]={
    NATIVE_METHOD(UnixFileSystem,initIDs,"()V"),
    NATIVE_METHOD(UnixFileSystem,createDirectory0,"(Ljava/io/File;)Z"),
    NATIVE_METHOD(UnixFileSystem,createFileExclusively0,"(Ljava/lang/String;)Z"),
    NATIVE_METHOD(UnixFileSystem,getLastModifiedTime0,"(Ljava/io/File;)J"),
    NATIVE_METHOD(UnixFileSystem,setLastModifiedTime0,"(Ljava/io/File;J)Z"),
    NATIVE_METHOD(UnixFileSystem,setPermission0,"(Ljava/io/File;IZZ)Z"),
    NATIVE_METHOD(UnixFileSystem,setReadOnly0,"(Ljava/io/File;)Z"),
    NATIVE_METHOD(UnixFileSystem,getSpace0,"(Ljava/io/File;I)J"),
    NATIVE_METHOD(UnixFileSystem,getNameMax0,"(Ljava/lang/String;)J"),
    NATIVE_METHOD(UnixFileSystem,list0,"(Ljava/io/File;)[Ljava/lang/String;"),
    NATIVE_METHOD(UnixFileSystem,getBooleanAttributes0,"(Ljava/lang/String;)I"),
    NATIVE_METHOD(UnixFileSystem,canonicalize0,"(Ljava/lang/String;Z)Ljava/lang/String;")
};
}
void AndroDosRegisterUnixDispatcher(JNIEnv*);  // unix_dispatcher.cpp: java.nio.file
extern "C" void register_java_io_UnixFileSystem(JNIEnv* env) {
    if(adr_system_mount::initialize()){jniThrowException(env,"java/io/IOException","Cannot initialize guest system mount");return;}
    jniRegisterNativeMethods(env,"java/io/UnixFileSystem",methods,NELEM(methods));
    JNINativeMethod nio[]={NATIVE_METHOD(AndroDosFileSystemProvider,readAttributes0,"(Ljava/lang/String;Z)[J")};
    jniRegisterNativeMethods(env,"sun/nio/fs/AndroDosFileSystemProvider",nio,NELEM(nio));
    AndroDosRegisterUnixDispatcher(env);
}
