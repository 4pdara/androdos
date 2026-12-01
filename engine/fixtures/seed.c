#include <stdint.h>
/* Volatile prevents folding the constructor into the initial data image. */
static volatile uint64_t state;
/* Exercise both DT_INIT and DT_INIT_ARRAY, in that order. */
void androdos_seed_init(void) { state = 7; }
__attribute__((constructor)) static void initialize_seed(void) { state += 3; }
uint64_t androdos_seed_value(void) { return state; }
