// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// libandroid.so's AConfiguration_* for apps' ELF libraries
// (art/windows/java/app_native.cpp looks the names up through
// AndroDosNdkConfigurationSymbol). An AConfiguration is androidfw's
// ResTable_config, as in the original native/android/configuration.cpp, whose
// accessors these are; AConfiguration_fromAssetManager copies the
// configuration of the app's own AssetManager2. The functions follow the
// System V convention: the app's code calls them directly.
#include <android/asset_manager.h>
#include <android_runtime/android_util_AssetManager.h>
#include <androidfw/AssetManager2.h>
#include <androidfw/ResourceTypes.h>

#include <cstring>

#define SYSV __attribute__((sysv_abi))

namespace {
using Config = android::ResTable_config;

SYSV Config* config_new() {
    auto* config = new Config;
    std::memset(static_cast<void*>(config), 0, sizeof(*config));
    return config;
}
SYSV void config_delete(Config* config) { delete config; }
SYSV void config_from_asset_manager(Config* out, AAssetManager* manager) {
    if (!out || !manager) return;
    android::ScopedLock<android::AssetManager2> locked(*android::AssetManagerForNdkAssetManager(manager));
    *out = locked->GetConfigurations()[0];
}
SYSV void config_copy(Config* dest, Config* src) { *dest = *src; }
SYSV void get_language(Config* c, char* out) { out[0] = c->language[0]; out[1] = c->language[1]; }
SYSV void set_language(Config* c, const char* v) { c->language[0] = v[0]; c->language[1] = v[1]; }
SYSV void get_country(Config* c, char* out) { out[0] = c->country[0]; out[1] = c->country[1]; }
SYSV void set_country(Config* c, const char* v) { c->country[0] = v[0]; c->country[1] = v[1]; }
SYSV int32_t config_diff(Config* a, Config* b) { return a->diff(*b); }
SYSV int32_t config_match(Config* base, Config* requested) { return base->match(*requested); }
SYSV int32_t config_better(Config* base, Config* test, Config* requested) { return base->isBetterThan(*test, requested); }

// A whole field, and a masked part of one.
#define FIELD(name, field) \
    SYSV int32_t get_##name(Config* c) { return c->field; } \
    SYSV void set_##name(Config* c, int32_t v) { c->field = static_cast<decltype(c->field)>(v); }
#define PART(name, field, mask, shift) \
    SYSV int32_t get_##name(Config* c) { return (c->field & Config::mask) >> (shift); } \
    SYSV void set_##name(Config* c, int32_t v) { \
        c->field = static_cast<decltype(c->field)>((c->field & ~Config::mask) | ((v << (shift)) & Config::mask)); \
    }
FIELD(mcc, mcc)
FIELD(mnc, mnc)
FIELD(orientation, orientation)
FIELD(touchscreen, touchscreen)
FIELD(density, density)
FIELD(keyboard, keyboard)
FIELD(navigation, navigation)
FIELD(sdk, sdkVersion)
FIELD(width, screenWidthDp)
FIELD(height, screenHeightDp)
FIELD(smallest, smallestScreenWidthDp)
PART(keys_hidden, inputFlags, MASK_KEYSHIDDEN, 0)
PART(nav_hidden, inputFlags, MASK_NAVHIDDEN, Config::SHIFT_NAVHIDDEN)
PART(size, screenLayout, MASK_SCREENSIZE, 0)
PART(long_screen, screenLayout, MASK_SCREENLONG, Config::SHIFT_SCREENLONG)
PART(round, screenLayout2, MASK_SCREENROUND, 0)
PART(direction, screenLayout, MASK_LAYOUTDIR, Config::SHIFT_LAYOUTDIR)
PART(ui_type, uiMode, MASK_UI_MODE_TYPE, 0)
PART(ui_night, uiMode, MASK_UI_MODE_NIGHT, Config::SHIFT_UI_MODE_NIGHT)
SYSV int32_t get_gender(Config* c) { return c->grammaticalInflection; }
SYSV void set_gender(Config* c, int32_t v) { c->grammaticalInflection = v & Config::GRAMMATICAL_INFLECTION_GENDER_MASK; }
#undef FIELD
#undef PART

struct Entry { const char* name; void* address; };
#define ENTRY(name, function) {"AConfiguration_" name, reinterpret_cast<void*>(&function)}
#define PAIR(name, function) ENTRY("get" name, get_##function), ENTRY("set" name, set_##function)
const Entry kEntries[] = {
    ENTRY("new", config_new), ENTRY("delete", config_delete), ENTRY("fromAssetManager", config_from_asset_manager),
    ENTRY("copy", config_copy), ENTRY("diff", config_diff), ENTRY("match", config_match), ENTRY("isBetterThan", config_better),
    PAIR("Mcc", mcc), PAIR("Mnc", mnc), PAIR("Language", language), PAIR("Country", country),
    PAIR("Orientation", orientation), PAIR("Touchscreen", touchscreen), PAIR("Density", density),
    PAIR("Keyboard", keyboard), PAIR("Navigation", navigation), PAIR("KeysHidden", keys_hidden),
    PAIR("NavHidden", nav_hidden), PAIR("SdkVersion", sdk), PAIR("ScreenSize", size),
    PAIR("ScreenLong", long_screen), PAIR("ScreenRound", round), PAIR("UiModeType", ui_type),
    PAIR("UiModeNight", ui_night), PAIR("ScreenWidthDp", width), PAIR("ScreenHeightDp", height),
    PAIR("SmallestScreenWidthDp", smallest), PAIR("LayoutDirection", direction), PAIR("GrammaticalGender", gender),
};
#undef PAIR
#undef ENTRY
}  // namespace

extern "C" __declspec(dllexport) void* AndroDosNdkConfigurationSymbol(const char* name) {
    if (!name) return nullptr;
    for (const auto& entry : kEntries)
        if (std::strcmp(entry.name, name) == 0) return entry.address;
    return nullptr;
}
