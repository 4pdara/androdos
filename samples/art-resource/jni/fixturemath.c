// A4 test library: calls the C math library (libm.so) with inputs the
// compiler cannot see (volatile), and returns each result's exact bits.
// On Windows the engine loads the original bionic libm.so built from AOSP
// source (art/windows/NDK-HOST.md); the expected bits are those of Google's
// libm.so on Android.
#include <jni.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static volatile double d[] = {1000000.5, 0.7, 1.3, -3.25, 10.5, 12345.678, 2.5, 3.7, -1.25, 0.75,
                              -27.5, 3.1, 4.2, 0.9, -0.4, 1e-5, -0.3, 0.5, -2.5, 4.5, 100.7, 3.3, 0.33, 2.2};
static volatile float f[] = {3.7f, -1.5f, 7.25f, 1.7f, 9.1f, 0.25f};

static size_t put_double(char* out, size_t at, size_t size, const char* name, double value) {
    uint64_t bits;
    memcpy(&bits, &value, sizeof bits);
    int n = snprintf(out + at, size - at, "%s%s=%016llx", at ? " " : "", name, (unsigned long long)bits);
    return n > 0 && (size_t)n < size - at ? at + (size_t)n : size - 1;
}

static size_t put_float(char* out, size_t at, size_t size, const char* name, float value) {
    uint32_t bits;
    memcpy(&bits, &value, sizeof bits);
    int n = snprintf(out + at, size - at, "%s%s=%08x", at ? " " : "", name, bits);
    return n > 0 && (size_t)n < size - at ? at + (size_t)n : size - 1;
}

size_t fixture_math(char* out, size_t size) {
    size_t at = 0;
    out[0] = 0;
    at = put_double(out, at, size, "sin", sin(d[0]));
    at = put_double(out, at, size, "cos", cos(d[1]));
    at = put_double(out, at, size, "tan", tan(d[2]));
    at = put_double(out, at, size, "exp", exp(d[3]));
    at = put_double(out, at, size, "log", log(d[4]));
    at = put_double(out, at, size, "log10", log10(d[5]));
    at = put_double(out, at, size, "pow", pow(d[6], d[7]));
    at = put_double(out, at, size, "atan2", atan2(d[8], d[9]));
    at = put_double(out, at, size, "cbrt", cbrt(d[10]));
    at = put_double(out, at, size, "hypot", hypot(d[11], d[12]));
    at = put_double(out, at, size, "sinh", sinh(d[13]));
    at = put_double(out, at, size, "tanh", tanh(d[14]));
    at = put_double(out, at, size, "expm1", expm1(d[15]));
    at = put_double(out, at, size, "log1p", log1p(d[16]));
    at = put_double(out, at, size, "erf", erf(d[17]));
    at = put_double(out, at, size, "lgamma", lgamma(d[18]));
    {
        int n = snprintf(out + at, size - at, " signgam=%d", signgam);
        at = n > 0 && (size_t)n < size - at ? at + (size_t)n : size - 1;
    }
    at = put_double(out, at, size, "tgamma", tgamma(d[19]));
    at = put_double(out, at, size, "fmod", fmod(d[20], d[21]));
    at = put_double(out, at, size, "asin", asin(d[22]));
    at = put_double(out, at, size, "acosh", acosh(d[23]));
    at = put_float(out, at, size, "sinf", sinf(f[0]));
    at = put_float(out, at, size, "expf", expf(f[1]));
    at = put_float(out, at, size, "logf", logf(f[2]));
    at = put_float(out, at, size, "powf", powf(f[3], f[4]));
    at = put_float(out, at, size, "cosf", cosf(f[5]));
    return at;
}

JNIEXPORT jstring JNICALL
Java_com_androdos_resourcefixture_ResourceActivity_nativeMath(JNIEnv* env, jclass type) {
    (void)type;
    char text[1024];
    fixture_math(text, sizeof text);
    return (*env)->NewStringUTF(env, text);
}
