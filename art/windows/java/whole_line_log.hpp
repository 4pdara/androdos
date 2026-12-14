#pragma once
// liblog's stderr lines, written whole. A module that links the original
// liblog (the ART runtime in AndroDosArtVm.dll, the framework JNI and media
// code in AndroDosFrameworkResources.dll) prints the runtime's and the
// framework's log lines through liblog's host logger (filestream_logger:
// fprintf to stderr, or libbase's StderrLogger: fputs), and MinGW's C stdio
// writes an unbuffered stream in pieces: the line's text, then its newline.
// A line another thread wrote in between (System.err.println of a marker the
// tests read, such as ANDRODOS_FIRST_FRAME) then started inside the log line
// and was not read as a line of its own (org.fossify.clock in run
// 49340140146: "... ThreadCpuNanoTime() unimplemented ANDRODOS_FIRST_FRAME
// uptime_ms=..."). The bionic runtime's and the loader's own lines were made
// whole the same way (bionic_runtime.cpp, write_line).
//
// This logger formats a line exactly as liblog's filestream_logger does
// ("MM-DD HH:MM:SS.mmm  PID   TID P TAG     : FILE:LINE MESSAGE") and writes
// it with one WriteFile. It is installed with liblog's public
// __android_log_set_logger, after the VM is created (ART's InitLogging sets
// libbase's logger, which replaces liblog's, while the runtime starts).
#include <windows.h>
#include <process.h>
#include <android/log.h>
#include <cinttypes>
#include <cstdio>
#include <string>

namespace androdos_log {

inline void WholeLineLogger(const struct __android_log_message* message) {
    if (message == nullptr) return;
    // liblog's "%m-%d %H:%M:%S.mmm" of the local time.
    SYSTEMTIME local {};
    GetLocalTime(&local);
    char timestamp[32];
    std::snprintf(timestamp, sizeof(timestamp), "%02u-%02u %02u:%02u:%02u.%03u", static_cast<unsigned>(local.wMonth),
                  static_cast<unsigned>(local.wDay), static_cast<unsigned>(local.wHour), static_cast<unsigned>(local.wMinute),
                  static_cast<unsigned>(local.wSecond), static_cast<unsigned>(local.wMilliseconds));
    // liblog's characters for android_LogPriority (filestream_logger).
    static const char kLogCharacters[] = "XXVDIWEF";
    int32_t priority = message->priority;
    if (priority > ANDROID_LOG_SILENT) priority = ANDROID_LOG_FATAL;
    if (priority < 0) priority = 0;
    const char priority_char = kLogCharacters[priority];
    const int pid = _getpid();
    const uint64_t tid = GetCurrentThreadId();
    const char* tag = message->tag ? message->tag : " nullptr";
    const char* text = message->message ? message->message : "";
    std::string line;
    for (int attempt = 0; attempt < 2; ++attempt) {
        const size_t capacity = line.size();
        const int length = message->file != nullptr
                ? std::snprintf(line.empty() ? nullptr : &line[0], capacity, "%s %5d %5" PRIu64 " %c %-8s: %s:%u %s\n",
                                timestamp, pid, tid, priority_char, tag, message->file, message->line, text)
                : std::snprintf(line.empty() ? nullptr : &line[0], capacity, "%s %5d %5" PRIu64 " %c %-8s: %s\n",
                                timestamp, pid, tid, priority_char, tag, text);
        if (length < 0) return;
        if (static_cast<size_t>(length) < capacity) {
            line.resize(static_cast<size_t>(length));
            break;
        }
        line.assign(static_cast<size_t>(length) + 1, '\0');
    }
    std::fflush(stderr);
    DWORD written = 0;
    const HANDLE error = GetStdHandle(STD_ERROR_HANDLE);
    if (error == nullptr || error == INVALID_HANDLE_VALUE ||
        !WriteFile(error, line.data(), static_cast<DWORD>(line.size()), &written, nullptr)) {
        std::fputs(line.c_str(), stderr);
    }
}

// Installs WholeLineLogger as this module's liblog logger.
inline void InstallWholeLineLogger() { __android_log_set_logger(WholeLineLogger); }

}  // namespace androdos_log
