// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "system_host.h"
#include <algorithm>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace androdos {
namespace {

constexpr size_t kLongestLine = 512;
constexpr DWORD kLineWait = 15000;

void close_handle(HANDLE& handle) {
    if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    handle = nullptr;
}

// One write or read of an overlapped pipe, within `wait`.
bool transfer(HANDLE pipe, bool write, void* data, DWORD size, DWORD& done, DWORD wait) {
    OVERLAPPED state{};
    state.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!state.hEvent) return false;
    done = 0;
    BOOL ok = write ? WriteFile(pipe, data, size, nullptr, &state) : ReadFile(pipe, data, size, nullptr, &state);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(state.hEvent, wait) != WAIT_OBJECT_0) CancelIoEx(pipe, &state);
        ok = TRUE;
    }
    if (ok) ok = GetOverlappedResult(pipe, &state, &done, TRUE);
    CloseHandle(state.hEvent);
    return ok != FALSE && done > 0;
}

bool send_line(HANDLE pipe, std::string line) {
    line += '\n';
    DWORD done = 0;
    return transfer(pipe, true, line.data(), static_cast<DWORD>(line.size()), done, kLineWait) && done == line.size();
}

bool read_line(HANDLE pipe, std::string& line, DWORD wait) {
    line.clear();
    for (;;) {
        char c = 0;
        DWORD done = 0;
        if (!transfer(pipe, false, &c, 1, done, wait)) return false;
        if (c == '\n') return true;
        if (line.size() >= kLongestLine) return false;
        line += c;
    }
}

std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> result;
    for (size_t at = 0; at <= line.size();) {
        const auto space = line.find(' ', at);
        result.push_back(line.substr(at, space == std::string::npos ? std::string::npos : space - at));
        if (space == std::string::npos) break;
        at = space + 1;
    }
    return result;
}

bool number(const std::string& text, uint64_t maximum, uint64_t& value) {
    if (text.empty() || text.size() > 19 || !std::all_of(text.begin(), text.end(), [](char c) { return c >= '0' && c <= '9'; })) return false;
    value = std::stoull(text);
    return value <= maximum;
}

std::vector<BYTE> user_of(HANDLE process) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return {};
    DWORD size = 0, container = 0;
    std::vector<BYTE> user;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    user.resize(size);
    if (size == 0 || !GetTokenInformation(token, TokenUser, user.data(), size, &size)) user.clear();
    // An app's process has the same user: it is not one of the engine's.
    if (GetTokenInformation(token, TokenIsAppContainer, &container, sizeof(container), &size) && container != 0) user.clear();
    CloseHandle(token);
    return user;
}

// The hub's process is this Windows user's (no other can then answer in its place).
bool same_user(HANDLE process) {
    auto theirs = user_of(process), ours = user_of(GetCurrentProcess());
    return !theirs.empty() && !ours.empty() &&
        EqualSid(reinterpret_cast<TOKEN_USER*>(theirs.data())->User.Sid, reinterpret_cast<TOKEN_USER*>(ours.data())->User.Sid) != FALSE;
}

bool read_all(HANDLE pipe, char* data, size_t size) {
    while (size) {
        DWORD done = 0;
        if (!ReadFile(pipe, data, static_cast<DWORD>(std::min<size_t>(size, 1u << 20)), &done, nullptr) || done == 0) return false;
        data += done; size -= done;
    }
    return true;
}

bool write_all(HANDLE pipe, const char* data, size_t size) {
    while (size) {
        DWORD done = 0;
        if (!WriteFile(pipe, data, static_cast<DWORD>(std::min<size_t>(size, 1u << 16)), &done, nullptr) || done == 0) return false;
        data += done; size -= done;
    }
    return true;
}

}  // namespace

// The controller's side.

HubLink::HubLink(const std::wstring& name, const std::string& version, const std::string& hello, const std::function<void()>& start_hub,
                 DWORD wait_ms) {
    const auto until = GetTickCount64() + wait_ms;
    bool asked = false;
    std::string why = "no hub answers";
    for (;;) {
        HANDLE pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
            FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
        if (pipe != INVALID_HANDLE_VALUE) {
            pipe_ = pipe;
            ULONG server = 0;
            HANDLE process = GetNamedPipeServerProcessId(pipe, &server) ? OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, server) : nullptr;
            const bool ours = process && same_user(process);
            close_handle(process);
            if (!ours) { close_handle(pipe_); throw std::runtime_error("the hub's pipe is not this user's"); }
            std::string line;
            if (send_line(pipe, "hello " + version + " " + hello) && read_line(pipe, line, wait_ms)) {
                const auto parts = words(line);
                uint64_t values[4]{};
                bool good = parts.size() == 5 && parts[0] == "ok";
                for (size_t i = 0; good && i < 4; ++i) good = number(parts[i + 1], i < 2 ? INTPTR_MAX : 0x7fffffff, values[i]);
                if (good) {
                    from_hub_ = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(values[0]));
                    to_hub_ = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(values[1]));
                    user_ = static_cast<uint32_t>(values[2]); uid_ = static_cast<uint32_t>(values[3]);
                    return;
                }
                why = line;
                // A hub with other system apps ends once no app uses it.
                if (line != "error version") { close_handle(pipe_); throw std::runtime_error("the hub refused: " + line); }
            }
            close_handle(pipe_);
        } else if (GetLastError() == ERROR_FILE_NOT_FOUND && !asked && start_hub) {
            asked = true;
            start_hub();
        }
        if (GetTickCount64() >= until) throw std::runtime_error(why);
        Sleep(50);
        if (why == "error version") asked = false;  // that hub ends: another starts
    }
}

HubLink::~HubLink() { close_handle(from_hub_); close_handle(to_hub_); close_handle(pipe_); }

std::vector<std::wstring> HubLink::environment() const {
    return {L"ANDRODOS_BINDER=" + std::to_wstring(reinterpret_cast<uintptr_t>(from_hub_)) + L" " +
                std::to_wstring(reinterpret_cast<uintptr_t>(to_hub_)) + L" " + std::to_wstring(user_),
            L"ANDRODOS_UID=" + std::to_wstring(uid_)};
}

void HubLink::started(DWORD pid) {
    send_line(pipe_, "pid " + std::to_string(pid));
    close_handle(from_hub_);
    close_handle(to_hub_);
}

// The hub's side.

SystemHost::SystemHost(Host host) : host_(std::move(host)), hub_([this] {
    std::vector<std::pair<std::string, uint32_t>> users;
    for (const auto& user : host_.users) users.emplace_back(user.name, user.uid);
    return users;
}()) {}

bool SystemHost::run(const std::wstring& name, SECURITY_ATTRIBUTES* security) {
    auto instance = [&](DWORD first) {
        return CreateNamedPipeW(name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | first,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, PIPE_UNLIMITED_INSTANCES, 4096, 4096, 0, security);
    };
    HANDLE pipe = instance(FILE_FLAG_FIRST_PIPE_INSTANCE);
    if (pipe == INVALID_HANDLE_VALUE) return false;
    {
        std::lock_guard<std::mutex> turn(turn_);
        for (const auto& p : host_.packages) deliver(hub_.package(p.uid, p.id, p.folder));
        for (size_t i = 0; i < host_.users.size(); ++i)
            if (host_.users[i].persistent) deliver(hub_.start(static_cast<uint32_t>(i + 1), GetTickCount64()));
    }
    std::cerr << "ANDRODOS_HUB started users=" << host_.users.size() << " apps=" << host_.packages.size() << std::endl;
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    uint64_t used = GetTickCount64();
    while (!stopping_) {
        OVERLAPPED state{};
        state.hEvent = event;
        ResetEvent(event);
        bool there = ConnectNamedPipe(pipe, &state) != FALSE || GetLastError() == ERROR_PIPE_CONNECTED;
        const bool pending = !there && GetLastError() == ERROR_IO_PENDING;
        while (pending && !there && !stopping_) {
            there = WaitForSingleObject(event, 500) == WAIT_OBJECT_0;
            size_t apps;
            { std::lock_guard<std::mutex> turn(turn_); apps = hub_.apps(); }
            if (apps || joining_ || there) used = GetTickCount64();
            else if (host_.stop && WaitForSingleObject(host_.stop, 0) == WAIT_OBJECT_0) stopping_ = true;
            else if (!host_.stays && GetTickCount64() - used >= host_.idle_ms) stopping_ = true;
        }
        DWORD ignored = 0;
        if (pending && !there) { CancelIoEx(pipe, &state); GetOverlappedResult(pipe, &state, &ignored, TRUE); break; }
        if (pending && !GetOverlappedResult(pipe, &state, &ignored, FALSE)) there = false;
        HANDLE next = instance(0);
        if (there) {
            ++joining_;
            std::thread([this, pipe] { serve(pipe); }).detach();
        } else CloseHandle(pipe);
        if (next == INVALID_HANDLE_VALUE) { std::cerr << "ANDRODOS_HUB pipe error=" << GetLastError() << std::endl; stopping_ = true; pipe = nullptr; break; }
        pipe = next;
    }
    close_handle(pipe);  // no app finds this hub any more
    // The system processes see the end of their pipe and end by themselves; the caller's job ends the rest.
    std::vector<HANDLE> controllers;
    {
        std::lock_guard<std::mutex> turn(turn_);
        for (auto& entry : connections_) close(*entry.second);
        for (auto& entry : started_) if (entry.second.controller) controllers.push_back(entry.second.controller);
    }
    const auto until = GetTickCount64() + 15000;
    size_t left = 0;
    for (HANDLE controller : controllers) {
        const auto now = GetTickCount64();
        if (WaitForSingleObject(controller, now < until ? static_cast<DWORD>(until - now) : 0) != WAIT_OBJECT_0) ++left;
    }
    CloseHandle(event);
    std::cerr << "ANDRODOS_HUB ended processes_left=" << left << std::endl;
    return true;
}

void SystemHost::serve(HANDLE pipe) {
    auto connection = std::make_shared<Connection>();
    uint32_t user = 0, uid = 0;
    std::string line, refused;
    Package installed;
    ULONG client = 0;
    bool ok = read_line(pipe, line, kLineWait) && GetNamedPipeClientProcessId(pipe, &client);
    const auto parts = words(line);
    if (ok && (parts.size() != 4 || parts[0] != "hello")) { ok = false; refused = "error hello"; }
    if (ok && parts[1] != host_.version) {
        ok = false; refused = "error version";
        std::lock_guard<std::mutex> turn(turn_);
        if (hub_.apps() == 0 && joining_ == 1) stopping_ = true;  // it makes room for the other
    }
    if (ok && parts[2] == "app") {
        installed = host_.install(parts[3]);
        uid = installed.uid;
        if (!uid) { ok = false; refused = "error app"; }
    } else if (ok && parts[2] == "system") {
        uint64_t process = 0;
        std::lock_guard<std::mutex> turn(turn_);
        const auto found = number(parts[3], 0xffffffffu, process) ? started_.find(static_cast<uint32_t>(process)) : started_.end();
        ok = found != started_.end() && found->second.pid == client && !connections_.count(static_cast<uint32_t>(process));
        if (!ok) refused = "error process";
    } else if (ok) { ok = false; refused = "error hello"; }
    if (ok) {
        std::lock_guard<std::mutex> turn(turn_);
        if (parts[2] == "app") {
            deliver(hub_.package(uid, installed.id, installed.folder));  // before anyone hears from the app
            auto outs = hub_.app(uid, parts[3], connection->process);
            ok = connection->process != 0 && !stopping_;
            if (ok) connections_[connection->process] = connection;
            deliver(std::move(outs));
            if (!ok) refused = "error app";
        } else {
            connection->process = static_cast<uint32_t>(std::stoul(parts[3]));
            for (size_t i = 0; i < host_.users.size(); ++i)
                if (hub_.running(static_cast<uint32_t>(i + 1)) == connection->process) { user = static_cast<uint32_t>(i + 1); uid = host_.users[i].uid; }
            ok = user != 0;
            if (ok) connections_[connection->process] = connection;
            else refused = "error process";
        }
    }
    if (ok) ok = open(pipe, *connection, user, uid);
    uint64_t pid = 0;
    if (ok) {
        std::string text;
        ok = read_line(pipe, text, 120000) && text.compare(0, 4, "pid ") == 0 && number(text.substr(4), 0xffffffffu, pid);
    }
    if (ok) {
        // The controller keeps its child until this connection ends, so the PID is that child's.
        connection->child = OpenProcess(PROCESS_DUP_HANDLE, FALSE, static_cast<DWORD>(pid));
        if (!connection->child) std::cerr << "ANDRODOS_HUB no files with pid=" << pid << " error=" << GetLastError() << std::endl;
    }
    if (!refused.empty()) { send_line(pipe, refused); std::cerr << "ANDRODOS_HUB refused " << refused << std::endl; }
    if (ok) {
        {
            std::lock_guard<std::mutex> turn(turn_);
            hub_.pid(connection->process, static_cast<uint32_t>(pid));
            if (user) deliver(hub_.connected(connection->process));
        }
        --joining_;
        std::cerr << "ANDRODOS_HUB connected " << parts[2] << " process=" << connection->process << " uid=" << uid << " pid=" << pid << std::endl;
        {
            std::lock_guard<std::mutex> hold(connection->lock);
            connection->writer = std::thread([this, connection] {
                {
                    std::lock_guard<std::mutex> mine(connection->lock);
                    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &connection->writing, THREAD_TERMINATE, FALSE, 0);
                }
                write(*connection);
                std::lock_guard<std::mutex> mine(connection->lock);
                close_handle(connection->writing);
                close_handle(connection->to_child);
            });
        }
        read(*connection);
    }
    if (connection->process) end(connection->process);
    if (connection->writer.joinable()) connection->writer.join();
    close_handle(connection->to_child);
    close_handle(connection->from_child);
    close_handle(connection->child);
    if (!ok) --joining_;
    FlushFileBuffers(pipe);
    DisconnectNamedPipe(pipe);
    CloseHandle(pipe);
}

// The child's two pipes: its ends become handles of the controller, which lets the child inherit them.
bool SystemHost::open(HANDLE pipe, Connection& connection, uint32_t user, uint32_t uid) {
    ULONG client = 0;
    HANDLE controller = GetNamedPipeClientProcessId(pipe, &client) ? OpenProcess(PROCESS_DUP_HANDLE, FALSE, client) : nullptr;
    HANDLE child_read = nullptr, child_write = nullptr, there_read = nullptr, there_write = nullptr;
    const bool ok = controller && CreatePipe(&child_read, &connection.to_child, nullptr, 1u << 16) &&
        CreatePipe(&connection.from_child, &child_write, nullptr, 1u << 16) &&
        DuplicateHandle(GetCurrentProcess(), child_read, controller, &there_read, 0, TRUE, DUPLICATE_SAME_ACCESS) &&
        DuplicateHandle(GetCurrentProcess(), child_write, controller, &there_write, 0, TRUE, DUPLICATE_SAME_ACCESS);
    if (!ok) std::cerr << "ANDRODOS_HUB pipes error=" << GetLastError() << std::endl;
    close_handle(child_read); close_handle(child_write); close_handle(controller);
    return ok && send_line(pipe, "ok " + std::to_string(reinterpret_cast<uintptr_t>(there_read)) + " " +
        std::to_string(reinterpret_cast<uintptr_t>(there_write)) + " " + std::to_string(user) + " " + std::to_string(uid));
}

// A handle of a child, which it made for the message it sent: ours from here on. Only
// a file or the end of a pipe goes on: what a child may name else (a process, a
// thread, a section, the pseudo handles) would be more than a file descriptor is.
BinderHub::File SystemHost::take(HANDLE child, uint32_t handle) {
    HANDLE mine = nullptr;
    if (!child || !handle || handle > 0x7fffffffu ||
        !DuplicateHandle(child, reinterpret_cast<HANDLE>(static_cast<uintptr_t>(handle)), GetCurrentProcess(), &mine, 0, FALSE,
            DUPLICATE_SAME_ACCESS | DUPLICATE_CLOSE_SOURCE) || !mine)
        return {};
    BinderHub::File file(mine, [](void* value) { CloseHandle(value); });
    const DWORD type = GetFileType(mine);
    if (type == FILE_TYPE_PIPE) return file;
    BY_HANDLE_FILE_INFORMATION information{};
    if (type != FILE_TYPE_DISK || !GetFileInformationByHandle(mine, &information) || (information.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return {};
    return file;
}

void SystemHost::read(Connection& connection) {
    for (;;) {
        unsigned char size[4];
        if (!read_all(connection.from_child, reinterpret_cast<char*>(size), 4)) return;
        const uint32_t length = size[0] | size[1] << 8 | size[2] << 16 | static_cast<uint32_t>(size[3]) << 24;
        if (length > BinderHub::Limits().message) { std::cerr << "ANDRODOS_HUB message too long process=" << connection.process << std::endl; return; }
        std::string message(length, '\0');
        if (!read_all(connection.from_child, message.data(), length)) return;
        // Before the turn: a pipe with a call in it makes only this child wait.
        std::vector<BinderHub::File> files;
        const auto handles = BinderHub::handles(message);
        if (handles.size() <= BinderHub::Limits().files)
            for (const auto handle : handles) files.push_back(take(connection.child, handle));
        std::lock_guard<std::mutex> turn(turn_);
        { std::lock_guard<std::mutex> hold(connection.lock); if (connection.closed) return; }
        deliver(hub_.receive(connection.process, message, GetTickCount64(), files));
    }
}

void SystemHost::write(Connection& connection) {
    for (;;) {
        BinderHub::Out next;
        {
            std::unique_lock<std::mutex> hold(connection.lock);
            connection.wake.wait(hold, [&] { return connection.closed || !connection.queue.empty(); });
            if (connection.closed) return;
            next = std::move(connection.queue.front());
            connection.queue.pop_front();
        }
        for (const auto& file : next.files) {
            HANDLE there = nullptr;  // null: the descriptor is an invalid one there
            if (!connection.child || !DuplicateHandle(GetCurrentProcess(), file.second.get(), connection.child, &there, 0, FALSE, DUPLICATE_SAME_ACCESS)) there = nullptr;
            const auto value = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(there));
            for (size_t i = 0; i < 4; ++i) next.bytes[file.first + i] = static_cast<char>(value >> (8 * i));
        }
        const auto length = static_cast<uint32_t>(next.bytes.size());
        const char size[4] = {static_cast<char>(length), static_cast<char>(length >> 8), static_cast<char>(length >> 16), static_cast<char>(length >> 24)};
        const bool ok = write_all(connection.to_child, size, 4) && write_all(connection.to_child, next.bytes.data(), next.bytes.size());
        hub_.sent(connection.process, next.source, next.cost());
        if (!ok) return;  // the child ended: the reader sees it too
    }
}

// With turn_ held: the child gets no more, and reads the end of its pipe.
void SystemHost::close(Connection& connection) {
    std::lock_guard<std::mutex> hold(connection.lock);
    if (connection.closed) return;
    connection.closed = true;
    connection.wake.notify_all();
    // The writer closes the pipe; a write that waits for the child returns.
    if (connection.writing) CancelSynchronousIo(connection.writing);
}

void SystemHost::end(uint32_t process) {
    std::lock_guard<std::mutex> turn(turn_);
    const auto found = connections_.find(process);
    if (found == connections_.end()) return;
    close(*found->second);
    connections_.erase(found);
    deliver(hub_.gone(process));
    std::cerr << "ANDRODOS_HUB gone process=" << process << std::endl;
}

// With turn_ held.
void SystemHost::deliver(BinderHub::Outs outs) {
    for (auto& out : outs) {
        switch (out.kind) {
        case BinderHub::Out::Kind::message: {
            const auto found = connections_.find(out.process);
            bool queued = false;
            const uint32_t process = out.process, source = out.source;
            const size_t cost = out.cost();
            if (found != connections_.end()) {
                std::lock_guard<std::mutex> hold(found->second->lock);
                if (!found->second->closed) { found->second->queue.push_back(std::move(out)); queued = true; }
                found->second->wake.notify_all();
            }
            if (!queued) hub_.sent(process, source, cost);
            break;
        }
        case BinderHub::Out::Kind::start:
            started_[out.process] = {};
            std::thread([this, user = out.user, process = out.process] { start(user, process); }).detach();
            break;
        case BinderHub::Out::Kind::question:
            std::thread([this, process = out.process, call = out.call, question = std::move(out.bytes)] {
                std::string text = host_.answer(question);
                std::lock_guard<std::mutex> turn(turn_);
                deliver(hub_.answer(process, call, text));
            }).detach();
            break;
        case BinderHub::Out::Kind::drop: {
            std::cerr << "ANDRODOS_HUB dropped process=" << out.process << " reason=" << out.bytes << std::endl;
            const auto found = connections_.find(out.process);
            if (found != connections_.end()) close(*found->second);
            break;
        }
        }
    }
}

void SystemHost::start(uint32_t user, uint32_t process) {
    HANDLE controller = nullptr;
    {
        // Its hello must find its PID here.
        std::lock_guard<std::mutex> turn(turn_);
        if (!stopping_) controller = host_.start(user, process);
        started_[process] = {controller ? GetProcessId(controller) : 0, controller};
    }
    std::cerr << "ANDRODOS_HUB start user=" << host_.users[user - 1].name << " process=" << process << (controller ? "" : " failed") << std::endl;
    if (controller) WaitForSingleObject(controller, INFINITE);
    std::lock_guard<std::mutex> turn(turn_);
    if (stopping_) return;  // run() waits on the handle
    if (!connections_.count(process)) deliver(hub_.gone(process));  // it never connected (after a connection, end() told the hub)
    started_.erase(process);
    if (controller) CloseHandle(controller);
}

}  // namespace androdos
