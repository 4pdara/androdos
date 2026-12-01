#pragma once
/* The two pinned source files do not use endian APIs. This port supports LE ELF. */
#define __LITTLE_ENDIAN 1234
#define __BIG_ENDIAN 4321
#define __BYTE_ORDER __LITTLE_ENDIAN
