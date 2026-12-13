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
// Milestone 3: libmedia's MediaPlayer keeps an IPv4 retransmit endpoint (a
// struct sockaddr_in member; MediaPlayer.setRetransmitEndpoint, a hidden API
// for Wi-Fi display). The address types are MinGW's own (the header Winsock
// itself includes, under its include guard, so a unit may still include
// Winsock), and inet_aton, which Winsock lacks, parses the dotted form as
// bionic's does for the four-part form.
#include <psdk_inc/_ip_types.h>
#ifndef AF_INET
#define AF_INET 2
#endif
static inline int inet_aton(const char* text, struct in_addr* address) {
    uint32_t parts[4];
    int count = 0;
    const char* at = text;
    while (count < 4) {
        if (*at < '0' || *at > '9') return 0;
        uint32_t value = 0;
        while (*at >= '0' && *at <= '9') {
            value = value * 10 + (uint32_t)(*at++ - '0');
            if (value > 255) return 0;
        }
        parts[count++] = value;
        if (count < 4) {
            if (*at != '.') return 0;
            ++at;
        }
    }
    if (*at != '\0') return 0;
    address->s_addr = htonl((parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3]);
    return 1;
}
