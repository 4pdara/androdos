#include <jni.h>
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
  jint status = JNI_CreateJavaVM(&vm, reinterpret_cast<void**>(&env), &args);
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
  env->DeleteLocalRef(klass);
  if (vm->DestroyJavaVM() != JNI_OK) return 7;
  std::puts("{\"status\":\"real-art-java-executed\",\"vm_created\":true,\"answer\":42,\"dynamic_add_cases\":4,\"vm_destroyed\":true,\"android_activity_started\":false,\"windows_runtime\":false}");
  return 0;
}
