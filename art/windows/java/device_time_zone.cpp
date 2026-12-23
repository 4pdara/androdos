// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The time zone an app sees is the one Windows is set to. Windows names zones
// its own way ("Israel Standard Time"); Windows' own ICU (icu.dll, since Windows
// 10 1903) has the IANA name for it and the user's country ("Asia/Jerusalem").
// Android's ICU data leaves that table (CLDR windowsZones) out.
#include "device_time_zone.hpp"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
namespace {
using ForWindowsId=int32_t (*)(const char16_t* id,int32_t length,const char* region,char16_t* out,int32_t capacity,int* status);
std::string read_time_zone() {
    DYNAMIC_TIME_ZONE_INFORMATION zone{};
    if(GetDynamicTimeZoneInformation(&zone)==TIME_ZONE_ID_INVALID)return "UTC";
    const HMODULE icu=LoadLibraryExW(L"icu.dll",nullptr,LOAD_LIBRARY_SEARCH_SYSTEM32);
    const auto convert=icu?reinterpret_cast<ForWindowsId>(reinterpret_cast<void*>(GetProcAddress(icu,"ucal_getTimeZoneIDForWindowsID"))):nullptr;
    if(convert && zone.TimeZoneKeyName[0]) {
        // The user's country picks the city where several share a Windows zone.
        wchar_t wide[16]{};char region[3]{};
        if(GetGeoInfoW(GetUserGeoID(GEOCLASS_NATION),GEO_ISO2,wide,static_cast<int>(std::size(wide)),0)==3 && wide[0]<128 && wide[1]<128) {
            region[0]=static_cast<char>(wide[0]);region[1]=static_cast<char>(wide[1]);
        }
        char16_t name[128]{};int status=0;  // U_ZERO_ERROR
        const int32_t length=convert(reinterpret_cast<const char16_t*>(zone.TimeZoneKeyName),-1,region[0]?region:nullptr,name,static_cast<int32_t>(std::size(name)),&status);
        if(status<=0 && length>0 && length<static_cast<int32_t>(std::size(name)))return std::string(name,name+length);
    }
    // A zone without a name: its whole hours from UTC (the sign of Etc/GMT names is reversed, as Bias is).
    const long hours=zone.Bias/60;
    if(zone.Bias%60 || hours<-14 || hours>12 || !hours)return "UTC";
    char fixed[16];std::snprintf(fixed,sizeof fixed,"Etc/GMT%+ld",hours);return fixed;
}
}  // namespace
const char* androdos::device_time_zone() {
    static const std::string& name=*new std::string(read_time_zone());
    return name.c_str();
}
