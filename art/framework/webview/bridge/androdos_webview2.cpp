// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
//
// AndroDosWebView2.dll: the native library of the AndroDos WebView provider
// (com.androdos.webview, art/framework/WEBVIEW-HOST.md milestone 2). The
// original WebViewFactory loads it through WebViewLibraryLoader (the
// provider's meta-data com.android.webview.WebViewLibrary); its JNI side is
// in the engine (art/windows/java/framework_webview.cpp), which calls this
// library through androdos_webview2_abi.h on the engine's window thread.
//
// It hosts Microsoft Edge WebView2 (the Evergreen runtime that is part of
// Windows; never shipped by AndroDos) with the public WebView2 API only (SDK
// and static loader pinned in art/framework/webview2-sdk.lock.json): one
// environment per app (user data folder under the app's data directory, in
// the runtime folder the engine verified), one windowed controller per
// android.webkit.WebView, parented to the activity's window at the view's
// position and clipped to its visible part. Everything runs in the app's
// AppContainer; the engine's job admits only msedgewebview2.exe children.
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <objbase.h>
#include <shlwapi.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <cwchar>
#include <cwctype>
#include <exception>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "WebView2.h"
#include "androdos_webview2_abi.h"
#include "swipe_script.h"

namespace {

// ------------------------------------------------------------------ helpers
template <class T> class Com {
    T* p_ = nullptr;
public:
    Com() = default;
    Com(const Com& other) : p_(other.p_) { if (p_) p_->AddRef(); }
    Com& operator=(const Com& other) { if (this != &other) { reset(); p_ = other.p_; if (p_) p_->AddRef(); } return *this; }
    ~Com() { reset(); }
    void reset() { if (p_) { p_->Release(); p_ = nullptr; } }
    void attach(T* p) { if (p) p->AddRef(); reset(); p_ = p; }
    T** out() { reset(); return &p_; }
    void** out_void() { reset(); return reinterpret_cast<void**>(&p_); }
    T* get() const { return p_; }
    T* operator->() const { return p_; }
    explicit operator bool() const { return p_ != nullptr; }
};

// A COM callback object for any single-method WebView2 handler interface.
template <class I, class Signature> class Handler;
template <class I, class... Args> class Handler<I, HRESULT (STDMETHODCALLTYPE I::*)(Args...)> : public I {
    std::atomic<ULONG> refs_{1};
    IID iid_;
    std::function<HRESULT(Args...)> fn_;
public:
    Handler(const IID& iid, std::function<HRESULT(Args...)> fn) : iid_(iid), fn_(std::move(fn)) {}
    virtual ~Handler() = default;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, iid_)) { *object = static_cast<I*>(this); AddRef(); return S_OK; }
        *object = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG left = --refs_; if (!left) delete this; return left; }
    HRESULT STDMETHODCALLTYPE Invoke(Args... args) override { return fn_(args...); }
};
template <class I, class F> I* callback(const IID& iid, F fn) {
    return new Handler<I, decltype(&I::Invoke)>(iid, fn);
}

std::wstring take(LPWSTR text) {
    std::wstring value = text ? text : L"";
    if (text) CoTaskMemFree(text);
    return value;
}
double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}
std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}
// The runtime's writers hold the C runtime's stderr lock for each of their
// lines (os_bootstrap.cpp). Theirs is msvcrt.dll's and this library has a C
// runtime of its own, so it takes the lock from there: no line lands inside
// another. A stream there is 48 bytes (its public x64 _iobuf).
struct RuntimeStderr {
    void* stream = nullptr;
    void (__cdecl* lock)(void*) = nullptr;
    void (__cdecl* unlock)(void*) = nullptr;
    RuntimeStderr() {
        const HMODULE crt = GetModuleHandleW(L"msvcrt.dll");
        if (!crt) return;
        const auto streams = reinterpret_cast<char* (__cdecl*)()>(GetProcAddress(crt, "__iob_func"));
        lock = reinterpret_cast<void (__cdecl*)(void*)>(GetProcAddress(crt, "_lock_file"));
        unlock = reinterpret_cast<void (__cdecl*)(void*)>(GetProcAddress(crt, "_unlock_file"));
        if (streams && lock && unlock) stream = streams() + 2 * 48;
    }
};
// Diagnostics go to the process's standard error (the engine's stream).
void log_line(const std::string& line) {
    static const RuntimeStderr runtime;
    const std::string text = "ANDRODOS_WEBVIEW_BRIDGE " + line + "\n";
    DWORD written = 0;
    if (runtime.stream) runtime.lock(runtime.stream);
    WriteFile(GetStdHandle(STD_ERROR_HANDLE), text.data(), static_cast<DWORD>(text.size()), &written, nullptr);
    if (runtime.stream) runtime.unlock(runtime.stream);
}
// How a page's loading goes, without its address (a problem report holds the log). The first lines only.
void log_loading(int32_t view, const std::string& what) {
    static int lines = 0;
    if (lines < 80 && ++lines) log_line("page view=" + std::to_string(view) + " " + what);
}
std::string hex(HRESULT hr) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08lx", static_cast<unsigned long>(hr));
    return buffer;
}
bool starts_with(const std::wstring& text, const wchar_t* prefix) {
    const size_t n = wcslen(prefix);
    return text.size() >= n && _wcsnicmp(text.c_str(), prefix, n) == 0;
}

// An owned copy of a message (commands queued until their view exists).
struct Owned {
    int32_t view = 0, kind = 0;
    int64_t id = 0;
    bool has1 = false, has2 = false, has3 = false;
    std::wstring s1, s2, s3;
    std::vector<int32_t> ints;
    std::vector<uint8_t> bytes;
    void* window = nullptr;
    static Owned of(const AdwMessage& m) {
        Owned o;
        o.view = m.view; o.kind = m.kind; o.id = m.id; o.window = m.window;
        if (m.s1) { o.has1 = true; o.s1 = m.s1; }
        if (m.s2) { o.has2 = true; o.s2 = m.s2; }
        if (m.s3) { o.has3 = true; o.s3 = m.s3; }
        if (m.ints && m.int_count > 0) o.ints.assign(m.ints, m.ints + m.int_count);
        if (m.bytes && m.byte_count) o.bytes.assign(m.bytes, m.bytes + m.byte_count);
        return o;
    }
    AdwMessage message() const {
        AdwMessage m{};
        m.view = view; m.kind = kind; m.id = id; m.window = window;
        m.s1 = has1 ? s1.c_str() : nullptr; m.s2 = has2 ? s2.c_str() : nullptr; m.s3 = has3 ? s3.c_str() : nullptr;
        m.ints = ints.empty() ? nullptr : ints.data(); m.int_count = static_cast<int32_t>(ints.size());
        m.bytes = bytes.empty() ? nullptr : bytes.data(); m.byte_count = static_cast<uint32_t>(bytes.size());
        return m;
    }
};

// ------------------------------------------------------------- event sink
AdwEventSink g_sink = nullptr;
void* g_context = nullptr;
void emit(int32_t view, int32_t kind, int64_t id, const std::wstring* s1 = nullptr, const std::wstring* s2 = nullptr,
          const std::wstring* s3 = nullptr, const std::vector<int32_t>& ints = {}, const std::vector<uint8_t>* bytes = nullptr) {
    if (!g_sink) return;
    AdwMessage m{};
    m.view = view; m.kind = kind; m.id = id;
    m.s1 = s1 ? s1->c_str() : nullptr; m.s2 = s2 ? s2->c_str() : nullptr; m.s3 = s3 ? s3->c_str() : nullptr;
    m.ints = ints.empty() ? nullptr : ints.data(); m.int_count = static_cast<int32_t>(ints.size());
    m.bytes = bytes && !bytes->empty() ? bytes->data() : nullptr; m.byte_count = bytes ? static_cast<uint32_t>(bytes->size()) : 0;
    g_sink(g_context, &m);
}

// ------------------------------------------------- environment options
// The environment options the loader reads: the minimum runtime the engine
// admits, no single sign-on, the app's language, and the custom scheme
// "content" (Android's content:// URIs reach the app's shouldInterceptRequest).
class SchemeRegistration : public ICoreWebView2CustomSchemeRegistration {
    std::atomic<ULONG> refs_{1};
    std::wstring name_;
    BOOL secure_ = TRUE, authority_ = TRUE;
    std::vector<std::wstring> origins_{L"*"};
public:
    explicit SchemeRegistration(std::wstring name) : name_(std::move(name)) {}
    virtual ~SchemeRegistration() = default;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ICoreWebView2CustomSchemeRegistration)) {
            *object = static_cast<ICoreWebView2CustomSchemeRegistration*>(this); AddRef(); return S_OK;
        }
        *object = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG left = --refs_; if (!left) delete this; return left; }
    HRESULT STDMETHODCALLTYPE get_SchemeName(LPWSTR* value) override {
        if (!value) return E_POINTER;
        const size_t bytes = (name_.size() + 1) * sizeof(wchar_t);
        *value = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
        if (!*value) return E_OUTOFMEMORY;
        memcpy(*value, name_.c_str(), bytes);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_TreatAsSecure(BOOL* value) override { if (!value) return E_POINTER; *value = secure_; return S_OK; }
    HRESULT STDMETHODCALLTYPE put_TreatAsSecure(BOOL value) override { secure_ = value; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetAllowedOrigins(UINT32* count, LPWSTR** origins) override {
        if (!count || !origins) return E_POINTER;
        *count = static_cast<UINT32>(origins_.size());
        *origins = static_cast<LPWSTR*>(CoTaskMemAlloc(sizeof(LPWSTR) * origins_.size()));
        if (!*origins) return E_OUTOFMEMORY;
        for (size_t i = 0; i < origins_.size(); ++i) {
            const size_t bytes = (origins_[i].size() + 1) * sizeof(wchar_t);
            (*origins)[i] = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
            if ((*origins)[i]) memcpy((*origins)[i], origins_[i].c_str(), bytes);
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetAllowedOrigins(UINT32 count, LPCWSTR* origins) override {
        origins_.clear();
        for (UINT32 i = 0; i < count; ++i) origins_.push_back(origins[i] ? origins[i] : L"");
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_HasAuthorityComponent(BOOL* value) override { if (!value) return E_POINTER; *value = authority_; return S_OK; }
    HRESULT STDMETHODCALLTYPE put_HasAuthorityComponent(BOOL value) override { authority_ = value; return S_OK; }
};

class EnvironmentOptions : public ICoreWebView2EnvironmentOptions, public ICoreWebView2EnvironmentOptions4,
                           public ICoreWebView2EnvironmentOptions8 {
    std::atomic<ULONG> refs_{1};
    std::wstring arguments_, language_, target_;
    BOOL single_sign_on_ = FALSE;
    // Thin bars over the page that go away, as Android's: Windows' own take their width from the page, which then
    // no longer fits and scrolls sideways too (Wikipedia).
    COREWEBVIEW2_SCROLLBAR_STYLE scroll_bars_ = COREWEBVIEW2_SCROLLBAR_STYLE_FLUENT_OVERLAY;
    std::vector<ICoreWebView2CustomSchemeRegistration*> schemes_;
    static HRESULT copy(const std::wstring& text, LPWSTR* value) {
        if (!value) return E_POINTER;
        const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
        *value = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
        if (!*value) return E_OUTOFMEMORY;
        memcpy(*value, text.c_str(), bytes);
        return S_OK;
    }
public:
    EnvironmentOptions(std::wstring language, std::wstring target) : language_(std::move(language)), target_(std::move(target)) {}
    virtual ~EnvironmentOptions() { for (auto* scheme : schemes_) scheme->Release(); }
    void add_scheme(ICoreWebView2CustomSchemeRegistration* scheme) { scheme->AddRef(); schemes_.push_back(scheme); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ICoreWebView2EnvironmentOptions)) {
            *object = static_cast<ICoreWebView2EnvironmentOptions*>(this); AddRef(); return S_OK;
        }
        if (IsEqualIID(riid, IID_ICoreWebView2EnvironmentOptions4)) {
            *object = static_cast<ICoreWebView2EnvironmentOptions4*>(this); AddRef(); return S_OK;
        }
        if (IsEqualIID(riid, IID_ICoreWebView2EnvironmentOptions8)) {
            *object = static_cast<ICoreWebView2EnvironmentOptions8*>(this); AddRef(); return S_OK;
        }
        *object = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override { const ULONG left = --refs_; if (!left) delete this; return left; }
    HRESULT STDMETHODCALLTYPE get_ScrollBarStyle(COREWEBVIEW2_SCROLLBAR_STYLE* value) override {
        if (!value) return E_POINTER;
        *value = scroll_bars_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_ScrollBarStyle(COREWEBVIEW2_SCROLLBAR_STYLE value) override { scroll_bars_ = value; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* value) override { return copy(arguments_, value); }
    HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR value) override { arguments_ = value ? value : L""; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* value) override { return copy(language_, value); }
    HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR value) override { language_ = value ? value : L""; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* value) override { return copy(target_, value); }
    HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR value) override { target_ = value ? value : L""; return S_OK; }
    HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* value) override {
        if (!value) return E_POINTER;
        *value = single_sign_on_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL value) override { single_sign_on_ = value; return S_OK; }
    HRESULT STDMETHODCALLTYPE GetCustomSchemeRegistrations(UINT32* count, ICoreWebView2CustomSchemeRegistration*** schemes) override {
        if (!count || !schemes) return E_POINTER;
        *count = static_cast<UINT32>(schemes_.size());
        *schemes = static_cast<ICoreWebView2CustomSchemeRegistration**>(CoTaskMemAlloc(sizeof(void*) * schemes_.size()));
        if (!*schemes) return E_OUTOFMEMORY;
        for (size_t i = 0; i < schemes_.size(); ++i) { schemes_[i]->AddRef(); (*schemes)[i] = schemes_[i]; }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetCustomSchemeRegistrations(UINT32 count, ICoreWebView2CustomSchemeRegistration** schemes) override {
        for (auto* scheme : schemes_) scheme->Release();
        schemes_.clear();
        for (UINT32 i = 0; i < count; ++i) if (schemes[i]) add_scheme(schemes[i]);
        return S_OK;
    }
};

// ------------------------------------------------------------------- state
// The origin under which the provider serves file:///android_asset (and the
// app's other files), its intercepted requests and the JavaScript bridge.
const wchar_t kOrigin[] = L"https://appassets.androdos.test/";
const wchar_t kHostClass[] = L"AndroDosWebViewHost";
const wchar_t kMessageClass[] = L"AndroDosWebView2Bridge";
constexpr UINT kTestDone = WM_APP + 40;
// From the engine's window thread to a host window in it: the activity's window is about to be
// destroyed (framework_surface.cpp, release_web_views).
constexpr UINT kParkMessage = WM_APP + 41;
// To a view's own host window: the navigation that was stopped has ended, the loads that waited for it go on.
constexpr UINT kHeldMessage = WM_APP + 42;
// To the message window: a service has answered about a site (docs/SITES.md).
constexpr UINT kSiteDone = WM_APP + 43;
constexpr UINT_PTR kHeldTimer = 1, kAskedTimer = 2;

struct PendingRequest {
    int32_t view = 0;
    Com<ICoreWebView2WebResourceRequestedEventArgs> args;
    Com<ICoreWebView2Deferral> deferral;
};

struct View {
    int32_t id = 0;
    HWND parent = nullptr, host = nullptr;
    bool detached = false;  // loading without a place in a window: its host is a never-shown window of its own
    bool hidden_service = false;  // a never-shown view that only gives the profile's cookie manager
    Com<ICoreWebView2Controller> controller;
    Com<ICoreWebView2> webview;
    bool creating = false, ready = false, closed = false;
    std::vector<Owned> queued;  // commands before the controller exists
    int x = 0, y = 0, width = 0, height = 0;
    RECT clip{};
    bool visible = false;
    std::vector<RECT> cover;  // the app's own windows over the page, in the activity's window
    bool modal = false, covered = false;
    COLORREF background = RGB(255, 255, 255);  // behind the page; its window has it before the page draws
    bool intercept_all = false, ask_navigation = false;
    // The app's own loads whose NavigationStarting has not come yet, oldest
    // first: they never go to shouldOverrideUrlLoading. One for each load: an
    // app may load twice before the first starts (AntennaPod's show notes).
    // Empty text: a load without an address of its own (history, a string).
    struct OwnNavigation { std::wstring uri; uint64_t number; };
    std::vector<OwnNavigation> own_navigations;
    uint64_t own_loads = 0;  // the number of the newest one
    // A navigation that started, and the newest load of the app at that time. When its page is
    // there, the loads up to that one that never started never will: they were replaced.
    std::map<UINT64, uint64_t> started;
    void navigation_completed(UINT64 navigation, bool replaced) {
        const auto found = started.find(navigation);
        if (found == started.end()) return;
        const uint64_t newest = found->second;
        started.erase(found);
        if (!replaced) std::erase_if(own_navigations, [newest](const OwnNavigation& each) { return each.number <= newest; });
    }
    static std::wstring plain(std::wstring uri) {
        while (!uri.empty() && uri.back() == L'/') uri.pop_back();
        return uri;
    }
    void expect_navigation(const wchar_t* uri) {
        if (own_navigations.size() >= 16) own_navigations.erase(own_navigations.begin());
        own_navigations.push_back({uri ? plain(uri) : std::wstring(), ++own_loads});
    }
    bool take_own_navigation(const std::wstring& uri, bool user) {
        const std::wstring wanted = plain(uri);
        // A load that another one replaced may never start: the older ones go too.
        for (size_t i = 0; i < own_navigations.size(); ++i)
            if (own_navigations[i].uri == wanted) { own_navigations.erase(own_navigations.begin(), own_navigations.begin() + static_cast<ptrdiff_t>(i) + 1); return true; }
        // The browser may write an address otherwise than the app did.
        if (own_navigations.empty() || (user && !own_navigations.front().uri.empty())) return false;
        own_navigations.erase(own_navigations.begin());
        return true;
    }
    std::set<UINT64> cancelled;
    // A load asked for while WebView2 is still stopping a navigation (for the app's decision) can be lost with it:
    // no NavigationStarting ever comes. Seen with a page that redirects, Google's sign-in page. So loads wait for that
    // navigation's end, a second at most.
    std::set<UINT64> stopping;
    std::vector<Owned> held;
    Owned allowed;  // the load the app let go on, until it starts; asked for again when it does not
    int allowed_again = 0;
    std::map<int64_t, std::wstring> scripts;  // provider id -> WebView2 script id
    std::vector<int64_t> scripts_waiting_removal;
    Com<ICoreWebView2DevToolsProtocolEventReceiver> console_receiver, exception_receiver, navigation_receiver;
    double scale = 1.0;
};

std::wstring g_runtime, g_user_data, g_package, g_language;
Com<ICoreWebView2Environment> g_environment;
bool g_environment_creating = false, g_environment_failed = false, g_shutting_down = false;
std::atomic<bool> g_browser_exited{false};
int g_controllers_requested = 0;  // controllers asked of the environment (window thread)
std::vector<Owned> g_waiting;  // view creations before the environment exists
std::map<int32_t, std::unique_ptr<View>> g_views;
struct PendingDialog {
    int32_t view = 0;
    Com<ICoreWebView2ScriptDialogOpeningEventArgs> args;
    Com<ICoreWebView2Deferral> deferral;
};
std::map<int64_t, PendingRequest> g_requests;
std::map<int64_t, PendingDialog> g_dialogs;
struct PendingCertificate {
    int32_t view = 0;
    Com<ICoreWebView2ServerCertificateErrorDetectedEventArgs> args;
    Com<ICoreWebView2Deferral> deferral;
};
std::map<int64_t, PendingCertificate> g_certificates;
int64_t g_next_request = 1;
std::vector<Owned> g_cookie_waiting;
HWND g_message_window = nullptr;
HWND g_service_window = nullptr;
constexpr int32_t kServiceView = -1;

View* view_of(int32_t id) {
    const auto at = g_views.find(id);
    return at == g_views.end() ? nullptr : at->second.get();
}

void park(HWND host);
void release_held(HWND host, bool waited);
void ask_again(HWND host);
LRESULT CALLBACK host_procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == WM_ERASEBKGND) {
        // Windows keeps what the activity's window had there until something is drawn.
        for (const auto& [id, view] : g_views) if (view->host == window && !view->hidden_service) {
            RECT client{};
            GetClientRect(window, &client);
            SetDCBrushColor(reinterpret_cast<HDC>(w), view->background);
            FillRect(reinterpret_cast<HDC>(w), &client, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            break;
        }
        return 1;
    }
    if (message == kParkMessage) { park(window); return 1; }
    if (message == kHeldMessage) { release_held(window, false); return 0; }
    if (message == WM_TIMER && w == kHeldTimer) { release_held(window, true); return 0; }
    if (message == WM_TIMER && w == kAskedTimer) { ask_again(window); return 0; }
    return DefWindowProcW(window, message, w, l);
}
void report_test(std::wstring text);
void site_answered(int64_t id, int answer);
LRESULT CALLBACK message_procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
    if (message == kTestDone) {
        std::unique_ptr<std::wstring> text(reinterpret_cast<std::wstring*>(l));
        if (text) report_test(*text);
        return 0;
    }
    if (message == kSiteDone) { site_answered(static_cast<int64_t>(l), static_cast<int>(w)); return 0; }
    return DefWindowProcW(window, message, w, l);
}
bool register_classes() {
    static bool done = false;
    if (done) return true;
    WNDCLASSEXW host{};
    host.cbSize = sizeof(host); host.lpfnWndProc = host_procedure; host.hInstance = GetModuleHandleW(nullptr);
    host.lpszClassName = kHostClass; host.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    WNDCLASSEXW messages{};
    messages.cbSize = sizeof(messages); messages.lpfnWndProc = message_procedure; messages.hInstance = GetModuleHandleW(nullptr);
    messages.lpszClassName = kMessageClass;
    if (!RegisterClassExW(&host) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    if (!RegisterClassExW(&messages) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
    done = true;
    return true;
}

// ------------------------------------------------------------ requests
std::wstring headers_text(ICoreWebView2HttpRequestHeaders* headers) {
    std::wstring text;
    Com<ICoreWebView2HttpHeadersCollectionIterator> it;
    if (!headers || FAILED(headers->GetIterator(it.out()))) return text;
    BOOL has = FALSE;
    while (SUCCEEDED(it->get_HasCurrentHeader(&has)) && has) {
        LPWSTR name = nullptr, value = nullptr;
        if (SUCCEEDED(it->GetCurrentHeader(&name, &value))) text += take(name) + L": " + take(value) + L"\n";
        BOOL more = FALSE;
        if (FAILED(it->MoveNext(&more)) || !more) break;
    }
    return text;
}
std::vector<uint8_t> read_stream(IStream* stream, size_t limit) {
    std::vector<uint8_t> data;
    if (!stream) return data;
    uint8_t chunk[16384];
    for (;;) {
        ULONG n = 0;
        const HRESULT hr = stream->Read(chunk, sizeof(chunk), &n);
        if (n) data.insert(data.end(), chunk, chunk + n);
        if (FAILED(hr) || hr == S_FALSE || n == 0 || data.size() > limit) break;
    }
    return data;
}
// "Name: value\r\n" lines.
void each_header(const std::wstring& text, const std::function<void(const std::wstring&, const std::wstring&)>& fn) {
    size_t at = 0;
    while (at < text.size()) {
        size_t end = text.find(L'\n', at);
        if (end == std::wstring::npos) end = text.size();
        std::wstring line = text.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        const size_t colon = line.find(L':');
        if (colon == std::wstring::npos || colon == 0) continue;
        std::wstring value = line.substr(colon + 1);
        while (!value.empty() && value.front() == L' ') value.erase(value.begin());
        fn(line.substr(0, colon), value);
    }
}

// A JavaScript interface call at a page's own address (View2.BRIDGE_PATH), for
// pages whose Content-Security-Policy allows no other: never a network request.
bool interface_call(const std::wstring& uri) {
    const size_t host = starts_with(uri, L"http://") ? 7 : starts_with(uri, L"https://") ? 8 : 0;
    const size_t path = host ? uri.find(L'/', host) : std::wstring::npos;
    return path != std::wstring::npos && starts_with(uri.substr(path), L"/__androdos_bridge__/");
}

// What the app may not reach (docs/ADS.md, docs/SITES.md): the names are those of the app's own lookups, in the VM's module.
bool setting_on(const wchar_t* name) {
    wchar_t v[2]{};
    return GetEnvironmentVariableW(name, v, 2) != 0;  // longer ones too: the length they need
}
bool blocks_ads() { static const bool on = setting_on(L"ANDRODOS_BLOCK_ADS"); return on; }
bool blocks_sites() { static const bool on = setting_on(L"ANDRODOS_BLOCK_SITES") || setting_on(L"ANDRODOS_SITES_REFUSED"); return on; }
bool safe_pages() { static const bool on = blocks_sites() || setting_on(L"ANDRODOS_SAFE_YOUTUBE"); return on; }
bool hears_all() { return blocks_ads() || safe_pages(); }
template <class F> F* of_vm(const char* name) {
    HMODULE vm = GetModuleHandleW(L"AndroDosArtVm.dll");
    return vm ? reinterpret_cast<F*>(reinterpret_cast<void*>(GetProcAddress(vm, name))) : nullptr;
}
std::wstring name_of(const std::wstring& uri) {
    const size_t scheme = uri.find(L"://");
    if (scheme == std::wstring::npos) return {};
    const size_t start = scheme + 3;
    std::wstring host = uri.substr(start, std::min(uri.find_first_of(L"/?#", start), uri.size()) - start);
    const size_t user = host.rfind(L'@');
    if (user != std::wstring::npos) host.erase(0, user + 1);
    const size_t port = host.find(L':');
    if (port != std::wstring::npos) host.resize(port);
    return host;
}
bool ad_request(const std::wstring& uri) {
    if (!blocks_ads()) return false;
    static const auto ask = of_vm<int(const wchar_t*, size_t) noexcept>("AndroDosArtVmAdName");
    const std::wstring host = name_of(uri);
    return ask && !host.empty() && ask(host.c_str(), host.size()) != 0;
}
// As site_names.hpp has them.
enum { kSiteOpen = 0, kSiteRefused = 1, kSiteNoAnswer = 2, kSiteAsk = 3 };
int site_answer(const std::wstring& uri, bool wait) {
    if (!blocks_sites()) return kSiteOpen;
    static const auto ask = of_vm<int(const wchar_t*, size_t, int) noexcept>("AndroDosArtVmSiteName");
    if (!ask) return kSiteNoAnswer;
    const std::wstring host = name_of(uri);
    return host.empty() ? static_cast<int>(kSiteOpen) : ask(host.c_str(), host.size(), wait ? 1 : 0);
}
// Search engines and YouTube leave out what is not for children when a request says so, as each of them offers: the browser
// looks names up itself, so what the app's own lookups do by name (safe_search.hpp) is done here by the request.
void make_safe(const std::wstring& uri, ICoreWebView2WebResourceRequest* request, ICoreWebView2HttpRequestHeaders* headers) {
    if (!safe_pages()) return;
    static const auto ask = of_vm<const wchar_t*(const wchar_t*, size_t) noexcept>("AndroDosArtVmSafeName");
    const std::wstring host = name_of(uri);
    const wchar_t* safe = ask && !host.empty() ? ask(host.c_str(), host.size()) : nullptr;
    if (!safe) return;
    const std::wstring_view name(safe);
    if (name == L"restrictmoderate.youtube.com") {
        if (headers) headers->SetHeader(L"YouTube-Restrict", L"Moderate");
        return;
    }
    const wchar_t* wanted = name == L"strict.bing.com" ? L"adlt=strict" : name == L"safe.duckduckgo.com" ? L"kp=1" : L"safe=active";
    const size_t fragment = std::min(uri.find(L'#'), uri.size()), query = uri.find(L'?');
    if (query == std::wstring::npos || query > fragment) return;  // nothing is searched for
    // Searches alone: the same host has other things too, whose addresses are not to be touched.
    const size_t path = std::min(uri.find(L'/', uri.find(L"://") + 3), uri.size());
    const bool everywhere = name == L"safe.duckduckgo.com";
    if (!everywhere && uri.compare(path, 7, L"/search") != 0 && uri.compare(path, 7, L"/images") != 0 && uri.compare(path, 7, L"/videos") != 0) return;
    // The page's own word for it goes out, wherever it stands.
    const std::wstring word(wanted, std::wcschr(wanted, L'=') + 1);
    std::wstring rest;
    for (size_t at = query + 1; at < fragment;) {
        const size_t end = std::min(uri.find(L'&', at), fragment);
        if (uri.compare(at, word.size(), word) != 0) rest += uri.substr(at, end - at) + L"&";
        at = end + 1;
    }
    const std::wstring changed = uri.substr(0, query + 1) + rest + wanted + uri.substr(fragment);
    if (changed != uri) request->put_Uri(changed.c_str());
}

// A script or a picture fails, and a request of the page's program is refused, as when the name is not found: a server that
// answers 204 would let the page think that its ad library is there. A page of its own, which is a frame nearly always for an
// ad, is empty; one that fills the view says why, in the language of the app.
enum class Refused { Ad, Site, NoAnswer };
void refuse(ICoreWebView2WebResourceRequestedEventArgs* args, bool document, Refused why) {
    static constexpr char kHead[] =
        "<!doctype html><meta charset=utf-8><meta name=viewport content='width=device-width'><meta name=color-scheme content='light dark'>"
        "<style>body{font:16px/1.6 system-ui,sans-serif;margin:3em auto;max-width:34em;padding:0 1.5em}h1{font-size:1.35em}"
        "button{font:inherit;padding:.55em 1.3em}</style><title></title><body><script>if(self===top){var t=";
    static constexpr char kAd[] =
        "{he:['\\u05db\\u05ea\\u05d5\\u05d1\\u05ea \\u05e9\\u05dc \\u05e4\\u05e8\\u05e1\\u05d5\\u05de\\u05ea','\\u05d6\\u05d5 \\u05db\\u05ea\\u05d5\\u05d1\\u05ea \\u05e9\\u05dc \\u05e4\\u05e8\\u05e1\\u05d5\\u05de\\u05ea, \\u05d5-AndroDos \\u05d7\\u05d5\\u05e1\\u05de\\u05ea \\u05e4\\u05e8\\u05e1\\u05d5\\u05de\\u05d5\\u05ea \\u05d1\\u05d0\\u05e4\\u05dc\\u05d9\\u05e7\\u05e6\\u05d9\\u05d4 \\u05d4\\u05d6\\u05d5. \\u05d0\\u05e4\\u05e9\\u05e8 \\u05dc\\u05e9\\u05e0\\u05d5\\u05ea \\u05d0\\u05ea \\u05d6\\u05d4 \\u05d1\\u05d3\\u05e3 \\u05e9\\u05dc \\u05d4\\u05d0\\u05e4\\u05dc\\u05d9\\u05e7\\u05e6\\u05d9\\u05d4 \\u05d1-AndroDos.'],"
        "fr:['Adresse d\\u2019une publicit\\u00e9','Cette adresse est celle d\\u2019une publicit\\u00e9, et AndroDos bloque les publicit\\u00e9s dans cette application. Vous pouvez changer cela sur la page de l\\u2019application dans AndroDos.'],"
        "en:['The address of an ad','This is the address of an ad, and AndroDos blocks ads in this app. You can change that on the app\\u2019s page in AndroDos.']}";
    static constexpr char kSite[] =
        "{he:['\\u05d4\\u05d0\\u05ea\\u05e8 \\u05d4\\u05d6\\u05d4 \\u05d7\\u05e1\\u05d5\\u05dd','AndroDos \\u05dc\\u05d0 \\u05e4\\u05d5\\u05ea\\u05d7\\u05ea \\u05d0\\u05ea \\u05d4\\u05d0\\u05ea\\u05e8 \\u05d4\\u05d6\\u05d4, \\u05dc\\u05e4\\u05d9 \\u05e1\\u05d5\\u05d2\\u05d9 \\u05d4\\u05d0\\u05ea\\u05e8\\u05d9\\u05dd \\u05e9\\u05e0\\u05d1\\u05d7\\u05e8\\u05d5 \\u05dc\\u05d7\\u05e1\\u05d9\\u05de\\u05d4 \\u05d1\\u05de\\u05d7\\u05e9\\u05d1 \\u05d4\\u05d6\\u05d4. \\u05d0\\u05e4\\u05e9\\u05e8 \\u05dc\\u05e9\\u05e0\\u05d5\\u05ea \\u05d0\\u05ea \\u05d4\\u05d1\\u05d7\\u05d9\\u05e8\\u05d4, \\u05d0\\u05d5 \\u05dc\\u05d0\\u05e4\\u05e9\\u05e8 \\u05d0\\u05ea \\u05d4\\u05d0\\u05ea\\u05e8 \\u05d4\\u05d6\\u05d4 \\u05d1\\u05dc\\u05d1\\u05d3, \\u05d1\\u05d4\\u05d2\\u05d3\\u05e8\\u05d5\\u05ea \\u05e9\\u05dc AndroDos.'],"
        "fr:['Ce site est bloqu\\u00e9','AndroDos n\\u2019ouvre pas ce site, selon les types de sites choisis sur cet ordinateur. Vous pouvez changer ce choix, ou autoriser ce site seul, dans les param\\u00e8tres d\\u2019AndroDos.'],"
        "en:['This site is blocked','AndroDos does not open this site, by the kinds of sites chosen on this PC. You can change that choice, or allow this site alone, in the settings of AndroDos.']}";
    static constexpr char kNoAnswer[] =
        "{he:['\\u05dc\\u05d0 \\u05d4\\u05e6\\u05dc\\u05d7\\u05e0\\u05d5 \\u05dc\\u05d1\\u05d3\\u05d5\\u05e7 \\u05d0\\u05ea \\u05d4\\u05d0\\u05ea\\u05e8','AndroDos \\u05d1\\u05d5\\u05d3\\u05e7\\u05ea \\u05db\\u05dc \\u05d0\\u05ea\\u05e8 \\u05dc\\u05e4\\u05e0\\u05d9 \\u05e9\\u05d4\\u05d5\\u05d0 \\u05e0\\u05e4\\u05ea\\u05d7, \\u05d5\\u05d4\\u05d1\\u05d3\\u05d9\\u05e7\\u05d4 \\u05dc\\u05d0 \\u05e2\\u05e0\\u05ea\\u05d4. \\u05dc\\u05db\\u05df \\u05d4\\u05d0\\u05ea\\u05e8 \\u05dc\\u05d0 \\u05e0\\u05e4\\u05ea\\u05d7. \\u05d1\\u05d3\\u05e7\\u05d5 \\u05d0\\u05ea \\u05d4\\u05d7\\u05d9\\u05d1\\u05d5\\u05e8 \\u05dc\\u05d0\\u05d9\\u05e0\\u05d8\\u05e8\\u05e0\\u05d8 \\u05d5\\u05e0\\u05e1\\u05d5 \\u05e9\\u05d5\\u05d1.','\\u05dc\\u05e0\\u05e1\\u05d5\\u05ea \\u05e9\\u05d5\\u05d1'],"
        "fr:['Le site n\\u2019a pas pu \\u00eatre v\\u00e9rifi\\u00e9','AndroDos v\\u00e9rifie chaque site avant de l\\u2019ouvrir, et la v\\u00e9rification n\\u2019a pas r\\u00e9pondu. Le site n\\u2019a donc pas \\u00e9t\\u00e9 ouvert. V\\u00e9rifiez la connexion \\u00e0 Internet et r\\u00e9essayez.','R\\u00e9essayer'],"
        "en:['The site could not be checked','AndroDos checks every site before it opens, and the check did not answer, so the site was not opened. Check the Internet connection and try again.','Try again']}";
    static constexpr char kTail[] =
        ",l=(navigator.language||'').slice(0,2),h=l==='he'||l==='iw',w=h?t.he:l==='fr'?t.fr:t.en,d=document,r=d.documentElement,"
        "m=d.createElement('main'),a=function(n,s){var e=d.createElement(n);e.textContent=s;m.append(e);return e};"
        "r.lang=h?'he':l==='fr'?'fr':'en';r.dir=h?'rtl':'ltr';d.title=w[0];a('h1',w[0]);a('p',w[1]);"
        "if(w[2])a('button',w[2]).onclick=function(){location.reload()};d.body.append(m)}</script>";
    IStream* page = nullptr;
    if (document) {
        const std::string text = std::string(kHead) + (why == Refused::Ad ? kAd : why == Refused::Site ? kSite : kNoAnswer) + kTail;
        page = SHCreateMemStream(reinterpret_cast<const BYTE*>(text.data()), static_cast<UINT>(text.size()));
    }
    Com<ICoreWebView2WebResourceResponse> response;
    if (SUCCEEDED(g_environment->CreateWebResourceResponse(page, 403, L"Forbidden",
            document ? L"Content-Type: text/html; charset=utf-8\r\nCache-Control: no-store" : L"", response.out())))
        args->put_Response(response.get());
    if (page) page->Release();
}
// A page of a site that only the service can tell about waits for its answer; everything else goes on meanwhile.
struct AskedSite {
    int32_t view = 0;
    int answer = kSiteOpen;
    std::wstring uri;
    Com<ICoreWebView2WebResourceRequestedEventArgs> args;  // none: a navigation that a server sent elsewhere
    Com<ICoreWebView2Deferral> deferral;
};
std::map<int64_t, AskedSite> g_asked_sites;
void ask_site(AskedSite asked) {
    const int64_t id = g_next_request++;
    const std::wstring uri = asked.uri;
    g_asked_sites[id] = std::move(asked);
    std::thread([id, uri, target = g_message_window] {
        const int answer = site_answer(uri, true);
        PostMessageW(target, kSiteDone, static_cast<WPARAM>(answer), static_cast<LPARAM>(id));
    }).detach();
}
// Not a request of a shared or a service worker.
bool from_document(ICoreWebView2WebResourceRequestedEventArgs* args) {
    Com<ICoreWebView2WebResourceRequestedEventArgs2> args2;
    COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS kind = COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_DOCUMENT;
    if (SUCCEEDED(args->QueryInterface(IID_ICoreWebView2WebResourceRequestedEventArgs2, args2.out_void()))) args2->get_RequestedSourceKind(&kind);
    return kind != COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_SHARED_WORKER && kind != COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_SERVICE_WORKER;
}

// `waited`: this request has waited for the service, which has nothing against its site.
HRESULT on_request(View& view, ICoreWebView2WebResourceRequestedEventArgs* args, const Com<ICoreWebView2Deferral>& waited = {}) {
    Com<ICoreWebView2WebResourceRequest> request;
    if (FAILED(args->get_Request(request.out()))) return S_OK;
    LPWSTR raw = nullptr;
    request->get_Uri(&raw);
    const std::wstring uri = take(raw);
    COREWEBVIEW2_WEB_RESOURCE_CONTEXT context = COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL;
    args->get_ResourceContext(&context);
    const bool ours = starts_with(uri, kOrigin) || starts_with(uri, L"content:") || interface_call(uri);
    const bool document = context == COREWEBVIEW2_WEB_RESOURCE_CONTEXT_DOCUMENT;
    Com<ICoreWebView2HttpRequestHeaders> headers;
    request->get_Headers(headers.out());
    if (!ours && g_environment && ad_request(uri)) {
        refuse(args, document, Refused::Ad);
        return S_OK;
    }
    if (!ours && !waited && g_environment && blocks_sites() && (starts_with(uri, L"http:") || starts_with(uri, L"https:"))) {
        const int answer = site_answer(uri, false);
        if (answer == kSiteRefused || answer == kSiteNoAnswer) {
            refuse(args, document, answer == kSiteRefused ? Refused::Site : Refused::NoAnswer);
            return S_OK;
        }
        if (answer == kSiteAsk && document) {
            AskedSite asked;
            asked.view = view.id;
            asked.uri = uri;
            asked.args.attach(args);
            if (SUCCEEDED(args->GetDeferral(asked.deferral.out()))) { ask_site(std::move(asked)); return S_OK; }
        }
    }
    if (!ours) make_safe(uri, request.get(), headers.get());
    if (!ours && hears_all() && !from_document(args)) return S_OK;  // heard only because something is blocked: the app's client gets no such request on Android
    if (!ours && !view.intercept_all) {
        // The app's package name on its main documents, as Android's WebView
        // has sent it (X-Requested-With).
        if (document && headers && !g_package.empty()) headers->SetHeader(L"X-Requested-With", g_package.c_str());
        return S_OK;
    }
    if (document && headers && !g_package.empty() && !ours) headers->SetHeader(L"X-Requested-With", g_package.c_str());
    PendingRequest pending;
    pending.view = view.id;
    pending.args.attach(args);
    if (waited) pending.deferral = waited;
    else if (FAILED(args->GetDeferral(pending.deferral.out()))) return S_OK;
    LPWSTR method_raw = nullptr;
    request->get_Method(&method_raw);
    const std::wstring method = take(method_raw);
    const std::wstring header_lines = headers_text(headers.get());
    Com<IStream> content;
    std::vector<uint8_t> body;
    if (SUCCEEDED(request->get_Content(content.out())) && content) body = read_stream(content.get(), 8u << 20);
    const int64_t id = g_next_request++;
    g_requests[id] = pending;
    emit(view.id, ADW_EVENT_REQUEST, id, &uri, &method, &header_lines, {static_cast<int32_t>(context), document ? 1 : 0}, &body);
    return S_OK;
}

void respond(const AdwMessage& m) {
    const auto at = g_requests.find(m.id);
    if (at == g_requests.end()) return;
    PendingRequest pending = at->second;
    g_requests.erase(at);
    const int status = m.int_count > 0 ? m.ints[0] : 0;
    if (status == 0) {
        // No response from the app: the request continues, with the headers it adds.
        if (m.s2) {
            Com<ICoreWebView2WebResourceRequest> request;
            Com<ICoreWebView2HttpRequestHeaders> headers;
            if (SUCCEEDED(pending.args->get_Request(request.out())) && SUCCEEDED(request->get_Headers(headers.out())) && headers)
                each_header(m.s2, [&](const std::wstring& name, const std::wstring& value) { headers->SetHeader(name.c_str(), value.c_str()); });
        }
    } else if (g_environment) {
        IStream* stream = SHCreateMemStream(m.bytes, m.byte_count);
        Com<ICoreWebView2WebResourceResponse> response;
        const std::wstring headers = m.s2 ? m.s2 : L"";
        const HRESULT made = g_environment->CreateWebResourceResponse(stream, status, m.s1 ? m.s1 : L"OK", headers.c_str(), response.out());
        if (stream) stream->Release();
        if (SUCCEEDED(made)) pending.args->put_Response(response.get());
        else log_line("response failed " + hex(made));
    }
    if (pending.deferral) pending.deferral->Complete();
}

// The service's answer about a page that waits for it, or about where a server sent a navigation.
void site_answered(int64_t id, int answer) {
    const auto at = g_asked_sites.find(id);
    if (at == g_asked_sites.end()) return;  // its view has closed
    const AskedSite asked = at->second;
    g_asked_sites.erase(at);
    View* view = view_of(asked.view);
    if (!asked.args) {
        // The site is on its way to the view, or there: its own address again brings the page that says why not.
        if (view && view->webview && answer != kSiteOpen) {
            view->expect_navigation(asked.uri.c_str());
            view->webview->Navigate(asked.uri.c_str());
        }
        return;
    }
    if (answer != kSiteOpen) refuse(asked.args.get(), true, answer == kSiteRefused ? Refused::Site : Refused::NoAnswer);
    else if (view) {
        const size_t before = g_requests.size();
        on_request(*view, asked.args.get(), asked.deferral);
        if (g_requests.size() != before) return;  // now it waits for the app
    }
    asked.deferral->Complete();
}

// alert, confirm, prompt and beforeunload: the app decides, the page waits.
HRESULT on_dialog(View& view, ICoreWebView2ScriptDialogOpeningEventArgs* args) {
    PendingDialog pending;
    pending.view = view.id;
    pending.args.attach(args);
    COREWEBVIEW2_SCRIPT_DIALOG_KIND kind = COREWEBVIEW2_SCRIPT_DIALOG_KIND_ALERT;
    args->get_Kind(&kind);
    const int32_t number = kind == COREWEBVIEW2_SCRIPT_DIALOG_KIND_ALERT ? 1 : kind == COREWEBVIEW2_SCRIPT_DIALOG_KIND_CONFIRM ? 2 :
                           kind == COREWEBVIEW2_SCRIPT_DIALOG_KIND_PROMPT ? 3 : 4;
    LPWSTR raw = nullptr;
    std::wstring uri, message, text;
    if (SUCCEEDED(args->get_Uri(&raw))) uri = take(raw);
    raw = nullptr;
    if (SUCCEEDED(args->get_Message(&raw))) message = take(raw);
    raw = nullptr;
    if (number == 3 && SUCCEEDED(args->get_DefaultText(&raw))) text = take(raw);
    if (FAILED(args->GetDeferral(pending.deferral.out()))) return S_OK;  // cancelled
    const int64_t id = g_next_request++;
    g_dialogs[id] = pending;
    emit(view.id, ADW_EVENT_DIALOG, id, &uri, &message, &text, {number});
    return S_OK;
}

void answer_dialog(const AdwMessage& m) {
    const auto at = g_dialogs.find(m.id);
    if (at == g_dialogs.end()) return;
    const PendingDialog pending = at->second;
    g_dialogs.erase(at);
    if (m.int_count > 0 && m.ints[0]) {
        if (m.s1) pending.args->put_ResultText(m.s1);
        pending.args->Accept();
    }
    pending.deferral->Complete();
}

// A certificate Windows does not trust, of another site or past its time: the app
// decides (WebViewClient.onReceivedSslError), as on Android; without an answer, no.
HRESULT on_certificate(View& view, ICoreWebView2ServerCertificateErrorDetectedEventArgs* args) {
    PendingCertificate pending;
    pending.view = view.id;
    pending.args.attach(args);
    args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_CANCEL);
    COREWEBVIEW2_WEB_ERROR_STATUS status{};
    args->get_ErrorStatus(&status);
    LPWSTR raw = nullptr;
    std::wstring uri, pem;
    if (SUCCEEDED(args->get_RequestUri(&raw))) uri = take(raw);
    Com<ICoreWebView2Certificate> certificate;
    raw = nullptr;
    if (SUCCEEDED(args->get_ServerCertificate(certificate.out())) && certificate && SUCCEEDED(certificate->ToPemEncoding(&raw))) pem = take(raw);
    if (FAILED(args->GetDeferral(pending.deferral.out()))) return S_OK;  // cancelled
    const int64_t id = g_next_request++;
    g_certificates[id] = pending;
    log_loading(view.id, "certificate error=" + std::to_string(static_cast<int>(status)));
    emit(view.id, ADW_EVENT_CERTIFICATE, id, &uri, &pem, nullptr, {static_cast<int32_t>(status)});
    return S_OK;
}

void answer_certificate(const AdwMessage& m) {
    if (!m.id) {
        const auto view = g_views.find(m.view);
        Com<ICoreWebView2_14> webview14;
        if (view != g_views.end() && view->second->webview && SUCCEEDED(view->second->webview->QueryInterface(IID_ICoreWebView2_14, webview14.out_void())))
            webview14->ClearServerCertificateErrorActions(nullptr);
        return;
    }
    const auto at = g_certificates.find(m.id);
    if (at == g_certificates.end()) return;
    const PendingCertificate pending = at->second;
    g_certificates.erase(at);
    if (m.int_count > 0 && m.ints[0]) pending.args->put_Action(COREWEBVIEW2_SERVER_CERTIFICATE_ERROR_ACTION_ALWAYS_ALLOW);
    pending.deferral->Complete();
}

// ------------------------------------------------------------------ views
// The app's dialogs and popups are drawn in the activity's window, under its
// child windows: the page's window has holes where they are, and while one of
// them takes every touch the page takes none.
void apply_cover(View& view, int width, int height) {
    if (view.cover.empty() && !view.covered) return;
    HRGN region = nullptr;
    if (!view.cover.empty()) {
        region = CreateRectRgn(0, 0, width, height);
        for (const RECT& r : view.cover) {
            const HRGN hole = CreateRectRgn(r.left - view.clip.left, r.top - view.clip.top, r.right - view.clip.left, r.bottom - view.clip.top);
            if (region && hole) CombineRgn(region, region, hole, RGN_DIFF);
            if (hole) DeleteObject(hole);
        }
    }
    if (!SetWindowRgn(view.host, region, TRUE) && region) DeleteObject(region);
    EnableWindow(view.host, view.cover.empty() || !view.modal);
    if (view.parent) InvalidateRect(view.parent, nullptr, FALSE);
    view.covered = !view.cover.empty();
}
void apply_bounds(View& view) {
    if (!view.host) return;
    const int cw = std::max<LONG>(0, view.clip.right - view.clip.left), ch = std::max<LONG>(0, view.clip.bottom - view.clip.top);
    const bool shown = view.parent && view.visible && cw > 0 && ch > 0;
    if (shown) {
        SetWindowPos(view.host, HWND_TOP, view.clip.left, view.clip.top, cw, ch, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else {
        ShowWindow(view.host, SW_HIDE);
    }
    if (!view.hidden_service) apply_cover(view, cw, ch);
    if (view.controller) {
        RECT bounds{view.x - view.clip.left, view.y - view.clip.top, view.x - view.clip.left + view.width, view.y - view.clip.top + view.height};
        view.controller->put_Bounds(bounds);
        // A detached page runs as it does on Android (its timers are not held
        // back as a background page's are); its window is never shown.
        view.controller->put_IsVisible(shown || view.detached ? TRUE : FALSE);
    }
}
// Puts the view's host window into the activity's window `parent`.
bool attach(View& view, HWND parent) {
    if (!parent || !IsWindow(parent)) return false;
    if (view.parent == parent) return true;
    // The activity's window paints its own frame with GDI: it must not
    // paint over the web content's child window.
    const LONG_PTR style = GetWindowLongPtrW(parent, GWL_STYLE);
    if (!(style & WS_CLIPCHILDREN)) SetWindowLongPtrW(parent, GWL_STYLE, style | WS_CLIPCHILDREN);
    if (view.host) {
        // Loaded before it had a window, or moved to another activity's.
        if (view.detached) {
            SetWindowLongPtrW(view.host, GWL_STYLE, WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
            SetWindowLongPtrW(view.host, GWL_EXSTYLE, 0);
        }
        if (!SetParent(view.host, parent)) {
            log_line("attach view=" + std::to_string(view.id) + " error=" + std::to_string(GetLastError()));
            return false;
        }
        SetWindowPos(view.host, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        log_line("attach view=" + std::to_string(view.id) + (view.detached ? " from=detached" : " from=window"));
    }
    view.parent = parent;
    view.detached = false;
    return true;
}
// The window of an activity that is stopped (another one covers it) is destroyed, and a new one
// is made when it comes back. The page stays, as Android's does: its host waits outside, never
// shown, until attach() puts it into the new window.
void park(HWND host) {
    for (auto& [id, view] : g_views) {
        if (view->host != host || view->hidden_service || !view->parent) continue;
        ShowWindow(host, SW_HIDE);
        if (!SetParent(host, nullptr)) {
            log_line("park view=" + std::to_string(id) + " error=" + std::to_string(GetLastError()));
            return;
        }
        SetWindowLongPtrW(host, GWL_STYLE, static_cast<LONG_PTR>(WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS));
        SetWindowLongPtrW(host, GWL_EXSTYLE, WS_EX_TOOLWINDOW);
        view->parent = nullptr;
        view->detached = true;
        apply_bounds(*view);
        log_line("park view=" + std::to_string(id));
        return;
    }
}
void read_geometry(View& view, const AdwMessage& m) {
    if (m.int_count >= 9) {
        view.x = m.ints[0]; view.y = m.ints[1]; view.width = m.ints[2]; view.height = m.ints[3];
        view.clip = RECT{m.ints[4], m.ints[5], m.ints[6], m.ints[7]};
        view.visible = m.ints[8] != 0;
        view.modal = m.int_count > 9 && m.ints[9] != 0;
        view.cover.clear();
        for (int32_t i = 10; i + 3 < m.int_count; i += 4) view.cover.push_back(RECT{m.ints[i], m.ints[i + 1], m.ints[i + 2], m.ints[i + 3]});
    }
}

void run(const AdwMessage& m);
void flush_queue(View& view) {
    std::vector<Owned> queued;
    queued.swap(view.queued);
    for (const auto& item : queued) { const auto message = item.message(); run(message); }
}

void release_held(HWND host, bool waited) {
    for (auto& [id, view] : g_views) {
        if (view->host != host) continue;
        KillTimer(host, kHeldTimer);
        if (waited) log_loading(id, "stopping took too long");
        view->stopping.clear();
        std::vector<Owned> held;
        held.swap(view->held);
        for (const auto& item : held) { const auto message = item.message(); run(message); }
        return;  // run() may have changed g_views
    }
}
// The load the app let go on has not started: once more, twice at most.
void ask_again(HWND host) {
    KillTimer(host, kAskedTimer);
    for (auto& [id, view] : g_views) {
        if (view->host != host || !view->allowed.kind) continue;
        // The page asks the user whether to leave it: the load waits for that.
        if (std::any_of(g_dialogs.begin(), g_dialogs.end(), [&](const auto& dialog) { return dialog.second.view == id; })) {
            SetTimer(host, kAskedTimer, 3000, nullptr);
            return;
        }
        if (view->allowed_again++ >= 2) { log_loading(id, "never started"); view->allowed = {}; return; }
        log_loading(id, "not started, again");
        const Owned again = view->allowed;
        const auto message = again.message();
        run(message);
        return;
    }
}

void devtools(View& view, const wchar_t* method, const wchar_t* json) {
    if (!view.webview) return;
    auto* handler = callback<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>(IID_ICoreWebView2CallDevToolsProtocolMethodCompletedHandler,
        [](HRESULT, LPCWSTR) -> HRESULT { return S_OK; });
    view.webview->CallDevToolsProtocolMethod(method, json, handler);
    handler->Release();
}

void subscribe_console(View& view) {
    // Console messages and uncaught errors (WebChromeClient.onConsoleMessage).
    for (const wchar_t* event : {L"Runtime.consoleAPICalled", L"Runtime.exceptionThrown"}) {
        Com<ICoreWebView2DevToolsProtocolEventReceiver> receiver;
        if (FAILED(view.webview->GetDevToolsProtocolEventReceiver(event, receiver.out())) || !receiver) continue;
        const int32_t id = view.id;
        const std::wstring name = event;
        EventRegistrationToken token{};
        auto* handler = callback<ICoreWebView2DevToolsProtocolEventReceivedEventHandler>(IID_ICoreWebView2DevToolsProtocolEventReceivedEventHandler,
            [id, name](ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args) -> HRESULT {
                LPWSTR json = nullptr;
                if (SUCCEEDED(args->get_ParameterObjectAsJson(&json))) { const std::wstring text = take(json); emit(id, ADW_EVENT_CONSOLE, 0, &text, &name); }
                return S_OK;
            });
        receiver->add_DevToolsProtocolEventReceived(handler, &token);
        handler->Release();
        if (name == L"Runtime.consoleAPICalled") view.console_receiver = receiver; else view.exception_receiver = receiver;
    }
    devtools(view, L"Runtime.enable", L"{}");
}

// Back and Forward made over the page (swipe_script.h): the binding and the
// script exist only in a world of their own, which the page cannot reach.
void subscribe_navigation(View& view) {
    Com<ICoreWebView2DevToolsProtocolEventReceiver> receiver;
    if (FAILED(view.webview->GetDevToolsProtocolEventReceiver(L"Runtime.bindingCalled", receiver.out())) || !receiver) return;
    const int32_t id = view.id;
    EventRegistrationToken token{};
    auto* handler = callback<ICoreWebView2DevToolsProtocolEventReceivedEventHandler>(IID_ICoreWebView2DevToolsProtocolEventReceivedEventHandler,
        [id](ICoreWebView2*, ICoreWebView2DevToolsProtocolEventReceivedEventArgs* args) -> HRESULT {
            LPWSTR raw = nullptr;
            if (FAILED(args->get_ParameterObjectAsJson(&raw))) return S_OK;
            std::wstring json = take(raw);
            std::erase(json, L' ');
            if (json.find(L"\"name\":\"" ADW_SWIPE_BINDING L"\"") == std::wstring::npos) return S_OK;
            int32_t what = 0;
            if (json.find(L"\"payload\":\"back\"") != std::wstring::npos) what = 1;
            else if (json.find(L"\"payload\":\"forward\"") != std::wstring::npos) what = 2;
            else if (json.find(L"\"payload\":\"left\"") != std::wstring::npos) what = 3;  // the content would go left: fingers to the right
            else if (json.find(L"\"payload\":\"right\"") != std::wstring::npos) what = 4;
            if (what) emit(id, ADW_EVENT_NAVIGATE, 0, nullptr, nullptr, nullptr, {what});
            int at[4]{};
            const size_t scroll = json.find(L"\"payload\":\"scroll,");
            if (scroll != std::wstring::npos && swscanf_s(json.c_str() + scroll, L"\"payload\":\"scroll,%9d,%9d,%9d,%9d", &at[0], &at[1], &at[2], &at[3]) == 4)
                emit(id, ADW_EVENT_SCROLL, 0, nullptr, nullptr, nullptr, {at[0], at[1], at[2], at[3]});
            return S_OK;
        });
    receiver->add_DevToolsProtocolEventReceived(handler, &token);
    handler->Release();
    view.navigation_receiver = receiver;
    devtools(view, L"Runtime.addBinding", L"{\"name\":\"" ADW_SWIPE_BINDING L"\",\"executionContextName\":\"" ADW_SWIPE_WORLD L"\"}");
    std::wstring script;
    for (const wchar_t* c = kSwipeScript; *c; ++c) {
        if (*c == L'\n') script += L"\\n";
        else { if (*c == L'"' || *c == L'\\') script += L'\\'; script += *c; }
    }
    // Scripts for new documents run only while the Page domain is enabled.
    devtools(view, L"Page.enable", L"{}");
    devtools(view, L"Page.addScriptToEvaluateOnNewDocument",
             (L"{\"source\":\"" + script + L"\",\"worldName\":\"" ADW_SWIPE_WORLD L"\",\"runImmediately\":true}").c_str());
}
// The keyboard is Edge's once the user clicked in the page: Escape (the app's
// Back, as in the rest of the window), Alt with an arrow and a keyboard's own
// Back and Forward keys still go to the app, not to Edge's history.
void subscribe_keys(View& view) {
    const int32_t id = view.id;
    EventRegistrationToken token{};
    auto* handler = callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(IID_ICoreWebView2AcceleratorKeyPressedEventHandler,
        [id](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* args) -> HRESULT {
            COREWEBVIEW2_KEY_EVENT_KIND kind{};
            UINT key = 0;
            COREWEBVIEW2_PHYSICAL_KEY_STATUS status{};
            if (FAILED(args->get_KeyEventKind(&kind)) || FAILED(args->get_VirtualKey(&key)) || FAILED(args->get_PhysicalKeyStatus(&status))) return S_OK;
            const bool system = kind == COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN;
            if (!system && kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) return S_OK;
            int32_t what = 0;
            if ((!system && key == VK_ESCAPE) || key == VK_BROWSER_BACK || (system && status.IsMenuKeyDown && key == VK_LEFT)) what = 1;
            else if (key == VK_BROWSER_FORWARD || (system && status.IsMenuKeyDown && key == VK_RIGHT)) what = 2;
            if (!what) return S_OK;
            args->put_Handled(TRUE);
            if (!status.WasKeyDown) emit(id, ADW_EVENT_NAVIGATE, 0, nullptr, nullptr, nullptr, {what});
            return S_OK;
        });
    view.controller->add_AcceleratorKeyPressed(handler, &token);
    handler->Release();
}

void hook(View& view) {
    EventRegistrationToken token{};
    const int32_t id = view.id;
    auto* starting = callback<ICoreWebView2NavigationStartingEventHandler>(IID_ICoreWebView2NavigationStartingEventHandler,
        [id](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
            View* v = view_of(id);
            if (!v) return S_OK;
            LPWSTR raw = nullptr;
            args->get_Uri(&raw);
            const std::wstring uri = take(raw);
            BOOL redirected = FALSE, user = FALSE;
            args->get_IsRedirected(&redirected);
            args->get_IsUserInitiated(&user);
            UINT64 navigation = 0;
            args->get_NavigationId(&navigation);
            v->allowed = {};
            v->allowed_again = 0;
            const bool own = !redirected && v->take_own_navigation(uri, user != FALSE);
            v->started[navigation] = v->own_loads;
            log_loading(id, "starting id=" + std::to_string(navigation) + " own=" + std::to_string(own) + " asked=" + std::to_string(v->ask_navigation && !own) +
                " redirected=" + std::to_string(redirected != FALSE));
            if (v->ask_navigation && !own) {
                // The app decides (shouldOverrideUrlLoading on its thread):
                // this navigation stops here and the provider starts it again
                // if the app lets it proceed.
                args->put_Cancel(TRUE);
                v->cancelled.insert(navigation);
                v->stopping.insert(navigation);
                SetTimer(v->host, kHeldTimer, 1000, nullptr);
                emit(id, ADW_EVENT_NAVIGATION_ASK, static_cast<int64_t>(navigation), &uri, nullptr, nullptr, {redirected ? 1 : 0, user ? 1 : 0});
                return S_OK;
            }
            // A server sent it on: such a request may not be heard above, so its site is asked about here.
            if (redirected && blocks_sites() && (starts_with(uri, L"http:") || starts_with(uri, L"https:"))) {
                const int answer = site_answer(uri, false);
                if (answer != kSiteOpen) {
                    AskedSite asked;
                    asked.view = id;
                    asked.uri = uri;
                    if (answer == kSiteAsk) ask_site(std::move(asked));
                    else {
                        const int64_t number = g_next_request++;
                        g_asked_sites[number] = std::move(asked);
                        PostMessageW(g_message_window, kSiteDone, static_cast<WPARAM>(answer), static_cast<LPARAM>(number));
                    }
                }
            }
            emit(id, ADW_EVENT_NAVIGATION_STARTING, static_cast<int64_t>(navigation), &uri, nullptr, nullptr, {redirected ? 1 : 0, user ? 1 : 0});
            emit(id, ADW_EVENT_LOADING, 0, nullptr, nullptr, nullptr, {10});
            return S_OK;
        });
    view.webview->add_NavigationStarting(starting, &token); starting->Release();
    auto* loading = callback<ICoreWebView2ContentLoadingEventHandler>(IID_ICoreWebView2ContentLoadingEventHandler,
        [id](ICoreWebView2* sender, ICoreWebView2ContentLoadingEventArgs*) -> HRESULT {
            LPWSTR raw = nullptr;
            sender->get_Source(&raw);
            const std::wstring uri = take(raw);
            emit(id, ADW_EVENT_PAGE_STARTED, 0, &uri);
            emit(id, ADW_EVENT_LOADING, 0, nullptr, nullptr, nullptr, {40});
            return S_OK;
        });
    view.webview->add_ContentLoading(loading, &token); loading->Release();
    Com<ICoreWebView2_2> webview2;
    if (SUCCEEDED(view.webview->QueryInterface(IID_ICoreWebView2_2, webview2.out_void()))) {
        auto* dom = callback<ICoreWebView2DOMContentLoadedEventHandler>(IID_ICoreWebView2DOMContentLoadedEventHandler,
            [id](ICoreWebView2*, ICoreWebView2DOMContentLoadedEventArgs*) -> HRESULT {
                emit(id, ADW_EVENT_LOADING, 0, nullptr, nullptr, nullptr, {80});
                return S_OK;
            });
        webview2->add_DOMContentLoaded(dom, &token); dom->Release();
    }
    auto* completed = callback<ICoreWebView2NavigationCompletedEventHandler>(IID_ICoreWebView2NavigationCompletedEventHandler,
        [id](ICoreWebView2* sender, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
            View* v = view_of(id);
            if (!v) return S_OK;
            UINT64 navigation = 0;
            args->get_NavigationId(&navigation);
            const bool asked = v->cancelled.erase(navigation) != 0;  // stopped for the app's decision
            BOOL success = FALSE;
            args->get_IsSuccess(&success);
            COREWEBVIEW2_WEB_ERROR_STATUS status{};
            args->get_WebErrorStatus(&status);
            v->navigation_completed(navigation, asked || (!success && status == COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED));
            if (asked) {
                log_loading(id, "stopped id=" + std::to_string(navigation) + " error=" + std::to_string(static_cast<int>(status)) + " waiting=" + std::to_string(v->held.size()));
                v->stopping.erase(navigation);
                if (v->stopping.empty()) {
                    KillTimer(v->host, kHeldTimer);
                    if (!v->held.empty()) PostMessageW(v->host, kHeldMessage, 0, 0);
                }
                return S_OK;
            }
            int http = 0;
            Com<ICoreWebView2NavigationCompletedEventArgs2> args2;
            if (SUCCEEDED(args->QueryInterface(IID_ICoreWebView2NavigationCompletedEventArgs2, args2.out_void()))) args2->get_HttpStatusCode(&http);
            LPWSTR raw = nullptr;
            sender->get_Source(&raw);
            const std::wstring uri = take(raw);
            log_loading(id, "finished id=" + std::to_string(navigation) + " ok=" + std::to_string(success != FALSE) + " error=" + std::to_string(static_cast<int>(status)) +
                " http=" + std::to_string(http));
            emit(id, ADW_EVENT_LOADING, 0, nullptr, nullptr, nullptr, {100});
            emit(id, ADW_EVENT_PAGE_FINISHED, static_cast<int64_t>(navigation), &uri, nullptr, nullptr, {success ? 1 : 0, static_cast<int32_t>(status), http});
            return S_OK;
        });
    view.webview->add_NavigationCompleted(completed, &token); completed->Release();
    // A link with target=_blank or window.open: Android's WebView (without
    // setSupportMultipleWindows) loads it in the same view; never a popup window.
    auto* popup = callback<ICoreWebView2NewWindowRequestedEventHandler>(IID_ICoreWebView2NewWindowRequestedEventHandler,
        [](ICoreWebView2* sender, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
            LPWSTR raw = nullptr;
            args->get_Uri(&raw);
            const std::wstring uri = take(raw);
            args->put_Handled(TRUE);
            if (!uri.empty()) sender->Navigate(uri.c_str());
            return S_OK;
        });
    view.webview->add_NewWindowRequested(popup, &token); popup->Release();
    // Camera, microphone, location, notifications...: denied, as Android's
    // WebChromeClient does by default (the app's AppContainer has none of them).
    auto* permission = callback<ICoreWebView2PermissionRequestedEventHandler>(IID_ICoreWebView2PermissionRequestedEventHandler,
        [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) -> HRESULT {
            args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
            return S_OK;
        });
    view.webview->add_PermissionRequested(permission, &token); permission->Release();
    // Downloads go to the app's DownloadListener, never to the user's folders.
    Com<ICoreWebView2_4> webview4;
    if (SUCCEEDED(view.webview->QueryInterface(IID_ICoreWebView2_4, webview4.out_void()))) {
        auto* download = callback<ICoreWebView2DownloadStartingEventHandler>(IID_ICoreWebView2DownloadStartingEventHandler,
            [id](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) -> HRESULT {
                args->put_Cancel(TRUE);
                Com<ICoreWebView2DownloadOperation> operation;
                std::wstring uri, mime, disposition;
                INT64 length = -1;
                if (SUCCEEDED(args->get_DownloadOperation(operation.out())) && operation) {
                    LPWSTR raw = nullptr;
                    if (SUCCEEDED(operation->get_Uri(&raw))) uri = take(raw);
                    raw = nullptr;
                    if (SUCCEEDED(operation->get_MimeType(&raw))) mime = take(raw);
                    raw = nullptr;
                    if (SUCCEEDED(operation->get_ContentDisposition(&raw))) disposition = take(raw);
                    operation->get_TotalBytesToReceive(&length);
                }
                const std::wstring detail = mime + L"\n" + disposition;
                emit(id, ADW_EVENT_DOWNLOAD, 0, &uri, &detail, nullptr, {static_cast<int32_t>(std::min<INT64>(length, 0x7fffffff))});
                return S_OK;
            });
        webview4->add_DownloadStarting(download, &token); download->Release();
    }
    auto* title = callback<ICoreWebView2DocumentTitleChangedEventHandler>(IID_ICoreWebView2DocumentTitleChangedEventHandler,
        [id](ICoreWebView2* sender, IUnknown*) -> HRESULT {
            LPWSTR raw = nullptr;
            sender->get_DocumentTitle(&raw);
            const std::wstring text = take(raw);
            emit(id, ADW_EVENT_TITLE, 0, &text);
            return S_OK;
        });
    view.webview->add_DocumentTitleChanged(title, &token); title->Release();
    auto* history = callback<ICoreWebView2HistoryChangedEventHandler>(IID_ICoreWebView2HistoryChangedEventHandler,
        [id](ICoreWebView2* sender, IUnknown*) -> HRESULT {
            BOOL back = FALSE, forward = FALSE;
            sender->get_CanGoBack(&back);
            sender->get_CanGoForward(&forward);
            emit(id, ADW_EVENT_HISTORY, 0, nullptr, nullptr, nullptr, {back ? 1 : 0, forward ? 1 : 0});
            return S_OK;
        });
    view.webview->add_HistoryChanged(history, &token); history->Release();
    auto* source = callback<ICoreWebView2SourceChangedEventHandler>(IID_ICoreWebView2SourceChangedEventHandler,
        [id](ICoreWebView2* sender, ICoreWebView2SourceChangedEventArgs*) -> HRESULT {
            LPWSTR raw = nullptr;
            sender->get_Source(&raw);
            const std::wstring uri = take(raw);
            emit(id, ADW_EVENT_SOURCE, 0, &uri);
            return S_OK;
        });
    view.webview->add_SourceChanged(source, &token); source->Release();
    auto* failed = callback<ICoreWebView2ProcessFailedEventHandler>(IID_ICoreWebView2ProcessFailedEventHandler,
        [id](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) -> HRESULT {
            COREWEBVIEW2_PROCESS_FAILED_KIND kind{};
            args->get_ProcessFailedKind(&kind);
            int reason = 0;
            Com<ICoreWebView2ProcessFailedEventArgs2> args2;
            if (SUCCEEDED(args->QueryInterface(IID_ICoreWebView2ProcessFailedEventArgs2, args2.out_void()))) {
                COREWEBVIEW2_PROCESS_FAILED_REASON r{};
                args2->get_Reason(&r);
                reason = static_cast<int>(r);
            }
            log_line("process-failed view=" + std::to_string(id) + " kind=" + std::to_string(static_cast<int>(kind)) + " reason=" + std::to_string(reason));
            emit(id, ADW_EVENT_PROCESS_FAILED, 0, nullptr, nullptr, nullptr, {static_cast<int32_t>(kind), reason});
            return S_OK;
        });
    view.webview->add_ProcessFailed(failed, &token); failed->Release();
    // Every request passes here: the provider's own origin, content:// and,
    // when the app's client intercepts, every other request too.
    // Requests of frames of other sites and of workers, where most ads of pages are, pass only by the second way.
    Com<ICoreWebView2_22> webview22;
    if (!hears_all() || FAILED(view.webview->QueryInterface(IID_ICoreWebView2_22, webview22.out_void())) ||
        FAILED(webview22->AddWebResourceRequestedFilterWithRequestSourceKinds(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL, COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL)))
        view.webview->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    view.webview->AddWebResourceRequestedFilter(L"content://*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    auto* requested = callback<ICoreWebView2WebResourceRequestedEventHandler>(IID_ICoreWebView2WebResourceRequestedEventHandler,
        [id](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
            View* v = view_of(id);
            return v ? on_request(*v, args) : S_OK;
        });
    view.webview->add_WebResourceRequested(requested, &token); requested->Release();
    auto* dialog = callback<ICoreWebView2ScriptDialogOpeningEventHandler>(IID_ICoreWebView2ScriptDialogOpeningEventHandler,
        [id](ICoreWebView2*, ICoreWebView2ScriptDialogOpeningEventArgs* args) -> HRESULT {
            View* v = view_of(id);
            return v ? on_dialog(*v, args) : S_OK;
        });
    view.webview->add_ScriptDialogOpening(dialog, &token); dialog->Release();
    Com<ICoreWebView2_14> webview14;
    if (SUCCEEDED(view.webview->QueryInterface(IID_ICoreWebView2_14, webview14.out_void()))) {
        auto* certificate = callback<ICoreWebView2ServerCertificateErrorDetectedEventHandler>(IID_ICoreWebView2ServerCertificateErrorDetectedEventHandler,
            [id](ICoreWebView2*, ICoreWebView2ServerCertificateErrorDetectedEventArgs* args) -> HRESULT {
                View* v = view_of(id);
                return v ? on_certificate(*v, args) : S_OK;
            });
        webview14->add_ServerCertificateErrorDetected(certificate, &token); certificate->Release();
    }
    Com<ICoreWebView2Settings> settings;
    if (SUCCEEDED(view.webview->get_Settings(settings.out()))) {
        // No window.chrome.webview on Android pages; no Edge status bar or
        // developer tools; Android WebView has no browser autofill prompts.
        settings->put_IsWebMessageEnabled(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreDefaultScriptDialogsEnabled(FALSE);  // ScriptDialogOpening instead
        Com<ICoreWebView2Settings4> settings4;
        if (SUCCEEDED(settings->QueryInterface(IID_ICoreWebView2Settings4, settings4.out_void()))) {
            settings4->put_IsGeneralAutofillEnabled(FALSE);
            settings4->put_IsPasswordAutosaveEnabled(FALSE);
        }
        // A sideways swipe is the app's (ADW_EVENT_NAVIGATE), never Edge's own step in its history.
        Com<ICoreWebView2Settings6> settings6;
        if (SUCCEEDED(settings->QueryInterface(IID_ICoreWebView2Settings6, settings6.out_void()))) settings6->put_IsSwipeNavigationEnabled(FALSE);
    }
    Com<ICoreWebView2Controller3> controller3;
    if (SUCCEEDED(view.controller->QueryInterface(IID_ICoreWebView2Controller3, controller3.out_void()))) {
        double scale = 1.0;
        if (SUCCEEDED(controller3->get_RasterizationScale(&scale)) && scale > 0) view.scale = scale;
    }
    subscribe_console(view);
    if (!view.hidden_service) { subscribe_navigation(view); subscribe_keys(view); }
}

void create_view(const AdwMessage& m) {
    auto& slot = g_views[m.view];
    if (!slot) slot = std::make_unique<View>();
    View& view = *slot;
    view.id = m.view;
    if (view.creating || view.ready) return;
    view.creating = true;
    view.hidden_service = m.view == kServiceView;
    read_geometry(view, m);
    HWND parent = static_cast<HWND>(m.window);
    if (view.hidden_service) {
        if (!g_service_window)
            g_service_window = CreateWindowExW(WS_EX_TOOLWINDOW, kHostClass, L"AndroDos WebView service", WS_POPUP, 0, 0, 16, 16,
                                               nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        view.host = g_service_window;
    } else {
        if (parent && !IsWindow(parent)) {
            const std::vector<int32_t> result{static_cast<int32_t>(E_INVALIDARG)};
            emit(view.id, ADW_EVENT_CREATED, 0, nullptr, nullptr, nullptr, result);
            view.creating = false;
            return;
        }
        // Without a window (a WebView the app never put on screen, only runs
        // a page in) the host is a hidden window of its own; attach() moves it
        // when the view gets a place.
        view.detached = !parent;
        if (parent) attach(view, parent);
        view.host = CreateWindowExW(parent ? 0 : WS_EX_TOOLWINDOW, kHostClass, L"",
                                    (parent ? WS_CHILD : WS_POPUP) | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 1, 1,
                                    parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    }
    if (!view.host) {
        const std::vector<int32_t> result{static_cast<int32_t>(HRESULT_FROM_WIN32(GetLastError()))};
        emit(view.id, ADW_EVENT_CREATED, 0, nullptr, nullptr, nullptr, result);
        view.creating = false;
        return;
    }
    if (!view.hidden_service) apply_bounds(view);
    const int32_t id = view.id;
    const double started = now_ms();
    auto* handler = callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
        [id, started](HRESULT error, ICoreWebView2Controller* controller) -> HRESULT {
            View* v = view_of(id);
            if (!v) { if (controller) controller->Close(); return S_OK; }
            v->creating = false;
            if (FAILED(error) || !controller || v->closed) {
                if (controller) controller->Close();
                log_line("controller view=" + std::to_string(id) + " hr=" + hex(error));
                emit(id, ADW_EVENT_CREATED, 0, nullptr, nullptr, nullptr, {static_cast<int32_t>(FAILED(error) ? error : E_ABORT)});
                return S_OK;
            }
            v->controller.attach(controller);
            v->controller->get_CoreWebView2(v->webview.out());
            v->ready = true;
            hook(*v);
            if (!v->hidden_service) apply_bounds(*v);
            else v->controller->put_IsVisible(FALSE);
            log_line("controller view=" + std::to_string(id) + " ready ms=" + std::to_string(static_cast<long long>(now_ms() - started)));
            // ints[1]: the controller's rasterization scale (thousandths): page
            // coordinates are the view's pixels divided by it.
            emit(id, ADW_EVENT_CREATED, 0, nullptr, nullptr, nullptr, {0, static_cast<int32_t>(v->scale * 1000.0 + 0.5)});
            flush_queue(*v);
            // Cookie operations waiting for the profile's cookie manager.
            if (!g_cookie_waiting.empty()) {
                std::vector<Owned> waiting;
                waiting.swap(g_cookie_waiting);
                for (const auto& item : waiting) { const auto message = item.message(); run(message); }
            }
            return S_OK;
        });
    const HRESULT hr = g_environment->CreateCoreWebView2Controller(view.host, handler);
    handler->Release();
    if (SUCCEEDED(hr)) ++g_controllers_requested;
    if (FAILED(hr)) {
        view.creating = false;
        emit(view.id, ADW_EVENT_CREATED, 0, nullptr, nullptr, nullptr, {static_cast<int32_t>(hr)});
    }
}

void close_view(View& view) {
    view.closed = true;
    if (view.controller) view.controller->Close();
    view.controller.reset();
    view.webview.reset();
    view.console_receiver.reset();
    view.exception_receiver.reset();
    view.navigation_receiver.reset();
    if (view.host && view.host != g_service_window) DestroyWindow(view.host);
    view.host = nullptr;
    for (auto it = g_requests.begin(); it != g_requests.end();) {
        if (it->second.view == view.id) { if (it->second.deferral) it->second.deferral->Complete(); it = g_requests.erase(it); }
        else ++it;
    }
    for (auto it = g_asked_sites.begin(); it != g_asked_sites.end();) {
        if (it->second.view == view.id) { if (it->second.deferral) it->second.deferral->Complete(); it = g_asked_sites.erase(it); }
        else ++it;
    }
    for (auto it = g_dialogs.begin(); it != g_dialogs.end();) {
        if (it->second.view == view.id) { if (it->second.deferral) it->second.deferral->Complete(); it = g_dialogs.erase(it); }
        else ++it;
    }
    for (auto it = g_certificates.begin(); it != g_certificates.end();) {
        if (it->second.view == view.id) { if (it->second.deferral) it->second.deferral->Complete(); it = g_certificates.erase(it); }
        else ++it;
    }
}

// --------------------------------------------------------------- cookies
Com<ICoreWebView2CookieManager> g_cookie_manager;
ICoreWebView2CookieManager* cookie_manager() {
    Com<ICoreWebView2CookieManager>& manager = g_cookie_manager;
    if (manager) return manager.get();
    for (auto& [id, view] : g_views) {
        if (!view->ready || !view->webview) continue;
        Com<ICoreWebView2_2> webview2;
        if (SUCCEEDED(view->webview->QueryInterface(IID_ICoreWebView2_2, webview2.out_void())) && SUCCEEDED(webview2->get_CookieManager(manager.out())))
            return manager.get();
    }
    return nullptr;
}
// Days since 1970-01-01 for a civil date (Howard Hinnant's algorithm).
long long days_from_civil(long long y, int m, int d) {
    y -= m <= 2 ? 1 : 0;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const long long yoe = y - era * 400;
    const long long doy = (153LL * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
// "Wdy, DD Mon YYYY HH:MM:SS GMT" (and the dashed variant) -> seconds.
bool http_date(const std::wstring& text, double& seconds) {
    static const wchar_t* months[] = {L"jan", L"feb", L"mar", L"apr", L"may", L"jun", L"jul", L"aug", L"sep", L"oct", L"nov", L"dec"};
    std::wstring t = text;
    for (auto& c : t) if (c == L'-' || c == L',') c = L' ';
    int day = 0, year = 0, hour = 0, minute = 0, second = 0;
    wchar_t weekday[16]{}, month[16]{};
    if (swscanf_s(t.c_str(), L"%15s %d %15s %d %d:%d:%d", weekday, 16, &day, month, 16, &year, &hour, &minute, &second) != 7) return false;
    int m = -1;
    for (int i = 0; i < 12; ++i) if (_wcsnicmp(month, months[i], 3) == 0) m = i + 1;
    if (m < 0) return false;
    if (year < 100) year += year < 70 ? 2000 : 1900;
    seconds = static_cast<double>(days_from_civil(year, m, day) * 86400LL + hour * 3600 + minute * 60 + second);
    return true;
}
std::wstring host_of(const std::wstring& url) {
    const size_t scheme = url.find(L"://");
    if (scheme == std::wstring::npos) return {};
    size_t begin = scheme + 3;
    size_t end = url.find_first_of(L"/?#", begin);
    std::wstring authority = url.substr(begin, end == std::wstring::npos ? std::wstring::npos : end - begin);
    const size_t at = authority.rfind(L'@');
    if (at != std::wstring::npos) authority = authority.substr(at + 1);
    const size_t colon = authority.rfind(L':');
    if (colon != std::wstring::npos && authority.find(L']') == std::wstring::npos) authority = authority.substr(0, colon);
    return authority;
}
std::wstring lower(std::wstring text) { for (auto& c : text) c = static_cast<wchar_t>(towlower(c)); return text; }
std::wstring trim(std::wstring text) {
    while (!text.empty() && iswspace(text.front())) text.erase(text.begin());
    while (!text.empty() && iswspace(text.back())) text.pop_back();
    return text;
}

void cookie_result(int64_t id, bool ok, const std::wstring& text) {
    emit(0, ADW_EVENT_COOKIE, id, &text, nullptr, nullptr, {ok ? 1 : 0});
}
void cookie(const AdwMessage& m) {
    ICoreWebView2CookieManager* manager = cookie_manager();
    if (!manager) {
        // The profile's cookie manager comes from a WebView: a never-shown
        // one is made for cookie calls before the app's first WebView.
        g_cookie_waiting.push_back(Owned::of(m));
        if (!view_of(kServiceView)) {
            AdwMessage create{};
            create.view = kServiceView; create.kind = ADW_OP_CREATE;
            run(create);
        }
        return;
    }
    const int op = m.int_count > 0 ? m.ints[0] : 0;
    const int64_t id = m.id;
    const std::wstring url = m.s1 ? m.s1 : L"";
    if (op == 1) {
        // Set-Cookie syntax, as android.webkit.CookieManager.setCookie takes it.
        const std::wstring text = m.s2 ? m.s2 : L"";
        std::vector<std::wstring> parts;
        size_t at = 0;
        while (at <= text.size()) {
            size_t end = text.find(L';', at);
            if (end == std::wstring::npos) end = text.size();
            parts.push_back(trim(text.substr(at, end - at)));
            at = end + 1;
        }
        if (parts.empty() || parts[0].find(L'=') == std::wstring::npos) { cookie_result(id, false, L"malformed"); return; }
        const std::wstring name = trim(parts[0].substr(0, parts[0].find(L'='))), value = trim(parts[0].substr(parts[0].find(L'=') + 1));
        std::wstring domain = host_of(url), path = L"/";
        double expires = -1;
        bool secure = false, http_only = false;
        COREWEBVIEW2_COOKIE_SAME_SITE_KIND same_site = COREWEBVIEW2_COOKIE_SAME_SITE_KIND_LAX;
        for (size_t i = 1; i < parts.size(); ++i) {
            const size_t eq = parts[i].find(L'=');
            const std::wstring key = lower(trim(parts[i].substr(0, eq)));
            const std::wstring val = eq == std::wstring::npos ? L"" : trim(parts[i].substr(eq + 1));
            if (key == L"domain" && !val.empty()) domain = val.front() == L'.' ? val : L"." + val;
            else if (key == L"path" && !val.empty()) path = val;
            else if (key == L"max-age") expires = static_cast<double>(std::time(nullptr)) + _wtof(val.c_str());
            else if (key == L"expires" && expires < 0) { double s = 0; if (http_date(val, s)) expires = s; }
            else if (key == L"secure") secure = true;
            else if (key == L"httponly") http_only = true;
            else if (key == L"samesite") {
                const std::wstring v = lower(val);
                same_site = v == L"none" ? COREWEBVIEW2_COOKIE_SAME_SITE_KIND_NONE : v == L"strict" ? COREWEBVIEW2_COOKIE_SAME_SITE_KIND_STRICT
                                                                                  : COREWEBVIEW2_COOKIE_SAME_SITE_KIND_LAX;
            }
        }
        Com<ICoreWebView2Cookie> made;
        HRESULT hr = manager->CreateCookie(name.c_str(), value.c_str(), domain.c_str(), path.c_str(), made.out());
        if (SUCCEEDED(hr)) {
            if (expires >= 0) made->put_Expires(expires);
            made->put_IsSecure(secure ? TRUE : FALSE);
            made->put_IsHttpOnly(http_only ? TRUE : FALSE);
            made->put_SameSite(same_site);
            hr = manager->AddOrUpdateCookie(made.get());
        }
        cookie_result(id, SUCCEEDED(hr), SUCCEEDED(hr) ? std::wstring() : L"error " + std::to_wstring(static_cast<long>(hr)));
        return;
    }
    if (op == 3) { const HRESULT hr = manager->DeleteAllCookies(); log_loading(0, "cookies removed hr=" + hex(hr)); cookie_result(id, SUCCEEDED(hr), L""); return; }
    // get (2), remove session (4), has (5), remove expired (6): through the list.
    auto* handler = callback<ICoreWebView2GetCookiesCompletedHandler>(IID_ICoreWebView2GetCookiesCompletedHandler,
        [id, op](HRESULT error, ICoreWebView2CookieList* list) -> HRESULT {
            ICoreWebView2CookieManager* current = cookie_manager();
            std::wstring text;
            UINT count = 0;
            if (SUCCEEDED(error) && list && SUCCEEDED(list->get_Count(&count))) {
                for (UINT i = 0; i < count; ++i) {
                    Com<ICoreWebView2Cookie> item;
                    if (FAILED(list->GetValueAtIndex(i, item.out()))) continue;
                    if (op == 2) {
                        LPWSTR name = nullptr, value = nullptr;
                        item->get_Name(&name); item->get_Value(&value);
                        if (!text.empty()) text += L"; ";
                        text += take(name) + L"=" + take(value);
                    } else if (op == 4 && current) {
                        BOOL session = FALSE;
                        if (SUCCEEDED(item->get_IsSession(&session)) && session) current->DeleteCookie(item.get());
                    }
                }
            }
            if (op == 5) text = count ? L"1" : L"0";
            cookie_result(id, SUCCEEDED(error), text);
            return S_OK;
        });
    const HRESULT hr = manager->GetCookies(op == 2 ? url.c_str() : L"", handler);
    handler->Release();
    if (FAILED(hr)) cookie_result(id, false, L"");
}

// --------------------------------------------------------------- shutdown
// Messages for the engine's own window-thread loop (no window) are kept and
// posted again: the nested wait below must not lose them.
void pump_until(const std::function<bool()>& done, DWORD timeout_ms) {
    const double deadline = now_ms() + timeout_ms;
    std::vector<MSG> thread_messages;
    while (!done() && now_ms() < deadline) {
        MsgWaitForMultipleObjectsEx(0, nullptr, 50, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) { PostQuitMessage(static_cast<int>(message.wParam)); goto done; }
            if (!message.hwnd) { thread_messages.push_back(message); continue; }
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
done:
    for (const auto& m : thread_messages) PostThreadMessageW(GetCurrentThreadId(), m.message, m.wParam, m.lParam);
}

void shutdown(const AdwMessage& m) {
    const DWORD timeout = m.int_count > 0 && m.ints[0] > 0 ? static_cast<DWORD>(m.ints[0]) : 20000;
    g_shutting_down = true;
    for (auto& [id, view] : g_views) close_view(*view);
    g_views.clear();
    g_requests.clear();
    g_asked_sites.clear();
    g_dialogs.clear();
    g_certificates.clear();
    g_cookie_manager.reset();
    const double started = now_ms();
    // browser_exited: 1 the browser process exited, 0 it did not in time,
    // 2 no controller was ever asked for (an app that made a WebView it
    // never showed): nothing of the app's is in the browser, and it lives
    // as long as the environment, so nothing to wait for; the engine ends it
    // with the app's job.
    int exited = g_environment ? 0 : 1;
    if (g_environment && g_controllers_requested == 0) {
        exited = 2;
    } else if (g_environment) {
        // Cookies and storage are on disk once the browser process is gone.
        pump_until([] { return g_browser_exited.load(); }, timeout);
        exited = g_browser_exited.load() ? 1 : 0;
    }
    g_environment.reset();
    if (g_service_window) { DestroyWindow(g_service_window); g_service_window = nullptr; }
    log_line("shutdown browser_exited=" + std::to_string(exited) + " controllers=" + std::to_string(g_controllers_requested) +
             " ms=" + std::to_string(static_cast<long long>(now_ms() - started)));
    emit(0, ADW_EVENT_SHUTDOWN, 0, nullptr, nullptr, nullptr, {exited, static_cast<int32_t>(now_ms() - started)});
}

// ------------------------------------------------------- engine job test
// Tests only (ANDRODOS_WEBVIEW_TEST=spawn-foreign): a child that is not the
// WebView2 runtime, started from inside the app once its job admits
// WebView2. The engine must end it.
void report_test(std::wstring text) {
    emit(0, ADW_EVENT_TEST, 0, &text);
}
void test_spawn() {
    // cmd.exe, suspended: the child does nothing on its own. The engine ends
    // it as soon as the job reports it, which can be before CreateProcessW
    // has finished setting it up: CreateProcessW then fails (seen as
    // ERROR_ACCESS_DENIED on both runner images) and the engine's record of
    // the kill is the evidence. Either outcome is reported as it came.
    wchar_t system[MAX_PATH]{};
    GetSystemDirectoryW(system, MAX_PATH);
    const std::wstring exe = std::wstring(system) + L"\\cmd.exe";
    std::wstring command = L"\"" + exe + L"\" /d /c ping -n 30 127.0.0.1";
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION info{};
    const double started = now_ms();
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &startup, &info)) {
        const DWORD error = GetLastError();
        report_test(L"spawned=0 error=" + std::to_wstring(error) + L" ms=" + std::to_wstring(static_cast<long long>(now_ms() - started)) + L" image=" + exe);
        return;
    }
    CloseHandle(info.hThread);
    HWND target = g_message_window;
    const DWORD pid = info.dwProcessId;
    HANDLE process = info.hProcess;
    std::thread([target, pid, process, started, exe] {
        const DWORD wait = WaitForSingleObject(process, 20000);
        DWORD code = 0;
        GetExitCodeProcess(process, &code);
        CloseHandle(process);
        wchar_t line[2048];
        swprintf_s(line, L"spawned=1 pid=%lu ended=%d exit=0x%08lx ms=%lld image=%s", static_cast<unsigned long>(pid),
                   wait == WAIT_OBJECT_0 ? 1 : 0, static_cast<unsigned long>(code), static_cast<long long>(now_ms() - started), exe.c_str());
        auto* text = new std::wstring(line);
        if (!target || !PostMessageW(target, kTestDone, 0, reinterpret_cast<LPARAM>(text))) delete text;
    }).detach();
}

// ------------------------------------------------------------ environment
void init(const AdwMessage& m) {
    if (g_environment || g_environment_creating) return;
    if (!register_classes()) { emit(0, ADW_EVENT_READY, 0, nullptr, nullptr, nullptr, {static_cast<int32_t>(HRESULT_FROM_WIN32(GetLastError()))}); return; }
    if (!g_message_window)
        g_message_window = CreateWindowExW(0, kMessageClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    // The window thread is the engine's; WebView2 needs it to be an STA.
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(com) && com != RPC_E_CHANGED_MODE) log_line("CoInitializeEx " + hex(com));
    g_runtime = m.s1 ? m.s1 : L"";
    g_user_data = m.s2 ? m.s2 : L"";
    std::wstring third = m.s3 ? m.s3 : L"";
    const size_t split = third.find(L'\n');
    g_package = third.substr(0, split);
    g_language = split == std::wstring::npos ? L"" : third.substr(split + 1);
    std::wstring proxy;
    if (const size_t next = g_language.find(L'\n'); next != std::wstring::npos) {
        proxy = g_language.substr(next + 1);
        g_language.resize(next);
    }
    CreateDirectoryW(g_user_data.c_str(), nullptr);
    auto* options = new EnvironmentOptions(g_language, L"156.0.0.0");
    // The app's proxy is in its own process (framework_proxy.cpp): one on this PC WebView2 could not reach from the AppContainer.
    if (!proxy.empty() && proxy.find_first_not_of(L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789.-:") == std::wstring::npos)
        options->put_AdditionalBrowserArguments((L"--proxy-server=" + proxy).c_str());
    auto* content = new SchemeRegistration(L"content");
    options->add_scheme(content);
    content->Release();
    g_environment_creating = true;
    const double started = now_ms();
    auto* handler = callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
        [started](HRESULT error, ICoreWebView2Environment* created) -> HRESULT {
            g_environment_creating = false;
            std::wstring version;
            if (SUCCEEDED(error) && created) {
                g_environment.attach(created);
                LPWSTR raw = nullptr;
                if (SUCCEEDED(created->get_BrowserVersionString(&raw))) version = take(raw);
                Com<ICoreWebView2Environment5> env5;
                if (SUCCEEDED(created->QueryInterface(IID_ICoreWebView2Environment5, env5.out_void()))) {
                    EventRegistrationToken token{};
                    auto* exited = callback<ICoreWebView2BrowserProcessExitedEventHandler>(IID_ICoreWebView2BrowserProcessExitedEventHandler,
                        [](ICoreWebView2Environment*, ICoreWebView2BrowserProcessExitedEventArgs* args) -> HRESULT {
                            COREWEBVIEW2_BROWSER_PROCESS_EXIT_KIND kind{};
                            args->get_BrowserProcessExitKind(&kind);
                            g_browser_exited = true;
                            log_line("browser-exited kind=" + std::to_string(static_cast<int>(kind)));
                            return S_OK;
                        });
                    env5->add_BrowserProcessExited(exited, &token);
                    exited->Release();
                }
            } else {
                g_environment_failed = true;
            }
            log_line("environment hr=" + hex(FAILED(error) ? error : (created ? S_OK : E_POINTER)) + " version=" + utf8(version) +
                     " ms=" + std::to_string(static_cast<long long>(now_ms() - started)));
            emit(0, ADW_EVENT_READY, 0, &version, nullptr, nullptr, {static_cast<int32_t>(FAILED(error) ? error : (created ? S_OK : E_POINTER))});
            std::vector<Owned> waiting;
            waiting.swap(g_waiting);
            for (const auto& item : waiting) {
                const auto message = item.message();
                if (g_environment) run(message);
                else emit(item.view, ADW_EVENT_CREATED, 0, nullptr, nullptr, nullptr, {static_cast<int32_t>(FAILED(error) ? error : E_FAIL)});
            }
            return S_OK;
        });
    const HRESULT hr = CreateCoreWebView2EnvironmentWithOptions(g_runtime.empty() ? nullptr : g_runtime.c_str(), g_user_data.c_str(),
                                                                 static_cast<ICoreWebView2EnvironmentOptions*>(options), handler);
    handler->Release();
    options->Release();
    if (FAILED(hr)) {
        g_environment_creating = false;
        g_environment_failed = true;
        log_line("environment call hr=" + hex(hr));
        emit(0, ADW_EVENT_READY, 0, nullptr, nullptr, nullptr, {static_cast<int32_t>(hr)});
    }
}

// ----------------------------------------------------------------- dispatch
void run(const AdwMessage& m) {
    if (g_shutting_down && m.kind != ADW_OP_SHUTDOWN) return;
    switch (m.kind) {
    case ADW_OP_INIT: init(m); return;
    case ADW_OP_SHUTDOWN: shutdown(m); return;
    case ADW_OP_RESPOND: respond(m); return;
    case ADW_OP_DIALOG: answer_dialog(m); return;
    case ADW_OP_CERTIFICATE: answer_certificate(m); return;
    case ADW_OP_COOKIE: cookie(m); return;
    case ADW_OP_TEST_SPAWN: test_spawn(); return;
    case ADW_OP_CREATE:
        if (!g_environment) {
            if (g_environment_failed) emit(m.view, ADW_EVENT_CREATED, 0, nullptr, nullptr, nullptr, {static_cast<int32_t>(E_FAIL)});
            else g_waiting.push_back(Owned::of(m));
            return;
        }
        create_view(m);
        return;
    default: break;
    }
    // WebView2 is still starting (a second or more, the first time): the view is made where it is then, not where
    // it was when it asked. AntennaPod's notes stayed over the player they had been on while it slid in.
    if (m.kind == ADW_OP_BOUNDS || m.kind == ADW_OP_CLOSE) {
        const auto waiting = std::find_if(g_waiting.begin(), g_waiting.end(), [&](const Owned& w) { return w.view == m.view && w.kind == ADW_OP_CREATE; });
        if (waiting != g_waiting.end()) {
            if (m.kind == ADW_OP_CLOSE) { g_waiting.erase(waiting); g_views.erase(m.view); return; }
            if (m.int_count > 0) waiting->ints.assign(m.ints, m.ints + m.int_count);
            if (m.window) waiting->window = m.window;
            return;
        }
    }
    View* view = view_of(m.view);
    if (!view) {
        // Commands for a view whose creation is still waiting for the environment.
        for (auto& waiting : g_waiting) if (waiting.view == m.view && waiting.kind == ADW_OP_CREATE) {
            auto& slot = g_views[m.view];
            if (!slot) { slot = std::make_unique<View>(); slot->id = m.view; }
            slot->queued.push_back(Owned::of(m));
            return;
        }
        return;
    }
    if (m.kind == ADW_OP_CLOSE) { close_view(*view); g_views.erase(m.view); return; }
    if (m.kind == ADW_OP_BOUNDS) {
        read_geometry(*view, m);
        if (m.window && view->host && !view->hidden_service) attach(*view, static_cast<HWND>(m.window));
        apply_bounds(*view);
        return;
    }
    if (m.kind == ADW_OP_CLIENT) {
        view->intercept_all = m.int_count > 0 && m.ints[0] != 0;
        view->ask_navigation = m.int_count > 1 && m.ints[1] != 0;
        return;
    }
    if (m.kind == ADW_OP_BACKGROUND && m.int_count > 0) {
        view->background = RGB((m.ints[0] >> 16) & 0xFF, (m.ints[0] >> 8) & 0xFF, m.ints[0] & 0xFF);
        if (view->host && !view->hidden_service) InvalidateRect(view->host, nullptr, TRUE);
    }
    if (!view->ready) { view->queued.push_back(Owned::of(m)); return; }
    ICoreWebView2* webview = view->webview.get();
    const bool stop = m.kind == ADW_OP_HISTORY && m.int_count > 0 && m.ints[0] == 4;
    if (m.kind == ADW_OP_NAVIGATE || m.kind == ADW_OP_NAVIGATE_STRING || m.kind == ADW_OP_HISTORY) {
        if (stop) view->held.clear();
        else if (!view->stopping.empty() || !view->held.empty()) { view->held.push_back(Owned::of(m)); return; }
        if (m.kind != ADW_OP_NAVIGATE) view->allowed = {};
    }
    switch (m.kind) {
    case ADW_OP_NAVIGATE: {
        view->expect_navigation(m.s1 ? m.s1 : L"about:blank");
        log_loading(m.view, "asked for");
        if (m.int_count > 0 && m.ints[0] == 1 && m.s1 && (starts_with(m.s1, L"https:") || starts_with(m.s1, L"http:"))) {
            view->allowed = Owned::of(m);
            SetTimer(view->host, kAskedTimer, 3000, nullptr);
        } else view->allowed = {};
        const std::wstring method = m.s3 ? m.s3 : L"GET";
        if ((m.s2 && *m.s2) || m.byte_count || method != L"GET") {
            Com<ICoreWebView2_2> webview2;
            Com<ICoreWebView2Environment2> env2;
            Com<ICoreWebView2WebResourceRequest> request;
            IStream* body = m.byte_count ? SHCreateMemStream(m.bytes, m.byte_count) : nullptr;
            HRESULT hr = webview->QueryInterface(IID_ICoreWebView2_2, webview2.out_void());
            if (SUCCEEDED(hr)) hr = g_environment->QueryInterface(IID_ICoreWebView2Environment2, env2.out_void());
            if (SUCCEEDED(hr)) hr = env2->CreateWebResourceRequest(m.s1, method.c_str(), body, m.s2 ? m.s2 : L"", request.out());
            if (SUCCEEDED(hr)) hr = webview2->NavigateWithWebResourceRequest(request.get());
            if (body) body->Release();
            if (FAILED(hr)) { log_line("navigate-request hr=" + hex(hr)); webview->Navigate(m.s1); }
        } else {
            const HRESULT hr = webview->Navigate(m.s1 ? m.s1 : L"about:blank");
            if (FAILED(hr)) log_line("navigate hr=" + hex(hr));
        }
        return;
    }
    case ADW_OP_NAVIGATE_STRING:
        view->expect_navigation(nullptr);
        webview->NavigateToString(m.s1 ? m.s1 : L"");
        return;
    case ADW_OP_SCRIPT: {
        const int32_t id = view->id;
        const int64_t request = m.id;
        auto* handler = callback<ICoreWebView2ExecuteScriptCompletedHandler>(IID_ICoreWebView2ExecuteScriptCompletedHandler,
            [id, request](HRESULT error, LPCWSTR result) -> HRESULT {
                const std::wstring text = result ? result : L"null";
                emit(id, ADW_EVENT_SCRIPT_RESULT, request, &text, nullptr, nullptr, {static_cast<int32_t>(error)});
                return S_OK;
            });
        const HRESULT hr = webview->ExecuteScript(m.s1 ? m.s1 : L"", handler);
        handler->Release();
        if (FAILED(hr)) { const std::wstring null_text = L"null"; emit(view->id, ADW_EVENT_SCRIPT_RESULT, m.id, &null_text, nullptr, nullptr, {static_cast<int32_t>(hr)}); }
        return;
    }
    case ADW_OP_DOCUMENT_SCRIPT: {
        const int32_t id = view->id;
        const int64_t key = m.id;
        if (!m.s1) {
            const auto at = view->scripts.find(key);
            if (at != view->scripts.end()) { webview->RemoveScriptToExecuteOnDocumentCreated(at->second.c_str()); view->scripts.erase(at); }
            else view->scripts_waiting_removal.push_back(key);
            return;
        }
        auto* handler = callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(IID_ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler,
            [id, key](HRESULT error, LPCWSTR script_id) -> HRESULT {
                View* v = view_of(id);
                if (!v || FAILED(error) || !script_id) return S_OK;
                auto removed = std::find(v->scripts_waiting_removal.begin(), v->scripts_waiting_removal.end(), key);
                if (removed != v->scripts_waiting_removal.end()) {
                    v->scripts_waiting_removal.erase(removed);
                    if (v->webview) v->webview->RemoveScriptToExecuteOnDocumentCreated(script_id);
                    return S_OK;
                }
                v->scripts[key] = script_id;
                return S_OK;
            });
        webview->AddScriptToExecuteOnDocumentCreated(m.s1, handler);
        handler->Release();
        return;
    }
    case ADW_OP_SETTINGS: {
        Com<ICoreWebView2Settings> settings;
        if (FAILED(webview->get_Settings(settings.out()))) return;
        if (m.int_count > 0) settings->put_IsScriptEnabled(m.ints[0] ? TRUE : FALSE);
        if (m.int_count > 1) settings->put_AreDefaultContextMenusEnabled(m.ints[1] ? TRUE : FALSE);
        if (m.int_count > 2) settings->put_IsZoomControlEnabled(m.ints[2] ? TRUE : FALSE);
        if (m.s1) {
            Com<ICoreWebView2Settings2> settings2;
            if (SUCCEEDED(settings->QueryInterface(IID_ICoreWebView2Settings2, settings2.out_void()))) settings2->put_UserAgent(m.s1);
        }
        return;
    }
    case ADW_OP_HISTORY: {
        const int action = m.int_count > 0 ? m.ints[0] : 0;
        // The app's own history navigations: never put to shouldOverrideUrlLoading.
        if (action >= 1 && action <= 3) view->expect_navigation(nullptr);
        if (action == 1) webview->GoBack();
        else if (action == 2) webview->GoForward();
        else if (action == 3) webview->Reload();
        else if (action == 4) webview->Stop();
        return;
    }
    case ADW_OP_INPUT:
        if (m.s1) devtools(*view, m.s1, m.s2 ? m.s2 : L"{}");
        return;
    case ADW_OP_FOCUS:
        // The page behaves as focused while the Android view has focus,
        // without taking Windows' keyboard focus from the app's window
        // (text reaches it through the Android input method).
        devtools(*view, L"Emulation.setFocusEmulationEnabled", m.int_count > 0 && m.ints[0] ? L"{\"enabled\":true}" : L"{\"enabled\":false}");
        return;
    case ADW_OP_BACKGROUND: {
        Com<ICoreWebView2Controller2> controller2;
        if (m.int_count > 0 && SUCCEEDED(view->controller->QueryInterface(IID_ICoreWebView2Controller2, controller2.out_void()))) {
            const uint32_t argb = static_cast<uint32_t>(m.ints[0]);
            COREWEBVIEW2_COLOR color{static_cast<BYTE>(argb >> 24), static_cast<BYTE>(argb >> 16), static_cast<BYTE>(argb >> 8), static_cast<BYTE>(argb)};
            // View2 sends the colour as it is seen, over what is behind the view.
            color.A = 255;
            controller2->put_DefaultBackgroundColor(color);
        }
        return;
    }
    default:
        return;
    }
}

// No C++ exception crosses the C boundary into the engine.
const AdwBridge g_bridge = {ADW_ABI_VERSION, [](const AdwMessage* m) -> int32_t {
    if (!m) return -1;
    try {
        run(*m);
    } catch (const std::exception& e) {
        log_line(std::string("command ") + std::to_string(m->kind) + " failed: " + e.what());
        return -2;
    } catch (...) {
        log_line("command " + std::to_string(m->kind) + " failed");
        return -2;
    }
    return 0;
}};

}  // namespace

extern "C" __declspec(dllexport) const AdwBridge* AndroDosWebView2Bridge(uint32_t abi_version, AdwEventSink sink, void* context) {
    if (abi_version != ADW_ABI_VERSION || !sink) return nullptr;
    g_sink = sink;
    g_context = context;
    return &g_bridge;
}
