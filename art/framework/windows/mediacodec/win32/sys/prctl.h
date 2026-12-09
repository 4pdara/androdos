#pragma once
// <sys/prctl.h> for MediaMuxer's writers (MPEG4Writer, OggWriter; media
// milestone 3), which name their threads with
// prctl(PR_SET_NAME, (unsigned long)"name", 0, 0, 0). Windows threads are
// named by the engine's thread layer, not by the C library: the name is
// accepted and not applied, every other option is refused. A macro, so the
// writers' pointer-to-unsigned-long argument (LP64 on Android, narrower on
// LLP64 Windows) is not evaluated.
#include <errno.h>
#define PR_SET_NAME 15
#define PR_GET_NAME 16
#define prctl(option, ...) ((option) == PR_SET_NAME ? 0 : (errno = EINVAL, -1))
