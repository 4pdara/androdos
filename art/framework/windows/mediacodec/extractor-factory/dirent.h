#pragma once
// <dirent.h> for MediaExtractorFactory.cpp, the one media unit that lists a
// directory: it registers every "*extractor.so" of the media APEX's
// /apex/com.android.media/lib64/extractors. That directory is the set of
// extractors linked into this image (media_modules.cpp lists their library
// names). The other directories it reads (/system/lib64/extractors,
// /system_ext/lib64/extractors) hold no extractors here: not present.
#include <sys/types.h>
struct androdos_media_dirent { char d_name[256]; };
typedef struct androdos_media_DIR androdos_media_DIR;
#ifdef __cplusplus
extern "C" {
#endif
androdos_media_DIR* androdos_media_opendir(const char* path);
struct androdos_media_dirent* androdos_media_readdir(androdos_media_DIR* directory);
int androdos_media_closedir(androdos_media_DIR* directory);
// Declared for libbase's unique_fd.h (Fdopendir, which no unit here calls).
androdos_media_DIR* androdos_media_fdopendir(int fd);
#ifdef __cplusplus
}
#endif
#define dirent androdos_media_dirent
#define DIR androdos_media_DIR
#define opendir androdos_media_opendir
#define readdir androdos_media_readdir
#define closedir androdos_media_closedir
#define fdopendir androdos_media_fdopendir
