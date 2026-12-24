// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's Wi-Fi adapter through Windows' WLAN service (art/framework/WIFI-HOST.md).
// wlanapi.dll is loaded when an app first asks: some Windows Server have none.
#include "wifi.h"
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <wlanapi.h>
#include <algorithm>
#include <cstring>
#include <iostream>
#include <syncstream>
#include <type_traits>

namespace androdos {
namespace {

constexpr DWORD kJoinMs = 20000;     // association, and the passphrase
constexpr DWORD kAddressMs = 10000;  // DHCP of a small device

struct Library {
    decltype(&::WlanOpenHandle) open = nullptr;
    decltype(&::WlanCloseHandle) close = nullptr;
    decltype(&::WlanEnumInterfaces) interfaces = nullptr;
    decltype(&::WlanQueryInterface) query = nullptr;
    decltype(&::WlanScan) scan = nullptr;
    decltype(&::WlanGetNetworkBssList) list = nullptr;
    decltype(&::WlanConnect) connect = nullptr;
    decltype(&::WlanDisconnect) disconnect = nullptr;
    decltype(&::WlanFreeMemory) release = nullptr;
    bool ready = false;
};
const Library& library() {
    static const Library loaded = [] {
        Library l;
        const HMODULE module = LoadLibraryExW(L"wlanapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module) return l;
        const auto find = [&](const char* name, auto& function) {
            function = reinterpret_cast<std::remove_reference_t<decltype(function)>>(reinterpret_cast<void*>(GetProcAddress(module, name)));
            return function != nullptr;
        };
        l.ready = find("WlanOpenHandle", l.open) && find("WlanCloseHandle", l.close) && find("WlanEnumInterfaces", l.interfaces) && find("WlanQueryInterface", l.query) &&
            find("WlanScan", l.scan) && find("WlanGetNetworkBssList", l.list) && find("WlanConnect", l.connect) && find("WlanDisconnect", l.disconnect) &&
            find("WlanFreeMemory", l.release);
        return l;
    }();
    return loaded;
}

template <typename T>
struct Block {  // what the WLAN service gave
    T* p = nullptr;
    Block() = default;
    ~Block() { if (p) library().release(p); }
    Block(const Block&) = delete;
    Block& operator=(const Block&) = delete;
};

std::string name_of(const DOT11_SSID& ssid) {
    return std::string(reinterpret_cast<const char*>(ssid.ucSSID), std::min<size_t>(ssid.uSSIDLength, DOT11_SSID_MAX_LENGTH));
}

WifiSecurity security_of(DOT11_AUTH_ALGORITHM algorithm) {
    switch (static_cast<int>(algorithm)) {
    case 1: return WifiSecurity::Open;
    case 2: return WifiSecurity::Wep;
    case 4: return WifiSecurity::Wpa;    // WPAPSK
    case 7: return WifiSecurity::Wpa2;   // RSNAPSK
    case 9: return WifiSecurity::Wpa3;   // WPA3SAE
    case 10: return WifiSecurity::Open;  // OWE
    default: return WifiSecurity::Enterprise;
    }
}

class WindowsWifi final : public WifiRadio {
public:
    ~WindowsWifi() override { if (service_) library().close(service_, nullptr); }

    Answer connection(WifiNetwork& network, bool& connected) override {
        connected = false;
        if (!ready()) return Answer::None;
        Block<WLAN_CONNECTION_ATTRIBUTES> now;
        const DWORD error = current(now);
        if (error == ERROR_ACCESS_DENIED) return Answer::Blocked;
        if (error != ERROR_SUCCESS || now.p->isState != wlan_interface_state_connected) return Answer::Done;
        const WLAN_ASSOCIATION_ATTRIBUTES& to = now.p->wlanAssociationAttributes;
        network.ssid = name_of(to.dot11Ssid);
        std::memcpy(network.bssid, to.dot11Bssid, 6);
        network.level = static_cast<int>(std::min<ULONG>(to.wlanSignalQuality, 100)) / 2 - 100;  // as Windows makes the quality of -100 to -50 dBm
        network.security = security_of(now.p->wlanSecurityAttributes.dot11AuthAlgorithm);
        connected = true;
        std::vector<WifiNetwork> all;
        if (results(all) == Answer::Done)
            for (const WifiNetwork& one : all)
                if (std::memcmp(one.bssid, network.bssid, 6) == 0) {
                    network.frequency = one.frequency;
                    network.level = one.level;
                }
        return Answer::Done;
    }

    Answer scan() override {
        if (!ready()) return Answer::None;
        return result(library().scan(service_, &adapter_, nullptr, nullptr, nullptr));
    }

    Answer results(std::vector<WifiNetwork>& networks) override {
        if (!ready()) return Answer::None;
        Block<WLAN_BSS_LIST> list;
        const DWORD error = library().list(service_, &adapter_, nullptr, dot11_BSS_type_any, FALSE, nullptr, &list.p);
        if (error != ERROR_SUCCESS || !list.p) return result(error);
        networks.clear();
        for (DWORD i = 0; i < std::min<DWORD>(list.p->dwNumberOfItems, 512); ++i) {
            const WLAN_BSS_ENTRY& entry = list.p->wlanBssEntries[i];
            WifiNetwork network;
            network.ssid = name_of(entry.dot11Ssid);
            // A hidden network's name comes as zeros.
            if (std::all_of(network.ssid.begin(), network.ssid.end(), [](char c) { return c == 0; })) network.ssid.clear();
            std::memcpy(network.bssid, entry.dot11Bssid, 6);
            network.frequency = entry.ulChCenterFrequency / 1000;
            network.level = static_cast<int>(entry.lRssi);
            const auto* start = reinterpret_cast<const uint8_t*>(&entry);
            const auto* end = reinterpret_cast<const uint8_t*>(list.p) + list.p->dwTotalSize;
            const bool whole = start + entry.ulIeOffset <= end && entry.ulIeSize <= static_cast<size_t>(end - (start + entry.ulIeOffset));
            network.security = wifi_security(start + entry.ulIeOffset, whole ? entry.ulIeSize : 0, (entry.usCapabilityInformation & 0x10) != 0);
            networks.push_back(network);
        }
        return Answer::Done;
    }

    Answer join(const WifiNetwork& network, const std::string& passphrase, const std::atomic<bool>& stop) override {
        if (!ready()) return Answer::None;
        if (joined_.empty()) {
            Block<WLAN_CONNECTION_ATTRIBUTES> now;
            before_ = current(now) == ERROR_SUCCESS && now.p->isState == wlan_interface_state_connected ? now.p->strProfileName : L"";
        }
        joined_ = network.ssid;
        const std::string text = wifi_profile(network.ssid, network.security, passphrase);
        const std::wstring profile(text.begin(), text.end());  // printable ASCII
        WLAN_CONNECTION_PARAMETERS how{};
        how.wlanConnectionMode = wlan_connection_mode_temporary_profile;
        how.strProfile = profile.c_str();
        how.dot11BssType = dot11_BSS_type_infrastructure;
        const DWORD error = library().connect(service_, &adapter_, &how, nullptr);
        if (error != ERROR_SUCCESS) {
            std::osyncstream(std::cerr) << "ANDRODOS_WIFI connect error=" << error << "\n";
            joined_.clear();
            return result(error);
        }
        bool there = false;
        for (DWORD waited = 0; waited < kJoinMs && !there && !stop; waited += 250) {
            Sleep(250);
            there = on_it();
        }
        if (!there) {
            leave();
            return Answer::Failed;
        }
        for (DWORD waited = 0; waited < kAddressMs && !stop && !has_address(); waited += 250) Sleep(250);
        return Answer::Done;
    }

    void leave() override {
        if (joined_.empty() || !ready()) return;
        Block<WLAN_CONNECTION_ATTRIBUTES> now;
        const bool elsewhere = current(now) == ERROR_SUCCESS && now.p->isState == wlan_interface_state_connected && name_of(now.p->wlanAssociationAttributes.dot11Ssid) != joined_;
        joined_.clear();
        if (elsewhere) return;
        DWORD error = ERROR_NOT_FOUND;
        if (!before_.empty()) {
            WLAN_CONNECTION_PARAMETERS how{};
            how.wlanConnectionMode = wlan_connection_mode_profile;
            how.strProfile = before_.c_str();
            how.dot11BssType = dot11_BSS_type_infrastructure;
            error = library().connect(service_, &adapter_, &how, nullptr);
        }
        if (error != ERROR_SUCCESS) library().disconnect(service_, &adapter_, nullptr);
        std::osyncstream(std::cerr) << "ANDRODOS_WIFI left back=" << (error == ERROR_SUCCESS ? 1 : 0) << "\n";
    }

private:
    static Answer result(DWORD error) {
        return error == ERROR_SUCCESS ? Answer::Done : error == ERROR_ACCESS_DENIED ? Answer::Blocked : Answer::Failed;
    }

    // The service, and the first adapter that is on: the connected one, if any.
    bool ready() {
        if (!library().ready) return false;
        DWORD version = 0;
        if (!service_ && library().open(2, nullptr, &version, &service_) != ERROR_SUCCESS) service_ = nullptr;
        if (!service_) return false;
        Block<WLAN_INTERFACE_INFO_LIST> list;
        if (library().interfaces(service_, nullptr, &list.p) != ERROR_SUCCESS || !list.p) return false;
        const WLAN_INTERFACE_INFO* best = nullptr;
        for (DWORD i = 0; i < list.p->dwNumberOfItems; ++i) {
            const WLAN_INTERFACE_INFO& one = list.p->InterfaceInfo[i];
            if (one.isState == wlan_interface_state_not_ready) continue;
            if (!best || (one.isState == wlan_interface_state_connected && best->isState != wlan_interface_state_connected)) best = &one;
            if (!joined_.empty() && IsEqualGUID(one.InterfaceGuid, adapter_)) {  // the one the app's network is on
                best = &one;
                break;
            }
        }
        if (!best) return false;
        adapter_ = best->InterfaceGuid;
        return true;
    }

    DWORD current(Block<WLAN_CONNECTION_ATTRIBUTES>& now) const {
        DWORD size = 0;
        void* data = nullptr;
        const DWORD error = library().query(service_, &adapter_, wlan_intf_opcode_current_connection, nullptr, &size, &data, nullptr);
        now.p = static_cast<WLAN_CONNECTION_ATTRIBUTES*>(data);
        return error == ERROR_SUCCESS && (!data || size < sizeof(WLAN_CONNECTION_ATTRIBUTES)) ? ERROR_INVALID_DATA : error;
    }

    bool on_it() const {
        Block<WLAN_CONNECTION_ATTRIBUTES> now;
        return current(now) == ERROR_SUCCESS && now.p->isState == wlan_interface_state_connected && name_of(now.p->wlanAssociationAttributes.dot11Ssid) == joined_;
    }

    bool has_address() const {
        NET_LUID adapter{};
        MIB_UNICASTIPADDRESS_TABLE* table = nullptr;
        if (ConvertInterfaceGuidToLuid(&adapter_, &adapter) != NO_ERROR || GetUnicastIpAddressTable(AF_INET, &table) != NO_ERROR) return true;  // not known: no reason to wait
        bool found = false;
        for (ULONG i = 0; i < table->NumEntries; ++i) {
            const MIB_UNICASTIPADDRESS_ROW& row = table->Table[i];
            const auto* bytes = reinterpret_cast<const uint8_t*>(&row.Address.Ipv4.sin_addr);
            found = found || (row.InterfaceLuid.Value == adapter.Value && row.DadState == IpDadStatePreferred && !(bytes[0] == 169 && bytes[1] == 254));
        }
        FreeMibTable(table);
        return found;
    }

    HANDLE service_ = nullptr;
    GUID adapter_{};
    std::string joined_;     // the app's network, while the PC is on it
    std::wstring before_;    // Windows' name for the network the PC was on
};

}  // namespace

std::unique_ptr<WifiRadio> windows_wifi() { return std::make_unique<WindowsWifi>(); }

}  // namespace androdos
