// SPDX-License-Identifier: Apache-2.0
// The Bluetooth broker without Windows (engine/src/bluetooth_session.cpp) over
// the simulated device: frames, limits, the user's decision and its end.
#include "../src/bluetooth_sdp.h"
#include "../src/bluetooth_session.h"
#include <algorithm>
#include <cstdio>
#include <random>

using namespace androdos::bluetooth;
using std::chrono::milliseconds;
using std::chrono::seconds;

namespace {

int failures = 0;
void expect(bool ok, const char* what) {
    if (!ok) { std::printf("FAILED %s\n", what); ++failures; }
}

struct Event {
    Head head{};
    Bytes payload;
};

Bytes frame(const Bytes& bytes) { return Bytes(bytes.begin() + sizeof(Head), bytes.end()); }
Head head_of(const Bytes& bytes) {
    Head h{};
    std::memcpy(&h, bytes.data(), sizeof(h));
    return h;
}

// An app at the other end.
class App {
public:
    explicit App(State radio = kOn, bool allow = true, SessionLimits limits = {}) : allowed(allow) {
        SessionHooks hooks;
        hooks.open = [this, radio] { ++opened; return simulated_radio(radio); };
        hooks.allowed = [this] { return allowed.load(); };
        hooks.write = [this](const Bytes& bytes) {
            std::unique_lock<std::mutex> hold(lock_);
            changed_.wait(hold, [this] { return reads || gone; });
            if (gone) return false;
            events_.push_back({head_of(bytes), frame(bytes)});
            valid = valid && valid_event(events_.back().head) && events_.back().head.size == events_.back().payload.size();
            changed_.notify_all();
            return true;
        };
        hooks.written = [this] { over = true; };
        hooks.log = [this](const std::string& line) {
            const std::lock_guard<std::mutex> hold(lock_);
            lines.push_back(line);
        };
        session = std::make_unique<Session>(std::move(hooks), limits);
        session->start();
    }
    ~App() { if (session) end(); }
    bool end() {
        {
            const std::lock_guard<std::mutex> hold(lock_);
            gone = true;
            changed_.notify_all();
        }
        const auto before = std::chrono::steady_clock::now();
        const bool ended = session->finish();
        expect(ended && std::chrono::steady_clock::now() - before < seconds(2), "ends soon");
        if (ended) session.reset();
        return ended;
    }
    bool send(Writer& w) {
        const Bytes bytes = w.take();
        return session->command(head_of(bytes), frame(bytes));
    }
    bool send(Writer&& w) { return send(w); }
    // The next event of a kind (for a connection), those before it thrown away.
    bool next(uint32_t kind, uint32_t id, Bytes& payload, milliseconds time = seconds(3)) {
        std::unique_lock<std::mutex> hold(lock_);
        const auto found = [&] {
            return std::find_if(events_.begin(), events_.end(), [&](const Event& e) { return e.head.verb == kind && e.head.id == id; });
        };
        if (!changed_.wait_for(hold, time, [&] { return found() != events_.end(); })) return false;
        const auto at = found();
        payload = std::move(at->payload);
        events_.erase(events_.begin(), at + 1);
        return true;
    }
    bool next(uint32_t kind, uint32_t id = 0) {
        Bytes ignored;
        return next(kind, id, ignored);
    }
    void forget() {
        const std::lock_guard<std::mutex> hold(lock_);
        events_.clear();
    }
    bool said(const std::string& line) {
        const std::lock_guard<std::mutex> hold(lock_);
        return std::find(lines.begin(), lines.end(), line) != lines.end();
    }
    void read_on(bool on) {
        const std::lock_guard<std::mutex> hold(lock_);
        reads = on;
        changed_.notify_all();
    }

    std::atomic<bool> allowed;
    std::atomic<bool> over{false};
    std::atomic<int> opened{0};
    std::unique_ptr<Session> session;
    bool valid = true, reads = true, gone = false;
    std::vector<std::string> lines;

private:
    std::mutex lock_;
    std::condition_variable changed_;
    std::deque<Event> events_;
};

constexpr uint64_t kThere = 0xF0ADD0510001;
Writer connect(uint32_t id, uint64_t address = kThere, bool direct = true) {
    Writer w(kConnect, id);
    w.u64(address).u8(kRandom).u8(direct);
    return w;
}
Writer read(uint32_t id, uint16_t handle, uint8_t what = kCharacteristic, bool authenticate = false) {
    Writer w(kRead, id);
    w.u16(handle).u8(what).u8(authenticate);
    return w;
}
Writer write(uint32_t id, uint16_t handle, const std::string& value, uint8_t what = kCharacteristic, uint8_t type = kWithResponse) {
    Writer w(kWrite, id);
    w.u16(handle).u8(what).u8(0).u8(type).raw(reinterpret_cast<const uint8_t*>(value.data()), value.size());
    return w;
}
Writer notify(uint32_t id, uint16_t handle, bool on) {
    Writer w(kNotify, id);
    w.u16(handle).u8(on);
    return w;
}
bool parses(Writer w, uint32_t cut = 0) {
    const Bytes bytes = w.take();
    Head h = head_of(bytes);
    Bytes payload = frame(bytes);
    payload.resize(payload.size() - cut);
    h.size = static_cast<uint32_t>(payload.size());
    Command c;
    return parse(h, payload, c);
}

void frames() {
    expect(parses(Writer(kQuery)) && parses(connect(1)) && parses(read(1, 18)) && parses(write(7, 20, std::string(512, 'x'))), "commands");
    expect(!parses(Writer(kQuery, 1)) && !parses(Writer(0)) && !parses(Writer(11)) && !parses(Writer(31, 1)) && !parses(Writer(36, 1)) && !parses(Writer(15)) && !parses(Writer(22, 1)), "unknown verbs and ids");
    expect(!parses(connect(0)) && !parses(connect(0x80000000)) && !parses(connect(1, 0)) && !parses(connect(1, kMostAddress + 1)), "connections");
    expect(!parses(connect(1), 1) && !parses(read(1, 18), 1) && !parses(write(1, 20, ""), 1), "too short");
    expect(!parses(Writer(kQuery).u8(0)) && !parses(connect(1).u8(0)) && !parses(write(1, 20, std::string(513, 'x'))), "too long");
    expect(!parses(Writer(kScan).u8(2).u8(0)) && !parses(Writer(kConnect, 1).u64(kThere).u8(3).u8(1)) && !parses(read(1, 18, 2)), "fields");
    expect(!parses(write(1, 20, "x", kCharacteristic, 3)) && !parses(Writer(kNotify, 1).u16(1).u8(2)), "more fields");
    // Whatever comes, the parser reads no further than there is (ASan looks on).
    std::mt19937 random(1);
    for (int i = 0; i < 200000; ++i) {
        Head h{kMagic, static_cast<uint32_t>(random() % 38), static_cast<uint32_t>(random() % 3), static_cast<uint32_t>(random() % 40)};
        Bytes payload(h.size);
        for (uint8_t& b : payload) b = static_cast<uint8_t>(random() % 4 ? random() % 3 : random());
        Command c;
        if (parse(h, payload, c)) expect(valid_command(h) && c.value.size() <= kMostValue, "a random command");
    }
    std::vector<Service> many(3000, Service{short_uuid(0x180D), 1, true, {{short_uuid(0x180A), 2}}, {{short_uuid(0x2A37), 3, 0x10, {{short_uuid(kConfiguration), 4}}}}});
    const Bytes event = services_event(1, 0, many);
    expect(valid_event(head_of(event)) && event.size() > 60000, "more services than fit");
}

constexpr uint64_t kEcho = 0x00ADD0510003;
constexpr uint8_t kEchoClass[] = {0x18, 0x04, 0x24, 0};
const Uuid kEchoService{0xA9, 0xD0, 0x51, 0x20, 0, 0, 0x40, 0, 0x80, 0, 0, 0x61, 0x6E, 0x64, 0x72, 0x6F};
const Uuid kSilentService{0xA9, 0xD0, 0x51, 0x21, 0, 0, 0x40, 0, 0x80, 0, 0, 0x61, 0x6E, 0x64, 0x72, 0x6F};
Writer socket(uint32_t id, const Uuid& service = kEchoService, bool secure = false, uint64_t address = kEcho, uint8_t channel = 0) {
    Writer w(kOpenSocket, id);
    w.u64(address).u8(secure).u8(channel).uuid(service);
    return w;
}
Writer send_on(uint32_t id, const Bytes& data) {
    Writer w(kSocketWrite, id);
    w.raw(data);
    return w;
}
Bytes text(const std::string& s) { return Bytes(s.begin(), s.end()); }

void records() {
    // ServiceRecordHandle, ServiceClassIDList (HandsfreeAudioGateway, GenericAudio, one of 32 and one of 128 bits), a string.
    Bytes record{0x35, 0, 0x09, 0, 0, 0x0A, 0, 1, 0, 0, 0x09, 0, 1, 0x35, 28, 0x19, 0x11, 0x1F, 0x19, 0x12, 0x03, 0x1A, 0, 0, 0x11, 0x01, 0x1C};
    record.insert(record.end(), kEchoService.begin(), kEchoService.end());
    for (const int b : {0x09, 1, 0, 0x25, 2, 0x68, 0x69}) record.push_back(static_cast<uint8_t>(b));
    record[1] = static_cast<uint8_t>(record.size() - 2);
    expect(service_classes(record) == std::vector<Uuid>({short_uuid(0x111F), short_uuid(0x1203), short_uuid(0x1101), kEchoService}), "a record");
    for (size_t size = 0; size < record.size(); ++size) (void)service_classes(Bytes(record.begin(), record.begin() + static_cast<std::ptrdiff_t>(size)));
    std::mt19937 random(2);
    for (int i = 0; i < 100000; ++i) {
        Bytes other = record;
        for (int changes = 1 + static_cast<int>(random() % 4); changes; --changes) other[random() % other.size()] = static_cast<uint8_t>(random());
        (void)service_classes(other);  // ASan looks on
    }
}

void classic() {
    expect(parses(socket(1)) && parses(socket(1, {}, true, kEcho, 30)) && parses(Writer(kSocketMore, 1).u32(1)) && parses(Writer(kCloseSocket, 1)) &&
               parses(Writer(kLook)) && parses(Writer(kDetails).u64(kEcho).u8(3).u8(0)) && parses(Writer(kAudio)), "classic commands");
    expect(!parses(socket(1, {})) && !parses(socket(1, {}, false, kEcho, 31)) && !parses(socket(1, kEchoService, false, 0)) && !parses(socket(0)) && !parses(socket(1), 1) &&
               !parses(Writer(kLook, 1)) && !parses(Writer(kConnect, 1).u64(kEcho).u8(3).u8(1)), "ones that are not");
    expect(!parses(send_on(1, {})) && !parses(send_on(1, Bytes(513))) && !parses(Writer(kSocketMore, 1).u32(0)) && !parses(Writer(kSocketMore, 1).u32(kSocketWindow + 1)), "nor these");

    App app;
    Bytes p;
    // Looking for devices.
    expect(app.send(Writer(kLook)) && app.send(Writer(kLook)) && app.next(kFound, 0, p) && p == Writer(kFound).u64(kEcho).raw(kEchoClass, 4).u8(0xC4).take_payload(), "found, without a name");
    expect(app.next(kFound, 0, p) && std::string(p.begin() + 13, p.end()) == "AndroDos echo", "and its name");
    expect(app.next(kLookEnded, 0, p) && p == Bytes{kStopped} && !app.next(kLookEnded, 0, p, milliseconds(100)), "the end, once");
    expect(app.send(Writer(kLook)) && app.next(kFound) && app.send(Writer(kStopLooking)) && app.next(kLookEnded, 0, p, milliseconds(150)), "stopped");
    // What a device offers.
    expect(app.send(Writer(kDetails).u64(kEcho).u8(3).u8(0)) && app.next(kDetailsList, 0, p) && p[8] == kError, "not known here");
    expect(app.send(Writer(kDetails).u64(kEcho).u8(3).u8(1)) && app.next(kDetailsList, 0, p) && p[8] == kSuccess && p.size() == 16 + 4 * 16 && p[14] == 4, "it says");
    expect(app.send(Writer(kAudio)) && app.next(kAudioList, 0, p) && p == Bytes({0, 0}), "no sound");
    // A socket without pairing: there and back.
    expect(app.send(socket(5)) && app.next(kSocketOpened, 5, p) && p == Bytes{5}, "open");
    expect(app.send(send_on(5, text("hello"))) && app.next(kSocketData, 5, p) && p == text("hello"), "the echo");
    expect(app.send(send_on(5, text("bye"))) && app.next(kSocketClosed, 5, p) && p == Bytes{kSuccess}, "the device closed it");
    expect(app.send(send_on(5, text("more"))) && app.send(Writer(kCloseSocket, 5)) && !app.next(kSocketClosed, 5, p, milliseconds(200)), "nothing more about it");
    // One that needs pairing: then the headphones are connected for sound too.
    expect(app.send(socket(5, kEchoService, true)) && app.next(kBond, 0, p) && p.back() == kBonding && app.next(kBond, 0, p) && p.back() == kIsBonded && app.next(kSocketOpened, 5), "paired for it");
    expect(app.send(Writer(kAudio)) && app.next(kAudioList, 0, p) && p == Writer(kAudioList).u16(1).u64(kEcho).u8(kMedia | kCalls).take_payload(), "sound");
    expect(app.send(Writer(kBonded)) && app.next(kBondedList, 0, p) && p[0] == 1 && p[11] == kClassicOnly, "a paired classic device");
    // By its channel; a service that is not there; one that never answers, closed meanwhile.
    expect(app.send(socket(6, {}, false, kEcho, 5)) && app.next(kSocketOpened, 6), "by the channel");
    expect(app.send(socket(7, short_uuid(0x1101))) && app.next(kSocketClosed, 7, p) && p == Bytes{kError}, "no such service");
    expect(app.send(socket(8, kSilentService)) && !app.next(kSocketClosed, 8, p, milliseconds(200)) && app.send(Writer(kCloseSocket, 8)) && app.next(kSocketClosed, 8, p) &&
               p == Bytes{kSuccess}, "closed while it connects");
    // What was written before the close still goes out.
    expect(app.send(send_on(6, text("last"))) && app.send(Writer(kCloseSocket, 6)) && app.next(kSocketClosed, 6, p) && p == Bytes{kSuccess}, "closed");
    // The app does not read: the device waits, and what the app writes too.
    app.forget();
    size_t sent = 0, taken = 0;
    uint8_t number = 0;
    const auto take = [&] {
        while (app.next(kSocketTaken, 5, p, milliseconds(200))) taken += Reader(p).u32();
    };
    for (int i = 0; i < 128; ++i) {
        Bytes part(512);
        for (uint8_t& b : part) b = number++;
        expect(app.send(send_on(5, part)), "written");
        sent += part.size();
    }
    take();
    expect(sent == kSocketWindow && taken == sent, "a window is taken");
    for (int i = 0; i < 128; ++i) app.send(send_on(5, Bytes(512, 1)));
    std::this_thread::sleep_for(milliseconds(300));
    expect(app.send(Writer(kQuery)) && app.next(kState), "the rest goes on");
    expect(app.send(Writer(kSocketMore, 5).u32(4096)) && app.next(kSocketData, 5, p) && p.size() <= 4096, "the app read: more comes");
    // More than there is room for.
    for (int i = 0; i < 400 && app.send(send_on(5, Bytes(512))); ++i) {}
    expect(app.next(kSocketClosed, 5, p) && p == Bytes{kError}, "written without room");
    expect(app.valid, "every event is as written");
    app.end();
    for (const std::string& line : app.lines) expect(line.find("AD") == std::string::npos && line.find("AndroDos") == std::string::npos, "no device in the log");
    {
        SessionLimits quick;
        quick.recheck = milliseconds(50);
        App other(kOn, false, quick);
        expect(other.send(Writer(kLook)) && other.next(kLookEnded, 0, p) && p == Bytes{kScanRefused} && other.send(socket(1)) && other.next(kSocketClosed, 1, p) && p == Bytes{kError} &&
                   other.send(Writer(kDetails).u64(kEcho).u8(3).u8(1)) && other.next(kDetailsList, 0, p) && p[8] == kError && other.send(Writer(kAudio)) &&
                   other.next(kAudioList, 0, p) && p == Bytes({0, 0}), "nothing without the user's yes");
        other.allowed = true;
        for (uint32_t id = 1; id <= 8; ++id) expect(other.send(socket(id)) && other.next(kSocketOpened, id), "eight sockets");
        expect(other.send(socket(9)) && other.next(kSocketClosed, 9, p) && p == Bytes{kError}, "not nine");
        expect(other.send(Writer(kLook)) && other.next(kFound), "and a search");
        other.allowed = false;
        expect(other.next(kSocketClosed, 1) && other.next(kSocketClosed, 8) && other.next(kLookEnded, 0, p, milliseconds(300)), "taken back");
    }
    {
        App off(kOff);
        expect(off.send(Writer(kLook)) && off.next(kLookEnded, 0, p) && p == Bytes{kScanFailed}, "no search while it is off");
    }
}

void everything() {
    App app;
    Bytes p;
    expect(app.opened == 0, "nothing opens by itself");
    expect(app.send(Writer(kQuery)) && app.next(kState, 0, p) && p == Bytes({kOn, kLowEnergy | kClassic}), "state");
    // Scan: the advertisement and its response, and the beacon.
    expect(app.send(Writer(kScan).u8(1).u8(0)) && app.next(kAdvert, 0, p) && Reader(p).u64() == kThere, "an advert");
    bool response = false, beacon = false;
    for (int i = 0; i < 10; ++i) {
        if (!app.next(kAdvert, 0, p)) break;
        Reader in(p);
        const uint64_t address = in.u64();
        const uint8_t type = in.u8(), flags = in.u8();
        response = response || (address == kThere && (flags & kResponse));
        beacon = beacon || (address != kThere && flags == 0 && type == kRandom);
    }
    expect(response && beacon, "what is advertised");
    expect(app.send(Writer(kStopScan)) && app.next(kScanEnded, 0, p) && p == Bytes{kStopped}, "scan stopped");
    app.forget();
    expect(!app.next(kAdvert, 0, p, milliseconds(300)), "quiet after the scan");
    // A connection.
    expect(app.send(connect(5)) && app.next(kConnected, 5, p) && Reader(p).u16() == 247, "connected");
    expect(app.send(Writer(kDiscover, 5)) && app.next(kServices, 5, p) && p.size() > 100 && p[0] == 0 && p[1] == 2, "services");
    expect(app.send(read(5, 18)) && app.next(kReadDone, 5, p) && std::string(p.begin() + 4, p.end()) == "readable", "read");
    expect(app.send(write(5, 20, "hello")) && app.next(kWriteDone, 5, p) && p[0] == 0 && app.send(read(5, 20)) && app.next(kReadDone, 5, p) &&
               std::string(p.begin() + 4, p.end()) == "hello", "write");
    expect(app.send(read(5, 99)) && app.next(kReadDone, 5, p) && p[0] == kInvalidHandle, "no such handle");
    expect(app.send(write(5, 18, "x")) && app.next(kWriteDone, 5, p) && p[0] == kWriteNotPermitted, "read only");
    expect(app.send(read(5, 21, kDescriptor)) && app.next(kReadDone, 5, p) && p[0] == 0 && p[3] == kDescriptor, "descriptor");
    // Notifications need both sides.
    expect(app.send(notify(5, 23, true)) && !app.next(kNotified, 5, p, milliseconds(300)), "the device was not told");
    expect(app.send(write(5, 24, std::string("\1\0", 2), kDescriptor)) && app.next(kNotified, 5, p) && p == Bytes({23, 0, 1}) && app.next(kNotified, 5, p) &&
               p == Bytes({23, 0, 2}), "notified");
    expect(app.send(notify(5, 23, false)) && app.send(read(5, 18)) && app.next(kReadDone, 5), "notifications off");
    app.forget();
    expect(!app.next(kNotified, 5, p, milliseconds(300)), "quiet after them");
    // What only a paired device gives.
    expect(app.send(Writer(kBonded)) && app.next(kBondedList, 0, p) && p == Bytes({0, 0}), "nothing is paired");
    expect(app.send(read(5, 26)) && app.next(kReadDone, 5, p) && p[0] == kInsufficientAuthentication, "not paired");
    expect(app.send(read(5, 26, kCharacteristic, true)) && app.next(kBond, 0, p) && p.back() == kBonding && app.next(kBond, 0, p) && p.back() == kIsBonded &&
               app.next(kReadDone, 5, p) && std::string(p.begin() + 4, p.end()) == "secret", "paired for the read");
    expect(app.send(Writer(kBonded)) && app.next(kBondedList, 0, p) && p[0] == 1 && std::string(p.begin() + 13, p.end()) == "AndroDos test", "one is paired");
    expect(app.send(write(5, 20, "again")) && app.next(kServicesChanged, 5), "services changed");
    // The device goes; then the app.
    expect(app.send(write(5, 20, "bye")) && app.next(kDisconnected, 5, p) && p == Bytes{kLinkTimeout}, "the device went away");
    expect(app.send(connect(5)) && app.next(kConnected, 5) && app.send(Writer(kDisconnect, 5)) && app.next(kDisconnected, 5, p) && p == Bytes{kSuccess}, "disconnected");
    expect(app.send(connect(5)) && app.send(connect(5)) && app.next(kDisconnected, 5) && app.next(kConnected, 5), "the same number again");
    expect(app.valid && !app.said("stopped reason=command"), "every event is as written");
    app.end();
    for (const std::string& line : app.lines) expect(line.find("F0") == std::string::npos && line.find("AndroDos") == std::string::npos, "no device in the log");
}

void decision() {
    {
        App app(kOn, false);
        Bytes p;
        expect(app.send(Writer(kQuery)) && app.next(kState, 0, p) && p[0] == kOn, "the state needs no decision");
        expect(app.send(Writer(kScan).u8(1).u8(0)) && app.next(kScanEnded, 0, p) && p == Bytes{kScanRefused}, "no scan");
        expect(app.send(connect(1)) && app.next(kState, 0, p) && p[0] == kRefused && app.next(kDisconnected, 1, p) && p == Bytes{kError}, "no connection");
        expect(app.send(Writer(kBonded)) && app.next(kBondedList, 0, p) && p == Bytes({0, 0}), "no list");
        expect(app.send(Writer(kPair).u64(kThere).u8(1)) && app.next(kBond, 0, p) && p.back() == kNotBonded, "no pairing");
        expect(app.send(Writer(kTurnOn)) && app.next(kTurnedOn, 0, p) && p == Bytes{0}, "not turned on");
    }
    SessionLimits quick;
    quick.recheck = milliseconds(100);
    App app(kOn, true, quick);
    Bytes p;
    expect(app.send(connect(1)) && app.send(connect(2, kThere, false)) && app.next(kConnected, 2) && app.send(Writer(kScan).u8(0).u8(0)) && app.next(kAdvert), "all open");
    app.allowed = false;
    expect(app.next(kState, 0, p) && p[0] == kRefused && app.next(kScanEnded, 0, p) && p == Bytes{kScanRefused} && app.next(kDisconnected, 1) &&
               app.next(kDisconnected, 2), "taken back");
    app.forget();
    expect(!app.next(kAdvert, 0, p, milliseconds(300)) && app.said("state=refused"), "all closed");
    app.allowed = true;
    expect(app.send(connect(1)) && app.next(kConnected, 1), "allowed again");
}

void radios() {
    {
        App app(kNone);
        Bytes p;
        expect(app.send(Writer(kQuery)) && app.next(kState, 0, p) && p == Bytes({kNone, 0}), "no radio");
        expect(app.send(Writer(kScan).u8(1).u8(0)) && app.next(kScanEnded, 0, p) && p == Bytes{kScanFailed}, "no scan without one");
        expect(app.send(Writer(kTurnOn)) && app.next(kTurnedOn, 0, p) && p == Bytes{0}, "nothing to turn on");
    }
    SessionLimits quick;
    quick.recheck = milliseconds(20);
    quick.direct_connect = milliseconds(200);
    App app(kOff, true, quick);
    Bytes p;
    expect(app.send(Writer(kQuery)) && app.next(kState, 0, p) && p == Bytes({kOff, kLowEnergy | kClassic}), "off");
    expect(app.send(connect(1)) && app.next(kDisconnected, 1, p, seconds(1)) && p == Bytes{kConnectTimeout}, "a device that is not there");
    expect(app.send(connect(2, kThere, false)) && !app.next(kDisconnected, 2, p, milliseconds(400)), "waits for it as long as it takes");
    expect(app.send(Writer(kTurnOn)) && app.next(kState, 0, p) && p == Bytes({kOn, kLowEnergy | kClassic}), "turned on");
}

void limits() {
    {
        App app;
        Bytes p;
        for (uint32_t id = 1; id <= 8; ++id) expect(app.send(connect(id)) && app.next(kConnected, id), "eight connections");
        expect(app.send(connect(9)) && app.next(kDisconnected, 9, p) && p == Bytes{kError}, "not nine");
        expect(app.send(Writer(kDisconnect, 3)) && app.next(kDisconnected, 3), "one less");
        bool again = false;
        for (int i = 0; i < 20 && !again; ++i) again = app.send(connect(9)) && app.next(kConnected, 9, p, milliseconds(200));
        expect(again, "room again");
        expect(app.send(read(77, 18)), "a connection that is not there");
        // Many at once: each is answered.
        for (int i = 0; i < 500; ++i) app.send(read(1, 18));
        int answers = 0;
        while (app.next(kReadDone, 1, p, milliseconds(300))) ++answers;
        expect(answers == 500, "every read is answered");
    }
    {
        App app;
        expect(app.send(Writer(kQuery)) && app.next(kState), "before a bad command");
        expect(!app.session->command(Head{kMagic, 99, 0, 0}, {}) && !app.send(Writer(kQuery)) && app.said("stopped reason=command"), "a bad command ends it");
        for (int i = 0; i < 100 && !app.over; ++i) std::this_thread::sleep_for(milliseconds(20));
        expect(app.over, "and the app is told");
    }
    {
        SessionLimits small;
        small.event_bytes = 4000;
        small.advert_frames = 8;
        App app(kOn, true, small);
        app.send(Writer(kScan).u8(1).u8(0));
        app.read_on(false);
        std::this_thread::sleep_for(milliseconds(800));  // more adverts than are kept
        app.read_on(true);
        expect(app.send(Writer(kQuery)) && app.next(kState), "adverts are dropped");
        app.read_on(false);
        for (int i = 0; i < 2000 && app.send(Writer(kQuery)); ++i) {}
        app.read_on(true);
        for (int i = 0; i < 100 && !app.said("stopped reason=slow"); ++i) std::this_thread::sleep_for(milliseconds(20));
        expect(app.said("stopped reason=slow"), "an app that does not read");
    }
}

}  // namespace

int main() {
    frames();
    everything();
    decision();
    radios();
    limits();
    records();
    classic();
    for (int i = 0; i < 20; ++i) {  // an end at any moment
        App app;
        app.send(Writer(kScan).u8(1).u8(0));
        app.send(connect(1));
        app.send(connect(2, 12345));
        app.send(Writer(kLook));
        app.send(socket(1));
        app.send(send_on(1, text("x")));
        app.send(socket(2, kSilentService, true));
        app.send(Writer(kPair).u64(kThere).u8(1));
        std::this_thread::sleep_for(milliseconds(i * 7));
    }
    std::printf("%s\n", failures ? "bluetooth: FAILED" : "bluetooth: ok");
    return failures ? 1 : 0;
}
