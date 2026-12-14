// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows stand-in for the Linux UAPI <linux/filter.h> parts the original
// framework-connectivity JNI uses (classic BPF socket filters: structure and
// statement layout as in the kernel's UAPI header). Windows sockets have no
// socket filters: SO_ATTACH_FILTER fails (connectivity_host.cpp).
#pragma once
#include <stdint.h>
struct sock_filter {uint16_t code;uint8_t jt;uint8_t jf;uint32_t k;};
struct sock_fprog {unsigned short len;struct sock_filter* filter;};
#define BPF_STMT(code, k) { (unsigned short)(code), 0, 0, k }
#define BPF_RET 0x06
#define BPF_K 0x00
#define SO_ATTACH_FILTER 26
#define SO_DETACH_FILTER 27
