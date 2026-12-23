// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The broker's part between the pipes and a radio (art/framework/BLUETOOTH-HOST.md).
//
// The server thread takes the app's commands in their order. Each connection
// has a thread of its own, so a device that does not answer holds up nothing
// else, and each socket two; what waits for the user, what waits for Windows'
// lists and what waits for devices nearby have one each.
// Events reach the app through one queue and the writer thread: nothing here
// waits for the app to read.
//
// Every command comes from the app and is not trusted: parse() refuses what is
// not as written, the queues and the number of connections are bounded, and the
// user's decision is read before anything of the radio is used and once a
// second while it is.
#include "bluetooth_session.h"
#include <utility>

namespace androdos::bluetooth {

using Clock = std::chrono::steady_clock;

static Command plain(uint32_t verb) {
    Command c;
    c.verb = verb;
    return c;
}

// Events on their way to the app.
struct Session::Outbox {
    std::mutex lock;
    std::condition_variable_any filled;
    std::deque<Bytes> events;
    size_t bytes = 0;
    bool over = false;  // the app does not read
    const size_t most_frames, most_bytes;
    Outbox(size_t frames, size_t size) : most_frames(frames), most_bytes(size) {}

    void put(Bytes event, bool may_drop = false) {
        const std::lock_guard<std::mutex> hold(lock);
        if (over || (may_drop && events.size() >= most_frames)) return;
        bytes += event.size();
        if (bytes > most_bytes) {
            over = true;
            events.clear();
        } else {
            events.push_back(std::move(event));
        }
        filled.notify_one();
    }
};

// What a radio's own threads tell the server thread, also while the session goes.
struct Session::Signals {
    std::mutex lock;
    Session* session = nullptr;
    void raise(bool Session::*flag) {
        const std::lock_guard<std::mutex> hold(lock);
        if (!session) return;
        const std::lock_guard<std::mutex> inner(session->lock_);
        session->*flag = true;
        session->changed_.notify_all();
    }
};

struct Session::Connection {
    const uint32_t id;
    const Address address;
    const bool direct;
    const std::shared_ptr<Outbox> outbox;
    std::stop_source stop;
    std::mutex lock;  // guards what follows
    std::condition_variable_any changed;
    std::deque<Command> commands;
    std::deque<bool> links;
    bool silent = false;  // the app was told that it ended
    bool ended = false;   // its thread is done
    std::thread thread;

    Connection(const Command& c, std::shared_ptr<Outbox> out) : id(c.id), address(c.address), direct(c.direct), outbox(std::move(out)) {}

    void tell(Bytes event) {
        const std::lock_guard<std::mutex> hold(lock);
        if (!silent) outbox->put(std::move(event));
    }
    // The last word about this connection.
    void tell_end(uint8_t status) {
        const std::lock_guard<std::mutex> hold(lock);
        if (!silent) outbox->put(Writer(kDisconnected, id).u8(status).take());
        silent = true;
    }
};

// A thread that does one kind of slow command after another.
class Session::Worker {
public:
    explicit Worker(size_t most) : most_(most) {}
    bool put(const Command& c) {
        const std::lock_guard<std::mutex> hold(lock_);
        if (commands_.size() >= most_) return false;
        commands_.push_back(c);
        changed_.notify_one();
        return true;
    }
    void run(std::stop_token stop, const std::function<void(const Command&)>& body) {
        for (;;) {
            Command c;
            {
                std::unique_lock<std::mutex> hold(lock_);
                if (!changed_.wait(hold, stop, [&] { return !commands_.empty(); }) || stop.stop_requested()) return;
                c = std::move(commands_.front());
                commands_.pop_front();
            }
            body(c);
        }
    }
    std::thread thread;

private:
    const size_t most_;
    std::mutex lock_;
    std::condition_variable_any changed_;
    std::deque<Command> commands_;
};

Session::Session(SessionHooks hooks, SessionLimits limits)
    : hooks_(std::move(hooks)), limits_(limits), outbox_(std::make_shared<Outbox>(limits.advert_frames, limits.event_bytes)), signals_(std::make_shared<Signals>()),
      asking_(std::make_unique<Worker>(limits.adapter_commands)), listing_(std::make_unique<Worker>(limits.adapter_commands)),
      searching_(std::make_unique<Worker>(limits.adapter_commands)) {
    signals_->session = this;
}

Session::~Session() {
    const std::lock_guard<std::mutex> hold(signals_->lock);
    signals_->session = nullptr;
}

void Session::run(std::thread& thread, std::function<void()> body) {
    {
        const std::lock_guard<std::mutex> hold(lock_);
        ++running_;
    }
    thread = std::thread([this, body = std::move(body)] {
        body();
        const std::lock_guard<std::mutex> hold(lock_);
        --running_;
        changed_.notify_all();
    });
}

void Session::start() {
    run(writer_, [this] {
        write_events();
        if (hooks_.written) hooks_.written();
    });
    run(server_, [this] { serve(); });
}

bool Session::command(const Head& head, const Bytes& payload) {
    Command c;
    if (!parse(head, payload, c)) {
        hooks_.log("stopped reason=command");
        stop_.request_stop();
        return false;
    }
    std::unique_lock<std::mutex> hold(lock_);
    if (!changed_.wait(hold, stop_.get_token(), [&] { return commands_.size() < limits_.adapter_commands; }) || stop_.stop_requested()) return false;
    commands_.push_back(std::move(c));
    changed_.notify_all();
    return true;
}

bool Session::finish(std::chrono::milliseconds patience) {
    stop_.request_stop();
    {
        std::unique_lock<std::mutex> hold(lock_);
        if (!changed_.wait_for(hold, patience, [&] { return running_ == 0; })) return false;
    }
    for (std::thread* thread : {&server_, &writer_, &asking_->thread, &listing_->thread, &searching_->thread})
        if (thread->joinable()) thread->join();
    return true;
}

void Session::write_events() {
    const std::stop_token stop = stop_.get_token();
    for (;;) {
        Bytes event;
        {
            std::unique_lock<std::mutex> hold(outbox_->lock);
            if (!outbox_->filled.wait(hold, stop, [&] { return outbox_->over || !outbox_->events.empty(); }) || stop.stop_requested()) return;
            if (!outbox_->over) {
                event = std::move(outbox_->events.front());
                outbox_->events.pop_front();
                outbox_->bytes -= event.size();
            }
        }
        if (event.empty()) hooks_.log("stopped reason=slow");
        if (event.empty() || !hooks_.write(event)) {
            stop_.request_stop();
            return;
        }
    }
}

bool Session::may() {
    if (hooks_.allowed()) {
        refused_told_ = false;
        return true;
    }
    if (!refused_told_.exchange(true)) hooks_.log("state=refused");
    outbox_->put(state_event(kRefused, 0));
    return false;
}

void Session::serve() {
    const std::stop_token stop = stop_.get_token();
    while (!stop.stop_requested()) {
        Command c;
        bool have = false, radio_changed = false, scan_failed = false, audio_changed = false, looking = false;
        {
            std::unique_lock<std::mutex> hold(lock_);
            const auto something = [&] { return !commands_.empty() || state_changed_ || scan_failed_ || audio_changed_; };
            if (scan_ || !connections_.empty() || !ending_.empty() || !sockets_.empty() || !ending_sockets_.empty() || looking_) changed_.wait_for(hold, stop, limits_.recheck, something);
            else changed_.wait(hold, stop, something);
            if (stop.stop_requested()) break;
            radio_changed = std::exchange(state_changed_, false);
            scan_failed = std::exchange(scan_failed_, false);
            audio_changed = std::exchange(audio_changed_, false);
            looking = looking_;
            if (!commands_.empty()) {
                c = std::move(commands_.front());
                commands_.pop_front();
                have = true;
                changed_.notify_all();
            }
        }
        reap(false);
        if (scan_failed && scan_) close_scan(kScanFailed);
        if (radio_changed) tell_state(false);
        if (audio_changed && audio_asked_) listing_->put(plain(kAudio));
        if ((scan_ || !connections_.empty() || !sockets_.empty() || looking) && !may()) {
            close_scan(kScanRefused);
            end_all(kError);
        }
        if (!have) continue;
        if (!radio_) {
            radio_ = hooks_.open();
            radio_->watch([signals = signals_] { signals->raise(&Session::state_changed_); });
            run(asking_->thread, [this] { asking_->run(stop_.get_token(), [this](const Command& slow) { adapter_task(slow); }); });
            run(listing_->thread, [this] { listing_->run(stop_.get_token(), [this](const Command& slow) { adapter_task(slow); }); });
            run(searching_->thread, [this] { searching_->run(stop_.get_token(), [this](const Command& slow) { adapter_task(slow); }); });
        }
        handle(c);
    }
    close_scan(kStopped);
    end_all(kError);
    reap(true);
    if (radio_) hooks_.log("closed connections=" + std::to_string(opened_));
    if (opened_sockets_) hooks_.log("closed sockets=" + std::to_string(opened_sockets_));
}

void Session::handle(const Command& c) {
    switch (c.verb) {
    case kQuery: tell_state(true); return;
    case kScan: open_scan(c); return;
    case kStopScan: close_scan(kStopped); return;
    case kBonded:
        if (!listing_->put(c)) outbox_->put(Writer(kBondedList).u16(0).take());
        return;
    case kPair:
        if (!asking_->put(c)) outbox_->put(Writer(kBond).u64(c.address.value).u8(c.address.type).u8(kNotBonded).take());
        return;
    case kTurnOn:
        if (!asking_->put(c)) outbox_->put(Writer(kTurnedOn).u8(0).take());
        return;
    case kLook: look(); return;
    case kStopLooking: {
        const std::lock_guard<std::mutex> hold(lock_);
        look_stop_.request_stop();
        return;
    }
    case kDetails:
        if (!(c.fresh ? searching_ : listing_)->put(c))
            outbox_->put(Writer(kDetailsList).u64(c.address.value).u8(kError).u8(c.fresh).u32(kUncategorized).u16(0).take());
        return;
    case kAudio:
        if (!audio_asked_) {
            audio_asked_ = true;
            radio_->watch_audio([signals = signals_] { signals->raise(&Session::audio_changed_); });
        }
        if (!listing_->put(c)) outbox_->put(Writer(kAudioList).u16(0).take());
        return;
    case kOpenSocket: open_socket(c); return;
    case kSocketWrite:
    case kSocketMore:
    case kCloseSocket: {
        const auto socket = sockets_.find(c.id);
        if (socket == sockets_.end()) return;  // it ended, and the app was told so
        if (c.verb == kSocketWrite) socket->second->write(c.value);
        else if (c.verb == kSocketMore) socket->second->more(c.count);
        else socket->second->close();
        return;
    }
    case kConnect: connect(c); return;
    case kDisconnect: end_connection(c.id, kSuccess); return;
    default: break;
    }
    const auto found = connections_.find(c.id);
    if (found == connections_.end()) return;  // it ended, and the app was told so
    Connection& connection = *found->second;
    const std::lock_guard<std::mutex> hold(connection.lock);
    if (connection.commands.size() < limits_.connection_commands) {
        connection.commands.push_back(c);
        connection.changed.notify_all();
    } else if (!connection.silent) {
        if (c.verb == kRead) outbox_->put(Writer(kReadDone, c.id).u8(kError).u16(c.handle).u8(c.what).take());
        if (c.verb == kWrite) outbox_->put(Writer(kWriteDone, c.id).u8(kError).u16(c.handle).u8(c.what).take());
        if (c.verb == kDiscover) outbox_->put(services_event(c.id, kError, {}));
    }
}

void Session::tell_state(bool asked) {
    const Facts now = radio_ ? radio_->facts() : Facts{};
    const bool same = facts_told_ && now.state == facts_.state && now.features == facts_.features;
    facts_ = now;
    facts_told_ = true;
    if (now.state != kOn) {
        close_scan(kScanFailed);
        end_all(kError);
    }
    if (!same) hooks_.log(std::string("state=") + (now.state == kOn ? "on" : now.state == kOff ? "off" : "none"));
    if (asked || !same) outbox_->put(state_event(now.state, now.features));
}

// What waits long, on the thread of its kind.
void Session::adapter_task(const Command& c) {
    const std::stop_token stop = stop_.get_token();
    if (c.verb == kLook || c.verb == kDetails || c.verb == kAudio) {
        classic_task(c);
    } else if (c.verb == kTurnOn) {
        const bool on = may() && radio_->turn_on(stop);
        if (on) outbox_->put(state_event(kOn, radio_->facts().features));  // before the answer, so that the app finds it on
        outbox_->put(Writer(kTurnedOn).u8(on).take());
    } else if (c.verb == kPair) {
        pair(stop, c.address);
    } else {
        std::vector<BondedDevice> devices;
        if (may()) devices = radio_->bonded(stop);
        if (devices.size() > 1000) devices.resize(1000);
        Writer event(kBondedList);
        event.u16(static_cast<uint32_t>(devices.size()));
        for (const BondedDevice& d : devices) {
            // At most 48 bytes of a name, whole characters only.
            size_t length = d.name.size();
            if (length > 48) for (length = 48; length > 0 && (static_cast<uint8_t>(d.name[length]) & 0xC0) == 0x80;) --length;
            event.u64(d.address.value).u8(d.address.type).u8(d.kind).u8(static_cast<uint32_t>(length));
            event.raw(reinterpret_cast<const uint8_t*>(d.name.data()), length);
        }
        outbox_->put(event.take());
    }
}

void Session::look() {
    ScanEnd why = kScanRefused;
    if (may()) {
        why = kScanFailed;
        const bool on = radio_->facts().state == kOn;
        const std::lock_guard<std::mutex> hold(lock_);
        if (looking_) return;  // the one that runs tells the end
        look_stop_ = std::stop_source();
        looking_ = on && searching_->put(plain(kLook));
        if (looking_) return;
    }
    outbox_->put(Writer(kLookEnded).u8(why).take());
}

// The same for classic Bluetooth and sound.
void Session::classic_task(const Command& c) {
    const std::stop_token stop = stop_.get_token();
    if (c.verb == kLook) {
        std::stop_source both;
        {
            const std::lock_guard<std::mutex> hold(lock_);
            both = look_stop_;
        }
        const std::stop_callback with_session(stop, [&] { both.request_stop(); });
        unsigned long long found = 0;
        hooks_.log("looking");
        const bool okay = radio_->look(both.get_token(), [&](ClassicDevice d) {
            if (!d.address || d.address > kMostAddress || ++found > 5000) return;
            if (d.name.size() > 248) d.name.resize(248);
            outbox_->put(Writer(kFound).u64(d.address).u32(d.device_class).u8(static_cast<uint8_t>(d.rssi))
                             .raw(reinterpret_cast<const uint8_t*>(d.name.data()), d.name.size()).take(), true);
        });
        hooks_.log(okay ? "looked" : "looking failed");
        const std::lock_guard<std::mutex> hold(lock_);
        looking_ = false;
        outbox_->put(Writer(kLookEnded).u8(okay ? kStopped : kScanFailed).take());
    } else if (c.verb == kDetails) {
        uint32_t device_class = kUncategorized;
        std::vector<Uuid> uuids;
        const bool okay = may() && radio_->details(stop, c.address, c.fresh, device_class, uuids);
        if (uuids.size() > 255) uuids.resize(255);
        Writer event(kDetailsList);
        event.u64(c.address.value).u8(okay ? kSuccess : kError).u8(c.fresh).u32(device_class).u16(static_cast<uint32_t>(uuids.size()));
        for (const Uuid& uuid : uuids) event.uuid(uuid);
        outbox_->put(event.take());
    } else {
        std::vector<AudioDevice> devices;
        if (may()) devices = radio_->audio(stop);
        if (devices.size() > 100) devices.resize(100);
        Writer event(kAudioList);
        event.u16(static_cast<uint32_t>(devices.size()));
        for (const AudioDevice& d : devices) event.u64(d.address).u8(d.profiles);
        outbox_->put(event.take());
    }
}

void Session::open_socket(const Command& c) {
    reap(false);
    if (sockets_.contains(c.id) || !may() || sockets_.size() + ending_sockets_.size() >= limits_.sockets) {
        // A number that is in use is no new one; its own end is told by itself.
        if (!sockets_.contains(c.id)) outbox_->put(Writer(kSocketClosed, c.id).u8(kError).take());
        return;
    }
    ++opened_sockets_;
    SocketHooks hooks;
    hooks.put = [outbox = outbox_](Bytes event) { outbox->put(std::move(event)); };
    hooks.ready = [this, address = c.address, secure = c.secure](std::stop_token stop) { return !secure || radio_->paired(stop, address) || pair(stop, address); };
    hooks.run = [this](std::thread& thread, std::function<void()> body) { run(thread, std::move(body)); };
    auto socket = std::make_unique<SocketLink>(c.id, radio_->stream(c.address.value, c.uuid, c.channel, c.secure), std::move(hooks));
    socket->start();
    sockets_.emplace(c.id, std::move(socket));
}

bool Session::pair(std::stop_token stop, const Address& address) {
    const auto tell = [&](Bond bond) { outbox_->put(Writer(kBond).u64(address.value).u8(address.type).u8(bond).take()); };
    bool paired = false;
    if (may()) {
        tell(kBonding);
        paired = radio_->pair(stop, address);
        hooks_.log(paired ? "paired" : "not paired");
    }
    tell(paired ? kIsBonded : kNotBonded);
    return paired;
}

void Session::open_scan(const Command& c) {
    scan_.reset();
    ScanEnd why = kScanRefused;
    if (may()) {
        why = kScanFailed;
        const std::shared_ptr<Outbox> outbox = outbox_;
        scan_ = radio_->scan(c.active, c.extended,
            [outbox](Advert a) {
                if (a.data.size() > 1650) return;
                outbox->put(Writer(kAdvert).u64(a.address.value).u8(a.address.type).u8(a.flags).u8(static_cast<uint8_t>(a.rssi))
                                .u8(static_cast<uint8_t>(a.tx_power)).raw(a.data).take(), true);
            },
            [signals = signals_] { signals->raise(&Session::scan_failed_); });
        hooks_.log(scan_ ? "scan open" : "scan failed");
    }
    if (!scan_) outbox_->put(Writer(kScanEnded).u8(why).take());
}

void Session::close_scan(ScanEnd reason) {
    if (!scan_) return;
    scan_.reset();
    hooks_.log(std::string("scan closed reason=") + (reason == kStopped ? "stopped" : reason == kScanRefused ? "refused" : "failed"));
    outbox_->put(Writer(kScanEnded).u8(reason).take());
}

void Session::connect(const Command& c) {
    end_connection(c.id, kSuccess);  // the same number again: the one before has ended
    reap(false);
    if (!may() || connections_.size() + ending_.size() >= limits_.connections) {
        outbox_->put(Writer(kDisconnected, c.id).u8(kError).take());
        return;
    }
    ++opened_;
    const auto connection = std::make_shared<Connection>(c, outbox_);
    connections_.emplace(c.id, connection);
    run(connection->thread, [this, connection] {
        connection_thread(connection);
        const std::lock_guard<std::mutex> hold(connection->lock);
        connection->ended = true;
    });
}

void Session::end_connection(uint32_t id, uint8_t status) {
    const auto found = connections_.find(id);
    if (found == connections_.end()) return;
    found->second->tell_end(status);
    found->second->stop.request_stop();
    ending_.push_back(found->second);
    connections_.erase(found);
}

void Session::end_all(uint8_t status) {
    while (!connections_.empty()) end_connection(connections_.begin()->first, status);
    for (auto& [id, socket] : sockets_) {
        socket->end(status);
        ending_sockets_.push_back(std::move(socket));
    }
    sockets_.clear();
    const std::lock_guard<std::mutex> hold(lock_);
    look_stop_.request_stop();
}

// Joins the threads that are done (all: waits for them).
void Session::reap(bool all) {
    const auto done = [&](const std::shared_ptr<Connection>& connection) {
        if (!all) {
            const std::lock_guard<std::mutex> hold(connection->lock);
            if (!connection->ended) return false;
        }
        connection->thread.join();
        return true;
    };
    for (auto at = connections_.begin(); at != connections_.end();) at = done(at->second) ? connections_.erase(at) : std::next(at);
    std::erase_if(ending_, done);
    const auto socket_done = [&](const std::unique_ptr<SocketLink>& socket) {
        if (!all && !socket->done()) return false;
        socket->join();
        return true;
    };
    for (auto at = sockets_.begin(); at != sockets_.end();) at = socket_done(at->second) ? sockets_.erase(at) : std::next(at);
    std::erase_if(ending_sockets_, socket_done);
}

void Session::connection_thread(const std::shared_ptr<Connection>& connection) {
    Connection& c = *connection;
    const std::stop_token stop = c.stop.get_token();
    PeerEvents events;
    events.link = [connection](bool up) {
        const std::lock_guard<std::mutex> hold(connection->lock);
        if (!connection->links.empty() && connection->links.back() == up) return;
        connection->links.push_back(up);
        connection->changed.notify_all();
    };
    events.notified = [connection](uint16_t handle, Bytes value) {
        if (value.size() > kMostValue) value.resize(kMostValue);
        connection->tell(Writer(kNotified, connection->id).u16(handle).raw(value).take());
    };
    events.mtu = [connection](uint16_t mtu) { connection->tell(Writer(kMtu, connection->id).u16(mtu).take()); };
    events.services_changed = [connection] { connection->tell(Writer(kServicesChanged, connection->id).take()); };
    const std::unique_ptr<Peer> peer = radio_->peer(c.address, std::move(events));

    const Clock::time_point until = Clock::now() + limits_.direct_connect;
    bool asked = false, up = false;
    while (!stop.stop_requested()) {
        // A device the radio does not know (yet) is asked for again.
        if (!asked) asked = peer->connect(stop) == kSuccess;
        Command command;
        bool have = false, now = up;
        {
            std::unique_lock<std::mutex> hold(c.lock);
            const auto something = [&] { return !c.links.empty() || !c.commands.empty(); };
            if (!asked) c.changed.wait_for(hold, stop, limits_.recheck, something);
            else if (!up && c.direct) c.changed.wait_until(hold, stop, until, something);
            else c.changed.wait(hold, stop, something);
            if (stop.stop_requested()) return;
            if (!c.links.empty()) {
                now = c.links.front();
                c.links.pop_front();
            } else if (!c.commands.empty()) {
                command = std::move(c.commands.front());
                c.commands.pop_front();
                have = true;
            }
        }
        if (now && !up) {
            up = true;
            c.tell(Writer(kConnected, c.id).u16(peer->mtu()).take());
        } else if (!now && up) {
            up = false;
            if (c.direct) {
                c.tell_end(kLinkTimeout);
                return;
            }
            c.tell(Writer(kDisconnected, c.id).u8(kLinkTimeout).take());  // and Windows connects again when it can
        }
        if (have) {
            if (up) attribute(c, *peer, command);
            else if (command.verb == kDiscover) c.tell(services_event(c.id, kError, {}));
            else if (command.verb != kNotify)
                c.tell(Writer(command.verb == kRead ? kReadDone : kWriteDone, c.id).u8(kError).u16(command.handle).u8(command.what).take());
        } else if (!up && c.direct && Clock::now() >= until) {
            c.tell_end(kConnectTimeout);
            return;
        }
    }
}

// One command to a connected device, and its answer.
void Session::attribute(Connection& connection, Peer& peer, const Command& c) {
    const std::stop_token stop = connection.stop.get_token();
    if (c.verb == kDiscover) {
        std::vector<Service> services;
        const uint8_t status = peer.discover(stop, services);
        connection.tell(services_event(connection.id, status, services));
        return;
    }
    if (c.verb == kNotify) {
        peer.notify(c.handle, c.on);
        return;
    }
    if (c.authenticate) pair(stop, connection.address);
    if (c.verb == kRead) {
        Bytes value;
        const uint8_t status = peer.read(stop, c.what, c.handle, value);
        if (value.size() > kMostValue) value.resize(kMostValue);
        connection.tell(Writer(kReadDone, connection.id).u8(status).u16(c.handle).u8(c.what).raw(value).take());
    } else {
        const uint8_t status = peer.write(stop, c.what, c.handle, c.type, c.value);
        connection.tell(Writer(kWriteDone, connection.id).u8(status).u16(c.handle).u8(c.what).take());
    }
}

}  // namespace androdos::bluetooth
