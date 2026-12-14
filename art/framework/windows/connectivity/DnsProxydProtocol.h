// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows stand-in for packages/modules/DnsResolver's DnsProxydProtocol.h as
// the original framework-connectivity JNI includes it (for
// NETID_USE_LOCAL_NAMESERVERS; the same value).
#pragma once
#define NETID_USE_LOCAL_NAMESERVERS 0x80000000
