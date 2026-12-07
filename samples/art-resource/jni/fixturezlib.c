// A4 test library: links libz.so (-lz) and compresses a fixed buffer with it.
// On Windows the engine loads Android's original libz.so built from AOSP
// source (art/windows/NDK-HOST.md); the expected result is what Google's
// libz.so gives on Android 16 x86_64: crc32, adler32, the size and crc32 of
// the level-6 output, the round trip, and the library's version.
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define INPUT_SIZE 65536

static void fill(unsigned char* data, size_t size) {
    static const char* const words[] = {"zlib", "deflate", "android", "windows", "stream", "\xd7\xa9\xd7\x9c\xd7\x95\xd7\x9d", "data", "the"};
    unsigned int state = 12345;
    size_t at = 0;
    while (at < size) {
        state = state * 1103515245u + 12345u;
        const char* word = words[(state >> 16) % 8];
        for (size_t i = 0; word[i] && at < size; i++) data[at++] = (unsigned char)word[i];
        if (at < size) data[at++] = (state >> 8) % 13 == 0 ? (unsigned char)(state >> 24) : ' ';
    }
}

size_t fixture_zlib(char* out, size_t size) {
    unsigned char* input = malloc(INPUT_SIZE);
    uLongf packed_size = compressBound(INPUT_SIZE);
    unsigned char* packed = malloc(packed_size);
    unsigned char* back = malloc(INPUT_SIZE);
    if (!input || !packed || !back) {
        free(input); free(packed); free(back);
        return (size_t)snprintf(out, size, "error=memory");
    }
    fill(input, INPUT_SIZE);
    const uLong crc = crc32(crc32(0L, Z_NULL, 0), input, INPUT_SIZE);
    const uLong adler = adler32(adler32(0L, Z_NULL, 0), input, INPUT_SIZE);
    const int packed_rc = compress2(packed, &packed_size, input, INPUT_SIZE, 6);
    uLongf back_size = INPUT_SIZE;
    const int back_rc = uncompress(back, &back_size, packed, packed_size);
    const int same = back_rc == Z_OK && back_size == INPUT_SIZE && memcmp(back, input, INPUT_SIZE) == 0;
    int n = snprintf(out, size, "crc32=%08lx adler32=%08lx deflate6=%lu deflate6_crc32=%08lx rc=%d,%d roundtrip=%s version=%s",
                     crc, adler, (unsigned long)packed_size, crc32(0L, packed, (uInt)packed_size), packed_rc, back_rc,
                     same ? "ok" : "differs", zlibVersion());
    free(input); free(packed); free(back);
    return n > 0 ? (size_t)n : 0;
}

JNIEXPORT jstring JNICALL
Java_com_androdos_resourcefixture_ResourceActivity_nativeZlib(JNIEnv* env, jclass type) {
    (void)type;
    char text[512];
    fixture_zlib(text, sizeof text);
    return (*env)->NewStringUTF(env, text);
}
