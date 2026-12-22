// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// A library that keeps code encrypted in its own executable section and decrypts it there before
// it runs, as packed libraries of real apps do. packed.S (written by apps-fixture.py) holds random
// bytes with the encrypted code (payload.c) in the middle; some of them look like system calls.
#include <jni.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/mman.h>
#include <unistd.h>
extern unsigned char packed_start[],packed_code[],packed_code_end[],packed_end[];
extern const uint32_t packed_sum,packed_key;
static uint32_t sum(void){uint32_t s=1;for(const unsigned char* p=packed_start;p<packed_end;++p)s=s*31+*p;return s;}
static void turn(void){uint32_t k=packed_key;for(unsigned char* p=packed_code;p<packed_code_end;++p){k=k*1103515245u+12345u;*p^=(unsigned char)(k>>16);}}
static int protect(int prot) {
    const uintptr_t from=(uintptr_t)packed_start&~(uintptr_t)4095,to=((uintptr_t)packed_end+4095)&~(uintptr_t)4095;
    return mprotect((void*)from,to-from,prot);
}
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Packed_run(JNIEnv* env,jclass c) {
    (void)c;char out[256];int n=0;const long want=(long)getpid()*1000;
    long (*code)(long)=(long (*)(long))(void*)packed_code;
#define SAY(...) n+=snprintf(out+n,sizeof out-(size_t)n,__VA_ARGS__)
    SAY("%s",sum()==packed_sum?"untouched":"CHANGED");                          // read while executable
    SAY(" %d",protect(PROT_READ|PROT_WRITE|PROT_EXEC));
    SAY(" %s",sum()==packed_sum?"same":"DIFFERENT");turn();
    for(int i=0;i<3;++i)SAY(" %ld",code(i)-want);                                // writable and executable
    turn();SAY(" %s",sum()==packed_sum?"back":"DAMAGED");turn();                 // written again after it ran
    SAY(" %ld",code(7)-want);
    SAY(" %d",protect(PROT_READ|PROT_WRITE));turn();SAY(" %s",sum()==packed_sum?"back":"DAMAGED");turn();
    SAY(" %d %ld",protect(PROT_READ|PROT_EXEC),code(8)-want);                    // executable only
    return (*env)->NewStringUTF(env,out);
}
