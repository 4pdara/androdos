#include "native_activity.hpp"
#include "native_activity_abi.h"
#include "image.hpp"
#include "sandbox.hpp"
#include <windows.h>
#include <array>
#include <vector>
#include <fstream>
#include <algorithm>
#include <cstring>

namespace androdos {
extern "C" uint64_t invoke_native(void*, uint64_t, uint64_t, uint64_t);
namespace {
constexpr int width = 256, height = 192;
struct Context {
    Image& image;
    HWND hwnd = nullptr;
    std::array<void*, 16> callbacks{};
    ADNativeActivity activity{};
    std::array<uint64_t, 2> window_token{UINT64_C(0x41444e57494e444f), 0};
    std::vector<uint32_t> rgba = std::vector<uint32_t>(width * height, 0xff000000u);
    std::vector<uint32_t> bgra = std::vector<uint32_t>(width * height, 0xff000000u);
    NativeActivityStats stats;
    bool locked = false, finished = false;
    uint64_t paints = 0;
    explicit Context(Image& value) : image(value) {}
    uint64_t token() const { return reinterpret_cast<uint64_t>(window_token.data()); }
};
thread_local Context* current = nullptr;
int64_t native_error(int64_t code) noexcept {
    if (current) ++current->stats.api_errors;
    return code;
}
bool accessible(uint64_t address, size_t bytes, bool write) noexcept {
    if (address == 0 || bytes == 0 || address + bytes < address) return false;
    const auto end = address + bytes;
    while (address < end) {
        MEMORY_BASIC_INFORMATION memory{};
        if (!VirtualQuery(reinterpret_cast<void*>(address), &memory, sizeof(memory)) ||
            memory.State != MEM_COMMIT || (memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
        const DWORD p = memory.Protect & 0xffu;
        const bool readable = p == PAGE_READONLY || p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
            p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
        const bool writable = p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
            p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
        if (!readable || (write && !writable)) return false;
        const auto next = reinterpret_cast<uint64_t>(memory.BaseAddress) + memory.RegionSize;
        if (next <= address) return false;
        address = std::min(next, end);
    }
    return true;
}
bool valid_window(uint64_t window) noexcept { return current && window == current->token(); }
bool bounded_string(uint64_t address, size_t limit, size_t& length) noexcept {
    length = 0;
    if (address + limit < address) return false;
    for (; length < limit; ++length) {
        if (!accessible(address + length, 1, false)) return false;
        if (*reinterpret_cast<const char*>(address + length) == 0) return true;
    }
    return false;
}
LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    auto* ctx = reinterpret_cast<Context*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        const auto* create = reinterpret_cast<CREATESTRUCTW*>(lparam);
        ctx = static_cast<Context*>(create->lpCreateParams);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ctx));
    }
    if (message == WM_PAINT && ctx) {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        BITMAPINFO bitmap{};
        bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmap.bmiHeader.biWidth = width; bitmap.bmiHeader.biHeight = -height;
        bitmap.bmiHeader.biPlanes = 1; bitmap.bmiHeader.biBitCount = 32;
        bitmap.bmiHeader.biCompression = BI_RGB;
        const auto drawn = StretchDIBits(dc, 0, 0, width, height, 0, 0, width, height,
            ctx->bgra.data(), &bitmap, DIB_RGB_COLORS, SRCCOPY);
        if (ctx->stats.frames != 0 && drawn != 0 && drawn != static_cast<int>(GDI_ERROR)) ++ctx->paints;
        EndPaint(window, &paint);
        return 0;
    }
    if (message == WM_CLOSE && ctx) { ctx->finished = true; return 0; }
    return DefWindowProcW(window, message, wparam, lparam);
}
void callback(Context& ctx, size_t slot, uint64_t second = 0) {
    auto* entry = ctx.callbacks.at(slot);
    if (!entry) return;
    if (!ctx.image.executable(reinterpret_cast<uint64_t>(entry))) throw ElfError("NativeActivity callback is not guest executable code");
    (void)invoke_native(entry, reinterpret_cast<uint64_t>(&ctx.activity), second, 0);
    ++ctx.stats.callbacks;
}
void capture(Context& ctx, const std::filesystem::path& path) {
    const auto dc = GetDC(ctx.hwnd);
    if (!dc) throw ElfError("Cannot read NativeActivity window surface");
    const auto memory = CreateCompatibleDC(dc);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width; info.bmiHeader.biHeight = -height;
    info.bmiHeader.biPlanes = 1; info.bmiHeader.biBitCount = 32; info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    const auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!memory || !bitmap || !bits) {
        if (bitmap) DeleteObject(bitmap); if (memory) DeleteDC(memory); ReleaseDC(ctx.hwnd, dc);
        throw ElfError("Cannot allocate NativeActivity surface readback");
    }
    const auto previous = SelectObject(memory, bitmap);
    const auto copied = BitBlt(memory, 0, 0, width, height, dc, 0, 0, SRCCOPY);
    std::vector<uint8_t> bytes(width * height * 4);
    if (copied) std::memcpy(bytes.data(), bits, bytes.size());
    SelectObject(memory, previous); DeleteObject(bitmap); DeleteDC(memory); ReleaseDC(ctx.hwnd, dc);
    if (!copied) throw ElfError("NativeActivity client surface readback failed");
    uint64_t hash = UINT64_C(1469598103934665603);
    for (const auto byte : bytes) { hash ^= byte; hash *= UINT64_C(1099511628211); }
    ctx.stats.checksum = hash;
    BITMAPFILEHEADER header{}; static_assert(sizeof(header) == 14);
    header.bfType = 0x4d42; header.bfOffBits = 54; header.bfSize = 54 + static_cast<DWORD>(bytes.size());
    info.bmiHeader.biHeight = height; info.bmiHeader.biSizeImage = static_cast<DWORD>(bytes.size());
    std::ofstream output(path, std::ios::binary);
    output.write(reinterpret_cast<const char*>(&header), sizeof(header));
    output.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof(info.bmiHeader));
    for (int y = height - 1; y >= 0; --y)
        output.write(reinterpret_cast<const char*>(bytes.data() + static_cast<size_t>(y) * width * 4), width * 4);
    if (!output) throw ElfError("Cannot save NativeActivity frame");
}
}
extern "C" int64_t host_native_width(uint64_t window, uint64_t, uint64_t) noexcept { return valid_window(window) ? width : native_error(-22); }
extern "C" int64_t host_native_height(uint64_t window, uint64_t, uint64_t) noexcept { return valid_window(window) ? height : native_error(-22); }
extern "C" int64_t host_native_format(uint64_t window, uint64_t, uint64_t) noexcept { return valid_window(window) ? 1 : native_error(-22); }
extern "C" int64_t host_native_lock(uint64_t window, uint64_t buffer, uint64_t dirty) noexcept {
    if (!valid_window(window) || current->locked || dirty != 0 || !accessible(buffer, sizeof(ADNativeWindowBuffer), true)) return native_error(-22);
    ADNativeWindowBuffer value{};
    value.width = width; value.height = height; value.stride = width; value.format = 1; value.bits = current->rgba.data();
    std::memcpy(reinterpret_cast<void*>(buffer), &value, sizeof(value));
    current->locked = true;
    return 0;
}
extern "C" int64_t host_native_post(uint64_t window, uint64_t, uint64_t) noexcept {
    if (!valid_window(window) || !current->locked) return native_error(-22);
    current->locked = false;
    for (size_t i = 0; i < current->rgba.size(); ++i) {
        const auto color = current->rgba[i];
        current->bgra[i] = (color & 0xff00ff00u) | ((color & 0xffu) << 16) | ((color >> 16) & 0xffu);
    }
    ++current->stats.frames;
    if (!InvalidateRect(current->hwnd, nullptr, FALSE) || !UpdateWindow(current->hwnd)) return native_error(-5);
    return 0;
}
extern "C" int64_t host_native_log(uint64_t priority, uint64_t tag, uint64_t text) noexcept {
    size_t tag_size = 0, text_size = 0;
    if (!current || priority > 8 || !bounded_string(tag, 128, tag_size) || !bounded_string(text, 1024, text_size)) return native_error(-22);
    if (current->stats.logs >= 1024) return native_error(-28);
    ++current->stats.logs;
    return static_cast<int64_t>(text_size);
}
extern "C" int64_t host_native_finish(uint64_t activity, uint64_t, uint64_t) noexcept {
    if (!current || activity != reinterpret_cast<uint64_t>(&current->activity)) return native_error(-22);
    current->finished = true; return 0;
}
#if !defined(ANDRODOS_ARM64)
extern "C" int64_t guest_native_width(uint64_t, uint64_t, uint64_t);
extern "C" int64_t guest_native_height(uint64_t, uint64_t, uint64_t);
extern "C" int64_t guest_native_format(uint64_t, uint64_t, uint64_t);
extern "C" int64_t guest_native_lock(uint64_t, uint64_t, uint64_t);
extern "C" int64_t guest_native_post(uint64_t, uint64_t, uint64_t);
extern "C" int64_t guest_native_log(uint64_t, uint64_t, uint64_t);
extern "C" int64_t guest_native_finish(uint64_t, uint64_t, uint64_t);
#endif
namespace {
struct NativeExport { const char* name; const char* library; const char* version; uintptr_t address; };
const auto& native_exports() {
#if defined(ANDRODOS_ARM64)
#define NATIVE_ADDRESS(name) reinterpret_cast<uintptr_t>(&host_native_##name)
#else
#define NATIVE_ADDRESS(name) reinterpret_cast<uintptr_t>(&guest_native_##name)
#endif
    static const NativeExport values[] = {
        {"ANativeWindow_getWidth", "libandroid.so", "LIBANDROID", NATIVE_ADDRESS(width)},
        {"ANativeWindow_getHeight", "libandroid.so", "LIBANDROID", NATIVE_ADDRESS(height)},
        {"ANativeWindow_getFormat", "libandroid.so", "LIBANDROID", NATIVE_ADDRESS(format)},
        {"ANativeWindow_lock", "libandroid.so", "LIBANDROID", NATIVE_ADDRESS(lock)},
        {"ANativeWindow_unlockAndPost", "libandroid.so", "LIBANDROID", NATIVE_ADDRESS(post)},
        {"ANativeActivity_finish", "libandroid.so", "LIBANDROID", NATIVE_ADDRESS(finish)},
        {"__android_log_write", "liblog.so", "LIBLOG", NATIVE_ADDRESS(log)}
    };
#undef NATIVE_ADDRESS
    return values;
}
}
bool native_activity_import_name(const std::string& name) {
    for (const auto& value : native_exports()) if (name == value.name) return true;
    return false;
}
uintptr_t native_activity_import(const Symbol& symbol, const std::vector<std::string>& needed) {
    for (const auto& value : native_exports())
        if (symbol.name == value.name && std::find(needed.begin(), needed.end(), value.library) != needed.end() &&
            ((symbol.version.empty() && symbol.version_library.empty()) ||
             (symbol.version_library == value.library && symbol.version == value.version)))
            return value.address;
    return 0;
}
NativeActivityStats run_native_activity(Image& image, const std::filesystem::path& data) {
    Context context(image);
    if (current) throw ElfError("Nested NativeActivity is unsupported");
    current = &context;
    struct Reset { Context& ctx; ~Reset() { if (ctx.hwnd) DestroyWindow(ctx.hwnd); current = nullptr; } } reset{context};
    WNDCLASSW cls{}; cls.lpfnWndProc = window_proc; cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"AndroDos.NativeActivity"; cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) throw ElfError("NativeActivity window class failed");
    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    RECT rect{0, 0, width, height}; AdjustWindowRect(&rect, style, FALSE);
    context.hwnd = CreateWindowExW(0, cls.lpszClassName, L"AndroDos NativeActivity", style,
        100, 100, rect.right - rect.left, rect.bottom - rect.top, nullptr, nullptr, cls.hInstance, &context);
    if (!context.hwnd) throw ElfError("Cannot create the isolated NativeActivity window");
    ShowWindow(context.hwnd, SW_SHOWNORMAL); UpdateWindow(context.hwnd);
    const auto path = narrow(data.wstring());
    context.activity.callbacks = context.callbacks.data();
    context.activity.internalDataPath = path.c_str(); context.activity.externalDataPath = path.c_str();
    context.activity.sdkVersion = 26;
    image.initialize();
    (void)invoke_native(image.entry, reinterpret_cast<uint64_t>(&context.activity), 0, 0);
    ++context.stats.callbacks;
    callback(context, 0); callback(context, 1); callback(context, 7, context.token()); callback(context, 6, 1);
    const auto deadline = GetTickCount64() + 1500;
    while (!context.finished && GetTickCount64() < deadline) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&message); DispatchMessageW(&message); }
        Sleep(10);
    }
    if (context.stats.frames == 0 || context.paints == 0 || context.locked) throw ElfError("APK did not present a complete native frame");
    capture(context, data / L"frame.bmp");
    callback(context, 3); callback(context, 4); callback(context, 10, context.token()); callback(context, 5);
    context.stats.width = width; context.stats.height = height;
    return context.stats;
}
}
