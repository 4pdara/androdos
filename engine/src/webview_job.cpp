// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
//
// WebView on Windows (art/framework/WEBVIEW-HOST.md, owner decision of 8
// December 2026): the engine's part, outside the app's AppContainer.
//
// The WebView2 runtime: Microsoft's Evergreen runtime, already on Windows and
// never shipped by AndroDos. The engine finds it (EdgeUpdate's registration,
// machine-wide or per user, and its standard folders), checks that
// msedgewebview2.exe carries a valid Authenticode signature by Microsoft
// (WinVerifyTrust, leaf organisation "Microsoft Corporation", chain ending in
// a Microsoft root), that its file version is its folder's and that it is at
// least kWebViewMinimumVersion, and tells the app which folder to use
// (ANDRODOS_WEBVIEW_RUNTIME) or why there is none.
//
// The job: an app's job admits one process. When the app creates its first
// WebView it signals an event the engine gave it; only then, and only with an
// admitted runtime, the engine raises the job's process limit to
// kWebViewProcessLimit and answers. From the start, every process that joins
// the job (JOB_OBJECT_MSG_NEW_PROCESS through the job's completion port) other
// than the app itself must be that exact msedgewebview2.exe (same volume, file
// id, size and last write as the verified file); any other is terminated.
// Nothing is added to the AppContainer profile: WebView2's processes run in
// the app's AppContainer with the app's capabilities.
//
// Language (owner decision of 8 December 2026): this is C++ in the existing
// engine because it parses nothing an app supplies. Its inputs are kernel job
// notifications (a process id), the kernel's image path of that process, file
// identities and signatures read by Windows (WinVerifyTrust), registry values
// written by Microsoft's installer, and one event signal. The app chooses
// which executable to start, but the engine only compares that file's identity
// with the verified one; it never reads the file or anything the app wrote.
#include "webview_job.h"

#include <aclapi.h>
#include <sddl.h>
#include <softpub.h>
#include <wincrypt.h>
#include <wintrust.h>
#include <tlhelp32.h>
#include <winver.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <syncstream>

namespace androdos {
namespace {

std::wstring environment_value(const wchar_t* name) {
    const DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (!n) return {};
    std::wstring value(n, L'\0');
    const DWORD written = GetEnvironmentVariableW(name, value.data(), n);
    value.resize(written < n ? written : 0);
    return value;
}

std::wstring registry_string(HKEY root, const wchar_t* path, const wchar_t* name, REGSAM view) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(root, path, 0, KEY_QUERY_VALUE | view, &key) != ERROR_SUCCESS) return {};
    wchar_t buffer[1024]{};
    DWORD bytes = sizeof(buffer) - sizeof(wchar_t), type = 0;
    const LONG status = RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(buffer), &bytes);
    RegCloseKey(key);
    if (status != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) return {};
    buffer[std::min<size_t>(bytes / sizeof(wchar_t), 1023)] = L'\0';
    return buffer;
}

bool parse_version(const std::wstring& text, std::array<unsigned, 4>& out) {
    unsigned parts[4]{};
    size_t at = 0;
    for (int i = 0; i < 4; ++i) {
        if (at >= text.size() || !iswdigit(text[at])) return false;
        unsigned long value = 0;
        while (at < text.size() && iswdigit(text[at])) {
            value = value * 10 + static_cast<unsigned long>(text[at] - L'0');
            if (value > 0xFFFFul) return false;
            ++at;
        }
        parts[i] = static_cast<unsigned>(value);
        if (i < 3) {
            if (at >= text.size() || text[at] != L'.') return false;
            ++at;
        }
    }
    if (at != text.size()) return false;
    for (int i = 0; i < 4; ++i) out[static_cast<size_t>(i)] = parts[i];
    return true;
}
bool at_least(const std::array<unsigned, 4>& version, const unsigned (&minimum)[4]) {
    for (size_t i = 0; i < 4; ++i) {
        if (version[i] != minimum[i]) return version[i] > minimum[i];
    }
    return true;
}

std::wstring file_version(const std::wstring& path) {
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (!size) return {};
    std::vector<BYTE> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data())) return {};
    VS_FIXEDFILEINFO* info = nullptr;
    UINT length = 0;
    if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) || !info) return {};
    wchar_t text[64];
    swprintf_s(text, L"%u.%u.%u.%u", static_cast<unsigned>(HIWORD(info->dwFileVersionMS)), static_cast<unsigned>(LOWORD(info->dwFileVersionMS)),
               static_cast<unsigned>(HIWORD(info->dwFileVersionLS)), static_cast<unsigned>(LOWORD(info->dwFileVersionLS)));
    return text;
}

std::wstring name_of(PCCERT_CONTEXT cert, DWORD type, const char* oid) {
    wchar_t text[512]{};
    CertGetNameStringW(cert, type, 0, const_cast<char*>(oid), text, 512);
    return text;
}

// A valid Authenticode signature by Microsoft on the file: WinVerifyTrust
// (no network: revocation is not checked, cached URLs only), the signer's
// organisation and the chain's root.
bool microsoft_signed(const std::wstring& path, std::wstring& signer) {
    WINTRUST_FILE_INFO file{};
    file.cbStruct = sizeof(file);
    file.pcwszFilePath = path.c_str();
    WINTRUST_DATA data{};
    data.cbStruct = sizeof(data);
    data.dwUIChoice = WTD_UI_NONE;
    data.fdwRevocationChecks = WTD_REVOKE_NONE;
    data.dwUnionChoice = WTD_CHOICE_FILE;
    data.pFile = &file;
    data.dwStateAction = WTD_STATEACTION_VERIFY;
    data.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL;
    GUID action = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    bool ok = false;
    if (status == ERROR_SUCCESS) {
        CRYPT_PROVIDER_DATA* provider = WTHelperProvDataFromStateData(data.hWVTStateData);
        CRYPT_PROVIDER_SGNR* sgnr = provider ? WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) : nullptr;
        if (sgnr && sgnr->csCertChain > 0 && sgnr->pasCertChain) {
            PCCERT_CONTEXT leaf = sgnr->pasCertChain[0].pCert;
            PCCERT_CONTEXT root = sgnr->pasCertChain[sgnr->csCertChain - 1].pCert;
            const std::wstring organisation = leaf ? name_of(leaf, CERT_NAME_ATTR_TYPE, szOID_ORGANIZATION_NAME) : L"";
            const std::wstring root_name = root ? name_of(root, CERT_NAME_SIMPLE_DISPLAY_TYPE, nullptr) : L"";
            signer = organisation + L" / " + root_name;
            ok = organisation == L"Microsoft Corporation" && root_name.rfind(L"Microsoft ", 0) == 0;
        }
    } else {
        wchar_t text[32];
        swprintf_s(text, L"WinVerifyTrust 0x%08lx", static_cast<unsigned long>(status));
        signer = text;
    }
    data.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(static_cast<HWND>(INVALID_HANDLE_VALUE), &action, &data);
    return ok;
}

struct Identity {
    bool valid = false;
    ULONGLONG volume = 0;
    FILE_ID_128 id{};
    LONGLONG size = 0, written = 0;
};
Identity identity(const std::wstring& path) {
    Identity result;
    HANDLE file = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (file == INVALID_HANDLE_VALUE) return result;
    FILE_ID_INFO id{};
    FILE_BASIC_INFO basic{};
    FILE_STANDARD_INFO standard{};
    if (GetFileInformationByHandleEx(file, FileIdInfo, &id, sizeof(id)) &&
        GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof(basic)) &&
        GetFileInformationByHandleEx(file, FileStandardInfo, &standard, sizeof(standard))) {
        result.valid = true;
        result.volume = id.VolumeSerialNumber;
        result.id = id.FileId;
        result.size = standard.EndOfFile.QuadPart;
        result.written = basic.LastWriteTime.QuadPart;
    }
    CloseHandle(file);
    return result;
}

// The parent process id of a process (0 if it is gone).
DWORD parent_of(DWORD pid) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    DWORD parent = 0;
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry))
        if (entry.th32ProcessID == pid) { parent = entry.th32ParentProcessID; break; }
    CloseHandle(snapshot);
    return parent;
}

std::wstring hex_text(const BYTE* bytes, size_t n) {
    std::wstring text;
    for (size_t i = 0; i < n; ++i) { text += L"0123456789abcdef"[bytes[i] >> 4]; text += L"0123456789abcdef"[bytes[i] & 15]; }
    return text;
}

std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}
std::string json_string(const std::wstring& text) {
    std::string out = "\"";
    for (const unsigned char c : utf8(text)) {
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
        else out += static_cast<char>(c);
    }
    return out + "\"";
}

}  // namespace

WebViewRuntime detect_webview_runtime(bool simulate_missing) {
    WebViewRuntime runtime;
    if (simulate_missing) {
        // Tests only (ANDRODOS_WEBVIEW_TEST=no-runtime): as on a machine without it.
        runtime.reason = L"no-runtime";
        runtime.simulated = true;
        return runtime;
    }
    const wchar_t* client = L"Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
    struct Registration { std::wstring version, location; };
    std::vector<Registration> registrations;
    for (const auto& [root, view] : {std::pair<HKEY, REGSAM>{HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY}, std::pair<HKEY, REGSAM>{HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY},
                                     std::pair<HKEY, REGSAM>{HKEY_CURRENT_USER, 0}}) {
        const std::wstring path = std::wstring(L"SOFTWARE\\") + client;
        Registration r{registry_string(root, path.c_str(), L"pv", view), registry_string(root, path.c_str(), L"location", view)};
        if (!r.version.empty() || !r.location.empty()) registrations.push_back(r);
    }
    std::vector<std::wstring> bases;
    for (const auto& r : registrations) if (!r.location.empty()) bases.push_back(r.location);
    const std::wstring x86 = environment_value(L"ProgramFiles(x86)"), local = environment_value(L"LOCALAPPDATA");
    if (!x86.empty()) bases.push_back(x86 + L"\\Microsoft\\EdgeWebView\\Application");
    if (!local.empty()) bases.push_back(local + L"\\Microsoft\\EdgeWebView\\Application");
    // Candidate version folders: each base's version-named subfolders, and a
    // registered location that is itself the version folder.
    std::vector<std::wstring> folders;
    for (const auto& base : bases) {
        folders.push_back(base);
        WIN32_FIND_DATAW found{};
        HANDLE search = FindFirstFileW((base + L"\\*").c_str(), &found);
        if (search == INVALID_HANDLE_VALUE) continue;
        do {
            std::array<unsigned, 4> parsed{};
            if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && parse_version(found.cFileName, parsed))
                folders.push_back(base + L"\\" + found.cFileName);
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    std::array<unsigned, 4> best{};
    bool have_best = false;
    for (const auto& folder : folders) {
        const std::wstring exe = folder + L"\\msedgewebview2.exe";
        const DWORD attributes = GetFileAttributesW(exe.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_DIRECTORY)) continue;
        ++runtime.candidates;
        const std::wstring version = file_version(exe);
        std::array<unsigned, 4> parsed{};
        if (!parse_version(version, parsed)) continue;
        const size_t slash = folder.find_last_of(L"\\/");
        const std::wstring folder_name = slash == std::wstring::npos ? folder : folder.substr(slash + 1);
        std::array<unsigned, 4> named{};
        if (parse_version(folder_name, named) && named != parsed) continue;  // a half-updated folder
        if (have_best && !(parsed > best)) continue;
        std::wstring signer;
        if (!microsoft_signed(exe, signer)) {
            if (!have_best) { runtime.reason = L"invalid-signature"; runtime.version = version; runtime.signer = signer; }
            continue;
        }
        const Identity id = identity(exe);
        if (!id.valid) continue;
        best = parsed;
        have_best = true;
        runtime.version = version;
        runtime.folder = folder;
        runtime.exe = exe;
        runtime.signer = signer;
        runtime.volume = id.volume;
        runtime.file_id = id.id;
        runtime.size = id.size;
        runtime.written = id.written;
        runtime.reason.clear();
    }
    if (!have_best) {
        if (runtime.reason.empty()) runtime.reason = L"no-runtime";
        return runtime;
    }
    if (!at_least(best, kWebViewMinimumVersion)) {
        runtime.reason = L"runtime-too-old";
        return runtime;
    }
    runtime.ok = true;
    return runtime;
}

WebViewRuntime find_webview_runtime() { return detect_webview_runtime(environment_value(L"ANDRODOS_WEBVIEW_TEST") == L"no-runtime"); }

WebViewJob::WebViewJob(HANDLE job, const JOBOBJECT_EXTENDED_LIMIT_INFORMATION& limits, std::wstring app_sid, WebViewRuntime runtime)
    : job_(job), limits_(limits), app_sid_(std::move(app_sid)), runtime_(std::move(runtime)) {
    wchar_t system_directory[MAX_PATH]{};
    if (GetSystemDirectoryW(system_directory, MAX_PATH)) {
        const Identity conhost = identity(std::wstring(system_directory) + L"\\conhost.exe");
        conhost_valid_ = conhost.valid;
        conhost_volume_ = conhost.volume;
        conhost_id_ = conhost.id;
        conhost_size_ = conhost.size;
        conhost_written_ = conhost.written;
    }
    wchar_t minimum[32];
    swprintf_s(minimum, L"%u.%u.%u.%u", kWebViewMinimumVersion[0], kWebViewMinimumVersion[1], kWebViewMinimumVersion[2], kWebViewMinimumVersion[3]);
    std::osyncstream(std::cerr) << "ANDRODOS_WEBVIEW_RUNTIME status=" << (runtime_.ok ? "ok" : "unavailable")
              << " reason=" << (runtime_.ok ? "none" : utf8(runtime_.reason)) << " version=" << utf8(runtime_.version.empty() ? L"none" : runtime_.version)
              << " minimum=" << utf8(minimum) << " candidates=" << runtime_.candidates << " simulated=" << (runtime_.simulated ? 1 : 0)
              << " signer=\"" << utf8(runtime_.signer) << "\" folder=\"" << utf8(runtime_.folder) << "\"\n";
    port_ = CreateIoCompletionPort(INVALID_HANDLE_VALUE, nullptr, 0, 1);
    request_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    granted_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!port_ || !request_ || !granted_) throw std::runtime_error("WebView job events");
    JOBOBJECT_ASSOCIATE_COMPLETION_PORT association{};
    association.CompletionKey = job_;
    association.CompletionPort = port_;
    if (!SetInformationJobObject(job_, JobObjectAssociateCompletionPortInformation, &association, sizeof(association)))
        throw std::runtime_error("Associate the app job with its completion port");
    // The app may only signal the request and wait for the answer.
    if (!DuplicateHandle(GetCurrentProcess(), request_, GetCurrentProcess(), &child_request_, EVENT_MODIFY_STATE, TRUE, 0) ||
        !DuplicateHandle(GetCurrentProcess(), granted_, GetCurrentProcess(), &child_granted_, SYNCHRONIZE, TRUE, 0))
        throw std::runtime_error("WebView job request handles");
    thread_ = std::thread([this] { monitor(); });
}

WebViewJob::~WebViewJob() {
    finish();
    for (HANDLE h : {child_request_, child_granted_, request_, granted_, port_}) if (h) CloseHandle(h);
}

std::vector<std::wstring> WebViewJob::environment() const {
    std::vector<std::wstring> entries;
    entries.push_back(L"ANDRODOS_WEBVIEW_RUNTIME=" + (runtime_.ok ? L"ok|" + runtime_.version + L"|" + runtime_.folder
                                                                  : L"unavailable|" + runtime_.reason + L"|" + runtime_.version));
    entries.push_back(L"ANDRODOS_WEBVIEW_JOB=" + std::to_wstring(reinterpret_cast<uintptr_t>(child_request_)) + L"," +
                      std::to_wstring(reinterpret_cast<uintptr_t>(child_granted_)));
    // Tests only: the app starts a child that is not WebView2 once its job
    // admits WebView2 (the engine must end it). Exact value only.
    if (environment_value(L"ANDRODOS_WEBVIEW_TEST") == L"spawn-foreign") entries.push_back(L"ANDRODOS_WEBVIEW_TEST=spawn-foreign");
    return entries;
}

void WebViewJob::start(DWORD app_pid) {
    std::lock_guard<std::mutex> hold(lock_);
    app_pid_ = app_pid;
    // The child copies are the app's now.
    CloseHandle(child_request_); child_request_ = nullptr;
    CloseHandle(child_granted_); child_granted_ = nullptr;
}

void WebViewJob::widen() {
    {
        std::lock_guard<std::mutex> hold(lock_);
        requested_ = true;
        if (!runtime_.ok) {
            std::osyncstream(std::cerr) << "ANDRODOS_WEBVIEW_JOB request refused reason=" << utf8(runtime_.reason) << "\n";
            return;
        }
        if (widened_) { SetEvent(granted_); return; }
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = limits_;
    limits.BasicLimitInformation.ActiveProcessLimit = kWebViewProcessLimit;
    if (!SetInformationJobObject(job_, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) {
        std::osyncstream(std::cerr) << "ANDRODOS_WEBVIEW_JOB widen failed error=" << GetLastError() << "\n";
        return;
    }
    {
        std::lock_guard<std::mutex> hold(lock_);
        widened_ = true;
    }
    std::osyncstream(std::cerr) << "ANDRODOS_WEBVIEW_JOB widened limit=" << kWebViewProcessLimit << " image=\"" << utf8(runtime_.exe) << "\"\n";
    SetEvent(granted_);
}

void WebViewJob::admit(DWORD pid) {
    {
        std::lock_guard<std::mutex> hold(lock_);
        if (pid == app_pid_ || app_pid_ == 0) return;
    }
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        const DWORD error = GetLastError();
        if (error == ERROR_INVALID_PARAMETER) {
            // Already gone: nothing to end.
            std::lock_guard<std::mutex> hold(lock_);
            ++unverifiable_;
            return;
        }
        // A process the engine cannot even inspect: fail closed, the whole job ends.
        std::osyncstream(std::cerr) << "ANDRODOS_WEBVIEW_JOB ended-job pid=" << pid << " reason=uninspectable error=" << error << "\n";
        TerminateJobObject(job_, kWebViewRejectedExit);
        std::lock_guard<std::mutex> hold(lock_);
        killed_.emplace_back(pid, L"<uninspectable>");
        return;
    }
    std::wstring image(32768, L'\0');
    DWORD length = static_cast<DWORD>(image.size());
    image.resize(QueryFullProcessImageNameW(process, 0, image.data(), &length) ? length : 0);
    bool widened = false;
    { std::lock_guard<std::mutex> hold(lock_); widened = widened_; }
    const Identity id = image.empty() ? Identity{} : identity(image);
    const bool webview2 = widened && runtime_.ok && id.valid && id.volume == runtime_.volume &&
        std::equal(std::begin(id.id.Identifier), std::end(id.id.Identifier), std::begin(runtime_.file_id.Identifier)) &&
        id.size == runtime_.size && id.written == runtime_.written;
    // The app is a console program: Windows starts its console host
    // (System32\conhost.exe, a child of the app) in the job, with or without
    // WebView. Exactly one, that file, whose parent is the app.
    if (!webview2 && conhost_valid_ && id.valid && id.volume == conhost_volume_ &&
        std::equal(std::begin(id.id.Identifier), std::end(id.id.Identifier), std::begin(conhost_id_.Identifier)) &&
        id.size == conhost_size_ && id.written == conhost_written_) {
        const DWORD parent = parent_of(pid);
        std::lock_guard<std::mutex> hold(lock_);
        if (console_hosts_ == 0 && parent == app_pid_) {
            ++console_hosts_;
            CloseHandle(process);
            return;
        }
    }
    if (!webview2) {
        CloseHandle(process);
        HANDLE target = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
        if (!target) {
            // The process's creator may have denied access to it: as its
            // owner, the engine takes the access back first.
            HANDLE owner = OpenProcess(WRITE_DAC, FALSE, pid);
            if (owner) {
                SetSecurityInfo(owner, SE_KERNEL_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, nullptr, nullptr);
                CloseHandle(owner);
                target = OpenProcess(PROCESS_TERMINATE, FALSE, pid);
            }
        }
        const bool ended = target && TerminateProcess(target, kWebViewRejectedExit);
        if (target) CloseHandle(target);
        if (!ended) {
            std::osyncstream(std::cerr) << "ANDRODOS_WEBVIEW_JOB ended-job pid=" << pid << " reason=unterminable error=" << GetLastError() << "\n";
            TerminateJobObject(job_, kWebViewRejectedExit);
        }
        std::osyncstream(std::cerr) << "ANDRODOS_WEBVIEW_JOB killed pid=" << pid << " image=\"" << utf8(image) << "\" reason=not-webview2\n";
        std::lock_guard<std::mutex> hold(lock_);
        killed_.emplace_back(pid, image);
        return;
    }
    // Admitted: in the app's AppContainer, as every WebView2 process must be.
    bool contained = false;
    HANDLE token = nullptr;
    if (OpenProcessToken(process, TOKEN_QUERY, &token)) {
        DWORD needed = 0;
        GetTokenInformation(token, TokenAppContainerSid, nullptr, 0, &needed);
        std::vector<BYTE> data(needed ? needed : 1);
        if (needed && GetTokenInformation(token, TokenAppContainerSid, data.data(), needed, &needed)) {
            auto* info = reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION*>(data.data());
            LPWSTR text = nullptr;
            if (info->TokenAppContainer && ConvertSidToStringSidW(info->TokenAppContainer, &text)) {
                contained = app_sid_ == text;
                LocalFree(text);
            }
        }
        CloseHandle(token);
    }
    CloseHandle(process);
    std::lock_guard<std::mutex> hold(lock_);
    ++allowed_;
    if (contained) ++allowed_in_app_container_;
}

void WebViewJob::monitor() {
    while (!stop_.load()) {
        if (WaitForSingleObject(request_, 0) == WAIT_OBJECT_0) widen();
        DWORD code = 0;
        ULONG_PTR key = 0;
        LPOVERLAPPED overlapped = nullptr;
        if (!GetQueuedCompletionStatus(port_, &code, &key, &overlapped, 50)) continue;
        if (key != reinterpret_cast<ULONG_PTR>(job_)) continue;  // the stop packet
        const DWORD pid = static_cast<DWORD>(reinterpret_cast<ULONG_PTR>(overlapped));
        if (code == JOB_OBJECT_MSG_NEW_PROCESS) admit(pid);
        else if (code == JOB_OBJECT_MSG_ACTIVE_PROCESS_LIMIT) {
            std::lock_guard<std::mutex> hold(lock_);
            ++limit_reached_;
        }
    }
}

void WebViewJob::finish() {
    {
        std::lock_guard<std::mutex> hold(lock_);
        if (finished_) return;
        finished_ = true;
    }
    // What the app left in its job (WebView2 processes that outlived it) ends now.
    JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
    int left = 0;
    if (QueryInformationJobObject(job_, JobObjectBasicAccountingInformation, &accounting, sizeof(accounting), nullptr) &&
        accounting.ActiveProcesses > 0) {
        left = static_cast<int>(accounting.ActiveProcesses);
        TerminateJobObject(job_, 0);
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION now{};
    const DWORD limit = QueryInformationJobObject(job_, JobObjectExtendedLimitInformation, &now, sizeof(now), nullptr)
        ? now.BasicLimitInformation.ActiveProcessLimit : 0;
    {
        std::lock_guard<std::mutex> hold(lock_);
        ended_at_exit_ = left;
        limit_at_exit_ = limit;
    }
    stop_ = true;
    if (port_) PostQueuedCompletionStatus(port_, 0, 0, nullptr);
    if (thread_.joinable()) thread_.join();
}

std::string WebViewJob::report_json() const {
    std::lock_guard<std::mutex> hold(lock_);
    wchar_t minimum[32];
    swprintf_s(minimum, L"%u.%u.%u.%u", kWebViewMinimumVersion[0], kWebViewMinimumVersion[1], kWebViewMinimumVersion[2], kWebViewMinimumVersion[3]);
    std::ostringstream out;
    out << "{\"runtime_status\":" << json_string(runtime_.ok ? L"ok" : L"unavailable") << ",\"runtime_reason\":" << json_string(runtime_.reason)
        << ",\"runtime_version\":" << json_string(runtime_.version) << ",\"runtime_folder\":" << json_string(runtime_.folder)
        << ",\"runtime_signer\":" << json_string(runtime_.signer) << ",\"runtime_file_id\":" << json_string(hex_text(runtime_.file_id.Identifier, 16))
        << ",\"runtime_simulated_missing\":" << (runtime_.simulated ? "true" : "false") << ",\"minimum_version\":" << json_string(minimum)
        << ",\"requested\":" << (requested_ ? "true" : "false") << ",\"widened\":" << (widened_ ? "true" : "false")
        << ",\"job_process_limit\":" << limit_at_exit_ << ",\"allowed_processes\":" << allowed_
        << ",\"allowed_in_app_container\":" << allowed_in_app_container_ << ",\"unverifiable\":" << unverifiable_
        << ",\"console_hosts\":" << console_hosts_ << ",\"limit_reached\":" << limit_reached_ << ",\"ended_at_exit\":" << ended_at_exit_ << ",\"killed\":[";
    for (size_t i = 0; i < killed_.size(); ++i)
        out << (i ? "," : "") << "{\"pid\":" << killed_[i].first << ",\"image\":" << json_string(killed_[i].second) << "}";
    out << "]}";
    return out.str();
}

}  // namespace androdos
