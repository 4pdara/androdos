// SPDX-License-Identifier: Apache-2.0
// Copyright 2026 AndroDos contributors
//
// The EGL fences of art/framework/windows/egl_fences.h over Linux's EGL (Mesa
// without a window system), checked as the test app checks them on Windows
// (samples/native/egl_fences.h). Mesa's own EGL fences are not used: ANGLE's
// Direct3D 11 back end has none.
//
//   g++ -std=c++20 -DEGL_NO_X11 -I<EGL and GLES3 headers> tests/egl-fences/linux.cpp -ldl -lpthread -o fences
//   ./fences
#include "../../art/framework/windows/egl_fences.h"
#include "../../samples/native/egl_fences.h"

#include <dlfcn.h>
#include <string>

static androdos_fences::Fences fences;static void* egl;static PFNEGLGETPROCADDRESSPROC get;static thread_local EGLint own=EGL_SUCCESS;
static void* real(const char* name){void* p=dlsym(egl,name);return p?p:reinterpret_cast<void*>(get(name));}
template<typename T> static T driver(const char* name){return reinterpret_cast<T>(real(name));}

static const char* query(EGLDisplay d,EGLint n) {
    static std::string list;const char* v=driver<PFNEGLQUERYSTRINGPROC>("eglQueryString")(d,n);
    if(n!=EGL_EXTENSIONS || !v)return v;
    list=std::string(v)+" EGL_KHR_fence_sync EGL_KHR_wait_sync";return list.c_str();
}
static EGLint error(){if(own!=EGL_SUCCESS){const EGLint e=own;own=EGL_SUCCESS;return e;}return driver<PFNEGLGETERRORPROC>("eglGetError")();}
static EGLContext context(EGLDisplay d,EGLConfig c,EGLContext s,const EGLint* a) {
    const EGLContext made=driver<PFNEGLCREATECONTEXTPROC>("eglCreateContext")(d,c,s,a);fences.context_made(d,c,made,s,a);return made;
}
static EGLBoolean end(EGLDisplay d,EGLContext c){fences.context_ends(c);return driver<PFNEGLDESTROYCONTEXTPROC>("eglDestroyContext")(d,c);}
static EGLSyncKHR create(EGLDisplay d,EGLenum,const EGLint* a){return fences.create(d,a && *a!=EGL_NONE,&own);}
static EGLBoolean destroy(EGLDisplay d,EGLSyncKHR s){return fences.destroy(d,s,&own);}
static EGLint wait_for(EGLDisplay d,EGLSyncKHR s,EGLint,EGLTimeKHR t){return fences.client_wait(d,s,t,&own);}
static EGLBoolean attribute(EGLDisplay d,EGLSyncKHR s,EGLint n,EGLint* v){return fences.attribute(d,s,n,v,&own);}
static EGLint order(EGLDisplay d,EGLSyncKHR s,EGLint f){return fences.server_wait(d,s,f,&own);}

static void* find(const char* name) {
    const struct {const char* name;void* function;} ours[]={{"eglQueryString",(void*)query},{"eglGetError",(void*)error},{"eglCreateContext",(void*)context},
        {"eglDestroyContext",(void*)end},{"eglCreateSyncKHR",(void*)create},{"eglDestroySyncKHR",(void*)destroy},{"eglClientWaitSyncKHR",(void*)wait_for},
        {"eglGetSyncAttribKHR",(void*)attribute},{"eglWaitSyncKHR",(void*)order}};
    for(const auto& o:ours)if(!strcmp(o.name,name))return o.function;
    return real(name);
}
int main() {
    egl=dlopen("libEGL.so.1",RTLD_NOW);
    if(!egl){fprintf(stderr,"%s\n",dlerror());return 2;}
    get=reinterpret_cast<PFNEGLGETPROCADDRESSPROC>(dlsym(egl,"eglGetProcAddress"));
    const EGLDisplay display=driver<PFNEGLGETPLATFORMDISPLAYEXTPROC>("eglGetPlatformDisplayEXT")(EGL_PLATFORM_SURFACELESS_MESA,EGL_DEFAULT_DISPLAY,nullptr);
    if(!driver<PFNEGLINITIALIZEPROC>("eglInitialize")(display,nullptr,nullptr)){fprintf(stderr,"eglInitialize 0x%x\n",error());return 2;}
    androdos_fences::Functions f;
#define SLOT(slot,name) f.slot=driver<decltype(f.slot)>(#name)
    SLOT(getCurrentContext,eglGetCurrentContext);SLOT(getCurrentDisplay,eglGetCurrentDisplay);SLOT(getCurrentSurface,eglGetCurrentSurface);
    SLOT(makeCurrent,eglMakeCurrent);SLOT(createContext,eglCreateContext);SLOT(destroyContext,eglDestroyContext);SLOT(fenceSync,glFenceSync);
    SLOT(clientWaitSync,glClientWaitSync);SLOT(deleteSync,glDeleteSync);SLOT(finish,glFinish);SLOT(getString,glGetString);
    fences.use(f);if(!fences.usable()){fprintf(stderr,"functions\n");return 2;}
    const char* wrong=egl_fences_check(display,find);
    fences.display_ends();driver<PFNEGLTERMINATEPROC>("eglTerminate")(display);
    printf("%s fences=%d finished=%d\n",wrong?wrong:"passed",fences.made(),fences.finished());return wrong?1:0;
}
