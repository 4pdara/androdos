// A6 research probe (not part of any product build).
// Measures the pinned original ART (Linux x64 host build from the art-vm
// workflow) in three execution modes on CPU-bound boot-classpath workloads
// driven through JNI:
//   switch : -Xint            (the mode AndroDos uses on Windows today)
//   nterp  : -Xusejit:false   (assembly interpreter, no compiled code)
//   jit    : -Xusejit:true    (nterp + optimizing-compiler JIT)
// The workloads are pure Java inside core-oj (DualPivotQuicksort, streams,
// boxing, Collections.sort, StringBuilder, HashSet, TreeSet).
//
// Build (Linux): clang++ -O2 -std=c++17 -I$JAVA_HOME/include
//   -I$JAVA_HOME/include/linux interp_jit_bench.cc -o interp-jit-bench -L<art build> -lart
// Run: interp-jit-bench <bootclasspath> <switch|nterp|jit> <iterations> [extra -X options]
#include <jni.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using Clock = std::chrono::steady_clock;

static double Ms(Clock::time_point a, Clock::time_point b) {
  return std::chrono::duration<double, std::milli>(b - a).count();
}

#define CHECK(x)                                                   \
  do {                                                             \
    if (!(x) || env->ExceptionCheck()) {                           \
      if (env->ExceptionCheck()) env->ExceptionDescribe();         \
      std::fprintf(stderr, "check failed at line %d\n", __LINE__); \
      return 1;                                                    \
    }                                                              \
  } while (0)

int main(int argc, char** argv) {
  if (argc < 4) return 64;
  const std::string mode = argv[2];
  const int iterations = std::atoi(argv[3]);
  std::vector<std::string> values = {std::string("-Xbootclasspath:") + argv[1], "-Xnoimage-dex2oat",
                                     "-Xms64m", "-Xmx512m"};
  if (mode == "switch") {
    values.push_back("-Xint");
    values.push_back("-Xusejit:false");
  } else if (mode == "nterp") {
    values.push_back("-Xusejit:false");
  } else if (mode == "jit") {
    values.push_back("-Xusejit:true");
  } else {
    return 65;
  }
  for (int i = 4; i < argc; ++i) values.push_back(argv[i]);
  std::vector<JavaVMOption> options;
  for (auto& v : values) options.push_back({v.data(), nullptr});
  JavaVMInitArgs args{};
  args.version = JNI_VERSION_1_6;
  args.nOptions = static_cast<jint>(options.size());
  args.options = options.data();
  JavaVM* vm = nullptr;
  JNIEnv* env = nullptr;
  const auto t0 = Clock::now();
  if (JNI_CreateJavaVM(&vm, reinterpret_cast<void**>(&env), &args) != JNI_OK) {
    std::fprintf(stderr, "JNI_CreateJavaVM failed\n");
    return 1;
  }
  const auto t1 = Clock::now();
  std::printf("{\"mode\":\"%s\",\"create_vm_ms\":%.1f", mode.c_str(), Ms(t0, t1));

  jclass arrays = env->FindClass("java/util/Arrays"); CHECK(arrays);
  jmethodID sort = env->GetStaticMethodID(arrays, "sort", "([I)V"); CHECK(sort);
  jclass intstream = env->FindClass("java/util/stream/IntStream"); CHECK(intstream);
  jmethodID range = env->GetStaticMethodID(intstream, "range", "(II)Ljava/util/stream/IntStream;"); CHECK(range);
  jmethodID boxed = env->GetMethodID(intstream, "boxed", "()Ljava/util/stream/Stream;"); CHECK(boxed);
  jclass stream = env->FindClass("java/util/stream/Stream"); CHECK(stream);
  jmethodID collect = env->GetMethodID(stream, "collect", "(Ljava/util/stream/Collector;)Ljava/lang/Object;"); CHECK(collect);
  jclass collectors = env->FindClass("java/util/stream/Collectors"); CHECK(collectors);
  jmethodID to_list = env->GetStaticMethodID(collectors, "toList", "()Ljava/util/stream/Collector;"); CHECK(to_list);
  jclass collections = env->FindClass("java/util/Collections"); CHECK(collections);
  jmethodID shuffle = env->GetStaticMethodID(collections, "shuffle", "(Ljava/util/List;Ljava/util/Random;)V"); CHECK(shuffle);
  jmethodID list_sort = env->GetStaticMethodID(collections, "sort", "(Ljava/util/List;)V"); CHECK(list_sort);
  jclass random = env->FindClass("java/util/Random"); CHECK(random);
  jmethodID random_init = env->GetMethodID(random, "<init>", "(J)V"); CHECK(random_init);
  jclass object = env->FindClass("java/lang/Object"); CHECK(object);
  jmethodID to_string = env->GetMethodID(object, "toString", "()Ljava/lang/String;"); CHECK(to_string);
  jclass hash_set = env->FindClass("java/util/HashSet"); CHECK(hash_set);
  jmethodID hash_set_init = env->GetMethodID(hash_set, "<init>", "(Ljava/util/Collection;)V"); CHECK(hash_set_init);
  jclass tree_set = env->FindClass("java/util/TreeSet"); CHECK(tree_set);
  jmethodID tree_set_init = env->GetMethodID(tree_set, "<init>", "(Ljava/util/Collection;)V"); CHECK(tree_set_init);

  constexpr int kSortSize = 1000000;
  constexpr int kObjects = 200000;
  std::vector<jint> data(kSortSize);
  std::printf(",\"iterations\":[");
  for (int it = 0; it < iterations; ++it) {
    env->PushLocalFrame(64);
    uint32_t seed = 12345;
    for (auto& v : data) {
      seed = seed * 1664525u + 1013904223u;
      v = static_cast<jint>(seed);
    }
    jintArray array = env->NewIntArray(kSortSize);
    env->SetIntArrayRegion(array, 0, kSortSize, data.data());
    const auto a = Clock::now();
    env->CallStaticVoidMethod(arrays, sort, array); CHECK(true);
    const auto b = Clock::now();
    jobject ints = env->CallStaticObjectMethod(intstream, range, 0, kObjects); CHECK(ints);
    jobject boxed_stream = env->CallObjectMethod(ints, boxed); CHECK(boxed_stream);
    jobject collector = env->CallStaticObjectMethod(collectors, to_list); CHECK(collector);
    jobject list = env->CallObjectMethod(boxed_stream, collect, collector); CHECK(list);
    jobject rng = env->NewObject(random, random_init, static_cast<jlong>(42)); CHECK(rng);
    env->CallStaticVoidMethod(collections, shuffle, list, rng); CHECK(true);
    env->CallStaticVoidMethod(collections, list_sort, list); CHECK(true);
    const auto c = Clock::now();
    jobject text = env->CallObjectMethod(list, to_string); CHECK(text);
    const auto d = Clock::now();
    jobject hs = env->NewObject(hash_set, hash_set_init, list); CHECK(hs);
    jobject ts = env->NewObject(tree_set, tree_set_init, hs); CHECK(ts);
    const auto e = Clock::now();
    std::printf("%s{\"sort_int_ms\":%.1f,\"stream_shuffle_sort_ms\":%.1f,\"tostring_ms\":%.1f,"
                "\"hash_tree_set_ms\":%.1f,\"total_ms\":%.1f}",
                it ? "," : "", Ms(a, b), Ms(b, c), Ms(c, d), Ms(d, e), Ms(a, e));
    std::fflush(stdout);
    env->PopLocalFrame(nullptr);
  }
  std::printf("]}\n");
  return 0;
}
