// Check original C++ resource lookup independently of the managed JNI adapter.
#include <androidfw/ApkAssets.h>
#include <androidfw/AssetManager2.h>
#include <cstdio>
#include <cstdint>
#include <string>
bool AndroDosCheckNativeResourceLookup(const char* path,uint32_t expected) {
#define CHECK_LOOKUP(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_NATIVE_LOOKUP_FAILURE_LINE=%d\n",__LINE__);std::fflush(stderr);return false;}}while(false)
    auto assets=android::ApkAssets::Load(path);CHECK_LOOKUP(assets);
    android::AssetManager2 manager;CHECK_LOOKUP(manager.SetApkAssets({assets}));
    const std::string name="greeting",type="string",package="com.androdos.resourcefixture";
    auto fallback=manager.GetResourceId(name,type,package);
    std::fprintf(stderr,"ANDRODOS_NATIVE_LOOKUP=fallback:%08x expected:%08x\n",fallback.value_or(0),expected);std::fflush(stderr);
    CHECK_LOOKUP(fallback.has_value() && *fallback==expected);
    auto qualified=manager.GetResourceId(package+":"+type+"/"+name,"","");CHECK_LOOKUP(qualified.has_value() && *qualified==expected);
    CHECK_LOOKUP(!manager.GetResourceId("androdos_required_missing_resource",type,package).has_value());
    CHECK_LOOKUP(!manager.GetResourceId(name,type,"com.androdos.required.missing.package").has_value());
    std::fputs("ANDRODOS_FRAMEWORK_RESOURCE=original-native-resource-name-lookup\n",stderr);std::fflush(stderr);
    return true;
#undef CHECK_LOOKUP
}
