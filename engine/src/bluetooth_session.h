// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// One app's use of Bluetooth (art/framework/BLUETOOTH-HOST.md): what its
// commands do, in which order and within which limits. No Windows header: the
// pipes are bluetooth.cpp, the radios bluetooth_windows.cpp and
// bluetooth_simulated.cpp; engine/tests/bluetooth_tests.cpp runs all of it.
#pragma once
#include "bluetooth_radio.h"
#include "bluetooth_socket.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <thread>

namespace androdos::bluetooth {

struct SessionHooks {
    std::function<std::unique_ptr<Radio>()> open;     // on the session's own thread, at the first command
    std::function<bool()> allowed;                    // the user's decision, read anew
    std::function<bool(const Bytes& event)> write;    // to the app; may wait; false: it is gone
    std::function<void()> written;                    // the last event was; from the thread of write
    std::function<void(const std::string& line)> log;  // states and counts only
};

struct SessionLimits {
    size_t adapter_commands = 16, connection_commands = 64, connections = 8, sockets = 8;
    size_t advert_frames = 256, event_bytes = 4 * 1024 * 1024;
    std::chrono::milliseconds direct_connect{30000}, recheck{1000};
};

class Session {
public:
    Session(SessionHooks hooks, SessionLimits limits = {});
    ~Session();  // finish() has returned true
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    void start();
    // From the thread that reads the app's commands; waits while too many wait.
    // false: not a command, or the session is over; none may follow.
    bool command(const Head& head, const Bytes& payload);
    // Closes everything. false when a thread did not end in time (a driver
    // that does not answer): then nothing of this object may be destroyed.
    bool finish(std::chrono::milliseconds patience = std::chrono::seconds(5));

private:
    struct Outbox;
    struct Connection;
    struct Signals;
    class Worker;

    void serve();
    void handle(const Command& c);
    void write_events();
    void adapter_task(const Command& c);
    void classic_task(const Command& c);
    void look();
    void open_socket(const Command& c);
    void connection_thread(const std::shared_ptr<Connection>& connection);
    void attribute(Connection& connection, Peer& peer, const Command& c);
    void connect(const Command& c);
    void end_connection(uint32_t id, uint8_t status);
    void end_all(uint8_t status);
    void reap(bool all);
    void open_scan(const Command& c);
    void close_scan(ScanEnd reason);
    bool pair(std::stop_token stop, const Address& address);
    void tell_state(bool asked);
    // Whether the user allows it now; when not, the app is told.
    bool may();
    void run(std::thread& thread, std::function<void()> body);

    SessionHooks hooks_;
    const SessionLimits limits_;
    const std::shared_ptr<Outbox> outbox_;
    const std::shared_ptr<Signals> signals_;
    std::stop_source stop_;

    std::mutex lock_;  // guards what follows, up to running_
    std::condition_variable_any changed_;
    std::deque<Command> commands_;
    bool state_changed_ = false, scan_failed_ = false, audio_changed_ = false;
    bool looking_ = false;        // the app was not yet told that the search ended
    std::stop_source look_stop_;  // of the search that runs or waits to
    int running_ = 0;

    // Made by the server thread at the first command, before any other thread uses it.
    std::unique_ptr<Radio> radio_;
    std::atomic<bool> refused_told_{false};

    // The server thread's only.
    Facts facts_{};
    bool facts_told_ = false;
    std::unique_ptr<Scan> scan_;
    std::map<uint32_t, std::shared_ptr<Connection>> connections_;
    std::vector<std::shared_ptr<Connection>> ending_;
    std::map<uint32_t, std::unique_ptr<SocketLink>> sockets_;
    std::vector<std::unique_ptr<SocketLink>> ending_sockets_;
    bool audio_asked_ = false;
    unsigned long long opened_ = 0, opened_sockets_ = 0;

    // What waits for the user, what waits for Windows' lists, and what waits for devices nearby.
    std::unique_ptr<Worker> asking_, listing_, searching_;
    std::thread server_, writer_;
};

}  // namespace androdos::bluetooth
