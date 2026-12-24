// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
// EGL fences as browsers and engines use them: made by one thread, asked and
// waited for by others with another context, a context of another share group
// or none. Every function comes from `find`, as eglGetProcAddress gives it.
#pragma once
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef void* (*ef_find)(const char* name);
static struct {
    EGLDisplay display;EGLConfig config;
    PFNEGLQUERYSTRINGPROC query;PFNEGLGETERRORPROC error;PFNEGLMAKECURRENTPROC current;PFNEGLCREATECONTEXTPROC context;PFNEGLDESTROYCONTEXTPROC end;
    PFNEGLGETCURRENTCONTEXTPROC now;PFNEGLGETCURRENTSURFACEPROC surface;
    PFNEGLCREATESYNCKHRPROC create;PFNEGLDESTROYSYNCKHRPROC destroy;PFNEGLCLIENTWAITSYNCKHRPROC wait;PFNEGLGETSYNCATTRIBKHRPROC attribute;PFNEGLWAITSYNCKHRPROC order;
    PFNGLCLEARCOLORPROC colour;PFNGLCLEARPROC clear;PFNGLREADPIXELSPROC read;PFNGLGETERRORPROC gl_error;
    PFNGLGENTEXTURESPROC textures;PFNGLBINDTEXTUREPROC bind;PFNGLTEXIMAGE2DPROC image;PFNGLGENFRAMEBUFFERSPROC frames;PFNGLBINDFRAMEBUFFERPROC frame;
    PFNGLFRAMEBUFFERTEXTURE2DPROC attach;
} ef;
static char ef_text[200];
#define EF_WRONG(...) do{snprintf(ef_text,sizeof ef_text,__VA_ARGS__);return ef_text;}while(0)
#define EF_FOREVER 0xFFFFFFFFFFFFFFFFull

struct ef_waiter {EGLSyncKHR sync;EGLContext context;EGLSurface surface;int rounds;const char* wrong;};
static void* ef_waits(void* data) {
    struct ef_waiter* w=(struct ef_waiter*)data;
    if(w->context && !ef.current(ef.display,w->surface,w->surface,w->context)){w->wrong="a waiter's context";return NULL;}
    for(int i=0;i<w->rounds && !w->wrong;++i) {
        EGLint status=0;
        if(ef.wait(ef.display,w->sync,EGL_SYNC_FLUSH_COMMANDS_BIT_KHR,i%2?EF_FOREVER:2000000000ull)!=EGL_CONDITION_SATISFIED_KHR)w->wrong="a wait";
        else if(!ef.attribute(ef.display,w->sync,EGL_SYNC_STATUS_KHR,&status) || status!=EGL_SIGNALED_KHR)w->wrong="signalled after a wait";
        else if(ef.now()!=w->context || (w->context && ef.surface(EGL_DRAW)!=w->surface))w->wrong="the waiter's own context after a wait";
    }
    if(w->context)ef.current(ef.display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
    return NULL;
}
// `first` is current with `surfaces[0]`; `shared` shares with it, `stranger` does not.
static const char* ef_rounds(EGLContext first,EGLContext shared,EGLContext stranger,const EGLSurface* surfaces) {
    GLuint texture=0,frame=0;ef.textures(1,&texture);ef.bind(GL_TEXTURE_2D,texture);
    ef.image(GL_TEXTURE_2D,0,GL_RGBA,256,256,0,GL_RGBA,GL_UNSIGNED_BYTE,NULL);
    ef.frames(1,&frame);ef.frame(GL_FRAMEBUFFER,frame);ef.attach(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture,0);
    for(int round=0;round<20;++round) {
        for(int i=0;i<50;++i){ef.colour(i==49?(round%2?1.f:0.f):.5f,0,1,1);ef.clear(GL_COLOR_BUFFER_BIT);}
        const EGLSyncKHR sync=ef.create(ef.display,EGL_SYNC_FENCE_KHR,NULL);
        if(!sync)EF_WRONG("eglCreateSyncKHR 0x%x",ef.error());
        EGLint value=0;
        if(!ef.attribute(ef.display,sync,EGL_SYNC_TYPE_KHR,&value) || value!=EGL_SYNC_FENCE_KHR)EF_WRONG("the type 0x%x",value);
        if(!ef.attribute(ef.display,sync,EGL_SYNC_CONDITION_KHR,&value) || value!=EGL_SYNC_PRIOR_COMMANDS_COMPLETE_KHR)EF_WRONG("the condition 0x%x",value);
        if(!ef.attribute(ef.display,sync,EGL_SYNC_STATUS_KHR,&value) || (value!=EGL_SIGNALED_KHR && value!=EGL_UNSIGNALED_KHR))EF_WRONG("the status 0x%x",value);
        value=ef.wait(ef.display,sync,0,0);
        if(value!=EGL_CONDITION_SATISFIED_KHR && value!=EGL_TIMEOUT_EXPIRED_KHR)EF_WRONG("a wait of no time 0x%x",value);
        struct ef_waiter waiters[4]={{sync,EGL_NO_CONTEXT,EGL_NO_SURFACE,5,NULL},{sync,shared,surfaces[1],5,NULL},{sync,stranger,surfaces[2],5,NULL},{sync,EGL_NO_CONTEXT,EGL_NO_SURFACE,5,NULL}};
        pthread_t threads[4];
        for(int i=0;i<4;++i)if(pthread_create(&threads[i],NULL,ef_waits,&waiters[i]))EF_WRONG("a thread");
        if(!ef.order(ef.display,sync,0))EF_WRONG("eglWaitSyncKHR 0x%x",ef.error());
        for(int i=0;i<4;++i)pthread_join(threads[i],NULL);
        for(int i=0;i<4;++i)if(waiters[i].wrong)EF_WRONG("%s, waiter %d, round %d, 0x%x",waiters[i].wrong,i,round,ef.error());
        if(ef.now()!=first || ef.surface(EGL_DRAW)!=surfaces[0])EF_WRONG("the maker's own context");
        uint8_t p[4]={0};ef.read(3,3,1,1,GL_RGBA,GL_UNSIGNED_BYTE,p);
        if(p[0]!=(round%2?255:0) || p[2]!=255)EF_WRONG("the picture: %u %u %u",p[0],p[1],p[2]);
        if(!ef.destroy(ef.display,sync))EF_WRONG("eglDestroySyncKHR 0x%x",ef.error());
        if(ef.destroy(ef.display,sync) || ef.error()!=EGL_BAD_PARAMETER)EF_WRONG("a fence destroyed twice");
        if(ef.wait(ef.display,sync,0,0) || ef.error()!=EGL_BAD_PARAMETER)EF_WRONG("a wait for a destroyed fence");
    }
    const EGLint odd[]={EGL_SYNC_CONDITION_KHR,EGL_SYNC_PRIOR_COMMANDS_COMPLETE_KHR,EGL_NONE};
    if(ef.create(ef.display,EGL_SYNC_FENCE_KHR,odd) || ef.error()!=EGL_BAD_ATTRIBUTE)EF_WRONG("a fence with attributes");
    const GLenum error=ef.gl_error();if(error)EF_WRONG("a GL error 0x%x left to the app",error);
    return NULL;
}
// Null when right.
static const char* egl_fences_check(EGLDisplay display,ef_find find) {
    ef.display=display;
#define EF_FIND(slot,type,name) if(!(ef.slot=(type)find(name)))EF_WRONG("no %s",name)
    EF_FIND(query,PFNEGLQUERYSTRINGPROC,"eglQueryString");
    const char* list=ef.query(display,EGL_EXTENSIONS);
    if(!list || !strstr(list,"EGL_KHR_fence_sync") || !strstr(list,"EGL_KHR_wait_sync"))EF_WRONG("the extensions are not listed");
    EF_FIND(error,PFNEGLGETERRORPROC,"eglGetError");EF_FIND(current,PFNEGLMAKECURRENTPROC,"eglMakeCurrent");
    EF_FIND(context,PFNEGLCREATECONTEXTPROC,"eglCreateContext");EF_FIND(end,PFNEGLDESTROYCONTEXTPROC,"eglDestroyContext");
    EF_FIND(now,PFNEGLGETCURRENTCONTEXTPROC,"eglGetCurrentContext");EF_FIND(surface,PFNEGLGETCURRENTSURFACEPROC,"eglGetCurrentSurface");
    EF_FIND(create,PFNEGLCREATESYNCKHRPROC,"eglCreateSyncKHR");EF_FIND(destroy,PFNEGLDESTROYSYNCKHRPROC,"eglDestroySyncKHR");
    EF_FIND(wait,PFNEGLCLIENTWAITSYNCKHRPROC,"eglClientWaitSyncKHR");EF_FIND(attribute,PFNEGLGETSYNCATTRIBKHRPROC,"eglGetSyncAttribKHR");
    EF_FIND(order,PFNEGLWAITSYNCKHRPROC,"eglWaitSyncKHR");
    EF_FIND(colour,PFNGLCLEARCOLORPROC,"glClearColor");EF_FIND(clear,PFNGLCLEARPROC,"glClear");EF_FIND(read,PFNGLREADPIXELSPROC,"glReadPixels");
    EF_FIND(gl_error,PFNGLGETERRORPROC,"glGetError");EF_FIND(textures,PFNGLGENTEXTURESPROC,"glGenTextures");EF_FIND(bind,PFNGLBINDTEXTUREPROC,"glBindTexture");
    EF_FIND(image,PFNGLTEXIMAGE2DPROC,"glTexImage2D");EF_FIND(frames,PFNGLGENFRAMEBUFFERSPROC,"glGenFramebuffers");
    EF_FIND(frame,PFNGLBINDFRAMEBUFFERPROC,"glBindFramebuffer");EF_FIND(attach,PFNGLFRAMEBUFFERTEXTURE2DPROC,"glFramebufferTexture2D");
    PFNEGLCHOOSECONFIGPROC choose;PFNEGLCREATEPBUFFERSURFACEPROC pbuffer;PFNEGLDESTROYSURFACEPROC gone;
    if(!(choose=(PFNEGLCHOOSECONFIGPROC)find("eglChooseConfig")) || !(pbuffer=(PFNEGLCREATEPBUFFERSURFACEPROC)find("eglCreatePbufferSurface")) ||
       !(gone=(PFNEGLDESTROYSURFACEPROC)find("eglDestroySurface")))EF_WRONG("EGL functions");
    const EGLint want[]={EGL_RENDERABLE_TYPE,EGL_OPENGL_ES2_BIT,EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RED_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
    const EGLint size[]={EGL_WIDTH,4,EGL_HEIGHT,4,EGL_NONE};EGLint count=0;
    if(!choose(display,want,&ef.config,1,&count) || !count)EF_WRONG("config");
    if(ef.create(display,EGL_SYNC_FENCE_KHR,NULL) || ef.error()!=EGL_BAD_MATCH)EF_WRONG("a fence with no context");
    for(EGLint version=3;version>=2;--version) {
        const EGLint kind[]={EGL_CONTEXT_CLIENT_VERSION,version,EGL_NONE};
        EGLSurface surfaces[3];EGLContext contexts[3];
        for(int i=0;i<3;++i) {
            surfaces[i]=pbuffer(display,ef.config,size);contexts[i]=ef.context(display,ef.config,i==1?contexts[0]:EGL_NO_CONTEXT,kind);
            if(!surfaces[i] || !contexts[i])EF_WRONG("context %d of ES %d: 0x%x",i,version,ef.error());
        }
        if(!ef.current(display,surfaces[0],surfaces[0],contexts[0]))EF_WRONG("eglMakeCurrent 0x%x",ef.error());
        const char* r=ef_rounds(contexts[0],contexts[1],contexts[2],surfaces);
        if(r){static char text[256];snprintf(text,sizeof text,"ES %d: %s",version,r);return text;}
        // A fence stays after its context: whoever waits for it gets an answer.
        const EGLSyncKHR last=ef.create(display,EGL_SYNC_FENCE_KHR,NULL);
        ef.current(display,EGL_NO_SURFACE,EGL_NO_SURFACE,EGL_NO_CONTEXT);
        for(int i=0;i<3;++i){ef.end(display,contexts[i]);gone(display,surfaces[i]);}
        if(!last || ef.wait(display,last,0,EF_FOREVER)!=EGL_CONDITION_SATISFIED_KHR || !ef.destroy(display,last))EF_WRONG("ES %d: a fence after its context: 0x%x",version,ef.error());
    }
    return NULL;
}
