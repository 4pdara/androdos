// SPDX-License-Identifier: Apache-2.0
// Windows backing for the guest file system: the guest's "/" is the trusted
// worker's staged runtime directory, with the read-only /system mount, the
// app's /data and shared storage, and the i18n and tzdata modules
// (/apex/com.android.i18n, /apex/com.android.tzdata) over it. Capture while
// the trusted worker is in its staged runtime directory, before application
// code. No guest name reaches another host directory: a name outside every
// mount resolves below the runtime directory, never on the drive's root.
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "guest_system_path.hpp"

namespace adr_system_mount {
inline void upper_drive(std::wstring& path) {
    if(path.size()>1 && path[1]==L':' && path[0]>=L'a' && path[0]<=L'z')path[0]=static_cast<wchar_t>(path[0]-32);
}
// A handle's final name in one namespace (VOLUME_NAME_NT or VOLUME_NAME_NONE:
// an AppContainer process may not ask for the DOS drive name).
inline bool final_name(HANDLE handle,DWORD volume,std::wstring& result) {
    const auto size=GetFinalPathNameByHandleW(handle,nullptr,0,FILE_NAME_NORMALIZED|volume);
    if(!size)return false;
    std::vector<wchar_t> name(size+1);
    const auto length=GetFinalPathNameByHandleW(handle,name.data(),static_cast<DWORD>(name.size()),FILE_NAME_NORMALIZED|volume);
    if(!length || length>=name.size())return false;
    result.assign(name.data(),length);return true;
}
// The long, canonical name of an existing directory (as GetFinalPathNameByHandle
// gives it, with `drive`), or empty.
inline std::wstring canonical_directory(const std::wstring& directory,const std::wstring& drive) {
    HANDLE handle=CreateFileW(directory.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
    if(handle==INVALID_HANDLE_VALUE)return {};
    std::wstring result;
    const auto size=GetFinalPathNameByHandleW(handle,nullptr,0,FILE_NAME_NORMALIZED|VOLUME_NAME_NONE);
    if(size) {
        std::vector<wchar_t> name(size+1);
        const auto length=GetFinalPathNameByHandleW(handle,name.data(),static_cast<DWORD>(name.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_NONE);
        if(length && length<name.size())result=drive+std::wstring(name.data(),length);
    }
    CloseHandle(handle);
    while(result.size()>3 && result.back()==L'\\')result.pop_back();
    return result;
}
struct Root {
    DWORD error=ERROR_SUCCESS;
    // The guest's "/": the worker's runtime directory, as the working
    // directory names it and in the canonical handle namespace.
    std::wstring root,canonical_root;
    std::wstring disk,canonical_disk,drive;
    // /data: the app's ANDROID_DATA directory (the engine's per-app writable
    // directory inside the AppContainer), resolved once like /system. Absent
    // when ANDROID_DATA is not set; Windows ACLs decide every access below it.
    std::wstring data;
    // The same directory in the canonical handle namespace (long names, as
    // GetFinalPathNameByHandle gives them), for restore(): a canonical path
    // below it is the app's /data path, never the host's.
    std::wstring canonical_data;
    // The certificates of this PC's own that the engine put beside the app's data, over Android's
    // list (engine/src/windows_roots.cpp); empty without any. The app can only read them.
    std::wstring certificates,canonical_certificates;
    // Code that system packages in processes of their own unpacked for every app (sandbox.cpp kModules): /data/user/0/PACKAGE/app_chimera
    // is the folder in that package's data, readable only, and nothing else of it.
    struct Modules {std::wstring guest,directory;};
    std::vector<Modules> modules;
    // Every mount over the root, by guest name.
    std::vector<adr_system_path::Mount> mounts;
    // The NT name of the runtime directory's volume (\Device\HarddiskVolumeN),
    // to name an open handle with this drive letter (restore_handle).
    std::wstring volume_nt;
    Root() {
        const DWORD count=GetCurrentDirectoryW(0,nullptr);
        if(!count){error=GetLastError();return;}
        std::vector<wchar_t> current(count);
        const auto written=GetCurrentDirectoryW(count,current.data());
        if(!written || written>=count){error=written?ERROR_FILENAME_EXCED_RANGE:GetLastError();return;}
        std::wstring directory(current.data(),written);
        if(directory.size()<3 || directory[1]!=L':' || directory[2]!=L'\\') {error=ERROR_NOT_SUPPORTED;return;}
        upper_drive(directory);
        drive=directory.substr(0,2);
        root=directory;while(root.size()>3 && root.back()==L'\\')root.pop_back();
        if(directory.back()!=L'\\')directory+=L'\\';
        disk=directory+L"system";
        canonical_root=canonical_directory(L".",drive);
        if(canonical_root.empty()){error=GetLastError()?GetLastError():ERROR_PATH_NOT_FOUND;return;}
        canonical_disk=canonical_root+(canonical_root.back()==L'\\'?L"":L"\\")+L"system";
        {
            HANDLE handle=CreateFileW(L".",FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
            std::wstring nt,none;
            if(handle!=INVALID_HANDLE_VALUE) {
                if(final_name(handle,VOLUME_NAME_NT,nt) && final_name(handle,VOLUME_NAME_NONE,none) && !none.empty() &&
                   nt.size()>none.size() && nt.compare(nt.size()-none.size(),none.size(),none)==0)volume_nt=nt.substr(0,nt.size()-none.size());
                CloseHandle(handle);
            }
        }
        wchar_t value[1024];
        const auto chars=GetEnvironmentVariableW(L"ANDROID_DATA",value,1024);
        if(chars && chars<1024) {
            std::wstring relative(value,chars);for(auto& c:relative)if(c==L'/')c=L'\\';
            const auto full=GetFullPathNameW(relative.c_str(),0,nullptr,nullptr);
            if(full) {
                std::vector<wchar_t> absolute(full);
                const auto written=GetFullPathNameW(relative.c_str(),full,absolute.data(),nullptr);
                if(written && written<full)data.assign(absolute.data(),written);
            }
        }
        if(!data.empty()) {
            upper_drive(data);
            canonical_data=canonical_directory(data,drive);
            while(data.size()>3 && data.back()==L'\\')data.pop_back();
        }
        mounts.push_back({L"system",disk});
        // A device's 32-bit libraries, where a 32-bit app that opens them itself looks (KOReader's own loader).
        mounts.push_back({L"system/lib",disk+L"\\lib64\\arm"});
        // The app's emulated shared storage (/storage/emulated/0) is its own
        // ANDROID_DATA/media/0, as /data/media/0 backs it on a device.
        if(!data.empty()){mounts.push_back({L"data",data});mounts.push_back({L"storage/emulated/0",data+L"\\media\\0"});}
        const auto beside=[](const std::wstring& directory) {
            const auto end=directory.find_last_of(L'\\');
            return end==directory.npos || end<3?std::wstring():directory.substr(0,end)+L"\\cacerts";
        };
        if(const auto folder=beside(data);!folder.empty()) {
            const auto attributes=GetFileAttributesW(folder.c_str());
            if(attributes!=INVALID_FILE_ATTRIBUTES && (attributes&FILE_ATTRIBUTE_DIRECTORY) && !(attributes&FILE_ATTRIBUTE_REPARSE_POINT)) {
                certificates=folder;canonical_certificates=beside(canonical_data);
                mounts.push_back({L"system/etc/security/cacerts",certificates});
            }
        }
        add_modules();
        // The i18n and time zone modules, where ANDROID_I18N_ROOT and
        // ANDROID_TZDATA_ROOT name them for the app (ICU and tz data).
        mounts.push_back({L"apex/com.android.i18n",directory+L"i18n"});
        mounts.push_back({L"apex/com.android.tzdata",directory+L"tzdata"});
    }
    // ANDRODOS_SYSTEM_MODULES: "FOLDER|USER/PACKAGE;USER/PACKAGE", from the engine.
    void add_modules() {
        const auto size=GetEnvironmentVariableW(L"ANDRODOS_SYSTEM_MODULES",nullptr,0);
        if(!size)return;
        std::vector<wchar_t> value(size);
        const auto length=GetEnvironmentVariableW(L"ANDRODOS_SYSTEM_MODULES",value.data(),size);
        if(!length || length>=size)return;
        for(auto& entry:adr_system_path::system_modules(std::wstring_view(value.data(),length))) {
            upper_drive(entry.directory);
            mounts.push_back(entry);
            modules.push_back({L"/"+entry.name,entry.directory});
        }
    }
};
inline const Root& root() {static const Root value;return value;}
inline DWORD initialize() {return root().error;}
// An absolute guest name used by the engine's own code (libbase, ART's
// loaders, SQLite): resolved in the guest file system. Relative names, and
// names already in a Windows namespace (a drive, "\\?\"), are the engine's
// own and stay as they are. `mounted` tells a name inside a mount from one
// only below the guest root.
inline DWORD translate(std::wstring& path,bool* mounted=nullptr) {
    if(mounted)*mounted=false;
    const auto& mount=root();if(mount.error)return mount.error;
    const bool rooted=!path.empty() && adr_system_path::separator(path[0]) && !(path.size()>1 && adr_system_path::separator(path[1]));
    if(!rooted)return ERROR_SUCCESS;
    auto resolved=adr_system_path::translate_guest(path,mount.mounts,mount.root);
    if(resolved.kind==adr_system_path::Mapping::rejected)return ERROR_INVALID_NAME;
    if(resolved.kind!=adr_system_path::Mapping::mapped)return ERROR_FILE_NOT_FOUND;
    if(mounted)*mounted=resolved.mounted;
    path=std::move(resolved.path);
    return ERROR_SUCCESS;
}
// A name as the app gives it (libcore's files, the C library's system
// calls): absolute, or relative to the app's working directory "/". The
// result is always a disk path inside the guest file system; a name that
// would leave it (a drive, a stream, a device, a Windows alias) is refused
// with ERROR_INVALID_NAME, an empty one with ERROR_FILE_NOT_FOUND.
inline DWORD guest(std::wstring& path) {
    const auto& mount=root();if(mount.error)return mount.error;
    auto resolved=adr_system_path::translate_guest(path,mount.mounts,mount.root);
    if(resolved.kind==adr_system_path::Mapping::rejected)return ERROR_INVALID_NAME;
    if(resolved.kind!=adr_system_path::Mapping::mapped)return ERROR_FILE_NOT_FOUND;
    path=std::move(resolved.path);
    return ERROR_SUCCESS;
}
// A canonical host path inside the guest file system, as the guest names it:
// the modules, /system, the app's emulated storage (/storage/emulated/0,
// ANDROID_DATA/media/0), /data, and "/" for the rest of the runtime directory.
// Without this, a canonical path (File.getCanonicalPath, realpath, readlink of
// /proc/self/fd) would name the Windows user's profile. False for a path
// outside the guest file system.
inline bool restore(std::wstring& canonical_disk_path) {
    const auto& mount=root();if(mount.error)return false;
    std::wstring host=canonical_disk_path;upper_drive(host);
    std::optional<std::wstring> resolved;
    for(const auto* base:{&mount.canonical_root,&mount.root}) {
        if(resolved)break;
        const std::wstring prefix=*base+(base->back()==L'\\'?L"":L"\\");
        resolved=adr_system_path::to_guest_named(host,prefix+L"i18n",L"/apex/com.android.i18n");
        if(!resolved)resolved=adr_system_path::to_guest_named(host,prefix+L"tzdata",L"/apex/com.android.tzdata");
        if(!resolved)resolved=adr_system_path::to_guest_named(host,prefix+L"system\\lib64\\arm",L"/system/lib");
        if(!resolved)resolved=adr_system_path::to_guest_named(host,prefix+L"system",L"/system");
    }
    for(const auto* directory:{&mount.canonical_certificates,&mount.certificates})
        if(!resolved && !directory->empty())resolved=adr_system_path::to_guest_named(host,*directory,L"/system/etc/security/cacerts");
    for(const auto* directory:{&mount.canonical_data,&mount.data}) {
        if(resolved || directory->empty())continue;
        resolved=adr_system_path::to_guest_named(host,*directory+L"\\media\\0",L"/storage/emulated/0");
        if(!resolved)resolved=adr_system_path::to_guest_named(host,*directory,L"/data");
    }
    for(const auto& entry:mount.modules) {
        if(resolved)break;
        resolved=adr_system_path::to_guest_named(host,entry.directory,entry.guest);
        if(resolved)break;
        // The folder's long, canonical name: looked up only here, as the package's process may make the folder later than this one starts.
        const auto canonical=canonical_directory(entry.directory,mount.drive);
        if(!canonical.empty())resolved=adr_system_path::to_guest_named(host,canonical,entry.guest);
    }
    for(const auto* base:{&mount.canonical_root,&mount.root}) {
        if(resolved)break;
        resolved=adr_system_path::to_guest_named(host,*base,L"");
        if(resolved && resolved->empty())*resolved=L"/";
    }
    if(!resolved)return false;
    canonical_disk_path=std::move(*resolved);return true;
}
// The guest name of an open file or directory: its final name on the runtime
// directory's volume, from the NT and volume-relative names (VOLUME_NAME_DOS is
// refused inside an AppContainer), then as the guest names it (restore). False
// for another volume or a file outside the guest file system.
inline bool restore_handle(HANDLE file,std::wstring& guest) {
    const auto& mount=root();if(mount.error || mount.volume_nt.empty())return false;
    std::wstring nt,none;
    if(!final_name(file,VOLUME_NAME_NT,nt) || !final_name(file,VOLUME_NAME_NONE,none))return false;
    if(none.empty() || none[0]!=L'\\' || nt!=mount.volume_nt+none)return false;
    std::wstring host=mount.drive+none;
    if(!restore(host))return false;
    guest=std::move(host);return true;
}
inline DWORD font_filename(std::string_view input,std::string& output) {
    if(input.empty() || input.size()>32767 || input.find('\0')!=input.npos)return ERROR_INVALID_NAME;
    const auto count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,input.data(),static_cast<int>(input.size()),nullptr,0);
    if(!count)return GetLastError();
    std::wstring wide(count,L'\0');
    if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,input.data(),static_cast<int>(input.size()),wide.data(),count)!=count)return GetLastError();
    // The original Typeface file cache receives only font paths from the
    // system configuration. Accept exactly paths inside the /system mount and
    // refuse every other namespace (drive, UNC, device, stream, relative).
    const auto& mount=root();if(mount.error)return mount.error;
    auto resolved=adr_system_path::translate(wide,mount.disk);
    if(resolved.kind!=adr_system_path::Mapping::mapped)return ERROR_ACCESS_DENIED;
    wide=std::move(resolved.path);
    const auto size=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide.data(),static_cast<int>(wide.size()),nullptr,0,nullptr,nullptr);
    if(!size)return GetLastError();
    output.resize(size);
    if(WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,wide.data(),static_cast<int>(wide.size()),output.data(),size,nullptr,nullptr)!=size)return GetLastError();
    return ERROR_SUCCESS;
}
}
