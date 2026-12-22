// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// An app's notifications as Windows notifications (art/framework/ACTIVITY-HOST.md,
// "Notifications"): the engine's part outside the AppContainer. See notifications.cpp.
#pragma once
#include "app_channel.h"
#include "notification_text.h"
#include <filesystem>
#include <memory>
#include <string>
#include <thread>

namespace androdos {

class NotificationBroker {
public:
    // home: DATA_ROOT\APP_ID, which the app cannot write to; app: its process id.
    NotificationBroker(std::filesystem::path home, DWORD app);
    ~NotificationBroker();
    NotificationBroker(const NotificationBroker&) = delete;
    NotificationBroker& operator=(const NotificationBroker&) = delete;
    // target: the app's target SDK. An app for Android 13 or newer asks the
    // user first; an older one shows notifications until the user turns them off.
    std::string open(HANDLE process, int target);
    // Asks the user when there is no decision yet: "allowed", "denied" or
    // "unasked" (closed without an answer; not kept).
    std::string ask(const std::wstring& title);
    // After the app process ended: its notifications go too, for nobody is
    // left to answer them. False as AppChannel::finish.
    bool finish();

private:
    struct Shown;
    std::string answer(const std::string& message);
    std::string identity(const std::string& arguments, const std::string& body);
    std::string show(const std::string& arguments, const std::string& body);
    std::string state();
    NotificationDecision decision() const;
    void test_events();
    const std::filesystem::path home_;
    const DWORD app_;
    int target_ = 0;
    int dismissed_ = 0;
    NotificationLimit limit_;
    // What Windows' events use; it outlives them.
    std::shared_ptr<Shown> shown_;
    std::thread test_;
    AppChannel channel_;
};

}  // namespace androdos
