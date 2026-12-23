// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
#include "bluetooth_socket.h"
#include <algorithm>

namespace androdos::bluetooth {

using Clock = std::chrono::steady_clock;

SocketLink::SocketLink(uint32_t id, std::unique_ptr<Stream> stream, SocketHooks hooks) : id_(id), stream_(std::move(stream)), hooks_(std::move(hooks)) {}

void SocketLink::start() {
    threads_ = 1;
    hooks_.run(reader_, [this] { read_loop(); });
}

// The last word about it.
void SocketLink::finish_with(uint8_t status) {
    if (!told_) hooks_.put(Writer(kSocketClosed, id_).u8(status).take());
    told_ = true;
    stop_.request_stop();
}

void SocketLink::write(Bytes value) {
    const std::lock_guard<std::mutex> hold(lock_);
    if (told_ || closing_) return;
    waiting_ += value.size();
    if (!connected_ || waiting_ > kSocketWindow) {  // the app was not told that there is room
        finish_with(kError);
        return;
    }
    written_.push_back(std::move(value));
    changed_.notify_all();
}

void SocketLink::more(uint32_t bytes) {
    const std::lock_guard<std::mutex> hold(lock_);
    window_ = std::min(window_ + bytes, kSocketWindow);  // both at most kSocketWindow
    changed_.notify_all();
}

void SocketLink::close() {
    const std::lock_guard<std::mutex> hold(lock_);
    if (closing_) return;
    closing_ = true;
    until_ = Clock::now() + std::chrono::seconds(3);
    if (!connected_ || waiting_ == 0) finish_with(kSuccess);
}

void SocketLink::end(uint8_t status) {
    const std::lock_guard<std::mutex> hold(lock_);
    finish_with(status);
}

bool SocketLink::done() {
    const std::lock_guard<std::mutex> hold(lock_);
    if (closing_ && Clock::now() > until_) finish_with(kSuccess);
    return threads_ == 0;
}

void SocketLink::join() {
    reader_.join();
    if (writer_.joinable()) writer_.join();
}

void SocketLink::read_loop() {
    const std::stop_token stop = stop_.get_token();
    uint8_t channel = 0;
    const uint8_t status = hooks_.ready(stop) ? stream_->connect(stop, channel) : kInsufficientAuthentication;
    std::unique_lock<std::mutex> hold(lock_);
    if (status != kSuccess || told_) {
        finish_with(status == kSuccess ? kError : status);
        --threads_;
        return;
    }
    connected_ = true;
    hooks_.put(Writer(kSocketOpened, id_).u8(channel).take());
    ++threads_;
    hooks_.run(writer_, [this] { write_loop(); });
    Bytes data(kMostData);
    while (changed_.wait(hold, stop, [&] { return window_ > 0; }) && !stop.stop_requested()) {
        const size_t most = std::min<size_t>(window_, data.size());
        hold.unlock();
        const size_t size = std::min(stream_->read(stop, data.data(), most), most);
        hold.lock();
        if (!size) break;
        window_ -= static_cast<uint32_t>(size);
        if (!told_ && !closing_) hooks_.put(Writer(kSocketData, id_).raw(data.data(), size).take());
    }
    finish_with(kSuccess);  // the device ended it, or it has ended
    --threads_;
}

void SocketLink::write_loop() {
    const std::stop_token stop = stop_.get_token();
    std::unique_lock<std::mutex> hold(lock_);
    while (changed_.wait(hold, stop, [&] { return !written_.empty(); }) && !stop.stop_requested()) {
        const Bytes value = std::move(written_.front());
        written_.pop_front();
        hold.unlock();
        const bool okay = stream_->write(stop, value.data(), value.size());
        hold.lock();
        waiting_ -= value.size();
        if (!okay || (closing_ && waiting_ == 0)) {
            finish_with(okay ? kSuccess : kError);
            break;
        }
        if (!told_) hooks_.put(Writer(kSocketTaken, id_).u32(static_cast<uint32_t>(value.size())).take());
    }
    --threads_;
}

}  // namespace androdos::bluetooth
