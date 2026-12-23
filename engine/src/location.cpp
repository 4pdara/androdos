// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The PC's location for an app (art/framework/LOCATION-HOST.md), outside the
// AppContainer: Windows.Devices.Geolocation in the engine's own process.
//
// Every byte of a command comes from the app and is not trusted: it is a
// record of 16 bytes with a few possible values (location_wire.h), and
// anything else ends the service. Only the last command counts, so the app
// cannot make a queue. The user's decision is read before Windows' location
// is opened and again before every position is sent.
//
// No position is written to the log, only states and counts.
//
// Windows.Devices.Geolocation needs no package and no window: the server
// thread is in the multi-threaded apartment, where the events arrive on
// Windows' own threads. An unpackaged program gets positions when location is
// on in Windows' settings and desktop apps may use it.
#include "location.h"
#include "device_access.h"
#if defined(_MSC_VER)
#pragma warning(push, 3)
#endif
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Devices.Geolocation.h>
#include <winrt/Windows.Security.Authorization.AppCapabilityAccess.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
#include <algorithm>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <syncstream>
#include <utility>

namespace androdos {
namespace wire = location_wire;
namespace geo = winrt::Windows::Devices::Geolocation;
namespace capability = winrt::Windows::Security::Authorization::AppCapabilityAccess;

// What reaches the server thread from the app and from Windows; only the
// newest of each is kept. Windows' events may still run while a source
// closes, so they share it.
struct LocationInbox {
    std::mutex lock;
    HANDLE wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    bool query = false, commanded = false;
    wire::Command command{};
    std::optional<wire::Record> fix;
    std::optional<wire::State> state;
    ~LocationInbox() { if (wake) CloseHandle(wake); }
    void put(const wire::Command& c) {
        std::lock_guard<std::mutex> hold(lock);
        if (c.verb == wire::kQuery) query = true;
        else { command = c; commanded = true; }
        SetEvent(wake);
    }
    void put(const wire::Record& r) {
        std::lock_guard<std::mutex> hold(lock);
        fix = r;
        SetEvent(wake);
    }
    void put(wire::State s) {
        std::lock_guard<std::mutex> hold(lock);
        state = s;
        SetEvent(wake);
    }
};

// Positions while it exists.
class LocationSource {
public:
    virtual ~LocationSource() = default;
    // One position now, when none came for a while (a PC that does not move).
    virtual void refresh() = 0;
};

namespace {

enum class TestMode { None, Positions, Off };

// ANDRODOS_LOCATION_TEST, read from the engine's own environment: 1 for the
// known positions of location_wire.h, off for a PC whose location is turned
// off. It replaces Windows, never the user's decision.
TestMode test_mode() {
    wchar_t text[8]{};
    const DWORD length = GetEnvironmentVariableW(L"ANDRODOS_LOCATION_TEST", text, 8);
    const std::wstring value = length > 0 && length < 8 ? std::wstring(text, length) : std::wstring();
    return value == L"1" ? TestMode::Positions : value == L"off" ? TestMode::Off : TestMode::None;
}

int64_t unix_now() {
    FILETIME time{};
    GetSystemTimeAsFileTime(&time);
    return static_cast<int64_t>((static_cast<uint64_t>(time.dwHighDateTime) << 32) | time.dwLowDateTime) / 10000 - 11644473600000;
}

const char* name(wire::State state) {
    return state == wire::kOn ? "on" : state == wire::kOff ? "off" : state == wire::kUnavailable ? "unavailable" : "refused";
}

wire::Source source_of(geo::PositionSource source) {
    switch (source) {
        case geo::PositionSource::Satellite: return wire::kSatellite;
        case geo::PositionSource::WiFi: return wire::kWifi;
        case geo::PositionSource::Cellular: return wire::kCellular;
        case geo::PositionSource::IPAddress: return wire::kAddress;
        case geo::PositionSource::Default: return wire::kDefault;
        case geo::PositionSource::Obfuscated: return wire::kBlurred;
        default: return wire::kUnknown;
    }
}

// A position as Windows gives it; none when it is not one.
std::optional<wire::Record> record_of(const geo::Geocoordinate& at) {
    const auto place = at.Point().Position();
    const int64_t measured = winrt::clock::to_file_time(at.Timestamp()).value / 10000 - 11644473600000;
    wire::Record r = wire::fix_record(source_of(at.PositionSource()), measured, place.Latitude, place.Longitude, at.Accuracy());
    const auto keep = [&r](const auto& reference, double& field, uint32_t bit, double low, double high) {
        if (!reference || !wire::within(reference.Value(), low, high)) return;
        field = reference.Value();
        r.fields |= bit;
    };
    keep(at.Speed(), r.speed, wire::kSpeed, 0, 100000);
    keep(at.Heading(), r.bearing, wire::kBearing, 0, 360);
    // Point's altitude is 0 when Windows has none; its accuracy tells.
    const auto reference = at.Point().AltitudeReferenceSystem();
    uint32_t kind = 0;
    if (reference == geo::AltitudeReferenceSystem::Ellipsoid) kind = wire::kAltitude;
    if (reference == geo::AltitudeReferenceSystem::Geoid) kind = wire::kSeaLevelAltitude;
    if (kind && at.AltitudeAccuracy() && wire::within(place.Altitude, -20000, 100000)) {
        r.altitude = place.Altitude;
        r.fields |= kind;
        keep(at.AltitudeAccuracy(), r.altitude_accuracy, wire::kAltitudeAccuracy, 0, 1000000);
    }
    if (!wire::valid(r)) return std::nullopt;
    return r;
}

wire::State state_of(geo::PositionStatus status) {
    return status == geo::PositionStatus::Disabled ? wire::kOff : status == geo::PositionStatus::NotAvailable ? wire::kUnavailable : wire::kOn;
}

// Whether location is on, without opening it and without a question of
// Windows. On when Windows does not say (before Windows 10 1903).
wire::State switch_state() {
    try {
        const auto status = capability::AppCapability::Create(L"location").CheckAccess();
        return status == capability::AppCapabilityAccessStatus::DeniedBySystem || status == capability::AppCapabilityAccessStatus::DeniedByUser ? wire::kOff
                                                                                                                                        : wire::kOn;
    } catch (const winrt::hresult_error&) {
        return wire::kOn;
    }
}

class WindowsLocation final : public LocationSource {
public:
    // Throws winrt::hresult_error where Windows has no location service.
    WindowsLocation(std::shared_ptr<LocationInbox> inbox, uint32_t interval_ms, bool precise) : inbox_(std::move(inbox)) {
        locator_.DesiredAccuracy(precise ? geo::PositionAccuracy::High : geo::PositionAccuracy::Default);
        locator_.ReportInterval(interval_ms);
        status_ = locator_.StatusChanged(winrt::auto_revoke, [inbox = inbox_](const geo::Geolocator&, const geo::StatusChangedEventArgs& event) {
            try { inbox->put(state_of(event.Status())); } catch (...) {}
        });
        position_ = locator_.PositionChanged(winrt::auto_revoke, [inbox = inbox_](const geo::Geolocator&, const geo::PositionChangedEventArgs& event) {
            deliver(*inbox, event.Position());
        });
    }
    void refresh() override {
        try {
            locator_.GetGeopositionAsync().Completed([inbox = inbox_](const auto& operation, winrt::Windows::Foundation::AsyncStatus status) {
                try {
                    if (status == winrt::Windows::Foundation::AsyncStatus::Completed) deliver(*inbox, operation.GetResults());
                } catch (...) {}
            });
        } catch (const winrt::hresult_error&) {}  // the status event tells
    }

private:
    static void deliver(LocationInbox& inbox, const geo::Geoposition& position) {
        try {
            if (const auto record = record_of(position.Coordinate())) inbox.put(*record);
        } catch (...) {}
    }
    std::shared_ptr<LocationInbox> inbox_;
    geo::Geolocator locator_;
    geo::Geolocator::StatusChanged_revoker status_;
    geo::Geolocator::PositionChanged_revoker position_;
};

class TestLocation final : public LocationSource {
public:
    TestLocation(std::shared_ptr<LocationInbox> inbox, uint32_t interval_ms, uint32_t& count) : stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
        thread_ = std::thread([this, inbox = std::move(inbox), interval_ms, &count] {
            do inbox->put(wire::test_fix(count++, unix_now()));
            while (WaitForSingleObject(stop_, interval_ms) == WAIT_TIMEOUT);
        });
    }
    ~TestLocation() override {
        SetEvent(stop_);
        thread_.join();
        CloseHandle(stop_);
    }
    void refresh() override {}

private:
    HANDLE stop_;
    std::thread thread_;
};

}  // namespace

LocationBroker::LocationBroker(std::filesystem::path home) : home_(std::move(home)), inbox_(std::make_shared<LocationInbox>()) {
    HANDLE their_commands = nullptr, their_records = nullptr;
    const bool made = inbox_->wake && CreatePipe(&commands_, &their_commands, nullptr, 0) && CreatePipe(&their_records, &records_, nullptr, 0) &&
        DuplicateHandle(GetCurrentProcess(), their_commands, GetCurrentProcess(), &child_commands_, 0, TRUE, DUPLICATE_SAME_ACCESS) &&
        DuplicateHandle(GetCurrentProcess(), their_records, GetCurrentProcess(), &child_records_, 0, TRUE, DUPLICATE_SAME_ACCESS);
    const DWORD error = GetLastError();
    for (HANDLE h : {their_commands, their_records})
        if (h) CloseHandle(h);
    if (made) return;
    for (HANDLE h : {commands_, records_, child_commands_, child_records_})
        if (h) CloseHandle(h);
    throw std::runtime_error("Location pipes: " + std::to_string(error));
}

LocationBroker::~LocationBroker() {
    finish();
    if (reader_.joinable() || server_.joinable()) return;  // a thread that would not stop still uses the handles
    for (HANDLE h : {commands_, records_, child_commands_, child_records_})
        if (h) CloseHandle(h);
}

std::vector<std::wstring> LocationBroker::environment() const {
    return {L"ANDRODOS_LOCATION=" + std::to_wstring(reinterpret_cast<uintptr_t>(child_commands_)) + L"," +
            std::to_wstring(reinterpret_cast<uintptr_t>(child_records_))};
}

void LocationBroker::start() {
    CloseHandle(child_commands_);
    CloseHandle(child_records_);
    child_commands_ = child_records_ = nullptr;
    server_ = std::thread([this] { serve(); });
    reader_ = std::thread([this] { read_commands(); });
}

void LocationBroker::finish() {
    if (finished_.exchange(true)) return;
    SetEvent(inbox_->wake);
    for (std::thread* thread : {&reader_, &server_}) {
        if (!thread->joinable()) continue;
        // The app is gone, so its ends of the pipes are closed and a wait on them ends.
        const HANDLE handle = reinterpret_cast<HANDLE>(thread->native_handle());
        for (int attempt = 0; attempt < 100 && WaitForSingleObject(handle, 50) == WAIT_TIMEOUT; ++attempt) {
            CancelSynchronousIo(handle);
            SetEvent(inbox_->wake);
        }
        if (WaitForSingleObject(handle, 0) == WAIT_OBJECT_0) thread->join();
        else std::osyncstream(std::cerr) << "ANDRODOS_LOCATION stop=late\n";
    }
}

void LocationBroker::read_commands() {
    wire::Command command{};
    DWORD have = 0, count = 0;
    while (!finished_ && ReadFile(commands_, reinterpret_cast<char*>(&command) + have, static_cast<DWORD>(sizeof(command)) - have, &count, nullptr) && count) {
        have += count;
        if (have < sizeof(command)) continue;
        have = 0;
        if (!wire::valid(command)) {
            std::osyncstream(std::cerr) << "ANDRODOS_LOCATION stopped reason=command\n";
            break;
        }
        inbox_->put(command);
    }
    // The app is gone or not to be trusted: whatever is open closes.
    inbox_->put(wire::command(wire::kStop));
}

bool LocationBroker::write(const wire::Record& record) {
    DWORD count = 0;
    return WriteFile(records_, &record, sizeof(record), &count, nullptr) && count == sizeof(record);
}

void LocationBroker::serve() {
    bool apartment = false;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        apartment = true;
    } catch (const winrt::hresult_error&) {}
    const TestMode test = test_mode();
    std::unique_ptr<LocationSource> source;
    wire::State state = wire::kOn, logged = {};
    ULONGLONG last = 0;      // when a position last came
    uint32_t interval = 0;   // of the open source
    uint32_t positions = 0;  // of the test source, over all its openings
    unsigned long long sent = 0;
    const auto close_source = [&](const char* why) {
        if (!source) return;
        source.reset();
        std::osyncstream(std::cerr) << "ANDRODOS_LOCATION closed reason=" << why << " positions=" << sent << "\n";
    };
    const auto tell = [&](wire::State now) {
        state = now;
        if (logged != now) std::osyncstream(std::cerr) << "ANDRODOS_LOCATION state=" << name(now) << "\n";
        logged = now;
        return write(wire::state_record(now));
    };
    // Windows asks the user itself where it wants to (Windows 11 24H2), so
    // this may take as long as they do.
    const auto let_in = [&] {
        auto asked = geo::Geolocator::RequestAccessAsync();
        while (!finished_ && asked.Status() == winrt::Windows::Foundation::AsyncStatus::Started) Sleep(50);
        if (finished_) {
            asked.Cancel();
            return false;
        }
        return asked.GetResults() != geo::GeolocationAccessStatus::Denied;
    };
    // What the last opening found instead of a source, and what the switch said
    // then: the two can differ, and then the opening is right until the switch turns.
    std::optional<std::pair<wire::State, wire::State>> closed;
    const auto located = [&] {
        const wire::State now = switch_state();
        if (closed && closed->second != now) closed.reset();
        return closed ? closed->first : now;
    };
    bool working = true;
    while (working && !finished_) {
        // A PC that does not move may give no new position; an app that
        // follows the location expects one from time to time.
        const DWORD quiet = std::max<DWORD>(interval, 10000);
        const DWORD waited = WaitForSingleObject(inbox_->wake, source ? quiet : INFINITE);
        if (finished_) break;
        if (waited == WAIT_TIMEOUT || (source && GetTickCount64() - last >= quiet)) {
            last = GetTickCount64();
            if (source) source->refresh();
        }
        bool query = false, commanded = false;
        wire::Command command{};
        std::optional<wire::Record> fix;
        std::optional<wire::State> changed;
        {
            std::lock_guard<std::mutex> hold(inbox_->lock);
            query = std::exchange(inbox_->query, false);
            commanded = std::exchange(inbox_->commanded, false);
            command = inbox_->command;
            fix.swap(inbox_->fix);
            changed.swap(inbox_->state);
        }
        if (changed && source) working = tell(*changed);
        if (fix && source) {
            last = GetTickCount64();
            if (!device_usable(home_, Device::Location, true)) {
                close_source("refused");
                working = tell(wire::kRefused);
            } else {
                fix->age_ms = std::clamp<int64_t>(unix_now() - fix->unix_ms, 0, 366LL * 24 * 60 * 60 * 1000);
                if (state != wire::kOn) working = tell(wire::kOn);
                if (wire::valid(*fix)) {
                    working = working && write(*fix);
                    ++sent;
                }
            }
        }
        if (query && working) {
            working = tell(test == TestMode::Off ? wire::kOff : test == TestMode::Positions ? wire::kOn : source ? state : located());
        }
        if (!commanded || !working) continue;
        if (command.verb == wire::kStop) {
            close_source("stopped");
            continue;
        }
        // Listen: opened anew, also with the same values, so that a first position comes at once.
        const bool in_use = source != nullptr;
        source.reset();
        {
            std::lock_guard<std::mutex> hold(inbox_->lock);
            inbox_->fix.reset();  // of the one before
            inbox_->state.reset();
        }
        if (!device_usable(home_, Device::Location, in_use)) {
            working = tell(wire::kRefused);
            continue;
        }
        wire::State opened = wire::kOn;
        try {
            if (test == TestMode::Positions) source = std::make_unique<TestLocation>(inbox_, command.interval_ms, positions);
            else if (test == TestMode::Off || !let_in()) opened = wire::kOff;
            else source = std::make_unique<WindowsLocation>(inbox_, command.interval_ms, command.precise != 0);
        } catch (const winrt::hresult_error& error) {
            std::osyncstream(std::cerr) << "ANDRODOS_LOCATION open failed hresult=0x" << std::hex << static_cast<uint32_t>(error.code().value) << std::dec << "\n";
            opened = error.code() == winrt::hresult(E_ACCESSDENIED) ? wire::kOff : wire::kUnavailable;
        }
        if (finished_) break;
        closed.reset();
        if (!source && test == TestMode::None) closed.emplace(opened, switch_state());
        if (source) {
            interval = command.interval_ms;
            last = GetTickCount64();
            // As every line here, one write: the app's process writes to the same stream.
            std::osyncstream(std::cerr) << "ANDRODOS_LOCATION open source=" << (test == TestMode::None ? "windows" : "test") << " interval_ms=" << interval
                                        << " precise=" << command.precise << "\n";
        }
        working = tell(opened);
        // An app that asks again and again does not make Windows open its location as fast.
        Sleep(50);
    }
    close_source(finished_ ? "ended" : "failed");
    if (apartment) winrt::uninit_apartment();
}

}  // namespace androdos
