#pragma once
#define __BEGIN_DECLS extern "C" {
#define __END_DECLS }
#define __always_inline __attribute__((always_inline))
#define __predict_true(x) __builtin_expect(!!(x), 1)
#define __predict_false(x) __builtin_expect(!!(x), 0)
#define __LIBC_HIDDEN__ __attribute__((visibility("hidden")))
