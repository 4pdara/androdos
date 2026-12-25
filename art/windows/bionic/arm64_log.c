/* liblog.so for ARM app libraries, arm64-v8a and armeabi-v7a (docs/ARM-TRANSLATION.md): guest code,
 * built with their bionic. The formatting functions are variadic, so they run here with bionic's own
 * vsnprintf; one finished line goes to the engine's __android_log_write (the loader resolves
 * androdos_host_NAME to the engine's NAME). The interface is the NDK's <android/log.h>. */
#include <stdarg.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <android/set_abort_message.h>

#define EXPORT __attribute__((visibility("default")))
enum { kDefault = 1, kInfo = 4, kFatal = 7, kLine = 1024 };  /* LOG_BUF_SIZE of liblog */

extern int androdos_host___android_log_write(int priority, const char* tag, const char* text) __attribute__((weak));

struct log_message {  /* struct __android_log_message */
    size_t struct_size;
    int32_t buffer_id;
    int32_t priority;
    const char* tag;
    const char* file;
    uint32_t line;
    const char* message;
};
typedef void (*logger_function)(const struct log_message*);
typedef void (*aborter_function)(const char*);

static _Atomic(logger_function) g_logger;
static _Atomic(aborter_function) g_aborter;
static _Atomic(int32_t) g_minimum = kDefault;
static char g_default_tag[64] = "";

static int emit(int32_t buffer, int priority, const char* tag, const char* text) {
    logger_function logger = atomic_load(&g_logger);
    if (!text) text = "";
    if (logger) {
        struct log_message m = {sizeof(m), buffer, priority, tag, NULL, 0, text};
        logger(&m);
        return 1;
    }
    return androdos_host___android_log_write(priority, tag ? tag : g_default_tag, text);
}
EXPORT int __android_log_buf_write(int buffer, int priority, const char* tag, const char* text) { return emit(buffer, priority, tag, text); }
EXPORT int __android_log_write(int priority, const char* tag, const char* text) { return emit(0, priority, tag, text); }
EXPORT int __android_log_vprint(int priority, const char* tag, const char* format, va_list args) {
    char line[kLine];
    vsnprintf(line, sizeof(line), format, args);
    return emit(0, priority, tag, line);
}
EXPORT int __android_log_print(int priority, const char* tag, const char* format, ...) {
    va_list args;
    va_start(args, format);
    const int result = __android_log_vprint(priority, tag, format, args);
    va_end(args);
    return result;
}
EXPORT int __android_log_buf_print(int buffer, int priority, const char* tag, const char* format, ...) {
    char line[kLine];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    return emit(buffer, priority, tag, line);
}
EXPORT void __android_log_default_aborter(const char* message) {
    if (message) android_set_abort_message(message);
    abort();
}
EXPORT void __android_log_call_aborter(const char* message) {
    aborter_function aborter = atomic_load(&g_aborter);
    (aborter ? aborter : __android_log_default_aborter)(message);
}
EXPORT void __android_log_assert(const char* condition, const char* tag, const char* format, ...) {
    char line[kLine];
    if (format) {
        va_list args;
        va_start(args, format);
        vsnprintf(line, sizeof(line), format, args);
        va_end(args);
    } else if (condition) {
        snprintf(line, sizeof(line), "Assertion failed: %s", condition);
    } else {
        strcpy(line, "Unspecified assertion failed");
    }
    emit(0, kFatal, tag, line);
    __android_log_call_aborter(line);
    abort();
}
EXPORT int __android_log_is_loggable(int priority, const char* tag, int default_priority) {
    (void)tag;
    const int minimum = atomic_load(&g_minimum);
    return priority >= (minimum > kDefault ? minimum : default_priority);
}
EXPORT int __android_log_is_loggable_len(int priority, const char* tag, size_t length, int default_priority) {
    (void)length;
    return __android_log_is_loggable(priority, tag, default_priority);
}
EXPORT int32_t __android_log_set_minimum_priority(int32_t priority) { return atomic_exchange(&g_minimum, priority); }
EXPORT int32_t __android_log_get_minimum_priority(void) { return atomic_load(&g_minimum); }
EXPORT void __android_log_set_default_tag(const char* tag) { snprintf(g_default_tag, sizeof(g_default_tag), "%s", tag ? tag : ""); }
EXPORT void __android_log_set_logger(logger_function logger) { atomic_store(&g_logger, logger); }
EXPORT void __android_log_set_aborter(aborter_function aborter) { atomic_store(&g_aborter, aborter); }
EXPORT void __android_log_write_log_message(struct log_message* m) {
    logger_function logger = atomic_load(&g_logger);
    if (logger) logger(m);
    else androdos_host___android_log_write(m->priority, m->tag ? m->tag : g_default_tag, m->message ? m->message : "");
}
EXPORT void __android_log_logd_logger(const struct log_message* m) {
    androdos_host___android_log_write(m->priority, m->tag ? m->tag : g_default_tag, m->message ? m->message : "");
}
EXPORT void __android_log_stderr_logger(const struct log_message* m) {
    fprintf(stderr, "%s: %s\n", m->tag ? m->tag : "", m->message ? m->message : "");
}
