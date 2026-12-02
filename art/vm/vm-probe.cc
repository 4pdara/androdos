#include <jni.h>
#include <dlfcn.h>
#include <cstdio>
#include <string>
#include <vector>

// Calls the original AOSP entry point and actual DEX methods.
int main(int argc, char** argv) {
  if (argc != 3) { std::fprintf(stderr, "usage: vm-probe bootclasspath app-classpath\n"); return 64; }
  std::vector<std::string> values = {
    std::string("-Xbootclasspath:") + argv[1],
    std::string("-Djava.class.path=") + argv[2],
    "-Xint", "-Xusejit:false", "-Xnoimage-dex2oat", "-Xcheck:jni", "-Xms16m", "-Xmx128m"
  };
  std::vector<JavaVMOption> options;
  for (auto& value : values) options.push_back({value.data(), nullptr});
  JavaVMInitArgs args{};
  args.version = JNI_VERSION_1_6;
  args.nOptions = static_cast<jint>(options.size());
  args.options = options.data();
  args.ignoreUnrecognized = JNI_FALSE;
  JavaVM* vm = nullptr;
  JNIEnv* env = nullptr;
  Dl_info origin{};
  if (dladdr(reinterpret_cast<const void*>(&JNI_CreateJavaVM), &origin) == 0 || origin.dli_fname == nullptr) return 29;
  std::fprintf(stderr, "ANDRODOS_LIBART_ORIGIN=%s\n", origin.dli_fname);
  std::fflush(stderr);
  jint status = JNI_CreateJavaVM(&vm, &env, &args);
  if (status != JNI_OK || vm == nullptr || env == nullptr) {
    std::fprintf(stderr, "JNI_CreateJavaVM failed: %d\n", status); return 1;
  }
  auto check = [&]() {
    if (!env->ExceptionCheck()) return false;
    env->ExceptionDescribe(); env->ExceptionClear(); return true;
  };
  jclass klass = env->FindClass("com/androdos/artfixture/Bootstrap");
  if (check() || klass == nullptr) return 2;
  jmethodID answer = env->GetStaticMethodID(klass, "answer", "()I");
  if (check() || answer == nullptr) return 3;
  jint result = env->CallStaticIntMethod(klass, answer);
  if (check() || result != 42) return 4;
  jmethodID add = env->GetStaticMethodID(klass, "add", "(II)I");
  if (check() || add == nullptr) return 5;
  const jint inputs[][3] = {{7,11,18},{1000,-7,993},{-64,-128,-192},{0,0,0}};
  for (const auto& input : inputs) {
    jint actual = env->CallStaticIntMethod(klass, add, input[0], input[1]);
    if (check() || actual != input[2]) return 6;
  }
  // Exercise interpreted loops, JNI arrays and checked Java exception propagation.
  jclass arrays = env->FindClass("java/util/Arrays");
  if (check() || arrays == nullptr) return 8;
  jmethodID hash_code = env->GetStaticMethodID(arrays, "hashCode", "([I)I");
  if (check() || hash_code == nullptr) return 9;
  jintArray array = env->NewIntArray(5);
  if (check() || array == nullptr) return 10;
  const jint numbers[] = {-3, 0, 7, 2147483647, (-2147483647 - 1)};
  env->SetIntArrayRegion(array, 0, 5, numbers);
  if (check()) return 11;
  unsigned expected_hash = 1;
  for (jint value : numbers) expected_hash = expected_hash * 31u + static_cast<unsigned>(value);
  jint actual_hash = env->CallStaticIntMethod(arrays, hash_code, array);
  if (check() || static_cast<unsigned>(actual_hash) != expected_hash) return 12;
  jclass integer = env->FindClass("java/lang/Integer");
  if (check() || integer == nullptr) return 13;
  jmethodID parse = env->GetStaticMethodID(integer, "parseInt", "(Ljava/lang/String;)I");
  if (check() || parse == nullptr) return 14;
  jstring invalid = env->NewStringUTF("not-an-integer");
  if (check() || invalid == nullptr) return 15;
  env->CallStaticIntMethod(integer, parse, invalid);
  if (!env->ExceptionCheck()) return 16;
  jthrowable thrown = env->ExceptionOccurred();
  env->ExceptionClear();
  jclass number_format = env->FindClass("java/lang/NumberFormatException");
  if (check() || number_format == nullptr || !env->IsInstanceOf(thrown, number_format)) return 17;
  env->DeleteLocalRef(thrown);
  env->DeleteLocalRef(number_format);
  env->DeleteLocalRef(invalid);
  env->DeleteLocalRef(integer);
  env->DeleteLocalRef(array);
  env->DeleteLocalRef(arrays);
  // The official JNI allocation fix must reject abstract classes, including with CheckJNI.
  jclass abstract_list = env->FindClass("java/util/AbstractList");
  if (check() || abstract_list == nullptr) return 32;
  jmethodID abstract_ctor = env->GetMethodID(abstract_list, "<init>", "()V");
  if (check() || abstract_ctor == nullptr) return 33;
  jclass instantiation = env->FindClass("java/lang/InstantiationException");
  if (check() || instantiation == nullptr) return 34;
  auto rejected_abstract = [&](jobject value) {
    if (value != nullptr || !env->ExceptionCheck()) return false;
    jthrowable exception = env->ExceptionOccurred();
    env->ExceptionClear();
    bool correct_type = env->IsInstanceOf(exception, instantiation);
    env->DeleteLocalRef(exception);
    return correct_type && !check();
  };
  if (!rejected_abstract(env->AllocObject(abstract_list))) return 35;
  if (!rejected_abstract(env->NewObject(abstract_list, abstract_ctor))) return 36;
  if (!rejected_abstract(env->NewObjectA(abstract_list, abstract_ctor, nullptr))) return 37;
  env->DeleteLocalRef(instantiation);
  env->DeleteLocalRef(abstract_list);
  // A real ART-managed thread must start, compute a checked result, and join.
  jclass thread = env->FindClass("com/androdos/artvm/ManagedWorker");
  if (check() || thread == nullptr) return 18;
  jmethodID constructor = env->GetMethodID(thread, "<init>", "(I)V");
  if (check() || constructor == nullptr) return 19;
  jobject worker = env->NewObject(thread, constructor, static_cast<jint>(0x13579bdf));
  if (check() || worker == nullptr) return 20;
  jmethodID start = env->GetMethodID(thread, "start", "()V");
  if (check() || start == nullptr) return 21;
  jmethodID join = env->GetMethodID(thread, "join", "()V");
  if (check() || join == nullptr) return 22;
  env->CallVoidMethod(worker, start);
  if (check()) return 23;
  env->CallVoidMethod(worker, join);
  if (check()) return 24;
  jfieldID result_field = env->GetFieldID(thread, "result", "I");
  if (check() || result_field == nullptr) return 30;
  unsigned expected_worker = 0x13579bdfu;
  for (unsigned i = 0; i < 2048; ++i) {
    expected_worker ^= i;
    expected_worker = (expected_worker << 3) | (expected_worker >> 29);
    expected_worker += 0x6d2b79f5u;
  }
  jint worker_result = env->GetIntField(worker, result_field);
  if (check() || static_cast<unsigned>(worker_result) != expected_worker || expected_worker == 0) return 31;
  env->DeleteLocalRef(worker);
  env->DeleteLocalRef(thread);
  // Force allocation beyond the initial heap and request an actual collection.
  for (int i = 0; i < 256; ++i) {
    jintArray allocation = env->NewIntArray(65536);
    if (check() || allocation == nullptr) return 25;
    env->DeleteLocalRef(allocation);
  }
  jclass system = env->FindClass("java/lang/System");
  if (check() || system == nullptr) return 26;
  jmethodID gc = env->GetStaticMethodID(system, "gc", "()V");
  if (check() || gc == nullptr) return 27;
  env->CallStaticVoidMethod(system, gc);
  if (check()) return 28;
  env->DeleteLocalRef(system);
  env->DeleteLocalRef(klass);
  if (vm->DestroyJavaVM() != JNI_OK) return 7;
  std::puts("{\"status\":\"real-art-java-executed\",\"vm_created\":true,\"answer\":42,\"dynamic_add_cases\":4,\"vm_destroyed\":true,\"array_hash_checked\":true,\"java_exception_checked\":true,\"jni_non_instantiable_cases\":3,\"thread_joined\":true,\"thread_result_checked\":true,\"allocated_bytes\":67108864,\"gc_requested\":true,\"android_activity_started\":false,\"windows_runtime\":false}");
  return 0;
}
