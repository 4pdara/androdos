// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// WebView on Windows (art/framework/WEBVIEW-HOST.md): the engine's part
// outside the AppContainer. See webview_job.cpp.
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace androdos {

// The minimum Microsoft Edge WebView2 runtime the engine admits.
constexpr unsigned kWebViewMinimumVersion[4] = {156, 0, 0, 0};
// Processes the job of an app that uses WebView may hold at once (the app and
// WebView2's browser, GPU, network, storage, crashpad and renderer processes).
constexpr DWORD kWebViewProcessLimit = 16;
// The exit code of a child the engine ended because it was not WebView2.
constexpr UINT kWebViewRejectedExit = 0x4144574B;  // "ADWK"

struct WebViewRuntime {
    bool ok = false;
    std::wstring reason;   // no-runtime, runtime-too-old, invalid-signature (when !ok)
    std::wstring version;  // the best runtime found, if any
    std::wstring folder;   // the version folder holding msedgewebview2.exe
    std::wstring exe;
    std::wstring signer;
    bool simulated = false;
    int candidates = 0;
    // The verified executable's identity (volume, file id, size, last write).
    ULONGLONG volume = 0;
    FILE_ID_128 file_id{};
    LONGLONG size = 0, written = 0;
};

// Finds the installed Evergreen WebView2 runtime (machine-wide or per user),
// checks msedgewebview2.exe's Authenticode signature (Microsoft) and its
// version against kWebViewMinimumVersion.
WebViewRuntime detect_webview_runtime(bool simulate_missing);
// The runtime of this run (detect_webview_runtime; ANDRODOS_WEBVIEW_TEST=no-runtime simulates none).
WebViewRuntime find_webview_runtime();

// The job of one run-app process: starts with one process; widened to
// kWebViewProcessLimit only when the app asks for WebView (and the runtime is
// admitted); every new process of the job that is not the verified
// msedgewebview2.exe is terminated.
class WebViewJob {
public:
    WebViewJob(HANDLE job, const JOBOBJECT_EXTENDED_LIMIT_INFORMATION& limits, std::wstring app_sid, WebViewRuntime runtime);
    ~WebViewJob();
    WebViewJob(const WebViewJob&) = delete;
    WebViewJob& operator=(const WebViewJob&) = delete;
    // Handles the app process inherits (request: signal only; granted: wait only).
    HANDLE request_for_child() const { return child_request_; }
    HANDLE granted_for_child() const { return child_granted_; }
    std::vector<std::wstring> environment() const;
    void start(DWORD app_pid);
    // After the app process ended: ends what is left of its job.
    void finish();
    std::string report_json() const;

private:
    void monitor();
    void admit(DWORD pid);
    void widen();
    HANDLE job_;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits_;
    std::wstring app_sid_;
    WebViewRuntime runtime_;
    // Windows' console host (System32\conhost.exe), which Windows starts for
    // the app's console in its job (identity: volume, file id, size, write time).
    bool conhost_valid_ = false;
    ULONGLONG conhost_volume_ = 0;
    FILE_ID_128 conhost_id_{};
    LONGLONG conhost_size_ = 0, conhost_written_ = 0;
    int console_hosts_ = 0;
    HANDLE port_ = nullptr, request_ = nullptr, granted_ = nullptr;
    HANDLE child_request_ = nullptr, child_granted_ = nullptr;
    std::thread thread_;
    std::atomic<bool> stop_{false};
    DWORD app_pid_ = 0;
    mutable std::mutex lock_;
    bool requested_ = false, widened_ = false, finished_ = false;
    DWORD limit_at_exit_ = 0;
    int allowed_ = 0, allowed_in_app_container_ = 0, unverifiable_ = 0, limit_reached_ = 0, ended_at_exit_ = 0;
    std::vector<std::pair<DWORD, std::wstring>> killed_;
};

}  // namespace androdos
