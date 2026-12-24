// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// An app's notifications as Windows toasts (ACTIVITY-HOST.md, "Notifications").
// The app sends one message, gets one:
//   state                                        -> enabled | blocked | unasked
//   identity <name bytes> <size>\n<name><RGBA>   -> ok | failed
//   show <key> 0|1|2|3 0|1|2|3 <title bytes> <text bytes> [<label bytes>]...\n<title><text><label>...
//        (popup: 2 and 3 stay until the user answers, 3 an alarm; 1 a sound, 2 a dot on the app's icons, 3 both; at most three buttons)
//                                                -> popup | quiet | limited | blocked | failed
//   remove <key>                                 -> ok
// and gets events: clicked <key>, clicked <key> <button from 0>, dismissed <key> (by the user).
// Everything in them comes from the app and is not trusted: texts are bounded
// and escaped (notification_text.cpp), the icon is raw pixels this process
// writes as a PNG, a key is a number, and how often and how much Windows is
// asked to show is limited here. No text is ever logged.
//
// Windows knows a program without a package by an AppUserModelID registered
// for the user in HKCU (name, icon), without a shortcut or administrator
// rights. Each app has its own, the one its windows have, so Windows shows the
// app's name and icon and keeps a switch per app in its own settings. The
// registration lasts as long as the run; the manager removes one a killed
// engine left, with the app.
#include "notifications.h"
#include "background.h"
#include "device_access.h"
#include "ui_language.h"
#include <objbase.h>
#include <winrt/base.h>
#include <winrt/Windows.Data.Xml.Dom.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.UI.Notifications.h>
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iostream>
#include <syncstream>
#include <map>
#include <vector>

namespace androdos {
namespace {

namespace toasts = winrt::Windows::UI::Notifications;

constexpr size_t kMostShown = 50;  // Android's limit per app
constexpr size_t kLongestName = 64, kLongestTitle = 200, kLongestText = 1000, kLongestLabel = 40;
constexpr size_t kMostButtons = 3;  // as Android
constexpr unsigned kLargestIcon = 128;
constexpr int kMostDismissals = 2;  // then the app gets no more questions in this run
constexpr wchar_t kGroup[] = L"androdos";
// Toasts of a program that names an activator stay in the notification centre.
// Nothing is registered under this id: a click reaches this process as an event.
constexpr wchar_t kActivator[] = L"{43F55BF4-AB4B-4596-A135-96007D4D4146}";

std::wstring registration(const std::wstring& id) { return L"Software\\Classes\\AppUserModelId\\" + id; }
std::wstring tag(unsigned key) { return L"n" + std::to_wstring(key); }

// Numbers separated by single spaces, all of `text`.
bool numbers(const std::string& text, std::vector<unsigned>& values) {
    const char* at = text.data();
    const char* const end = at + text.size();
    for (size_t i = 0; i < values.size(); ++i) {
        if (i && (at == end || *at++ != ' ')) return false;
        const auto read = std::from_chars(at, end, values[i]);
        if (read.ec != std::errc{}) return false;
        at = read.ptr;
    }
    return at == end;
}

bool replace_file(const std::filesystem::path& path, const std::string& bytes) {
    const std::filesystem::path temporary = path.wstring() + L".new";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        out << bytes;
        if (!out.flush()) return false;
    }
    return MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

std::wstring test_folder() {
    wchar_t folder[MAX_PATH]{};
    const DWORD length = GetEnvironmentVariableW(L"ANDRODOS_NOTIFICATIONS_TEST", folder, MAX_PATH);
    return length && length < MAX_PATH ? std::wstring(folder) : std::wstring();
}

}  // namespace

struct NotificationBroker::Shown {
    std::wstring id;
    DWORD app = 0;
    std::mutex lock;
    AppChannel* channel = nullptr;  // null once the app ended
    toasts::ToastNotifier notifier{nullptr};
    std::map<unsigned, toasts::ToastNotification> toasts_by_key;
    bool registered = false;
    bool told = false;  // that Windows has notifications off, in a test

    // Every thread of this process that has no apartment is in the MTA.
    toasts::ToastNotifier& windows() {
        static const HRESULT ready = [] { CO_MTA_USAGE_COOKIE cookie{}; return CoIncrementMTAUsage(&cookie); }();
        winrt::check_hresult(ready);
        if (!notifier) notifier = toasts::ToastNotificationManager::CreateToastNotifier(id);
        return notifier;
    }

    // Both with the lock held.
    void remove(unsigned key) {
        if (!toasts_by_key.erase(key)) return;
        notice_gone(key);
        if (const std::wstring folder = test_folder(); !folder.empty()) DeleteFileW((std::filesystem::path(folder) / (std::to_wstring(key) + L".xml")).c_str());
        toasts::ToastNotificationManager::History().Remove(tag(key), kGroup, id);
    }
    void clear() {
        while (!toasts_by_key.empty()) remove(toasts_by_key.begin()->first);
    }

    // button: -1 for the notification itself, which opens the app; a button does
    // its work where the app is.
    void clicked(unsigned key, int button) {
        const std::lock_guard<std::mutex> hold(lock);
        if (!channel) return;
        if (button >= 0) {
            user_asked_app(app);
            std::osyncstream(std::cerr) << "ANDRODOS_NOTIFICATIONS clicked key=" << key << " button=" << button << "\n";
            channel->event("clicked " + std::to_string(key) + " " + std::to_string(button));
            return;
        }
        const bool front = bring_app_forward(app);  // an app in the background has no window until its intent opened one
        std::osyncstream(std::cerr) << "ANDRODOS_NOTIFICATIONS clicked key=" << key << " window_in_front=" << front << "\n";
        channel->event("clicked " + std::to_string(key));
    }

    void dismissed(unsigned key) {
        const std::lock_guard<std::mutex> hold(lock);
        if (!channel || !toasts_by_key.erase(key)) return;
        notice_gone(key);
        if (const std::wstring folder = test_folder(); !folder.empty()) DeleteFileW((std::filesystem::path(folder) / (std::to_wstring(key) + L".xml")).c_str());
        channel->event("dismissed " + std::to_string(key));
    }
};

NotificationBroker::NotificationBroker(std::filesystem::path home, DWORD app)
    : home_(std::move(home)), app_(app), shown_(std::make_shared<Shown>()),
      channel_(2 * kLargestIcon * kLargestIcon * 4, [this](const std::string& message) { return answer(message); }) {
    shown_->id = L"AndroDos.App." + home_.filename().wstring();
    shown_->app = app;
}

NotificationBroker::~NotificationBroker() {
    if (test_.joinable()) test_.join();
}

std::string NotificationBroker::open(HANDLE process, int target) {
    target_ = target;
    shown_->channel = &channel_;
    const std::string handles = channel_.open(process, true);
    if (handles != "failed" && !test_folder().empty() && !test_.joinable()) test_ = std::thread([this] { test_events(); });
    return handles;
}

bool NotificationBroker::finish() {
    bool registered = false;
    {
        const std::lock_guard<std::mutex> hold(shown_->lock);
        shown_->channel = nullptr;
        registered = shown_->registered;
        while (!shown_->toasts_by_key.empty()) {
            notice_gone(shown_->toasts_by_key.begin()->first);
            shown_->toasts_by_key.erase(shown_->toasts_by_key.begin());
        }
    }
    if (test_.joinable()) test_.join();
    if (!channel_.finish()) return false;
    if (!registered) return true;
    try {
        toasts::ToastNotificationManager::History().Clear(shown_->id);
    } catch (const winrt::hresult_error& error) {
        std::osyncstream(std::cerr) << "ANDRODOS_NOTIFICATIONS clear error=0x" << std::hex << static_cast<unsigned long>(error.code()) << std::dec << "\n";
    }
    RegDeleteTreeW(HKEY_CURRENT_USER, registration(shown_->id).c_str());
    DeleteFileW((home_ / L"notification-icon.png").c_str());
    return true;
}

NotificationDecision NotificationBroker::decision() const {
    const std::wstring path = (home_ / L"notifications.txt").wstring();
    HANDLE file = INVALID_HANDLE_VALUE;
    // The manager may be writing it at this moment.
    for (int attempt = 0; file == INVALID_HANDLE_VALUE && attempt < 10; ++attempt) {
        file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE) break;
        if (GetLastError() == ERROR_FILE_NOT_FOUND) return NotificationDecision::Unasked;
        Sleep(20);
    }
    if (file == INVALID_HANDLE_VALUE) return NotificationDecision::Denied;
    char text[64];
    DWORD count = 0;
    const bool read = ReadFile(file, text, sizeof(text), &count, nullptr) != FALSE;
    CloseHandle(file);
    return read ? parse_notification_file(std::string(text, count)) : NotificationDecision::Denied;
}

std::string NotificationBroker::ask(const std::wstring& title) {
    const NotificationDecision before = decision();
    if (before != NotificationDecision::Unasked) return before == NotificationDecision::Allowed ? "allowed" : "denied";
    if (dismissed_ >= kMostDismissals) return "denied";
    // "The app asks to show notifications in Windows: ... Allow it? The answer is
    // kept, and you can change it in AndroDos, in the app's details. Cancel: not now."
    const UiLanguage language = ui_language();
    const std::wstring text = ui_text(language,
        L"\u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4 \u05DE\u05D1\u05E7\u05E9\u05EA \u05DC\u05D4\u05E6\u05D9\u05D2 \u05D4\u05EA\u05E8\u05D0\u05D5\u05EA \u05D1\u2011Windows:\n\n",
        L"This app asks to show notifications in Windows:\n\n",
        L"Cette application demande \u00E0 afficher des notifications dans Windows\u00A0:\n\n") + app_name(home_) + ui_text(language,
        L"\n\n\u05DC\u05D0\u05E4\u05E9\u05E8? \u05D4\u05EA\u05E9\u05D5\u05D1\u05D4 \u05E0\u05E9\u05DE\u05E8\u05EA, \u05D5\u05D0\u05E4\u05E9\u05E8 \u05DC\u05E9\u05E0\u05D5\u05EA \u05D0\u05D5\u05EA\u05D4 "
        L"\u05D1\u2011AndroDos, \u05D1\u05E4\u05E8\u05D8\u05D9 \u05D4\u05D0\u05E4\u05DC\u05D9\u05E7\u05E6\u05D9\u05D4. \u05D1\u05D9\u05D8\u05D5\u05DC: \u05DC\u05D0 \u05E2\u05DB\u05E9\u05D9\u05D5.",
        L"\n\nAllow it? The answer is kept, and you can change it in AndroDos, in the app's details. Cancel: not now.",
        L"\n\nL\u2019autoriser\u00A0? La r\u00E9ponse est conserv\u00E9e, et vous pouvez la modifier dans AndroDos, "
        L"dans les d\u00E9tails de l\u2019application. Annuler\u00A0: pas maintenant.");
    const int answer = ask_user(text, title);
    if (answer != IDYES && answer != IDNO) {
        ++dismissed_;
        std::osyncstream(std::cerr) << "ANDRODOS_NOTIFICATIONS question=dismissed\n";
        return "unasked";
    }
    const NotificationDecision chosen = answer == IDYES ? NotificationDecision::Allowed : NotificationDecision::Denied;
    const bool kept = replace_file(home_ / L"notifications.txt", notification_file(chosen));
    std::osyncstream(std::cerr) << "ANDRODOS_NOTIFICATIONS question=" << (!kept ? "not-kept" : answer == IDYES ? "allowed" : "denied") << "\n";
    return kept && answer == IDYES ? "allowed" : "denied";
}

std::string NotificationBroker::answer(const std::string& message) {
    const size_t end = std::min(message.find('\n'), message.size());
    const std::string head = message.substr(0, end), body = message.substr(std::min(end + 1, message.size()));
    const size_t space = std::min(head.find(' '), head.size());
    const std::string verb = head.substr(0, space), arguments = head.substr(std::min(space + 1, head.size()));
    try {
        if (verb == "state") return state();
        if (verb == "identity") return identity(arguments, body);
        if (verb == "show") return show(arguments, body);
        if (verb == "remove") {
            std::vector<unsigned> key(1);
            if (!numbers(arguments, key)) return "failed";
            const std::lock_guard<std::mutex> hold(shown_->lock);
            shown_->remove(key[0]);
            return "ok";
        }
    } catch (const winrt::hresult_error& error) {
        std::osyncstream(std::cerr) << "ANDRODOS_NOTIFICATIONS " << (verb == "show" || verb == "remove" || verb == "state" ? verb : "request") << " error=0x" << std::hex
                  << static_cast<unsigned long>(error.code()) << std::dec << "\n";
        return verb == "state" ? "blocked" : "failed";
    }
    return "failed";
}

std::string NotificationBroker::state() {
    const NotificationDecision decided = decision();
    const std::lock_guard<std::mutex> hold(shown_->lock);
    if (decided == NotificationDecision::Denied || (decided == NotificationDecision::Unasked && target_ >= 33)) {
        shown_->clear();  // the user changed it while the app runs
        return decided == NotificationDecision::Denied ? "blocked" : "unasked";
    }
    // Windows' own switches: for this app, for all of them, or by a policy.
    unsigned long setting = 0;
    try {
        setting = static_cast<unsigned long>(shown_->windows().Setting());
    } catch (const winrt::hresult_error& error) {
        setting = static_cast<unsigned long>(error.code());
        if (setting == static_cast<unsigned long>(HRESULT_FROM_WIN32(ERROR_NOT_FOUND))) setting = 0;  // no notification yet, so no switch either
    }
    if (setting && !test_folder().empty() && !shown_->told) {  // the test goes on without Windows' part, and says so
        std::osyncstream(std::cerr) << "ANDRODOS_NOTIFICATIONS windows setting=0x" << std::hex << setting << std::dec << "\n";
        shown_->told = true;
    }
    return !setting || !test_folder().empty() ? "enabled" : "blocked";
}

std::string NotificationBroker::identity(const std::string& arguments, const std::string& body) {
    std::vector<unsigned> sizes(2);
    if (!numbers(arguments, sizes) || sizes[0] > body.size() || sizes[1] > kLargestIcon) return "failed";
    std::string known;  // as the manager calls the app; without it, as the app does
    std::getline(std::ifstream(home_ / L"app-name.txt", std::ios::binary), known);
    std::string shown = notification_text(known, kLongestName, TextKind::Name);
    if (shown.empty()) shown = notification_text(body.substr(0, sizes[0]), kLongestName, TextKind::Name);
    const std::wstring name = shown.empty() ? home_.filename().wstring() : std::wstring(winrt::to_hstring(shown));
    const std::string picture = png_of(body.substr(sizes[0]), sizes[1]);
    const std::filesystem::path icon = home_ / L"notification-icon.png";
    const bool pictured = !picture.empty() && replace_file(icon, picture);
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, registration(shown_->id).c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) return "failed";
    const auto write = [key](const wchar_t* value, const std::wstring& text) {
        return RegSetValueExW(key, value, 0, REG_SZ, reinterpret_cast<const BYTE*>(text.c_str()), static_cast<DWORD>((text.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
    };
    const bool written = write(L"DisplayName", name) && write(L"CustomActivator", kActivator) && (!pictured || write(L"IconUri", icon.wstring()));
    RegCloseKey(key);
    const std::lock_guard<std::mutex> hold(shown_->lock);
    shown_->registered = true;
    return written ? "ok" : "failed";
}

std::string NotificationBroker::show(const std::string& arguments, const std::string& body) {
    std::vector<unsigned> values(static_cast<size_t>(std::count(arguments.begin(), arguments.end(), ' ')) + 1);
    if (values.size() < 5 || values.size() > 5 + kMostButtons || !numbers(arguments, values)) return "failed";
    std::vector<std::string> parts;  // title, text, labels
    size_t at = 0;
    for (size_t i = 3; i < values.size(); ++i) {
        if (values[i] > body.size() - at) return "failed";
        parts.push_back(body.substr(at, values[i]));
        at += values[i];
    }
    const unsigned key = values[0];
    if (state() != "enabled") return "blocked";
    const std::string title = notification_text(parts[0], kLongestTitle, TextKind::Line);
    const std::string text = notification_text(parts[1], kLongestText, TextKind::Lines);
    ToastLook look;
    for (size_t i = 2; i < parts.size(); ++i) {
        const std::string label = notification_text(parts[i], kLongestLabel, TextKind::Line);
        look.buttons.push_back(label.empty() ? "\xE2\x80\xA6" : label);
    }
    look.open = winrt::to_string(ui_text(ui_language(), L"\u05E4\u05EA\u05D9\u05D7\u05D4", L"Open", L"Ouvrir"));
    const uint64_t now = GetTickCount64();
    const std::lock_guard<std::mutex> hold(shown_->lock);
    if (!shown_->registered) return "failed";
    const bool first = !shown_->toasts_by_key.count(key);
    if ((first && shown_->toasts_by_key.size() >= kMostShown) || !limit_.change(now)) return "limited";
    const bool popup = values[1] && limit_.popup(now);
    look.sound = popup && (values[2] & 1);
    look.stay = !popup || values[1] == 1 ? ToastStay::Popup : values[1] == 3 ? ToastStay::Alarm : ToastStay::Reminder;
    const std::string xml = toast_xml(key, title, text, look);
    winrt::Windows::Data::Xml::Dom::XmlDocument document;
    document.LoadXml(winrt::to_hstring(xml));
    toasts::ToastNotification toast(document);
    toast.Tag(tag(key));
    toast.Group(kGroup);
    toast.SuppressPopup(!popup);
    const std::weak_ptr<Shown> weak = shown_;
    toast.Activated([weak, key](const auto&, const winrt::Windows::Foundation::IInspectable& what) {
        const auto chosen = what.try_as<toasts::ToastActivatedEventArgs>();
        if (const auto s = weak.lock()) s->clicked(key, chosen ? toast_button(winrt::to_string(chosen.Arguments())) : -1);
    });
    toast.Dismissed([weak, key](const auto&, const toasts::ToastDismissedEventArgs& why) {
        if (why.Reason() != toasts::ToastDismissalReason::UserCanceled) return;
        if (const auto s = weak.lock()) s->dismissed(key);
    });
    toast.Failed([](const auto&, const toasts::ToastFailedEventArgs& why) {
        std::osyncstream(std::cerr) << "ANDRODOS_NOTIFICATIONS not shown error=0x" << std::hex << static_cast<unsigned long>(why.ErrorCode()) << std::dec << "\n";
    });
    try {
        shown_->windows().Show(toast);
    } catch (const winrt::hresult_error& error) {
        if (test_folder().empty()) throw;
        std::osyncstream(std::cerr) << "ANDRODOS_NOTIFICATIONS not shown error=0x" << std::hex << static_cast<unsigned long>(error.code()) << std::dec << "\n";
    }
    shown_->toasts_by_key.insert_or_assign(key, toast);
    if (!(values[2] & 2)) notice_gone(key);  // it had a dot, and goes on without
    else if (first || popup) notice_shown(key);
    if (const std::wstring folder = test_folder(); !folder.empty())
        replace_file(std::filesystem::path(folder) / (std::to_wstring(key) + L".xml"), xml);
    if (first || popup)
        std::osyncstream(std::cerr) << "ANDRODOS_NOTIFICATIONS show key=" << key << " popup=" << popup << " sound=" << look.sound
                                    << " stays=" << (look.stay != ToastStay::Popup) << " buttons=" << look.buttons.size() << "\n";
    return popup ? "popup" : "quiet";
}

// Tests only: a hosted runner has nobody to click. A file click-<key>,
// click-<key>-<button> or dismiss-<key> in the folder that ANDRODOS_NOTIFICATIONS_TEST names (read by
// this process; the app never sees it) does what Windows' event does.
void NotificationBroker::test_events() {
    const std::filesystem::path folder = test_folder();
    for (;; Sleep(100)) {
        {
            const std::lock_guard<std::mutex> hold(shown_->lock);
            if (!shown_->channel) return;
        }
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(folder, error)) {
            const std::string name = entry.path().filename().string();
            const bool click = name.rfind("click-", 0) == 0;
            std::string which = name.substr(name.find('-') + 1);
            const size_t button = click ? which.find('-') : std::string::npos;
            if (button != std::string::npos) which[button] = ' ';
            std::vector<unsigned> key(button == std::string::npos ? 1 : 2);
            if ((!click && name.rfind("dismiss-", 0) != 0) || !numbers(which, key)) continue;
            std::error_code gone;
            if (!std::filesystem::remove(entry.path(), gone)) continue;
            if (click) shown_->clicked(key[0], key.size() > 1 ? static_cast<int>(key[1]) : -1);
            else shown_->dismissed(key[0]);
        }
    }
}

}  // namespace androdos
