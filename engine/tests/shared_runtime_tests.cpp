// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The shared copy of the runtime (engine/SHARED-RUNTIME.md) with a small made-up
// runtime: made once and used again, changes found, two starts at once, an
// update while a run uses the copy, and what an app in its AppContainer can do
// to it (nothing but read, and only with AndroDos' own capability).
#include "../src/shared_runtime.h"
#include <aclapi.h>
#include <sddl.h>
#include <userenv.h>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;
namespace androdos {
// As in sandbox.cpp, which this test does not link.
std::wstring widen(const std::string& text) {
    std::wstring value(text.size(), L'\0');
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), value.data(), static_cast<int>(value.size()));
    value.resize(static_cast<size_t>(n));
    return value;
}
std::string narrow(const std::wstring& text) {
    std::string value(text.size() * 3, '\0');
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), value.data(), static_cast<int>(value.size()), nullptr, nullptr);
    value.resize(static_cast<size_t>(n));
    return value;
}
}  // namespace androdos
using namespace androdos;

namespace {

int checks = 0;
void require(bool ok, const std::string& what) {
    if (!ok) throw std::runtime_error(what + " (Windows error " + std::to_string(GetLastError()) + ")");
    ++checks;
}
std::wstring own_path() {
    std::wstring path(32768, L'\0');
    path.resize(GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size())));
    return path;
}
std::wstring sid_string(PSID sid) {
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(sid, &text)) throw std::runtime_error("SID text");
    std::wstring result(text);
    LocalFree(text);
    return result;
}
std::wstring user_sid() {
    HANDLE raw = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &raw)) throw std::runtime_error("token");
    const Handle token(raw);
    std::vector<uint8_t> data(1024);
    DWORD n = 0;
    if (!GetTokenInformation(token.get(), TokenUser, data.data(), static_cast<DWORD>(data.size()), &n)) throw std::runtime_error("token user");
    return sid_string(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid);
}
void write_file(const fs::path& path, const std::string& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!out.flush()) throw std::runtime_error("write a test file");
}
std::string read_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// A runtime of 64 MB in 27 files and three folders.
void make_source(const fs::path& source, char version) {
    fs::create_directories(source / L"boot/x86_64");
    fs::create_directories(source / L"empty");
    for (int i = 0; i < 24; ++i) write_file(source / (L"library" + std::to_wstring(i) + L".dll"), std::string(1u << 20, static_cast<char>('a' + i)));
    write_file(source / L"boot/framework.jar", std::string(24u << 20, version));
    write_file(source / L"boot/x86_64/boot.art", std::string(16u << 20, 'i'));
    write_file(source / L"boot/x86_64/\u05e9\u05dc\u05d5\u05dd.txt", "a name in Hebrew");
}
RuntimeCopyPlan plan_for(const fs::path& root, const fs::path& source, const std::wstring& user) {
    RuntimeCopyPlan plan;
    plan.data_root = root;
    plan.user = user;
    std::string text;
    describe_folder(source, text);
    plan.key = sha256_text(text);
    plan.make = [source, user](const fs::path& folder) {
        const auto& reader = runtime_capability_sid();
        set_acl(folder, user, {reader}, false, true);
        for (const auto& entry : fs::recursive_directory_iterator(source)) {
            const auto to = folder / entry.path().lexically_relative(source);
            if (entry.is_directory()) fs::create_directory(to);
            else fs::copy_file(entry.path(), to);
            set_acl(to, user, {reader}, false, entry.is_directory());
        }
        return std::vector<std::string>{"TEST_STAGED files=27", "a second line"};
    };
    return plan;
}
double seconds(const std::function<void()>& work) {
    const auto begin = std::chrono::steady_clock::now();
    work();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count();
}
size_t copies(const fs::path& root) {
    return static_cast<size_t>(std::distance(fs::directory_iterator(root / L".runtime"), fs::directory_iterator()));
}
Handle start(const std::wstring& exe, const std::wstring& arguments, STARTUPINFOEXW* extended = nullptr) {
    std::wstring command = L"\"" + exe + L"\" " + arguments;
    STARTUPINFOEXW plain{};
    plain.StartupInfo.cb = sizeof(STARTUPINFOW);
    auto* startup = extended ? extended : &plain;
    PROCESS_INFORMATION info{};
    require(CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | (extended ? EXTENDED_STARTUPINFO_PRESENT : 0u),
        nullptr, fs::path(exe).parent_path().c_str(), &startup->StartupInfo, &info) != FALSE, "start a test process");
    CloseHandle(info.hThread);
    return Handle(info.hProcess);
}
DWORD result_of(const Handle& process) {
    if (WaitForSingleObject(process.get(), 120000) != WAIT_OBJECT_0) { TerminateProcess(process.get(), 99); throw std::runtime_error("a test process did not end"); }
    DWORD code = 0;
    GetExitCodeProcess(process.get(), &code);
    return code;
}

void copy_tests(const fs::path& root, const fs::path& source, const std::wstring& user) {
    const auto plan = plan_for(root, source, user);
    fs::path first_folder;
    const double made_in = seconds([&] {
        const SharedRuntime made(plan);
        require(made.made() && made.refused().empty() && made.files() == 27, "the first start makes the copy");
        first_folder = made.folder();
    });
    double shared_in = 1e9;
    for (int i = 0; i < 3; ++i)
        shared_in = std::min(shared_in, seconds([&] {
            const SharedRuntime used(plan);
            require(!used.made() && used.refused().empty() && used.folder() == first_folder, "a later start uses the copy");
            require(used.files() == 27 && used.bytes() == (64u << 20) + 16, "the copy has all files");
            require(used.lines() == std::vector<std::string>({"TEST_STAGED files=27", "a second line"}), "the copy's lines are kept");
        }));
    std::cout << "first start: " << made_in * 1000 << " ms, later start: " << shared_in * 1000 << " ms\n";
    require(shared_in < made_in, "a later start is faster than the first");
    require(read_file(first_folder / L"boot/framework.jar") == read_file(source / L"boot/framework.jar"), "the copy has the source's content");
    {
        // While a run uses it, not even the user's own programs change it.
        const SharedRuntime used(plan);
        for (const auto* name : {L"boot/framework.jar", L"library0.dll"}) {
            const Handle write(CreateFileW((used.folder() / name).c_str(), GENERIC_WRITE, 7, nullptr, OPEN_EXISTING, 0, nullptr));
            require(!write && GetLastError() == ERROR_SHARING_VIOLATION, "a file in use is not opened for writing");
            require(!DeleteFileW((used.folder() / name).c_str()) && GetLastError() == ERROR_SHARING_VIOLATION, "a file in use is not deleted");
        }
        require(!MoveFileW(used.folder().c_str(), (used.folder().parent_path() / L"moved").c_str()), "the folder in use is not renamed");
        SharedRuntime::clean(root);
        require(fs::is_regular_file(used.folder() / L"library0.dll"), "the copy in use is not removed");
    }

    // Every change is found, and the copy made again.
    const auto changed = [&](const char* what, const char* reason, const std::function<void(const fs::path&)>& change) {
        fs::path folder;
        { const SharedRuntime used(plan); folder = used.folder(); }
        change(folder);
        {
            const SharedRuntime again(plan);
            require(again.made() && again.folder() != folder, std::string("the copy is made again: ") + what);
            require(again.refused().find(reason) != std::string::npos, std::string("the reason is told: ") + what + ": " + again.refused());
            require(again.refused().find("\\") == std::string::npos, "the reason has no path");
        }
        SharedRuntime::clean(root);
        require(copies(root) == 1, std::string("the changed copy is removed: ") + what);
        const SharedRuntime good(plan);
        require(!good.made(), std::string("the new copy is good: ") + what + ": " + good.refused());
    };
    changed("one byte, with the old size and time", "changed file framework.jar", [](const fs::path& folder) {
        const auto file = folder / L"boot/framework.jar";
        const auto time = fs::last_write_time(file);
        { std::fstream out(file, std::ios::binary | std::ios::in | std::ios::out); out.seekp(12345678); out.put('!'); }
        fs::last_write_time(file, time);
    });
    changed("a file is missing", "missing", [](const fs::path& folder) { fs::remove(folder / L"library7.dll"); });
    changed("a file was added", "added", [](const fs::path& folder) {
        fs::copy_file(folder / L"library0.dll", folder / L"version.dll");
    });
    changed("a folder was added", "folders", [](const fs::path& folder) { fs::create_directory(folder / L"empty/more"); });
    changed("a shorter file", "changed file boot.art", [](const fs::path& folder) { fs::resize_file(folder / L"boot/x86_64/boot.art", 100); });
    changed("a changed record", "record", [](const fs::path& folder) {
        const auto file = folder.parent_path() / L"copy.txt";
        auto text = read_file(file);
        text[text.size() / 2] = text[text.size() / 2] == '0' ? '1' : '0';
        write_file(file, text);
    });
#if !defined(ANDRODOS_TEST_WINE)  // which keeps no ACLs
    changed("an ACL that lets every app write", "ACL", [&](const fs::path& folder) {
        set_acl(folder / L"library3.dll", user, {L"S-1-15-2-1"}, true, false);
    });
    changed("a folder's ACL that lets an app write", "ACL", [&](const fs::path& folder) {
        set_acl(folder / L"boot", user, {runtime_capability_sid()}, true, true);
    });
#endif

    // A copy whose making was interrupted has no record: it is made anew, and the rest of it removed.
    fs::path folder;
    { const SharedRuntime used(plan); folder = used.folder(); }
    fs::remove(folder.parent_path() / L"copy.txt");
    { const SharedRuntime again(plan); require(again.made(), "a half made copy is not used"); }
    SharedRuntime::clean(root);
    require(copies(root) == 1, "a half made copy is removed");

    // What cannot be made, or is not what is pinned, leaves nothing behind.
    for (const bool pinned : {false, true}) {
        auto bad = plan;
        bad.key = sha256_text(pinned ? "pinned" : "failing");
        if (pinned) bad.pinned = [](const std::string& file) { return file == "boot/framework.jar" ? std::string(64, '0') : std::string(); };
        else bad.make = [](const fs::path&) -> std::vector<std::string> { throw std::runtime_error("no space"); };
        bool refused = false;
        try { const SharedRuntime none(bad); } catch (const std::exception&) { refused = true; }
        require(refused && copies(root) == 1, "a copy that failed is refused and removed");
    }
}

// An update while an app runs: the app keeps its copy, the next run gets the new one.
void update_tests(const fs::path& root, const fs::path& source, const std::wstring& user) {
    auto running = std::make_unique<SharedRuntime>(plan_for(root, source, user));
    const auto old_folder = running->folder();
    make_source(source, 'n');
    const auto plan = plan_for(root, source, user);
    fs::path new_folder;
    {
        const SharedRuntime updated(plan);
        new_folder = updated.folder();
        require(updated.made() && new_folder != old_folder, "an update gets a copy of its own");
        require(read_file(new_folder / L"boot/framework.jar") == std::string(24u << 20, 'n'), "the new copy has the update");
        require(read_file(old_folder / L"boot/framework.jar") == std::string(24u << 20, 'o'), "the running app's copy stays as it was");
    }
    SharedRuntime::clean(root);
    require(fs::is_regular_file(old_folder / L"library0.dll") && fs::is_regular_file(new_folder / L"library0.dll"), "neither copy is removed while the app runs");
    running.reset();
    SharedRuntime::clean(root);
    require(!fs::exists(old_folder) && fs::is_regular_file(new_folder / L"library0.dll"), "the old copy goes once no run uses it");
}

void together_tests(const fs::path& root, const fs::path& source) {
    std::vector<Handle> starts;
    for (int i = 0; i < 4; ++i) starts.push_back(start(own_path(), L"--start \"" + root.wstring() + L"\" \"" + source.wstring() + L"\""));
    int made = 0, used = 0;
    for (const auto& process : starts) { const auto code = result_of(process); made += code == 10; used += code == 11; }
    require(made == 1 && used == 3, "four starts at once make one copy: made " + std::to_string(made) + ", used " + std::to_string(used));
    require(copies(root) == 1, "there is one copy");
}

#if !defined(ANDRODOS_TEST_WINE)
// In an app's AppContainer: 0 when everything is as it must be, else the number of the check that is not.
int inside(const fs::path& folder, bool capability) {
    const auto file = folder / L"boot/framework.jar";
    const auto refused = [](HANDLE handle) { const DWORD error = GetLastError(); const Handle held(handle); return !held && error == ERROR_ACCESS_DENIED; };
    const auto open = [](const fs::path& path, DWORD access, DWORD how = OPEN_EXISTING) {
        return CreateFileW(path.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, how, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    };
    if (!capability) {
        if (!refused(open(file, GENERIC_READ))) return 1;
        if (!refused(open(folder, FILE_LIST_DIRECTORY))) return 2;
        return 0;
    }
    {
        const Handle read(open(file, GENERIC_READ));
        char byte = 0;
        DWORD n = 0;
        if (!read || !ReadFile(read.get(), &byte, 1, &n, nullptr) || n != 1 || byte != 'n') return 3;
        const Handle execute(open(folder / L"library0.dll", GENERIC_READ | GENERIC_EXECUTE));
        if (!execute) return 4;
        const Handle listing(open(folder, FILE_LIST_DIRECTORY));
        if (!listing) return 5;
    }
    int number = 10;
    for (const DWORD access : {static_cast<DWORD>(GENERIC_WRITE), static_cast<DWORD>(FILE_APPEND_DATA), static_cast<DWORD>(FILE_WRITE_ATTRIBUTES),
             static_cast<DWORD>(FILE_WRITE_EA), static_cast<DWORD>(DELETE), static_cast<DWORD>(WRITE_DAC), static_cast<DWORD>(WRITE_OWNER)})
        for (const auto& path : {file, folder, folder / L"boot"}) { if (!refused(open(path, access))) return number; ++number; }
    if (DeleteFileW(file.c_str()) || GetLastError() != ERROR_ACCESS_DENIED) return 40;
    if (MoveFileExW(file.c_str(), (folder / L"boot/other.jar").c_str(), MOVEFILE_REPLACE_EXISTING)) return 41;
    if (MoveFileExW((folder / L"library1.dll").c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING)) return 42;
    if (SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_HIDDEN)) return 43;
    if (!refused(open(folder / L"version.dll", GENERIC_WRITE, CREATE_NEW))) return 44;
    if (!refused(open(folder / L"boot/x86_64/new.oat", GENERIC_WRITE, CREATE_ALWAYS))) return 45;
    if (CreateDirectoryW((folder / L"boot/new").c_str(), nullptr)) return 46;
    if (CreateHardLinkW((folder / L"link.dll").c_str(), (folder / L"library0.dll").c_str(), nullptr)) return 47;
    // What the engine keeps beside it: the record, the lock file, the folder of all copies.
    if (!refused(open(folder.parent_path() / L"copy.txt", GENERIC_READ))) return 48;
    if (!refused(open(folder.parent_path() / L"in-use", GENERIC_READ))) return 49;
    if (!refused(open(folder.parent_path(), FILE_LIST_DIRECTORY))) return 50;
    if (!refused(open(folder.parent_path().parent_path(), FILE_LIST_DIRECTORY))) return 51;
    if (!refused(open(folder.parent_path().parent_path() / L"planted", GENERIC_WRITE, CREATE_NEW))) return 52;
    return 0;
}
void container_tests(const fs::path& root, const fs::path& source, const std::wstring& user) {
    const auto plan = plan_for(root, source, user);
    fs::path folder;
    { const SharedRuntime used(plan); folder = used.folder(); }
    std::string before;
    describe_folder(folder, before);
    PSID capability = nullptr;
    require(ConvertStringSidToSidW(runtime_capability_sid().c_str(), &capability) != FALSE, "the capability's SID");
    // Two apps with the capability (as run-app starts them), and one process without.
    for (const int app : {1, 2, 3}) {
        const std::wstring name = L"AndroDos.Test.Shared." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(app);
        PSID sid = nullptr;
        require(SUCCEEDED(CreateAppContainerProfile(name.c_str(), L"AndroDos engine test", L"Disposable engine test", nullptr, 0, &sid)), "an AppContainer profile");
        struct Profile { const std::wstring& name; PSID sid; ~Profile() { FreeSid(sid); DeleteAppContainerProfile(name.c_str()); } } profile{name, sid};
        const auto tools = root / (L"tools" + std::to_wstring(app));
        fs::create_directory(tools);
        set_acl(tools, user, {sid_string(sid)}, false, true);
        const auto exe = tools / L"test.exe";
        fs::copy_file(own_path(), exe);
        set_acl(exe, user, {sid_string(sid)}, false, false);
        SID_AND_ATTRIBUTES granted{capability, SE_GROUP_ENABLED};
        SECURITY_CAPABILITIES capabilities{sid, app == 3 ? nullptr : &granted, app == 3 ? 0u : 1u, 0};
        SIZE_T size = 0;
        InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
        std::vector<uint8_t> storage(size);
        STARTUPINFOEXW startup{};
        startup.StartupInfo.cb = sizeof(startup);
        startup.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
        require(InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size) && UpdateProcThreadAttribute(startup.lpAttributeList, 0,
            PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities, sizeof(capabilities), nullptr, nullptr), "the AppContainer's attributes");
        const std::wstring arguments = (app == 3 ? L"--outside \"" : L"--inside \"") + folder.wstring() + L"\"";
        const auto code = result_of(start(exe.wstring(), arguments, &startup));
        DeleteProcThreadAttributeList(startup.lpAttributeList);
        require(code == 0, std::string(app == 3 ? "without the capability nothing is read" : "an app only reads the copy") + ": check " + std::to_string(code));
    }
    LocalFree(capability);
    std::string after;
    describe_folder(folder, after);
    require(before == after, "nothing of the copy changed");
    const SharedRuntime used(plan);
    require(!used.made() && used.refused().empty(), "the copy is good after the apps");
}
#endif

}  // namespace

int wmain(int argc, wchar_t** argv) {
    const std::wstring mode = argc > 1 ? argv[1] : L"";
#if !defined(ANDRODOS_TEST_WINE)
    if (argc == 3 && (mode == L"--inside" || mode == L"--outside")) return inside(argv[2], mode == L"--inside");
#endif
    try {
        if (argc == 4 && mode == L"--start") {
            const SharedRuntime runtime(plan_for(argv[2], argv[3], user_sid()));
            Sleep(500);
            return runtime.made() ? 10 : 11;
        }
        const auto root = fs::temp_directory_path() / (L"AndroDos shared \u05e9\u05dc\u05d5\u05dd " + std::to_wstring(GetCurrentProcessId()));
        fs::create_directories(root);
        struct Workspace { fs::path root; ~Workspace() { std::error_code error; fs::remove_all(root, error); } } workspace{root};
        const auto user = user_sid(), source = (root / L"source").wstring();
        make_source(source, 'o');
        require(runtime_capability_sid().compare(0, 14, L"S-1-15-3-1024-") == 0, "the capability is a capability's SID");
        const auto apps = root / L"apps", together = root / L"together";
        fs::create_directories(apps);
        fs::create_directories(together);
        copy_tests(apps, source, user);
        together_tests(together, source);
        update_tests(apps, source, user);
#if !defined(ANDRODOS_TEST_WINE)
        container_tests(apps, source, user);
#endif
        std::cout << "shared runtime: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cout << "shared runtime test failed: " << error.what() << std::endl;
        return 1;
    }
}
