// SPDX-License-Identifier: Apache-2.0
// Windows backing for the explicit read-only /system mount. Capture while the
// trusted worker is in its staged runtime directory, before application code.
#pragma once
#include <windows.h>
#include <string>
#include <vector>
#include "guest_system_path.hpp"

namespace adr_system_mount {
struct Root {
    DWORD error=ERROR_SUCCESS;
    std::wstring disk,canonical_disk,drive;
    // /data: the app's ANDROID_DATA directory (the engine's per-app writable
    // directory inside the AppContainer), resolved once like /system. Absent
    // when ANDROID_DATA is not set; Windows ACLs decide every access below it.
    std::wstring data;
    // The same directory in the canonical handle namespace (long names, as
    // GetFinalPathNameByHandle gives them), for restore(): a canonical path
    // below it is the app's /data path, never the host's.
    std::wstring canonical_data;
    Root() {
        const DWORD count=GetCurrentDirectoryW(0,nullptr);
        if(!count){error=GetLastError();return;}
        std::vector<wchar_t> current(count);
        const auto written=GetCurrentDirectoryW(count,current.data());
        if(!written || written>=count){error=written?ERROR_FILENAME_EXCED_RANGE:GetLastError();return;}
        std::wstring directory(current.data(),written);
        if(directory.size()<3 || directory[1]!=L':' || directory[2]!=L'\\') {error=ERROR_NOT_SUPPORTED;return;}
        drive=directory.substr(0,2);
        if(directory.back()!=L'\\')directory+=L'\\';
        disk=directory+L"system";
        HANDLE handle=CreateFileW(L".",FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
        if(handle==INVALID_HANDLE_VALUE){error=GetLastError();return;}
        const auto needed=GetFinalPathNameByHandleW(handle,nullptr,0,FILE_NAME_NORMALIZED|VOLUME_NAME_NONE);
        if(!needed){error=GetLastError();CloseHandle(handle);return;}
        std::vector<wchar_t> canonical(needed+1);
        const auto length=GetFinalPathNameByHandleW(handle,canonical.data(),static_cast<DWORD>(canonical.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_NONE);
        if(!length || length>=canonical.size())error=length?ERROR_FILENAME_EXCED_RANGE:GetLastError();
        else {
            canonical_disk=drive+std::wstring(canonical.data(),length);
            if(canonical_disk.back()!=L'\\')canonical_disk+=L'\\';
            canonical_disk+=L"system";
        }
        CloseHandle(handle);
        if(error)return;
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
            HANDLE directory=CreateFileW(data.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                nullptr,OPEN_EXISTING,FILE_FLAG_BACKUP_SEMANTICS,nullptr);
            if(directory!=INVALID_HANDLE_VALUE) {
                const auto size=GetFinalPathNameByHandleW(directory,nullptr,0,FILE_NAME_NORMALIZED|VOLUME_NAME_NONE);
                if(size) {
                    std::vector<wchar_t> name(size+1);
                    const auto length=GetFinalPathNameByHandleW(directory,name.data(),static_cast<DWORD>(name.size()),FILE_NAME_NORMALIZED|VOLUME_NAME_NONE);
                    if(length && length<name.size())canonical_data=drive+std::wstring(name.data(),length);
                }
                CloseHandle(directory);
            }
            while(canonical_data.size()>3 && canonical_data.back()==L'\\')canonical_data.pop_back();
            while(data.size()>3 && data.back()==L'\\')data.pop_back();
        }
    }
};
inline const Root& root() {static const Root value;return value;}
inline DWORD initialize() {return root().error;}
inline DWORD translate(std::wstring& path) {
    const auto& mount=root();if(mount.error)return mount.error;
    auto resolved=adr_system_path::translate(path,mount.disk);
    if(resolved.kind==adr_system_path::Mapping::unmapped && !mount.data.empty())
        resolved=adr_system_path::translate_named(path,L"data",mount.data);
    // The app's emulated shared storage (/storage/emulated/0) is its own
    // ANDROID_DATA/media/0, as /data/media/0 backs it on a device.
    if(resolved.kind==adr_system_path::Mapping::unmapped && !mount.data.empty())
        resolved=adr_system_path::translate_named(path,L"storage/emulated/0",mount.data+L"\\media\\0");
    if(resolved.kind==adr_system_path::Mapping::rejected)return ERROR_INVALID_NAME;
    if(resolved.kind==adr_system_path::Mapping::mapped)path=std::move(resolved.path);
    return ERROR_SUCCESS;
}
// A host path below a mount, as the guest names it: /system, the app's
// emulated storage (/storage/emulated/0, ANDROID_DATA/media/0) and /data.
// Without this, a canonical path inside the app's data (File.getCanonicalPath,
// realpath) would name the Windows user's profile.
inline bool restore(std::wstring& canonical_disk_path) {
    const auto& mount=root();if(mount.error)return false;
    auto resolved=adr_system_path::to_guest(canonical_disk_path,mount.canonical_disk);
    for(const auto* directory:{&mount.canonical_data,&mount.data}) {
        if(resolved || directory->empty())continue;
        resolved=adr_system_path::to_guest_named(canonical_disk_path,*directory+L"\\media\\0",L"/storage/emulated/0");
        if(!resolved)resolved=adr_system_path::to_guest_named(canonical_disk_path,*directory,L"/data");
    }
    if(!resolved)return false;
    canonical_disk_path=std::move(*resolved);return true;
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
