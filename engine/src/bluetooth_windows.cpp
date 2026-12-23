// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows' own Bluetooth for the broker (art/framework/BLUETOOTH-HOST.md):
// Windows.Devices.Bluetooth, .Advertisement and .GenericAttributeProfile in
// the engine's own process. Classic sockets are in bluetooth_rfcomm.cpp, and which
// headphones play is in bluetooth_audio.cpp. They need no package and no window. The threads
// are the session's; the broker keeps the multi-threaded apartment (bluetooth.cpp).
//
// Nothing here logs a device, a name, an address or a value.
#include "bluetooth_windows.h"
#include "bluetooth_ask.h"
#include "bluetooth_audio.h"
#include "bluetooth_rfcomm.h"
#include "bluetooth_sdp.h"
#include <windows.h>
#if defined(_MSC_VER)
#pragma warning(push, 3)
#endif
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.Advertisement.h>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Devices.Bluetooth.Rfcomm.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Devices.Radios.h>
#include <winrt/Windows.Storage.Streams.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <utility>

namespace androdos::bluetooth {
namespace {

namespace foundation = winrt::Windows::Foundation;
namespace ble = winrt::Windows::Devices::Bluetooth;
namespace advertisement = winrt::Windows::Devices::Bluetooth::Advertisement;
namespace gatt = winrt::Windows::Devices::Bluetooth::GenericAttributeProfile;
namespace enumeration = winrt::Windows::Devices::Enumeration;
namespace radios = winrt::Windows::Devices::Radios;
namespace streams = winrt::Windows::Storage::Streams;
using std::chrono::milliseconds;
using std::chrono::seconds;

// A phone looks for devices for 12.8 seconds.
constexpr milliseconds kLooking{12800};
constexpr wchar_t kClassicDevices[] = L"System.Devices.Aep.ProtocolId:=\"{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}\"";
constexpr milliseconds kOperation = seconds(35);  // a device has 30 s to answer (ATT)

// What Windows answers; none when it did not in time or stop was requested.
// Throws what the operation threw.
template <typename Operation>
auto answer(std::stop_token stop, const Operation& operation, milliseconds time = kOperation) {
    struct Wait {
        std::mutex lock;
        std::condition_variable_any changed;
        bool done = false;
    };
    const auto wait = std::make_shared<Wait>();
    operation.Completed([wait](const auto&, foundation::AsyncStatus) {
        const std::lock_guard<std::mutex> hold(wait->lock);
        wait->done = true;
        wait->changed.notify_all();
    });
    std::optional<decltype(operation.GetResults())> result;
    {
        std::unique_lock<std::mutex> hold(wait->lock);
        wait->changed.wait_for(hold, stop, time, [&] { return wait->done; });
        if (!wait->done) {
            hold.unlock();
            operation.Cancel();
            return result;
        }
    }
    result.emplace(operation.GetResults());
    return result;
}

Bytes bytes_of(const streams::IBuffer& buffer) {
    if (!buffer || buffer.Length() == 0) return {};
    Bytes result(buffer.Length());
    streams::DataReader::FromBuffer(buffer).ReadBytes(result);
    return result;
}
streams::IBuffer buffer_of(const Bytes& bytes) {
    const streams::DataWriter writer;
    writer.WriteBytes(bytes);
    return writer.DetachBuffer();
}
Uuid uuid_of(const winrt::guid& id) {
    Uuid result{};
    for (size_t i = 0; i < 4; ++i) result[i] = static_cast<uint8_t>(id.Data1 >> (24 - 8 * i));
    for (size_t i = 0; i < 2; ++i) result[4 + i] = static_cast<uint8_t>(id.Data2 >> (8 - 8 * i));
    for (size_t i = 0; i < 2; ++i) result[6 + i] = static_cast<uint8_t>(id.Data3 >> (8 - 8 * i));
    std::copy(std::begin(id.Data4), std::end(id.Data4), result.begin() + 8);
    return result;
}

uint8_t status_of(gatt::GattCommunicationStatus status, const foundation::IReference<uint8_t>& error, uint8_t denied) {
    switch (status) {
    case gatt::GattCommunicationStatus::Success: return kSuccess;
    case gatt::GattCommunicationStatus::ProtocolError: return error && error.Value() ? error.Value() : kError;
    case gatt::GattCommunicationStatus::AccessDenied: return denied;
    default: return kError;
    }
}
// Some versions of Windows throw what the device answered: 0x8065 and its number.
uint8_t status_of(const winrt::hresult_error& error) {
    const uint32_t code = static_cast<uint32_t>(error.code().value);
    return (code & 0xFFFF0000) == 0x80650000 && (code & 0xFF) ? static_cast<uint8_t>(code & 0xFF) : kError;
}

foundation::IAsyncOperation<ble::BluetoothLEDevice> find(const Address& address) {
    if (address.type == kUnknownType) return ble::BluetoothLEDevice::FromBluetoothAddressAsync(address.value);
    return ble::BluetoothLEDevice::FromBluetoothAddressAsync(address.value, address.type == kRandom ? ble::BluetoothAddressType::Random : ble::BluetoothAddressType::Public);
}

class WindowsScan final : public Scan {
public:
    // Throws winrt::hresult_error when Windows does not start it.
    WindowsScan(bool active, bool extended, std::function<void(Advert)> found, std::function<void()> failed) {
        watcher_.ScanningMode(active ? advertisement::BluetoothLEScanningMode::Active : advertisement::BluetoothLEScanningMode::Passive);
        if (extended) {
            if (const auto newer = watcher_.try_as<advertisement::IBluetoothLEAdvertisementWatcher2>()) newer.AllowExtendedAdvertisements(true);
        }
        received_ = watcher_.Received(winrt::auto_revoke, [found = std::move(found)](const auto&, const advertisement::BluetoothLEAdvertisementReceivedEventArgs& event) {
            try { found(advert_of(event)); } catch (...) {}
        });
        stopped_ = watcher_.Stopped(winrt::auto_revoke, [failed = std::move(failed)](const auto&, const advertisement::BluetoothLEAdvertisementWatcherStoppedEventArgs&) { failed(); });
        watcher_.Start();
    }
    ~WindowsScan() override {
        stopped_.revoke();
        received_.revoke();
        try { watcher_.Stop(); } catch (const winrt::hresult_error&) {}
    }

private:
    static Advert advert_of(const advertisement::BluetoothLEAdvertisementReceivedEventArgs& event) {
        using Type = advertisement::BluetoothLEAdvertisementType;
        Advert a;
        a.address.value = event.BluetoothAddress();
        a.rssi = static_cast<int8_t>(std::clamp<int>(event.RawSignalStrengthInDBm(), -127, 126));
        const Type type = event.AdvertisementType();
        if (type == Type::ConnectableUndirected || type == Type::ConnectableDirected) a.flags = kConnectable;
        if (type == Type::ConnectableUndirected || type == Type::ScannableUndirected) a.flags |= kScannable;
        if (type == Type::ScanResponse) a.flags = kResponse | kScannable;
        if (const auto newer = event.try_as<advertisement::IBluetoothLEAdvertisementReceivedEventArgs2>()) {
            const ble::BluetoothAddressType kind = newer.BluetoothAddressType();
            a.address.type = kind == ble::BluetoothAddressType::Public ? kPublic : kind == ble::BluetoothAddressType::Random ? kRandom : kUnknownType;
            if (newer.IsConnectable()) a.flags |= kConnectable;
            if (newer.IsScannable()) a.flags |= kScannable;
            if (newer.IsScanResponse()) a.flags |= kResponse;
            if (type == Type::Extended) a.flags |= kLong;
            if (const auto power = newer.TransmitPowerLevelInDBm()) a.tx_power = static_cast<int8_t>(std::clamp<int>(power.Value(), -127, 126));
        }
        // What the device sent, put together again: length, type, data.
        for (const auto& section : event.Advertisement().DataSections()) {
            const Bytes data = bytes_of(section.Data());
            if (data.size() > 254 || a.data.size() + data.size() + 2 > 1650) continue;
            a.data.push_back(static_cast<uint8_t>(data.size() + 1));
            a.data.push_back(section.DataType());
            a.data.insert(a.data.end(), data.begin(), data.end());
        }
        if (!a.address.value) throw winrt::hresult_invalid_argument();  // a device that does not say who it is
        return a;
    }
    const advertisement::BluetoothLEAdvertisementWatcher watcher_;
    advertisement::BluetoothLEAdvertisementWatcher::Received_revoker received_;
    advertisement::BluetoothLEAdvertisementWatcher::Stopped_revoker stopped_;
};

class WindowsPeer final : public Peer {
public:
    WindowsPeer(const Address& address, PeerEvents events) : address_(address), events_(std::make_shared<const PeerEvents>(std::move(events))) {}
    ~WindowsPeer() override {
        listening_.clear();
        changed_.revoke();
        services_changed_.revoke();
        size_changed_.revoke();
        try {
            forget();
            if (session_) {
                session_.MaintainConnection(false);
                session_.Close();
            }
            if (device_) device_.Close();  // and Windows ends the connection when nobody else uses it
        } catch (const winrt::hresult_error&) {}
    }

    uint8_t connect(std::stop_token stop) override try {
        const auto device = answer(stop, find(address_));
        if (!device || !*device) return kError;
        const auto session = answer(stop, gatt::GattSession::FromDeviceIdAsync(device->BluetoothDeviceId()));
        if (!session || !*session) return kError;
        device_ = *device;
        session_ = *session;
        changed_ = device_.ConnectionStatusChanged(winrt::auto_revoke, [events = events_](const ble::BluetoothLEDevice& which, const auto&) {
            try { events->link(which.ConnectionStatus() == ble::BluetoothConnectionStatus::Connected); } catch (...) {}
        });
        services_changed_ = device_.GattServicesChanged(winrt::auto_revoke, [events = events_](const auto&, const auto&) {
            try { events->services_changed(); } catch (...) {}
        });
        size_changed_ = session_.MaxPduSizeChanged(winrt::auto_revoke, [events = events_](const gatt::GattSession& which, const auto&) {
            try { events->mtu(which.MaxPduSize()); } catch (...) {}
        });
        if (session_.CanMaintainConnection()) session_.MaintainConnection(true);
        else device_.GetGattServicesAsync(ble::BluetoothCacheMode::Uncached);  // connects for it
        if (device_.ConnectionStatus() == ble::BluetoothConnectionStatus::Connected) events_->link(true);
        return kSuccess;
    } catch (const winrt::hresult_error&) {
        return kError;
    }

    uint16_t mtu() override try {
        return session_ ? std::clamp<uint16_t>(session_.MaxPduSize(), 23, 517) : 23;
    } catch (const winrt::hresult_error&) {
        return 23;
    }

    uint8_t discover(std::stop_token stop, std::vector<Service>& services) override try {
        forget();
        const auto found = answer(stop, device_.GetGattServicesAsync(ble::BluetoothCacheMode::Uncached));
        if (!found) return kError;
        if (const uint8_t status = status_of(found->Status(), found->ProtocolError(), kError)) return status;
        for (const gatt::GattDeviceService& service : found->Services()) {
            if (stop.stop_requested()) return kError;
            services_.push_back(service);
            Service s;
            s.uuid = uuid_of(service.Uuid());
            s.handle = service.AttributeHandle();
            // One that Windows keeps to itself (a keyboard's, say) stays in the list, without what is in it.
            try {
                if (const auto inside = answer(stop, service.GetIncludedServicesAsync(ble::BluetoothCacheMode::Uncached)); inside && inside->Status() == gatt::GattCommunicationStatus::Success)
                    for (const gatt::GattDeviceService& other : inside->Services()) {
                        services_.push_back(other);
                        s.included.push_back({uuid_of(other.Uuid()), other.AttributeHandle()});
                    }
                const auto characteristics = answer(stop, service.GetCharacteristicsAsync(ble::BluetoothCacheMode::Uncached));
                if (!characteristics || characteristics->Status() == gatt::GattCommunicationStatus::Unreachable) return kError;
                if (characteristics->Status() == gatt::GattCommunicationStatus::Success)
                    for (const gatt::GattCharacteristic& characteristic : characteristics->Characteristics()) s.characteristics.push_back(describe(stop, characteristic));
            } catch (const winrt::hresult_error&) {}
            services.push_back(std::move(s));
        }
        return stop.stop_requested() ? kError : kSuccess;
    } catch (const winrt::hresult_error& error) {
        return status_of(error);
    }

    uint8_t read(std::stop_token stop, uint8_t what, uint16_t handle, Bytes& value) override try {
        const auto take = [&](const std::optional<gatt::GattReadResult>& result) {
            if (!result) return kError;
            const uint8_t status = status_of(result->Status(), result->ProtocolError(), kReadNotPermitted);
            if (status == kSuccess) value = bytes_of(result->Value());
            return status;
        };
        if (what == kCharacteristic) {
            const auto found = characteristics_.find(handle);
            return found == characteristics_.end() ? kInvalidHandle : take(answer(stop, found->second.ReadValueAsync(ble::BluetoothCacheMode::Uncached)));
        }
        if (const auto owner = switches_.find(handle); owner != switches_.end()) {
            const auto result = answer(stop, characteristics_.at(owner->second).ReadClientCharacteristicConfigurationDescriptorAsync());
            if (!result) return kError;
            const uint8_t status = status_of(result->Status(), nullptr, kReadNotPermitted);
            if (status == kSuccess) value = {static_cast<uint8_t>(result->ClientCharacteristicConfigurationDescriptor()), 0};
            return status;
        }
        const auto found = descriptors_.find(handle);
        return found == descriptors_.end() ? kInvalidHandle : take(answer(stop, found->second.ReadValueAsync(ble::BluetoothCacheMode::Uncached)));
    } catch (const winrt::hresult_error& error) {
        return status_of(error);
    }

    uint8_t write(std::stop_token stop, uint8_t what, uint16_t handle, uint8_t type, const Bytes& value) override try {
        const auto told = [&](const std::optional<gatt::GattWriteResult>& result) {
            return result ? status_of(result->Status(), result->ProtocolError(), kWriteNotPermitted) : kError;
        };
        if (what == kCharacteristic) {
            const auto found = characteristics_.find(handle);
            if (found == characteristics_.end()) return kInvalidHandle;
            if (type == kSigned) return kNotSupported;  // Windows has no signed writes
            return told(answer(stop, found->second.WriteValueWithResultAsync(buffer_of(value),
                type == kNoResponse ? gatt::GattWriteOption::WriteWithoutResponse : gatt::GattWriteOption::WriteWithResponse)));
        }
        // Windows lets nobody write this descriptor itself.
        if (const auto owner = switches_.find(handle); owner != switches_.end()) {
            using Value = gatt::GattClientCharacteristicConfigurationDescriptorValue;
            if (value.size() != 2) return kNotSupported;
            const Value wanted = value[0] & 1 ? Value::Notify : value[0] & 2 ? Value::Indicate : Value::None;
            return told(answer(stop, characteristics_.at(owner->second).WriteClientCharacteristicConfigurationDescriptorWithResultAsync(wanted)));
        }
        const auto found = descriptors_.find(handle);
        return found == descriptors_.end() ? kInvalidHandle : told(answer(stop, found->second.WriteValueWithResultAsync(buffer_of(value))));
    } catch (const winrt::hresult_error& error) {
        return status_of(error);
    }

    uint8_t notify(uint16_t handle, bool on) override try {
        const auto found = characteristics_.find(handle);
        if (found == characteristics_.end()) return kInvalidHandle;
        if (!on) listening_.erase(handle);
        else if (!listening_.contains(handle))
            listening_[handle] = found->second.ValueChanged(winrt::auto_revoke, [events = events_, handle](const auto&, const gatt::GattValueChangedEventArgs& event) {
                try { events->notified(handle, bytes_of(event.CharacteristicValue())); } catch (...) {}
            });
        return kSuccess;
    } catch (const winrt::hresult_error& error) {
        return status_of(error);
    }

private:
    Characteristic describe(std::stop_token stop, const gatt::GattCharacteristic& characteristic) {
        Characteristic c;
        c.uuid = uuid_of(characteristic.Uuid());
        c.handle = characteristic.AttributeHandle();
        c.properties = static_cast<uint16_t>(characteristic.CharacteristicProperties());
        characteristics_.insert_or_assign(c.handle, characteristic);
        try {
            const auto found = answer(stop, characteristic.GetDescriptorsAsync(ble::BluetoothCacheMode::Uncached));
            if (!found || found->Status() != gatt::GattCommunicationStatus::Success) return c;
            for (const gatt::GattDescriptor& descriptor : found->Descriptors()) {
                const Descriptor d{uuid_of(descriptor.Uuid()), descriptor.AttributeHandle()};
                c.descriptors.push_back(d);
                if (d.uuid == short_uuid(kConfiguration)) switches_[d.handle] = c.handle;
                else descriptors_.insert_or_assign(d.handle, descriptor);
            }
        } catch (const winrt::hresult_error&) {}
        return c;
    }
    void forget() {
        listening_.clear();
        switches_.clear();
        descriptors_.clear();
        characteristics_.clear();
        for (const gatt::GattDeviceService& service : services_) {
            try { service.Close(); } catch (const winrt::hresult_error&) {}
        }
        services_.clear();
    }

    const Address address_;
    const std::shared_ptr<const PeerEvents> events_;  // the handlers have it too
    ble::BluetoothLEDevice device_{nullptr};
    gatt::GattSession session_{nullptr};
    ble::BluetoothLEDevice::ConnectionStatusChanged_revoker changed_;
    ble::BluetoothLEDevice::GattServicesChanged_revoker services_changed_;
    gatt::GattSession::MaxPduSizeChanged_revoker size_changed_;
    std::vector<gatt::GattDeviceService> services_;
    std::map<uint16_t, gatt::GattCharacteristic> characteristics_;
    std::map<uint16_t, gatt::GattDescriptor> descriptors_;
    std::map<uint16_t, uint16_t> switches_;  // kConfiguration's handle -> its characteristic's
    std::map<uint16_t, gatt::GattCharacteristic::ValueChanged_revoker> listening_;
};

// "aa:bb:cc:dd:ee:ff", alone or at the end of Windows' name for a device.
uint64_t address_of(const winrt::hstring& text) {
    if (text.size() < 17) return 0;
    uint64_t value = 0;
    for (const wchar_t c : std::wstring_view(text).substr(text.size() - 17)) {
        if (c == L':') continue;
        const int digit = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : c >= L'A' && c <= L'F' ? c - L'A' + 10 : -1;
        if (digit < 0) return 0;
        value = value << 4 | static_cast<uint64_t>(digit);
    }
    return value <= kMostAddress ? value : 0;
}

// Classic devices as Windows finds them, for the thread that asks about each.
// Shared with Windows' handlers, which may still run when the search is over.
struct Findings {
    std::mutex lock;
    std::condition_variable_any changed;
    std::map<winrt::hstring, enumeration::DeviceInformation> known;
    std::deque<enumeration::DeviceInformation> fresh;
    void add(const enumeration::DeviceInformation& device) {
        const std::lock_guard<std::mutex> hold(lock);
        if (known.size() > 2000) return;
        known.insert_or_assign(device.Id(), device);
        fresh.push_back(device);
        changed.notify_all();
    }
    void update(const enumeration::DeviceInformationUpdate& change) {
        const std::lock_guard<std::mutex> hold(lock);
        const auto found = known.find(change.Id());
        if (found == known.end()) return;
        const winrt::hstring name = found->second.Name();
        const bool was_nearby = nearby(found->second);
        found->second.Update(change);
        // A stronger or weaker signal alone is no news.
        if ((found->second.Name() == name && nearby(found->second) == was_nearby) || fresh.size() > 2000) return;
        fresh.push_back(found->second);
        changed.notify_all();
    }
    // Windows also lists what is paired and far away.
    static bool nearby(const enumeration::DeviceInformation& device) {
        const auto yes = [&](const wchar_t* name) { return device.Properties().TryLookup(name).try_as<bool>().value_or(false); };
        return !device.Pairing().IsPaired() || yes(L"System.Devices.Aep.IsPresent") || yes(L"System.Devices.Aep.IsConnected");
    }
};

class WindowsRadio final : public Radio {
public:
    explicit WindowsRadio(const std::filesystem::path& home) : questions_(home) {}

    Facts facts() override {
        const std::lock_guard<std::mutex> hold(lock_);
        Facts now;
        try {
            // A radio in a plug may come and go; without one Windows is asked anew.
            if (!radio_) {
                const auto adapter = answer({}, ble::BluetoothAdapter::GetDefaultAsync(), seconds(2));
                if (!adapter || !*adapter) return now;
                const auto radio = answer({}, adapter->GetRadioAsync(), seconds(2));
                if (!radio || !*radio) return now;
                features_ = static_cast<uint8_t>((adapter->IsLowEnergySupported() && adapter->IsCentralRoleSupported() ? kLowEnergy : 0) | (adapter->IsClassicSupported() ? kClassic : 0));
                if (const auto newer = adapter->try_as<ble::IBluetoothAdapter3>(); newer && newer.IsExtendedAdvertisingSupported()) features_ |= kExtended;
                radio_ = *radio;
                state_changed_ = radio_.StateChanged(winrt::auto_revoke, [changed = changed_](const auto&, const auto&) {
                    try { if (changed) changed(); } catch (...) {}
                });
            }
            now.state = radio_.State() == radios::RadioState::On ? kOn : kOff;
            now.features = features_;
        } catch (const winrt::hresult_error&) {
            now = {};
            radio_ = nullptr;
        }
        return now;
    }
    void watch(std::function<void()> changed) override {
        const std::lock_guard<std::mutex> hold(lock_);
        changed_ = std::move(changed);
    }
    std::unique_ptr<Scan> scan(bool active, bool extended, std::function<void(Advert)> found, std::function<void()> failed) override try {
        return std::make_unique<WindowsScan>(active, extended, std::move(found), std::move(failed));
    } catch (const winrt::hresult_error&) {
        return nullptr;
    }
    std::unique_ptr<Peer> peer(const Address& address, PeerEvents events) override { return std::make_unique<WindowsPeer>(address, std::move(events)); }

    std::vector<BondedDevice> bonded(std::stop_token stop) override {
        std::map<uint64_t, BondedDevice> found;
        const auto add = [&](const winrt::hstring& selector, uint8_t kind) {
            try {
                const auto devices = answer(stop, enumeration::DeviceInformation::FindAllAsync(selector, {L"System.Devices.Aep.DeviceAddress", L"System.Devices.Aep.Bluetooth.Le.AddressType"}));
                if (!devices) return;
                for (const enumeration::DeviceInformation& device : *devices) {
                    const auto properties = device.Properties();
                    const auto text = properties.TryLookup(L"System.Devices.Aep.DeviceAddress").try_as<winrt::hstring>();
                    const uint64_t address = text && address_of(*text) ? address_of(*text) : address_of(device.Id());
                    if (!address) continue;
                    BondedDevice& entry = found[address];
                    entry.kind = entry.address.value ? kBoth : kind;
                    entry.address = {address, kind == kClassicOnly ? kPublic : kUnknownType};
                    if (const auto type = properties.TryLookup(L"System.Devices.Aep.Bluetooth.Le.AddressType").try_as<uint8_t>(); kind != kClassicOnly && type && *type <= kRandom) entry.address.type = *type;
                    if (entry.name.empty()) entry.name = winrt::to_string(device.Name());
                }
            } catch (const winrt::hresult_error&) {}
        };
        try {
            add(ble::BluetoothDevice::GetDeviceSelectorFromPairingState(true), kClassicOnly);
            add(ble::BluetoothLEDevice::GetDeviceSelectorFromPairingState(true), kLowEnergyOnly);
        } catch (const winrt::hresult_error&) {}
        std::vector<BondedDevice> result;
        for (auto& [address, device] : found) result.push_back(std::move(device));
        return result;
    }

    bool pair(std::stop_token stop, const Address& address) override {
        const std::lock_guard<std::mutex> one(asking_);
        try {
            enumeration::DeviceInformation device{nullptr};
            if (address.type != kClassicType) {
                if (const auto low = answer(stop, find(address)); low && *low) device = (*low).DeviceInformation();
            }
            if (!device && (address.type == kClassicType || address.type == kUnknownType)) {
                if (const auto classic = answer(stop, ble::BluetoothDevice::FromBluetoothAddressAsync(address.value)); classic && *classic) device = (*classic).DeviceInformation();
            }
            if (!device) return false;
            const auto pairing = device.Pairing();
            if (pairing.IsPaired()) return true;
            const std::wstring name(device.Name());
            return pairing.CanPair() && questions_.pairing(stop, name) && ceremony(stop, pairing.Custom(), name);
        } catch (const winrt::hresult_error&) {
            return false;
        }
    }

    bool paired(std::stop_token stop, const Address& address) override try {
        const auto device = answer(stop, ble::BluetoothDevice::FromBluetoothAddressAsync(address.value));
        return device && *device && (*device).DeviceInformation().Pairing().IsPaired();
    } catch (const winrt::hresult_error&) {
        return false;
    }

    bool look(std::stop_token stop, const std::function<void(ClassicDevice)>& found) override try {
        const auto findings = std::make_shared<Findings>();
        const auto watcher = enumeration::DeviceInformation::CreateWatcher(kClassicDevices,
            {L"System.Devices.Aep.DeviceAddress", L"System.Devices.Aep.SignalStrength", L"System.Devices.Aep.IsPresent", L"System.Devices.Aep.IsConnected"},
            enumeration::DeviceInformationKind::AssociationEndpoint);
        const auto added = watcher.Added(winrt::auto_revoke, [findings](const auto&, const enumeration::DeviceInformation& device) {
            try { findings->add(device); } catch (...) {}
        });
        const auto updated = watcher.Updated(winrt::auto_revoke, [findings](const auto&, const enumeration::DeviceInformationUpdate& update) {
            try { findings->update(update); } catch (...) {}
        });
        // Without these two Windows leaves out later changes.
        const auto removed = watcher.Removed(winrt::auto_revoke, [](const auto&, const auto&) {});
        const auto completed = watcher.EnumerationCompleted(winrt::auto_revoke, [](const auto&, const auto&) {});
        watcher.Start();
        const auto until = std::chrono::steady_clock::now() + kLooking;
        for (;;) {
            enumeration::DeviceInformation device{nullptr};
            {
                std::unique_lock<std::mutex> hold(findings->lock);
                if (!findings->changed.wait_until(hold, stop, until, [&] { return !findings->fresh.empty(); }) || stop.stop_requested()) break;
                device = findings->fresh.front();
                findings->fresh.pop_front();
            }
            if (std::chrono::steady_clock::now() >= until) break;
            try {
                ClassicDevice d;
                if (!Findings::nearby(device)) continue;
                const auto properties = device.Properties();
                if (const auto text = properties.TryLookup(L"System.Devices.Aep.DeviceAddress").try_as<winrt::hstring>()) d.address = address_of(*text);
                if (!d.address) d.address = address_of(device.Id());
                if (const auto strength = properties.TryLookup(L"System.Devices.Aep.SignalStrength").try_as<int32_t>()) d.rssi = static_cast<int8_t>(std::clamp<int32_t>(*strength, -127, 126));
                d.name = winrt::to_string(device.Name());
                if (const auto open = answer(stop, ble::BluetoothDevice::FromIdAsync(device.Id()), seconds(2)); open && *open) d.device_class = (*open).ClassOfDevice().RawValue();
                found(std::move(d));
            } catch (const winrt::hresult_error&) {}
        }
        watcher.Stop();
        return true;
    } catch (const winrt::hresult_error&) {
        return false;
    }

    bool details(std::stop_token stop, const Address& address, bool fresh, uint32_t& device_class, std::vector<Uuid>& uuids) override try {
        const auto found = answer(stop, ble::BluetoothDevice::FromBluetoothAddressAsync(address.value));
        if (!found || !*found) return false;
        const ble::BluetoothDevice device = *found;
        device_class = device.ClassOfDevice().RawValue();
        const auto add = [&](const Uuid& uuid) {
            if (std::find(uuids.begin(), uuids.end(), uuid) == uuids.end()) uuids.push_back(uuid);
        };
        // Asking for its RFCOMM services makes Windows read all of the device's records.
        const auto services = answer(stop, device.GetRfcommServicesAsync(fresh ? ble::BluetoothCacheMode::Uncached : ble::BluetoothCacheMode::Cached));
        const bool answered = services && services->Error() == ble::BluetoothError::Success;
        for (const streams::IBuffer& record : device.SdpRecords())
            for (const Uuid& uuid : service_classes(bytes_of(record))) add(uuid);
        if (answered)
            for (const auto& service : services->Services()) add(uuid_of(service.ServiceId().Uuid()));
        return fresh ? answered : !uuids.empty();
    } catch (const winrt::hresult_error&) {
        return false;
    }

    std::vector<AudioDevice> audio(std::stop_token stop) override {
        std::vector<AudioDevice> result;
        const std::vector<SoundEndpoint> endpoints = sound_endpoints();
        if (endpoints.empty()) return result;
        try {
            const auto devices = answer(stop, enumeration::DeviceInformation::FindAllAsync(ble::BluetoothDevice::GetDeviceSelectorFromPairingState(true),
                {L"System.Devices.Aep.DeviceAddress", L"System.Devices.Aep.ContainerId", L"System.Devices.Aep.IsConnected"}));
            if (!devices) return result;
            for (const enumeration::DeviceInformation& device : *devices) {
                const auto properties = device.Properties();
                const auto container = properties.TryLookup(L"System.Devices.Aep.ContainerId").try_as<winrt::guid>();
                if (!container || !properties.TryLookup(L"System.Devices.Aep.IsConnected").try_as<bool>().value_or(true)) continue;
                AudioDevice entry;
                const auto text = properties.TryLookup(L"System.Devices.Aep.DeviceAddress").try_as<winrt::hstring>();
                entry.address = text && address_of(*text) ? address_of(*text) : address_of(device.Id());
                for (const SoundEndpoint& endpoint : endpoints)
                    if (winrt::guid(endpoint.container) == *container) entry.profiles |= endpoint.profile;
                if (entry.address && entry.profiles) result.push_back(entry);
            }
        } catch (const winrt::hresult_error&) {}
        return result;
    }
    void watch_audio(std::function<void()> changed) override { sound_.emplace(std::move(changed)); }

    std::unique_ptr<Stream> stream(uint64_t address, const Uuid& service, uint8_t channel, bool secure) override { return windows_stream(address, service, channel, secure); }

    bool turn_on(std::stop_token stop) override {
        const std::lock_guard<std::mutex> one(asking_);
        const State before = facts().state;
        if (before != kOff) return before == kOn;
        if (!questions_.turning_on(stop)) return false;
        try {
            const auto allowed = answer(stop, radios::Radio::RequestAccessAsync());
            radios::Radio radio{nullptr};
            {
                const std::lock_guard<std::mutex> hold(lock_);
                radio = radio_;
            }
            if (!radio || !allowed || *allowed != radios::RadioAccessStatus::Allowed) return false;
            const auto set = answer(stop, radio.SetStateAsync(radios::RadioState::On));
            if (!set || *set != radios::RadioAccessStatus::Allowed) return false;
            for (int i = 0; i < 50 && !stop.stop_requested() && radio.State() != radios::RadioState::On; ++i) Sleep(100);
            return radio.State() == radios::RadioState::On;
        } catch (const winrt::hresult_error&) {
            return false;
        }
    }

private:
    // The user said Yes; now what the device wants to have shown, compared or typed.
    bool ceremony(std::stop_token stop, const enumeration::DeviceInformationCustomPairing& pairing, const std::wstring& name) {
        struct Step {
            std::mutex lock;
            std::condition_variable_any changed;
            std::atomic<bool> over{false};
            enumeration::DevicePairingRequestedEventArgs request{nullptr};
            foundation::Deferral deferral{nullptr};
        };
        using Kinds = enumeration::DevicePairingKinds;
        const auto step = std::make_shared<Step>();
        const auto requested = pairing.PairingRequested(winrt::auto_revoke, [step](const auto&, const enumeration::DevicePairingRequestedEventArgs& request) {
            const std::lock_guard<std::mutex> hold(step->lock);
            step->request = request;
            step->deferral = request.GetDeferral();
            step->changed.notify_all();
        });
        const auto operation = pairing.PairAsync(Kinds::ConfirmOnly | Kinds::DisplayPin | Kinds::ProvidePin | Kinds::ConfirmPinMatch);
        operation.Completed([step](const auto&, foundation::AsyncStatus) {
            const std::lock_guard<std::mutex> hold(step->lock);
            step->over = true;
            step->changed.notify_all();
        });
        while (!step->over) {
            enumeration::DevicePairingRequestedEventArgs request{nullptr};
            foundation::Deferral deferral{nullptr};
            {
                std::unique_lock<std::mutex> hold(step->lock);
                step->changed.wait(hold, stop, [&] { return step->over || step->request; });
                std::swap(request, step->request);
                std::swap(deferral, step->deferral);
            }
            if (stop.stop_requested()) {
                if (deferral) deferral.Complete();
                operation.Cancel();
                return false;
            }
            if (!request) continue;
            const std::wstring code(request.Pin());
            switch (request.PairingKind()) {
            case Kinds::ConfirmOnly: request.Accept(); break;
            case Kinds::DisplayPin:
                request.Accept();
                deferral.Complete();
                deferral = nullptr;
                questions_.show_code(stop, step->over, name, code);
                break;
            case Kinds::ConfirmPinMatch:
                if (questions_.same_code(stop, step->over, name, code)) request.Accept();
                break;
            case Kinds::ProvidePin:
                if (const auto typed = questions_.code(stop, step->over, name)) request.Accept(*typed);
                break;
            default: break;
            }
            if (deferral) deferral.Complete();
        }
        const auto status = operation.GetResults().Status();
        return status == enumeration::DevicePairingResultStatus::Paired || status == enumeration::DevicePairingResultStatus::AlreadyPaired;
    }

    std::mutex lock_, asking_;
    radios::Radio radio_{nullptr};
    radios::Radio::StateChanged_revoker state_changed_;
    std::function<void()> changed_;
    uint8_t features_ = 0;
    Questions questions_;
    std::optional<SoundWatch> sound_;
};

}  // namespace

std::unique_ptr<Radio> windows_radio(const std::filesystem::path& home) { return std::make_unique<WindowsRadio>(home); }

}  // namespace androdos::bluetooth
