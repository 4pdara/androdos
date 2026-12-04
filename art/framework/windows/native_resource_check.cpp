// Check original C++ resource lookup independently of the managed JNI adapter.
#include <androidfw/ApkAssets.h>
#include <androidfw/AssetManager2.h>
#include <androidfw/LoadedArsc.h>
#include <androidfw/ResourceUtils.h>
#include <androidfw/Util.h>
#include <cstdio>
#include <cstdint>
#include <string>
bool AndroDosCheckNativeResourceLookup(const char* path,uint32_t expected) {
#define CHECK_LOOKUP(value) do {if(!(value)){std::fprintf(stderr,"ANDRODOS_NATIVE_LOOKUP_FAILURE_LINE=%d\n",__LINE__);std::fflush(stderr);return false;}}while(false)
    auto assets=android::ApkAssets::Load(path);CHECK_LOOKUP(assets);
    android::AssetManager2 manager;CHECK_LOOKUP(manager.SetApkAssets({assets}));
    auto operation=manager.StartOperation();
    const std::string name="greeting",type="string",package="com.androdos.resourcefixture";
    for(size_t length:{0U,1U,7U,14U,15U,16U,17U,26U,27U,29U,30U,31U,32U,63U,64U,128U,513U}) {
        std::u16string input(length,u'a');
        for(size_t i=0;i<length;++i)input[i]=static_cast<char16_t>(u'a'+(i%26));
        const auto output=android::util::Utf16ToUtf8(input);CHECK_LOOKUP(output.size()==length);
        for(size_t i=0;i<length;++i)CHECK_LOOKUP(output[i]==static_cast<char>(input[i]));
        CHECK_LOOKUP(android::util::Utf8ToUtf16(output)==input);
    }
    const std::u16string unicode=u"AndroDos \u05de\u05e9\u05d0\u05d1 \U0001f642 long resource package";
    const auto unicode8=android::util::Utf16ToUtf8(unicode);
    CHECK_LOOKUP(unicode8.find('\0')==std::string::npos && android::util::Utf8ToUtf16(unicode8)==unicode);
    android::StringPiece parsed_package,parsed_type,parsed_entry;
    CHECK_LOOKUP(android::ExtractResourceName(name,&parsed_package,&parsed_type,&parsed_entry));
    CHECK_LOOKUP(parsed_entry==name && parsed_type.empty() && parsed_package.empty());
    CHECK_LOOKUP(assets->GetLoadedArsc()->GetPackages().size()==1);
    for(const auto& loaded:assets->GetLoadedArsc()->GetPackages()) {
        CHECK_LOOKUP(loaded->GetPackageName()==package && loaded->GetPackageId()==0x7f);
        auto entry=loaded->FindEntryByName(u"string",u"greeting");
        CHECK_LOOKUP(entry.has_value() && *entry==(expected&0x00ffffff));
    }
    auto fallback=manager.GetResourceId(name,type,package);
    CHECK_LOOKUP(fallback.has_value() && *fallback==expected);
    auto qualified=manager.GetResourceId(package+":"+type+"/"+name,"","");CHECK_LOOKUP(qualified.has_value() && *qualified==expected);
    CHECK_LOOKUP(!manager.GetResourceId("androdos_required_missing_resource",type,package).has_value());
    CHECK_LOOKUP(!manager.GetResourceId(name,type,"com.androdos.required.missing.package").has_value());
    std::fputs("ANDRODOS_FRAMEWORK_RESOURCE=original-UTF-conversion-exact-length-and-roundtrip\n",stderr);
    std::fputs("ANDRODOS_FRAMEWORK_RESOURCE=original-native-resource-name-lookup\n",stderr);std::fflush(stderr);
    return true;
#undef CHECK_LOOKUP
}
