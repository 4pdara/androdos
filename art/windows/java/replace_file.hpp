// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#pragma once
#include <windows.h>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>
// rename(2) for the app's files. On Linux the new file takes the name even while somebody reads the old one, who goes on
// reading what they opened. MoveFileEx refuses that with ERROR_ACCESS_DENIED, also when the reader shares deletion; Windows
// does it since version 1709 when asked for POSIX semantics. OkHttp's cache lives on it: it replaces an entry another
// request is still reading (Wikipedia showed a white page instead of the article).
namespace adr_java {
inline bool replace_file(const std::wstring& from,const std::wstring& to,bool replace=true) {
    // FILE_RENAME_INFO as FileRenameInfoEx reads it, whatever the SDK's target version declares.
    struct Rename {DWORD flags;HANDLE root;DWORD bytes;wchar_t name[1];};
    constexpr DWORD kReplace=0x1,kPosix=0x2,kIgnoreReadOnly=0x40;
    constexpr auto kRenameInfoEx=static_cast<FILE_INFO_BY_HANDLE_CLASS>(22);
    DWORD failure=ERROR_SUCCESS;
    const HANDLE file=CreateFileW(from.c_str(),DELETE|SYNCHRONIZE,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file!=INVALID_HANDLE_VALUE) {
        const size_t bytes=to.size()*sizeof(wchar_t);
        std::vector<ULONGLONG> room((offsetof(Rename,name)+bytes+sizeof(wchar_t))/sizeof(ULONGLONG)+1);
        auto info=reinterpret_cast<Rename*>(room.data());
        info->flags=kPosix|(replace?kReplace|kIgnoreReadOnly:0);info->bytes=static_cast<DWORD>(bytes);
        std::memcpy(info->name,to.c_str(),bytes);
        const bool renamed=SetFileInformationByHandle(file,kRenameInfoEx,info,static_cast<DWORD>(room.size()*sizeof(ULONGLONG)))!=FALSE;
        if(!renamed)failure=GetLastError();
        CloseHandle(file);
        if(renamed)return true;
        // Only a file system or a Windows without this kind of rename gets the older one.
        if(failure!=ERROR_INVALID_PARAMETER && failure!=ERROR_NOT_SUPPORTED && failure!=ERROR_INVALID_FUNCTION && failure!=ERROR_CALL_NOT_IMPLEMENTED) {
            SetLastError(failure);return false;
        }
    }
    return MoveFileExW(from.c_str(),to.c_str(),replace?MOVEFILE_REPLACE_EXISTING:0)!=FALSE;
}
}
