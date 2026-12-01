#include <stdint.h>
/* Separate C TU avoids conflicting with the compiler's own guard declarations. */
extern int __cxa_guard_acquire(uint64_t*);
extern void __cxa_guard_release(uint64_t*);
extern void __cxa_guard_abort(uint64_t*);
int androdos_guard_acquire(uint64_t* guard) { return __cxa_guard_acquire(guard); }
void androdos_guard_release(uint64_t* guard) { __cxa_guard_release(guard); }
void androdos_guard_abort(uint64_t* guard) { __cxa_guard_abort(guard); }
