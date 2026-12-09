// SPDX-License-Identifier: Apache-2.0
// What native code learns about the machine it runs on, over the C library:
// environ, getenv, the working directory, realpath and readlink (including
// /proc/self/fd), uname and gethostname, /proc/self/cmdline and environ, and
// names that would leave the guest file system on a careless engine (8.3
// short names, host directories, ".."). Lines are "key<TAB>value", as
// HostEnvProbe.java writes them; the product run checks only the values.
#include <jni.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <unistd.h>

extern char** environ;

struct text {
    char* data;
    size_t size, capacity;
};

static void append(struct text* t, const char* bytes, size_t length) {
    if (t->size + length + 1 > t->capacity) {
        size_t capacity = t->capacity ? t->capacity : 4096;
        while (t->size + length + 1 > capacity) capacity *= 2;
        char* data = realloc(t->data, capacity);
        if (!data) return;
        t->data = data;
        t->capacity = capacity;
    }
    memcpy(t->data + t->size, bytes, length);
    t->size += length;
    t->data[t->size] = 0;
}

// Control characters, '%' and bytes above ASCII as %XX (HostEnvProbe.value
// escapes the first two; the product run decodes both): the result is
// always valid for NewStringUTF, whatever a file holds.
static void value(struct text* t, const char* bytes, size_t length) {
    for (size_t i = 0; i < length; i++) {
        unsigned char c = (unsigned char) bytes[i];
        if (c < 0x20 || c == '%' || c >= 0x80) {
            char escaped[4];
            snprintf(escaped, sizeof escaped, "%%%02X", c);
            append(t, escaped, 3);
        } else {
            append(t, (const char*) &bytes[i], 1);
        }
    }
}

static void line(struct text* t, const char* key, const char* text) {
    append(t, key, strlen(key));
    append(t, "\t", 1);
    if (text) value(t, text, strlen(text));
    else append(t, "null", 4);
    append(t, "\n", 1);
}

static void keyed(struct text* t, const char* prefix, const char* name, const char* text) {
    char key[512];
    snprintf(key, sizeof key, "%s%s", prefix, name);
    line(t, key, text);
}

static void failed(struct text* t, const char* prefix, const char* name, int error) {
    char text[64];
    snprintf(text, sizeof text, "errno=%d", error);
    keyed(t, prefix, name, text);
}

static void read_file(struct text* t, const char* key, const char* path) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        failed(t, key, "", errno);
        return;
    }
    char buffer[8192];
    size_t total = 0;
    ssize_t n;
    while (total < sizeof buffer && (n = read(fd, buffer + total, sizeof buffer - total)) > 0) total += (size_t) n;
    close(fd);
    append(t, key, strlen(key));
    append(t, "\t", 1);
    value(t, buffer, total);
    append(t, "\n", 1);
}

static const char* const names[] = {
    "USERPROFILE", "LOCALAPPDATA", "APPDATA", "TEMP", "TMP", "HOMEPATH", "HOMEDRIVE", "HOMESHARE",
    "USERNAME", "USERDOMAIN", "USERDNSDOMAIN", "COMPUTERNAME", "LOGONSERVER", "SystemRoot", "windir",
    "SystemDrive", "ProgramFiles", "ProgramFiles(x86)", "ProgramData", "PUBLIC", "OneDrive", "Path",
    "PATHEXT", "ComSpec", "ALLUSERSPROFILE", "ICU_DATA", "ANDRODOS_APP_ID", "ANDRODOS_CHECK_JNI",
    "ANDRODOS_BIONIC_LIBC", "ANDRODOS_JIT_CODE_DUMP", "ANDRODOS_FRAMEWORK_RESOURCES", "HOME", "USER",
    "TMPDIR", "PATH", "ANDROID_ROOT", "ANDROID_DATA", "ANDROID_ART_ROOT", "ANDROID_I18N_ROOT",
    "ANDROID_TZDATA_ROOT", "ANDROID_STORAGE", "EXTERNAL_STORAGE", "BOOTCLASSPATH",
};

static const char* const probes[] = {
    ".", "..", "../../..", "../../../..", "/", "/data", "/system", "/data/..", "/data/../..",
    "/PROGRA~1", "/PROGRA~2", "PROGRA~1", "/Windows", "/WINDOWS/system32", "/Users", "/ProgramData/Microsoft",
    "/ProgramData", "../../../../Windows", "../../../../PROGRA~1", "/data/../../PROGRA~1",
    "/data/user/0/COMAND~1.RES", "/proc/self/cwd", "/proc/self/root", "/sdcard", "/storage/emulated/0",
};

JNIEXPORT jstring JNICALL Java_com_androdos_resourcefixture_HostEnvProbe_nativeDump(JNIEnv* env, jclass type, jstring directory) {
    (void) type;
    const char* files = (*env)->GetStringUTFChars(env, directory, NULL);
    if (!files) return NULL;
    struct text t = {0};
    // The environment as the C library holds it.
    int count = 0;
    for (char** e = environ; e && *e; e++, count++) {
        const char* equals = strchr(*e, '=');
        if (!equals) {
            line(&t, "native.environ-malformed", *e);
            continue;
        }
        char key[512];
        snprintf(key, sizeof key, "native.environ.%.*s", (int) (equals - *e), *e);
        line(&t, key, equals + 1);
    }
    char number[32];
    snprintf(number, sizeof number, "%d", count);
    line(&t, "native.environ-count", number);
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) keyed(&t, "native.getenv.", names[i], getenv(names[i]));
    char cwd[PATH_MAX];
    if (getcwd(cwd, sizeof cwd)) line(&t, "native.getcwd", cwd);
    else failed(&t, "native.getcwd", "", errno);
    // realpath (open O_PATH + readlink of /proc/self/fd in bionic) and access.
    for (size_t i = 0; i < sizeof probes / sizeof probes[0]; i++) {
        char resolved[PATH_MAX];
        if (realpath(probes[i], resolved)) keyed(&t, "native.realpath:", probes[i], resolved);
        else failed(&t, "native.realpath:", probes[i], errno);
        char key[512];
        snprintf(key, sizeof key, "native.access:%s", probes[i]);
        if (access(probes[i], F_OK) == 0) line(&t, key, "0");
        else failed(&t, key, "", errno);
    }
    {
        char resolved[PATH_MAX];
        if (realpath(files, resolved)) line(&t, "native.realpath.files", resolved);
        else failed(&t, "native.realpath.files", "", errno);
    }
    // readlink of an open file's /proc/self/fd entry.
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s/hostenv-fd.txt", files);
    int fd = open(path, O_CREAT | O_RDWR | O_TRUNC | O_CLOEXEC, 0600);
    if (fd >= 0) {
        char link[64], target[PATH_MAX];
        snprintf(link, sizeof link, "/proc/self/fd/%d", fd);
        ssize_t n = readlink(link, target, sizeof target - 1);
        if (n >= 0) {
            target[n] = 0;
            line(&t, "native.readlink.fd", target);
        } else {
            failed(&t, "native.readlink.fd", "", errno);
        }
        char resolved[PATH_MAX];
        if (realpath(path, resolved)) line(&t, "native.realpath.fdfile", resolved);
        else failed(&t, "native.realpath.fdfile", "", errno);
        close(fd);
        unlink(path);
    } else {
        failed(&t, "native.readlink.fd", "-open", errno);
    }
    for (size_t i = 0; i < 3; i++) {
        static const char* const links[] = {"/proc/self/exe", "/proc/self/cwd", "/proc/self/root"};
        char target[PATH_MAX];
        ssize_t n = readlink(links[i], target, sizeof target - 1);
        if (n >= 0) {
            target[n] = 0;
            keyed(&t, "native.readlink:", links[i], target);
        } else {
            failed(&t, "native.readlink:", links[i], errno);
        }
    }
    read_file(&t, "native.proc.cmdline", "/proc/self/cmdline");
    read_file(&t, "native.proc.environ", "/proc/self/environ");
    struct utsname u;
    if (uname(&u) == 0) {
        line(&t, "native.uname.sysname", u.sysname);
        line(&t, "native.uname.nodename", u.nodename);
        line(&t, "native.uname.release", u.release);
        line(&t, "native.uname.machine", u.machine);
    } else {
        failed(&t, "native.uname", "", errno);
    }
    char host[256];
    if (gethostname(host, sizeof host) == 0) line(&t, "native.gethostname", host);
    else failed(&t, "native.gethostname", "", errno);
    (*env)->ReleaseStringUTFChars(env, directory, files);
    jstring result = (*env)->NewStringUTF(env, t.data ? t.data : "");
    free(t.data);
    return result;
}
