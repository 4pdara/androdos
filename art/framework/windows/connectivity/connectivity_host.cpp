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
// EINVAL, as in net.c. Raw DNS queries through the resolver (DnsResolver's
// rawQuery) are not implemented: ENOSYS. Socket filters, TCP repair and socket
// cookies do not exist for Windows sockets: ENOPROTOOPT. Error numbers are
// Linux's, as the Java side (OsConstants) reads them.
#include <android/multinetwork.h>
#include <netinet/in.h>
#include <atomic>
#include <cerrno>

namespace {
constexpr int kEBADF = 9, kEINVAL = 22, kENOSYS = 38, kENONET = 64, kENOPROTOOPT = 92;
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
int android_getprocdns(net_handle_t* network) { return get_network(process_dns, network); }
// The android_res_* functions return a negative errno, as in net.c.
int android_res_nquery(net_handle_t network, const char*, int, int, uint32_t) {
    uint32_t netid = 0;
    if (!netid_of(network, &netid)) return -kEINVAL;
    if (const int result = network_exists(netid)) return result;
    return -kENOSYS;
}
int android_res_nsend(net_handle_t network, const uint8_t*, size_t, uint32_t) {
    uint32_t netid = 0;
    if (!netid_of(network, &netid)) return -kEINVAL;
    if (const int result = network_exists(netid)) return result;
    return -kENOSYS;
}
// No query is ever outstanding (android_res_nquery/nsend return no descriptor).
int android_res_nresult(int, int*, uint8_t*, size_t) { return -kEBADF; }
void android_res_cancel(int) {}

int androdos_connectivity_setsockopt(int, int, int, const void*, socklen_t) { errno = kENOPROTOOPT; return -1; }
int androdos_connectivity_getsockopt(int, int, int, void*, socklen_t*) { errno = kENOPROTOOPT; return -1; }
