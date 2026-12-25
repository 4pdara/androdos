// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
//
// The shared copy of the runtime (engine/SHARED-RUNTIME.md): what every run
// used to copy, hash and give an ACL for itself, made once per content and
// used by all apps of a data folder.
//
//   DATA_ROOT\.runtime\                    the user and the system only
//     <key>-<random>\                      one copy; the user and the system only
//       in-use                             open while a run uses the copy
//       copy.txt                           what is in it, renamed into place last
//       runtime\...                        read and execute for the capability
//
// A copy counts only once copy.txt is there. Every run checks all of it: the
// names, the sizes, the SHA-256 and the ACL of every file, through handles it
// keeps open without write or delete sharing until the app has ended.
#include "shared_runtime.h"
#include <aclapi.h>
#include <bcrypt.h>
#include <sddl.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cwctype>
#include <fstream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace fs = std::filesystem;
namespace androdos {
namespace {

constexpr DWORD kReadExecute = 0x1200a9;
constexpr wchar_t kFolder[] = L".runtime", kUse[] = L"in-use", kRecord[] = L"copy.txt", kFiles[] = L"runtime";
constexpr char kRecordHead[] = "androdos-runtime-copy 1";
constexpr size_t kMostEntries = 20000;

[[noreturn]] void fail(const std::string& what, DWORD error) { throw std::runtime_error(what + ": Windows error " + std::to_string(error)); }

class Sha256 {
public:
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) throw std::runtime_error("cannot initialize SHA-256");
        if (BCryptCreateHash(algorithm_, &hash_, nullptr, 0, nullptr, 0, 0) != 0) {
            BCryptCloseAlgorithmProvider(algorithm_, 0);
            throw std::runtime_error("cannot create SHA-256");
        }
    }
    ~Sha256() { BCryptDestroyHash(hash_); BCryptCloseAlgorithmProvider(algorithm_, 0); }
    Sha256(const Sha256&) = delete;
    Sha256& operator=(const Sha256&) = delete;
    void add(const void* data, size_t size) {
        if (BCryptHashData(hash_, static_cast<PUCHAR>(const_cast<void*>(data)), static_cast<ULONG>(size), 0) != 0) throw std::runtime_error("cannot hash");
    }
    std::array<UCHAR, 32> digest() {
        std::array<UCHAR, 32> value{};
        if (BCryptFinishHash(hash_, value.data(), static_cast<ULONG>(value.size()), 0) != 0) throw std::runtime_error("cannot finish SHA-256");
        return value;
    }
    std::string hex() {
        std::string text;
        for (const auto byte : digest()) { text += "0123456789abcdef"[byte >> 4]; text += "0123456789abcdef"[byte & 15]; }
        return text;
    }

private:
    BCRYPT_ALG_HANDLE algorithm_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
};

std::wstring random_name() {
    std::array<UCHAR, 4> bytes{};
    if (BCryptGenRandom(nullptr, bytes.data(), static_cast<ULONG>(bytes.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) throw std::runtime_error("System random generator failed");
    std::wstring text;
    for (const auto byte : bytes) { text += L"0123456789abcdef"[byte >> 4]; text += L"0123456789abcdef"[byte & 15]; }
    return text;
}

struct Entry { std::wstring name; bool directory = false, link = false; uint64_t bytes = 0, written = 0; };
std::vector<Entry> list(const fs::path& folder) {
    std::vector<Entry> entries;
    WIN32_FIND_DATAW found{};
    HANDLE search = FindFirstFileExW((folder / L"*").c_str(), FindExInfoBasic, &found, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (search == INVALID_HANDLE_VALUE) fail("cannot list a folder", GetLastError());
    for (;;) {
        const std::wstring name = found.cFileName;
        if (name != L"." && name != L"..") entries.push_back({name, (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0,
            (static_cast<uint64_t>(found.nFileSizeHigh) << 32) | found.nFileSizeLow,
            (static_cast<uint64_t>(found.ftLastWriteTime.dwHighDateTime) << 32) | found.ftLastWriteTime.dwLowDateTime});
        if (!FindNextFileW(search, &found)) break;
    }
    const DWORD error = GetLastError();
    FindClose(search);
    if (error != ERROR_NO_MORE_FILES) fail("cannot list a folder", error);
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    return entries;
}
// Everything below `folder` as "a/b" names; a link is refused.
void walk(const fs::path& folder, const std::string& prefix, std::vector<std::string>& directories, std::vector<std::pair<std::string, uint64_t>>& files) {
    for (const auto& entry : list(folder)) {
        if (entry.link) throw std::runtime_error("a link in the copy");
        if (files.size() + directories.size() >= kMostEntries) throw std::runtime_error("too many files in the copy");
        const auto name = prefix + narrow(entry.name);
        if (entry.directory) { directories.push_back(name); walk(folder / entry.name, name + "/", directories, files); }
        else files.emplace_back(name, entry.bytes);
    }
}

// Only the user and the system may change it, and the capability (when
// `readers`) reads and executes: exactly what set_acl gave it.
void check_acl(HANDLE handle, const std::wstring& user, bool readers) {
    PACL dacl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    const DWORD got = GetSecurityInfo(handle, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, nullptr, nullptr, &dacl, nullptr, &descriptor);
    if (got != ERROR_SUCCESS) fail("cannot read an ACL", got);
    struct Free { PSECURITY_DESCRIPTOR value; ~Free() { LocalFree(value); } } free_descriptor{descriptor};
    bool capability = false, good = dacl != nullptr;
    for (DWORD i = 0; good && i < dacl->AceCount; ++i) {
        void* raw = nullptr;
        if (!GetAce(dacl, i, &raw)) { good = false; break; }
        const auto* ace = static_cast<const ACCESS_ALLOWED_ACE*>(raw);
        LPWSTR text = nullptr;
        if (ace->Header.AceType != ACCESS_ALLOWED_ACE_TYPE || !ConvertSidToStringSidW(const_cast<DWORD*>(&ace->SidStart), &text)) { good = false; break; }
        const std::wstring sid(text);
        LocalFree(text);
        if (sid == L"S-1-5-18" || sid == user) continue;
        good = readers && sid == runtime_capability_sid() && ace->Mask == kReadExecute;
        capability |= good;
    }
    if (!good || capability != readers) throw std::runtime_error("another ACL");
}

// The copy used last stays (clean). The exact time: by the usual clock, which moves every 16 ms, a copy
// made right after another was refused could look no newer than that one.
void used_now(HANDLE in_use) {
    FILETIME now{};
    GetSystemTimePreciseAsFileTime(&now);
    SetFileTime(in_use, nullptr, nullptr, &now);
}

// A file of the copy: no other program may write, delete or rename it while it is open.
Handle hold_file(const fs::path& path) {
    for (int attempt = 0;; ++attempt) {
        Handle file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
        if (file) return file;
        const DWORD error = GetLastError();
        // A virus scanner may still be at a file written a moment ago.
        if (error != ERROR_SHARING_VIOLATION || attempt == 40) fail("cannot open " + narrow(path.filename().wstring()), error);
        Sleep(50);
    }
}
uint64_t checked_size(HANDLE file) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info) || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) != 0 ||
        info.nNumberOfLinks != 1)
        throw std::runtime_error("not a plain file");
    return (static_cast<uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
}
std::string hash_file(HANDLE file) {
    Sha256 hash;
    std::vector<char> buffer(1u << 20);
    for (;;) {
        DWORD read = 0;
        if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr)) fail("cannot read", GetLastError());
        if (read == 0) return hash.hex();
        hash.add(buffer.data(), read);
    }
}

// The copies are looked for, made and removed one at a time. As the app's run
// lock (AppRun in sandbox.cpp), no app can hold it: an AppContainer has a
// namespace of its own.
class CopyLock {
public:
    CopyLock(const fs::path& folder, DWORD wait) {
        std::wstring key = folder.wstring();
        for (auto& c : key) c = static_cast<wchar_t>(std::towlower(c));
        uint64_t hash = 14695981039346656037ull;
        for (const wchar_t c : key) hash = (hash ^ static_cast<uint64_t>(c)) * 1099511628211ull;
        mutex_ = Handle(CreateMutexW(nullptr, FALSE, (L"Local\\AndroDos.RuntimeCopy." + std::to_wstring(hash)).c_str()));
        if (!mutex_) fail("cannot lock the runtime copies", GetLastError());
        const DWORD result = WaitForSingleObject(mutex_.get(), wait);
        held_ = result == WAIT_OBJECT_0 || result == WAIT_ABANDONED;
    }
    ~CopyLock() { if (held_) ReleaseMutex(mutex_.get()); }
    CopyLock(const CopyLock&) = delete;
    CopyLock& operator=(const CopyLock&) = delete;
    bool held() const { return held_; }

private:
    Handle mutex_;
    bool held_ = false;
};

void remove_folder(const fs::path& folder, int attempts) {
    std::error_code error;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        fs::remove_all(folder, error);
        if (!error) return;
        Sleep(50);
    }
}

}  // namespace

static void apply_acl(const fs::path& path, const std::wstring& sddl, bool writable) {
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) fail("Build file ACL", GetLastError());
    PACL dacl = nullptr, sacl = nullptr; BOOL present = FALSE, defaulted = FALSE;
    const BOOL d = GetSecurityDescriptorDacl(descriptor, &present, &dacl, &defaulted);
    const BOOL s = GetSecurityDescriptorSacl(descriptor, &present, &sacl, &defaulted);
    const auto result = d && s ? SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION | (writable ? LABEL_SECURITY_INFORMATION : 0),
        nullptr, nullptr, dacl, writable ? sacl : nullptr) : ERROR_INVALID_SECURITY_DESCR;
    LocalFree(descriptor);
    if (result != ERROR_SUCCESS) throw std::runtime_error("Set file ACL failed: " + std::to_string(result));
}

void set_acl(const fs::path& path, const std::wstring& user, const std::vector<std::wstring>& apps, bool writable, bool directory) {
    const std::wstring inheritance = directory ? L"OICI" : L"";
    std::wstring sddl = L"D:P(A;" + inheritance + L";FA;;;SY)(A;" + inheritance + L";FA;;;" + user + L")";
    for (const auto& sid : apps)
        sddl += L"(A;" + (writable ? inheritance : L"") + L";" + (writable ? L"FA" : L"0x1200a9") + L";;;" + sid + L")";
    if (writable) sddl += L"S:(ML;" + inheritance + L";NW;;;LW)";
    apply_acl(path, sddl, writable);
}

void set_published_acl(const fs::path& folder, const std::wstring& user, const std::wstring& writer) {
    apply_acl(folder, L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;" + user + L")(A;OICI;FA;;;" + writer + L")(A;OICI;0x1200a9;;;" + runtime_capability_sid() +
        L")S:(ML;OICI;NW;;;LW)", true);
}

// As Windows makes a capability's SID of its name (DeriveCapabilitySidsFromName):
// S-1-15-3-1024 and the SHA-256 of the upper-case name in UTF-16, as eight numbers.
const std::wstring& runtime_capability_sid() {
    static const std::wstring sid = [] {
        const std::wstring name = L"ANDRODOSRUNTIMEREAD";
        Sha256 hash;
        hash.add(name.data(), name.size() * sizeof(wchar_t));
        const auto digest = hash.digest();
        std::wstring text = L"S-1-15-3-1024";
        for (size_t i = 0; i < digest.size(); i += 4)
            text += L"-" + std::to_wstring(static_cast<uint32_t>(digest[i]) | static_cast<uint32_t>(digest[i + 1]) << 8 |
                static_cast<uint32_t>(digest[i + 2]) << 16 | static_cast<uint32_t>(digest[i + 3]) << 24);
        return text;
    }();
    return sid;
}

void run_parallel(size_t count, const std::function<void(size_t)>& work) {
    std::atomic<size_t> next{0};
    std::mutex lock;
    std::exception_ptr error;
    const auto worker = [&] {
        for (size_t i; (i = next.fetch_add(1)) < count;) {
            try { work(i); }
            catch (...) {
                std::lock_guard<std::mutex> hold(lock);
                if (!error) error = std::current_exception();
                next = count;
            }
        }
    };
    std::vector<std::thread> threads;
    const size_t wanted = std::min<size_t>({count, 8, std::max(1u, std::thread::hardware_concurrency())});
    // Where no more threads are to be had, those there are do all of it.
    try { while (threads.size() + 1 < wanted) threads.emplace_back(worker); } catch (const std::system_error&) {}
    worker();
    for (auto& thread : threads) thread.join();
    if (error) std::rethrow_exception(error);
}

std::string sha256_text(const std::string& bytes) {
    Sha256 hash;
    hash.add(bytes.data(), bytes.size());
    return hash.hex();
}

void describe_folder(const fs::path& folder, std::string& text) {
    std::vector<std::pair<fs::path, std::string>> folders{{folder, ""}};
    size_t entries = 0;
    while (!folders.empty()) {
        const auto [at, prefix] = folders.back();
        folders.pop_back();
        for (const auto& entry : list(at)) {
            if (++entries > kMostEntries) throw std::runtime_error("too many files");
            const auto name = prefix + narrow(entry.name);
            text += (entry.directory ? "dir " : "file ") + std::to_string(entry.link) + " ";
            if (!entry.directory) text += std::to_string(entry.bytes) + " " + std::to_string(entry.written) + " ";
            text += name + "\n";
            if (entry.directory && !entry.link) folders.emplace_back(at / entry.name, name + "/");
        }
    }
}

std::string plain_reason(const std::exception& error) {
    // A file system error's text has the paths.
    if (const auto* files = dynamic_cast<const fs::filesystem_error*>(&error)) return "file system error " + std::to_string(files->code().value());
    std::string text = error.what();
    for (auto& c : text) if (c == '"' || c == '\n' || c == '\r') c = ' ';
    return text;
}

SharedRuntime::SharedRuntime(const RuntimeCopyPlan& plan) {
    if (plan.key.size() != 64) throw std::runtime_error("no key for the runtime copy");
    try {
        if (find(plan)) return;
        // One run makes the copy; another that starts meanwhile waits for it.
        const CopyLock lock(plan.data_root / kFolder, 120000);
        if (!lock.held()) throw std::runtime_error("another run is still making the copy");
        if (find(plan)) return;
        make(plan);
    } catch (...) { release(); throw; }
}
SharedRuntime::~SharedRuntime() { release(); }

void SharedRuntime::release() {
    files_.clear();
    directories_.clear();
    in_use_.reset();
    lines_.clear();
    bytes_ = 0;
}

bool SharedRuntime::find(const RuntimeCopyPlan& plan) {
    const auto root = plan.data_root / kFolder;
    if (GetFileAttributesW(root.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    const auto prefix = widen(plan.key.substr(0, 16)) + L"-";
    for (const auto& entry : list(root)) {
        if (!entry.directory || entry.link || entry.name.compare(0, prefix.size(), prefix) != 0) continue;
        if (GetFileAttributesW((root / entry.name / kRecord).c_str()) == INVALID_FILE_ATTRIBUTES) continue;  // being made, or left half made
        try { use(root / entry.name, plan); return true; }
        catch (const std::exception& error) { refused_ = plain_reason(error); release(); }
    }
    return false;
}

void SharedRuntime::use(const fs::path& copy, const RuntimeCopyPlan& plan) {
    // Who removes copies needs this file for itself, before anything goes.
    in_use_ = Handle(CreateFileW((copy / kUse).c_str(), GENERIC_READ | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr));
    if (!in_use_) fail("cannot use the copy", GetLastError());
    std::string text;
    {
        const auto record = hold_file(copy / kRecord);
        const auto size = checked_size(record.get());
        if (size > 4u << 20) throw std::runtime_error("not the record of a copy");
        text.resize(static_cast<size_t>(size));
        DWORD read = 0;
        if (!ReadFile(record.get(), text.data(), static_cast<DWORD>(text.size()), &read, nullptr) || read != text.size()) fail("cannot read the record", GetLastError());
        check_acl(record.get(), plan.user, false);
    }
    const auto end = text.rfind("end ");
    if (end == std::string::npos || text.substr(end) != "end " + sha256_text(text.substr(0, end)) + "\n") throw std::runtime_error("a damaged record");
    std::map<std::string, Row> rows;
    std::set<std::string> folders;
    std::istringstream input(text.substr(0, end));
    std::string line;
    if (!std::getline(input, line) || line != kRecordHead || !std::getline(input, line) || line != "key " + plan.key) throw std::runtime_error("another copy");
    while (std::getline(input, line)) {
        if (line.compare(0, 4, "say ") == 0) lines_.push_back(line.substr(4));
        else if (line.compare(0, 4, "dir ") == 0) folders.insert(line.substr(4));
        else if (line.compare(0, 5, "file ") == 0) {
            std::istringstream words(line.substr(5));
            Row row;
            words >> row.sha256 >> row.bytes;
            std::getline(words.ignore(1), row.path);
            if (!words && row.path.empty()) throw std::runtime_error("a damaged record");
            rows[row.path] = row;
        } else throw std::runtime_error("a damaged record");
    }
    folder_ = copy / kFiles;
    {
        // The names first: what was added is told as that, not by the ACL it happens to have.
        std::vector<std::string> named;
        std::vector<std::pair<std::string, uint64_t>> files;
        walk(folder_, "", named, files);
        if (std::set<std::string>(named.begin(), named.end()) != folders) throw std::runtime_error("other folders in the copy");
        if (files.size() != rows.size() || std::any_of(files.begin(), files.end(), [&](const auto& file) { return !rows.count(file.first); }))
            throw std::runtime_error("a file is missing or was added");
    }
    // Then all of it again, held open.
    std::vector<std::string> directories;
    const auto found = hold(plan.user, directories);
    if (std::set<std::string>(directories.begin(), directories.end()) != folders) throw std::runtime_error("other folders in the copy");
    if (found.size() != rows.size()) throw std::runtime_error("a file is missing or was added");
    for (const auto& file : found) {
        const auto row = rows.find(file.path);
        if (row == rows.end() || row->second.bytes != file.bytes || row->second.sha256 != file.sha256)
            throw std::runtime_error("changed file " + file.path.substr(file.path.rfind('/') + 1));
    }
    used_now(in_use_.get());
}

std::vector<SharedRuntime::Row> SharedRuntime::hold(const std::wstring& user, std::vector<std::string>& directories) {
    std::vector<std::pair<std::string, uint64_t>> names;
    walk(folder_, "", directories, names);
    std::vector<std::string> folders{""};  // the copy itself, and all in it
    folders.insert(folders.end(), directories.begin(), directories.end());
    for (const auto& name : folders) {
        Handle directory(CreateFileW((folder_ / fs::path(widen(name))).c_str(), FILE_LIST_DIRECTORY | READ_CONTROL, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
            OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        if (!directory) fail("cannot open a folder of the copy", GetLastError());
        check_acl(directory.get(), user, true);
        directories_.push_back(std::move(directory));
    }
    std::vector<Row> rows(names.size());
    files_.resize(names.size());
    // The largest first, so that no thread is left alone with one at the end.
    std::sort(names.begin(), names.end(), [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
    run_parallel(names.size(), [&](size_t i) {
        auto file = hold_file(folder_ / fs::path(widen(names[i].first)));
        rows[i].path = names[i].first;
        rows[i].bytes = checked_size(file.get());
        check_acl(file.get(), user, true);
        rows[i].sha256 = hash_file(file.get());
        files_[i] = std::move(file);
    });
    for (const auto& row : rows) bytes_ += row.bytes;
    return rows;
}

void SharedRuntime::make(const RuntimeCopyPlan& plan) {
    const auto root = plan.data_root / kFolder;
    fs::create_directories(root);
    set_acl(root, plan.user, {}, false, true);
    const auto copy = root / (widen(plan.key.substr(0, 16)) + L"-" + random_name());
    if (!CreateDirectoryW(copy.c_str(), nullptr)) fail("cannot make the copy", GetLastError());
    try {
        set_acl(copy, plan.user, {}, false, true);
        in_use_ = Handle(CreateFileW((copy / kUse).c_str(), GENERIC_READ | FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ, nullptr, CREATE_NEW, 0, nullptr));
        if (!in_use_) fail("cannot make the copy", GetLastError());
        folder_ = copy / kFiles;
        fs::create_directory(folder_);
        lines_ = plan.make(folder_);
        std::vector<std::string> directories;
        auto rows = hold(plan.user, directories);
        std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
        std::string text = std::string(kRecordHead) + "\nkey " + plan.key + "\n";
        for (const auto& line : lines_) text += "say " + line + "\n";
        for (const auto& name : directories) text += "dir " + name + "\n";
        for (const auto& row : rows) {
            const auto pinned = plan.pinned ? plan.pinned(row.path) : std::string();
            if (!pinned.empty() && pinned != row.sha256) throw std::runtime_error("not the pinned file: " + row.path.substr(row.path.rfind('/') + 1));
            text += "file " + row.sha256 + " " + std::to_string(row.bytes) + " " + row.path + "\n";
        }
        text += "end " + sha256_text(text) + "\n";
        // The copy counts from this rename on.
        const auto temporary = copy / L"copy.tmp", record = copy / kRecord;
        {
            Handle file(CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
            DWORD written = 0;
            if (!file || !WriteFile(file.get(), text.data(), static_cast<DWORD>(text.size()), &written, nullptr) || written != text.size() ||
                !FlushFileBuffers(file.get()))
                fail("cannot write the record", GetLastError());
        }
        set_acl(temporary, plan.user, {}, false, false);
        for (int attempt = 0; !MoveFileExW(temporary.c_str(), record.c_str(), MOVEFILE_WRITE_THROUGH); ++attempt) {
            if (attempt == 40) fail("cannot finish the copy", GetLastError());
            Sleep(50);  // a virus scanner reads it
        }
        used_now(in_use_.get());
        made_ = true;
    } catch (...) {
        release();
        remove_folder(copy, 3);
        throw;
    }
}

void SharedRuntime::clean(const fs::path& data_root) {
    const auto root = data_root / kFolder;
    if (GetFileAttributesW(root.c_str()) == INVALID_FILE_ATTRIBUTES) return;
    try {
        const CopyLock lock(root, 0);
        if (!lock.held()) return;
        std::wstring newest;
        uint64_t used = 0;
        const auto entries = list(root);
        for (const auto& entry : entries) {
            WIN32_FILE_ATTRIBUTE_DATA use{};
            if (!entry.directory || GetFileAttributesW((root / entry.name / kRecord).c_str()) == INVALID_FILE_ATTRIBUTES ||
                !GetFileAttributesExW((root / entry.name / kUse).c_str(), GetFileExInfoStandard, &use)) continue;
            const auto at = (static_cast<uint64_t>(use.ftLastWriteTime.dwHighDateTime) << 32) | use.ftLastWriteTime.dwLowDateTime;
            if (at >= used) { used = at; newest = entry.name; }
        }
        for (const auto& entry : entries) {
            if (entry.name == newest) continue;
            const auto copy = root / entry.name;
            // For this alone: a run that uses the copy has it open, and none can begin to.
            Handle use(CreateFileW((copy / kUse).c_str(), GENERIC_READ | DELETE, FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr));
            if (!use && GetLastError() != ERROR_FILE_NOT_FOUND && GetLastError() != ERROR_PATH_NOT_FOUND) continue;
            if (use && !DeleteFileW((copy / kRecord).c_str()) && GetLastError() != ERROR_FILE_NOT_FOUND) continue;
            remove_folder(copy / kFiles, 1);
            use.reset();
            remove_folder(copy, 1);
        }
    } catch (const std::exception&) {}  // the next run tries again
}

}  // namespace androdos
