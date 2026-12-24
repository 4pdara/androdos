// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// samples/native/java_threads.h for the probe (elf-libc-probe java-threads), whose threads are Windows' own, as Java's are.
#define _GNU_SOURCE
#include "../../samples/native/java_threads.h"
const char* threads_prepare(void){return jt_prepare();}
void threads_run(int i){jt_thread(i);}
const char* threads_stop(void){return jt_stop();}
const char* threads_ended(void){return jt_ended();}
const char* threads_native(void){return stop_threads();}
