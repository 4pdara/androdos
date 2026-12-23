// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Picking a file of the Windows user for an app (art/framework/ACTIVITY-HOST.md,
// "Files of the Windows user"): the engine's part outside the AppContainer.
// See file_pick.cpp.
#pragma once
#include <windows.h>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace androdos {

// One run-app process's file dialog. The app can only signal a request (an
// event, no data) and wait for the answer (another event); the engine shows
// Windows' own Open dialog as the user, copies the file the user chose into
// first\picked\<n>\ (the app may read there, never write), and writes the
// answer to first\picked\result.txt. Nothing the app writes is read here.
class FilePickBroker {
public:
    // data: DATA_ROOT\APP_ID\first. Throws when the picked folder cannot be
    // made safe; the run then goes on without file picking.
    FilePickBroker(const std::filesystem::path& data, const std::wstring& user_sid, const std::wstring& app_sid);
    ~FilePickBroker();
    FilePickBroker(const FilePickBroker&) = delete;
    FilePickBroker& operator=(const FilePickBroker&) = delete;
    // Handles the app process inherits (request: signal only; done: wait only).
    HANDLE request_for_child() const { return child_request_; }
    HANDLE done_for_child() const { return child_done_; }
    // ANDRODOS_FILE_PICK=<request>,<done>,<engine process id>.
    std::vector<std::wstring> environment() const;
    // After CreateProcess: the child copies are the app's now.
    void start();
    // After the app process ended: closes an open dialog and stops.
    void finish();
    // Whether nothing of it runs any more (BrokerPointer, broker_pointer.h).
    bool stopped() const { return !thread_.joinable(); }

private:
    void serve();
    void answer(unsigned sequence);
    void write_result(unsigned sequence, const char* status, const std::wstring& relative, unsigned long long size);
    std::filesystem::path picked_;
    HANDLE folder_ = INVALID_HANDLE_VALUE;  // held without FILE_SHARE_DELETE for the whole run
    HANDLE request_ = nullptr, done_ = nullptr, stop_ = nullptr, exited_ = nullptr;
    HANDLE child_request_ = nullptr, child_done_ = nullptr;
    std::thread thread_;
    std::atomic<DWORD> thread_id_{0};
    std::mutex lock_;
    bool finished_ = false;
    unsigned sequence_ = 0;
    // CopyFileExW reads it while copying; finish() sets it.
    BOOL cancel_copy_ = FALSE;
};

}  // namespace androdos
