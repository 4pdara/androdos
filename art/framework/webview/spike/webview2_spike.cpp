// WebView milestone 0 spike (art/framework/WEBVIEW-HOST.md): can Microsoft
// Edge WebView2 (the Evergreen runtime that is part of Windows) start, run
// script and render from a process inside an AppContainer like the engine's,
// and with which capabilities, job limits and ACLs?
//
// This is a probe, not part of the engine or its sandbox. One executable has
// two modes:
//   launch  (outside, run by scripts/webview2-windows-spike.py): creates or
//           reuses an AppContainer profile, sets the engine's file ACLs on the
//           probe's own folder and the WebView2 user data folder, optionally
//           puts the child in a job like the engine's, starts `probe` with the
//           requested capabilities, inspects every msedgewebview2.exe process
//           it causes (token, AppContainer SID, integrity, capabilities, job,
//           command line) and writes one JSON report.
//   probe   (the child): uses only the public WebView2 API (SDK loader linked
//           statically) and prints one JSON object per step on stdout.
// Every HRESULT is recorded; nothing is retried or hidden. The engine's real
// AppContainer launch is engine/src/sandbox.cpp; the attributes reproduced
// here are the ones that matter to WebView2 (AppContainer SID, capability
// list, job active-process limit, file ACLs, the engine's small environment).
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <windows.h>
#include <objbase.h>
#include <shlwapi.h>
#include <wincodec.h>
#include <sddl.h>
#include <userenv.h>
#include <tlhelp32.h>
#include <dcomp.h>
#include <aclapi.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "WebView2.h"

namespace {

// ---------------------------------------------------------------- utilities
std::string utf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}
std::wstring widen(const std::string& text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
    return out;
}
std::string hex(HRESULT hr) {
    char buffer[16];
    std::snprintf(buffer, sizeof(buffer), "0x%08lx", static_cast<unsigned long>(hr));
    return buffer;
}
std::string escape(const std::string& text) {
    std::string out;
    for (const unsigned char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", c); out += b; }
            else out += static_cast<char>(c);
        }
    }
    return out;
}
// A flat JSON object builder: values are already-encoded JSON fragments.
class Json {
    std::vector<std::pair<std::string, std::string>> fields_;
public:
    Json& str(const std::string& key, const std::string& value) { fields_.emplace_back(key, "\"" + escape(value) + "\""); return *this; }
    Json& wstr(const std::string& key, const std::wstring& value) { return str(key, utf8(value)); }
    Json& num(const std::string& key, double value) { char b[64]; std::snprintf(b, sizeof(b), "%.17g", value); fields_.emplace_back(key, b); return *this; }
    Json& integer(const std::string& key, long long value) { fields_.emplace_back(key, std::to_string(value)); return *this; }
    Json& boolean(const std::string& key, bool value) { fields_.emplace_back(key, value ? "true" : "false"); return *this; }
    Json& raw(const std::string& key, const std::string& json) { fields_.emplace_back(key, json); return *this; }
    Json& hr(const std::string& key, HRESULT value) { return str(key, hex(value)); }
    std::string text() const {
        std::string out = "{";
        for (size_t i = 0; i < fields_.size(); ++i) out += (i ? "," : "") + std::string("\"") + escape(fields_[i].first) + "\":" + fields_[i].second;
        return out + "}";
    }
};
std::string array(const std::vector<std::string>& items) {
    std::string out = "[";
    for (size_t i = 0; i < items.size(); ++i) out += (i ? "," : "") + items[i];
    return out + "]";
}
std::string string_array(const std::vector<std::string>& items) {
    std::vector<std::string> quoted;
    for (const auto& item : items) quoted.push_back("\"" + escape(item) + "\"");
    return array(quoted);
}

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

double now_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

std::string sid_string(PSID sid) {
    if (!sid) return {};
    LPWSTR text = nullptr;
    if (!ConvertSidToStringSidW(sid, &text)) return {};
    std::wstring value(text); LocalFree(text);
    return utf8(value);
}

// Token facts of any process the launcher can open (its own children).
struct TokenFacts {
    bool opened = false;
    DWORD open_error = 0;
    bool app_container = false;
    bool less_privileged_app_container = false;
    bool restricted = false;
    std::string app_container_sid;
    DWORD integrity_rid = 0;
    std::vector<std::string> capabilities;
};
std::vector<BYTE> token_bytes(HANDLE token, TOKEN_INFORMATION_CLASS kind) {
    DWORD n = 0;
    GetTokenInformation(token, kind, nullptr, 0, &n);
    if (!n) return {};
    std::vector<BYTE> data(n);
    if (!GetTokenInformation(token, kind, data.data(), n, &n)) return {};
    return data;
}
TokenFacts token_facts(HANDLE process) {
    TokenFacts facts;
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) { facts.open_error = GetLastError(); return facts; }
    facts.opened = true;
    DWORD value = 0, n = 0;
    if (GetTokenInformation(token, TokenIsAppContainer, &value, sizeof(value), &n)) facts.app_container = value != 0;
    value = 0;
    // TokenIsLessPrivilegedAppContainer (46) exists from Windows 10 1703.
    if (GetTokenInformation(token, static_cast<TOKEN_INFORMATION_CLASS>(46), &value, sizeof(value), &n)) facts.less_privileged_app_container = value != 0;
    facts.restricted = IsTokenRestricted(token) != FALSE;
    auto container = token_bytes(token, TokenAppContainerSid);
    if (!container.empty()) facts.app_container_sid = sid_string(reinterpret_cast<TOKEN_APPCONTAINER_INFORMATION*>(container.data())->TokenAppContainer);
    auto label = token_bytes(token, TokenIntegrityLevel);
    if (!label.empty()) {
        PSID sid = reinterpret_cast<TOKEN_MANDATORY_LABEL*>(label.data())->Label.Sid;
        facts.integrity_rid = *GetSidSubAuthority(sid, *GetSidSubAuthorityCount(sid) - 1);
    }
    auto caps = token_bytes(token, TokenCapabilities);
    if (!caps.empty()) {
        auto* groups = reinterpret_cast<TOKEN_GROUPS*>(caps.data());
        for (DWORD i = 0; i < groups->GroupCount; ++i) facts.capabilities.push_back(sid_string(groups->Groups[i].Sid));
    }
    CloseHandle(token);
    return facts;
}
std::string integrity_name(DWORD rid) {
    switch (rid) {
    case SECURITY_MANDATORY_UNTRUSTED_RID: return "untrusted";
    case SECURITY_MANDATORY_LOW_RID: return "low";
    case SECURITY_MANDATORY_MEDIUM_RID: return "medium";
    case SECURITY_MANDATORY_MEDIUM_PLUS_RID: return "medium-plus";
    case SECURITY_MANDATORY_HIGH_RID: return "high";
    case SECURITY_MANDATORY_SYSTEM_RID: return "system";
    default: return std::to_string(rid);
    }
}
std::string token_json(const TokenFacts& facts, const std::map<std::string, std::string>& capability_names) {
    std::vector<std::string> caps;
    for (const auto& sid : facts.capabilities) {
        const auto found = capability_names.find(sid);
        caps.push_back(found == capability_names.end() ? sid : found->second + " (" + sid + ")");
    }
    return Json().boolean("opened", facts.opened).integer("open_error", facts.open_error)
        .boolean("app_container", facts.app_container).boolean("less_privileged_app_container", facts.less_privileged_app_container)
        .boolean("restricted", facts.restricted).str("app_container_sid", facts.app_container_sid)
        .str("integrity", integrity_name(facts.integrity_rid)).raw("capabilities", string_array(caps)).text();
}

// Names for capability SIDs seen in tokens (AppContainer capability SIDs are
// hashes of the name; DeriveCapabilitySidsFromName turns names into SIDs).
std::map<std::string, std::string> capability_name_table() {
    std::map<std::string, std::string> names;
    using Derive = BOOL(WINAPI*)(LPCWSTR, PSID**, DWORD*, PSID**, DWORD*);
    const auto derive = reinterpret_cast<Derive>(GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "DeriveCapabilitySidsFromName"));
    if (!derive) return names;
    const wchar_t* candidates[] = {
        L"internetClient", L"internetClientServer", L"privateNetworkClientServer", L"registryRead", L"lpacCom",
        L"lpacAppExperience", L"lpacWebPlatform", L"lpacCryptoServices", L"lpacIdentityServices", L"lpacMedia",
        L"lpacPnPNotifications", L"lpacPnpNotifications", L"lpacServicesManagement", L"lpacSessionManagement",
        L"lpacPrinting", L"lpacClipboard", L"lpacInstrumentation", L"lpacDeviceAccess", L"lpacEnterprisePolicyChangeNotifications",
        L"lpacPackageManagerOperation", L"lpacPayments", L"lpacAppServices", L"lpacPimServices", L"lpacChromeInstallFiles",
        L"lpacEdgeInstallFiles", L"lpacEdgeWebViewInstallFiles", L"lpacMsEdgeInstallFiles", L"chromeInstallFiles",
        L"edgeInstallFiles", L"mediaFoundationCdmFiles", L"mediaFoundationCdmData", L"lpacChromeAppData", L"lpacEdgeAppData",
        L"codeGeneration", L"documentsLibrary", L"picturesLibrary", L"enterpriseAuthentication", L"sharedUserCertificates",
        L"userAccountInformation", L"webcam", L"microphone", L"location", L"removableStorage", L"objects3D",
        L"musicLibrary", L"videosLibrary", L"appointments", L"contacts",
    };
    for (const auto* name : candidates) {
        PSID* groups = nullptr; PSID* sids = nullptr; DWORD group_count = 0, sid_count = 0;
        if (!derive(name, &groups, &group_count, &sids, &sid_count)) continue;
        for (DWORD i = 0; i < sid_count; ++i) { names[sid_string(sids[i])] = utf8(name); LocalFree(sids[i]); }
        for (DWORD i = 0; i < group_count; ++i) LocalFree(groups[i]);
        LocalFree(groups); LocalFree(sids);
    }
    names["S-1-15-3-1"] = "internetClient";
    names["S-1-15-3-2"] = "internetClientServer";
    names["S-1-15-3-3"] = "privateNetworkClientServer";
    return names;
}

std::wstring command_line_of(HANDLE process) {
    using Query = LONG(NTAPI*)(HANDLE, ULONG, PVOID, ULONG, PULONG);
    static const auto query = reinterpret_cast<Query>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationProcess"));
    if (!query) return L"";
    ULONG n = 0;
    query(process, 60 /* ProcessCommandLineInformation */, nullptr, 0, &n);
    if (!n) return L"";
    std::vector<BYTE> data(n);
    if (query(process, 60, data.data(), n, &n) < 0) return L"";
    struct Unicode { USHORT Length; USHORT MaximumLength; PWSTR Buffer; };
    const auto* text = reinterpret_cast<Unicode*>(data.data());
    return std::wstring(text->Buffer, text->Length / sizeof(wchar_t));
}
std::wstring image_of(HANDLE process) {
    wchar_t path[MAX_PATH * 2]; DWORD n = MAX_PATH * 2;
    return QueryFullProcessImageNameW(process, 0, path, &n) ? std::wstring(path, n) : L"";
}

// ---------------------------------------------------------------- probe mode
struct ProbeOptions {
    std::wstring udf, out, phase = L"write";
    bool network = false;
};

void emit(const Json& json) {
    const auto line = json.text() + "\n";
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fflush(stdout);
}
struct Step {
    std::string name;
    double started = now_ms();
    Json json;
    explicit Step(std::string n) : name(std::move(n)) { json.str("step", name); }
    void finish(bool ok, HRESULT hr = S_OK) { json.boolean("ok", ok).hr("hr", hr).num("ms", now_ms() - started); emit(json); }
};

bool pump_until(const std::function<bool()>& done, DWORD timeout_ms) {
    const double deadline = now_ms() + timeout_ms;
    while (!done()) {
        if (now_ms() > deadline) return false;
        MsgWaitForMultipleObjectsEx(0, nullptr, 50, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
    }
    return true;
}
void pump_for(DWORD ms) { pump_until([] { return false; }, ms); }

LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM w, LPARAM l) { return DefWindowProcW(hwnd, message, w, l); }
HWND make_window(const wchar_t* title, int x, int y) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{}; wc.lpfnWndProc = window_proc; wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"AndroDosWebView2Spike"; wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
        RegisterClassW(&wc); registered = true;
    }
    HWND hwnd = CreateWindowExW(0, L"AndroDosWebView2Spike", title, WS_OVERLAPPEDWINDOW | WS_VISIBLE, x, y, 820, 640, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    if (hwnd) { ShowWindow(hwnd, SW_SHOWNORMAL); UpdateWindow(hwnd); }
    return hwnd;
}

const wchar_t* kAssetOrigin = L"https://appassets.androdos.test/";
const char* kPage =
    "<!doctype html><html><head><meta charset=\"utf-8\"><title>androdos-webview2-spike</title>"
    "<style>html,body{margin:0;height:100%;background:#0080ff}"
    "#r{position:fixed;left:20px;top:20px;width:200px;height:200px;background:#ff0000}</style></head>"
    "<body><div id=\"r\"></div><p style=\"position:fixed;left:20px;top:240px;color:#fff;font:20px sans-serif\">\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d WebView2</p>"
    "<script>window.chrome.webview.postMessage('loaded:'+navigator.userAgent);</script></body></html>";
const char* kData = "{\"asset\":\"data.json\",\"served\":\"by WebResourceRequested\"}";

struct Pixel { int r = -1, g = -1, b = -1; };
struct Capture { HRESULT hr = E_PENDING; UINT width = 0, height = 0; std::vector<BYTE> png; std::vector<BYTE> bgra; };
Pixel pixel_at(const Capture& capture, UINT x, UINT y) {
    Pixel p;
    if (x >= capture.width || y >= capture.height || capture.bgra.empty()) return p;
    const BYTE* at = &capture.bgra[(static_cast<size_t>(y) * capture.width + x) * 4];
    p.b = at[0]; p.g = at[1]; p.r = at[2];
    return p;
}
std::string pixel_json(const Pixel& p) { return Json().integer("r", p.r).integer("g", p.g).integer("b", p.b).text(); }
bool close_to(const Pixel& p, int r, int g, int b) { return std::abs(p.r - r) <= 8 && std::abs(p.g - g) <= 8 && std::abs(p.b - b) <= 8; }

HRESULT decode_png(Capture& capture) {
    Com<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, factory.out_void());
    if (FAILED(hr)) return hr;
    Com<IStream> stream; stream.attach(nullptr);
    IStream* raw = SHCreateMemStream(capture.png.data(), static_cast<UINT>(capture.png.size()));
    if (!raw) return E_OUTOFMEMORY;
    *stream.out() = raw;
    Com<IWICBitmapDecoder> decoder;
    if (FAILED(hr = factory->CreateDecoderFromStream(stream.get(), nullptr, WICDecodeMetadataCacheOnLoad, decoder.out()))) return hr;
    Com<IWICBitmapFrameDecode> frame;
    if (FAILED(hr = decoder->GetFrame(0, frame.out()))) return hr;
    Com<IWICFormatConverter> converter;
    if (FAILED(hr = factory->CreateFormatConverter(converter.out()))) return hr;
    if (FAILED(hr = converter->Initialize(frame.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return hr;
    if (FAILED(hr = converter->GetSize(&capture.width, &capture.height))) return hr;
    capture.bgra.resize(static_cast<size_t>(capture.width) * capture.height * 4);
    return converter->CopyPixels(nullptr, capture.width * 4, static_cast<UINT>(capture.bgra.size()), capture.bgra.data());
}
Capture capture_preview(ICoreWebView2* webview) {
    Capture capture;
    Com<IStream> stream;
    capture.hr = CreateStreamOnHGlobal(nullptr, TRUE, stream.out());
    if (FAILED(capture.hr)) return capture;
    bool done = false; HRESULT completed = E_PENDING;
    auto* handler = callback<ICoreWebView2CapturePreviewCompletedHandler>(IID_ICoreWebView2CapturePreviewCompletedHandler,
        [&](HRESULT error) -> HRESULT { completed = error; done = true; return S_OK; });
    capture.hr = webview->CapturePreview(COREWEBVIEW2_CAPTURE_PREVIEW_IMAGE_FORMAT_PNG, stream.get(), handler);
    handler->Release();
    if (FAILED(capture.hr)) return capture;
    if (!pump_until([&] { return done; }, 30000)) { capture.hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT); return capture; }
    capture.hr = completed;
    if (FAILED(completed)) return capture;
    STATSTG stat{}; stream->Stat(&stat, STATFLAG_NONAME);
    capture.png.resize(static_cast<size_t>(stat.cbSize.QuadPart));
    LARGE_INTEGER zero{}; stream->Seek(zero, STREAM_SEEK_SET, nullptr);
    ULONG read = 0; stream->Read(capture.png.data(), static_cast<ULONG>(capture.png.size()), &read);
    capture.png.resize(read);
    capture.hr = decode_png(capture);
    return capture;
}
void save(const std::wstring& path, const std::vector<BYTE>& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    DWORD n = 0; WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr); CloseHandle(file);
}

struct Script { HRESULT hr = E_PENDING; std::string result; bool done = false; };
Script run_script(ICoreWebView2* webview, const std::wstring& code, DWORD timeout = 20000) {
    Script script;
    auto* handler = callback<ICoreWebView2ExecuteScriptCompletedHandler>(IID_ICoreWebView2ExecuteScriptCompletedHandler,
        [&](HRESULT error, LPCWSTR result) -> HRESULT { script.hr = error; if (result) script.result = utf8(result); script.done = true; return S_OK; });
    HRESULT hr = webview->ExecuteScript(code.c_str(), handler);
    handler->Release();
    if (FAILED(hr)) { script.hr = hr; return script; }
    if (!pump_until([&] { return script.done; }, timeout)) script.hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    return script;
}

struct Navigation { bool done = false; BOOL success = FALSE; int status = -1; };
struct View {
    Com<ICoreWebView2Controller> controller;
    Com<ICoreWebView2> webview;
    Navigation navigation;
    std::vector<std::string> messages;
    std::vector<std::string> intercepted;
};
HRESULT hook(View& view, ICoreWebView2Environment* environment) {
    EventRegistrationToken token{};
    auto* navigated = callback<ICoreWebView2NavigationCompletedEventHandler>(IID_ICoreWebView2NavigationCompletedEventHandler,
        [&view](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
            args->get_IsSuccess(&view.navigation.success);
            COREWEBVIEW2_WEB_ERROR_STATUS status{}; args->get_WebErrorStatus(&status);
            view.navigation.status = static_cast<int>(status); view.navigation.done = true; return S_OK;
        });
    HRESULT hr = view.webview->add_NavigationCompleted(navigated, &token); navigated->Release();
    if (FAILED(hr)) return hr;
    auto* message = callback<ICoreWebView2WebMessageReceivedEventHandler>(IID_ICoreWebView2WebMessageReceivedEventHandler,
        [&view](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
            LPWSTR text = nullptr;
            if (SUCCEEDED(args->TryGetWebMessageAsString(&text)) && text) { view.messages.push_back(utf8(text)); CoTaskMemFree(text); }
            return S_OK;
        });
    hr = view.webview->add_WebMessageReceived(message, &token); message->Release();
    if (FAILED(hr)) return hr;
    // The host serves its own origin, as WebViewAssetLoader /
    // shouldInterceptRequest do on Android (file:///android_asset, content://).
    hr = view.webview->AddWebResourceRequestedFilter((std::wstring(kAssetOrigin) + L"*").c_str(), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
    if (FAILED(hr)) return hr;
    Com<ICoreWebView2Environment> env; env.attach(environment);
    auto* requested = callback<ICoreWebView2WebResourceRequestedEventHandler>(IID_ICoreWebView2WebResourceRequestedEventHandler,
        [&view, env](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
            Com<ICoreWebView2WebResourceRequest> request;
            if (FAILED(args->get_Request(request.out()))) return S_OK;
            LPWSTR uri = nullptr; request->get_Uri(&uri);
            const std::wstring url = uri ? uri : L""; if (uri) CoTaskMemFree(uri);
            view.intercepted.push_back(utf8(url));
            const bool data = url.find(L"/data.json") != std::wstring::npos;
            const std::string body = data ? kData : kPage;
            IStream* stream = SHCreateMemStream(reinterpret_cast<const BYTE*>(body.data()), static_cast<UINT>(body.size()));
            Com<ICoreWebView2WebResourceResponse> response;
            const HRESULT made = env->CreateWebResourceResponse(stream, 200, L"OK",
                data ? L"Content-Type: application/json" : L"Content-Type: text/html; charset=utf-8", response.out());
            if (stream) stream->Release();
            if (SUCCEEDED(made)) args->put_Response(response.get());
            return S_OK;
        });
    hr = view.webview->add_WebResourceRequested(requested, &token); requested->Release();
    return hr;
}
bool navigate(View& view, const std::wstring& url, DWORD timeout, HRESULT& hr, bool to_string = false) {
    view.navigation = {};
    hr = to_string ? view.webview->NavigateToString(url.c_str()) : view.webview->Navigate(url.c_str());
    if (FAILED(hr)) return false;
    if (!pump_until([&] { return view.navigation.done; }, timeout)) { hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT); return false; }
    return view.navigation.success != FALSE;
}

HRESULT make_view(ICoreWebView2Environment* environment, HWND hwnd, RECT bounds, View& view) {
    bool done = false; HRESULT completed = E_PENDING;
    auto* handler = callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler,
        [&](HRESULT error, ICoreWebView2Controller* controller) -> HRESULT { completed = error; if (controller) view.controller.attach(controller); done = true; return S_OK; });
    HRESULT hr = environment->CreateCoreWebView2Controller(hwnd, handler);
    handler->Release();
    if (FAILED(hr)) return hr;
    if (!pump_until([&] { return done; }, 60000)) return HRESULT_FROM_WIN32(ERROR_TIMEOUT);
    if (FAILED(completed)) return completed;
    if (!view.controller) return E_POINTER;
    view.controller->put_Bounds(bounds);
    view.controller->put_IsVisible(TRUE);
    if (FAILED(hr = view.controller->get_CoreWebView2(view.webview.out()))) return hr;
    return hook(view, environment);
}

int probe_main(const ProbeOptions& options) {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        Step step("self");
        const auto facts = token_facts(GetCurrentProcess());
        step.json.raw("token", token_json(facts, capability_name_table())).integer("pid", GetCurrentProcessId())
            .wstr("phase", options.phase).boolean("network_test", options.network);
        step.finish(SUCCEEDED(hr), hr);
    }
    {
        Step step("runtime_version");
        LPWSTR version = nullptr;
        hr = GetAvailableCoreWebView2BrowserVersionString(nullptr, &version);
        if (version) { step.json.wstr("version", version); CoTaskMemFree(version); }
        step.finish(SUCCEEDED(hr) && hr != S_FALSE, hr);
        if (FAILED(hr)) return 2;
    }
    HWND hwnd = make_window(L"AndroDos WebView2 spike", 40, 40);
    Com<ICoreWebView2Environment> environment;
    std::atomic<bool> browser_exited{false};
    int exit_kind = -1; UINT32 exited_pid = 0;
    {
        Step step("create_environment");
        bool done = false; HRESULT completed = E_PENDING;
        auto* handler = callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler,
            [&](HRESULT error, ICoreWebView2Environment* created) -> HRESULT { completed = error; if (created) environment.attach(created); done = true; return S_OK; });
        hr = CreateCoreWebView2EnvironmentWithOptions(nullptr, options.udf.c_str(), nullptr, handler);
        handler->Release();
        step.json.hr("call_hr", hr);
        if (SUCCEEDED(hr) && !pump_until([&] { return done; }, 90000)) completed = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
        if (SUCCEEDED(hr)) hr = completed;
        if (environment) {
            LPWSTR version = nullptr;
            if (SUCCEEDED(environment->get_BrowserVersionString(&version)) && version) { step.json.wstr("browser_version", version); CoTaskMemFree(version); }
            Com<ICoreWebView2Environment5> env5;
            if (SUCCEEDED(environment->QueryInterface(IID_ICoreWebView2Environment5, env5.out_void()))) {
                EventRegistrationToken token{};
                auto* exited = callback<ICoreWebView2BrowserProcessExitedEventHandler>(IID_ICoreWebView2BrowserProcessExitedEventHandler,
                    [&](ICoreWebView2Environment*, ICoreWebView2BrowserProcessExitedEventArgs* args) -> HRESULT {
                        COREWEBVIEW2_BROWSER_PROCESS_EXIT_KIND kind{}; args->get_BrowserProcessExitKind(&kind);
                        exit_kind = static_cast<int>(kind); args->get_BrowserProcessId(&exited_pid); browser_exited = true; return S_OK;
                    });
                env5->add_BrowserProcessExited(exited, &token); exited->Release();
            }
        }
        step.finish(SUCCEEDED(hr) && environment, hr);
        if (FAILED(hr) || !environment) return 3;
    }
    RECT client{}; GetClientRect(hwnd, &client);
    View first;
    {
        Step step("create_controller");
        hr = make_view(environment.get(), hwnd, client, first);
        UINT32 pid = 0; if (first.webview) first.webview->get_BrowserProcessId(&pid);
        step.json.integer("browser_pid", pid);
        step.finish(SUCCEEDED(hr), hr);
        if (FAILED(hr)) return 4;
    }
    {
        Step step("settings");
        Com<ICoreWebView2Settings> settings;
        hr = first.webview->get_Settings(settings.out());
        if (SUCCEEDED(hr)) {
            settings->put_IsScriptEnabled(TRUE); settings->put_IsWebMessageEnabled(TRUE);
            settings->put_AreDefaultContextMenusEnabled(FALSE); settings->put_AreDevToolsEnabled(FALSE);
            BOOL script = FALSE; settings->get_IsScriptEnabled(&script); step.json.boolean("script_enabled", script != FALSE);
        }
        step.finish(SUCCEEDED(hr), hr);
    }
    {
        Step step("navigate_intercepted_origin");
        const bool ok = navigate(first, std::wstring(kAssetOrigin) + L"index.html", 60000, hr);
        pump_until([&] { return !first.messages.empty(); }, 10000);
        step.json.boolean("navigation_success", ok).integer("web_error_status", first.navigation.status)
            .raw("intercepted", string_array(first.intercepted)).raw("messages", string_array(first.messages));
        const bool loaded = !first.messages.empty() && first.messages[0].rfind("loaded:", 0) == 0;
        step.json.boolean("page_posted_message", loaded);
        step.finish(ok && loaded && !first.intercepted.empty(), hr);
    }
    {
        Step step("evaluate_javascript");
        const auto product = run_script(first.webview.get(), L"6*7");
        const auto title = run_script(first.webview.get(), L"document.title");
        step.json.hr("product_hr", product.hr).str("product", product.result).hr("title_hr", title.hr).str("title", title.result);
        step.finish(SUCCEEDED(product.hr) && product.result == "42" && title.result == "\"androdos-webview2-spike\"", product.hr);
    }
    {
        Step step("fetch_intercepted_subresource");
        const size_t before = first.messages.size();
        const auto started = run_script(first.webview.get(),
            L"fetch('/data.json').then(r=>r.text()).then(t=>chrome.webview.postMessage('fetched:'+t)).catch(e=>chrome.webview.postMessage('fetch-error:'+e));'started'");
        pump_until([&] { return first.messages.size() > before; }, 15000);
        const std::string reply = first.messages.size() > before ? first.messages.back() : "";
        step.json.str("reply", reply).raw("intercepted", string_array(first.intercepted));
        step.finish(SUCCEEDED(started.hr) && reply == std::string("fetched:") + kData, started.hr);
    }
    {
        Step step("render_capture");
        pump_for(500);
        auto capture = capture_preview(first.webview.get());
        const auto red = pixel_at(capture, 100, 100), blue = pixel_at(capture, capture.width > 40 ? capture.width - 40 : 0, capture.height > 40 ? capture.height - 40 : 0);
        step.json.integer("width", capture.width).integer("height", capture.height).integer("png_bytes", static_cast<long long>(capture.png.size()))
            .raw("pixel_red_square", pixel_json(red)).raw("pixel_background", pixel_json(blue));
        if (!capture.png.empty()) save(options.out + L"\\capture-" + options.phase + L".png", capture.png);
        step.finish(SUCCEEDED(capture.hr) && close_to(red, 255, 0, 0) && close_to(blue, 0, 128, 255), capture.hr);
    }
    {
        Step step("cookie_manager");
        Com<ICoreWebView2_2> webview2;
        hr = first.webview->QueryInterface(IID_ICoreWebView2_2, webview2.out_void());
        Com<ICoreWebView2CookieManager> cookies;
        if (SUCCEEDED(hr)) hr = webview2->get_CookieManager(cookies.out());
        if (SUCCEEDED(hr) && options.phase == L"write") {
            Com<ICoreWebView2Cookie> cookie;
            hr = cookies->CreateCookie(L"androdos_host", L"persist-1", L"appassets.androdos.test", L"/", cookie.out());
            if (SUCCEEDED(hr)) { cookie->put_Expires(static_cast<double>(std::time(nullptr)) + 86400.0); cookie->put_IsSecure(TRUE); hr = cookies->AddOrUpdateCookie(cookie.get()); }
            step.json.hr("add_hr", hr);
        }
        std::vector<std::string> names; bool done = false; HRESULT listed = E_PENDING;
        if (SUCCEEDED(hr)) {
            auto* handler = callback<ICoreWebView2GetCookiesCompletedHandler>(IID_ICoreWebView2GetCookiesCompletedHandler,
                [&](HRESULT error, ICoreWebView2CookieList* list) -> HRESULT {
                    listed = error; UINT count = 0;
                    if (list && SUCCEEDED(list->get_Count(&count)))
                        for (UINT i = 0; i < count; ++i) {
                            Com<ICoreWebView2Cookie> item; LPWSTR name = nullptr, value = nullptr;
                            if (SUCCEEDED(list->GetValueAtIndex(i, item.out())) && SUCCEEDED(item->get_Name(&name)) && SUCCEEDED(item->get_Value(&value)))
                                names.push_back(utf8(name) + "=" + utf8(value));
                            if (name) CoTaskMemFree(name);
                            if (value) CoTaskMemFree(value);
                        }
                    done = true; return S_OK;
                });
            hr = cookies->GetCookies(kAssetOrigin, handler); handler->Release();
            if (SUCCEEDED(hr) && !pump_until([&] { return done; }, 15000)) hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            if (SUCCEEDED(hr)) hr = listed;
        }
        step.json.raw("cookies", string_array(names));
        bool has = false; for (const auto& n : names) has |= n == "androdos_host=persist-1";
        step.finish(SUCCEEDED(hr) && (options.phase != L"write" || has), hr);
    }
    {
        // Persistence per app: the write phase stores; the read phase (a new
        // process with the same profile and user data folder) must find them.
        Step step(options.phase == L"write" ? "storage_write" : "storage_read");
        Script script;
        if (options.phase == L"write")
            script = run_script(first.webview.get(), L"localStorage.setItem('androdos','persist-1');document.cookie='androdos_js=persist-1; Max-Age=86400; Path=/; Secure';'stored'");
        else
            script = run_script(first.webview.get(), L"JSON.stringify({ls:localStorage.getItem('androdos'),cookie:document.cookie})");
        step.json.str("result", script.result);
        const bool ok = options.phase == L"write" ? script.result == "\"stored\""
            : script.result.find("persist-1") != std::string::npos && script.result.find("androdos_js=persist-1") != std::string::npos
              && script.result.find("androdos_host=persist-1") != std::string::npos;
        step.finish(SUCCEEDED(script.hr) && ok, script.hr);
    }
    View second;
    {
        Step step("second_webview");
        RECT lower = client; lower.top = client.bottom / 2;
        hr = make_view(environment.get(), hwnd, lower, second);
        bool ok = false; std::string text; UINT32 pid1 = 0, pid2 = 0;
        if (SUCCEEDED(hr)) {
            ok = navigate(second, L"<html><body style='background:#00ff00'>second-webview</body></html>", 30000, hr, true);
            text = run_script(second.webview.get(), L"document.body.textContent").result;
            first.webview->get_BrowserProcessId(&pid1); second.webview->get_BrowserProcessId(&pid2);
        }
        step.json.str("text", text).integer("browser_pid_first", pid1).integer("browser_pid_second", pid2);
        step.finish(SUCCEEDED(hr) && ok && text == "\"second-webview\"", hr);
    }
    {
        // Drawing into a surface the host composes (DirectComposition visual),
        // the route a provider would take to place web content in the app's
        // own window composition instead of a child HWND.
        Step step("composition_controller");
        HWND composed = make_window(L"AndroDos WebView2 spike (composition)", 80, 80);
        Com<ICoreWebView2Environment3> env3;
        hr = environment->QueryInterface(IID_ICoreWebView2Environment3, env3.out_void());
        Com<IDCompositionDesktopDevice> device; Com<IDCompositionTarget> target; Com<IDCompositionVisual2> visual;
        if (SUCCEEDED(hr)) hr = DCompositionCreateDevice2(nullptr, __uuidof(IDCompositionDesktopDevice), device.out_void());
        if (SUCCEEDED(hr)) hr = device->CreateTargetForHwnd(composed, TRUE, target.out());
        if (SUCCEEDED(hr)) hr = device->CreateVisual(visual.out());
        if (SUCCEEDED(hr)) hr = target->SetRoot(visual.get());
        if (SUCCEEDED(hr)) hr = device->Commit();
        step.json.hr("dcomp_hr", hr);
        Com<ICoreWebView2CompositionController> composition;
        if (SUCCEEDED(hr)) {
            bool done = false; HRESULT completed = E_PENDING;
            auto* handler = callback<ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler>(IID_ICoreWebView2CreateCoreWebView2CompositionControllerCompletedHandler,
                [&](HRESULT error, ICoreWebView2CompositionController* created) -> HRESULT { completed = error; if (created) composition.attach(created); done = true; return S_OK; });
            hr = env3->CreateCoreWebView2CompositionController(composed, handler); handler->Release();
            if (SUCCEEDED(hr) && !pump_until([&] { return done; }, 60000)) hr = HRESULT_FROM_WIN32(ERROR_TIMEOUT);
            if (SUCCEEDED(hr)) hr = completed;
        }
        step.json.hr("create_hr", hr);
        View view; bool ok = false; Pixel green;
        if (SUCCEEDED(hr) && composition) {
            hr = composition->put_RootVisualTarget(visual.get());
            if (SUCCEEDED(hr)) hr = composition->QueryInterface(IID_ICoreWebView2Controller, view.controller.out_void());
            if (SUCCEEDED(hr)) {
                RECT bounds{}; GetClientRect(composed, &bounds);
                view.controller->put_Bounds(bounds); view.controller->put_IsVisible(TRUE);
                hr = view.controller->get_CoreWebView2(view.webview.out());
            }
            if (SUCCEEDED(hr)) hr = hook(view, environment.get());
            if (SUCCEEDED(hr)) {
                device->Commit();
                ok = navigate(view, L"<html><body style='margin:0;background:#00c000'>composed</body></html>", 30000, hr, true);
                pump_for(500);
                auto capture = capture_preview(view.webview.get());
                green = pixel_at(capture, capture.width / 2, capture.height / 2);
                if (!capture.png.empty()) save(options.out + L"\\capture-composition-" + options.phase + L".png", capture.png);
                ok = ok && SUCCEEDED(capture.hr) && close_to(green, 0, 192, 0);
                if (FAILED(capture.hr)) hr = capture.hr;
            }
            if (view.controller) view.controller->Close();
        }
        step.json.raw("pixel_center", pixel_json(green));
        step.finish(SUCCEEDED(hr) && ok, hr);
    }
    if (options.network) {
        // Network from the web engine: on Android the INTERNET permission
        // decides; here the AppContainer's internetClient capability should.
        Step step("network_https");
        const bool ok = navigate(first, L"https://example.com/", 45000, hr);
        const auto title = ok ? run_script(first.webview.get(), L"document.title").result : std::string();
        step.json.boolean("navigation_success", ok).integer("web_error_status", first.navigation.status).str("title", title);
        step.finish(ok && title == "\"Example Domain\"", hr);
    }
    {
        Step step("snapshot");
        UINT32 pid = 0; first.webview->get_BrowserProcessId(&pid);
        step.json.integer("browser_pid", pid);
        step.finish(true);
        Json marker; marker.str("event", "snapshot").integer("browser_pid", pid); emit(marker);
        pump_for(4000);  // the launcher inspects the process tree meanwhile
    }
    {
        Step step("shutdown");
        if (second.controller) second.controller->Close();
        if (first.controller) first.controller->Close();
        second = View(); first = View();
        // Keep the environment (and its BrowserProcessExited handler) until
        // the runtime reports that its processes are gone and the user data
        // folder is released: this is when cookies and storage are on disk.
        const double closing = now_ms();
        const bool exited = pump_until([&] { return browser_exited.load(); }, 20000);
        step.json.boolean("browser_exited", exited).integer("exit_kind", exit_kind).integer("browser_pid", exited_pid)
            .num("exit_ms", now_ms() - closing);
        environment.reset();
        step.finish(exited);
    }
    DestroyWindow(hwnd);
    CoUninitialize();
    return 0;
}

// --------------------------------------------------------------- launch mode
void require(bool condition, const char* what) {
    if (!condition) { std::fprintf(stderr, "%s failed: %lu\n", what, GetLastError()); std::exit(10); }
}
std::wstring user_sid() {
    HANDLE token = nullptr; OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token);
    auto data = token_bytes(token, TokenUser); CloseHandle(token);
    return widen(sid_string(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid));
}
// The engine's file ACL (engine/src/sandbox.cpp set_acl): protected DACL,
// SYSTEM and the user full control, the app SID read/execute or full control,
// and for writable folders a low mandatory label (no-write-up).
DWORD set_acl(const std::wstring& path, const std::wstring& user, const std::wstring& app, bool writable) {
    const std::wstring inheritance = L"OICI";
    std::wstring sddl = L"D:P(A;" + inheritance + L";FA;;;SY)(A;" + inheritance + L";FA;;;" + user + L")";
    if (!app.empty()) sddl += L"(A;" + inheritance + L";" + (writable ? L"FA" : L"0x1200a9") + L";;;" + app + L")";
    if (writable) sddl += L"S:(ML;" + inheritance + L";NW;;;LW)";
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) return GetLastError();
    PACL dacl = nullptr, sacl = nullptr; BOOL present = FALSE, defaulted = FALSE;
    GetSecurityDescriptorDacl(descriptor, &present, &dacl, &defaulted);
    GetSecurityDescriptorSacl(descriptor, &present, &sacl, &defaulted);
    const DWORD result = SetNamedSecurityInfoW(const_cast<LPWSTR>(path.c_str()), SE_FILE_OBJECT,
        DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION | (writable ? LABEL_SECURITY_INFORMATION : 0),
        nullptr, nullptr, dacl, writable ? sacl : nullptr);
    LocalFree(descriptor);
    return result;
}

struct LaunchOptions {
    std::wstring profile, caps = L"none", job = L"none", env = L"engine", udf, out, phase = L"write", result, bin;
    bool app_container = true, network = false, delete_profile = false, acl_udf = true;
    DWORD timeout = 300;
};

std::vector<wchar_t> environment_block(const std::wstring& mode, const std::wstring& temporary) {
    std::vector<std::wstring> entries;
    if (mode == L"full") {
        wchar_t* block = GetEnvironmentStringsW();
        for (const wchar_t* at = block; *at; at += wcslen(at) + 1) {
            std::wstring entry(at);
            if (entry.rfind(L"TEMP=", 0) == 0 || entry.rfind(L"TMP=", 0) == 0) continue;
            entries.push_back(entry);
        }
        FreeEnvironmentStringsW(block);
    } else {
        // The variables the engine passes to an app worker.
        for (const auto* name : {L"SystemRoot", L"windir", L"SystemDrive", L"USERPROFILE", L"LOCALAPPDATA", L"APPDATA"}) {
            const DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
            if (!n) continue;
            std::wstring value(n, L'\0'); GetEnvironmentVariableW(name, value.data(), n); value.resize(n - 1);
            entries.push_back(std::wstring(name) + L"=" + value);
        }
    }
    entries.push_back(L"TEMP=" + temporary); entries.push_back(L"TMP=" + temporary);
    std::vector<wchar_t> block;
    for (const auto& entry : entries) { block.insert(block.end(), entry.begin(), entry.end()); block.push_back(L'\0'); }
    block.push_back(L'\0');
    return block;
}

std::vector<std::string> inspect(DWORD root, const std::wstring& sid, const std::wstring& udf, HANDLE job, const std::map<std::string, std::string>& names) {
    std::vector<std::string> rows;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return rows;
    std::map<DWORD, DWORD> parent; std::map<DWORD, std::wstring> image;
    PROCESSENTRY32W entry{}; entry.dwSize = sizeof(entry);
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        parent[entry.th32ProcessID] = entry.th32ParentProcessID; image[entry.th32ProcessID] = entry.szExeFile;
    }
    CloseHandle(snapshot);
    const auto descends = [&](DWORD pid) {
        for (int depth = 0; depth < 16 && pid; ++depth) { if (pid == root) return true; const auto at = parent.find(pid); if (at == parent.end() || at->second == pid) return false; pid = at->second; }
        return false;
    };
    const std::string sid_text = utf8(sid);
    for (const auto& [pid, name] : image) {
        if (_wcsicmp(name.c_str(), L"msedgewebview2.exe") != 0 && pid != root) continue;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) continue;
        const auto facts = token_facts(process);
        const auto command = command_line_of(process);
        const bool own = descends(pid) || (!sid_text.empty() && facts.app_container_sid == sid_text)
            || (!udf.empty() && command.find(udf) != std::wstring::npos);
        if (!own) { CloseHandle(process); continue; }
        BOOL in_job = FALSE; if (job) IsProcessInJob(process, job, &in_job);
        std::string type = "browser";
        const auto at = command.find(L"--type=");
        if (pid == root) type = "probe";
        else if (at != std::wstring::npos) type = utf8(command.substr(at + 7, command.find(L' ', at) - at - 7));
        rows.push_back(Json().integer("pid", pid).integer("parent", parent[pid]).str("type", type).wstr("image", image_of(process))
            .boolean("descends_from_probe", descends(pid)).boolean("in_probe_job", in_job != FALSE)
            .raw("token", token_json(facts, names)).wstr("command_line", command).text());
        CloseHandle(process);
    }
    return rows;
}

int launch_main(const LaunchOptions& options) {
    const auto names = capability_name_table();
    Json report;
    report.wstr("profile", options.app_container ? options.profile : L"").boolean("app_container", options.app_container)
        .wstr("capabilities", options.caps).wstr("job", options.job).wstr("environment", options.env).wstr("phase", options.phase)
        .boolean("network_test", options.network).boolean("udf_acl_for_this_profile", options.acl_udf);
    PSID sid = nullptr; std::wstring sid_text;
    if (options.app_container) {
        HRESULT hr = CreateAppContainerProfile(options.profile.c_str(), options.profile.c_str(), L"AndroDos WebView2 spike", nullptr, 0, &sid);
        const bool existed = hr == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS);
        if (existed) hr = DeriveAppContainerSidFromAppContainerName(options.profile.c_str(), &sid);
        report.hr("profile_hr", hr).boolean("profile_existed", existed);
        if (FAILED(hr)) { std::fprintf(stderr, "profile failed %s\n", hex(hr).c_str()); return 11; }
        sid_text = widen(sid_string(sid));
        report.wstr("app_container_sid", sid_text);
    }
    const auto user = user_sid();
    CreateDirectoryW(options.udf.c_str(), nullptr); CreateDirectoryW(options.out.c_str(), nullptr);
    const std::wstring temporary = options.out + L"\\tmp"; CreateDirectoryW(temporary.c_str(), nullptr);
    if (options.app_container) {
        report.integer("acl_bin", set_acl(options.bin, user, sid_text, false));
        report.integer("acl_out", set_acl(options.out, user, sid_text, true));
        report.integer("acl_udf", options.acl_udf ? static_cast<long long>(set_acl(options.udf, user, sid_text, true)) : -1LL);
    }

    SECURITY_ATTRIBUTES inheritable{sizeof(inheritable), nullptr, TRUE};
    HANDLE read = nullptr, write = nullptr;
    require(CreatePipe(&read, &write, &inheritable, 1 << 16) != FALSE, "CreatePipe");
    SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
    HANDLE input = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &inheritable, OPEN_EXISTING, 0, nullptr);

    HANDLE job = nullptr;
    if (options.job != L"none") {
        job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        // The engine's app job (engine/src/sandbox.cpp run_child) is
        // KILL_ON_JOB_CLOSE | ACTIVE_PROCESS(1) | PROCESS_MEMORY(2 GiB) |
        // DIE_ON_UNHANDLED_EXCEPTION. "multi" keeps every flag but allows
        // 64 processes.
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_ACTIVE_PROCESS |
            JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
        limits.BasicLimitInformation.ActiveProcessLimit = options.job == L"engine" ? 1 : 64;
        limits.ProcessMemoryLimit = static_cast<SIZE_T>(2048) * 1024 * 1024;
        require(SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) != FALSE, "SetInformationJobObject");
        report.integer("job_active_process_limit", limits.BasicLimitInformation.ActiveProcessLimit);
    }

    SIZE_T size = 0;
    const DWORD count = options.app_container ? 2 : 1;
    InitializeProcThreadAttributeList(nullptr, count, 0, &size);
    std::vector<BYTE> storage(size);
    auto* attributes = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(storage.data());
    require(InitializeProcThreadAttributeList(attributes, count, 0, &size) != FALSE, "InitializeProcThreadAttributeList");
    HANDLE inherited[] = {write, input};
    require(UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited, sizeof(inherited), nullptr, nullptr) != FALSE, "handle list");
    SECURITY_CAPABILITIES capabilities{};
    BYTE internet[SECURITY_MAX_SID_SIZE]{}; SID_AND_ATTRIBUTES internet_capability{};
    if (options.app_container) {
        capabilities.AppContainerSid = sid;
        if (options.caps == L"internet") {
            DWORD n = sizeof(internet);
            require(CreateWellKnownSid(WinCapabilityInternetClientSid, nullptr, internet, &n) != FALSE, "internetClient SID");
            internet_capability = {internet, SE_GROUP_ENABLED};
            capabilities.Capabilities = &internet_capability; capabilities.CapabilityCount = 1;
        }
        require(UpdateProcThreadAttribute(attributes, 0, PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES, &capabilities, sizeof(capabilities), nullptr, nullptr) != FALSE, "capabilities");
    }
    wchar_t self[MAX_PATH * 2]; GetModuleFileNameW(nullptr, self, MAX_PATH * 2);
    std::wstring command = L"\"" + std::wstring(self) + L"\" probe --udf \"" + options.udf + L"\" --out \"" + options.out + L"\" --phase " + options.phase +
        (options.network ? L" --network" : L"");
    auto env = environment_block(options.env, temporary);
    STARTUPINFOEXW startup{}; startup.StartupInfo.cb = sizeof(startup);
    startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startup.StartupInfo.hStdInput = input; startup.StartupInfo.hStdOutput = write; startup.StartupInfo.hStdError = write;
    startup.lpAttributeList = attributes;
    PROCESS_INFORMATION info{};
    const double started = now_ms();
    const BOOL created = CreateProcessW(self, command.data(), nullptr, nullptr, TRUE,
        EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT, env.data(), options.out.c_str(), &startup.StartupInfo, &info);
    report.boolean("process_created", created != FALSE).integer("create_error", created ? 0 : GetLastError());
    CloseHandle(write);
    if (!created) { CloseHandle(read); DeleteProcThreadAttributeList(attributes); goto finish; }
    {
        if (job) report.boolean("assigned_to_job", AssignProcessToJobObject(job, info.hProcess) != FALSE);
        report.raw("probe_token", token_json(token_facts(info.hProcess), names));
        std::vector<std::string> events, raw_lines, snapshot;
        std::mutex lock;
        std::atomic<bool> stop{false};
        std::thread reader([&] {
            // Polled, so that a WebView2 process that still holds the pipe
            // cannot keep the launcher waiting.
            std::string pending; char chunk[4096];
            for (;;) {
                DWORD available = 0, n = 0;
                if (!PeekNamedPipe(read, nullptr, 0, nullptr, &available, nullptr)) break;
                if (!available) { if (stop) break; Sleep(20); continue; }
                if (!ReadFile(read, chunk, sizeof(chunk), &n, nullptr) || !n) break;
                pending.append(chunk, n);
                size_t at;
                while ((at = pending.find('\n')) != std::string::npos) {
                    std::string line = pending.substr(0, at); pending.erase(0, at + 1);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.empty()) continue;
                    std::lock_guard<std::mutex> guard(lock);
                    if (line.find("\"event\":\"snapshot\"") != std::string::npos)
                        snapshot = inspect(info.dwProcessId, sid_text, options.udf, job, names);
                    else if (line.front() == '{') events.push_back(line);
                    else raw_lines.push_back(line);
                }
            }
            if (!pending.empty()) { std::lock_guard<std::mutex> guard(lock); raw_lines.push_back(pending); }
        });
        ResumeThread(info.hThread);
        const DWORD wait = WaitForSingleObject(info.hProcess, options.timeout * 1000);
        const bool timed_out = wait != WAIT_OBJECT_0;
        std::vector<std::string> at_timeout;
        if (timed_out) {
            at_timeout = inspect(info.dwProcessId, sid_text, options.udf, job, names);
            TerminateProcess(info.hProcess, 99); WaitForSingleObject(info.hProcess, 5000);
        }
        DWORD exit_code = 0; GetExitCodeProcess(info.hProcess, &exit_code);
        report.boolean("timed_out", timed_out).integer("exit_code", exit_code).num("wall_ms", now_ms() - started);
        if (job) {
            JOBOBJECT_BASIC_ACCOUNTING_INFORMATION accounting{};
            if (QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &accounting, sizeof(accounting), nullptr))
                report.integer("job_total_processes", accounting.TotalProcesses).integer("job_active_processes_at_exit", accounting.ActiveProcesses)
                    .integer("job_terminated_processes", accounting.TotalTerminatedProcesses);
        }
        // Give the browser's children a moment, then list what is left.
        Sleep(3000);
        const auto left = inspect(0, sid_text, options.udf, nullptr, names);
        stop = true;
        reader.join();
        CloseHandle(read);
        std::lock_guard<std::mutex> guard(lock);
        report.raw("events", array(events)).raw("other_output", string_array(raw_lines)).raw("processes_at_snapshot", array(snapshot))
            .raw("processes_at_timeout", array(at_timeout)).raw("processes_left_after_exit", array(left));
        CloseHandle(info.hThread); CloseHandle(info.hProcess);
        DeleteProcThreadAttributeList(attributes);
    }
finish:
    if (job) CloseHandle(job);
    if (input) CloseHandle(input);
    if (options.app_container && options.delete_profile) report.hr("delete_profile_hr", DeleteAppContainerProfile(options.profile.c_str()));
    if (sid) FreeSid(sid);
    const auto text = report.text();
    HANDLE file = CreateFileW(options.result.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) { std::fprintf(stderr, "cannot write result\n"); return 12; }
    DWORD n = 0; WriteFile(file, text.data(), static_cast<DWORD>(text.size()), &n, nullptr); CloseHandle(file);
    std::printf("%s\n", text.c_str());
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc >= 2 && std::wstring(argv[1]) == L"probe") {
        ProbeOptions options;
        for (int i = 2; i < argc; ++i) {
            const std::wstring a = argv[i];
            if (a == L"--udf" && i + 1 < argc) options.udf = argv[++i];
            else if (a == L"--out" && i + 1 < argc) options.out = argv[++i];
            else if (a == L"--phase" && i + 1 < argc) options.phase = argv[++i];
            else if (a == L"--network") options.network = true;
        }
        return probe_main(options);
    }
    if (argc >= 2 && std::wstring(argv[1]) == L"delete-profile" && argc >= 3) {
        const HRESULT hr = DeleteAppContainerProfile(argv[2]);
        std::printf("{\"delete_profile_hr\":\"%s\"}\n", hex(hr).c_str());
        return SUCCEEDED(hr) ? 0 : 1;
    }
    if (argc >= 2 && std::wstring(argv[1]) == L"launch") {
        LaunchOptions options;
        for (int i = 2; i < argc; ++i) {
            const std::wstring a = argv[i];
            const auto next = [&]() -> std::wstring { return i + 1 < argc ? argv[++i] : L""; };
            if (a == L"--profile") options.profile = next();
            else if (a == L"--no-appcontainer") options.app_container = false;
            else if (a == L"--caps") options.caps = next();
            else if (a == L"--job") options.job = next();
            else if (a == L"--env") options.env = next();
            else if (a == L"--udf") options.udf = next();
            else if (a == L"--out") options.out = next();
            else if (a == L"--bin") options.bin = next();
            else if (a == L"--phase") options.phase = next();
            else if (a == L"--result") options.result = next();
            else if (a == L"--network") options.network = true;
            else if (a == L"--delete-profile") options.delete_profile = true;
            else if (a == L"--no-udf-acl") options.acl_udf = false;
            else if (a == L"--timeout") options.timeout = static_cast<DWORD>(std::wcstoul(next().c_str(), nullptr, 10));
        }
        if (options.udf.empty() || options.out.empty() || options.result.empty() || options.bin.empty() || (options.app_container && options.profile.empty())) {
            std::fprintf(stderr, "launch: --udf, --out, --bin, --result and --profile are required\n");
            return 2;
        }
        return launch_main(options);
    }
    std::fprintf(stderr, "usage: webview2_spike launch|probe|delete-profile ...\n");
    return 2;
}
