#pragma once
// The C++ interface the aidl compiler generates from libmedia's
// android/IMediaExtractorService.aidl (the media.extractor service). The
// service does not run here (binder/IServiceManager.h finds none); the media
// host has extractors made in the app's process instead.
#include <optional>
#include <string>
#include <vector>
#include <binder/IInterface.h>
#include <binder/Status.h>
#include <android/IDataSource.h>
#include <android/IMediaExtractor.h>
#include <android-base/unique_fd.h>
namespace android {
class IMediaExtractorService : public IInterface {
public:
    DECLARE_META_INTERFACE(MediaExtractorService)
    virtual binder::Status makeExtractor(const sp<IDataSource>& source, const std::optional<std::string>& mime,
                                         sp<IMediaExtractor>* result) = 0;
    virtual binder::Status getSupportedTypes(std::vector<std::string>* result) = 0;
    // A remote data source over a descriptor (NuPlayer's GenericSource with a
    // remote extractor; never reached: no service is found).
    virtual binder::Status makeIDataSource(base::unique_fd fd, int64_t offset, int64_t length, sp<IDataSource>* result) = 0;
};
}  // namespace android
