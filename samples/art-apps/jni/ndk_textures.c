// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// Textures of hardware buffers, as Flutter's engine makes them of a video or camera picture
// (Ndk.java): an EGL image of an image reader's buffer, bound to a 2D and to an external texture.
#define EGL_EGLEXT_PROTOTYPES
#include <stdbool.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <android/hardware_buffer.h>
#include <android/hardware_buffer_jni.h>
#include <android/native_window.h>
#include <media/NdkImageReader.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ndk.h"

static char wrong[200];
#define WRONG(...) do{snprintf(wrong,sizeof wrong,__VA_ARGS__);return wrong;}while(0)
static PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client_buffer;
static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC image_texture;
static EGLDisplay display;

static bool near(const uint8_t* p,int r,int g,int b,int by){return abs(p[0]-r)<=by && abs(p[1]-g)<=by && abs(p[2]-b)<=by && p[3]==255;}

static GLuint program(void) {
    static const char* const text[2]={
        "attribute vec2 p;varying vec2 t;void main(){gl_Position=vec4(p,0.0,1.0);t=p*0.5+0.5;}",
        "#extension GL_OES_EGL_image_external : require\nprecision mediump float;varying vec2 t;uniform samplerExternalOES s;void main(){gl_FragColor=texture2D(s,t);}"};
    const GLuint made=glCreateProgram();
    for(int i=0;i<2;++i) {
        const GLuint shader=glCreateShader(i?GL_FRAGMENT_SHADER:GL_VERTEX_SHADER);glShaderSource(shader,1,&text[i],NULL);glCompileShader(shader);
        glAttachShader(made,shader);glDeleteShader(shader);
    }
    glBindAttribLocation(made,0,"p");glLinkProgram(made);
    GLint ok=0;glGetProgramiv(made,GL_LINK_STATUS,&ok);return ok?made:0;
}
// The buffer's picture through both kinds of texture: the first colour in its first rows, the second in its last ones.
static const char* sampled(AHardwareBuffer* buffer,GLuint shader,int width,int height,const int* first,const int* last,int by) {
    const EGLint attributes[]={EGL_IMAGE_PRESERVED_KHR,EGL_TRUE,EGL_NONE};
    const EGLImageKHR image=create_image(display,EGL_NO_CONTEXT,EGL_NATIVE_BUFFER_ANDROID,client_buffer(buffer),attributes);
    if(image==EGL_NO_IMAGE_KHR)WRONG("no EGL image: 0x%x",eglGetError());
    AHardwareBuffer_release(buffer);  // the image keeps it
    GLuint textures[2],target,frame;uint8_t pixels[2][4];
    glGenTextures(2,textures);
    // Unpack state that is the app's own.
    glPixelStorei(GL_UNPACK_ALIGNMENT,8);
    glBindTexture(GL_TEXTURE_2D,textures[0]);image_texture(GL_TEXTURE_2D,(GLeglImageOES)image);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_EXTERNAL_OES,textures[1]);image_texture(GL_TEXTURE_EXTERNAL_OES,(GLeglImageOES)image);
    glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_EXTERNAL_OES,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
    GLint kept=0,bound=0;glGetIntegerv(GL_UNPACK_ALIGNMENT,&kept);glGetIntegerv(GL_TEXTURE_BINDING_2D,&bound);
    if(kept!=8 || bound!=(GLint)textures[0])WRONG("the app's state: alignment %d, texture %d",kept,bound);
    if(!destroy_image(display,image))WRONG("eglDestroyImageKHR 0x%x",eglGetError());  // the textures keep the picture
    GLenum error=glGetError();if(error)WRONG("GL error 0x%x",error);
    glGenFramebuffers(1,&frame);glBindFramebuffer(GL_FRAMEBUFFER,frame);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,textures[0],0);
    glReadPixels(1,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixels[0]);glReadPixels(width-1,height-1,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixels[1]);
    if(!near(pixels[0],first[0],first[1],first[2],by) || !near(pixels[1],last[0],last[1],last[2],by))
        WRONG("2D: %u %u %u %u, %u %u %u %u",pixels[0][0],pixels[0][1],pixels[0][2],pixels[0][3],pixels[1][0],pixels[1][1],pixels[1][2],pixels[1][3]);
    glGenTextures(1,&target);glBindTexture(GL_TEXTURE_2D,target);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,8,8,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,target,0);
    static const GLfloat quad[]={-1,-1,1,-1,-1,1,1,1};
    glUseProgram(shader);glVertexAttribPointer(0,2,GL_FLOAT,GL_FALSE,0,quad);glEnableVertexAttribArray(0);glViewport(0,0,8,8);
    glDrawArrays(GL_TRIANGLE_STRIP,0,4);
    glReadPixels(1,1,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixels[0]);glReadPixels(6,6,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixels[1]);
    if((error=glGetError()))WRONG("GL error 0x%x while drawing",error);
    if(!near(pixels[0],first[0],first[1],first[2],by) || !near(pixels[1],last[0],last[1],last[2],by))
        WRONG("external: %u %u %u %u, %u %u %u %u",pixels[0][0],pixels[0][1],pixels[0][2],pixels[0][3],pixels[1][0],pixels[1][1],pixels[1][2],pixels[1][3]);
    glDeleteFramebuffers(1,&frame);glDeleteTextures(1,&target);glDeleteTextures(2,textures);
    return NULL;
}
// Two frames of a reader for the GPU, the second in the other order: a texture that stayed shows the first one's colours.
static const char* reader_frames(GLuint shader,int32_t format,uint64_t usage,int by) {
    static const int kColours[2][3]={{255,0,0},{0,0,255}};
    AImageReader* reader=NULL;ANativeWindow* window=NULL;
    if(AImageReader_newWithUsage(18,10,format,usage,3,&reader) || AImageReader_getWindow(reader,&window))WRONG("reader");
    uint64_t ids[2]={0,0};
    for(int i=0;i<2;++i) {
        ANativeWindow_Buffer b;if(ANativeWindow_setBuffersGeometry(window,18,10,AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM) || ANativeWindow_lock(window,&b,NULL))WRONG("lock");
        for(int y=0;y<10;++y)for(int x=0;x<18;++x) {
            uint8_t* p=(uint8_t*)b.bits+4*(y*b.stride+x);const int* colour=kColours[(y<5?0:1)^i];
            for(int j=0;j<3;++j)p[j]=(uint8_t)colour[j];
            p[3]=255;
        }
        if(ANativeWindow_unlockAndPost(window))WRONG("post");
        AImage* image=NULL;AHardwareBuffer* buffer=NULL;const struct timespec pause={0,10000000};
        for(int wait=0;wait<500 && AImageReader_acquireNextImage(reader,&image);++wait)nanosleep(&pause,NULL);
        if(!image || AImage_getHardwareBuffer(image,&buffer) || !buffer)WRONG("picture %d",i);
        AHardwareBuffer_Desc d;AHardwareBuffer_describe(buffer,&d);AHardwareBuffer_getId(buffer,&ids[i]);
        if(!(d.usage&AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE))WRONG("usage %llx",(unsigned long long)d.usage);
        AHardwareBuffer_acquire(buffer);AImage_delete(image);
        const char* r=sampled(buffer,shader,18,10,kColours[i],kColours[1-i],by);if(r)return r;
    }
    if(ids[0]==ids[1])WRONG("two pictures have one buffer id");
    AImageReader_delete(reader);return NULL;
}
static const char* check(AHardwareBuffer* java,EGLint version) {
    const EGLint want[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RED_SIZE,8,EGL_NONE};
    const EGLint size[]={EGL_WIDTH,4,EGL_HEIGHT,4,EGL_NONE},kind[]={EGL_CONTEXT_CLIENT_VERSION,version,EGL_NONE};
    EGLConfig config;EGLint count=0;
    if(!eglChooseConfig(display,want,&config,1,&count) || !count)WRONG("config");
    const EGLSurface surface=eglCreatePbufferSurface(display,config,size);const EGLContext context=eglCreateContext(display,config,EGL_NO_CONTEXT,kind);
    if(!eglMakeCurrent(display,surface,surface,context))WRONG("context 0x%x",eglGetError());
    const char* gl=(const char*)glGetString(GL_EXTENSIONS);
    if(!gl || !strstr(gl,"GL_OES_EGL_image ") || !strstr(gl,"GL_OES_EGL_image_external"))WRONG("GL extensions");
    const GLuint shader=program();if(!shader)WRONG("program");
    static const struct {const char* name;int32_t format;uint64_t usage;int by;} kReaders[]={
        {"PRIVATE",AIMAGE_FORMAT_PRIVATE,0,0},{"RGBA",AIMAGE_FORMAT_RGBA_8888,AHARDWAREBUFFER_USAGE_CPU_READ_OFTEN,0},{"RGBX",AIMAGE_FORMAT_RGBX_8888,0,0},
        {"RGB 888",AIMAGE_FORMAT_RGB_888,0,0},{"RGB 565",AIMAGE_FORMAT_RGB_565,0,0},{"YUV",AIMAGE_FORMAT_YUV_420_888,0,6}};
    static char text[256];
    for(size_t i=0;i<sizeof kReaders/sizeof *kReaders;++i) {
        const char* r=reader_frames(shader,kReaders[i].format,kReaders[i].usage|AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE,kReaders[i].by);
        if(r){snprintf(text,sizeof text,"%s, ES %d: %s",kReaders[i].name,version,r);return text;}
    }
    static const int red[]={255,0,0},blue[]={0,0,255};
    AHardwareBuffer_acquire(java);const char* r=sampled(java,shader,6,4,red,blue,0);if(r){snprintf(text,sizeof text,"a bitmap's buffer: %s",r);return text;}
    // What is no buffer, and one the processor may write into later.
    int nothing=0;
    if(client_buffer((AHardwareBuffer*)(void*)&nothing) || eglGetError()!=EGL_BAD_PARAMETER)WRONG("a client buffer of nothing");
    if(create_image(display,EGL_NO_CONTEXT,EGL_NATIVE_BUFFER_ANDROID,(EGLClientBuffer)&nothing,NULL) || eglGetError()!=EGL_BAD_PARAMETER)WRONG("an image of nothing");
    if(create_image(display,context,EGL_NATIVE_BUFFER_ANDROID,client_buffer(java),NULL) || eglGetError()!=EGL_BAD_CONTEXT)WRONG("an image with a context");
    const AHardwareBuffer_Desc desc={.width=4,.height=4,.layers=1,.format=AHARDWAREBUFFER_FORMAT_R8G8B8A8_UNORM,.usage=AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN};
    AHardwareBuffer* memory=NULL;if(AHardwareBuffer_allocate(&desc,&memory))WRONG("allocate");
    if(create_image(display,EGL_NO_CONTEXT,EGL_NATIVE_BUFFER_ANDROID,client_buffer(memory),NULL) || eglGetError()!=EGL_BAD_PARAMETER)WRONG("an image of a buffer that is not for the GPU");
    AHardwareBuffer_release(memory);
    // An EGL image of a texture is the driver's, as before.
    GLuint names[2];const uint32_t pixel=0xff0000ff;glGenTextures(2,names);glBindTexture(GL_TEXTURE_2D,names[0]);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,&pixel);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
    const EGLImageKHR own=create_image(display,context,EGL_GL_TEXTURE_2D_KHR,(EGLClientBuffer)(uintptr_t)names[0],NULL);
    glBindTexture(GL_TEXTURE_2D,names[1]);image_texture(GL_TEXTURE_2D,(GLeglImageOES)own);
    if(!own || glGetError() || !destroy_image(display,own))WRONG("an image of a texture");
    glDeleteTextures(2,names);glDeleteProgram(shader);
    eglMakeCurrent(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);eglDestroyContext(display,context);eglDestroySurface(display,surface);
    return NULL;
}
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_textures(JNIEnv* env,jclass c,jobject object) {
    (void)c;
    AHardwareBuffer* java=AHardwareBuffer_fromHardwareBuffer(env,object);if(!java)FAIL("fromHardwareBuffer");
    display=eglGetDisplay(EGL_DEFAULT_DISPLAY);if(!eglInitialize(display,NULL,NULL))FAIL("eglInitialize");
    const char* egl=eglQueryString(display,EGL_EXTENSIONS);
    if(!egl || !strstr(egl,"EGL_ANDROID_image_native_buffer") || !strstr(egl,"EGL_ANDROID_get_native_client_buffer") || !strstr(egl,"EGL_KHR_image_base"))FAIL("EGL extensions");
    client_buffer=(PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    create_image=(PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");destroy_image=(PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    image_texture=(PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if(!client_buffer || !create_image || !destroy_image || !image_texture)FAIL("entry points");
    for(EGLint version=2;version<=3;++version){const char* r=check(java,version);if(r)FAIL("%s",r);}
    eglTerminate(display);return NULL;
}

// fences: EGL fences between threads and contexts, as Chromium's graphics use them.
#include "../../native/egl_fences.h"
static void* egl_function(const char* name){return (void*)eglGetProcAddress(name);}
JNIEXPORT jstring JNICALL Java_com_androdos_appsfixture_Ndk_fences(JNIEnv* env,jclass c) {
    (void)c;
    const EGLDisplay own=eglGetDisplay(EGL_DEFAULT_DISPLAY);if(!eglInitialize(own,NULL,NULL))FAIL("eglInitialize");
    const char* wrong=egl_fences_check(own,egl_function);
    eglTerminate(own);
    if(wrong)FAIL("%s",wrong);
    return NULL;
}
