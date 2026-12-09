// SPDX-License-Identifier: Apache-2.0
// A4 fixture (art/windows/NDK-HOST.md, "Native gaps", ELF TLS): thread-local
// variables in an app library (PT_TLS), as the NDK compiles them for x86_64 at
// API 29 and later: general-dynamic for exported variables and local-dynamic
// for static ones, both through libc's __tls_get_addr (bionic's x86_64 linker
// has no TLSDESC). Each thread must see the initial values (.tdata and .tbss),
// its own copies, and the alignment the segment asks for; a thread that exits
// leaves the others' values alone. The result text is exact and the same on
// any correct Android 16 x86_64 system (CI runs it under Google's linker64).
#include <jni.h>
#include <inttypes.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__attribute__((visibility("default"))) __thread int tls_counter = 42;        // general dynamic (.tdata)
__attribute__((visibility("default"))) __thread char tls_name[24] = "initial";
static __thread long tls_sum;                                                  // local dynamic (.tbss)
static __thread _Alignas(64) unsigned char tls_aligned[64];
static __thread uintptr_t tls_self;

struct worker {int index,initial_ok,final_counter,aligned;long sum;char name[24];uintptr_t self;};
static pthread_barrier_t all_alive;  // every worker's block exists at the same time (distinct addresses)

static void* run(void* argument) {
    struct worker* w=argument;
    w->initial_ok=tls_counter==42 && strcmp(tls_name,"initial")==0 && tls_sum==0 && tls_aligned[0]==0 && tls_self==0;
    w->aligned=((uintptr_t)tls_aligned&63)==0;
    tls_self=(uintptr_t)&tls_counter;
    for(int i=0;i<1000;++i){tls_counter+=w->index+1;tls_sum+=i*(w->index+1);tls_aligned[i%64]^=(unsigned char)i;}
    snprintf(tls_name,sizeof tls_name,"worker-%d",w->index);
    w->final_counter=tls_counter;w->sum=tls_sum;strcpy(w->name,tls_name);w->self=tls_self;
    pthread_barrier_wait(&all_alive);
    return NULL;
}

static char* run_suite(void) {
    char* out=malloc(1024);
    int main_initial=tls_counter==42 && strcmp(tls_name,"initial")==0 && tls_sum==0;
    tls_counter=7;tls_sum=-1;strcpy(tls_name,"caller");
    struct worker w[4];pthread_t t[4];pthread_barrier_init(&all_alive,NULL,4);
    for(int i=0;i<4;++i){memset(&w[i],0,sizeof w[i]);w[i].index=i;pthread_create(&t[i],NULL,run,&w[i]);}
    for(int i=0;i<4;++i)pthread_join(t[i],NULL);
    pthread_barrier_destroy(&all_alive);
    int distinct=1;for(int i=0;i<4;++i)for(int j=i+1;j<4;++j)distinct&=w[i].self!=w[j].self;
    char lines[512]="";
    for(int i=0;i<4;++i){char one[96];snprintf(one,sizeof one,"%s%d:%d:%ld:%s",i?",":"",w[i].initial_ok,w[i].final_counter,w[i].sum,w[i].name);strcat(lines,one);}
    snprintf(out,1024,"main_initial=%d workers=%s aligned=%d%d%d%d distinct=%d caller_kept=%d,%ld,%s",
             main_initial,lines,w[0].aligned,w[1].aligned,w[2].aligned,w[3].aligned,distinct&&w[0].self!=(uintptr_t)&tls_counter,tls_counter,tls_sum,tls_name);
    // The caller's values back, for a later run on the same thread.
    tls_counter=42;tls_sum=0;strcpy(tls_name,"initial");
    return out;
}
// The runner interface of the other suites (scripts/bionic-libc-compare.py, the Windows probe).
__attribute__((visibility("default"))) char* fixture_tls_text(const char* dir,char** result) {
    (void)dir;*result=run_suite();
    char* full=malloc(strlen(*result)+2);strcpy(full,*result);strcat(full,"\n");return full;
}

JNIEXPORT jstring JNICALL
Java_com_androdos_resourcefixture_ResourceActivity_nativeTls(JNIEnv* env,jclass type) {
    (void)type;char* r=run_suite();jstring out=(*env)->NewStringUTF(env,r);free(r);return out;
}
