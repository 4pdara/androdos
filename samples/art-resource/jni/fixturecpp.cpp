// SPDX-License-Identifier: Apache-2.0
// A4 fixture, C++: what real apps' libraries use through libc++_shared.so
// (shipped in the APK beside it): containers and algorithms, std::thread and
// std::mutex, a C++ exception thrown and caught (unwinding), and a string
// stream (locale). The result string is exact.
#include <jni.h>
#include <algorithm>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

extern "C" JNIEXPORT jstring JNICALL
Java_com_androdos_resourcefixture_ResourceActivity_nativeCpp(JNIEnv* env, jclass) {
    std::vector<int> values{5, 3, 9, 1, 7};
    std::sort(values.begin(), values.end());
    std::mutex lock;
    int total = 0;
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; i++) threads.emplace_back([&lock, &total, i] {
        std::lock_guard<std::mutex> guard(lock);
        total += i * 10;
    });
    for (auto& thread : threads) thread.join();
    std::string caught = "none";
    try {
        throw std::runtime_error("שלום");
    } catch (const std::exception& e) {
        caught = e.what();
    }
    std::ostringstream out;
    out << "sorted=" << values.front() << values.back() << " total=" << total << " caught=" << caught;
    return env->NewStringUTF(out.str().c_str());
}
