#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
# Copyright 2026 AndroDos contributors
"""Writes art/windows/java/arm32_signatures.inc and arm32_sles.inc: how each function of the NDK crosses between the 64-bit
engine and 32-bit ARM code (guest_arm32.hpp has the letters).

The NDK's own headers are read by its own clang for armv7a. A function is left out, and named with
--report, when something it takes or gives has another layout in 64 bits and no letter can say so (a
pointer to size_t, a structure with pointers): those have code of their own in ndk_arm32.inc.

  arm32-signatures.py --ndk DIR [--report] [--check]
"""
import argparse,json,re,subprocess,sys,tempfile
from pathlib import Path
ROOT=Path(__file__).resolve().parent.parent
OUTPUT=ROOT/'art/windows/java/arm32_signatures.inc'
SOUND=ROOT/'art/windows/java/arm32_sles.inc'
HEADERS='''jni.h android/asset_manager.h android/asset_manager_jni.h android/bitmap.h android/choreographer.h android/configuration.h
android/font.h android/font_matcher.h android/hardware_buffer.h android/hardware_buffer_jni.h android/imagedecoder.h android/input.h android/log.h
android/looper.h android/multinetwork.h android/native_activity.h android/native_window.h android/native_window_jni.h android/obb.h android/performance_hint.h
android/permission_manager.h android/sensor.h android/sharedmem.h android/sharedmem_jni.h android/storage_manager.h android/surface_control.h
android/surface_control_jni.h android/surface_texture.h android/surface_texture_jni.h android/sync.h android/system_fonts.h android/thermal.h android/trace.h
android/file_descriptor_jni.h EGL/egl.h EGL/eglext.h GLES/gl.h GLES/glext.h GLES3/gl32.h GLES2/gl2ext.h
media/NdkImage.h media/NdkImageReader.h media/NdkMediaCodec.h media/NdkMediaCrypto.h media/NdkMediaDataSource.h media/NdkMediaDrm.h media/NdkMediaExtractor.h
media/NdkMediaFormat.h media/NdkMediaMuxer.h SLES/OpenSLES.h SLES/OpenSLES_Android.h SLES/OpenSLES_AndroidConfiguration.h'''.split()
# Opaque objects of the host that a typedef hides behind void*.
OBJECTS={'EGLDisplay','EGLContext','EGLSurface','EGLConfig','EGLImage','EGLImageKHR','EGLSync','EGLSyncKHR','EGLSyncNV','EGLClientBuffer','EGLDeviceEXT','EGLStreamKHR',
         'EGLOutputLayerEXT','EGLOutputPortEXT','EGLNativeWindowType','EGLNativePixmapType','EGLNativeDisplayType','GLeglImageOES','GLsync','GLeglClientBufferEXT','GLVULKANPROCNV'}
# Types as wide as a pointer: another size in the engine. The sign is what the value is extended with.
WIDE={'size_t':'u','ssize_t':'n','off_t':'n','intptr_t':'n','uintptr_t':'u','ptrdiff_t':'n','time_t':'n','long':'n','unsigned long':'u','khronos_intptr_t':'n','khronos_uintptr_t':'u',
      'khronos_ssize_t':'n','khronos_usize_t':'u','EGLAttrib':'n','EGLAttribKHR':'n','__kernel_size_t':'u'}
PLAIN={'int':'i','unsigned int':'i','short':'s','unsigned short':'h','char':'z','signed char':'a','unsigned char':'z','_Bool':'z','bool':'z','long long':'l','unsigned long long':'l',
       'float':'f','double':'d'}
QUALIFIERS=re.compile(r'\b(const|volatile|restrict|__restrict|_Nullable|_Nonnull|_Null_unspecified|enum|struct|union)\b')
def clean(t):return re.sub(r'\s+',' ',QUALIFIERS.sub(' ',t)).replace(' *','*').strip()
# These take lists of objects, which the letters would take for a place to put one.
OWN_CODE={'APerformanceHint_setNativeSurfaces','ASessionCreationConfig_setNativeSurfaces','ASurfaceTransactionStats_releaseASurfaceControls','ADisplayLuts_setEntries'}
# What an SL_IID_ of OpenSL ES gives, of those the engine has (art/framework/windows/opensles.cpp).
INTERFACES={'OBJECT':'SLObjectItf_','ENGINE':'SLEngineItf_','PLAY':'SLPlayItf_','RECORD':'SLRecordItf_','VOLUME':'SLVolumeItf_','BUFFERQUEUE':'SLBufferQueueItf_',
            'ANDROIDSIMPLEBUFFERQUEUE':'SLAndroidSimpleBufferQueueItf_','ANDROIDCONFIGURATION':'SLAndroidConfigurationItf_'}
class Unknown(Exception):pass
def split(arguments):
    out=[];depth=0;part=''
    for c in arguments:
        if c==',' and not depth:out.append(part);part='';continue
        depth+=(c=='(')-(c==')');part+=c
    return [p.strip() for p in out+[part] if p.strip()]
class Headers:
    def __init__(self,tree):
        self.typedefs={};self.records={};self.functions={};self.enums=set();self.ids={}
        for n in tree['inner']:self.read(n)
    def read(self,n):
        k=n.get('kind')
        if k=='LinkageSpecDecl':
            for c in n.get('inner',[]):self.read(c)
        elif k=='TypedefDecl':
            t=n['type']['qualType']
            if t!=n['name'] and not re.fullmatch(r'(struct|union|enum) '+n['name'],t):self.typedefs[n['name']]=t
            for c in n.get('inner',[]):
                owned=c.get('ownedTagDecl') or c.get('decl')
                if owned and not owned.get('name') and owned['id'] in self.ids:self.records[n['name']]=self.ids[owned['id']];self.typedefs.pop(n['name'],None)
                if owned and owned.get('kind')=='EnumDecl':self.enums.add(n['name']);self.typedefs.pop(n['name'],None)
        elif k=='RecordDecl':
            if n.get('completeDefinition'):
                fields=[f['type']['qualType'] for f in n.get('inner',[]) if f.get('kind')=='FieldDecl'];self.ids[n['id']]=fields
                if n.get('name'):self.records[n['name']]=fields
        elif k=='EnumDecl':
            if n.get('name'):self.enums.add(n['name'])
        elif k=='FunctionDecl':self.functions[n['name']]=n['type']['qualType'],n.get('variadic',False)
    def chain(self,t):
        """The type, and what its typedefs stand for, one after the other."""
        t=clean(t);out=[t]
        while True:
            stars=len(t)-len(t.rstrip('*'));base=t.rstrip('*').strip()
            if base not in self.typedefs or '(' in t:return out
            next_=clean(self.typedefs[base])
            if '(' in next_ and stars:return out+[next_.replace('(*)','(*'+'*'*stars+')')]
            t=next_+'*'*stars;out.append(t)
    def same_layout(self,t,seen=()):
        for c in self.chain(t):
            if c in WIDE or c.endswith('*') or '(' in c or c in OBJECTS:return False
        array=re.match(r'(.*)\[\d+\]$',c)
        if array:return self.same_layout(array[1],seen)
        if c in PLAIN or c in self.enums:return True
        if c in self.records:return c in seen or all(self.same_layout(f,(*seen,c)) for f in self.records[c])
        return False
    def signature(self,prototype,called_by_host=False):
        prototype=re.sub(r'\s*__attribute__\(\(.*?\)\)','',prototype).strip()
        if not prototype.endswith(')'):raise Unknown('no prototype: '+prototype)
        depth=0;end=len(prototype)-1
        for i in range(end,-1,-1):
            depth+=(prototype[i]==')')-(prototype[i]=='(')
            if not depth:break
        result=re.sub(r'\(\*\)$','',prototype[:i].strip()).strip();arguments=prototype[i+1:end]
        if '...' in arguments:raise Unknown('a variable number of arguments')
        return self.letter(result,True)+''.join(self.letter(a,False,called_by_host) for a in split(arguments) if a!='void')
    def pointee(self,t):
        try:return self.letter(t,False)
        except Unknown:return ''
    def letter(self,t,result,called_by_host=False):
        chain=self.chain(t);last=chain[-1]
        if re.fullmatch(r'SL\w+Itf',chain[0]):return 'I'
        if called_by_host and re.sub(r'\s','',last)=='char*':return 't'
        if any(c.endswith('*') and c.rstrip('*').strip() in WIDE for c in chain):
            if any(c in ('EGLAttrib*','EGLAttribKHR*') for c in chain) and 'const' in t:return 'A'
            if not result and 'const' not in t and not last.endswith('**'):return 'N'
            raise Unknown('%s has another layout'%t)
        if result and last=='void':return 'v'
        for c in chain:
            if c in OBJECTS:return 'o'
            if c=='JNIEnv*':return 'E'
            if c=='JavaVM*':return 'V'
            if re.fullmatch(r'j(object|class|string|\w*array|\w*Array|throwable)',c):return 'L'
            if c in WIDE:return WIDE[c]
        if '(' in last and '(*)' in last:
            if result:raise Unknown('gives a function')
            return '('+self.signature(last,True)+')'
        if last.endswith('*'):
            inner=last[:-1].strip();seen=self.chain(inner)
            if result:
                if any(c in ('char','unsigned char') for c in seen) and 'const' in t+' '.join(self.typedefs.get(c.rstrip('*'),'') for c in chain):return 't'
                if inner!='void' and seen[-1] not in self.records and seen[-1] not in PLAIN:return 'o'
                return 'p'
            if inner=='void':return 'p'
            if 'const' not in t and inner.endswith('*') and inner not in ('void*','char*','unsigned char*') and self.pointee(inner)=='o':return 'O'
            if seen[-1] in self.records or seen[-1] in PLAIN or seen[-1] in self.enums or seen[-1].endswith('*') or '(' in seen[-1]:
                if self.same_layout(inner):return 'p'
                raise Unknown('%s has another layout'%t)
            return 'o'
        if last in PLAIN:return PLAIN[last]
        if last in self.enums:return 'i'
        raise Unknown('%s by value'%t)
def main():
    p=argparse.ArgumentParser(description=__doc__.split('\n')[0]);p.add_argument('--ndk',required=True);p.add_argument('--report',action='store_true');p.add_argument('--check',action='store_true');a=p.parse_args()
    clang=next(Path(a.ndk).glob('toolchains/llvm/prebuilt/*/bin/clang'))
    with tempfile.TemporaryDirectory() as d:
        source=Path(d)/'all.c';source.write_text('#define GL_GLEXT_PROTOTYPES 1\n#define EGL_EGLEXT_PROTOTYPES 1\n'+''.join('#include <%s>\n'%h for h in HEADERS))
        tree=json.loads(subprocess.run([str(clang),'--target=armv7a-linux-androideabi35','-fsyntax-only','-w','-Xclang','-ast-dump=json',str(source)],check=True,capture_output=True).stdout)
    headers=Headers(tree);good={};bad={}
    for name,(prototype,_) in sorted(headers.functions.items()):
        if not re.match(r'(A[A-Z]|egl[A-Z]|gl[A-Z]|android_|sync_|AndroidBitmap_)',name):continue
        if name in OWN_CODE:bad[name]='takes a list of objects';continue
        try:good[name]=headers.signature(prototype)
        except Unknown as e:bad[name]=str(e)
    text='// Written by scripts/arm32-signatures.py from the NDK\'s headers: name and signature (guest_arm32.hpp), by name.\n'+''.join('{"%s","%s"},\n'%i for i in sorted(good.items()))
    sound='// Written by scripts/arm32-signatures.py from the NDK\'s headers: the methods of each interface of OpenSL ES, in order (guest_arm32.hpp).\n'
    for iid,record in INTERFACES.items():
        methods=[]
        for field in headers.records[record]:
            try:methods.append(headers.signature(clean(field)))
            except Unknown:methods.append('')  # code of its own, or none
        sound+='{"SL_IID_%s",{%s}},\n'%(iid,','.join('"%s"'%m for m in methods))
    if a.report:
        for n,why in bad.items():print(n,'|',why,'|',headers.functions[n][0])
    if a.check:
        if OUTPUT.read_text()!=text or SOUND.read_text()!=sound:sys.exit('arm32_signatures.inc or arm32_sles.inc is not what the headers give')
    else:OUTPUT.write_text(text);SOUND.write_text(sound)
    print('%d functions, %d left out'%(len(good),len(bad)),file=sys.stderr)
if __name__=='__main__':main()
