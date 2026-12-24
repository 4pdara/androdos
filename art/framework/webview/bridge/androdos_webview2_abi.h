// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
//
// The C boundary between the WebView provider's JNI side and its WebView2
// side (art/framework/WEBVIEW-HOST.md, milestone 2).
//
// JNI on Windows ART uses the System V convention, so every Java native of the
// provider is registered by the engine (art/windows/java/framework_webview.cpp,
// MAKE_JNI_* macros, clang/MinGW). The provider's library named by its
// meta-data (AndroDosWebView2.dll) is built with MSVC against Microsoft's
// WebView2 SDK and its static loader (art/framework/webview2-sdk.lock.json);
// the two meet only through this plain C interface (Win64 convention, UTF-16
// strings, no C++ types, no exceptions across it).
//
// Threading: command() is called only on the engine's window thread (an STA
// with a message loop, the thread that owns the activity windows); the bridge
// raises every event on that thread. Strings and buffers are valid for the
// duration of the call only.
#pragma once
#include <stdint.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ADW_ABI_VERSION 1
#define ADW_BRIDGE_ENTRY "AndroDosWebView2Bridge"

typedef struct AdwMessage {
    int32_t view;        // provider view id; 0 for process-wide messages
    int32_t kind;        // ADW_OP_* (commands) or ADW_EVENT_* (events)
    int64_t id;          // request, script or cookie operation id
    const wchar_t* s1;   // may be null
    const wchar_t* s2;
    const wchar_t* s3;
    const int32_t* ints;
    int32_t int_count;
    const uint8_t* bytes;
    uint32_t byte_count;
    void* window;        // HWND (create, bounds)
} AdwMessage;

typedef void (*AdwEventSink)(void* context, const AdwMessage* event);

typedef struct AdwBridge {
    uint32_t abi_version;
    // Window thread only. Returns 0 when accepted (results arrive as events).
    int32_t (*command)(const AdwMessage* command);
} AdwBridge;

typedef const AdwBridge* (*AdwBridgeEntry)(uint32_t abi_version, AdwEventSink sink, void* context);

// Commands (engine -> bridge).
enum {
    // s1 runtime folder, s2 user data folder, s3 package name (X-Requested-With)
    ADW_OP_INIT = 1,
    // window parent HWND; ints x, y, width, height, clip left, top, right, bottom, visible;
    // then, when windows of the app (dialogs, popups) are over the view: 1 if one takes the
    // touches outside it, and left, top, right, bottom of each
    ADW_OP_CREATE = 2,
    ADW_OP_BOUNDS = 3,
    // s1 url; s2 extra request headers ("Name: value\r\n"...); s3 method; bytes body;
    // ints[0] 1: the navigation the app approved (shouldOverrideUrlLoading returned false)
    ADW_OP_NAVIGATE = 4,
    ADW_OP_NAVIGATE_STRING = 5,   // s1 html
    ADW_OP_SCRIPT = 6,            // id, s1 script -> ADW_EVENT_SCRIPT_RESULT
    ADW_OP_DOCUMENT_SCRIPT = 7,   // id, s1 script added to every new document (s1 null: remove id)
    // ints javascript, default context menus, zoom control; s1 user agent
    ADW_OP_SETTINGS = 8,
    ADW_OP_HISTORY = 9,           // ints[0] 1 back, 2 forward, 3 reload, 4 stop
    // id request; ints[0] status; s1 reason; s2 headers ("Name: value\r\n"...); bytes body.
    // ints[0] == 0: no response, the request continues (s2: headers to add)
    ADW_OP_RESPOND = 10,
    // ints[0] intercept every request (the app's client overrides shouldInterceptRequest),
    // ints[1] ask before renderer navigations (it overrides shouldOverrideUrlLoading)
    ADW_OP_CLIENT = 11,
    // id; ints[0] 1 set (s1 url, s2 Set-Cookie value), 2 get (s1 url), 3 remove all,
    // 4 remove session, 5 has cookies, 6 remove expired
    ADW_OP_COOKIE = 12,
    ADW_OP_INPUT = 13,            // s1 DevTools protocol method, s2 JSON parameters
    ADW_OP_CLOSE = 14,
    ADW_OP_SHUTDOWN = 15,         // ints[0] timeout ms -> ADW_EVENT_SHUTDOWN
    ADW_OP_BACKGROUND = 16,       // ints[0] ARGB, opaque
    ADW_OP_TEST_SPAWN = 17,       // tests only: start a non-WebView2 child -> ADW_EVENT_TEST
    ADW_OP_FOCUS = 18,            // ints[0] 1 give the page keyboard focus
    ADW_OP_DIALOG = 19,           // id; ints[0] 1 OK, 0 cancel; s1 the text of a prompt
    ADW_OP_CERTIFICATE = 20,      // id; ints[0] 1 go on all the same, 0 no. id 0: forget every such answer
};

// Events (bridge -> engine).
enum {
    ADW_EVENT_READY = 1,          // ints[0] HRESULT; s1 browser version
    ADW_EVENT_CREATED = 2,        // ints[0] HRESULT
    ADW_EVENT_NAVIGATION_ASK = 3, // id navigation; s1 url; ints redirect, user gesture (cancelled; the app decides)
    ADW_EVENT_NAVIGATION_STARTING = 4, // id; s1 url; ints redirect, user gesture
    ADW_EVENT_PAGE_STARTED = 5,   // s1 url
    ADW_EVENT_PAGE_FINISHED = 6,  // s1 url; ints success, web error status, http status
    ADW_EVENT_TITLE = 7,          // s1 title
    ADW_EVENT_HISTORY = 8,        // ints can go back, can go forward
    ADW_EVENT_REQUEST = 9,        // id; s1 url; s2 method; s3 headers; bytes body; ints context, main frame
    ADW_EVENT_SCRIPT_RESULT = 10, // id; ints[0] HRESULT; s1 JSON result
    ADW_EVENT_CONSOLE = 11,       // s1 DevTools Runtime.consoleAPICalled/exceptionThrown JSON; s2 method
    ADW_EVENT_PROCESS_FAILED = 12,// ints kind, reason
    ADW_EVENT_COOKIE = 13,        // id; ints[0] ok; s1 result (Cookie header or count)
    ADW_EVENT_SHUTDOWN = 14,      // ints browser exited, milliseconds
    ADW_EVENT_TEST = 15,          // s1 report
    ADW_EVENT_SOURCE = 16,        // s1 url (SourceChanged)
    ADW_EVENT_LOADING = 17,       // ints[0] progress 0..100 (estimated from navigation events)
    ADW_EVENT_DOWNLOAD = 18,      // s1 url; s2 "mime\ncontent disposition"; ints[0] length (the download is cancelled)
    // id; s1 url; s2 message; s3 a prompt's default text; ints[0] 1 alert, 2 confirm, 3 prompt,
    // 4 beforeunload. The page waits for ADW_OP_DIALOG
    ADW_EVENT_DIALOG = 19,
    // The user went back or forward over the page. ints[0]: 1 Back, 2 Forward (keys, the mouse's side
    // buttons); a swipe on the touchpad: 3 fingers to the right, 4 fingers to the left
    ADW_EVENT_NAVIGATE = 20,
    // The page scrolled, or has another size. ints: x, y, width and height of the whole page, in the view's pixels
    ADW_EVENT_SCROLL = 21,
    // A site's certificate is not good. id; s1 url; s2 the certificate (PEM); ints[0] web error status.
    // The request waits for ADW_OP_CERTIFICATE
    ADW_EVENT_CERTIFICATE = 22,
};

#ifdef __cplusplus
}
#endif
