#include <stdint.h>
_Thread_local uint64_t androdos_tls_counter __attribute__((aligned(64))) = 37;
_Thread_local uint64_t androdos_tls_zero;
static uint64_t shared_value = 73;
static _Thread_local uint64_t* volatile pointer = &shared_value;
__attribute__((constructor)) static void initialize_tls_library(void) { androdos_tls_counter += 5; }
uint64_t androdos_tls_tick(void) {
    if (*pointer != 73) return 0;
    ++androdos_tls_zero;
    return ++androdos_tls_counter;
}
