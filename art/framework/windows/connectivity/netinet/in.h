// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows stand-in for what the original framework-connectivity JNI takes
// from bionic's <netinet/in.h> (and <sys/socket.h> through it): the socket
// option levels and numbers it names (Linux values: the Java side passes
// Linux constants) and setsockopt/getsockopt on a libcore descriptor. The
// descriptors are libcore's (the engine's socket table), not Winsock's, so
// these are connectivity_host.cpp's, by other names.
#pragma once
#include <errno.h>
#include <stdint.h>
typedef unsigned int socklen_t;
#define SOL_SOCKET 1
#define SO_COOKIE 57
#define IPPROTO_TCP 6
int androdos_connectivity_setsockopt(int fd, int level, int option, const void* value, socklen_t length);
int androdos_connectivity_getsockopt(int fd, int level, int option, void* value, socklen_t* length);
#define setsockopt androdos_connectivity_setsockopt
#define getsockopt androdos_connectivity_getsockopt
