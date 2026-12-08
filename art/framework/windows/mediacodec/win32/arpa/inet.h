#pragma once
// <arpa/inet.h> byte order conversions (bionic); x86-64 is little endian.
// Without Winsock: these units only convert byte order.
#include <stdint.h>
#ifndef htonl
static inline uint32_t htonl(uint32_t v) { return __builtin_bswap32(v); }
static inline uint32_t ntohl(uint32_t v) { return __builtin_bswap32(v); }
static inline uint16_t htons(uint16_t v) { return __builtin_bswap16(v); }
static inline uint16_t ntohs(uint16_t v) { return __builtin_bswap16(v); }
#endif
