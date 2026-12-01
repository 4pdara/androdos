// Checks the real generated APEX parser and writer without starting ART or a VM.
#include "com_android_apex.h"

#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>

namespace apex = com::android::apex;

static void require(bool condition, const char* message) {
  if (!condition) throw std::runtime_error(message);
}

int main() {
  try {
    const char* xml = R"xml(<?xml version="1.0"?>
<apex-info-list>
  <apex-info moduleName="com.android.art" modulePath="/apex/com.android.art"
    preinstalledModulePath="/system/apex/com.android.art.apex"
    versionCode="350000000" versionName="16" isFactory="true" isActive="true"
    lastUpdateMillis="42" provideSharedApexLibs="false" partition="SYSTEM"/>
  <apex-info moduleName="com.android.test" modulePath="/apex/com.android.test"
    versionCode="7" versionName="test" isFactory="false" isActive="false"
    provideSharedApexLibs="true" partition="PRODUCT"/>
</apex-info-list>)xml";
    auto parsed = apex::parseApexInfoList(xml);
    require(parsed.has_value(), "valid metadata was rejected");
    const auto& entries = parsed->getApexInfo();
    require(entries.size() == 2, "metadata entry count changed");
    require(entries[0].getModuleName() == "com.android.art" &&
            entries[0].getModulePath() == "/apex/com.android.art" &&
            entries[0].getVersionCode() == 350000000 &&
            entries[0].getIsFactory() && entries[0].getIsActive(), "ART metadata was not preserved");
    require(entries[0].hasLastUpdateMillis() && entries[0].getLastUpdateMillis() == 42 &&
            !entries[1].hasLastUpdateMillis() && !entries[1].hasPreinstalledModulePath(),
            "optional metadata presence changed");
    require(!entries[1].getIsActive() && entries[1].getProvideSharedApexLibs() &&
            entries[1].getPartition() == "PRODUCT", "second entry changed");
    std::ostringstream serialized;
    apex::write(serialized, *parsed);
    const std::string output = serialized.str();
    auto roundtrip = apex::parseApexInfoList(output.c_str());
    require(roundtrip.has_value() && roundtrip->getApexInfo().size() == 2,
            "serialized metadata could not be parsed");
    const auto& again = roundtrip->getApexInfo();
    require(again[0].getModuleName() == entries[0].getModuleName() &&
            again[0].getVersionCode() == entries[0].getVersionCode() &&
            again[0].getPreinstalledModulePath() == entries[0].getPreinstalledModulePath() &&
            again[0].getLastUpdateMillis() == 42 &&
            again[1].getModuleName() == entries[1].getModuleName() &&
            !again[1].hasLastUpdateMillis(), "writer lost metadata");
    require(!apex::parseApexInfoList("<apex-info-list><apex-info></apex-info-list>"),
            "malformed XML was accepted");
    require(!apex::parseApexInfoList("<different-root/>"), "wrong root was accepted");
    std::cout << "APEX parser: metadata, optional fields, writer round-trip, malformed XML and wrong-root checks passed.\n";
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
