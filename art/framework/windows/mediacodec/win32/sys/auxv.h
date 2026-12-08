#pragma once
// libFLAC's Android config.h assumes Linux's <sys/auxv.h>. It reads the
// auxiliary vector only for ARM/PowerPC feature bits; x86-64 uses CPUID.
// Windows has no auxiliary vector: no bits.
#define AT_HWCAP 16
#define AT_HWCAP2 26
static inline unsigned long getauxval(unsigned long type) { (void)type; return 0; }
