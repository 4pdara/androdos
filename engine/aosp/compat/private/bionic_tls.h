#pragma once
#include <stdint.h>
#include <pthread.h>
// Selected key storage only. This is not Android's full bionic_tls or TCB.
#define BIONIC_PTHREAD_KEY_RESERVED_COUNT 2
#define BIONIC_PTHREAD_KEY_COUNT (BIONIC_PTHREAD_KEY_RESERVED_COUNT + PTHREAD_KEYS_MAX)
struct pthread_key_data_t { uintptr_t seq; void* data; };
struct bionic_tls { pthread_key_data_t key_data[BIONIC_PTHREAD_KEY_COUNT]; };
__attribute__((visibility("hidden"))) bionic_tls& __get_bionic_tls();
