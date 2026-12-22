// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Picking a file of the Windows user for an app (art/framework/ACTIVITY-HOST.md,
// "Files of the Windows user"), outside the AppContainer.
//
// What the app can do: signal the request event (EVENT_MODIFY_STATE only) and
// wait on the done event (SYNCHRONIZE only). It sends no data, so nothing here
// parses anything that comes from the app. The engine shows Windows' Open
// dialog as the user; the user's choice is copied into first\picked\<n>\,
// which the app may read but not change, and the answer goes to
// first\picked\result.txt.
//
// The app can write everywhere else under first\, so the picked folder is
// made before the app starts (whatever was there is removed without following
// links), checked not to be a link, and held open without FILE_SHARE_DELETE
// for the whole run: the app cannot delete, rename or replace it while the
// engine writes into it, and it cannot create anything inside it.
#include "file_pick.h"
#include <objbase.h>
#include <shobjidl.h>
#include <sddl.h>
#include <aclapi.h>
#include <iostream>
#include <stdexcept>
#include <syncstream>

namespace androdos {
namespace fs = std::filesystem;

namespace {

std::wstring long_path(const fs::path& path) {
    const std::wstring text = fs::absolute(path).wstring();
    if (text.rfind(L"\\\\?\\", 0) == 0) return text;
    if (text.rfind(L"\\\\", 0) == 0) return L"\\\\?\\UNC\\" + text.substr(2);
    return L"\\\\?\\" + text;
}

std::string to_utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string out(static_cast<size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size, nullptr, nullptr);
    return out;
}

// Removes what is at path without following links: a junction or a symbolic
// link is removed itself, never what it points to.
void remove_tree(const std::wstring& path) {
    const DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return;
    if (attributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(path.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY);
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        DeleteFileW(path.c_str());
        return;
    }
    if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        WIN32_FIND_DATAW entry{};
        HANDLE find = FindFirstFileExW((path + L"\\*").c_str(), FindExInfoBasic, &entry, FindExSearchNameMatch, nullptr, 0);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                const std::wstring name = entry.cFileName;
                if (name != L"." && name != L"..") remove_tree(path + L"\\" + name);
            } while (FindNextFileW(find, &entry));
            FindClose(find);
        }
    }
    RemoveDirectoryW(path.c_str());
}

BOOL CALLBACK close_window(HWND window, LPARAM) {
    PostMessageW(window, WM_CLOSE, 0, 0);
    return TRUE;
}

}  // namespace

FilePickBroker::FilePickBroker(const fs::path& data, const std::wstring& user_sid, const std::wstring& app_sid)
    : picked_(data / L"picked") {
    try {
        const std::wstring folder = long_path(picked_);
        remove_tree(folder);
        if (!CreateDirectoryW(folder.c_str(), nullptr))
            throw std::runtime_error("Create the picked folder: " + std::to_string(GetLastError()));
        folder_ = CreateFileW(folder.c_str(), READ_CONTROL | WRITE_DAC | FILE_LIST_DIRECTORY | FILE_TRAVERSE | FILE_READ_ATTRIBUTES,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (folder_ == INVALID_HANDLE_VALUE) throw std::runtime_error("Hold the picked folder: " + std::to_string(GetLastError()));
        FILE_ATTRIBUTE_TAG_INFO tag{};
        if (!GetFileInformationByHandleEx(folder_, FileAttributeTagInfo, &tag, sizeof(tag)) ||
            !(tag.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (tag.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::runtime_error("The picked folder is not a plain folder");
        // The system and the user: full access; the app: read and traverse,
        // for the folder and everything made in it.
        const std::wstring sddl = L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;" + user_sid + L")(A;OICI;0x1200a9;;;" + app_sid + L")";
        PSECURITY_DESCRIPTOR descriptor = nullptr;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr))
            throw std::runtime_error("Build the picked folder's ACL");
        PACL dacl = nullptr;
        BOOL present = FALSE, defaulted = FALSE;
        const BOOL got = GetSecurityDescriptorDacl(descriptor, &present, &dacl, &defaulted);
        const DWORD set = got ? SetSecurityInfo(folder_, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION,
                                                nullptr, nullptr, dacl, nullptr)
                              : static_cast<DWORD>(ERROR_INVALID_SECURITY_DESCR);
        LocalFree(descriptor);
        if (set != ERROR_SUCCESS) throw std::runtime_error("Set the picked folder's ACL: " + std::to_string(set));
        request_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        done_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        stop_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        exited_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!request_ || !done_ || !stop_ || !exited_) throw std::runtime_error("File pick events");
        // The app may only signal the request and wait for the answer.
        if (!DuplicateHandle(GetCurrentProcess(), request_, GetCurrentProcess(), &child_request_, EVENT_MODIFY_STATE, TRUE, 0) ||
            !DuplicateHandle(GetCurrentProcess(), done_, GetCurrentProcess(), &child_done_, SYNCHRONIZE, TRUE, 0))
            throw std::runtime_error("File pick handles for the app");
        thread_ = std::thread([this] { serve(); });
    } catch (...) {
        for (HANDLE* h : {&child_request_, &child_done_, &request_, &done_, &stop_, &exited_})
            if (*h) { CloseHandle(*h); *h = nullptr; }
        if (folder_ != INVALID_HANDLE_VALUE) { CloseHandle(folder_); folder_ = INVALID_HANDLE_VALUE; }
        throw;
    }
}

FilePickBroker::~FilePickBroker() {
    finish();
    // A serving thread that would not stop still uses the events and the folder.
    if (thread_.joinable()) return;
    for (HANDLE h : {child_request_, child_done_, request_, done_, stop_, exited_})
        if (h) CloseHandle(h);
    if (folder_ != INVALID_HANDLE_VALUE) CloseHandle(folder_);
}

std::vector<std::wstring> FilePickBroker::environment() const {
    return {L"ANDRODOS_FILE_PICK=" + std::to_wstring(reinterpret_cast<uintptr_t>(child_request_)) + L"," +
            std::to_wstring(reinterpret_cast<uintptr_t>(child_done_)) + L"," + std::to_wstring(GetCurrentProcessId())};
}

void FilePickBroker::start() {
    std::lock_guard<std::mutex> hold(lock_);
    if (child_request_) { CloseHandle(child_request_); child_request_ = nullptr; }
    if (child_done_) { CloseHandle(child_done_); child_done_ = nullptr; }
}

void FilePickBroker::finish() {
    {
        std::lock_guard<std::mutex> hold(lock_);
        if (finished_) return;
        finished_ = true;
    }
    InterlockedExchange(reinterpret_cast<volatile LONG*>(&cancel_copy_), TRUE);  // a copy still running stops
    if (stop_) SetEvent(stop_);
    if (!thread_.joinable()) return;
    // A dialog still open belongs to the serving thread: close it (Cancel).
    for (int attempt = 0; attempt < 100 && WaitForSingleObject(exited_, 0) == WAIT_TIMEOUT; ++attempt) {
        if (const DWORD id = thread_id_.load()) EnumThreadWindows(id, close_window, 0);
        Sleep(50);
    }
    if (WaitForSingleObject(exited_, 0) == WAIT_OBJECT_0) thread_.join();
    else std::osyncstream(std::cerr) << "ANDRODOS_FILE_PICK stop=late\n";
}

void FilePickBroker::serve() {
    thread_id_ = GetCurrentThreadId();
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const HANDLE waits[2] = {stop_, request_};
    while (WaitForMultipleObjects(2, waits, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        unsigned sequence = 0;
        {
            std::lock_guard<std::mutex> hold(lock_);
            sequence = ++sequence_;
        }
        answer(sequence);
    }
    if (SUCCEEDED(com)) CoUninitialize();
    SetEvent(exited_);
}

void FilePickBroker::answer(unsigned sequence) {
    std::osyncstream(std::cerr) << "ANDRODOS_FILE_PICK request sequence=" << sequence << "\n";
    IFileOpenDialog* dialog = nullptr;
    HRESULT shown = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(shown)) {
        write_result(sequence, "failed", L"", 0);
        return;
    }
    FILEOPENDIALOGOPTIONS options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT);
    shown = dialog->Show(nullptr);
    std::wstring source;
    if (SUCCEEDED(shown)) {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item))) {
            PWSTR path = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                source = path;
                CoTaskMemFree(path);
            }
            item->Release();
        }
    }
    dialog->Release();
    if (shown == HRESULT_FROM_WIN32(ERROR_CANCELLED)) {
        write_result(sequence, "cancelled", L"", 0);
        return;
    }
    const std::wstring name = fs::path(source).filename().wstring();
    if (FAILED(shown) || source.empty() || name.empty()) {
        write_result(sequence, "failed", L"", 0);
        return;
    }
    // A folder the app cannot change (the held picked folder's ACL is
    // inherited); the copy is the app's, the user's file stays as it is.
    const std::wstring folder = long_path(picked_ / std::to_wstring(sequence));
    const std::wstring target = folder + L"\\" + name;
    if (!CreateDirectoryW(folder.c_str(), nullptr) ||
        !CopyFileExW(long_path(source).c_str(), target.c_str(), nullptr, nullptr, &cancel_copy_, COPY_FILE_FAIL_IF_EXISTS)) {
        std::osyncstream(std::cerr) << "ANDRODOS_FILE_PICK copy failed error=" << GetLastError() << "\n";
        write_result(sequence, "failed", L"", 0);
        return;
    }
    WIN32_FILE_ATTRIBUTE_DATA facts{};
    unsigned long long size = 0;
    if (GetFileAttributesExW(target.c_str(), GetFileExInfoStandard, &facts))
        size = (static_cast<unsigned long long>(facts.nFileSizeHigh) << 32) | facts.nFileSizeLow;
    write_result(sequence, "picked", std::to_wstring(sequence) + L"/" + name, size);
}

// The answer the app reads (/data/picked/result.txt): written whole, then
// moved over the previous one, then the done event. The file's name is not
// logged (it can be personal); the app learns it from the answer.
void FilePickBroker::write_result(unsigned sequence, const char* status, const std::wstring& relative, unsigned long long size) {
    std::string text = "androdos-file-pick 1\nsequence=" + std::to_string(sequence) + "\nstatus=" + status + "\n";
    if (!relative.empty()) text += "file=" + to_utf8(relative) + "\nsize=" + std::to_string(size) + "\n";
    const std::wstring temporary = long_path(picked_ / L"result.tmp"), result = long_path(picked_ / L"result.txt");
    bool written = false;
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD count = 0;
        written = WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &count, nullptr) && count == text.size();
        CloseHandle(file);
    }
    written = written && MoveFileExW(temporary.c_str(), result.c_str(), MOVEFILE_REPLACE_EXISTING);
    std::osyncstream(std::cerr) << "ANDRODOS_FILE_PICK sequence=" << sequence << " status=" << status << " size=" << size
              << " answer=" << (written ? "written" : "failed") << "\n";
    SetEvent(done_);
}

}  // namespace androdos
