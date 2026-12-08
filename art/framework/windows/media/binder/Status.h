#pragma once
// libbinder's binder::Status, the result of generated AIDL calls.
#include <utils/Errors.h>
#include <utils/String8.h>
namespace android::binder {
class Status {
public:
    enum Exception { EX_NONE = 0, EX_UNSUPPORTED_OPERATION = -7, EX_SERVICE_SPECIFIC = -8, EX_TRANSACTION_FAILED = -129 };
    Status() = default;
    static Status ok() { return Status(); }
    static Status fromStatusT(status_t status) { Status s; s.mStatus = status; s.mException = status == OK ? EX_NONE : EX_TRANSACTION_FAILED; return s; }
    static Status fromExceptionCode(int32_t exception) { Status s; s.mException = exception; return s; }
    static Status fromServiceSpecificError(int32_t code) { Status s; s.mException = EX_SERVICE_SPECIFIC; s.mError = code; return s; }
    bool isOk() const { return mException == EX_NONE; }
    status_t transactionError() const { return mException == EX_TRANSACTION_FAILED ? mStatus : OK; }
    int32_t exceptionCode() const { return mException; }
    int32_t serviceSpecificErrorCode() const { return mError; }
    String8 toString8() const { return String8(isOk() ? "No error" : "Error"); }
private:
    int32_t mException = EX_NONE;
    int32_t mError = 0;
    status_t mStatus = OK;
};
}  // namespace android::binder
