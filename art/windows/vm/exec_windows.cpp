#include "exec_utils.h"
#include "base/macros.h"
#include <windows.h>
#ifdef ERROR
#undef ERROR
#endif
#include <cerrno>
#include <limits>

namespace art {
namespace {
void unavailable(std::string* error) {
    if(error)*error="Subprocess execution is unavailable in the Windows interpreter AppContainer profile";
    errno=ENOTSUP;
}
}
bool ExecUtils::Exec(const std::vector<std::string>& args,std::string* error) const {
    return ExecAndReturnCode(args,error)==0;
}
int ExecUtils::ExecAndReturnCode(const std::vector<std::string>& args,std::string* error) const {
    const auto result=ExecAndReturnResult(args,-1,error);
    return result.status==ExecResult::kExited ? result.exit_code : -1;
}
ExecResult ExecUtils::ExecAndReturnResult(const std::vector<std::string>& args,int timeout,
                                        std::string* error) const {
    return ExecAndReturnResult(args,timeout,ExecCallbacks{},false,nullptr,error);
}
ExecResult ExecUtils::ExecAndReturnResult(const std::vector<std::string>& args,int timeout,
                                        const ExecCallbacks& callbacks,bool group,
                                        ProcessStat* stat,std::string* error) const {
    UNUSED(args,timeout,callbacks,group,stat);
    unavailable(error);
    return {.status=ExecResult::kStartFailed,.exit_code=-1,.signal=0};
}
android::base::unique_fd ExecUtils::PidfdOpen(pid_t pid) const {
    UNUSED(pid);errno=ENOTSUP;return android::base::unique_fd();
}
std::string ExecUtils::GetProcStat(pid_t pid) const {UNUSED(pid);errno=ENOTSUP;return {};}
std::optional<int64_t> ExecUtils::GetUptimeMs(std::string* error) const {
    const auto ticks=GetTickCount64();
    if(ticks>static_cast<ULONGLONG>(std::numeric_limits<int64_t>::max())) {
        if(error)*error="Windows uptime exceeds signed millisecond range";
        return std::nullopt;
    }
    return static_cast<int64_t>(ticks);
}
int64_t ExecUtils::GetTicksPerSec() const {errno=ENOTSUP;return 0;}
}
