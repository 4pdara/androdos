// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// The NDK from 32-bit ARM code, over the stand-ins of ndk_host.cpp, whose memory and objects all lie
// above 4 GB. The text it returns is compared there.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <GLES2/gl2ext.h>
#include <SLES/OpenSLES.h>
#include <SLES/OpenSLES_Android.h>
#include <SLES/OpenSLES_AndroidConfiguration.h>
#include <android/asset_manager.h>
#include <android/looper.h>
#include <android/native_window.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static char text[8192];
static size_t used;
#define SAY(...) (used+=(size_t)snprintf(text+used,sizeof text-used,__VA_ARGS__))

static void debug(GLenum source,GLenum type,GLuint id,GLenum severity,GLsizei length,const GLchar* message,const void* user) {
    SAY("debug %x %x %u %x %d %s %s\n",source,type,id,severity,length,message,(const char*)user);
}
static int looked;
static int on_descriptor(int fd,int events,void* data){looked+=fd>=0 && events==1 && data==&looked;return 1;}

static void graphics(void) {
    EGLDisplay display=eglGetDisplay(EGL_DEFAULT_DISPLAY);EGLint major=0,minor=0,count=0;const EGLint want[]={EGL_RED_SIZE,8,EGL_NONE};EGLConfig configs[4]={0};
    EGLBoolean ready=eglInitialize(display,&major,&minor);
    SAY("egl %d %d.%d",ready,major,minor);SAY(" count=%d",eglChooseConfig(display,want,NULL,0,&count)?count:-1);
    SAY(" chosen=%d",eglChooseConfig(display,want,configs,4,&count)?count:-1);
    EGLint id=0;SAY(" id=%d",eglGetConfigAttrib(display,configs[1],EGL_CONFIG_ID,&id)?id:-1);
    SAY(" vendor=%s\n",eglQueryString(display,EGL_VENDOR));
    const EGLAttrib attributes[]={EGL_GL_COLORSPACE,EGL_GL_COLORSPACE_SRGB,EGL_IMAGE_PRESERVED,-2,EGL_NONE};
    SAY("image %d\n",eglCreateImage(display,EGL_NO_CONTEXT,EGL_GL_TEXTURE_2D,(EGLClientBuffer)7,attributes)!=EGL_NO_IMAGE);

    const GLchar* parts[]={"void ","main","(){}"};const GLint lengths[]={5,-1,3};
    glShaderSource(9,3,parts,lengths);glShaderSource(9,2,parts,NULL);
    GLfloat identity[16]={1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};glUniformMatrix4fv(3,1,GL_FALSE,identity);glClearColor(0.25f,0.5f,0.75f,1.0f);glDepthRangef(0.125f,0.875f);
    glTexSubImage3D(GL_TEXTURE_3D,1,2,3,4,5,6,7,GL_RGBA,GL_UNSIGNED_BYTE,identity);
    glVertexAttribPointer(2,3,GL_FLOAT,GL_FALSE,12,parts);void* back=NULL;glGetVertexAttribPointerv(2,GL_VERTEX_ATTRIB_ARRAY_POINTER,&back);SAY("pointer %d\n",back==(void*)parts);

    // A buffer of 16 bytes: a part is written, the rest stays; then what an explicit flush takes; then a read.
    unsigned char* p=glMapBufferRange(GL_ARRAY_BUFFER,4,8,GL_MAP_WRITE_BIT);p[0]='A';p[7]='Z';void* seen=NULL;glGetBufferPointerv(GL_ARRAY_BUFFER,GL_BUFFER_MAP_POINTER,&seen);
    SAY("mapped same=%d",seen==(void*)p);SAY(" unmap=%d",glUnmapBuffer(GL_ARRAY_BUFFER));
    p=glMapBufferRange(GL_ARRAY_BUFFER,0,16,GL_MAP_WRITE_BIT|GL_MAP_FLUSH_EXPLICIT_BIT);p[1]='b';p[2]='c';glFlushMappedBufferRange(GL_ARRAY_BUFFER,2,1);glUnmapBuffer(GL_ARRAY_BUFFER);
    p=glMapBufferRange(GL_ARRAY_BUFFER,0,16,GL_MAP_READ_BIT);SAY(" [%.16s]",(const char*)p);glUnmapBuffer(GL_ARRAY_BUFFER);
    SAY(" after=%d\n",glMapBufferRange(GL_ARRAY_BUFFER,0,99,GL_MAP_READ_BIT)==NULL);

    PFNGLDEBUGMESSAGECALLBACKKHRPROC set=(PFNGLDEBUGMESSAGECALLBACKKHRPROC)eglGetProcAddress("glDebugMessageCallbackKHR");
    SAY("proc %d %d",set!=NULL,eglGetProcAddress("glNothingAtAll")==NULL);SAY(" version=%s\n",(const char*)glGetString(GL_VERSION));
    set(debug,"mine");
    void* gl=dlopen("libGLESv2.so",RTLD_NOW);void (*clear)(GLfloat,GLfloat,GLfloat,GLfloat)=gl?(void (*)(GLfloat,GLfloat,GLfloat,GLfloat))dlsym(gl,"glClearColor"):NULL;SAY("dlsym %d\n",clear==&glClearColor);
}

static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;static pthread_cond_t wake=PTHREAD_COND_INITIALIZER;static int played;static pthread_t player_thread;
static short samples[2][64];
static void on_buffer(SLAndroidSimpleBufferQueueItf queue,void* context) {
    pthread_mutex_lock(&lock);player_thread=pthread_self();
    if(++played<4)(*queue)->Enqueue(queue,samples[played&1],sizeof samples[0]);
    *(int*)context+=1;pthread_cond_signal(&wake);pthread_mutex_unlock(&lock);
}
static void sound(void) {
    SLObjectItf object2=NULL,object=NULL,mix=NULL,player=NULL;SLEngineItf engine=NULL,again=NULL;SLPlayItf play=NULL;SLAndroidSimpleBufferQueueItf queue=NULL;SLVolumeItf volume=NULL;SLAndroidConfigurationItf configuration=NULL;
    SAY("engine %u",slCreateEngine(&object,0,NULL,0,NULL,NULL));SAY(" realize %u",(*object)->Realize(object,SL_BOOLEAN_FALSE));
    SAY(" get %u",(*object)->GetInterface(object,SL_IID_ENGINE,&engine));(*object)->GetInterface(object,SL_IID_ENGINE,&again);
    SAY(" same %d other %u\n",again==engine,(*object)->GetInterface(object,SL_IID_SEEK,&volume));
    SAY("mix %u",(*engine)->CreateOutputMix(engine,&mix,0,NULL,NULL));(*mix)->Realize(mix,SL_BOOLEAN_FALSE);
    SLDataLocator_AndroidSimpleBufferQueue locator={SL_DATALOCATOR_ANDROIDSIMPLEBUFFERQUEUE,2};
    SLDataFormat_PCM format={SL_DATAFORMAT_PCM,2,SL_SAMPLINGRATE_44_1,SL_PCMSAMPLEFORMAT_FIXED_16,SL_PCMSAMPLEFORMAT_FIXED_16,SL_SPEAKER_FRONT_LEFT|SL_SPEAKER_FRONT_RIGHT,SL_BYTEORDER_LITTLEENDIAN};
    SLDataSource source={&locator,&format};SLDataLocator_OutputMix output={SL_DATALOCATOR_OUTPUTMIX,mix};SLDataSink sink={&output,NULL};
    const SLInterfaceID ids[]={SL_IID_ANDROIDSIMPLEBUFFERQUEUE,SL_IID_VOLUME,SL_IID_ANDROIDCONFIGURATION};const SLboolean required[]={SL_BOOLEAN_TRUE,SL_BOOLEAN_FALSE,SL_BOOLEAN_FALSE};
    SAY(" player %u",(*engine)->CreateAudioPlayer(engine,&player,&source,&sink,3,ids,required));
    SAY(" led %u\n",(*engine)->CreateLEDDevice(engine,&object2,0,0,NULL,NULL));
    (*player)->GetInterface(player,SL_IID_ANDROIDCONFIGURATION,&configuration);SLint32 type=SL_ANDROID_STREAM_MEDIA;SAY("stream %u",(*configuration)->SetConfiguration(configuration,SL_ANDROID_KEY_STREAM_TYPE,&type,sizeof type));
    (*player)->Realize(player,SL_BOOLEAN_FALSE);(*player)->GetInterface(player,SL_IID_PLAY,&play);(*player)->GetInterface(player,SL_IID_ANDROIDSIMPLEBUFFERQUEUE,&queue);(*player)->GetInterface(player,SL_IID_VOLUME,&volume);
    SLmillibel most=0;(*volume)->SetVolumeLevel(volume,-1200);(*volume)->GetMaxVolumeLevel(volume,&most);int context=0;
    SAY(" volume %d",most);SAY(" callback %u",(*queue)->RegisterCallback(queue,on_buffer,&context));
    samples[0][0]=100;samples[1][0]=200;(*queue)->Enqueue(queue,samples[0],sizeof samples[0]);(*play)->SetPlayState(play,SL_PLAYSTATE_PLAYING);
    pthread_mutex_lock(&lock);while(played<4)pthread_cond_wait(&wake,&lock);
    SAY(" played %d %d own thread %d\n",played,context,!pthread_equal(player_thread,pthread_self()));pthread_mutex_unlock(&lock);
    SLAndroidSimpleBufferQueueState state={9,9};(*queue)->GetState(queue,&state);SAY("state %u %u\n",state.count,state.index);
    (*player)->Destroy(player);(*mix)->Destroy(mix);(*object)->Destroy(object);
}
static void android(ANativeWindow* window,AAsset* asset) {
    ANativeWindow_Buffer buffer={0};ARect dirty={1,2,3,4};SAY("window %dx%d",ANativeWindow_getWidth(window),ANativeWindow_getHeight(window));
    SAY(" lock %d",ANativeWindow_lock(window,&buffer,&dirty));SAY(" %d %d %d %d dirty %d",buffer.width,buffer.height,buffer.stride,buffer.format,dirty.right);
    unsigned* pixels=buffer.bits;SAY(" had %x",pixels[17]);pixels[17]=0xff00ff00;pixels[3*16+7]=0x11223344;SAY(" post %d\n",ANativeWindow_unlockAndPost(window));
    const char* data=AAsset_getBuffer(asset);SAY("asset %ld [%.*s] same=%d\n",(long)AAsset_getLength(asset),(int)AAsset_getLength(asset),data,AAsset_getBuffer(asset)==data);AAsset_close(asset);
    ALooper* looper=ALooper_prepare(ALOOPER_PREPARE_ALLOW_NON_CALLBACKS);int ends[2];int fd=-5,events=-5;void* found=(void*)1;pipe(ends);write(ends[1],"x",1);
    ALooper_addFd(looper,ends[0],ALOOPER_POLL_CALLBACK,ALOOPER_EVENT_INPUT,on_descriptor,&looked);int called=ALooper_pollOnce(1000,&fd,&events,&found);SAY("looper %d %d",called==ALOOPER_POLL_CALLBACK,looked);
    ALooper_removeFd(looper,ends[0]);ALooper_addFd(looper,ends[0],5,ALOOPER_EVENT_INPUT,NULL,&looked);
    int ident=ALooper_pollOnce(1000,&fd,&events,&found);SAY(" %d %d %d %d\n",ident,fd==ends[0],events,found==&looked);
}
const char* ndk_check(ANativeWindow* window,AAsset* asset){used=0;graphics();sound();android(window,asset);return text;}
