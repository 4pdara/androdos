// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// One RFCOMM socket of an app in the broker (art/framework/BLUETOOTH-HOST.md,
// "Sockets"): what the device sends goes to the app as far as the app has room,
// what the app writes goes to the device as fast as that takes it. Portable.
#pragma once
#include "bluetooth_radio.h"
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace androdos::bluetooth {

struct SocketHooks {
    std::function<void(Bytes event)> put;            // to the app; does not wait
    std::function<bool(std::stop_token stop)> ready;  // before the connection: paired, where that is needed
    std::function<void(std::thread&, std::function<void()>)> run;
};

// All but the threads' own part is called by the session's server thread.
class SocketLink {
public:
    SocketLink(uint32_t id, std::unique_ptr<Stream> stream, SocketHooks hooks);
    void start();
    void write(Bytes value);
    void more(uint32_t bytes);
    // The app closed it: what it wrote before still goes out, for a few seconds.
    void close();
    // Closes it now.
    void end(uint8_t status);
    // Ends one that was closed and whose device takes nothing; whether its threads are done.
    bool done();
    void join();

private:
    void read_loop();
    void write_loop();
    void finish_with(uint8_t status);  // with lock_ held

    const uint32_t id_;
    const std::unique_ptr<Stream> stream_;
    const SocketHooks hooks_;
    std::stop_source stop_;
    std::mutex lock_;
    std::condition_variable_any changed_;
    std::deque<Bytes> written_;
    size_t waiting_ = 0;                  // bytes of written_, and of the one that goes out
    uint32_t window_ = kSocketWindow;     // bytes the app has room for
    bool connected_ = false, closing_ = false, told_ = false;
    int threads_ = 0;
    std::chrono::steady_clock::time_point until_{};
    std::thread reader_, writer_;
};

}  // namespace androdos::bluetooth
