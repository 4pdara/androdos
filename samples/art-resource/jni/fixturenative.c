// SPDX-License-Identifier: Apache-2.0
// A4 fixture: an NDK library loaded by System.loadLibrary. Two pthreads each
// fill an anonymous mmap region with a known pattern, write it to a file in
// the app's files directory, read it back into a second mapping, compare and
// sum it. A third thread sets a pthread key value with a destructor, records
// pthread_self and ends through pthread_exit: the joiner must get its exit
// value, see the destructor run, and find pthread_self equal to the
// pthread_t from pthread_create. The result string is exact, so the product
// run can require it.
#include <jni.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <android/log.h>

#define REGION 65536

struct work {
    char path[512];
    int index;
    int ok;
    unsigned long sum;
};

static void* run(void* argument) {
    struct work* w = (struct work*) argument;
    unsigned char* data = mmap(NULL, REGION, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    unsigned char* back = mmap(NULL, REGION, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (data == MAP_FAILED || back == MAP_FAILED) return NULL;
    for (int j = 0; j < REGION; j++) data[j] = (unsigned char) (j * 31 + w->index * 7);
    int fd = open(w->path, O_CREAT | O_TRUNC | O_WRONLY, 0600);
    if (fd >= 0) {
        ssize_t written = write(fd, data, REGION);
        close(fd);
        fd = open(w->path, O_RDONLY);
        if (fd >= 0 && written == REGION) {
            ssize_t total = 0, n;
            while (total < REGION && (n = read(fd, back + total, REGION - total)) > 0) total += n;
            close(fd);
            if (total == REGION && memcmp(data, back, REGION) == 0) {
                for (int j = 0; j < REGION; j++) w->sum += back[j];
                w->ok = 1;
            }
        }
    }
    munmap(data, REGION);
    munmap(back, REGION);
    return w;
}

static pthread_key_t key;
static volatile int destructed;

static void destroy(void* value) {
    destructed += (int) (intptr_t) value;
}

static void* exiter(void* argument) {
    pthread_setspecific(key, (void*) (intptr_t) 5);
    *(pthread_t*) argument = pthread_self();
    pthread_exit((void*) (intptr_t) 7);
    return NULL;
}

JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void* reserved) {
    (void) vm; (void) reserved;
    return JNI_VERSION_1_6;
}

JNIEXPORT jstring JNICALL
Java_com_androdos_resourcefixture_ResourceActivity_nativeCheck(JNIEnv* env, jclass type, jstring directory) {
    // What the runtime passed (recorded through liblog): the JNIEnv, its
    // first two words (function table, owning thread), the class and string.
    __android_log_print(ANDROID_LOG_INFO, "fixturenative", "entry env=%p table=%p self=%p class=%p directory=%p",
                        (void*) env, ((void**) env)[0], ((void**) env)[1], (void*) type, (void*) directory);
    const char* dir = (*env)->GetStringUTFChars(env, directory, NULL);
    if (dir == NULL) return NULL;
    struct work works[2];
    pthread_t threads[2];
    int started = 0;
    for (int i = 0; i < 2; i++) {
        memset(&works[i], 0, sizeof(works[i]));
        works[i].index = i;
        snprintf(works[i].path, sizeof(works[i].path), "%s/native-%d.bin", dir, i);
        if (pthread_create(&threads[i], NULL, run, &works[i]) == 0) started++;
    }
    (*env)->ReleaseStringUTFChars(env, directory, dir);
    int joined = 0;
    for (int i = 0; i < started; i++) if (pthread_join(threads[i], NULL) == 0) joined++;
    long exited = -1;
    int same = 0;
    if (pthread_key_create(&key, destroy) == 0) {
        pthread_t exiting, seen;
        void* value = NULL;
        if (pthread_create(&exiting, NULL, exiter, &seen) == 0 && pthread_join(exiting, &value) == 0) {
            exited = (long) (intptr_t) value;
            same = pthread_equal(seen, exiting) != 0;
        }
        pthread_key_delete(key);
    }
    char result[200];
    snprintf(result, sizeof(result), "threads=%d files=%d sum0=%lu sum1=%lu exit=%ld dtor=%d self=%d",
             joined, works[0].ok + works[1].ok, works[0].sum, works[1].sum, exited, destructed, same);
    return (*env)->NewStringUTF(env, result);
}
