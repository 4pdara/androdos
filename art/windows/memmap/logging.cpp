// Native diagnostic provider for the pinned Android logging declarations.
// This is port code, not the upstream libbase logging implementation.
#include "android-base/logging.h"
#include "base/logging.h"
#include <windows.h>
#ifdef ERROR
#undef ERROR
#endif
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <cstring>
namespace {
std::atomic<bool> console_logging{false};
void emit(const std::string& message) {
    if (console_logging.load()) std::cerr << message << std::endl;
    else OutputDebugStringA((message + "\n").c_str());
}
}
extern "C" void AndroDosMemMapEnableStderr() { console_logging = true; }
namespace android::base {
class LogMessageData {
public:
    const char* file;
    unsigned line;
    LogSeverity severity;
    int error;
    std::ostringstream text;
    LogMessageData(const char* f, unsigned l, LogSeverity s, int e) : file(f), line(l), severity(s), error(e) {}
};
static std::atomic<LogSeverity> minimum{INFO};
LogMessage::LogMessage(const char* file, unsigned line, LogSeverity severity, const char*, int error)
    : data_(new LogMessageData(file, line, severity, error)) {}
LogMessage::LogMessage(const char* file, unsigned line, LogId, LogSeverity severity, const char* tag, int error)
    : LogMessage(file, line, severity, tag, error) {}
LogMessage::~LogMessage() {
    std::ostringstream message;
    message << data_->file << ":" << data_->line << ": " << data_->text.str();
    if (data_->error != -1) message << ": " << std::strerror(data_->error);
    emit(message.str());
    if (data_->severity == FATAL) std::abort();
}
std::ostream& LogMessage::stream() { return data_->text; }
void LogMessage::LogLine(const char* file, unsigned line, LogSeverity severity, const char*, const char* message) {
    std::ostringstream text;
    text << file << ":" << line << ": " << message;
    emit(text.str());
    if (severity == FATAL) std::abort();
}
LogSeverity GetMinimumLogSeverity() { return minimum.load(); }
LogSeverity SetMinimumLogSeverity(LogSeverity level) { return minimum.exchange(level); }
bool ShouldLog(LogSeverity severity, const char*) { return severity == FATAL || severity >= minimum.load(); }
ScopedLogSeverity::ScopedLogSeverity(LogSeverity level) : old_(SetMinimumLogSeverity(level)) {}
ScopedLogSeverity::~ScopedLogSeverity() { SetMinimumLogSeverity(old_); }
}
namespace art {
LogVerbosity gLogVerbosity{};
bool PrintFileToLog(const std::string& path, android::base::LogSeverity severity) {
    if (path != "/proc/self/maps") { errno = ENOTSUP; return false; }
    // Report actual Windows mappings for the Linux-only diagnostic path.
    MEMORY_BASIC_INFORMATION info{};
    uintptr_t cursor = 0;
    unsigned emitted = 0;
    while (emitted < 64 && VirtualQuery(reinterpret_cast<void*>(cursor), &info, sizeof(info)) == sizeof(info)) {
        const uintptr_t begin = reinterpret_cast<uintptr_t>(info.BaseAddress);
        if (info.RegionSize > UINTPTR_MAX - begin || begin + info.RegionSize <= cursor) break;
        if (info.State == MEM_COMMIT) {
            android::base::LogMessage(__FILE__, __LINE__, severity, nullptr, -1).stream()
                << "Windows mapping " << info.BaseAddress << " bytes=" << info.RegionSize << " protection=" << info.Protect;
            ++emitted;
        }
        cursor = begin + info.RegionSize;
    }
    return true;
}
}
