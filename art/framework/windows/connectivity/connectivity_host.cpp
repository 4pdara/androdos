// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The host's side of the original framework-connectivity JNI
// (android_net_NetworkUtils.cpp, built by scripts/connectivity-windows-build.py
// into libframework-connectivity-jni.so beside the engine): what libandroid's
// multinetwork API (frameworks/base/native/android/net.c) and netd answer on a
// device, for an AndroDos app process.
//
// The host publishes one network, the PC's (HostNetwork.NET_ID), which every
// socket of the app uses already: binding the process, its DNS or a socket to
// it, or to NETWORK_UNSPECIFIED (no binding, the default), succeeds and changes
// nothing; to any other network it fails with ENONET, as netd answers for a
// network id it does not know. A handle that is not a network handle fails with
// EINVAL, as in net.c. The queries of DnsResolver go to the resolver that the
// app's native code has (AndroDosArtVmResolve, art/windows/java/ndk_net.cpp):
// Windows' own. Their descriptors are libcore's (owned_sockets.cpp), which the
// main thread's MessageQueue watches (framework_queue.cpp). Socket filters, TCP
// repair and socket cookies do not exist for Windows sockets: ENOPROTOOPT.
// Error numbers are Linux's, as the Java side (OsConstants) reads them.
#include <android/multinetwork.h>
#include <netinet/in.h>
#include <atomic>
#include <cerrno>
#include <type_traits>

// kernel32's, declared here: <windows.h> does not go with the stand-in headers above.
extern "C" __declspec(dllimport) void* __stdcall GetModuleHandleW(const wchar_t* name);
extern "C" __declspec(dllimport) void* __stdcall GetProcAddress(void* module, const char* name);

namespace {
constexpr int kEINVAL = 22, kENOSYS = 38, kENONET = 64, kEMSGSIZE = 90, kENOPROTOOPT = 92, kEREMOTEIO = 121;
// Network.getNetworkHandle(): (netId << 32) | HANDLE_MAGIC.
constexpr uint32_t kHandleMagic = 0xcafed00d;
std::atomic<net_handle_t> process_network{NETWORK_UNSPECIFIED};
std::atomic<net_handle_t> process_dns{NETWORK_UNSPECIFIED};
// net.c's getnetidfromhandle.
bool netid_of(net_handle_t handle, uint32_t* netid) {
    if (handle != NETWORK_UNSPECIFIED && static_cast<uint32_t>(handle & 0xffffffffu) != kHandleMagic) return false;
    *netid = static_cast<uint32_t>(handle >> 32);
    return true;
}
constexpr uint32_t kNetId = 100;  // HostNetwork.NET_ID
// netd's answer for a network id: 0 (no binding) is always valid; the host knows one other.
int network_exists(uint32_t netid) { return netid == 0 || netid == kNetId ? 0 : -kENONET; }
int bind_network(std::atomic<net_handle_t>& binding, net_handle_t network) {
    uint32_t netid = 0;
    if (!netid_of(network, &netid)) { errno = kEINVAL; return -1; }
    if (const int result = network_exists(netid)) { errno = -result; return -1; }
    binding.store(network);
    return 0;
}
int get_network(std::atomic<net_handle_t>& binding, net_handle_t* network) {
    if (!network) { errno = kEINVAL; return -1; }
    *network = binding.load();
    return 0;
}

// What this library takes from the runtime's other modules, by name: libcore's descriptors and the resolver.
struct Runtime {
    int (*open_answer)(void** end) = nullptr;
    void (*answer)(void* end, const char* data, size_t size) = nullptr;
    int (*read)(int fd, char* data, int size) = nullptr;
    bool (*close)(int fd) = nullptr;
    int (*resolve)(const uint8_t* message, size_t length, const char* name, int ns_class, int ns_type, uint32_t flags,
                   void (*give)(void*, const char*, size_t), void* context) noexcept = nullptr;
    bool ready() const { return open_answer && answer && read && close && resolve; }
};
const Runtime& runtime() {
    static const Runtime found = [] {
        Runtime r;
        const auto find = [](auto& to, const wchar_t* module, const char* name) {
            if (void* loaded = GetModuleHandleW(module))
                to = reinterpret_cast<std::remove_reference_t<decltype(to)>>(GetProcAddress(loaded, name));
        };
        find(r.open_answer, L"libjavacore.so", "AndroDosGuestOpenAnswer");
        find(r.answer, L"libjavacore.so", "AndroDosGuestAnswer");
        find(r.read, L"libjavacore.so", "AndroDosGuestReadDescriptor");
        find(r.close, L"libjavacore.so", "AndroDosGuestCloseFile");
        find(r.resolve, L"AndroDosArtVm.dll", "AndroDosArtVmResolve");
        return r;
    }();
    return found;
}
// The descriptor the answer comes to, or -errno.
int send_query(net_handle_t network, const uint8_t* message, size_t length, const char* name, int ns_class, int ns_type, uint32_t flags) {
    uint32_t netid = 0;
    if (!netid_of(network, &netid)) return -kEINVAL;
    if (const int result = network_exists(netid)) return result;
    const Runtime& r = runtime();
    if (!r.ready()) return -kENOSYS;
    void* end = nullptr;
    const int fd = r.open_answer(&end);
    if (fd < 0) return fd;
    static void (*const answer)(void*, const char*, size_t) = r.answer;
    const int result = r.resolve(message, length, name, ns_class, ns_type, flags,
                                 [](void* to, const char* data, size_t size) { answer(to, data, size); }, end);
    if (result < 0) {
        r.answer(end, "", 0);
        r.close(fd);
        return result;
    }
    return fd;
}
int32_t word_of(const char* at) {
    const auto* b = reinterpret_cast<const uint8_t*>(at);
    return static_cast<int32_t>(uint32_t{b[0]} << 24 | uint32_t{b[1]} << 16 | uint32_t{b[2]} << 8 | b[3]);
}
}  // namespace

int android_setsocknetwork(net_handle_t network, int fd) {
    (void)fd;
    uint32_t netid = 0;
    if (!netid_of(network, &netid)) { errno = kEINVAL; return -1; }
    if (const int result = network_exists(netid)) { errno = -result; return -1; }
    return 0;
}
int android_setprocnetwork(net_handle_t network) { return bind_network(process_network, network); }
int android_getprocnetwork(net_handle_t* network) { return get_network(process_network, network); }
int android_setprocdns(net_handle_t network) { return bind_network(process_dns, network); }
// netd's "getdnsnetid": the network that a question with no network named goes to, never "none".
int android_getprocdns(net_handle_t* network) {
    if (const int result = get_network(process_dns, network)) return result;
    if (*network == NETWORK_UNSPECIFIED) *network = process_network.load();
    if (*network == NETWORK_UNSPECIFIED) *network = net_handle_t{kNetId} << 32 | kHandleMagic;
    return 0;
}
// The android_res_* functions return a negative errno, as in net.c.
int android_res_nquery(net_handle_t network, const char* dname, int ns_class, int ns_type, uint32_t flags) {
    return send_query(network, nullptr, 0, dname, ns_class, ns_type, flags);
}
int android_res_nsend(net_handle_t network, const uint8_t* msg, size_t msglen, uint32_t flags) {
    if (!msg) return -kEINVAL;
    return send_query(network, msg, msglen, nullptr, 0, 0, flags);
}
// Waits for the answer when it is not there yet, and closes the descriptor in every case.
int android_res_nresult(int fd, int* rcode, uint8_t* answer, size_t anslen) {
    const Runtime& r = runtime();
    if (!r.ready()) return -kENOSYS;
    struct Close {
        const Runtime& r;
        int fd;
        ~Close() { r.close(fd); }
    } close{r, fd};
    char head[4];
    int n = r.read(fd, head, 4);
    if (n != 4) return n < 0 ? n : -kEREMOTEIO;
    const int32_t code = word_of(head);
    if (code < 0) return code;
    if (rcode) *rcode = code;
    n = r.read(fd, head, 4);
    if (n != 4) return n < 0 ? n : -kEREMOTEIO;
    const int32_t size = word_of(head);
    if (size < 0 || static_cast<size_t>(size) > anslen) return -kEMSGSIZE;
    n = r.read(fd, reinterpret_cast<char*>(answer), size);
    return n == size ? size : n < 0 ? n : -kEREMOTEIO;
}
void android_res_cancel(int nsend_fd) {
    if (runtime().ready()) runtime().close(nsend_fd);
}

int androdos_connectivity_setsockopt(int, int, int, const void*, socklen_t) { errno = kENOPROTOOPT; return -1; }
int androdos_connectivity_getsockopt(int, int, int, void*, socklen_t*) { errno = kENOPROTOOPT; return -1; }
