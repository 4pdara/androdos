// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Which paired headphones are connected for sound (art/framework/BLUETOOTH-HOST.md,
// "Sound"). Windows has an audio endpoint for each profile of a paired device
// and says that it is active while the device is connected for it. What the
// endpoint hangs on tells the profile: Windows' driver for A2DP or for HFP.
// An endpoint this does not recognise is left out: no state is guessed.
#include "bluetooth_audio.h"
#include <objbase.h>
#include <mmdeviceapi.h>
#include <devicetopology.h>
#include <atomic>
#include <cwctype>

namespace androdos::bluetooth {
namespace {

constexpr PROPERTYKEY kContainer = {{0x8C7ED206, 0x3F8A, 0x4827, {0xB3, 0xAB, 0xAE, 0x9E, 0x1F, 0xAE, 0xFC, 0x6C}}, 2};  // PKEY_Device_ContainerId

template <typename T>
void release(T*& object) {
    if (object) object->Release();
    object = nullptr;
}

IMMDeviceEnumerator* enumerator() {
    IMMDeviceEnumerator* devices = nullptr;
    return SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(&devices))) ? devices : nullptr;
}

// "{2}.\\?\bthenum#{0000110b-...": the adapter's side of the endpoint.
uint8_t profile_of(IMMDevice* device) {
    IDeviceTopology* topology = nullptr;
    IConnector* connector = nullptr;
    LPWSTR text = nullptr;
    std::wstring other;
    if (SUCCEEDED(device->Activate(__uuidof(IDeviceTopology), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&topology))) &&
        SUCCEEDED(topology->GetConnector(0, &connector)) && SUCCEEDED(connector->GetDeviceIdConnectedTo(&text)) && text) other = text;
    CoTaskMemFree(text);
    release(connector);
    release(topology);
    for (wchar_t& c : other) c = static_cast<wchar_t>(std::towlower(c));
    if (other.find(L"bthenum#{0000110b-") != std::wstring::npos) return kMedia;
    if (other.find(L"bthhfenum#") != std::wstring::npos || other.find(L"bthenum#{0000111e-") != std::wstring::npos) return kCalls;
    return 0;
}

bool container_of(IMMDevice* device, GUID& container) {
    IPropertyStore* properties = nullptr;
    PROPVARIANT value;
    PropVariantInit(&value);
    const bool okay = SUCCEEDED(device->OpenPropertyStore(STGM_READ, &properties)) && SUCCEEDED(properties->GetValue(kContainer, &value)) && value.vt == VT_CLSID && value.puuid;
    if (okay) container = *value.puuid;
    PropVariantClear(&value);
    release(properties);
    return okay;
}

}  // namespace

std::vector<SoundEndpoint> sound_endpoints() {
    std::vector<SoundEndpoint> result;
    IMMDeviceEnumerator* devices = enumerator();
    IMMDeviceCollection* active = nullptr;
    UINT count = 0;
    if (devices && SUCCEEDED(devices->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &active)) && SUCCEEDED(active->GetCount(&count))) {
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* device = nullptr;
            if (FAILED(active->Item(i, &device))) continue;
            SoundEndpoint endpoint;
            endpoint.profile = profile_of(device);
            if (endpoint.profile && container_of(device, endpoint.container)) result.push_back(endpoint);
            release(device);
        }
    }
    release(active);
    release(devices);
    return result;
}

class SoundWatch::Client final : public IMMNotificationClient {
public:
    explicit Client(std::function<void()> changed) : changed_(std::move(changed)) {}
    ULONG STDMETHODCALLTYPE AddRef() override { return ++references_; }
    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG left = --references_;
        if (!left) delete this;
        return left;
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** object) override {
        if (!object) return E_POINTER;
        const bool known = id == __uuidof(IUnknown) || id == __uuidof(IMMNotificationClient);
        *object = known ? this : nullptr;
        if (!known) return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return tell(); }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return tell(); }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return tell(); }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override { return S_OK; }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }

private:
    ~Client() = default;
    HRESULT tell() {
        try { changed_(); } catch (...) {}
        return S_OK;
    }
    const std::function<void()> changed_;
    std::atomic<ULONG> references_{1};
};

SoundWatch::SoundWatch(std::function<void()> changed) : devices_(enumerator()) {
    if (!devices_) return;
    client_ = new Client(std::move(changed));
    if (FAILED(devices_->RegisterEndpointNotificationCallback(client_))) release(client_);
}

SoundWatch::~SoundWatch() {
    if (client_) devices_->UnregisterEndpointNotificationCallback(client_);
    release(client_);
    release(devices_);
}

}  // namespace androdos::bluetooth
