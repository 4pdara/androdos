// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// com.androdos.host.HostNetwork natives: what Windows says of the PC's network,
// for ConnectivityManager. The process asks for itself: GetAdaptersAddresses,
// GetNetworkConnectivityHint and their notifications need no capability of its
// AppContainer. Without the internetClient capability no socket of the app
// leaves the PC, and the answer is "no network", which is what the app meets.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iptypes.h>
#include <windows.h>
#include <jni.h>
#include <nativehelper/jni_macros.h>
#include <algorithm>
#include <cstring>
#include <vector>

namespace {
constexpr jint kConnected = 1, kInternet = 2, kPortal = 4, kMetered = 8, kRoaming = 16;
// nldef.h's NL_NETWORK_CONNECTIVITY_HINT (Windows 10 2004 and later).
struct Hint { int level, cost; BOOLEAN near_limit, over_limit, roaming; };
enum { kLevelUnknown, kLevelNone, kLevelLocal, kLevelInternet, kLevelConstrained, kLevelHidden };
enum { kCostUnknown, kCostUnrestricted, kCostFixed, kCostVariable };
using QueryAdapters = ULONG(WINAPI*)(ULONG, ULONG, void*, IP_ADAPTER_ADDRESSES*, ULONG*);
using QueryHint = DWORD(WINAPI*)(Hint*);
using HintChanged = void(CALLBACK*)(void*, Hint);
using NotifyHint = DWORD(WINAPI*)(HintChanged, void*, BOOLEAN, HANDLE*);
using AddressChanged = void(CALLBACK*)(void*, void*, int);
using NotifyAddress = DWORD(WINAPI*)(USHORT, AddressChanged, void*, BOOLEAN, HANDLE*);

template <typename T> T iphlpapi(const char* name) {
    static const HMODULE module = LoadLibraryExW(L"iphlpapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return module ? reinterpret_cast<T>(reinterpret_cast<void*>(GetProcAddress(module, name))) : nullptr;
}

// Whether Windows lets this process reach the network: any process outside an
// AppContainer, and one inside with internetClient or internetClientServer.
bool allowed() {
    static const bool value = [] {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return true;
        DWORD contained = 0, size = 0;
        bool result = !GetTokenInformation(token, TokenIsAppContainer, &contained, sizeof(contained), &size) || !contained;
        if (!result) {
            GetTokenInformation(token, TokenCapabilities, nullptr, 0, &size);
            std::vector<unsigned char> memory(size);
            if (size && GetTokenInformation(token, TokenCapabilities, memory.data(), size, &size)) {
                const auto* groups = reinterpret_cast<const TOKEN_GROUPS*>(memory.data());
                for (DWORD i = 0; i < groups->GroupCount; ++i)
                    if (IsWellKnownSid(groups->Groups[i].Sid, WinCapabilityInternetClientSid) || IsWellKnownSid(groups->Groups[i].Sid, WinCapabilityInternetClientServerSid)) result = true;
            }
        }
        CloseHandle(token);
        return result;
    }();
    return value;
}

void add(JNIEnv* env, jobjectArray target, jsize& at, const SOCKET_ADDRESS& address) {
    const auto* socket = address.lpSockaddr;
    if (!socket || at >= env->GetArrayLength(target)) return;
    const bool v4 = socket->sa_family == AF_INET;
    if (!v4 && socket->sa_family != AF_INET6) return;
    const void* bytes = v4 ? static_cast<const void*>(&reinterpret_cast<const sockaddr_in*>(socket)->sin_addr)
                           : static_cast<const void*>(&reinterpret_cast<const sockaddr_in6*>(socket)->sin6_addr);
    auto row = env->NewByteArray(v4 ? 4 : 16);
    if (!row) return;
    env->SetByteArrayRegion(row, 0, v4 ? 4 : 16, static_cast<const jbyte*>(bytes));
    env->SetObjectArrayElement(target, at++, row);
    env->DeleteLocalRef(row);
}

// static int read(byte[][] gateways, byte[][] servers): the state, and the
// addresses of the routers and name servers of the adapter the PC uses (the one
// os_more.cpp names wlan0).
jint network_read(JNIEnv* env, jclass, jobjectArray gateways, jobjectArray servers) {
    if (!gateways || !servers || !allowed()) return 0;
    static const auto query = iphlpapi<QueryAdapters>("GetAdaptersAddresses");
    static const auto hint_of = iphlpapi<QueryHint>("GetNetworkConnectivityHint");
    ULONG size = 64 * 1024, status = ERROR_NOT_SUPPORTED;
    std::vector<unsigned char> memory(size);
    const auto rows = [&] { return reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data()); };
    for (int attempt = 0; query && attempt < 3; ++attempt) {
        status = query(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_INCLUDE_GATEWAYS, nullptr, rows(), &size);
        if (status != ERROR_BUFFER_OVERFLOW) break;
        memory.resize(size);
    }
    const IP_ADAPTER_ADDRESSES* best = nullptr;
    if (status == ERROR_SUCCESS)
        for (const auto* row = rows(); row; row = row->Next)
            if (row->OperStatus == IfOperStatusUp && row->IfType != IF_TYPE_SOFTWARE_LOOPBACK && row->FirstGatewayAddress && row->FirstUnicastAddress && (!best || row->Ipv4Metric < best->Ipv4Metric)) best = row;
    Hint hint{};
    const bool told = hint_of && hint_of(&hint) == NO_ERROR;
    // A connection with no router of its own (some VPNs and modems) is one when Windows reaches the internet by it.
    if (!best && !(told && hint.level == kLevelInternet)) return 0;
    jint state = kConnected;
    // Windows' own check of the internet, when it answers; else as Windows does before it checked.
    if (!told || hint.level == kLevelUnknown || hint.level == kLevelInternet || hint.level == kLevelHidden) state |= kInternet;
    if (told && hint.level == kLevelConstrained) state |= kPortal;
    if (told && (hint.cost == kCostFixed || hint.cost == kCostVariable)) state |= kMetered;
    if (told && hint.roaming) state |= kRoaming;
    if (best) {
        jsize at = 0;
        for (const auto* row = best->FirstGatewayAddress; row; row = row->Next) add(env, gateways, at, row->Address);
        at = 0;
        for (const auto* row = best->FirstDnsServerAddress; row; row = row->Next) add(env, servers, at, row->Address);
    }
    return env->ExceptionCheck() ? 0 : state;
}

HANDLE changed() {
    static const HANDLE event = [] {
        const HANDLE made = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!made) return made;
        // The notifications last as long as the process.
        HANDLE hints = nullptr, addresses = nullptr;
        if (const auto notify = iphlpapi<NotifyHint>("NotifyNetworkConnectivityHintChange")) notify([](void* context, Hint) { SetEvent(context); }, made, FALSE, &hints);
        if (const auto notify = iphlpapi<NotifyAddress>("NotifyUnicastIpAddressChange")) notify(AF_UNSPEC, [](void* context, void*, int) { SetEvent(context); }, made, FALSE, &addresses);
        return made;
    }();
    return event;
}

// static void await(int millis): until Windows says the network changed, at most so long. One thread calls it.
void network_await(JNIEnv*, jclass, jint millis) {
    const DWORD most = static_cast<DWORD>(std::max<jint>(millis, 1));
    if (const HANDLE event = changed()) WaitForSingleObject(event, most); else Sleep(most);
}

// static void wake(): the thread in await returns now.
void network_wake(JNIEnv*, jclass) {
    if (const HANDLE event = changed()) SetEvent(event);
}

// static int power(): Windows' battery. Bits 0-6 the per cent, 128 on external power, 256 a battery is there, 512 it is charging.
jint network_power(JNIEnv*, jclass) {
    SYSTEM_POWER_STATUS status{};
    constexpr jint kExternal = 128, kPresent = 256, kCharging = 512;
    constexpr BYTE kFlagCharging = 8, kFlagNone = 128, kUnknown = 255;
    if (!GetSystemPowerStatus(&status) || status.BatteryFlag == kUnknown || (status.BatteryFlag & kFlagNone) || status.BatteryLifePercent > 100)
        return 100 | kExternal;  // no battery: a device powered from the wall
    return status.BatteryLifePercent | kPresent | (status.ACLineStatus != 0 ? kExternal : 0) | (status.BatteryFlag & kFlagCharging ? kCharging : 0);
}

JNINativeMethod network_methods[] = {
    MAKE_JNI_NATIVE_METHOD("power", "()I", network_power),
    MAKE_JNI_NATIVE_METHOD("read", "([[B[[B)I", network_read),
    MAKE_JNI_NATIVE_METHOD("await", "(I)V", network_await),
    MAKE_JNI_NATIVE_METHOD("wake", "()V", network_wake),
};
}  // namespace

// Registered by the activity host (framework_activity.cpp) with the host jar's other natives.
bool AndroDosRegisterHostNetwork(JNIEnv* env) {
    auto type = env->FindClass("com/androdos/host/HostNetwork");
    if (!type) return false;
    const bool okay = env->RegisterNatives(type, network_methods, sizeof(network_methods) / sizeof(network_methods[0])) == JNI_OK;
    env->DeleteLocalRef(type);
    return okay && !env->ExceptionCheck();
}
