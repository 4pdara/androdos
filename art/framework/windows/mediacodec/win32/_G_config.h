#pragma once
// Tremolo's os_types.h takes Cygwin's <_G_config.h> for its integer types
// when a GNU compiler targets Windows; MinGW has no such header. These are
// the same widths Tremolo uses on Linux (and that Cygwin's header gives).
#include <stdint.h>
typedef int64_t _G_int64_t;
typedef int32_t _G_int32_t;
typedef uint32_t _G_uint32_t;
typedef int16_t _G_int16_t;
typedef uint16_t _G_uint16_t;
// Tremolo's Windows branch omits the one type its config_types.h adds on the
// branch Android builds (unsigned char): the same type here.
typedef unsigned char ogg_uint8_t;
