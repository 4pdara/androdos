// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// An app that installs others, such as a store (art/framework/INSTALL-HOST.md),
// outside the AppContainer. The app sends one message, gets one (AppChannel):
//   begin           -> session <n> | failed
//   file <n> <name> -> handle <value> | failed   (to write one APK of the session)
//   read <n> <name> -> handle <value> | failed
//   commit <n>      -> closed | open | failed     (open: the app still has one of the files)
//   show <n>        -> shown | failed              (AndroDos asks its user)
//   abandon <n>     -> left
// and one event for a session that was shown: <n> installed <package> |
// <n> cancelled | <n> failed <why>.
//
// Nothing is installed here and nothing by the app's word: the files go to
// DATA_ROOT\APP_ID\installs\<n>, where the app reaches them only through the
// handles it gets, and AndroDos shows them on its own installation screen,
// where its user decides as for any file. The engine starts AndroDos with the
// command in DATA_ROOT\APP_ID\installer.txt, which AndroDos wrote and no app
// can: the line "androdos-launcher 1", the program, then its arguments, one in
// a line; the number of the session is added as the last. AndroDos answers in
// result.txt beside the files. Every byte of a message is untrusted.
#include "install.h"
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <syncstream>
#include <system_error>

namespace androdos {
namespace {
namespace fs = std::filesystem;

constexpr size_t kLongestMessage = 512, kLongestResult = 1024;
constexpr size_t kMostSessions = 20, kMostFiles = 200;
constexpr DWORD kLookMs = 500;

bool number(const std::string& text, unsigned& value) {
    if (text.empty() || text.size() > 6 || !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; })) return false;
    value = static_cast<unsigned>(std::stoul(text));
    return true;
}

std::wstring wide(const std::string& text) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(size > 0 ? size : 0), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

// The lines of the file AndroDos wrote; empty when it is not there or not that.
std::vector<std::wstring> launcher(const fs::path& home) {
    std::ifstream in(home / L"installer.txt", std::ios::binary);
    std::vector<std::wstring> lines;
    for (std::string line; lines.size() < 16 && std::getline(in, line);) lines.push_back(wide(line));
    if (lines.size() < 2 || lines[0] != L"androdos-launcher 1") return {};
    lines.erase(lines.begin());
    for (const auto& line : lines)
        if (line.empty() || line.find(L'"') != std::wstring::npos || line.back() == L'\\') return {};
    std::error_code error;
    return fs::path(lines[0]).is_absolute() && fs::is_regular_file(lines[0], error) ? lines : std::vector<std::wstring>();
}

HANDLE give(HANDLE app, const fs::path& path, bool write) {
    const HANDLE file = CreateFileW(path.c_str(), write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                    write ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return nullptr;
    HANDLE theirs = nullptr;
    // The app's copy; ours closes either way.
    if (!DuplicateHandle(GetCurrentProcess(), file, app, &theirs, 0, FALSE, DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE)) return nullptr;
    return theirs;
}

}  // namespace

InstallBroker::InstallBroker(fs::path home)
    : home_(std::move(home)), folder_(home_ / L"installs"), stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
      channel_(kLongestMessage, [this](const std::string& message) { return answer(message); }) {
    if (!stop_) throw std::runtime_error("Installation event: " + std::to_string(GetLastError()));
}

InstallBroker::~InstallBroker() {
    for (auto& [n, session] : sessions_)
        for (const HANDLE lock : session.locks) CloseHandle(lock);
    if (stop_) CloseHandle(stop_);
}

std::string InstallBroker::open(HANDLE process) {
    if (launcher(home_).empty()) return "failed";
    app_ = process;
    // Of earlier runs: what was answered or never shown goes. AndroDos may still show the rest, for a day.
    std::error_code error;
    for (fs::directory_iterator at(folder_, error), end; !error && at != end; at.increment(error)) {
        unsigned n = 0;
        const std::wstring name = at->path().filename().wstring();
        std::string plain;
        for (const wchar_t c : name) plain += c < 128 ? static_cast<char>(c) : '?';
        if (!number(plain, n)) continue;
        std::error_code ignored;
        const bool waits = fs::exists(at->path() / L"shown.txt", ignored) && !fs::exists(at->path() / L"result.txt", ignored) &&
            fs::last_write_time(at->path() / L"shown.txt", ignored) > fs::file_time_type::clock::now() - std::chrono::hours(24);
        if (!waits) fs::remove_all(at->path(), ignored);
        next_ = std::max(next_, n);
    }
    const std::string handles = channel_.open(process, true);
    if (handles != "failed") watcher_ = std::thread([this] { watch(); });
    return handles;
}

bool InstallBroker::finish() {
    if (!channel_.finish()) return false;
    SetEvent(stop_);
    if (watcher_.joinable()) watcher_.join();
    while (!sessions_.empty()) {
        const auto first = sessions_.begin();
        if (first->second.shown) {
            for (const HANDLE lock : first->second.locks) CloseHandle(lock);
            sessions_.erase(first);
        } else {
            forget(first);
        }
    }
    return true;
}

std::string InstallBroker::answer(const std::string& message) {
    const std::lock_guard<std::mutex> turn(lock_);
    if (message == "begin") return begin();
    const size_t space = message.find(' ');
    const std::string verb = message.substr(0, space), rest = space == std::string::npos ? std::string() : message.substr(space + 1);
    if (verb == "file" || verb == "read") return file(rest, verb == "file");
    unsigned n = 0;
    if (!number(rest, n)) return "failed";
    const auto session = sessions_.find(n);
    if (verb == "abandon") {
        if (session != sessions_.end() && !session->second.shown) forget(session);  // what the user sees they decide about
        return "left";
    }
    if (session == sessions_.end()) return "failed";
    return verb == "commit" ? commit(session->second) : verb == "show" ? show(n, session->second) : "failed";
}

std::string InstallBroker::begin() {
    if (sessions_.size() >= kMostSessions || next_ >= 999999) return "failed";
    const unsigned n = ++next_;
    Session session;
    session.folder = folder_ / std::to_wstring(n);
    std::error_code error;
    fs::create_directories(session.folder, error);
    if (error) return "failed";
    sessions_[n] = std::move(session);
    return "session " + std::to_string(n);
}

// The app's name of a file is only a key: the file has a name of ours.
std::string InstallBroker::file(const std::string& arguments, bool write) {
    const size_t space = arguments.find(' ');
    unsigned n = 0;
    if (space == std::string::npos || !number(arguments.substr(0, space), n)) return "failed";
    const auto session = sessions_.find(n);
    const std::string name = arguments.substr(space + 1);
    if (session == sessions_.end() || name.empty() || (write && !session->second.locks.empty())) return "failed";
    auto& files = session->second.files;
    auto known = files.find(name);
    if (known == files.end()) {
        if (!write || files.size() >= kMostFiles) return "failed";
        known = files.emplace(name, session->second.folder / (std::to_wstring(files.size() + 1) + L".apk")).first;
    }
    const HANDLE theirs = give(app_, known->second, write);
    return theirs ? "handle " + std::to_string(reinterpret_cast<uintptr_t>(theirs)) : "failed";
}

std::string InstallBroker::commit(Session& session) {
    if (!session.locks.empty()) return "closed";
    if (session.files.empty()) return "failed";
    std::vector<HANDLE> locks;
    for (const auto& [name, path] : session.files) {
        // While this handle is open nobody opens the file to write, and it does not open while somebody has it so.
        const HANDLE lock = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (lock != INVALID_HANDLE_VALUE) {
            locks.push_back(lock);
            continue;
        }
        const DWORD error = GetLastError();
        for (const HANDLE one : locks) CloseHandle(one);
        return error == ERROR_SHARING_VIOLATION ? "open" : "failed";
    }
    session.locks = std::move(locks);
    return "closed";
}

std::string InstallBroker::show(unsigned n, Session& session) {
    if (session.locks.empty()) return "failed";
    const auto lines = launcher(home_);
    if (lines.empty()) return "failed";
    { std::ofstream(session.folder / L"shown.txt", std::ios::binary) << "1\n"; }
    std::wstring command;
    for (const auto& line : lines) command += L"\"" + line + L"\" ";
    command += std::to_wstring(n);
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    // No handle of the engine's goes to it, and it stays when the app ends.
    BOOL created = CreateProcessW(lines[0].c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED | CREATE_BREAKAWAY_FROM_JOB, nullptr, nullptr, &startup, &info);
    if (!created) created = CreateProcessW(lines[0].c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_SUSPENDED, nullptr, nullptr, &startup, &info);
    std::osyncstream(std::cerr) << "ANDRODOS_INSTALL shown=" << (created ? 1 : 0) << " files=" << session.files.size() << " error=" << (created ? 0 : GetLastError()) << "\n";
    if (!created) return "failed";
    AllowSetForegroundWindow(info.dwProcessId);
    ResumeThread(info.hThread);
    CloseHandle(info.hThread);
    CloseHandle(info.hProcess);
    session.shown = true;
    return "shown";
}

void InstallBroker::forget(std::map<unsigned, Session>::iterator session) {
    for (const HANDLE lock : session->second.locks) CloseHandle(lock);
    std::error_code ignored;
    fs::remove_all(session->second.folder, ignored);
    sessions_.erase(session);
}

// AndroDos's answers, for as long as the app runs.
void InstallBroker::watch() {
    while (WaitForSingleObject(stop_, kLookMs) == WAIT_TIMEOUT) {
        std::vector<std::string> events;
        {
            const std::lock_guard<std::mutex> turn(lock_);
            for (auto at = sessions_.begin(); at != sessions_.end();) {
                const auto session = at++;
                if (!session->second.shown) continue;
                std::string line;
                {
                    std::ifstream in(session->second.folder / L"result.txt", std::ios::binary);
                    if (!in || !std::getline(in, line)) continue;
                }
                if (line.size() > kLongestResult) line.resize(kLongestResult);
                std::osyncstream(std::cerr) << "ANDRODOS_INSTALL answer=" << line.substr(0, line.find(' ')) << "\n";
                events.push_back(std::to_string(session->first) + " " + line);
                forget(session);
            }
        }
        for (const auto& event : events) channel_.event(event);
    }
}

}  // namespace androdos
