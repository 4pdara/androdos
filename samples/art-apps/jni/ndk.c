// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Calls the NDK's system libraries as real apps' native code does; each check returns null, or
// what was wrong (Ndk.java).
#define _GNU_SOURCE
#include <stdbool.h>
#include <android/choreographer.h>
#include <android/file_descriptor_jni.h>
#include <android/hardware_buffer.h>
#include <android/hardware_buffer_jni.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/multinetwork.h>
#include <android/obb.h>
#include <android/performance_hint.h>
#include <android/permission_manager.h>
#include <android/sharedmem.h>
#include <android/sharedmem_jni.h>
#include <android/storage_manager.h>
#include <android/sync.h>
#include <android/trace.h>
#include <arpa/inet.h>
#include <arpa/nameser.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <math.h>
#include <netdb.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/system_properties.h>
#include <time.h>
#include <unistd.h>
// thermal.h names these types as C++ does.
typedef enum AThermalStatus AThermalStatus;
typedef struct AThermalHeadroomThreshold AThermalHeadroomThreshold;
#include <android/thermal.h>
#include "ndk.h"

// YouTube's network library starts a section as it loads. Nobody records a trace here.
CHECK(trace) {
    (void)c;
    if(ATrace_isEnabled())FAIL("tracing is on");
    ATrace_beginSection("section");ATrace_setCounter("counter",7);
    ATrace_beginAsyncSection("async",1);ATrace_endAsyncSection("async",1);
    ATrace_endSection();
    void* android=dlopen("libandroid.so",RTLD_NOW);
    if(!android)FAIL("dlopen: %s",dlerror());
    if(dlsym(android,"ATrace_isEnabled")!=(void*)&ATrace_isEnabled)FAIL("dlsym gives another function");
    if(dlsym(android,"ATrace_noSuchFunction"))FAIL("dlsym gives a function that does not exist");
    return NULL;
}

// Started with --block-ads (docs/ADS.md): an ad server's name does not exist, any other is looked up as before.
CHECK(ads) {
    (void)c;
    const char* const names[]={"googleads.g.doubleclick.net","ads.applovin.com","auction.unityads.unity3d.com"};
    for(int i=0;i<3;++i) {
        struct addrinfo* found=NULL;const int r=getaddrinfo(names[i],"443",NULL,&found);
        if(!r)FAIL("%s was found",names[i]);
        if(gethostbyname(names[i]))FAIL("gethostbyname found %s",names[i]);
        uint8_t answer[4096];int rcode=-1,fd=android_res_nquery(NETWORK_UNSPECIFIED,names[i],ns_c_in,ns_t_a,0);
        if(fd<0)FAIL("query: %d",fd);
        struct pollfd ready={fd,POLLIN,0};if(poll(&ready,1,60000)!=1)FAIL("no answer");
        const int n=android_res_nresult(fd,&rcode,answer,sizeof answer);
        if(n<0 || rcode!=ns_r_nxdomain)FAIL("%s: answer %d rcode %d",names[i],n,rcode);
    }
    struct addrinfo* here=NULL;const int r=getaddrinfo("localhost",NULL,NULL,&here);
    if(r || !here)FAIL("localhost: %d",r);
    freeaddrinfo(here);
    return NULL;
}

// Cronet's resolver queries. Offline the answer is an error or SERVFAIL: its form is what is checked.
CHECK(resolver) {
    (void)c;
    net_handle_t network=1;
    const net_handle_t own=((net_handle_t)100<<32)|0xcafed00d,unknown=((net_handle_t)101<<32)|0xcafed00d;  // ConnectivityManager's; none
    if(android_getprocnetwork(&network) || network!=NETWORK_UNSPECIFIED)FAIL("process network %llx",(unsigned long long)network);
    errno=0;if(android_setprocnetwork(5)!=-1 || errno!=EINVAL)FAIL("bad handle: %d",errno);
    errno=0;if(android_setprocnetwork(unknown)!=-1 || errno!=ENONET)FAIL("unknown network: %d",errno);
    if(android_setprocnetwork(own) || android_getprocnetwork(&network) || network!=own)FAIL("the PC's network: %d",errno);
    if(android_setprocdns(own) || android_setprocdns(NETWORK_UNSPECIFIED))FAIL("the PC's network for DNS: %d",errno);
    if(android_setprocnetwork(NETWORK_UNSPECIFIED))FAIL("default network: %d",errno);
    int ends[2],udp=socket(AF_INET,SOCK_DGRAM,0);if(udp<0 || pipe(ends))FAIL("descriptors: %d",errno);
    if(android_setsocknetwork(NETWORK_UNSPECIFIED,udp) || android_setsocknetwork(own,udp))FAIL("socket: %d",errno);
    if(android_tag_socket(udp,7) || android_untag_socket(udp))FAIL("tag");
    errno=0;if(android_setsocknetwork(NETWORK_UNSPECIFIED,ends[0])!=-1 || errno!=ENOTSOCK)FAIL("pipe: %d",errno);
    close(udp);close(ends[0]);close(ends[1]);
    struct addrinfo* found=NULL;
    int r=android_getaddrinfofornetwork(own,"127.0.0.1",NULL,NULL,&found);
    if(r || !found || ((struct sockaddr_in*)found->ai_addr)->sin_addr.s_addr!=htonl(INADDR_LOOPBACK))FAIL("getaddrinfo %d",r);
    freeaddrinfo(found);
    uint8_t answer[4096];int rcode=-1;
    if((r=android_res_nquery(unknown,"localhost",ns_c_in,ns_t_a,0))!=-ENONET)FAIL("query on an unknown network: %d",r);
    char longest[300];memset(longest,'a',299);longest[299]=0;
    if((r=android_res_nquery(NETWORK_UNSPECIFIED,longest,ns_c_in,ns_t_a,0))!=-EMSGSIZE)FAIL("long name: %d",r);
    int fd=android_res_nsend(NETWORK_UNSPECIFIED,(const uint8_t*)"abc",3,0);
    if(fd<0 || (r=android_res_nresult(fd,&rcode,answer,sizeof answer))!=-EINVAL)FAIL("broken query: %d %d",fd,r);
    const int types[]={ns_t_a,ns_t_aaaa,65};
    for(int i=0;i<3;++i) {
        fd=android_res_nquery(i?NETWORK_UNSPECIFIED:own,"localhost",ns_c_in,types[i],0);
        if(fd<0)FAIL("query: %d",fd);
        struct pollfd ready={fd,POLLIN,0};
        if(poll(&ready,1,60000)!=1)FAIL("no answer");
        r=android_res_nresult(fd,&rcode,answer,sizeof answer);
        if(r>=0 && (r<12+15 || !(answer[2]&0x80) || (answer[3]&15)!=rcode || answer[5]!=1 || memcmp(answer+12,"\011localhost",11)))FAIL("answer %d rcode %d",r,rcode);
        errno=0;if(fcntl(fd,F_GETFD)!=-1)FAIL("the descriptor stays open");
    }
    fd=android_res_nquery(NETWORK_UNSPECIFIED,"localhost",ns_c_in,ns_t_a,0);if(fd<0)FAIL("query: %d",fd);
    android_res_cancel(fd);
    return NULL;
}

static char logged[128];
static void keep_log(const struct __android_log_message* message) {
    snprintf(logged,sizeof logged,"%d %d %s %s",message->buffer_id,message->priority,message->tag,message->message);
}
// The app's own logger, the least priority, libsync over what is no fence, a FileDescriptor's number.
CHECK(log) {
    (void)c;
    __android_log_set_default_tag("ndk");__android_log_set_logger(keep_log);
    int r=__android_log_print(ANDROID_LOG_INFO,"tag","%d %s %.1f",7,"text",1.5);
    const int first=strcmp(logged,"0 4 tag 7 text 1.5");
    __android_log_buf_print(LOG_ID_CRASH,ANDROID_LOG_WARN,NULL,"%s-%d-%d-%d","a",1,2,3);
    const int second=strcmp(logged,"4 5 ndk a-1-2-3");
    __android_log_set_minimum_priority(ANDROID_LOG_ERROR);
    const int refused=__android_log_write(ANDROID_LOG_INFO,"tag","hidden"),loggable=__android_log_is_loggable(ANDROID_LOG_ERROR,"tag",ANDROID_LOG_FATAL);
    const int least=__android_log_set_minimum_priority(ANDROID_LOG_DEFAULT);
    __android_log_set_logger(__android_log_logd_logger);
    if(r!=1 || first)FAIL("print %d",r);
    if(second)FAIL("buf_print %s",logged);
    if(refused!=-EPERM || !loggable || least!=ANDROID_LOG_ERROR)FAIL("priority %d %d %d",refused,loggable,least);
    void* log=dlopen("liblog.so",RTLD_NOW);
    if(!log || dlsym(log,"__android_log_print")!=(void*)&__android_log_print || dlsym(log,"ATrace_isEnabled"))FAIL("dlopen liblog.so");
    int ends[2];if(pipe(ends))FAIL("pipe %d",errno);
    errno=0;r=sync_merge("fence",ends[0],ends[1]);if(r!=-1 || errno!=ENOTTY)FAIL("sync_merge %d %d",r,errno);
    close(ends[0]);close(ends[1]);
    errno=0;if(sync_file_info(ends[0]) || errno!=EBADF)FAIL("sync_file_info %d",errno);
    jobject descriptor=AFileDescriptor_create(env);
    if(!descriptor || AFileDescriptor_getFd(env,descriptor)!=-1)FAIL("AFileDescriptor_create");
    AFileDescriptor_setFd(env,descriptor,77);
    r=AFileDescriptor_getFd(env,descriptor);AFileDescriptor_setFd(env,descriptor,-1);
    if(r!=77)FAIL("AFileDescriptor_getFd %d",r);
    return NULL;
}

static int64_t now_ns(void) {struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000000000LL+t.tv_nsec;}
struct Frames {AChoreographer* choreographer;int count;int64_t time[8];int64_t late,vsync,deadline,shown,period;size_t timelines;bool without;};
static void on_frame(int64_t time,void* data) {
    struct Frames* f=data;f->time[f->count++]=time;const int64_t late=now_ns()-time;if(late>f->late)f->late=late;
    if(f->count<8)AChoreographer_postFrameCallback64(f->choreographer,on_frame,f);
}
static void on_vsync(const AChoreographerFrameCallbackData* data,void* context) {
    struct Frames* f=context;f->vsync=AChoreographerFrameCallbackData_getFrameTimeNanos(data);
    f->timelines=AChoreographerFrameCallbackData_getFrameTimelinesLength(data);
    const size_t i=AChoreographerFrameCallbackData_getPreferredFrameTimelineIndex(data);
    f->deadline=AChoreographerFrameCallbackData_getFrameTimelineDeadlineNanos(data,i);
    f->shown=AChoreographerFrameCallbackData_getFrameTimelineExpectedPresentationTimeNanos(data,i);
}
static void on_rate(int64_t period,void* data) {((struct Frames*)data)->period=period;}
static void* frame_thread(void* data) {
    struct Frames* f=data;
    f->without=AChoreographer_getInstance()==NULL;
    ALooper_prepare(0);f->choreographer=AChoreographer_getInstance();if(!f->choreographer)return NULL;
    AChoreographer_registerRefreshRateCallback(f->choreographer,on_rate,f);
    AChoreographer_postFrameCallback64(f->choreographer,on_frame,f);
    AChoreographer_postVsyncCallback(f->choreographer,on_vsync,f);
    const int64_t end=now_ns()+20000000000LL;
    while((f->count<8 || !f->vsync || !f->period) && now_ns()<end)ALooper_pollOnce(1000,NULL,NULL,NULL);
    AChoreographer_unregisterRefreshRateCallback(f->choreographer,on_rate,f);
    return NULL;
}
// Frame callbacks on a native Looper: one a tick, with the ticks' own times (Flutter draws so).
CHECK(choreographer) {
    (void)c;
    struct Frames f;memset(&f,0,sizeof f);pthread_t thread;
    if(pthread_create(&thread,NULL,frame_thread,&f))FAIL("thread");
    pthread_join(thread,NULL);
    if(!f.without)FAIL("a choreographer without a Looper");
    if(!f.choreographer || f.count!=8)FAIL("%d frames",f.count);
    if(f.period<=0 || f.period>100000000)FAIL("period %lld",(long long)f.period);
    for(int i=1;i<8;++i)if(f.time[i]<=f.time[i-1] || (f.time[i]-f.time[i-1])%f.period)FAIL("frame %d after %lld ns",i,(long long)(f.time[i]-f.time[i-1]));
    if(f.late<0 || f.late>5000000000LL)FAIL("late %lld",(long long)f.late);
    if(f.timelines<1 || f.deadline<=f.vsync || f.shown<=f.deadline)FAIL("timeline %lld %lld",(long long)(f.deadline-f.vsync),(long long)(f.shown-f.vsync));
    return NULL;
}

static sem_t told;static int told_status;
static void on_thermal(void* data,AThermalStatus status) {(void)data;told_status=status;sem_post(&told);}
static void on_obb(const char* name,int32_t state,void* data) {(void)name;(void)data;told_status=state;sem_post(&told);}
static bool wait_told(void) {struct timespec t;clock_gettime(CLOCK_REALTIME,&t);t.tv_sec+=30;return !sem_timedwait(&told,&t);}
// The services a device answers for: no heat, no performance hints, the app's permissions, no OBB.
CHECK(services) {
    (void)c;sem_init(&told,0,0);
    AThermalManager* thermal=AThermal_acquireManager();
    if(!thermal || AThermal_getCurrentThermalStatus(thermal)!=ATHERMAL_STATUS_NONE)FAIL("thermal status");
    told_status=-9;
    if(AThermal_registerThermalStatusListener(thermal,on_thermal,NULL) || !wait_told() || told_status!=ATHERMAL_STATUS_NONE)FAIL("thermal listener %d",told_status);
    if(AThermal_registerThermalStatusListener(thermal,on_thermal,NULL)!=EINVAL)FAIL("thermal listener twice");
    if(AThermal_unregisterThermalStatusListener(thermal,on_thermal,NULL) || AThermal_unregisterThermalStatusListener(thermal,on_thermal,NULL)!=EINVAL)FAIL("thermal unregister");
    if(!isnan(AThermal_getThermalHeadroom(thermal,0)))FAIL("headroom");
    AThermal_releaseManager(thermal);
    if(APerformanceHint_getManager())FAIL("performance hints");
    int32_t result=9;
    if(APermissionManager_checkPermission("android.permission.INTERNET",getpid(),getuid(),&result)!=PERMISSION_MANAGER_STATUS_OK || result!=PERMISSION_MANAGER_PERMISSION_GRANTED)FAIL("INTERNET %d",result);
    if(APermissionManager_checkPermission("android.permission.REBOOT",getpid(),getuid(),&result)!=PERMISSION_MANAGER_STATUS_OK || result!=PERMISSION_MANAGER_PERMISSION_DENIED)FAIL("REBOOT %d",result);
    AStorageManager* storage=AStorageManager_new();if(!storage)FAIL("storage");
    if(AStorageManager_isObbMounted(storage,"/sdcard/main.obb") || AStorageManager_getMountedObbPath(storage,"/sdcard/main.obb"))FAIL("mounted");
    AStorageManager_unmountObb(storage,"/sdcard/main.obb",0,on_obb,NULL);
    if(!wait_told() || told_status!=AOBB_STATE_ERROR_NOT_MOUNTED)FAIL("unmount %d",told_status);
    AStorageManager_delete(storage);
    if(AObbScanner_getObbInfo("/proc/self/maps"))FAIL("OBB of another file");
    return NULL;
}

// memory: a SharedMemory of 8192 bytes whose first bytes are "java".
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_memory(JNIEnv* env,jclass c,jobject memory) {
    (void)c;
    if(ASharedMemory_create("none",0)!=-EINVAL)FAIL("size 0");
    int fd=ASharedMemory_create("ndk",100000);if(fd<0)FAIL("create %d",errno);
    if(ASharedMemory_getSize(fd)!=100000)FAIL("size %zu",ASharedMemory_getSize(fd));
    if(fcntl(fd,1034)!=6)FAIL("seals %d",fcntl(fd,1034));  // F_GET_SEALS: the size is sealed
    char* writer=mmap(NULL,100000,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);if(writer==MAP_FAILED)FAIL("map %d",errno);
    memset(writer,0x5a,100000);
    if(ASharedMemory_setProt(fd,PROT_READ))FAIL("setProt %d",errno);
    if(fcntl(fd,1034)!=22)FAIL("seals after setProt %d",fcntl(fd,1034));  // and F_SEAL_FUTURE_WRITE
    errno=0;if(mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0)!=MAP_FAILED || errno!=EPERM)FAIL("writable after setProt: %d",errno);
    errno=0;if(ASharedMemory_setProt(fd,PROT_READ|PROT_WRITE)!=-1 || errno!=EINVAL)FAIL("writing given back: %d",errno);
    const char* reader=mmap(NULL,100000,PROT_READ,MAP_SHARED,fd,0);
    if(reader==MAP_FAILED || reader[0]!=0x5a || reader[99999]!=0x5a)FAIL("second map");
    writer[70000]=1;if(reader[70000]!=1)FAIL("the maps differ");
    munmap((void*)reader,100000);munmap(writer,100000);close(fd);
    if(ASharedMemory_getSize(fd))FAIL("size of a closed descriptor");
    fd=ASharedMemory_dupFromJava(env,memory);if(fd<0)FAIL("dupFromJava %d",errno);
    if(ASharedMemory_getSize(fd)!=8192)FAIL("Java's size %zu",ASharedMemory_getSize(fd));
    writer=mmap(NULL,8192,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);if(writer==MAP_FAILED)FAIL("Java's map %d",errno);
    const bool right=!memcmp(writer,"java",4);memcpy(writer+4096,"native",6);munmap(writer,8192);close(fd);
    if(!right)FAIL("Java's bytes");
    fd=memfd_create("memory",MFD_CLOEXEC);if(fd<0 || ftruncate(fd,5000) || write(fd,"abc",3)!=3 || lseek(fd,0,SEEK_END)!=5000)FAIL("memfd %d",errno);
    close(fd);return NULL;
}

// buffer: a HardwareBuffer of 5x3 RGBA pixels for the processor.
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_buffer(JNIEnv* env,jclass c,jobject buffer) {
    (void)c;
    AHardwareBuffer_Desc d={.width=5,.height=3,.layers=1,.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,
        .usage=AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN|AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN},found;
    AHardwareBuffer* b=NULL;
    if(!AHardwareBuffer_isSupported(&d))FAIL("not supported");
    int r=AHardwareBuffer_allocate(&d,&b);if(r || !b)FAIL("allocate %d",r);
    AHardwareBuffer_describe(b,&found);
    if(found.width!=5 || found.height!=3 || found.stride<5 || found.format!=d.format || found.usage!=d.usage)FAIL("describe %ux%u stride %u",found.width,found.height,found.stride);
    uint8_t* pixels=NULL;
    if((r=AHardwareBuffer_lock(b,AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN,-1,NULL,(void**)&pixels)) || !pixels)FAIL("lock %d",r);
    for(uint32_t y=0;y<3;++y)for(uint32_t x=0;x<20;++x)pixels[y*found.stride*4+x]=(uint8_t)(y*20+x);
    int32_t fence=5;if(AHardwareBuffer_unlock(b,&fence) || fence!=-1)FAIL("unlock %d",fence);
    // To another owner over a socket: the same memory.
    int ends[2];if(socketpair(AF_UNIX,SOCK_STREAM,0,ends))FAIL("socketpair %d",errno);
    AHardwareBuffer* other=NULL;
    if((r=AHardwareBuffer_sendHandleToUnixSocket(b,ends[0])))FAIL("send %d",r);
    if((r=AHardwareBuffer_recvHandleFromUnixSocket(ends[1],&other)) || !other)FAIL("receive %d",r);
    close(ends[0]);close(ends[1]);
    uint64_t first=0,second=0;AHardwareBuffer_getId(b,&first);AHardwareBuffer_getId(other,&second);
    AHardwareBuffer_release(b);
    AHardwareBuffer_Planes planes;
    if((r=AHardwareBuffer_lockPlanes(other,AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN,-1,NULL,&planes)) || planes.planeCount!=1 || planes.planes[0].rowStride!=found.stride*4)FAIL("lockPlanes %d",r);
    r=((uint8_t*)planes.planes[0].data)[2*planes.planes[0].rowStride+19];
    AHardwareBuffer_unlock(other,NULL);AHardwareBuffer_release(other);
    if(r!=59 || !first || first!=second)FAIL("the received pixels: %d",r);
    d.usage|=AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE;b=NULL;
    if(AHardwareBuffer_isSupported(&d)!=!AHardwareBuffer_allocate(&d,&b))FAIL("a GPU buffer: support and allocation differ");
    if(b)AHardwareBuffer_release(b);
    b=AHardwareBuffer_fromHardwareBuffer(env,buffer);if(!b)FAIL("fromHardwareBuffer");
    AHardwareBuffer_describe(b,&found);if(found.width!=5 || found.height!=3)FAIL("Java's buffer %ux%u",found.width,found.height);
    jobject again=AHardwareBuffer_toHardwareBuffer(env,b);if(!again)FAIL("toHardwareBuffer");
    const jclass type=(*env)->GetObjectClass(env,again);
    r=(*env)->CallIntMethod(env,again,(*env)->GetMethodID(env,type,"getHeight","()I"));
    (*env)->CallVoidMethod(env,again,(*env)->GetMethodID(env,type,"close","()V"));
    if(r!=3)FAIL("Java's second buffer %d",r);
    return NULL;
}

// stop_threads: every thread stopped by a signal, as a garbage collector does it.
#include "../../native/stop_threads.h"
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_stopThreads(JNIEnv* env,jclass c) {
    (void)c;const char* wrong=stop_threads();return wrong[0]?(*env)->NewStringUTF(env,wrong):NULL;
}

// own_pages: a library that replaces its own pages, as packed ones do.
#include "../../native/own_pages.h"
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_ownPages(JNIEnv* env,jclass c) {
    (void)c;const char* wrong=own_pages();return wrong[0]?(*env)->NewStringUTF(env,wrong):NULL;
}

// reserved_address: a library loaded into address space the app reserved, as browsers do.
#include "../../native/reserved_address.h"
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_reservedAddress(JNIEnv* env,jclass c) {
    (void)c;const char* wrong=reserved_address();return wrong[0]?(*env)->NewStringUTF(env,wrong):NULL;
}

// Sites.java: whether a name is found, by the three ways that native code has.
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_lookup(JNIEnv* env,jclass c,jstring name) {
    (void)c;char asked[256]={0},said[128];
    const char* text=(*env)->GetStringUTFChars(env,name,NULL);strncpy(asked,text,sizeof asked-1);(*env)->ReleaseStringUTFChars(env,name,text);
    struct addrinfo* found=NULL;const int r=getaddrinfo(asked,"443",NULL,&found);if(!r)freeaddrinfo(found);
    const int host=gethostbyname(asked)!=NULL;
    uint8_t answer[4096];int rcode=-1,n=-1;const int fd=android_res_nquery(NETWORK_UNSPECIFIED,asked,ns_c_in,ns_t_a,0);
    if(fd>=0){struct pollfd ready={fd,POLLIN,0};if(poll(&ready,1,60000)==1)n=android_res_nresult(fd,&rcode,answer,sizeof answer);}
    if(!r && host && n>0 && rcode==ns_r_noerror)return NULL;
    snprintf(said,sizeof said,"%s getaddrinfo %d gethostbyname %d query %d",r && !host && rcode==ns_r_nxdomain?"not found":"unclear",r,host,rcode);
    return (*env)->NewStringUTF(env,said);
}

// seals: a memory file that is sealed, as Chromium's shared memory is.
#include "../../native/seals.h"
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_seals(JNIEnv* env,jclass c) {
    (void)c;const char* wrong=seals();return wrong[0]?(*env)->NewStringUTF(env,wrong):NULL;
}

// environment: what Java's Os.setenv set, and a variable for Os.getenv.
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_environment(JNIEnv* env,jclass c) {
    (void)c;const char* set=getenv("ANDRODOS_FROM_JAVA");
    if(!set || strcmp(set,"one"))return (*env)->NewStringUTF(env,set?set:"getenv: nothing");
    return setenv("ANDRODOS_FROM_NATIVE","two",1)?(*env)->NewStringUTF(env,"setenv"):NULL;
}

// java_threads: threads that Java started, stopped as above, and what runs at their end.
#include "../../native/java_threads.h"
#include "../../native/file_times.h"
#define TEXT_OR_NULL(what) const char* wrong=(what);return wrong[0]?(*env)->NewStringUTF(env,wrong):NULL
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_prepareJavaThreads(JNIEnv* env,jclass c){(void)c;TEXT_OR_NULL(jt_prepare());}
JNIEXPORT void JNICALL Java_com_androdos_appsfixture_Ndk_javaThread(JNIEnv* env,jclass c,jint i){(void)env;(void)c;jt_thread(i);}
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_stopJavaThreads(JNIEnv* env,jclass c){(void)c;TEXT_OR_NULL(jt_stop());}
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_javaThreadsEnded(JNIEnv* env,jclass c){(void)c;TEXT_OR_NULL(jt_ended());}

// thread_ends: threads of the app's own that Java knows, however they leave it.
#include "../../native/thread_ends.h"
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_threadEnds(JNIEnv* env,jclass c) {
    (void)c;JavaVM* vm=NULL;if((*env)->GetJavaVM(env,&vm)!=JNI_OK)FAIL("GetJavaVM");
    const char* wrong=thread_ends(vm);return wrong[0]?(*env)->NewStringUTF(env,wrong):NULL;
}

// java_file: the number of a file that Java opened is the same file here. The first four bytes after 100 are for Java.
static jstring file_wrong(JNIEnv* env,const char* what){char text[120];snprintf(text,sizeof text,"%s: %d",what,errno);return (*env)->NewStringUTF(env,text);}
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_useFile(JNIEnv* env,jclass c,jint fd) {
    (void)c;struct stat status;char path[64],target[300];
    if(ftruncate(fd,4096)!=0)return file_wrong(env,"ftruncate");
    if(fstat(fd,&status)!=0 || status.st_size!=4096 || !S_ISREG(status.st_mode))return file_wrong(env,"fstat");
    if((fcntl(fd,F_GETFL)&O_ACCMODE)!=O_RDWR)return file_wrong(env,"F_GETFL");
    char* mapped=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    if(mapped==MAP_FAILED)return file_wrong(env,"mmap");
    memcpy(mapped+100,"java",4);
    if(munmap(mapped,4096)!=0)return file_wrong(env,"munmap");
    const int other=dup(fd);
    if(other<0 || pread(other,target,4,100)!=4 || memcmp(target,"java",4)!=0)return file_wrong(env,"dup");
    if(lseek(other,100,SEEK_SET)!=100 || close(other)!=0)return file_wrong(env,"lseek");
    snprintf(path,sizeof path,"/proc/self/fd/%d",fd);
    const ssize_t length=readlink(path,target,sizeof target-1);
    if(length<=0)return file_wrong(env,"readlink");
    target[length]=0;
    if(!strstr(target,"/java file.bin"))return (*env)->NewStringUTF(env,target);
    strcpy(strrchr(target,'/'),"/times.bin");
    const char* times=file_times(target);if(times[0])return (*env)->NewStringUTF(env,times);
    char version[92]="";
    if(__system_property_get("ro.build.display.id",version)<=0)return file_wrong(env,"no ro.build.display.id");
    return NULL;
}
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_closeFile(JNIEnv* env,jclass c,jint fd) {
    (void)c;char byte;
    if((fcntl(fd,F_GETFL)&O_ACCMODE)!=O_RDONLY || read(fd,&byte,1)!=1)return file_wrong(env,"read only");
    if(close(fd)!=0)return file_wrong(env,"close");
    if(read(fd,&byte,1)!=-1 || errno!=EBADF)return file_wrong(env,"read after close");
    if(close(fd)!=-1 || errno!=EBADF)return file_wrong(env,"second close");
    return NULL;
}

// critical: native methods that get their Java arguments alone.
JNIEXPORT jlong JNICALL Java_com_androdos_appsfixture_Ndk_found(jlong first,jlong second){return first*3+second;}
static jlong registered(jlong first,jint second,jdouble third){return first+2LL*second+(jlong)(third*2);}
static jint nothing(void){return 7;}
JNIEXPORT jboolean JNICALL Java_com_androdos_appsfixture_Ndk_register(JNIEnv* env,jclass c) {
    const JNINativeMethod methods[]={{"registered","(JID)J",(void*)registered},{"nothing","()I",(void*)nothing}};
    return (*env)->RegisterNatives(env,c,methods,2)==JNI_OK;
}

// Reads events until nothing new comes for half a second, as "mask:name " pairs.
static void watched(int fd,char* text,size_t room) {
    size_t used=0;text[0]=0;
    char buffer[4096] __attribute__((aligned(8)));
    for(;;) {
        struct pollfd wait={fd,POLLIN,0};
        if(poll(&wait,1,500)<1)return;
        ssize_t n=read(fd,buffer,sizeof buffer);
        if(n<=0){snprintf(text+used,room-used,"read %zd %d",n,errno);return;}
        for(ssize_t at=0;at<n;) {
            const struct inotify_event* e=(const struct inotify_event*)(buffer+at);
            int k=snprintf(text+used,room-used,"%x:%s ",e->mask,e->len?e->name:"-");
            if(k<0 || (size_t)k>=room-used)return;
            used+=(size_t)k;at+=(ssize_t)(sizeof *e+e->len);
        }
    }
}

// Flutter's Directory.watch (Otzaria) watches folders so.
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_watch(JNIEnv* env,jclass c,jstring folder) {
    (void)c;
    char dir[512],a[600],b[600],sub[600],text[1024];
    const char* chars=(*env)->GetStringUTFChars(env,folder,NULL);
    snprintf(dir,sizeof dir,"%s",chars);(*env)->ReleaseStringUTFChars(env,folder,chars);
    snprintf(a,sizeof a,"%s/one",dir);snprintf(b,sizeof b,"%s/\xd7\xa9\xd7\xaa\xd7\x99\xd7\x9d",dir);snprintf(sub,sizeof sub,"%s/sub",dir);
    unlink(a);unlink(b);rmdir(sub);
    int fd=inotify_init1(IN_CLOEXEC|IN_NONBLOCK);
    if(fd<0)FAIL("inotify_init1: %d",errno);
    if(read(fd,text,sizeof text)!=-1 || errno!=EAGAIN)FAIL("an empty queue: %d",errno);
    if(inotify_add_watch(fd,a,IN_ALL_EVENTS)!=-1 || errno!=ENOENT)FAIL("a missing file: %d",errno);
    const uint32_t mask=IN_CREATE|IN_DELETE|IN_CLOSE_WRITE|IN_MOVE;
    int wd=inotify_add_watch(fd,dir,mask|IN_ONLYDIR);
    if(wd<0)FAIL("inotify_add_watch: %d",errno);
    if(inotify_add_watch(fd,dir,mask)!=wd)FAIL("the same folder has another number");
    int file=open(a,O_CREAT|O_WRONLY|O_CLOEXEC,0600);
    if(file<0 || write(file,"text",4)!=4)FAIL("write: %d",errno);
    close(file);
    // It wakes an epoll loop.
    int loop=epoll_create1(EPOLL_CLOEXEC);struct epoll_event event={EPOLLIN,{.u64=1}};
    if(epoll_ctl(loop,EPOLL_CTL_ADD,fd,&event) || epoll_wait(loop,&event,1,5000)!=1)FAIL("epoll: %d",errno);
    close(loop);
    watched(fd,text,sizeof text);
    if(strncmp(text,"100:one 8:one ",14))FAIL("a new file: %s",text);
    if(rename(a,b))FAIL("rename: %d",errno);
    watched(fd,text,sizeof text);
    if(strncmp(text,"40:one 80:\xd7\xa9\xd7\xaa\xd7\x99\xd7\x9d ",19))FAIL("renamed: %s",text);
    if(mkdir(sub,0700) || rmdir(sub))FAIL("mkdir: %d",errno);
    watched(fd,text,sizeof text);
    if(strncmp(text,"40000100:sub ",13) && strncmp(text,"100:sub ",8))FAIL("a folder: %s",text);
    if(!strstr(text,"200:sub "))FAIL("a removed folder: %s",text);
    unlink(b);
    watched(fd,text,sizeof text);
    if(!strstr(text,"200:\xd7\xa9\xd7\xaa\xd7\x99\xd7\x9d "))FAIL("deleted: %s",text);
    if(inotify_rm_watch(fd,wd))FAIL("inotify_rm_watch: %d",errno);
    watched(fd,text,sizeof text);
    if(!strstr(text,"8000:- "))FAIL("no longer watched: %s",text);
    if(inotify_rm_watch(fd,wd)!=-1 || errno!=EINVAL)FAIL("removed twice: %d",errno);
    if(close(fd))FAIL("close: %d",errno);
    return NULL;
}
