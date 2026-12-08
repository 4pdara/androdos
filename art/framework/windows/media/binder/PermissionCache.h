#pragma once
// libbinder's PermissionCache: permission checks of Binder callers (here:
// MediaExtractorFactory's dumpsys, which needs android.permission.DUMP). An
// app holds no such permission.
#include <binder/IInterface.h>
#include <sys/types.h>
namespace android {
class PermissionCache {
public:
    static bool checkCallingPermission(const String16&) { return false; }
    static bool checkPermission(const String16&, pid_t, uid_t) { return false; }
};
}  // namespace android
