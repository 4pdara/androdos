// SPDX-License-Identifier: Apache-2.0
// Runs the fixture's C library suite (samples/art-resource/jni/fixturelibc.c)
// outside the app: dlopen the fixture library, call fixture_libc_text(dir) and
// print its result line and full text (or another suite's: the symbol given as
// the third argument, e.g. fixture_sys_text). Used by scripts/bionic-libc-compare.py
// under Google's linker64 and libc.so (and ours) on Linux. Like an app process
// on Android, it works from "/".
#include <dlfcn.h>
#include <stdio.h>
#include <unistd.h>
int main(int argc,char** argv) {
    if(argc!=3 && argc!=4){fprintf(stderr,"usage: %s LIBRARY DIRECTORY [SYMBOL]\n",argv[0]);return 2;}
    if(chdir("/")!=0){perror("chdir");return 1;}
    void* library=dlopen(argv[1],RTLD_NOW);
    if(!library){fprintf(stderr,"dlopen: %s\n",dlerror());return 1;}
    char* (*suite)(const char*,char**)=(char* (*)(const char*,char**))dlsym(library,argc==4?argv[3]:"fixture_libc_text");
    if(!suite){fprintf(stderr,"dlsym: %s\n",dlerror());return 1;}
    char* result=NULL;char* full=suite(argv[2],&result);
    printf("RESULT %s\n%s",result,full?full:"");
    return 0;
}
