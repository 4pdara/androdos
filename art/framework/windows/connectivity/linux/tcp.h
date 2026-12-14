// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Windows stand-in for the Linux UAPI <linux/tcp.h> parts the original
// framework-connectivity JNI uses: TCP_REPAIR_WINDOW and TCP_INFO (option
// numbers and the fields it reads, as in the kernel's UAPI header). Windows
// has no TCP repair mode: the options fail (connectivity_host.cpp).
#pragma once
#include <stdint.h>
#define TCP_INFO 11
#define TCP_REPAIR_WINDOW 29
struct tcp_repair_window {uint32_t snd_wl1;uint32_t snd_wnd;uint32_t max_window;uint32_t rcv_wnd;uint32_t rcv_wup;};
struct tcp_info {
    uint8_t tcpi_state,tcpi_ca_state,tcpi_retransmits,tcpi_probes,tcpi_backoff,tcpi_options;
    uint8_t tcpi_snd_wscale:4,tcpi_rcv_wscale:4;
    uint8_t tcpi_delivery_rate_app_limited:1,tcpi_fastopen_client_fail:2;
    uint32_t tcpi_rto,tcpi_ato,tcpi_snd_mss,tcpi_rcv_mss;
    uint32_t tcpi_unacked,tcpi_sacked,tcpi_lost,tcpi_retrans,tcpi_fackets;
    uint32_t tcpi_last_data_sent,tcpi_last_ack_sent,tcpi_last_data_recv,tcpi_last_ack_recv;
    uint32_t tcpi_pmtu,tcpi_rcv_ssthresh,tcpi_rtt,tcpi_rttvar,tcpi_snd_ssthresh,tcpi_snd_cwnd,tcpi_advmss,tcpi_reordering;
};
