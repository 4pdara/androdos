// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows stand-in for the Connectivity module's bpf_headers <bpf/BpfClassic.h>
// as the original framework-connectivity JNI uses it: BPF_REJECT, the
// classic-BPF statement that drops every packet (as in the original header).
#pragma once
#include <linux/filter.h>
#define BPF_REJECT BPF_STMT(BPF_RET | BPF_K, 0)
