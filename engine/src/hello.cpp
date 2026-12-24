// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows Hello for an app that asks to check that its user is there
// (art/framework/HELLO-HOST.md), outside the AppContainer. The app sends one
// message, gets one (AppChannel):
//   state               -> ready | none | unset | blocked | busy
//   verify <n> <title>  -> asking | busy | failed
//   cancel <n>          -> left
// and one event for every "asking": <n> verified | canceled | locked | none |
// unset | blocked | busy.
// Only the answer comes back: not who the user is and not how they were
// recognised (Windows does not tell). Windows' own box asks; above the title,
// which is the app's and is not trusted, it names the app as AndroDos knows
// it. One question at a time. Every byte of a message is untrusted.
#include "hello.h"
#include "desktop_text.h"
#include "device_access.h"
#include "ui_language.h"
#include <algorithm>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <syncstream>
#include <utility>
#include <vector>

namespace androdos {
namespace {

constexpr size_t kLongestMessage = 2048;

// ANDRODOS_HELLO_TEST=<state>[,<answer>…], read from the engine's own
// environment: a PC with that state whose user gives these answers in turn;
// "wait" is a user who does nothing.
class TestHello final : public HelloVerifier {
public:
    explicit TestHello(const std::wstring& script) {
        std::string word;
        for (const wchar_t c : script + L",") {
            if (c != L',') word += static_cast<char>(c);
            else words_.push_back(std::exchange(word, {}));
        }
    }
    std::string state() override { return words_.front(); }
    std::string verify(DWORD, const std::wstring&, HANDLE stop) override {
        const std::string answer = next_ < words_.size() ? words_[next_++] : "canceled";
        if (answer != "wait") return answer;
        WaitForSingleObject(stop, INFINITE);
        return "canceled";
    }

private:
    std::vector<std::string> words_;
    size_t next_ = 1;
};

std::unique_ptr<HelloVerifier> make_verifier() {
    wchar_t text[128]{};
    const DWORD size = GetEnvironmentVariableW(L"ANDRODOS_HELLO_TEST", text, 128);
    if (size && size < 128) return std::make_unique<TestHello>(text);
    return windows_hello();
}

std::wstring wide(const std::string& text) {
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(size > 0 ? size : 0), L'\0');
    if (size > 0) MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

}  // namespace

HelloBroker::HelloBroker(std::filesystem::path home, DWORD app)
    : home_(std::move(home)), app_(app), verifier_(make_verifier()), stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
      channel_(kLongestMessage, [this](const std::string& message) { return answer(message); }) {
    if (!stop_) throw std::runtime_error("Windows Hello event: " + std::to_string(GetLastError()));
}

HelloBroker::~HelloBroker() {
    if (stop_) CloseHandle(stop_);
}

bool HelloBroker::finish() {
    finished_ = true;
    if (!channel_.finish()) return false;  // no new question from here on
    SetEvent(stop_);
    if (!question_.joinable()) return true;
    if (WaitForSingleObject(reinterpret_cast<HANDLE>(question_.native_handle()), 10000) != WAIT_OBJECT_0) return false;
    question_.join();
    return true;
}

std::string HelloBroker::answer(const std::string& message) {
    if (message == "state") return verifier_->state();
    if (message.rfind("verify ", 0) == 0) return verify(message.substr(7));
    if (message.rfind("cancel ", 0) == 0) {
        if (asking_ && message.substr(7) == asked_) SetEvent(stop_);
        return "left";
    }
    return "failed";
}

std::string HelloBroker::verify(const std::string& arguments) {
    const size_t space = arguments.find(' ');
    const std::string number = arguments.substr(0, space);
    if (number.empty() || number.size() > 18 || !std::all_of(number.begin(), number.end(), [](char c) { return c >= '0' && c <= '9'; }) || finished_) return "failed";
    if (asking_) return "busy";
    if (question_.joinable()) question_.join();  // the last one has its answer
    const std::wstring title = space == std::string::npos ? std::wstring() : shown_name(wide(arguments.substr(space + 1)));
    const std::wstring text = ui_text(ui_language(),
        L"\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05DE\u05D1\u05E7\u05E9\u05EA \u05D0\u05D9\u05DE\u05D5\u05EA \u05D6\u05D4\u05D5\u05EA:\n",
        L"The app asks to check that it is you:\n",
        L"L\u2019application demande \u00E0 v\u00E9rifier votre identit\u00E9\u00A0:\n") + app_name(home_) + (title.empty() ? std::wstring() : L"\n\u201C" + title + L"\u201D");
    asked_ = number;
    ResetEvent(stop_);
    asking_ = true;
    question_ = std::thread([this, number, text] {
        const std::string result = verifier_->verify(app_, text, stop_);
        std::osyncstream(std::cerr) << "ANDRODOS_HELLO answer=" << result << "\n";
        asking_ = false;
        channel_.event(number + " " + result);
    });
    return "asking";
}

}  // namespace androdos
